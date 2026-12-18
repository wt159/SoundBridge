# 事实底稿：遗留挂账取证（停发分片 hls 行为与 mock 可行性 · start 失败现状与清理路径）

> 取证时点：**2026-12-18**，`master @ 36477ed74`（工作树干净）。
> 取证票：[GitHub issue #623](https://github.com/wt159/SoundBridge/issues/623)（地图 [#622](https://github.com/wt159/SoundBridge/issues/622)；下游裁决票 [#624](https://github.com/wt159/SoundBridge/issues/624) / [#625](https://github.com/wt159/SoundBridge/issues/625)）。
> 取证方式：只读源码 / 规格 / 测试 / FFmpeg 4.4.4 仓内源码 / git 历史 / GitHub 评论；**不改源码、不跑构建**。行号均为 `36477ed74` 时点，优先以符号名定位。
> 本文只记**事实、证据与候选选项**，**不做裁决**；「推断」处显式标注。

## 0. 速查表

| 项 | 事实（时点） | 证据 |
|---|---|---|
| 规格字面 | §10.1②「可注入断流（停发分片 / 分片 404 / 发完响应头不发 body 触发 3 s 墙钟）」 | `doc/live-source-spec.md:289` |
| 已覆盖 | 分片 404、发完响应头不发 body、首次 open 超时（#162 `ab5be374d`） | #162 resolution；`test_live_source.cpp:338` / `:388` / `:438` |
| 未覆盖 | 「停发分片」（冻结 playlist 窗口、不推进）无 mock 端点、无判据 | #161 口径更正、#162 口径更正；`HttpMocks.hpp` 全文件无冻结开关 |
| mock 实际类名 | 只有 `MockHttpServer`（`sb_httpmock` 匿名命名空间），**不存在** `MockHlsServer` 符号；**不存在** `emitHlsLive` 符号 | `grep -rn "MockHlsServer\|emitHlsLive" sdk/ --include=*.hpp --include=*.cpp` 仅命中 `test_http_source.cpp:638` 注释；规格 §10.1 的 `MockHlsServer` 是命名，落地即扩展后的 `MockHttpServer` |
| hls 冻结窗口的界 | 不是无界死循环：`read_data` 每次重载受 `max_reload=1000`（hls.c:1465）与 `m3u8_hold_counters=1000`（hls.c:1490-1493）约束，到点返回 `AVERROR_EOF` | `sdk/3rdparty/ffmpeg-4.4.4/libavformat/hls.c:1433-1590`、`:2399-2402` |
| 当前 cadence | mock 窗口 `TARGETDURATION:1` + `EXTINF:0.5` ⇒ 重载间隔 0.5 s ⇒ 1000 次重载约 **~500 s** 才 EOF（推断，见 §1.3） | `HttpMocks.hpp:538-543`；`hls.c:1467-1478`、`:1500-1506` |
| 取消 | 重载等待循环每 100 ms 查 `ff_check_interrupt`，`m_abortDecode` → `AVERROR_EXIT`，`stop()` 仍可 ~100 ms 级打断 | `hls.c:1500-1506`；`HlsExtractor.cpp:98-101`；`AudioStreamDecoder.cpp:232-255` |
| start 失败现状 | `_play()` 在 `m_audioDev->start() != 0` 时调 `onMusicPlayListError(AudioDeviceStartFailed,...)` 并 return；该函数**已** `stop()` + `close()` 设备、上报错误、落 `StoppedState`；**未**回收解码任务 | `MusicPlayer.cpp:533-537`、`:1254-1328`；`buffering-switching-spec.md:309-311` |
| 真实 `start()` 失败条件 | 只有 `!m_isOpen`（返回 −1）；已 open 且已 start 幂等返回 0；`SDL_PauseAudioDevice` 无返回值 ⇒ SDL 层不存在「open 成功但 start 失败」 | `AudioDevice.cpp:147-161`；`docs/research/audio-device-injection-facts.md:52` |
| C3 用例 | 「a device start failure is reported and playback does not start」断言错误码、`StoppedState`、`startCalls()==1`；**不断言清理** | `test_player_integration.cpp:1589-1624`；`docs/adr/0011-device-double-and-injection-surface.md:39` |
| 硬不变量 | `PYTHONUTF8=1 python scripts/audit_invariants.py --ctest` → exit 0，「全部一致」：判据 115=102/10/3 · 锚点 39 · 命令口 22 · ABI 2 · AppUiPorts 4 · ctest 15 · BadInput 55 例 400 断言（基线来自地图 #622） | 本次实跑输出；`scripts/audit_invariants.py` |

---

## 1. 停发分片（`doc/live-source-spec.md` §10.1② 第三项）

### 1.1 规格字面与登记（一手：规格 + GitHub 评论）

**规格字面（既有行，不得改）**

- `doc/live-source-spec.md:289`（§10.1 本地 mock 形态）：「在 #145 的 `MockHlsServer`（扩展 `MockHttpServer`）上增三类端点：① **无 `ENDLIST` 的 media playlist + 分片轮转**（固定本地生成 wav 素材循环产出、窗口可前进）；② **可注入断流**（停发分片 / 分片 404 / 发完响应头不发 body 触发 3 s 墙钟），覆盖 §5.3 的两个失败面；③ **`PLAYLIST-TYPE:EVENT` 与 ICY 端点**……」
- §10.2（`:294-301`）：判据载体为**不注册 ctest 的独立可执行**或手工冒烟脚本；「不新增 ctest 目标、不放宽 `TIMEOUT`、不新增耗时 gate」；「**事件计数为主**」「**墙钟只作防挂死守卫**（沿用现有 `TIMEOUT`），不基于墙钟数值断言、不写成『捕获到 ETIMEDOUT』」。
- §10.3（`:303-310`）：HLS LIVE / ICY 三档归类均为「可进 CI 否 / 可进产品默认列表 否 / 仅手工冒烟 是」；「本地 mock 判据按 §10.2 同样不注册 ctest」。
- §10.4（`:312-324`）：D25 授权复核七项清单 + 责任归图外 effort；「本规格不写任何具体电台的授权结论」；第 6 项复核周期为流程要求、非数值门禁。
- §11.1（`:328-336`）：图外执行票链 P3-0 / P3-1 / P3-2；P3-2 门禁 =「本地 mock 三端点、独立可执行、事件计数判据；#145 两行拒绝判据改为放行」。`:336`「本图只产规格与决策、不带执行；GitHub 票正文是历史留痕不改，只在需要更正的旧票上加 comment」。
- §14（`:395-413`）：验收矩阵「LIVE / ICY 判据形态齐备且不进 CI | mock 三端点、独立可执行不注册 ctest、ICY mock 必要性、事件计数判据」；「零改动 | 未改 `sdk/` / `app/` / CI / 用例 / 任何既有判据数值、`TIMEOUT`」。
- 时点注记（`:441-444`，2026-12-18 #611/#612）：规格既有行一字不动，仅登记行号漂移。

**#161 收口 comment（2026-11-15T07:05:00Z）要点**

- D1：#162 执行票提交 `ab5be374d`，#159 图外遗留中「分片 404」「发完响应头不发 body」「首次 open 超时」三类判据补齐；判据沿用「事件计数为主、墙钟只作防挂死守卫」，零规格 / 零公开 API / 零新增 ctest 目标 / 零 `TIMEOUT` 放宽。
- D2（实证）：FFmpeg hls demuxer 跳过失败 segment 并持续推进 LIVE 窗口，`nullptr` 不上提；单段失败不触发解码层重连，全窗口 404 会让重开后无限跳过段。判据据此改为「playlist 侧触发重连 / 首次 open 直接失败」。
- Fog 处置：原 Fog「发完响应头不发 body」已实测（客户端 `rw_timeout` 3 s 到点以 EOF 收场，hls 跳过该段并继续推进窗口；mock 析构 join 正常）；**新 Fog（转后续 effort）**：「停发分片」（冻结 playlist 窗口、不推进）形态未建判据；需 mock 支持窗口冻结并规避 hls 无包重载死循环。
- #161 收口后**口径更正 comment（2026-11-15T07:19:58Z）**：「新 Fog」为 P3-3 收口时点表述；按 §10.1② 字面，「停发分片」是自 P3 定稿 `4eab701e8` 起就明列、一直未覆盖的**第三类既有端点形态**，不是新规格要求；后续 effort 应读作「补 §10.1② 既有覆盖缺口」，无需新规格裁决、无需改 §10.1 字面 / 判据数值 / `TIMEOUT` / 数值门禁；**仍须规避 hls 无包重载死循环**。

**#162 收口 comment（2026-11-15T07:04:57Z）要点**

- 交付 6 文件（+249 −5）：`HttpMocks.hpp` 新增 `setSegmentFailWindow` / `setSegmentHangWindow` / `setPlaylistHangWindow`、计数 `segmentRequestCount()` / `segmentFailCount()` / `segmentHangCount()` / `playlistHangCount()`、`holdOpenWithoutBody()`；`test_live_source.cpp` `LiveSourceReconnect` 补 3 例（共 6 例 / 100 断言）；其余为注释 / AGENTS 补漏。
- 关键实证结论（票面 Fog 条款触发）：首轮按「单段失败 → 供给停滞 → 解码层重连」设计三条全红；**FFmpeg hls demuxer 会跳过失败 segment 并继续推进 LIVE 滑动窗口**，`nullptr` 不上提 ⇒ 单独注入永远不触发重连状态机；把 segment 全窗口 404 更会让重开后的 hls 无限跳过失败段、**30 s 守卫内无终局**。
- **新登记遗留**：「停发分片」（冻结 playlist 窗口、不推进，使 hls 无法取到新段）仍未建判据；需 mock 支持窗口冻结，且存在 hls 无包重载死循环风险（HttpMocks.hpp 已记），留待后续 effort。
- 验证：三类注入逐个变异必红；本地 `ctest -R sdk_ -j4` 14/14 全绿 112.61 s，`sdk_unit_tests` 68.53 s（`TIMEOUT 180` 未放宽，约 2.6 倍余量）；双端 CI success attempt 1。
- 边界：零规格 / 零 `GLOSSARY.md` / 零 CI 配置改动；不新增 ctest 目标、不放宽 `TIMEOUT`、不新增数值门禁或观测字段；`sdk/**` 注释与判据同一次提交。
- #162 收口后**口径更正 comment（2026-11-15T07:19:56Z）**：§10.1② 三项枚举为停发分片 / 分片 404 / 发完响应头不发 body，**不含 playlist 404**；全仓规格无「三种停发形态」一词；playlist 404 属 §5.3「playlist 重载失败」面（既有 `failFromRequest` / `failRequests` 按请求序号锚定）。`ab5be374d` 补齐其中两项 + §5.3 首次 open 超时面；**第三项「停发分片」仍未覆盖**：`HttpMocks.hpp` 只有按序号的 fail/hang 窗口，**无窗口冻结端点**；因此既无注入也无判据。

### 1.2 mock 现状：`sdk/test/mocks/HttpMocks.hpp`（`MockHttpServer`）

命名空间 `sb_httpmock`（匿名命名空间包裹，`:44` / `:912`），全部流量走 `127.0.0.1` 进程私有端口（`bind :0`），析构置 `m_stop` 并自连接唤醒 `accept` 后 `join`（`:341-356`）。

**类与端点**

- 唯一 server 类 `MockHttpServer`（`:243-896`）；**无 `MockHlsServer` 类、无 `emitHlsLive` 成员**（全仓 `sdk/` 内无定义；`emitHlsLive` 零命中）。
- `Config`（`:245-297`）相关字段：
  - `emitIcy`（`:246`）：仅 206 Range 响应加 `Icy-Name` 头（`:781`），供 HttpSource 拒绝判据。
  - `failFromRequest` / `failRequests`（`:284-285`）：**按全局请求序号**从 `failFromRequest`（0-based）起连续 `failRequests` 个请求回 404（`handleRequestFailure` `:490-502`，`m_failCount` 自增 `:494`）。
  - `playlistPath` / `playlistText` / `playlistMap`（`:263-265`）：静态 playlist 文本端点（`handlePlaylistResponse` `:642-682`），不推进、无 ENDLIST 也可返回固定文本，但 segment 走默认 Range 分支回整份 fixture（`handleRangeResponse` `:724-804`）——**不是**窗口化 LIVE 的 segment 形态。
  - `hlsContinuousStream`（`:270`）：VOD 连续流素材（seg0/seg1 拼一条连续 PCM，`handleContinuousStream` `:684-722`）。
  - `liveWindowPath`（`:283`）：窗口化 LIVE 开关（规格 §10.1①）。
  - `icyStreamPath`（`:286`）：ICY 端点（规格 §10.1③，`handleIcyStream` `:614-640`：`icy-metaint: 8192`、按 `Icy-MetaData: 1` 条件回 `icy-name`、mp3 字节环回无限推送、`sendAllGuarded` 1 s select 防背压卡死）。
- 运行时注入 API（均原子、运行期可改，`:374-410`）：
  - `setPlaylistFailWindow(int fromSeq, int count)`（`:379-383`）：按 **playlist 取回序号** `m_liveSeq` 回 404。
  - `setSegmentFailWindow(int fromSeq, int count)`（`:391-395`）：按 **segment 请求序号** `m_segmentRequests` 回 404 + `Content-Length: 0` 并断开（`handleLiveSegment` `:575-584`）。
  - `setSegmentHangWindow(int fromSeq, int count)`（`:396-400`）：回 200 + `Content-Length` 后不发 body，`holdOpenWithoutBody`（`:843-865`，select 50 ms 轮询 + `MSG_PEEK` 判 FIN + 5 s 上限双保险）释放串行 serve 线程（`:585-597`）。
  - `setPlaylistHangWindow(int fromSeq, int count)`（`:405-409`）：按 playlist 取回序号挂起「发头不发 body」（`handleLiveWindow` `:512-523`）。
  - 计数读数：`requestCount()`（`:359`）、`requestCountFor(path)`（`:365-370`，按剥 query 的请求路径计数）、`failCount()`（`:372`，仅 playlist 404 与全局 fail 计入；segment 404 / hang **不计入** `m_failCount`，注释 `:573-574`）、`segmentRequestCount()` / `segmentFailCount()` / `segmentHangCount()` / `playlistHangCount()`（`:401-410`）、`hangReady()` / `waitForHangReady()`（`:360`、`:903-910`）。
- 窗口化 LIVE 端点行为（`handleLiveWindow` `:506-567`）：
  - 清单请求 `reqPath == liveWindowPath`：`const int seq = m_liveSeq.fetch_add(1);`（`:509`）——**每次取回必推进**，无冻结分支；先判 playlist hang 窗口，再判 playlist 404 窗口，否则返回 2 段窗口文本（`:538-543`）：`#EXTM3U` / `#EXT-X-VERSION:3` / `#EXT-X-TARGETDURATION:1` / `#EXT-X-MEDIA-SEQUENCE:<seq>` / `#EXTINF:0.5,` `seg<seq>.ts` / `#EXTINF:0.5,` `seg<seq+1>.ts`，**无 `ENDLIST`**。
  - segment 请求 `seg<N>.ts`（`:552-565`）：`handleLiveSegment`（`:569-609`）按 `N` 调 `liveSegmentBytes(m_bytes, N)`（`:188-238`）：独立完整 wav（44 字节头 + 163,840 B PCM 环回切片，`data` 声明 `0x7FFFFFF0` 无限供给语义；段音频 5 s 盖过 `find_stream_info` 4 s 分析窗；注释 `:201-215` 说明 EXTINF 仍标 0.5 s 以保节奏）。
  - 兜底风险注释（`:554-556`）：若 seg 路径未匹配而落到兜底分支回整份 fixture，「窗口序号与消费速度失步，FFmpeg 陷入无包重载死循环」。

**「窗口冻结（不推进且无 `ENDLIST`）」缺什么**

1. 缺**冻结开关 / 固定序号**：`handleLiveWindow` 的 `m_liveSeq.fetch_add(1)` 无条件推进；`Config` 无冻结字段，无 `freeze*` / `hold*` API。
2. 缺**冻结后的计数口径**：冻结时 `requestCountFor(liveWindowPath)` 仍可用（每次取回 +1）；但无「冻结后 playlist 重载次数」专用计数（可复用 `requestCountFor`，也可新增原子计数，属候选）。
3. 缺**可控的重载节奏**：窗口文本的 `TARGETDURATION:1` / `EXTINF:0.5` 是硬编码（`:540-543`）；`hls.c` 的重载间隔由它们决定（§1.3），冻结形态若要保持 20–30 s 守卫内可观测，需要评估是否让 mock 可配（见候选）。
4. 缺**判据**：`test_live_source.cpp` 6 例只覆盖预算耗尽 / 断流恢复 / seek 短路 / segment 404 / 发头不发 body / 首次 open 超时，无冻结窗口用例。

**最小 API 形态候选（仅列形态，不裁决）**

- **候选 A（最小开关）**：`MockHttpServer::Config` 加 `bool freezeLiveWindow`（构造期）或成员函数 `void setLiveWindowFrozen(bool frozen)`（原子，运行期可改）。`handleLiveWindow` 改为 `const int seq = frozen ? m_liveSeq.load() : m_liveSeq.fetch_add(1);`。冻结后永远返回同一窗口 `seg<F>.ts` / `seg<F+1>.ts`（F = 冻结瞬间的 `m_liveSeq` 值），segment 端点继续按序号回 wav。计数复用 `requestCountFor(liveWindowPath)` 与 `segmentRequestCount()`。改动面：`HttpMocks.hpp` 1 个原子字段 + 1 个 setter + `:509` 一行分支。
- **候选 B（显式冻结序号）**：`void freezeLiveWindowAt(int seq)`——冻结到指定 `seq`（可用于「冻结在已消费窗口」= 立即停滞，或「冻结在下一窗口」= 先播完再停滞）；`handleLiveWindow` 同样按冻结标志选 `seq`。比 A 多一个可控维度（冻结点相对扫描/播放起点的位置），改动面多一个原子字段。
- **候选 C（不改 mock，用现有静态端点拼）**：`playlistMap["/frozen"] = 固定 2 段文本（无 ENDLIST）` + segment 路径走 `handleLiveSegment` 需 `liveWindowPath` 非空，而 `handleLiveWindow` 命中 playlist 路径时按 `m_liveSeq` 推进——静态文本路径与 `liveWindowPath` 互斥，且静态路径的 segment 会落到默认 Range 分支（回整份 fixture，`:556` 注释已登记失步/死循环风险）。若要用静态文本 + 独立 wav segment 需另加路径映射，反而大于 A。**事实：现有 API 无法零改动表达「冻结窗口 + 独立 wav 分片」**。

### 1.3 FFmpeg hls demuxer 在窗口冻结下的行为（仓内 FFmpeg 4.4.4 源码）

一手来源：`sdk/3rdparty/ffmpeg-4.4.4/libavformat/hls.c`（行号为该文件时点）。项目侧选项：`sdk/extractor/hls/HlsExtractor.cpp:98-115` 只设 `protocol_whitelist="http,tcp"` 与 `rw_timeout="3000000"`，**未设** `m3u8_hold_counters` / `max_reload` / `live_start_index` / `http_persistent`（`grep` 确认 `sdk/extractor`、`sdk/audio` 内零命中这些选项名）。

**关键机制（源码事实）**

| 机制 | 行为 | 位置 |
|---|---|---|
| 重载间隔 | `default_reload_interval(pls)` = 最后一段的 `duration`（`#EXTINF`），无段时 `target_duration`；一次成功 `parse_playlist` 后改为 `target_duration / 2` | `hls.c:1380-1385`、`:1476-1478` |
| 重载入口 | `read_data()` 在 `!v->input`（上一段读尽 / 未打开）时进 `reload:` 标签；`reload_count++`，`reload_count > c->max_reload` → `AVERROR_EOF` | `hls.c:1433-1467` |
| 实际重拉 | 仅当 `!v->finished && av_gettime_relative() - v->last_load_time >= reload_interval` 时 `parse_playlist()`；`#EXT-X-ENDLIST` 置 `pls->finished = 1` | `hls.c:1467-1478`、`:878-880` |
| 无新段计数 | `cur_seq_no > last_seq_no` → 重置 `m3u8_hold_counters = 0`；`cur_seq_no == last_seq_no` → `m3u8_hold_counters++`，`>= c->m3u8_hold_counters` → `AVERROR_EOF` | `hls.c:1486-1495` |
| 窗口耗尽等待 | `cur_seq_no >= start_seq_no + n_segments`：`finished` 则 EOF；否则 `while (now - last_load_time < reload_interval) { if (ff_check_interrupt(...)) return AVERROR_EXIT; av_usleep(100*1000); }` 后 `goto reload` | `hls.c:1497-1508` |
| 段打开失败 | `open_input()` < 0 → 若中断则 `AVERROR_EXIT`；否则 `cur_seq_no += 1; goto reload;`（跳过失败段） | `hls.c:1525-1535` |
| 默认上限 | `max_reload` 默认 1000；`m3u8_hold_counters` 默认 1000；`live_start_index` 默认 −3；`http_persistent` 默认 1 | `hls.c:2399-2406` |
| 重载解析 | `parse_playlist()` 每次重建 `pls->segments`（同一文本 ⇒ `start_seq_no` / `n_segments` 不变、`cur_seq_no` 不动、`finished` 保持 0），成功末尾刷新 `pls->last_load_time` | `hls.c:710-1005`（`finished=0` `:784`、`MEDIA-SEQUENCE` `:825-835`、`last_load_time` `:997-998`） |
| 首播起点 | 非 finished 且 `live_start_index=-3` → `start_seq_no + max(n_segments-3, 0)`；2 段窗口即 `start_seq_no` | `hls.c:1675-1708` |
| 包耗尽返回 | `hls_read_packet()` 所有 playlist 无包 → `AVERROR_EOF` | `hls.c:2158-2291`（`:2291`） |
| 取消 | `s->interrupt_callback` 由 `HlsExtractor` 设为 `sbAbortInterruptCallback`（转发 `m_abortDecode`）；`read_data` 等待循环 100 ms 粒度检查 | `HlsExtractor.cpp:98-101`；`hls.c:1500-1506` |

**冻结窗口的推演（由上述源码推出，标注「推断」；未在本机实测）**

1. 冻结窗口 = 同一文本反复返回（MEDIA-SEQUENCE 固定 F、2 段 `seg<F>.ts` / `seg<F+1>.ts`、无 ENDLIST），segment 端点正常 200。
2. 解码器读尽窗口两段后 `cur_seq_no` 增到 `F+2` 并 `goto restart` → 进 `reload:`。首次 pass 若距 `last_load_time` 不足 `reload_interval` 会跳过 `parse_playlist` 但仍进等待循环；之后每次 `parse_playlist` 成功返回同一窗口（`start_seq_no=F`、`n_segments=2`、`cur_seq_no` 仍 `F+2`），`cur_seq_no >= F+2` 成立 → 进入 `while` 等待 `target_duration/2 = 0.5 s` → `goto reload`。
3. 每轮 `reload`：`reload_count++`、`m3u8_hold_counters++`。**不依赖 `rw_timeout`**：每次 playlist GET 立即 200，单次读不阻塞，`rw_timeout=3 s` 不会触发；约束只来自 `max_reload=1000` 与 `m3u8_hold_counters=1000`。按 mock 现行 `TARGETDURATION:1` / `EXTINF:0.5`，每轮等待 ~0.5 s ⇒ **约 1000 × 0.5 s ≈ 500 s** 后才在**同一次** `read_data` 调用内返回 `AVERROR_EOF`（推断；未计 HTTP 往返，量级 ~8 分钟）。
4. 这不是严格意义上的「无界死循环」，而是**有界但远超测试守卫的长重载自旋**：单次 `read_data` 调用内最多 1001 次 `reload`（`max_reload`）且全局最多 1000 次 hold 计数；期间零包产出、零 `onError` / `onStateChanged`、position 停滞。若重载间隔趋近 0（例如 `TARGETDURATION:0` 或极小 `EXTINF`；`parse_playlist` 对 `duration < 1 ms` 只钳到 1 ms，`:951-954`），等待循环消失，变成**紧凑重载风暴**：最多 1000 次 HTTP playlist 请求（同一 `read_data` 调用内）后 EOF——即 `HttpMocks.hpp:556` / #162 所称「无包重载死循环」的形态（有界但表现为突发请求 + 长时间零包）。
5. 自然 EOF 之后（若守卫足够长）：`HlsExtractor::packetAt` 记 `m_lastReadError = AVERROR_EOF` 返回 `nullptr`（`HlsExtractor.cpp:175-216`（`m_lastReadError = ret` `:208`））→ 解码器 LIVE 分支判为供给停滞，进 `reconnectForLiveCore()`（`AudioStreamDecoder.cpp:1137-1160`、`:1205-1266`）：等待 1 s 后 `reopenConnection()`。冻结窗口的 `avformat_open_input` **会成功**（2 段窗口可取、首段 5 s 音频盖过 4 s 分析窗），规格一致 → `kReconnectResumed` → `cursor.rewind()` → 重新播放同一窗口的 2 段（position 按已解码 PCM 继续推进、duration 恒 0、零回调）→ 再次停滞 ~500 s。即：**默认选项下冻结窗口不会以 `FileOpenFailed` 终局**，而是「长停滞 → EOF → 重连成功 → 重放旧窗口 → 再停滞」的循环（推断；`#162` 未做到这一步，因其 30 s 守卫内未出现 EOF）。
6. 取消 / `stop()`：等待循环内 `ff_check_interrupt` 每 100 ms 检查，命中返回 `AVERROR_EXIT`；`HlsExtractor` 把 `AVERROR_EXIT` 记入诊断，解码器对 `AVERROR_EXIT` 不重连并回到主循环顶由 `m_stopRequest` / `m_abortDecode` 检查跳出（`AudioStreamDecoder.cpp:1119-1125`、`:1149-1150`）→ `stop()` join 可在 ~100 ms 粒度返回（等待循环粒度；若恰在 playlist HTTP 读阻塞，受 `rw_timeout=3 s` 与 interrupt 约束，属既有 D10 / D15 口径，`doc/live-source-spec.md:140-143`）。
7. 既有实证对照（#162 resolution / #161 D2）：全窗口 segment 404 时 `open_input` 连续失败 → `cur_seq_no += 1; goto reload`（`hls.c:1525-1535`），每次 `cur_seq_no` 递增会重置 hold 计数（`cur_seq_no > last_seq_no` 分支），只靠 `max_reload` 约束 → 同样 30 s 守卫内无终局；单段 404 则被跳过并继续推进窗口、`nullptr` 不上提。两条均与源码一致。

### 1.4 测试落点与先例

**套件分布（事实校正）**

- `sdk/test/unit/test_http_source.cpp`：`TEST_SUITE("HlsUrlDirect")`（`:759` 起）——静态 playlist 端点（`playlistPath` / `playlistMap`）的分派、放行/拒绝、VOD 解码到 EOS、诊断旁路；**不使用** `liveWindowPath`（全文件无该符号）。代表用例：`LIVE playlist URL is admitted to the direct path with durationMs 0`（`:806`）、`EVENT playlist is admitted like LIVE`（`:904`）、`pseudo playlist with no segment lines is still rejected`（`:926`）、`master playlist with a failed variant fetch is rejected`（`:949`，`failFromRequest=1` / `failRequests=1`）、`ICY stream URL is dispatched to the native URL path`（`:973`）、`diagnostic side channel observes its lifecycle invariants`（`:998`，`failFromRequest=3` / `failRequests=1000000`）、`VOD media playlist scans and decodes through to EOS`（`:1072`，守卫 `waitForDecoderStateWithDrain(..., 30000)`）、`master playlist resolves a variant and decodes through to EOS`（`:1098`）。
- `sdk/test/unit/test_live_source.cpp`：`TEST_SUITE("LiveSourceReconnect")`（`:143` 起，`liveWindowPath="/live"`）——6 例 / 100 断言（#162 口径）：
  1. `live reconnect budget exhaustion ends with exactly one FileOpenFailed`（`:157`）：`setPlaylistFailWindow(scanLiveFetches, 1000000)`；断言 `liveReconnectAttempts()==3`、`failCount()==liveFetches−scanLiveFetches`、`/seg1.ts` 与 `/seg2.ts` 各 1 次、终局 `FileOpenFailed` / detail `live source reconnect budget exhausted`、零 `SEEKING/EOS`、duration 恒 0、position 停滞；守卫 `pollUntil(..., 30000)`；末尾 `decoder.stop()`。
  2. `supply stall recovers via reconnect without callbacks or position regression`（`:228`）：`setPlaylistFailWindow(scanLiveFetches, 4)`；事件计数 `failCount()==4`、`requestCountFor("/live") >= scanLiveFetches+5`、`liveReconnectAttempts()>=1`、position 越过停滞点 +300 ms、全程 `DECODING`；守卫 20 s / 20 s。
  3. `seek 0 on a live stream is a silent short-circuit`（`:289`）：稳态；守卫 20 s / 20 s；`failCount()==0`、`liveReconnectAttempts()` 不增。
  4. `segment 404 makes one reopen fail and then resumes`（`:338`）：`setPlaylistFailWindow(scanLiveFetches, 4)` + `setSegmentFailWindow(scanSegmentFetches, 1)`；注入前读 `scanLiveFetches = requestCountFor("/live")`、`scanSegmentFetches = segmentRequestCount()`（`REQUIRE(scanSegmentFetches > 0)`）；断言 `segmentFailCount()==1`、`failCount()>=1`、`liveReconnectAttempts()>=1`、无 ERROR/SEEKING/EOS、position 不回退、状态 `DECODING`；守卫 `segmentFailCount>=1` 20 s + position +300 ms 30 s；`decoder.stop()`。
  5. `headers-without-body makes one reopen fail and then resumes`（`:388`）：同构，`setSegmentHangWindow(scanSegmentFetches, 1)`；断言 `segmentHangCount()==1`、`liveReconnectAttempts()>=1`、其余同上；守卫 20 s / 30 s；注释明写「墙钟只作防挂死守卫，不基于墙钟数值断言、不写『捕获 ETIMEDOUT』」（`:385-387`）。
  6. `first open timeout fails the scan explicitly`（`:438`）：`setPlaylistHangWindow(0, 1000000)`；扫描 `getMusicCount()==0`、唯一错误 `FileOpenFailed`、`playlistHangCount()>=1`、`segmentRequestCount()==0`；无轮询守卫（依赖 `loadPlayList` 的 15 s future 守卫，`:54-77`）。
- `sdk/test/LiveSmoke.cpp`（独立可执行，**不注册 ctest**，`sdk/test/CMakeLists.txt:289-316`）：场景 1 窗口化 LIVE 稳态 8 s（`liveWindowPath="/live"`，`:215-260`）；场景 3 `stop()` 5 s future 守卫返回 + `IDLE`（`:247-259`）；场景 2 ICY 稳态 8 s。事件计数打印 `reconnectAttempts` / `liveFetches` / `failCount`（`:198-207`）。
- `sdk/test/unit/AGENTS.md` 纪律：「`test_live_source.cpp` 按事件计数为主、墙钟只作防挂死守卫组织：注入面按 playlist 取回序号 / segment 请求序号锚定……判据须让 playlist 侧触发重连或让首次 open 直接失败」。

**判定式形态（既有先例）**

- 注入：按序号窗口（`requestCountFor(path)` / `segmentRequestCount()` 实测后设 `[S, S+n)`），**不按全局请求序号**（扫描期 `find_stream_info` 的 reload 次数随素材浮动）。
- 判定：事件计数为主（`segmentFailCount` / `segmentHangCount` / `failCount` / `liveReconnectAttempts` / 状态与回调计数 / position 单调与停滞）；墙钟仅 `pollUntil` 守卫（20 s / 30 s）。
- 变异必红：去掉对应 setter 注入则计数归零 / 扫描成功。

**耗时与 TIMEOUT 余量**

- `sdk_unit_tests`（含 `test_live_source.cpp`）：`TIMEOUT 180`（`sdk/test/CMakeLists.txt:236-245`），注释记快集本地 77–81 s（2026-11-29 复测 81.0 s，约 2.2–2.3 倍余量）；#162 时点实测 68.53 s（2.6 倍余量）。
- `sdk_interaction_tests` / `sdk_streaming_tests`：各 `TIMEOUT 180`（`CMakeLists.txt:265-286`）；`sdk_interaction_tests` 含 `MusicPlayer Interactive Paths`（C3 所在套件）。
- 不新增 ctest 目标（§10.2、地图 #622 硬约束）；`LiveSmoke` 不注册 `add_test`。

### 1.5 候选判定式（2–3 个，只列选项与风险）

- **候选 ① 停滞不终局 + 取消返回（事件计数 + 防挂死守卫）**：mock 加冻结端点（候选 A/B）；扫描后冻结，解码启动。事件计数主判据：冻结后 `requestCountFor("/live")` 继续增长 ≥ 2（证明 hls 在重载冻结窗口）、`segmentRequestCount()` 不再增长（无新段可取）、`liveReconnectAttempts()==0`、零 `onError` / 零状态变化、`durationMs()==0`、position 停滞（`maxPosMs` 稳定在冻结前值）；末尾 `decoder.stop()` 以 `std::future` + 5 s 守卫证明「取消后有限时间返回」（同 LiveSmoke 场景 3 形态），墙钟只作守卫。风险：负向断言为主（只能证明「守卫窗口内无终局」，不能证明终局形态）；`stop()` 打断位置在 `read_data` 等待循环内，需确认 join 在守卫内（源码支持 ~100 ms 粒度，但未实测）；守卫 20–30 s 会直接叠加到 `sdk_unit_tests` 现有 77–81 s 上（余量从 ~2.2× 降到 ~1.6×），且冻结期间每 0.5 s 一次 playlist 请求持续到用例结束（mock 串行 serve 线程 ~40–60 次请求，负载可接受但需 `holdOpenWithoutBody` 不被触发）。
- **候选 ② 压缩重载间隔 → 触发 hold 计数耗尽 → 观察 EOF 后重连/重放**：让 mock 冻结窗口同时返回 `TARGETDURATION:0`（或极小 `EXTINF`）把 1000 次重载压进数秒，断言 `liveReconnectAttempts()` 增长 / 重连后 position 恢复推进（或按「重放旧窗口」判）。风险：`TARGETDURATION:0` 非规范 HLS（FFmpeg `parse_playlist` 仅拒负值，`hls.c:820-823`，能跑但属非常规 fixture）；紧凑重载风暴下 1000 次 HTTP 请求 + `max_reload` 边界竞争，时序/负载敏感；重连成功而非终局，判定式要重新定义「停发分片」的期望语义（会引向「停发是否应视为数据源层失败」的规格问题，而 #161/#162 口径更正明言无需新规格裁决）；守卫余量同样被吃掉数秒。
- **候选 ③ 维持现状 + 显式登记（不补判据）**：不改 `HttpMocks.hpp` / 测试；在裁决票把「停发分片」登记为维持项并写明重开条件（例如：若将来 `HlsExtractor` 可设 `m3u8_hold_counters` 或允许生产选项改动、或 `LiveSmoke` 手工冒烟载体被接受为判据载体时重开）。风险：§10.1② 第三项继续无自动化判据；#161/#162 口径更正已明言该项是「既有覆盖缺口」，维持需在裁决票显式给出重开条件；不消耗 `sdk_unit_tests` 余量，零副作用。
- **副作用核对**：三种候选都不触碰既有 6 例 `LiveSourceReconnect` 的注入面（playlist 取回序号 / segment 请求序号 / `failCount`）；候选 A/B 的冻结字段默认关闭，对 `HlsUrlDirect`、`LiveSourceReconnect`、`LiveSmoke` 行为零影响。若在 `test_http_source.cpp` 的 `HlsUrlDirect` 套件落用例，该套件不加载 `liveWindowPath`，需新增 `Config.liveWindowPath` 配置（既有 `LiveSourceReconnect` 全在 `test_live_source.cpp`）；若在 `test_live_source.cpp` 落用例，与同套件 6 例共用 `LiveWatch` / `pollUntil` 辅助（`test_live_source.cpp:90-139`）。

---

## 2. `AudioDevice::start()` 失败清理

### 2.1 代码现状（符号优先，行号为 `36477ed74` 时点）

**`MusicPlayer::Impl::_play()`（`sdk/MusicPlayer.cpp:480-540`）**

1. `:483` `m_decodeErrorHandled.store(false)`；`:484-489` 若 `m_state == StoppedState`：`bumpTraceId("play")` + `bumpPositionSession()`。
2. `:490-502` 取 `m_curMusicProperties`，空则 `onMusicPlayerError(PlayerNoCurrent,...)` 返回。
3. `:506-514` `m_musicList->startCurrentTask()` 失败 → 若 `!isTrackFailed(cur->uid)` 上报 `DecodeInitFailed` 返回（#276 不补第二条）。
4. `:518-522` `if (!m_audioDev->isOpen() && m_audioDev->open() != 0)` → `onMusicPlayListError(AudioDeviceOpenFailed, "audio device open failed", index, path)` 返回。
5. `:525-532` 首播门槛：`gateTask = currentTask()`；`waitForPrefill(gateTask, cur->signalProperties.spec)`（`:857-880`：同任务已等过返回 `Reached`；`waitForPrefill(*ring, target, 300 ms, 终止谓词)`；`TimedOut` 记 `notePrefillTimeout()`；记录 `m_prefillWaitedTask = task`）；若 `Aborted` 且 `gateTask->decoder->state() == ERROR` → `handleDecodeError(cur)` 返回。
6. **`:533-537` 失败分支**：
   ```cpp
   if (m_audioDev->start() != 0) {
       onMusicPlayListError(ErrorCode::AudioDeviceStartFailed, "audio device start failed",
                            static_cast<int>(cur->index), cur->fileProperties.fullPath);
       return;
   }
   ```
7. `:538` `startConsumerThread()`；`:539` `updatePlayState(MusicPlayerState::PlayingState)`。

**`MusicPlayer::Impl::onMusicPlayListError()`（`:1254-1328`）**

- `:1257-1259` `isShuttingDown()` 直接返回；`:1260-1270` `index < 0` 走扫描汇总（只回调、不改状态）。
- `:1271` `m_switching.store(false)`；`:1272-1275` `LogPrintfWithTrace(Error, ..., "playlist error code=%d message=%s index=%d path=%s", ...)`。
- `:1276-1279` **`if (m_audioDev != nullptr) { m_audioDev->stop(); m_audioDev->close(); }`**——设备动作已在此发生。
- `:1280-1283` 先回调 `m_listener->onMusicPlayerError(code, detail, index, path, m_traceId)`（原因先于结果）。
- `:1286-1291` `canAutoSkip = shouldAutoSkipOnError() && GetErrorInfo(code).action == ErrorAction::SkipTrack`；`AudioDeviceStartFailed` 的 action 是 `StopPlayback`（`sdk/ErrorCode.cpp:81-84`）⇒ `canAutoSkip == false` ⇒ `updatePlayState(MusicPlayerState::StoppedState)` 后返回。
- `updatePlayState()`（`:1361-1376`）：以 `m_stateNotified && m_lastReportedState == state` 去重；首播失败时 `m_stateNotified == false` ⇒ **仍会发一次 `onMusicPlayerStateChanged(StoppedState)`**（注释 `:1367-1368` 明言「首播即失败……仍要通知一次」）。
- `:1295-1327` auto-skip 分支：本路径不可达（action 非 SkipTrack）。

**`_stop()` / `_releaseAudio()`（`:559-588`）**

- `_stop()`：取 `m_curMusicProperties`（空则日志返回）→ `stopConsumerThread()` → `_releaseAudio()` → `updatePlayState(StoppedState)`。
- `_releaseAudio()`：`m_musicList->stopCurrentTask()`（`MusicPlayList.cpp:1448-1470`：`cancelPendingSwitch()` → `joinRetiredTask()` → 锁内 `task.swap(m_currentTask)` → 锁外 `task->decoder->stop()`（join）→ `decoder.reset()` → `ring.reset()`）；`m_audioDev->clearQueue(); m_audioDev->stop(); m_audioDev->close();`（`:583-587`）。
- 析构 `~Impl` 亦调 `_releaseAudio()`（`:232-234`）。

**`MusicPlayList::startCurrentTask()` / `stopCurrentTask()` / 任务构建**

- `startCurrentTask()`（`sdk/MusicPlayList.cpp:1428-1446`）：`m_currentTask != nullptr && trackUid == current->uid && decoder != nullptr && state != IDLE && state != ERROR` → 直接返回 `true`（沿用旧任务，注释：暂停后恢复 / 重复 play 不扔已缓冲 PCM）；否则 `replacePlaybackTask(current)`。
- `replacePlaybackTask()`（`:1528-1553`）：`extractor == nullptr` → `reportError(ExtractorInitFailed,...)` 返回 false；`SourceLease lease(...)`，无效 → `reportPlaybackOpenFailure` 返回 false；否则 `installSwitchTask`。
- `installSwitchTask()`（`:1555-1600`）：`joinRetiredTask()` → `retireCurrentTask()`（旧任务只 `requestStop()` 不 join，移入单槽 `m_retiredTask`，`:1472-1492`）→ 新建 `AudioRingBuffer(kDefaultCapacity)`（`kDefaultCapacity = 262144`，256 KB，`sdk/utils/AudioRingBuffer.h:18`）与 `AudioStreamDecoder(ring.get(), m_devSpec)` → `decoder->start(extractor)`，失败或立即 `ERROR` 则 `decoder->stop()` 返回 false（旧任务已退役、当前任务槽为空）→ 构造 `PlaybackTask`（`sdk/MusicPlayList.h:128-155`：`owner`、`lease`、`ring`、`decoder`、`trackUid`）→ 锁内 `m_currentTask = task`。
- `PlaybackTask` 字段/析构序：`owner`（MusicPropertiesPtr 保活 extractor）→ `lease`（SourceLease，析构在 decoder 之后）→ `ring` → `decoder` → `trackUid`（`MusicPlayList.h:140-154`）；`decoder` 先于 `ring` / `lease` 析构。

**`AudioDevice::Impl::start()` / `stop()` / `close()`（`sdk/audio/device/AudioDevice.cpp`）**

- `Impl::open()`（`:109-127`）：`m_isOpen` 已 true → 返回 −1；`SDL_OpenAudioDevice` 失败（`m_deviceID == 0`）→ 返回 −1（`m_isOpen` 保持 false）；成功置 `m_isOpen = true`。
- `Impl::start()`（`:147-161`）：
  - `if (!m_isOpen) { LOG_ERROR("Audio device is not open"); return -1; }`——**唯一失败条件**；
  - `if (m_isStart) return 0;`——**幂等成功**（注释 `:149-150`：播放中重复 `play()` 走到这里不得报 `AudioDeviceStartFailed`，既有幂等判据依赖）；
  - `SDL_PauseAudioDevice(m_deviceID, 0); m_isStart = true; return 0;`——`SDL_PauseAudioDevice` 返回 `void`，无 SDL 级失败。
- `Impl::stop()`（`:163-171`）：`if (!m_isStart || !m_isOpen) { LOG_ERROR("Audio device is not start or not open"); return; }`；否则 `SDL_PauseAudioDevice(m_deviceID, 1); m_isStart = false;`（无返回值，`AudioDevice::stop()` 包装恒返回 0，`:332-336`）。
- `Impl::close()`（`:129-140`）：`!m_isOpen` → `LOG_ERROR("Audio device is not open")` 返回；否则 `SDL_CloseAudioDevice(m_deviceID); m_deviceID = 0; m_isOpen = false;`。
- `Impl::write()`（`:173-183`）：`!m_isOpen || m_deviceID == 0` → 返回 −1；否则 `SDL_QueueAudio`。`getQueuedBytes()`（`:185-191`）：`!m_isOpen || m_deviceID == 0` → 0。`clearQueue()`（`:193-198`）：`m_isOpen && m_deviceID != 0` 才 `SDL_ClearQueuedAudio`。
- 公开包装：`AudioDevice::close()`（`:316-320`）恒返回 0；`isOpen()` 转发 `Impl::isOpen()`（`:322-325`）；`start()` 转发 `Impl::start()`（`:327-330`）。
- 设备生命周期幂等判据：`test_audio_device_lifecycle.cpp:68-76`「start without open is safe」`CHECK(device.start() == -1); CHECK(!device.isOpen());`；`IAudioDevice.h:29-30` 注释写「重复 start 视为失败」与实现（幂等 0）不一致，已在 `docs/research/audio-device-injection-facts.md:110` 登记为文档漂移。

**`AudioDeviceDouble`（`sdk/test/mocks/AudioDeviceDouble.hpp`）**

- `failStartAtCall(size_t ordinal)`（`:30`）：一次性脚本（第 `ordinal` 次 `start()` 返回 −1，其余转发内层）。
- `start()`（`:67-74`）：`m_startCalls.fetch_add(1)+1` → `consumeOnce(m_startFailAt, ordinal)` 命中返回 −1（**不转发内层**，内层 `m_isStart` 保持 false）；否则 `m_inner->start()`。
- `close()`（`:59-63`）：先 `resetScript()`（清 `m_openFailSwitch` / `m_openFailAt` / `m_startFailAt` / `m_writeFailAt` / `m_zeroWriteFailAt`，`:117-124`）再转发内层 `close()`。
- `isOpen()`（`:65`）转发内层；计数 `openCalls()` / `startCalls()` / `writeCalls()` / `zeroWriteCalls()`（`:35-38`）。

**C3 用例（`sdk/test/unit/test_player_integration.cpp:1589-1624`，套件 `MusicPlayer Interactive Paths`）**

- 夹具：`TempMediaDir("startfail")` + `makeSilentWavBytes(8)` 单曲；`MockMusicPlayerListener`；`MusicPlayer player(&listener, "./log")`；`addMusicDir` 等 `getMusicCount()==1`（5 s 守卫，失败 `skipCase`）。
- 注入：`AudioDeviceDouble(innerDevice)` + `failStartAtCall(1)` + `REQUIRE(player.setAudioDeviceForTest(deviceDouble))`。
- 动作：`player.play()`（异步进 WorkQueue 执行 `_play()`）；`waitFor(listener.error_count > 0, 3000)`；读 `stateAtRead = player.state()`；`player.stop()`。
- 断言：`reported`、`last_error_code == AudioDeviceStartFailed`、`stateAtRead == StoppedState`、`startCalls() == 1`。
- 注释 `:1589`：「C3：start 失败上报错误码且不进入 Playing；**不断言清理（规格 §7.2 边界）**」。

**规格 / ADR 登记**

- `doc/buffering-switching-spec.md:309`：「`start()` 失败的边界：判据只断言『错误码上报 + 未进 `PlayingState`』，不断言清理；失败后设备仍 open、解码任务仍 start，清理语义不在本规格范围内。」
- 同文件 `:311`「更正（2026-11-21，实跑核对）」：「上段『失败后设备仍 open』不成立——`onMusicPlayListError()` 在上报前已经 `stop()` 并 `close()` 设备；**仍成立的是『解码任务未回收』**。判据口径不变。」
- `docs/adr/0011-device-double-and-injection-surface.md:39`：「`start()` 失败的边界：只断言『上报 + 未进 `PlayingState`』，不断言清理。失败后设备仍 open、解码任务仍 start，清理语义另开票，不在本决策内。」（该句为决策时点表述，`buffering-switching-spec.md:311` 已更正设备半边。）
- ADR 0011 判据表（`:35-41`）start 失败行：「2 s 内上报 `AudioDeviceStartFailed`，`state() == StoppedState`；真实 `start()` 恒 0 ⇒ 去掉脚本必红」。
- 相关先例：#341（`docs/research/audio-device-injection-facts.md`）结论「不需要新增任何接缝」；`AudioDeviceDouble` 直接包真实 `AudioDevice`；#276 裁决「播放期重开失败：`acquire()` 失败不得 `start()`、不改状态、不退役旧任务」（PR #283）；#356 更正 `start()` 未 open 返回 −1（`buffering-switching-spec.md:378-380`、`:68`）。

### 2.2 失败瞬间的状态（`_play()` 在 `m_audioDev->start()` 返回 −1 时，按源码逐步）

| 维度 | 状态 / 行为 | 证据 |
|---|---|---|
| 设备 `isOpen` | 失败瞬间（`onMusicPlayListError` 进入前）：`true`（open 已成功）；返回后：`false`（`close()` 已执行） | `MusicPlayer.cpp:518-522`、`:1276-1279`；`AudioDevice.cpp:129-140` |
| 设备 `m_isStart` | `false`：`AudioDeviceDouble::start()` 直接返回 −1 未转发内层；真实 `Impl::start()` 仅在 `SDL_PauseAudioDevice` 后置 true | `AudioDeviceDouble.hpp:67-74`；`AudioDevice.cpp:147-161` |
| 设备 `m_deviceID` / SDL 队列 | `close()` 调 `SDL_CloseAudioDevice(m_deviceID)` 并置 `m_deviceID = 0`（SDL 设备销毁，队列随之释放）；**未调 `clearQueue()`**（`getQueuedBytes()` 因 `!m_isOpen` 返回 0） | `AudioDevice.cpp:135-139`、`:185-198` |
| `stop()` 日志副作用 | `onMusicPlayListError` 先调 `m_audioDev->stop()`：此时 `m_isStart == false` ⇒ `Impl::stop()` 走早退并 `LOG_ERROR("Audio device is not start or not open")`；随后 `close()` 正常关闭 | `AudioDevice.cpp:163-168`；`MusicPlayer.cpp:1276-1279` |
| 消费线程 | **未启动**：`startConsumerThread()` 在 `:538`，失败分支 `:536` 已 return；无 10 ms 消费拍、无 `write()`、`deviceWriteFailures` / `silenceFills` 不增 | `MusicPlayer.cpp:533-539` |
| 解码任务 `currentTask` | **仍存在**：`startCurrentTask()` 在 `:506` 已成功建任务并写入 `m_currentTask`（`MusicPlayList.cpp:1585-1590`）；`onMusicPlayListError` 不调 `stopCurrentTask()` / `retireCurrentTask()` | `MusicPlayer.cpp:506`、`:1254-1328` |
| 解码线程 | **仍存活**：`decoder->start(extractor)` 已起线程；无消费者 ⇒ ring 写满后停在背压分支 `if (availableWrite < ...) { sleep 1ms; continue; }`，循环顶部每拍查 `m_stopRequest`；线程不退出、不报错 | `MusicPlayList.cpp:1572-1583`；`AudioStreamDecoder.cpp:1119-1134` |
| ring / lease / extractor | 任务持有 `ring`（256 KB，已含 prefill 及后续 PCM）、`decoder`、`lease`（数据源租约）、`owner`（extractor 保活）；`decoder` 状态 `DECODING`（非 `IDLE` / `ERROR`） | `MusicPlayList.h:128-155`；`AudioStreamDecoder.cpp:1119-1134` |
| `m_prefillWaitedTask` | 弱引用仍指向该任务（`waitForPrefill` 在 `:526` 已设置）；任务活着 ⇒ 下一次 `play()` 的 `waitForPrefill` 命中 `m_prefillWaitedTask.lock() == task` 返回 `Reached`，**跳过 300 ms 门槛等待** | `MusicPlayer.cpp:525-526`、`:865-878` |
| 播放器状态 | `StoppedState`：`onMusicPlayListError` → `canAutoSkip == false`（action=`StopPlayback`）→ `updatePlayState(StoppedState)`；首播时 `m_stateNotified == false` ⇒ 发出一次 `onMusicPlayerStateChanged(StoppedState)`（即使 `m_state` 原本就是 Stopped） | `MusicPlayer.cpp:1286-1291`、`:1361-1376`；`ErrorCode.cpp:81-84` |
| 错误回调与 trace | 同步序（在 WorkQueue 线程）：`LogPrintfWithTrace(Error, "playlist error code=... message=... index=... path=...")` → `onMusicPlayerError(AudioDeviceStartFailed, "audio device start failed", index, fullPath, m_traceId)` → `onMusicPlayerStateChanged(StoppedState)`；traceId 为 `play()` 时 `bumpTraceId("play")` 后的值（`m_state == StoppedState` 触发） | `MusicPlayer.cpp:484-489`、`:1272-1283`、`:1290` |
| `m_musicList` 失败记账 | **不记账**：`onMusicPlayListError` 不调 `markTrackFailed(uid)`（对照 `handleDecodeError` 在 `:1078` 调 `markTrackFailed(cur->uid)`）；`m_skipFailures` 只在 auto-skip 分支 `:1295` 递增，本路径不增；`m_switching` 置 false；曲目仍可被 `skipToNextPlayable()` 选中 | `MusicPlayer.cpp:1254-1328`、`:1055-1118`；`MusicPlayList.cpp:822-834` |
| 设备替身脚本 | `AudioDeviceDouble::close()` 先 `resetScript()`，故 `failStartAtCall(1)` 脚本在失败收尾时已清零；`startCalls()` 保持 1 | `AudioDeviceDouble.hpp:59-63`、`:117-124`；C3 `:1623` |
| 后续 `play()` 行为（现状） | `play()` → `clearFailedTracks()` → `_play()`：`startCurrentTask()` 命中「同 uid 且 decoder 非 IDLE/ERROR」→ 复用旧任务（不重建、不重开 extractor）；`!isOpen()` 为 true → `open()` 再开设备；`waitForPrefill` 因 `m_prefillWaitedTask` 命中直接 `Reached`；`start()` 再调（一次性脚本已复位）→ 成功则 `startConsumerThread()` + `PlayingState`。即现状下重试可成功、但沿用失败前的旧任务与旧 ring | `MusicPlayer.cpp:480-540`、`:857-880`；`MusicPlayList.cpp:1428-1446` |
| 后续 `stop()` 行为（现状） | `_stop()` → `stopConsumerThread()`（未启动则无操作）→ `_releaseAudio()`：`stopCurrentTask()` 回收并 join 解码线程（背压分支每 1 ms 回环顶部查 `m_stopRequest`，毫秒级退出）→ `clearQueue()`（`!isOpen` 跳过）→ `stop()`（`!m_isStart` 日志早退）→ `close()`（`!m_isOpen` 日志早退）；`updatePlayState(StoppedState)` 因已通知过去重；公开返回均 0 | `MusicPlayer.cpp:559-588`、`:1361-1376`；`MusicPlayList.cpp:1448-1470`；`AudioDevice.cpp:163-171`、`:129-140` |
| 真实 SDL 路径可达性 | 真实 `AudioDevice::Impl::start()` 只在 `!m_isOpen` 时失败；`_play()` 在 `start()` 前刚保证 `isOpen()` 为 true（`:518-522`），同一 WorkQueue 线程无并发关闭 ⇒ **真实设备在 `_play()` 内触发 `AudioDeviceStartFailed` 的路径实际不可达**（除非自定义 `IAudioDevice` 或外部并发 close）；dummy 驱动下 `SDL_PauseAudioDevice` 无返回值，亦无 SDL 层失败 | `AudioDevice.cpp:147-161`；`MusicPlayer.cpp:518-537`；`audio-device-injection-facts.md:52`、`:78-91` |

### 2.3 候选清理语义（只列选项、改动面、风险与影响）

**候选 ① 维持现状并显式登记（零生产改动）**

- 语义：失败后设备已被 `onMusicPlayListError` `stop()` + `close()`；解码任务 / 线程 / ring / lease 保留到下一次 `play()` 复用或 `stop()` / 切歌 / 析构回收。在 ADR 0011 / `doc/buffering-switching-spec.md` §7.2 末尾纯新增注记登记「设备半边已清理（`:311` 更正），任务半边显式维持」，附重开条件（如真实 `start()` 出现可达失败面、或任务保活被观测到资源问题）。
- 改动面：零代码；纯新增文档注记；C3 原样（可加「不断言清理」注释已有）。
- 对既有断言影响：C3 四项断言全不变；C2 / C1 无关；`AudioDevice::start()` 幂等语义不变；`stop()` 幂等不变。
- 风险：失败后 `state()==StoppedState` 但后台仍有解码线程与 256 KB ring + 数据源租约（`owner` / `lease`）存活；若调用方不 `play()` / `stop()` 直接长期持有 player，线程持续 1 ms 轮询（背压分支 `sleep_for(1ms)`）直到下次控制命令或析构；`m_prefillWaitedTask` 命中使下次 `play()` 跳过门槛（ring 已有旧 PCM，语义上等价「缓冲不白扔」，但失败前解码可能已把整首短文件读完）；`next()` 等切歌会 `retireCurrentTask` 回收，无泄漏到进程结束（析构 `_releaseAudio` 兜底）。

**候选 ② 仅停解码任务（在 `_play()` start 失败分支显式 `m_musicList->stopCurrentTask()`，设备收尾沿用 `onMusicPlayListError`）**

- 语义：start 失败时先回收任务（停线程 + join + 清 `m_currentTask` + 释放 ring / decoder / lease / owner），再走既有 `onMusicPlayListError`（`stop()` 日志早退 + `close()` + error 回调 + `StoppedState`）。失败后 `currentTask() == nullptr`、`m_prefillWaitedTask` 弱引用过期、无后台线程。
- 改动面：`MusicPlayer.cpp:533-537` 一处（约 1–2 行，例：在 `onMusicPlayListError(...)` 前或后调用 `m_musicList->stopCurrentTask()`——注意 `onMusicPlayListError` 返回后分支即 `return`，必须在其之前或改为显式收尾；若在其之前调，设备 `stop()` 仍会在 `onMusicPlayListError` 里执行；若想避免 `stop()` 的早退错误日志则需额外顺序设计，见候选 ③）。不动公开头 / ABI / `PlayerCommandPort` / `AppUiPorts` / `AudioDevice::start()`；`stopCurrentTask()` 已存在且为 `MusicPlayList` 公开方法（`MusicPlayList.h`），无新接口。
- 对既有断言 / 幂等影响：C3 的 `reported` / 错误码 / `StoppedState` / `startCalls()==1` 全部不变（error → state 序不变；`startCalls()` 不受 `stopCurrentTask` 影响）；C2 无关；C1 无关；后续 `stop()`：`stopCurrentTask()` 空任务直接返回（`MusicPlayList.cpp:1457-1461`），`_releaseAudio` 其余动作幂等，`AudioDevice::start()` 幂等语义不变；下次 `play()`：`startCurrentTask()` 重建任务（`replacePlaybackTask` 重新 `SourceLease` / 新 ring / 新 decoder），`m_prefillWaitedTask` 已过期 ⇒ 重新等门槛。
- 风险：
  - **线程 / 锁序**：`stopCurrentTask()` 在 WorkQueue 线程调用（与 `_stop()` 同一线程同一函数），内部 `m_taskMutex` 只保护 `m_currentTask` 交换，`decoder->stop()` 的 join 在锁外执行（`MusicPlayList.cpp:1452-1470`），无锁序反转；解码线程此时处于背压 1 ms 轮询（每拍查 `m_stopRequest`）或短文件已退出，join 为毫秒级；但若 extractor 是 LIVE/网络源且解码线程卡在网络读，`decoder->stop()` 设 `m_stopRequest` + `m_abortDecode`，由 `rw_timeout=3 s` / interrupt 打断，WorkQueue 控制线程最多被阻塞至该上界（与既有 `_stop()` 相同，不新增上界）。
  - 与 `_play()` 内 `gateTask` 局部 `PlaybackTaskPtr`：`stopCurrentTask()` 后 `gateTask` 仍持有 shared_ptr 直到 `_play()` 返回，但 `onMusicPlayListError` 不再使用它；无 UAF。
  - 失败后重试语义变化：`play()` 重试变成「重建任务 + 重新 open extractor」，比现状重（但更接近 `_stop()` 后重播的语义）；若源已被删/改，失败会转移到 `startCurrentTask()` 的 `reportPlaybackOpenFailure`（#276 路径），错误码从 `AudioDeviceStartFailed` 变成 `FileOpenFailed`——仅在「设备失败 + 同时源消失」的复合场景出现。
  - 设备 `stop()` 的早退 `LOG_ERROR` 仍在（候选 ② 不改 `onMusicPlayListError`）。

**候选 ③ 在 `_play()` start 失败分支做独立完整收尾（停任务 + 清队列 + 停设备 + 关设备 + 上报，绕过或调整 `onMusicPlayListError` 的设备动作）**

- 语义：把设备收尾与任务收尾放在同一分支内按「先停任务（join 解码线程）→ 再清设备队列 / stop / close → 再错误回调 → 再状态」执行；`onMusicPlayListError` 维持原样供其他调用者使用，或为该分支提供不重复停 / 关的路径（例如分支内自行完成设备动作后只做日志 / 回调 / 状态，或抽一个私有辅助函数）。
- 改动面：大于 ②——需改动 `MusicPlayer.cpp:533-537`，并可能要改 `onMusicPlayListError` 的签名 / 拆内部函数（`MusicPlayer::Impl` 私有成员，不触公开头 / ABI；但改动面与回归面大于 ②）；`clearQueue()` 在已 close 设备上无操作（`AudioDevice.cpp:195`），需在 `close()` 之前调用才有意义；`markTrackFailed(uid)` 若加入则影响 `skipToNextPlayable` 与 auto-skip 候选选择（当前 action=`StopPlayback` 不跳轨，但 `next()` / 补位会跳过该曲）。
- 对既有断言 / 幂等影响：C3 四项断言仍可保持；若改变 `onMusicPlayListError` 的 `stop()`/`close()` 调用顺序或省略，需核对 `AudioDeviceOpenFailed` 路径（同一函数被 `:519` 复用，且 #276 语义要求 playlist 重开失败不动设备/不退役旧任务）与既有 `destructing right after stop does not close the device twice`（`test_player_integration.cpp:594`）等生命周期用例；`stop()` 幂等 / 双关保护不变的前提是不新增第二条 close 路径。
- 风险：最大改动面与回归面；`markTrackFailed` 改变「同一首曲目下次是否可播 / 是否被跳过」语义，属契约变化而非清理；`clearQueue` 在无消费者、队列本已空时无实际收益（队列从未写入，`:538` 未起消费线程）；易与 `onMusicPlayListError` 共享路径的其他失败面（open 失败 / playlist 错误）发生语义耦合；线程 / 锁序风险同候选 ②（先停任务再关设备更直观，但 `AudioDevice` 无锁，且消费线程未启动，不存在与消费拍并发 `write()` 的问题）。

**候选 ④（变体，供对照）在 `onMusicPlayListError` 统一加 `stopCurrentTask()`**

- 语义：所有带 `index >= 0` 的 playlist 错误都回收当前任务。
- 风险：**与 #276 裁决冲突**——`reportPlaybackOpenFailure`（`MusicPlayList.cpp:1844-1866`）与 `reportError` 路径在播放期重开失败时要求「旧任务未被退役、当前曲目继续播、设备队列不清空」（`MusicPlayer.cpp:1198-1202` 注释、`MusicPlayList.cpp:1555-1563`）；`onMusicPlayListError` 同时服务 `AudioDeviceOpenFailed`（`:519`）与 playlist 扫描/重开错误，统一加回收会破坏该语义。仅作对照列出，不作为最小改动候选。

### 2.4 最小生产改动面与测试落点候选（只列选项）

- 若裁 ①：生产零改动；测试零新增（或仅文档注记）。
- 若裁 ②：生产改动限 `MusicPlayer::Impl::_play()` 的 start 失败分支（`sdk/MusicPlayer.cpp:533-537`，1–2 行）；不改 `AudioDevice.cpp` / `AudioDeviceDouble.hpp` / 公开头。测试落点候选：
  - **扩展 C3**（`test_player_integration.cpp:1590`）：在 `player.stop()` 之前增加断言——如 `deviceDouble->isOpen() == false`（设备已关）、`player.currentTaskForTest()` / 既有读出口是否可观测「无当前任务」（需核对 `MusicPlayer` 是否已有任务读出口；当前公开测试出口只有 `retiredTaskExpiredForTest()`，`MusicPlayer.cpp:457-461`，**无 currentTask 读出口**；可观测替代：失败后再次 `play()` 的行为、`metricsForTest()`、或 `next()`/`stop()` 无异常；若需直接断言 `currentTask()==nullptr` 需新增 `ForTest` 读出口——ADR 0010 纪律下属新增读数出口，须裁决）。
  - **新增用例**（同套件 `MusicPlayer Interactive Paths`，不新增 ctest 目标）：① 失败后 `stop()` 幂等 / 再次 `stop()` 不崩、设备保持 closed；② 失败后再次 `play()`（`failStartAtCall(1)` 一次性脚本已复位）应成功进 `PlayingState` 且 `startCalls()==2`（候选 ② 下任务重建、`openCalls` 增；现状下复用旧任务，`openCalls` 也增但 prefill 跳过——行为差异可作判别点）；③ 失败后 `state()==StoppedState`、`error_count==1`、错误码不变。
  - 变异必红点：删 `stopCurrentTask()` 调用 ⇒ 若判据是「失败后再次 `play()` 重新走 prefill / 重建任务」或「`currentTask` 读出口为空」则红；只断言错误码 / 状态则**不会**因删清理而红（C3 现状即如此）。
- 若裁 ③：生产改动面扩至 `onMusicPlayListError` 内部结构；测试落点同上并需回归 `MusicPlayer Error Handling`（open 失败 / playlist 错误序）与 `destructing right after stop does not close the device twice`。

---

## 3. 约束核对

- **硬不变量**（本次实跑 `PYTHONUTF8=1 python scripts/audit_invariants.py --ctest`，exit 0，末行「全部一致」）：
  - §9.7.2 判据 id 唯一 115；最新计数陈述 115 = 102/10/3；表展开实测 115 = 102/10/3（出处 `doc/app-ui-spec.md:1896`）。
  - 锚点 `kAnchors` 39；命令口 `PlayerCommandPort` 22；`SOUNDBRIDGE_ABI_VERSION` 2（`version.h` ↔ `doc/error-and-instrumentation-spec.md:213`）；`AppUiPorts` 字段 4。
  - 工厂注册表扩展名 19；`defaultExtractorMap` 18；覆盖度矩阵 24 行 / 18 扩展名；扫描白名单 ⊆ 工厂注册表（只进注册表不进白名单：`.m3u8`）。
  - `ctest` 目标 15（全部 `sdk_` 前缀）；TIMEOUT：legacy + badinput = 60 / unit + streaming + interaction = 180 / app_ui = 120；`SB_MEDIA_DIR` 注入目标 9；`sdk_app_ui_tests` 环境 `QT_QPA_PLATFORM=offscreen + SDL_AUDIODRIVER=dummy`。
  - BadInput 55 例 / 400 断言（基线来自地图 #622 起图注记与 `doc/live-source-spec.md:429-439` 时点注记；本次未跑构建，未复测用例/断言实跑数）。
- **不新增 ctest 目标**：`sdk/test/CMakeLists.txt:289-316` `LiveSmoke` 只注册可执行、不 `add_test`；任何新判据落 `test_live_source.cpp`（编进 `UnitTests`，属 `sdk_unit_tests`）或 `test_player_integration.cpp`（属 `sdk_interaction_tests`）均不新增目标。
- **文档不动约束**：`GLOSSARY.md` 一字不动；`doc/live-source-spec.md` / `doc/buffering-switching-spec.md` 既有行一字不动（只允许纯新增注记）；`docs/research/*` 历史快照不回填；不新增 ADR（必要时既有 ADR 末尾纯新增注记）；`scripts/audit_invariants.py` / `cmake/` / `sdk/3rdparty` / `scripts/` / workflow 不动（地图 #622 范围与形态）。
- **可引用先例**：
  - #162 判据补齐提交 `ab5be374d`（6 文件 +249 −5，零规格改动，双端 CI success attempt 1；#161 收口 / 口径更正 comment 同批）。
  - #276（PR #283）：播放期重开失败——`acquire()` 失败不得 `start()`、任务不得进 `m_currentTask`、不改状态、不退役旧任务；`onMusicPlayListError` 的「只上报不动设备/状态/队列」注释（`MusicPlayer.cpp:1198-1202`）是候选 ④ 的冲突依据。
  - #341：`AudioDevice` 可注入面与失败构造能力研究（`docs/research/audio-device-injection-facts.md`，分支 `research/audio-device-injection-facts` `f12c60196`）：12 例判定可判 7 / 弱判 3 / 假绿 2，零新接缝，`AudioDeviceDouble` 包真实设备；登记 `IAudioDevice.h` / ADR 0010 / ADR 0011 行号漂移。
  - ADR 0010（`docs/adr/0010-test-injection-seams-and-criteria.md`）：注入缝纪律，例外仅 `FileSource::setReadDelayForTest()`；ADR 0011（`docs/adr/0011-device-double-and-injection-surface.md`）：`IAudioDevice` + 装饰器替身 + 一次性脚本 + `start()` 失败边界（`:39`）+ 2026-12-17 #584 补记 + 2026-12-18 #609 补记（`AudioMocks.hpp` 已删）。
  - #356 更正：`AudioDevice::start()` 未 open 返回 −1、重复 start 幂等返回 0（`buffering-switching-spec.md:68`）。

---

## 4. 验证命令与结果（本次只读取证）

| 命令 | 结果 |
|---|---|
| `git status --short`；`git log -1 --oneline` | 起点干净；`36477ed74 Merge pull request #621 ...` |
| `HTTP_PROXY= HTTPS_PROXY= gh issue view 623` / `161` / `162` / `276` / `341` / `622` / `624` / `625` | 已读取票面与全部评论（本文 §1.1、§3 引用） |
| `grep -rn "MockHlsServer\|emitHlsLive" sdk/ --include=*.hpp --include=*.cpp --exclude-dir=3rdparty --exclude-dir=dist` | 仅 `sdk/test/unit/test_http_source.cpp:638` 注释命中 `MockHlsServer`；`emitHlsLive` 零命中 |
| `grep -rn "m3u8_hold\|max_reload\|live_start_index\|http_persistent\|http_multiple" sdk/extractor sdk/audio --include=*.cpp --include=*.h --include=*.hpp` | 零命中（项目未覆盖 hls 选项） |
| `PYTHONUTF8=1 python scripts/audit_invariants.py --ctest` | exit 0，「全部一致」（输出见 §3） |
| 源码只读：`hls.c` / `HlsExtractor.cpp` / `AudioStreamDecoder.cpp` / `HttpMocks.hpp` / `MusicPlayer.cpp` / `MusicPlayList.cpp` / `AudioDevice.cpp` / `AudioDeviceDouble.hpp` / `test_live_source.cpp` / `test_http_source.cpp` / `test_player_integration.cpp` / `LiveSmoke.cpp` / `CMakeLists.txt` | 行号与符号见各节 |
| 未做 | 未跑构建 / ctest / LiveSmoke；FFmpeg 冻结窗口行为为源码推演（§1.3 已标推断），未本机实测 |
