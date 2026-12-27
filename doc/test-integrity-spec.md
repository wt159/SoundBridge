# 测试完整性规格

> 来源：wayfinder 地图 [#338「地图：测试完整性补齐」](https://github.com/wt159/SoundBridge/issues/338)，
> 由 #339–#348 十张票（四张取证 + 五张裁决 + 一张收口）的决策折叠而成。2026-11-29 收口。
>
> **本文件是规格，不是实现。** 用例改造、文档改写、CI 注入一律走图外执行票（§10）；本文件只裁「什么算补齐、怎么判、哪些永久不判」。
> 术语以 [`GLOSSARY.md`](../GLOSSARY.md) 为准。事实基线见 `docs/research/` 下四份取证（时点快照，冲突以源码与本规格为准）。

## 1. 目的地与范围

### 1.1 基线

- `master @ 7912e9aaf`，2026-11-29。
- 30 个 doctest 文件 / 670 用例 / 3100+ 断言 / 15 个 ctest 目标。体量数字来自 2026-11-29 的只读盘点（`TEST_CASE` 与 `CHECK`/`REQUIRE` 系列宏计数），只说明规模，**不作门禁**。
- 旧框架 `TestSdkSuite.cpp`：9 个 `test_*` 函数 / 131 处 `check()` 调用点，不进 doctest 计数（处置见 §11.8）。`grep -c "check("` 得 132，多出的 1 处是函数定义行自身。
- 参考点：`#334` 根修（PR #337，`fc936578f`）把 mock 回调的发布序改为「锁内先入列、再写标量与计数」，并以 `test_mock_publish_order.cpp`（10 例）把该窗口变成可判。

> **2026-12-16 #568 时点注记**：上列 670 例 / 30 文件是 2026-11-29 基准；2026-12-16 现值为 doctest **702 例 / 32 文件 / 3292 处断言宏**（新增 `test_file_search.cpp`、`test_log_housekeeping.cpp` 等，详见 §8.3 与 §11 第 8 条的 #568 注记）。仅规模声明，**不作门禁**；两套计数体系分开报的规则见 §8.3 的 #568 注记。

### 1.2 五个家族

| 家族 | 问题 | 本规格 |
|---|---|---|
| **A 判据可信度** | 同一判据的两个量来自不同源，门控通过不代表断言量就位 | §3 |
| **B 静默跳过** | 素材或能力缺失时裸 `return`，失败被当成通过 | §4 |
| **C 零断言** | 用例只调用、不断言，或断言恒真 | §5 |
| **D 取证强度** | 判据从未红过，无法证明有区分力 | §6 |
| **F 覆盖率口径** | 门禁阈值与实测数字在代码和文档间互相矛盾 | §7 |

### 1.3 不在本规格内

- **E 家族：永久人工判据**。`UI-E2` 呈现半边、`UI-V3`、`UI-P4`（`doc/app-ui-spec.md` §9.7.5）、真机慢盘 ≤300 ms（`doc/observability-contract.md:196`）、`LiveSmoke` 不注册 `add_test`。理由：#94 / #104 已有永久裁决，重开即推翻旧裁决。
- **把覆盖率数字拉高**。门禁 33% 贴地板是覆盖面问题，不是用例完整性问题；本规格只统一口径。
- **改生产行为**。包括给 `AudioDevice::write` 加 null 守卫（见 §5.1 #8 与 §5.5）。
- **`TestSdkSuite` 迁入 doctest**（见 §11.8，出图候选）。

## 2. 术语

| 术语 | 定义 |
|---|---|
| **假绿** | 断言通过，但被测行为错误时它也不会失败（无区分力）。 |
| **假红** | 被测行为正确，但因判据自身缺陷（读序、跨源、猜下标）而失败。 |
| **静默跳过** | 守卫条件成立后直接 `return`，不打印、不计数、不判失败。 |
| **零断言** | 一个 `TEST_CASE` 内没有任何可失败的断言，或断言恒真。 |
| **同源** | 同一断言涉及的两个量由同一把锁保护、从同一份存储派生，或存在明确的 happens-before。 |
| **门控量 / 断言量** | `waitFor(pred)` 里 `pred` 读的量 / `pred` 通过后 `CHECK` 读的量。 |
| **能红变异点** | 一处具体的源码改动，改后指定判据必然失败（§6.3）。 |
| **弱判** | 有断言但可观测面极窄（如只能断 `isOpen()`），分辨力接近 0。 |
| **环境能力缺口** | 依赖 CI 不具备的物理能力（真实声卡、特定 CWD），无法用合成资产替代。 |

## 3. A 判据可信度：同源规则 T1–T4

### 3.1 规则正文

四条都是**评审可驳回**的硬规则，适用于新增用例与任何改动判据的用例。

| 编号 | 条文 | 违规形态（可 grep） | 合规写法 |
|---|---|---|---|
| **A-T1 有序** | `waitFor(pred)` 的门控量不得晚于其后断言读的量发布；否则断言量必须进 `waitFor`。 | `waitFor` 闭包里出现 `_count` / `count`，其后 10 行内的 `CHECK` 读 `last_` / `back()` / `size()`。 | 把断言量也放进 `waitFor`，或读同一快照。 |
| **A-T2 单快照** | 同一断言组里对同一容器的多个投影（`size()` / `back()` / `front()` / `[i]`）必须来自同一次拷贝。 | 相邻两行各自调用一次 `snapshotXxx()`，再分别断 `.size()` 与 `.back()`。 | `auto v = snapshot(); CHECK(v.size() == n); CHECK(v.back() == k);` |
| **A-T3 不互证** | 计数只与计数比、内容只与内容比；跨类比较必须显式声明派生关系且取自同一快照。 | 同一断言组里 `*_count` 与 `sequence().size()` 并列。 | `auto s = seq(); CHECK(cb.count == s.size());`（计数确为序列长度） |
| **A-T4 不猜** | 禁止用另一个量推断阶段或会话起点；禁止 `before + 1` / `size() - 1` 作为期望下标。 | `CHECK(player.getMusicCount() < 8, ...)`；`const int expected = size() - 1;` | 在状态 / 位置回调内取样；下标由被测 API 或同一快照的显式查询给出。 |

**为什么是四条而不是一条总则**：四类病形不同、违规写法不同、改法不同。合并成散文既不可 grep，也不可在 res 里直接引「本条违反 A-T2」。编号使裁决可追溯、评审可逐条核对。

**发布序事实（规则的安全边界）**：`MockPlayerCallbacks` 在锁内「先入列序列、再写标量、最后加计数」（`PlayerMocks.hpp:66-69`），`MockMusicPlayerListener` 各回调在同一把 `mutex` 内先 `store` 标量再 `fetch_add` 计数（`PlayerMocks.hpp:253-254`、`:261-262`、`:269-270`、`:277-278`）；`SwitchSession` 在 `CommitFinished` 的 `step` 内先经 `transitionTo(Phase::Idle)` 清 `m_pendingFlag` 再返回 `PublishSelection`（`SwitchSession.cpp:216`、`:22-27`），泵 `MusicPlayList::runSwitchPump` 在 `PublishSelection` 分支（`MusicPlayList.cpp:1589`）先调 `publishSelection` 发 TC（`:1602`，TC 落点 `:1673`）再按 `d.thenEmitSettlement` 调 `onPendingSwitchSettled`（`:1604-1605`）（旧 `MusicPlayList::commitSwitch` / `m_switchPending` 已删）；`player_impl.cpp:63` 先写 `m_position` 再回调（`:66`）。被断言的量都后发布时，「等门控量、读断言量」是安全的——这是 6 处存量判为无害的依据（§3.3）。

### 3.2 存量处置（5 个问题）

按「剩余窗口 × 后果」分级，**假红 + 数据竞争优先于假绿**。

| 编号 | 位置 | 病形 | 后果 | 批次 | 改法 |
|---|---|---|---|---|---|
| **S1** | `test_scan_thread.cpp:423-424` | `indexAtPlay`（标量）先读、`indexChangesAtPlay`（计数）后读，与发布序相反 | 假红：间隙内到达一次 TC 即 `:429 / :430` 必红 | 第一批 | 给 `MockMusicPlayerListener` 加只读 `indexSnapshot()`：持同一 `mutex` 读两个原子，返回 `{index, count}`，一次取快照断两项 |
| **S3** | `test_playlist_advance.cpp:176-177` | 谓词读 `advanceToNextTrack()` 返回值，断言读 `TestPlayListCallback::lastCurrentIndex`（**裸 int、无锁**，`:12`） | 假红 + 数据竞争：open 超 `kSwitchOpenWaitMs = 50` ms 走 Pending 时函数返回 true 而回调未发 | 第一批 | `lastCurrentIndex` 换 `std::atomic<int>`；断言前 `waitFor(lastCurrentIndex == 0)` |
| **S4** | `test_playlist_advance.cpp:314-315` | 同 S3，入口是 `skipToNextPlayable()` | 同 S3 | 第一批 | 同 S3，期望值 `== 1` |
| **S2** | `test_scan_thread.cpp:417` | 用 `getMusicCount() < 8` 猜「扫描未完成」，与 `state() == Playing` 无 happens-before | 假红：扫描恰在读数前完成 | 第二批 | 取样点移到 `onMusicPlayerStateChanged(Playing)` 回调内（`getMusicCount()` 是原子读，任何线程安全），记 `countAtPlay` 后断言 `countAtPlay < 8`；禁止在 `waitFor` 返回后另取读数 |
| **S5** | `test_player_integration.cpp:2250-2253` | AND 谓词把「计数单调」与「位置可追过旧值」两个方向相反的量绑在一起 | 假红：换曲归零时 `last_position > lastAfterRemove` 永不成立 | 第二批 | 以 `position_change_count` 为门控，`last_position` 只做单向断言（不等于旧值或不落后于旧值），拆成两条 |

两批都在图外执行票（§10 E-A1）；本规格只定改法边界，不写代码。

### 3.3 效力条款：6 处已判无害，冻结

下列 6 处**不得因本规则回头改**：

| 位置 | 为何无害 |
|---|---|
| `test_switch_pending.cpp:307/321/323`（用例 `pending switch commits via the control queue and publishes selection once`；`:321` 为 `waitFor` 内 `size()`、`:323` 为 `back()`） | `size()` 与 `back()` 来自同一 `vector`、同一把 `callback.mutex`（各经 `snapshotIndexes()` 拷贝），只是两次快照；漂移只能由「多发 TC」造成，此时红是对的 |
| `test_switch_pending.cpp:436/438`（用例 `a newer switch supersedes the pending one`） | 同形 |
| `test_switch_pending.cpp:508-509`（用例 `cancelling a seat-replacement pending re-seats a new current track`） | `waitFor` 内 `size()`（`:508`）与随后的 `switchPending()`（`:509`）不同源，但 `SwitchSession` 在返回 `PublishSelection` 前已由 `transitionTo` 把 `m_pendingFlag` 清为 false（`SwitchSession.cpp:216`、`:22-27`），泵 `MusicPlayList::runSwitchPump` 在 `:1602` 发 TC、`:1604-1605` 才发 settlement（`switchPending()` 读 `isPending()` 原子标志）⇒ 观察到新 TC 时 flag 必已 false |
| `test_player_integration.cpp:2236-2244` | 两个独立原子，但同回调内标量先写、计数后加 ⇒ 计数到 `+1` 时标量必已写 |
| `test_player_integration.cpp:1913-1930` | 序列与 `player.position()` 不同源，但适配器先写 `m_position` 再回调 ⇒ 序列有新元素时标量必不旧 |
| `test_player_integration.cpp:2554-2566` | 同一个 `error_count` 的两次读；第二读正是「不得连发两条」的判据 |

要动这 6 处必须先出新证据推翻上表；**不接受**「看起来像跨源」重审。

> 附注：`test_player_integration.cpp:2236-2244` 的 `==` 等值门控若一次到达 2 会超时（`docs/research/cross-source-residual-facts.md:27`），这是**门控写法**问题、不是跨源问题。本规格不授权改它；触碰该文件时按 A-T1 顺手改为 `>=`，并计入 §8.3。

### 3.4 落点与评审

- 正文唯一落点：本章。
- `doc/testing_arch_design.md` 新增 §4.5 指针注记（纯插入、不改既有行）。
- **反向判据**：新增或改判据的用例，评审按 A-T1–A-T4 驳回跨源写法；存量按 §3.2 两批处理，不做全仓重写。
- **接缝边界**：本规格内没有一处必须新增生产接缝。S1 的快照访问器加在测试替身 `sdk/test/mocks/PlayerMocks.hpp`；S2 用回调内取样。若执行证明两者都不可行，才允许按 `randomBagForTest()` 同款加只读 `...ForTest()`（默认零调用、只读、不新增公开能力位），并在票面写明「默认行为不变」的三条证明点（§5.2）。

## 4. B 静默跳过

### 4.1 机制（B-1）

把 `test_player_integration.cpp:78-107` 的本地实现提到公共头 `sdk/test/fixtures/SkipGuard.hpp`，全仓统一：

```cpp
// C++11：只能用 inline 函数 + 函数内静态计数器，不能用 inline 变量（C++17 才有）。
inline bool ciStrict();
inline void skipCase(const char *reason);
inline int  skippedCount();
```

| 场景 | 行为 |
|---|---|
| `CI` ∈ {`true`, `1`}，守卫命中 | `FAIL_CHECK("skip not allowed in CI: " << reason)` |
| 本地，守卫命中 | `printf("SKIP: %s\n", reason)`，`skippedCount()` 加一 |
| 进程退出 | `atexit` 打印 `skipped=N` |

`reason` 必须含「哪个 fixture / 哪个能力」。`test_player_integration.cpp` 的 126 处调用点迁移后语义不变。

### 4.2 三条素材规则

| 编号 | 规则 |
|---|---|
| **B-2 自造优先** | 新增用例**默认**用 `SyntheticWav.hpp` / `TempMediaDir.hpp` / `PatternPcmExtractor`；**禁止新增** `if (!fixture.exists(...)) return;`。确需真实容器的走 B-3。 |
| **B-3 真实容器** | 确需真实容器的，必须 `skipCase` + 注释 `// real-media: <format>`；不得裸 `return`。 |
| **B-4 环境登记** | 不可自造者必须 `skipCase` + 注释 `// env-dep: ENV-<n>`，并在 §4.4 登记。判定由测试 owner 在新增 / 改造时做，规格评审按表核对；`docs/research/*` 只作时点快照，**不作登记册**。 |

### 4.3 存量分批

141 处「守卫 + 静默返回」= 批 1（32）+ 批 2（22）+ 批 3（81）+ 批 4（6）。另 1 处（`test_playback_lifecycle.cpp:475`）已在 `FAIL_CHECK` 之后，不计。

| 批次 | 处数 | 文件（处数） | 动作 |
|---|---:|---|---|
| **批 1** | 32 | `test_playlist_advance` 16 / `test_random_bag` 12 / `test_playback_lifecycle` 3 / `test_player` 1 | 换合成 wav（`makeToneWavBytes`），零风险 |
| **批 2** | 22 | `test_bad_input` 13 / `test_stream_decoder` 6 / `test_streaming_budget` 2 / `test_extractor_isolated` 1 | 改 `TempMediaDir` + 合成 WAV |
| **批 3** | 81 | 真实容器（ape/flac/mp3/ogg/aac/m4a/asf/wma/amr/aiff/mkv） | 改 `skipCase`；`music/` 已入库 21 文件，预期不跳 |
| **批 4** | 6 | 见 §4.4 | `skipCase` + 登记 |

### 4.4 环境能力登记册

下表是**当前状态**（E-B5 / E-B6 落地后）。新增的不可自造依赖必须在此登记，代码注释写
`// env-dep: ENV-<n>` 指回条目。已消除的编号保留一行作审计痕迹，不再是活跃登记。

| 编号 | 位置 | 能力 | 能否消除 | 处置 |
|---|---|---|---|---|
| **ENV-1..3** | — | 真实音频设备 | **已消除**（#355） | 不再跳过：改为分支断言，设备不可用时判「返回 −1 且不留半开状态」（§5.1） |
| **ENV-4** | `test_bad_input.cpp:990` | 真实音频设备 | 否 | `skipCase("... (ENV-4)")`；CI 上命中即红（§4.5） |
| **ENV-5..6** | — | CWD=`sdk/test` + 签入的 PCM / AAC 素材 | **已消除**（#354） | ENV-5 改 `TempMediaDir` 自造 PCM；ENV-6 改为 `__FILE__` 推导的绝对路径 + `TempMediaDir` 落地，保留签入的真实 AAC 帧。**AAC 合成评估结论：不引入**——3rdparty 只分发 `avcodec-58.dll`（无 `ffmpeg.exe`），无法离线生成静态帧字节；在测试内用 avcodec 编码器造帧再交给同源 FFmpeg 解码器解属同源互证。两处均不再 `skipCase` |

> **2026-12-16 #567 注记（补登 ENV-7 与现状）**：`test_player_integration.cpp` 的 **29 处**设备能力 `skipCase`（`no usable audio device…` 27 处 + `device queue never accumulated…` 2 处）此前未入本表，现补登为 **ENV-7（设备能力运行时守卫族，29 处，`SDL_AUDIODRIVER=dummy` 下不命中）**。§4.4 现有的 `// env-dep: ENV-<n>` 代码注释约定当前 **0 命中**：本图**不做** 30 处注释回填，新写法自本注记起遵守；登记缺口不当作行为缺口。现状：ENV-1..3、ENV-5、ENV-6 已消除；仅 **ENV-4 活跃 1 处**（`test_bad_input.cpp:995`，原表 `:990` 已漂移；CI `SDL_AUDIODRIVER=dummy` 下推断不命中）；不引专用真实声卡 runner。

### 4.5 阶段门

`music/` 已随仓库下发（`git ls-files music` = 21，含 `music.wav`），所以「统一加严会打红五大文件」的前提**不成立**。但仍按「先转换、观察一轮、再严格」推进，因为 `fixture.exists()` 的语义是「`FileSource` 能打开」（`RealMediaFixture.hpp:98-105`），因编码路径不可用、非 ASCII 名编码退化、素材截断、读权限返回 false 时**应当红**。

1. 落公共头（行为等价，只打印）。
2. 每文件转换票必须带一次 CI 运行；变红 → 先补素材 / 登记，**不得**引入 `SB_SKIP_STRICT` 之类的宽松开关绕过。
3. 全仓转换完成后，`CI` 严格成为常态；`skipped=N` 基线写进执行票验收（不得高于基线）。

## 5. C 零断言

### 5.1 12 例逐条裁决（C-1）

对象：`sdk/test/unit/test_audio_device_lifecycle.cpp`（12 例 / 5 个 `CHECK`）。结论：**改判 7 / 弱判 3 / 契约修正 2**。

| # | 用例 | 现断言 | 裁决 | 改法（验收断言） |
|---|---|---|---:|---|
| 1 | `default construction initializes` | 1（恒真） | 改判 | `getAudioSpec()` 恒返 0（`AudioDevice.cpp:100-104`），改断 `sampleRate == 44100` / `numChannel == 2` / `S16`（先例 `test_audio_device.cpp:163-165`） |
| 2 | `open succeeds` | 0 | 改判 | `open() == 0` 后 `CHECK(isOpen())`；失败支 `CHECK(ret == -1)` |
| 3 | `open twice returns error or handles gracefully` | 0 | 改判 | 第二次 `CHECK(== -1)`（守卫 `AudioDevice.cpp:108-111`） |
| 4 | `close without open is safe` | 0 | 弱判 | `close()` 恒 0，只能 `CHECK(!isOpen())`；标 `// weak:` |
| 5 | `start without open is safe` | 0 | 改判 | `CHECK(start() == -1)`（真分支 `AudioDevice.cpp:148-151`） |
| 6 | `stop without start is safe` | 0 | 弱判 | `stop()` 恒 0，只能断 `isOpen()` 仍 true；标 `// weak:` |
| 7 | `full lifecycle: open -> start -> stop -> close` | 0 | 改判 | `start() == 0` + 重复 start 幂等 `== 0`（`AudioDevice.cpp:152-154`）+ `isOpen()` |
| 8 | `write with null data returns error` | 1（假绿） | 契约修正 | 改为「未 open 时 `write(NULL, n)` 返回 −1」；登记「open 后 NULL 未定义」；**不改生产** |
| 9 | `write with zero length returns error` | 1（假绿） | 契约修正 | 改为「未 open 时 `write(buf, 0)` 返回 −1」；open 设备上零长度真实返回 0，若要坚持判它须先改契约 |
| 10 | `write after open fills buffer` | 0 | 改判 | `written == 0` + `queued >= 1024` + clear 后 0（先例 `test_audio_device.cpp:216-223`） |
| 11 | `getQueuedBytes returns 0 initially` | 1（假绿） | 弱判 | 0 来自「未 open」；补 open + write 4096 后读数 |
| 12 | `clearQueue resets queue` | 1（空转） | 改判 | 先 write 4096 再 clear，否则恒真 |

### 5.2 接缝裁决（C-2）

**0 个新增。** 要构造 open / start / write 失败，复用 `AudioDeviceDouble`（`failOpenAtCall` / `failStartAtCall` / `failWriteAtCall` / `setOpenFailureEnabled`，`close()` 清零，`sdk/test/mocks/AudioDeviceDouble.hpp:19-32`），它可直接包住真实 `AudioDevice`（同属 `UnitTests` 目标，不改 CMake）。

「默认路径行为不变」三条证明点：

1. 替身只在 `sdk/test/mocks/`，生产构造链仍 `make_shared<AudioDevice>()`（`MusicPlayer.cpp:210`），无生产文件包含替身头。
2. `AudioDevice` 内无任何 `ForTest` 成员或静态（`grep static` 只命中 4 个 `constexpr` 默认值，`AudioDevice.cpp:21-24`）。
3. 失败注入只发生在 `IAudioDevice` 虚派发边界，不进解码线程 / 消费拍。

**部分写不可构造且契约上不可表达**：`write` 返回 `int`（0 / −1）不携带字节数，`SDL_QueueAudio` 全有或全无。

### 5.3 契约漂移登记（不改原文）

| 位置 | 漂移 |
|---|---|
| `IAudioDevice.h:29-30` | 写「重复 start 视为失败」，实现是幂等返回 0（`AudioDevice.cpp:152-154`） |
| `ADR 0010:67` | 「`start()` 恒返回 0」已过期：未 open 返回 −1 |
| `ADR 0011:11` | 引 `MusicPlayer.cpp:156` 造设备，现值 `:210` |
| `ADR 0011:23` | 只写「经 `MusicPlayer::setAudioDeviceForTest` 安装」，未写「替身可直接包被测设备」 |

### 5.4 硬规则（C-3）

- 新增 / 改造用例**每例至少一个可红断言**；与 §6 的「至少红一次」配套。
- 弱判必须在用例名或注释标 `// weak:`，并在 §8.3 计为未补齐。
- 判据数与用例数**分开报**，禁止用「12 例」当覆盖叙事。

### 5.5 永久不判清单（本规格内）

| 项 | 理由 | 表达方式 |
|---|---|---|
| #4 `close without open`、#6 `stop without start` | 公开包装恒返回 0（`AudioDevice.cpp:313-333`），可观测面只剩 `isOpen()` | 弱判 + `// weak:`；不计入判据强度 |
| #8 的「open 后 NULL 写入」 | 要判需给生产加 null 守卫，超出「不改生产行为」约束；行为本身未定义 | 登记「open 后 NULL 未定义」，不设判据 |
| §4.4 的 ENV-4（ENV-1..3 由 #355、ENV-5..6 由 #354 消除） | 当前 CI 无真实声卡 | `skipCase` + 登记；CI 上若命中即红（§4.5） |
| §1.3 的 E 家族 | #94 / #104 已有永久裁决 | 规格外，不重开 |

「永久不判」不等于「静默通过」：除 E 家族外，上述各项都必须走 §4.1 的 `skipCase`，在 CI 上可审计。

## 6. D 取证强度：「至少红一次」

来源：票 [#346](https://github.com/wt159/SoundBridge/issues/346)。本节是判据强度的通用口径，不限于某个家族。

### 6.1 记录形态（D-1）

| 载体 | 内容 |
|---|---|
| **判据表**（长期） | 列形沿用 `doc/buffering-switching-spec.md:298` 与 `docs/adr/0011:32`：判据 / 套件 / 用例 / 断言 / 能红变异点。ADR 只引用，不重复整表。 |
| **票面 res**（一次性） | 固定四字段：`变异点 / 预期红（哪条断言、什么消息）/ 实跑结果（红了几条、消息原文）/ 还原证据（git checkout -- <file> 后复跑绿）`。 |
| **代码**（就近） | 一行 `// 能红变异：<点> → <改法>`。存量 5 处形态不一（`可红变异 =`、`变异点：`），**只对新增统一**，不批量改。 |

**工具化否决**：仓内无适配 MinGW GCC + Qt5.14.2 的 C++ 变异框架（Mull 走 LLVM IR）；670 例 × 1 变异按 77 s/轮估算，全量一轮的人工成本以周计。

判据表**不预填空行**：执行票在落点时回填到**该功能所属规格**的判据表（如 `doc/buffering-switching-spec.md` §7.1）；本规格只钉列形与记录义务，不另立总表。

### 6.2 适用范围（D-2）

- **强制**：新增用例；任何改动判据的用例（含改门控量、改期望值、改判据的量来源）。
- **触碰即补**（不改判据、但为别的改动动了该文件时也要补一次取证）：`test_switch_pending.cpp`（9 例、0 痕迹，且 `ADR 0020:108` 自认切歌路径「最需要变异验证」）、`test_playlist_advance.cpp`（19 例 25 断言、0 痕迹）、`test_random_bag.cpp`（有 M1/J1 推理、无实测记录）。
- **豁免**：纯构造类（factory / utils / cosmos 占位）与非判据性冒烟；豁免须在 res 写明「本条豁免，理由 X」。
- **否决 670 例一次性补齐**：以周计人工，且多数老用例已被 CI 反复验证。

### 6.3 可重放（D-3）

- 一条判据 ≥1 个变异点，但必须写成**可重放的具体改法**：哪个函数改成什么。不接受「删掉检查」「去掉守卫」这类可能与实测不符的表述。
- 依据是两次失效更正：`doc/buffering-switching-spec.md:307` 原写「删消费拍的 `reapRetiredTaskIfFinished()`」实测不红，改「改成空实现」才红；`docs/adr/0011:62` 同源更正。
- 边界沿用 `ADR 0010:92`：「把上界调小属于改断言、不是变异」。
- **双向**（旧实现必红 + 新实现必绿）只在**修复既有缺陷**的票上要求（#334 那种），因为只有那时才有「旧实现」可跑。

### 6.4 不红处置（D-4）

1. **先换变异对象**：优先「变异被测读数」（`ADR 0010:92` 先例：`heldPayloadBytes()` 临时返回 `m_dataSize`）——红了就保留。
2. 换过仍不红 → **登记**「无法变红 + 理由 + 未来条件」，断言保留。
3. **禁止直接删断言**：会丢覆盖意图。`doc/app-ui-spec.md:753` 的「无法变红的断言视为无效断言」保留其判定含义，但**不作为删除授权**。

### 6.5 概率型判据

`test_random_bag.cpp:122-124` 自认旧实现的假通过率 0.094%。规则：

- **结构性不变量优先**：能改成集合语义断言的，必须改。先例是 `test_playlist_advance.cpp:167-177`（两曲列表、当前在 index 1 ⇒ 洗牌集合只有 index 0，落点确定）。
- 无法结构化的，必须重复采样 `N ≥ 100`，在 res 给出假通过率上界与算法，并在判据表登记为「概率判据」。
- 固定 seed **不是**充分手法：它只固定输入，不证明判据能红。

> **2026-12-16 #567 注记**：当前唯一残留概率检出为 `test_random_bag.cpp:129` 的 J1（真实 `std::shuffle` 路径，旧实现假通过率 0.094%）；同文件 `:159` 的 J2 是确定性兜底，同一缺陷在 J2 必红。**不改 J1**，登记为「残留概率检出 1 例（有确定性兜底 J2）」，**不计入 §8.3 未补齐**；不新增无注入禁令的绕行。其余 10 例已固定序列，`test_playlist_advance.cpp:224-235` 已结构化。

## 7. F 覆盖率口径

### 7.1 真源（F-1）

- 唯一真源：`scripts/coverage/run_linux.sh:17`（`MIN_PERCENT` 默认 33）+ `sdk/test/CMakeLists.txt:309`（`SB_COVERAGE_MIN_PERCENT=33`）。**两处必须同时改**，否则 CMake 传入值覆盖脚本默认值。
- 文档一律写「阈值见这两处」，**不复制数字**。
- 实测值不进文档常驻（两周内就从 77.6 变 79.7）；若必须写，格式固定 `run <id>@<sha> = X%（N 行）`。**唯一例外**是 §7.2 的表：它是 2026-11-29 的裁决证据，随规格归档，不作基线。

### 7.2 数字处置（F-2）

| 数字 | 出处 | 统计范围 | 处置 |
|---|---|---|---|
| **33%** | `run_linux.sh:17`；`sdk/test/CMakeLists.txt:309` | 行覆盖门禁 | **真源，维持** |
| **35%** | `doc/test_coverage_design.md:5/45/183`；`doc/testing_arch_design.md:136/252` | 旧门禁 | **过期**（`35476f5ee`，2026-04-12 起为 33%）→ `test_coverage_design` 改写；`testing_arch_design` 标过期（正文不重写） |
| **33.17%** | `sdk/test/AGENTS.md:55`；`doc/test_coverage_design.md:45`；`doc/testing_arch_design.md:15/123/136` | 2026-04-08 首测 | **过期** → 加时点标注 |
| **77.6%** | `AGENTS.md:126` | run `43059521478` attempt 2，5691 / 7334 行，2026-11-11 | 数字真、时点过期 → 保留但改写为日志原文并补分母与时点 |
| **79.7%** | run `46172946103` @ `7912e9aaf` | 7136 / 8955 行，2026-11-28 | **时点证据**（本表的评审时点，不常驻、不作基线） |
| **66.3 → 75.5%** | `doc/test_coverage_design.md:47-56` | 口径不明（与同文件 33.17% 表互斥） | **标「口径不明，勿引用」** |

逐文件动作（E-F1）：

- `doc/test_coverage_design.md`：`:5` / `:45` 的 35% 改写为 33% 或「阈值见脚本」；`:183` **保留历史条目**并补「已于 `35476f5ee` 降为 33」；`:47-56` 标「口径不明，勿引用」。
- `doc/testing_arch_design.md`：`:15` / `:123` / `:136` / `:252` **标过期**「2026-04 快照，现值见 CI」，正文不重写。
- `sdk/test/AGENTS.md`：`:55` 改为「2026-04-08 首测 33.17%（现值见 CI）」，分类表加同一时点标注。
- 根 `AGENTS.md`：`:126` 保留（flake 留痕），句式改为日志原文 `Lines coverage : 77.6%` 并补 `(5691/7334, 2026-11-11)`；`:87` **不动**。

统计范围（供复核）：`ctest -R sdk_` 跑 15 个目标 → `lcov --capture` → 白名单 `sdk/**.cpp`，排除 `sdk/test/` 与 `sdk/3rdparty/`，只算行覆盖（`branch_coverage=0`）；当前 46 个 CU / 8955 可执行行，`Removed 401 files`。

### 7.3 门禁语义（F-3）

**33% 维持**：门禁只防腰斩、**不表达目标**。不因贴地板而调高（会变成覆盖面目标），也不调低（会失去保护）。目标值不属本规格。

> **2026-12-16 #566 注记**：① **33% 维持**（本轮无推翻；门禁只防腰斩、不调高也不调低；不实施反回退/基线对比，另开规格）；② **行号漂移更正**（均为 #566 裁决时点 master `c3603f7c3` 的行号；本票在同文件新增注释/注记后会再顺延）：`sdk/test/CMakeLists.txt:309` → `:321`、根 `AGENTS.md:126` → `:130`、`sdk/test/AGENTS.md:55` → `:56`、快集注释 `sdk/test/CMakeLists.txt:228` → `:238`；③ **新增审计项**：`scripts/audit_invariants.py` 增 `audit_coverage_gate()`（审计项 11 → 12），解析两处真源 `SB_COVERAGE_MIN_PERCENT:-<N>` 与 `SB_COVERAGE_MIN_PERCENT=<N>`，断言两者相等且为合法整数百分比，**不硬编码 33**，随 #565 的 CI 门禁自动执行；④ **表外旧数字**：`doc/test_implementation_plan.md` 文件头加历史注记、`scripts/setup_linux_env.sh:96` echo 文案去数字；`doc/app-ui-spec.md` 与 ADR 0017 原文保留。原文与本表一字未改。

> **2026-12-16 #573 注记**：**覆盖率目标值不设立**（维持 33% 为唯一 CI 硬门禁；§7.3 原句、§11.5 否决项、#566 D1/D2 均无推翻）。两处真源 `scripts/coverage/run_linux.sh:17` 与 `sdk/test/CMakeLists.txt:327` 不改值，`scripts/audit_invariants.py` 的 `audit_coverage_gate()` 继续只比对两源相等、不硬编码 33、不加目标校验。研究快照见 `docs/research/coverage-target-and-regression-facts.md`（`research/coverage-target-and-regression-facts` @ `9baf7de07`，时点 master `6f23f38b4`）：现值 **80.1%**（7310 / 9129 行，46 CU，run `49816608988`）；近 21 个成功 run 区间 **79.655%–80.107%**（均值 79.861%，样本标准差 0.148pp），无下行趋势。**未来条件（仅记录，本轮不采用）**：若产品侧将来要设目标，数值上仅 **≤75% 且只做非门禁报告**的形态成立（70% 命中行余量 +924 / 可吸收 0% 新行 1321；75% +467 / 624）；78% 及以上为紧贴现值的棘轮，不建议（78% +193 / 248、79% +102 / 130、80% 仅 +11 / 14；21 样本过线 80% 仅 6–7 次）。将来设立须另开票并改写本口径。

> **2026-12-16 #574 注记**：**不纳入覆盖率反回退机制**（不实施 diff-coverage / 基线对比 / 同 job 双跑；维持 #566 D1/D6 与 §7.3 语义，接受「失去慢性下滑中间保护」的已知代价；近 21 成功样本 79.655%–80.107%、σ 0.148pp，无慢性下滑证据）。两处真源与 `audit_coverage_gate()` 不动。**未来首选路径（仅存档，本轮不落地）**：方案 C `diff-cover`（Ubuntu noble apt 包 `diff-cover 7.4.0-3`；读 HEAD 的 `build/coverage/business.info` + `git diff base...HEAD`，**无需基线 `.info`、无需第二遍构建**，只需补取 base 提交——`actions/checkout` 设 `fetch-depth: 2` 或 `git fetch --depth 1 <base sha>`，**勿用 `fetch-depth: 0`**，本仓 pack 336.75 MiB；CI 增量估算 +10–40 s，现 job 14m57s / timeout 150 分钟）；`lcov --diff` 仅为跨版本行号映射且 lcov 2.2 已标 deprecated，**不可**当变更行覆盖门禁；方案 A（同 job 双跑，约 21–31 分钟）与方案 B（基线 artifact 持久化，故障面大）不首选。**重开条件**：须新开票并附新证据，按方案 C 评估，显式推翻 #566 D6 与本裁决，同时裁定 `--fail-under` 阈值、`--exclude`/`--ignore-whitespace` 排除规则、大重构/整文件搬移/新增未测 CU 的误伤处理、报告 vs 硬门禁、与 33% 地板的先后顺序；未经此程序不改 workflow / 脚本 / 门禁。

### 7.4 CI 预算与注释（F-4）

- 不新增 ctest 目标（ADR 0017）；执行票只在现有目标内加例。
- 若 `sdk_unit_tests` 实测超 120 s（180 s 的 2/3），必须先做**替换**而非叠加，并回写注释。
- `sdk/test/CMakeLists.txt:228` 注释修正：「快集实测约 30 s，180 s 留 6 倍余量」→「快集实测：本地 77–81 s（2026-11-29 复测 81.0 s），180 s 约 2.2–2.3 倍余量」。纯注释，零行为变更。（原先写的 CI 70 s 无当日复测支撑，已删；倍数按 180/81 与 180/77 取区间。）

> **2026-12-16 #565 注记**：静态不变量审计已进入 CI 门禁——`sdk-coverage.yml`（`Configure coverage build` 后）与 `sdk-windows.yml`（`PKG-A13` 后，设 `PYTHONUTF8=1`）各插 `audit_invariants.py --ctest` 硬门禁步，另增轻量 `invariants.yml` 覆盖纯文档提交（不带 `--ctest`）。不新增 ctest 目标（仍 15）；审计不注册为 ctest 目标（§4.6 语义不变）；覆盖率门禁仍 33%（见 §7.3 的 #566 注记）。

> **2026-12-17 #579 注记**：`master` 启用 classic branch protection（`PUT /repos/wt159/SoundBridge/branches/master/protection`）：`required_status_checks = {strict: false, contexts: ["invariants"]}`（check 名 = job id）、`enforce_admins: true`、不要求人工 review（`required_pull_request_reviews: null`）、`allow_force_pushes: false`、`allow_deletions: false`。**required 只放 `invariants` 一个**：`coverage` / `windows` 的 paths 过滤在纯文档 PR 不触发，设为 required 会永久 Pending。`invariants.yml` 的 `pull_request` 去掉 `paths`（无条件跑，整 run 约 21–22 s），`push` 的 `paths` 与两条主 workflow 的 paths 不改。回退：`gh api -X DELETE repos/wt159/SoundBridge/branches/master/protection`。研究快照见 `docs/research/gate-hardening-facts.md`（`research/gate-hardening-facts` @ `c04a5eb23`）。

> **2026-12-17 #580 注记**：① **机械守卫扩项**——`scripts/audit_invariants.py` 新增 `audit_ctest_properties()`（常驻审计项 12 → 13），随 `--ctest` 执行，用 `ctest --show-only=json-v1` 的求值结果校验 15 个目标的属性：7 个 legacy 目标 + 4 个 badinput 目标 `TIMEOUT 60`、`sdk_unit_tests` / `sdk_streaming_tests` / `sdk_interaction_tests` `TIMEOUT 180`、`sdk_app_ui_tests` `TIMEOUT 120` 且 `ENVIRONMENT` 含 `QT_QPA_PLATFORM=offscreen` 与 `SDL_AUDIODRIVER=dummy`；`SB_MEDIA_DIR=` 经 `cmake -E env` 注入在 test 的 `command` 里，恰为 9 个目标（2 个 legacy `sdk_media_smoke` / `sdk_extractor_spec_tests` + 7 个 UnitTests 目标）。`// env-dep:` 注释与 `TestSdkSuite` 计数不入审计（#568 维持）。② **警告面**——根 `CMakeLists.txt` 首方目标编译选项 `-Werror` → `-Werror -Wextra`，并清掉 11 条存量（10 条 `-Wunused-parameter`：`MusicPlayer.cpp` 1、`AudioDevice.cpp` 2、`AudioResample.cpp` 1、`AudioDecode.cpp` 1、`ASFExtractor.cpp` 4、`ID3.cpp` 1；1 条 `-Wtype-limits`：`TestSdkSuite.cpp` 的 unsigned `>= 0` 改 `> 0`）；两套 toolchain、`cmake/utils.cmake`、ARM toolchain、`sdk/3rdparty` 与第三方 228 条告警不动。本注记**定向推翻 #565 D4 的「不扩 `-Wextra`」一句**，D4 其余（`-Werror` 只在根 `CMakeLists.txt` 对首方目标、不改 toolchain / `utils.cmake` / ARM）保留。

> **2026-12-17 #592 注记**：ABI 面机械守卫分两层落地（审计项仍 13，不新增审计函数 / ctest 目标 / 公开能力位 / 错误码；`SOUNDBRIDGE_ABI_VERSION` 仍 2）。① **审计层**——`scripts/audit_invariants.py` 原地扩 `audit_abi()`：`sdk/include/soundbridge/version.h` 的 `SOUNDBRIDGE_ABI_VERSION` 宏 ↔ `doc/error-and-instrumentation-spec.md` 中 `` `SOUNDBRIDGE_ABI_VERSION` **N** `` 形态的**最后一条**匹配（当前全文唯一，`§8` 不变式行 `:213`）双向比对，不一致走 `bad` 进 `failures`；另比对 `SOUNDBRIDGE_VERSION_STRING == "<MAJOR>.<MINOR>.<PATCH>"`。脚本不硬编码值、不存基线数字，`ok()` 打印锚出处行号。② **编译期层**——`sdk/version.cpp` 只放 `static_assert`（不生成符号，`libsdk.a` 符号面不变；不改公开头 / CMake / 源文件清单）：`ErrorInfo` / `TrackInfo` 的 `sizeof` 与 5+3 个 `offsetof`、`PlayerConfig` 40 / `LogConfig` 72、7 个枚举 `sizeof==4`、`Player` / `PlayerCallbacks` 的形态 traits（`is_abstract` / `has_virtual_destructor` / `!is_polymorphic` / `is_standard_layout` / 不可拷贝 / `sizeof(Player)==sizeof(void*)`）、`PlayerCallbacks` 6 个纯虚签名 `is_same` 钉子 + TU 内 `ProbeCallbacks` 子类全 `override` 且 `!is_abstract`、`Player` 28 个公开成员函数签名逐项 `is_same` + `is_constructible<Player, PlayerCallbacks *, const PlayerConfig &>`、7 个非重载自由函数签名、`PlayerState` 0..2 / `PlaybackMode` 0..4 / `LogLevel` 0..5 的显式值。③ **升版纪律**——代码侧唯一真源 = `version.h` 宏，文档侧声明 = `error-and-instrumentation-spec.md` §8 不变式行；真改 ABI 时同一提交改宏 + 在该规格末尾追加纯新增注记给出新锚值（既有 `:213` 原文不动）+ 按需更新 `sdk/version.cpp` 断言。**已知局限**：宏与文档锚同边一起漏改不报；`PlayerCallbacks` 虚表槽位顺序对调抓不到；不判定某布局变化是否算破 ABI。**不做**：`test_error.cpp` 新增用例、全量 API 面文本快照、符号名快照、合并两套版本号（SDK 头 `1.0.0` 与根 `VERSION` `0.1.2` 维持独立）、新增 ADR。研究快照见 `docs/research/abi-guard-facts.md`（`research/abi-guard-facts` @ `12be571f2`）。

## 8. 「补齐」的验收定义

### 8.1 完成的五条

1. 五个家族各有一句裁决（§3–§7 首段），且裁决互不矛盾。
2. 每条可执行条款有唯一 ID（`A-T1..T4` / `B-1..B-4` / `C-1..C-3` / `D-1..D-4` / `F-1..F-4`），并在 §8.2 有落点（现有用例或执行票号）。
3. §8.3 列出未补齐项，每项有**理由**与**未来条件**。
4. 本规格引用的每个覆盖率数字与每个 `文件:行` 引用都能指到源码或 run id；体量类数字标盘点口径、不作门禁。
5. 既有四份规格**零改写**；只允许 §9.2 的一条插入。

### 8.2 条款 → 落点映射

| 条款 | 落点（文件:符号 / 用例） | 状态 |
|---|---|---|
| A-T1 | `test_player_integration.cpp:2250-2253`（S5） | 改造（E-A1） |
| A-T2 | `PlayerMocks.hpp` 的 `indexSnapshot()`（待建）；`test_switch_pending.cpp:148` 为冻结样例（§3.3） | 待建 / 冻结 |
| A-T3 | 无存量落点；`test_mock_publish_order.cpp` 的计数用例覆盖的是 A-T1 的发布序，不是跨类互证 | 评审门 |
| A-T4 | `test_scan_thread.cpp:417`（S2）、`test_playlist_advance.cpp:167-177`（结构性落点） | 改造 / 已有 |
| B-1 | `sdk/test/fixtures/SkipGuard.hpp`（待建）+ 141 处调用点 | 待建（E-B1） |
| B-2 / B-3 / B-4 | §4.3 的批 1–4 | 待建（E-B2..E-B6） |
| C-1 | `test_audio_device_lifecycle.cpp` 12 例 | 改造（E-C1） |
| C-2 | `sdk/test/mocks/AudioDeviceDouble.hpp` | 已有（复用） |
| C-3 | 全仓新增 / 改造用例 | 评审门 |
| D-1 | 判据表列 + 票面 res 四字段 | 立即可用 |
| D-2 | `test_switch_pending.cpp` / `test_playlist_advance.cpp` / `test_random_bag.cpp` | 触碰即补（E-D1） |
| D-3 / D-4 | 票面 res | 立即可用 |
| F-1 | `scripts/coverage/run_linux.sh:17`、`sdk/test/CMakeLists.txt:309` | 已有 |
| F-2 | §7.2 的旧记载 + CMake 注释 | 待改（E-F1） |
| F-3 | 本章 | 已定 |
| F-4 | `sdk/test/CMakeLists.txt:228` | 待改（E-F1） |

**脚本可核对的三个抽样**（执行后应成立）：

```bash
# 1) B-1 落地后：每个 exists 守卫都必须配 skipCase（两条命令的数应相等）
grep -rn "if (!fixture.exists" sdk/test/unit | wc -l
grep -rn -A2 "if (!fixture.exists" sdk/test/unit | grep -c "skipCase"
# 2) S3/S4 落地后：回调的下标字段必须是原子（应命中 1）
grep -n "std::atomic<int> lastCurrentIndex" sdk/test/unit/test_playlist_advance.cpp
# 3) C-1 落地后：断言行数应 >= 用例数 12
grep -c "CHECK" sdk/test/unit/test_audio_device_lifecycle.cpp
```

### 8.3 未补齐项

| 项 | 理由 | 未来条件 |
|---|---|---|
| 670 例存量逐例变异取证 | 以周计人工，边际收益低；多数老用例已被 CI 反复验证 | 触碰即补（D-2） |
| 81 处真实容器依赖 | 仓内无编码器，只能外部供给 | 引入编码器或 CI 注入 `SB_MEDIA_DIR` |
| 6 处环境能力缺口 | CI 无真实声卡 / 特定 CWD | 专用 runner 或宿主自造（§4.4） |
| 3 例弱判（#4 / #6 / #11） | 公开返回值不携带信息，可观测面只剩 `isOpen()` | 契约变更后重判（§5.5） |
| `test_player_integration.cpp:2236-2244` 的 `==` 门控 | 属门控写法、非跨源；本图不授权改 | 触碰该文件时按 A-T1 改 `>=` |
| 概率型判据逐例改造 | 只定原则（§6.5） | 触及 `test_random_bag` 时按原则改 |
| 覆盖率目标值 | 属产品覆盖面决策，不是完整性问题 | 另开规格 |
| `TestSdkSuite` 双轨 | 迁移是计数口径重构，不是判据补齐 | 出图候选（§11.8） |

> **2026-12-16 #567 注记（表内各项现状更新，原行一字不动）**：
> - 670 例存量逐例变异取证 → 现为 doctest **702 例 / 32 文件**，维持登记（D）：不做全量/抽样 harness、不建清单、不引 Mull/LLVM；继续 §6.2「触碰即补」；不新增审计项。
> - 81 处真实容器依赖 → 现为 **87 处** `skipCase`（7 文件：`test_bad_input` 34 / `test_stream_decoder` 14 / `test_streaming_budget` 18 / `test_extractor_isolated` 12 / `test_packet_factory` 7 / `test_media_coverage` 1 / `test_packet_supply` 1；增量来自 #518–#528 新格式与用例）。不引入编码器（§4.4 的 AAC 合成否决维持）；给 7 个 UnitTests ctest 目标补 `SB_MEDIA_DIR` 注入（与 2 个 legacy 目标同形态），`sdk_app_ui_tests` 不动；CI `CI=true` 下 `skipCase` 即红、当前 0 次跳过（推断，`music/` 27 素材覆盖全部依赖）。
> - 6 处环境能力缺口 → 5/6 已消除，仅 ENV-4 活跃（1 处，`test_bad_input.cpp:995`）；不引专用 runner；`test_player_integration.cpp` 29 处设备能力守卫补登 **ENV-7**（见 §4.4 的 #567 注记）。
> - 3 例弱判（#4 / #6 / #11）→ 维持登记：`test_audio_device_lifecycle.cpp:59/77/155` 仍是 `// weak:`，改强需契约变更（§5.5 不动）。
> - `test_player_integration.cpp:2236-2244` 的 `==` 门控 → 已清 5 处（`:2246` / `:2457` / `:2520` / `:2525` / `:2585` 的 `waitFor` 首参改 `>=`，按 A-T1）；同文件 `:2033/2042/2050/2059` 的 `waitFor` 后精确计数断言不改；`test_switch_pending.cpp:163/279/352` 的 `== tcBaseline + 1` 带「恰好一次 TC」语义，本票不改。
> - 概率型判据逐例改造 → 残留 J1 1 例登记（见 §6.5 的 #567 注记），不再算未补齐。
> - legacy `TIMEOUT 1500 s` → 7 个 legacy 目标统一改 `TIMEOUT 60`（CI run `49438634485` 实测最慢 `sdk_media_smoke` 3.85 s ≈ 15.6× 余量；其余 ≤2.13 s）；目标数仍 15。
>
> **2026-12-16 #568 注记**：`TestSdkSuite` 双轨**已裁维持**（不迁移、不删除；#359 结论维持；3 类 doctest 无等价覆盖的独有面见 §11 第 8 条的 #568 注记），不再作为待清欠账挂账、不再标「出图候选」。两套计数体系**分开报**：doctest **702 例 / 32 文件 / 3292 处断言宏**；legacy **9 个 `test_*` 定义（8 入口 + 助手 `test_extractor_single`）/ 8 个 group（7 个 ctest + 手动 `all`）/ `grep -c "check("` 144（含定义行 1 处）/ 调用点 143（业务 142 + `init_logger` 1）**。不得相加成「总计」；所有计数标时点与命令，**不作门禁、不设审计项**；ctest 目标仍 **15**（ADR 0017 预算不变）。

## 9. 与既有规格的关系

### 9.1 引用（不重复）

| 规格 | 本规格引用的部分 |
|---|---|
| [`doc/bad-input-spec.md`](bad-input-spec.md) | 坏输入 55 例 / 400 断言基线；合成素材先例 |
| [`doc/player-state-contract.md`](player-state-contract.md) | 回调顺序、查询与事件的真相源、`...ForTest()` 接缝纪律 |
| [`doc/buffering-switching-spec.md`](buffering-switching-spec.md) | 判据表列形（`:298`）、设备替身与注入面（§7.2）、变异点更正先例（`:307`） |
| [`doc/observability-contract.md`](observability-contract.md) | 永久人工判据（`:196`） |

### 9.2 唯一插入

`doc/testing_arch_design.md` 新增 §4.5「判据写法与覆盖率的权威口径（指针）」，两行，纯插入、不改既有行。

### 9.3 冲突处理

- 判据**写法**（同源、跳过、零断言、变异取证）以本规格为准。
- 播放器**语义**（状态、回调顺序、错误码）以 `doc/player-state-contract.md` 为准。
- 覆盖率**阈值**以代码两处为准（§7.1）。
- 两份文件不重叠，不存在「谁覆盖谁」的裁决。

## 10. 图外执行票

| 票 | 内容 | 依赖 | 验收 |
|---|---|---|---|
| **E-A1** | S1–S5 改造：`indexSnapshot()`、`lastCurrentIndex` 原子化、S2 回调取样、S5 拆断言 | 无 | 每条带 §6.1 四字段 res；`test_scan_thread` 与 `test_playlist_advance` 各一次必红取证 |
| **E-B1** | `SkipGuard.hpp` + `test_player_integration.cpp` 迁移 | 无 | 行为等价（126 处调用点语义不变），本地可打印 `skipped=N` |
| **E-B2** | 批 1（32 处）合成素材 | E-B1 | CI 绿，`skipped` 不增 |
| **E-B3** | 批 2（22 处）合成素材 | E-B2 | 同上 |
| **E-B4** | 批 3（81 处）改 `skipCase` | E-B3 | CI 绿；若有跳过，逐条登记 |
| **E-B5** | 批 4（6 处）登记 + `skipCase` | E-B1 | §4.4 表回填实际行号 |
| **E-B6** | ENV-5 / ENV-6 的 CWD 依赖改为 `TempMediaDir`，评估 AAC 合成 | E-B5 | 两处不再依赖 CWD；不可行则保留登记 |
| **E-C1** | 12 例改造 | 无 | 每例 ≥1 可红断言；#8/#9 契约修正后 res 说明方向 |
| **E-C2** | `IAudioDevice.h` / ADR 0011 注释修正 | E-C1 | 纯注释，不改行为 |
| **E-D1** | 三个零痕迹文件补变异取证 | E-A1 | 每文件 ≥1 条必红记录 |
| **E-F1** | §7.2 的旧记载 + CMake 注释 | 无 | 35% 只出现在带提交号的历史条目中；33.17% 均带时点；CMake 注释与实测一致 |
| **E-G1** | `TestSdkSuite` 迁移评估（出图） | 无 | 结论 + 成本，不实施 |

执行票的排期不受本图约束；本图只保证每一票的验收判据已在上面写死。

## 11. 明确否决的替代方案

1. **670 例一次性变异补齐**：以周计人工，且多数老用例已被 CI 反复验证。
2. **直接删不可红断言**：丢覆盖意图；先换变异对象，再登记（§6.4）。
3. **用 `SB_SKIP_STRICT` 之类的宽松开关绕过 CI 严格**：等于把静默跳过换个名字。
4. **新增 ctest 目标消化新增用例**：ADR 0017 钉死 15 个；只许加例或替换。
5. **把覆盖率目标写进本规格 / 调高门禁**：门禁只防腰斩（§7.3）。
6. **在 `AudioDevice::write` 加 null 守卫**：改生产行为，超出本图约束；#8 改为诚实的「未 open 时返回 −1」。
7. **把 `docs/research/*` 当登记册**：时点快照会腐烂；登记册在 §4.4。
8. **本图内迁移 `TestSdkSuite`**：7 个测试函数 / 130 处 `check()`（不含 `init_logger` 的 1 处，全文件 131 处见 §1）已由 5 个 legacy 目标与 `sdk_media_smoke` 覆盖同一面（#367 已把从未注册的 `extractor_iso` 接上，断言目标数仍为 15）；迁移是计数口径重构，不是判据补齐。

> **2026-12-16 #568 注记（第 8 条「出图候选」已裁维持双轨）**：`TestSdkSuite` 双轨**维持**（不迁移、不删除；#359 结论维持）。迁移需约 3–5 PR，删 legacy 目标会让 ctest 15 → 8 撞 ADR 0017，收益仅分组形式统一；删除会丢 3 类 doctest 无等价覆盖的独有面：① `test_media_smoke` 整目录 `SB_MEDIA_DIR` / `SB_MEDIA_FILTER` / `SB_MEDIA_LIMIT` 冒烟；② 公开层 `soundbridge::Player::moveTrack` / `setPlaylistOrder` 调用链（legacy 12 处 `check()`，`sdk/test/unit` 对二者 0 命中）；③ legacy `test_extractor_spec` 的 12 处 `bitsPerSample` / `format` 字段断言。#367 已把 `sdk_all_tests` 换成 `sdk_extractor_iso_tests`，目标数仍 15。**重开条件**：迁移或删除须新开票给出新证据（如 doctest 已补齐三类独有覆盖）并显式推翻本裁决，同时同步 ADR 0017 目标数预算。计数声明规则见 §8.3 的 #568 注记（两体系分开报，不作门禁）；新增用例默认写 doctest，仅当需要覆盖上述 legacy 独有面时才改 `TestSdkSuite.cpp` 并遵守 #567 的 D-2「触碰即补」。

## 12. 文档接缝与更正

| 位置 | 问题 | 处置 |
|---|---|---|
| `IAudioDevice.h:29-30`、`ADR 0010:67`、`ADR 0011:11/23` | 四处契约漂移（详见 §5.3） | E-C2 修正注释，不改行为 |
| `sdk/test/AGENTS.md:31-46` | 仍在教 `if (fixture.exists(...))` 写法，是裸 return 的温床 | E-B1 改成 `skipCase` 模板 |
| `sdk/test/AGENTS.md:32` | 「所有测试必须使用 `RealMediaFixture`」与合成素材先例（`SyntheticWav` / `TempMediaDir`）冲突 | E-B1 改为「真实素材用 `RealMediaFixture`；合成素材用 `TempMediaDir` / `SyntheticWav`」 |
| `doc/test_coverage_design.md:47-56` | 66.3 → 75.5% 表口径不明，与同文件 33.17% 表互斥 | E-F1 标「勿引用」 |
| 本文件 §11 第 8 条 | 「7 个测试函数」把 group 数与函数数混用：`TestSdkSuite.cpp` 现有 **9** 个 `test_*` 定义（其中 `test_extractor_single(ext, filename)` 是按格式调用的助手、不计入口）、**8** 个被 `run_group` 调度的入口函数、**7** 个 group（`core` 组内含 2 个）。`check()` 的 130 / 131 口径与源码一致 | 否决结论不变（迁移是计数口径重构、非判据补齐）；数字以本行为准，§1.1 的「9 个 `test_*` 函数」按定义数读。核对方式：`grep -c '^bool test_' sdk/test/TestSdkSuite.cpp` = 9，调度点在 `run_group`，`grep -c 'check('` = 132（含定义行 1 处） |

## 13. 落地索引

**本节是执行票状态的唯一真源。** 正文里「待建」「未落地」之类的字样只描述规格成文时的状态，
不逐行回填；要判断某票落没落地，只看这张表。

| 票 | 内容 | 状态 | 落地 |
|---|---|---|---|
| E-A1（#350） | S1–S5 改造 | 已落地 | PR #363 |
| E-B1（#351） | `SkipGuard.hpp` + `test_player_integration.cpp` 迁移 | 已落地 | PR #362 |
| E-B2（#352） | 批 1（32 处）合成素材 | 已落地 | PR #370 |
| E-B3（#360） | 批 2（22 处）合成素材 | 已落地 | PR #371 |
| E-B4（#361） | 批 3（票面 81 / 实改 85 处）改 `skipCase` | 已落地 | PR #373 |
| E-B5（#353） | 批 4（6 处）登记 + `skipCase` | 已落地 | PR #365 |
| E-B6（#354） | ENV-5 / ENV-6 的 CWD 依赖改 `TempMediaDir` | 已落地 | PR #372 |
| E-C1（#355） | 设备生命周期 12 例改造 | 已落地 | PR #364 |
| E-C2（#356） | `IAudioDevice.h` / ADR 0011 注释修正 | 已落地 | PR #366 |
| E-D1（#357） | 三个零痕迹文件补变异取证 | 已落地 | PR #372 |
| E-F1（#358） | §7.2 旧记载 + CMake 注释 | 已落地 | PR #362 |
| E-G1（#359） | `TestSdkSuite` 迁移评估 | 已落地 | PR #366 |

图外追加（不在 §10 清单里，执行过程中发现后另开）：

| 票 | 内容 | 状态 | 落地 |
|---|---|---|---|
| #367 | `sdk_all_tests` → `sdk_extractor_iso_tests`（去重复、接漏跑） | 已落地 | PR #368 |
| #369 | `sdk_badinput_*` 的 `TIMEOUT` 余量对并行负载不足 | 已落地 | PR #372 |

§10 的 12 张执行票（#350–#361）与图外追加的 #367 / #369 **全部结算完毕**。

两处口径说明（票面数字是取证文档「裸 `return;` 行数」，不是最终站点数）：

- 批 3 票面 81、实改 85：另有 4 处是表驱动循环里的 `continue` 型守卫和两个未计入
  141 清单的文件，同属静默跳过，一并处理。全仓 `fixture.exists` 守卫 104 处现已
  **全部**带 `skipCase`。
- 批 2 票面 22 与实改 22 一致；批 1 票面 32 与实改 32 一致。

正文 §4.3 的批次表、§10 的「待建」字样保留规格成文时的盘点口径，不逐行回填。

## 测试代码债收口注记（2026-12-18，#618 / 落地 #620）

本注记只追加记录，既有行一字未改，不回填 `docs/research/*`（#611 已裁维持）：

- doctest 用例 **695 例**（32 个 `test_*.cpp` + `UnitTestsMain.cpp`）/ 94 个 `TEST_SUITE` / 0 `SUBCASE`，doctest 断言宏 **3,442** 处（`cf3507ddc` 时点），#618 为 `resample with minimum valid sample rate` 补 1 处 `CHECK` 后为 **3,443** 处；Qt `AppUiTests` 断言 **883** 处。
- `skipCase` 调用点 **214**（8 文件：`test_player_integration` 126 / `test_bad_input` 35 / `test_streaming_budget` 18 / `test_stream_decoder` 14 / `test_extractor_isolated` 12 / `test_packet_factory` 7 / `test_media_coverage` 1 / `test_packet_supply` 1）；`QSKIP` / `DOCTEST_SKIP` / `QEXPECT_FAIL` 均 0。
- 上文 702 例 / 3292 处断言宏 / 87 处 `skipCase` 均为 2026-12-16 时点记录，保留原样；所有计数仅作规模声明，**不作门禁、不设审计项**（#619 决议）。
- 同轮按 #618 决议：删除零引用素材 `sdk/test/6-48000_fltp_2.aac`；测试内 `文件:行` 注释全部改为符号引用；`resample with minimum valid sample rate` 补 `CHECK(resample.initCheck() == sdk_utils::OK)`；其余 6 个无断言用例与 12 处恒真断言登记维持（重开条件见 #618 决议）。

## 跳过旁路机械守卫时点注记（T-01）

本注记只追加记录，既有行（含 §13 状态表与 #566 / #580 注记）一字未改，不回填 `docs/research/*`：

1. **新增常驻审计 `audit_no_bare_skip()`**：挂在 `scripts/audit_invariants.py` `main()` 的无条件执行段（默认模式与 `--ctest` 模式都执行，因此 `invariants.yml` 零构建门禁、`sdk-coverage.yml` 与 `sdk-windows.yml` 的 `--ctest` 门禁均生效）。扫描口径：`os.walk(ROOT / "sdk" / "test")`（剔除 `3rdparty`）下 `.cpp/.h/.hpp` 文件的**原始文本（含注释）**子串 `"[SKIP]"`；发现任一处即报 `bad("裸 [SKIP] 旁路", "0 处", ...)`（列出文件与行号）并使脚本 exit 1。零白名单、不存基线计数（审确定性布尔性质 `0 处`）。
2. **审计项计数口径**：本注记统一按 `main()` **实际调用函数个数**计——默认模式执行审计 **12 → 13 项**，`--ctest` 模式执行审计 **14 → 15 项**（脚本内 `def audit_*` 定义总数由 14 变为 15）。历史注记把随 `--ctest` 执行的审计计入「常驻」的口径（如 #580 注记「审计项 12 → 13」）与根 `AGENTS.md` 的既有数字保留原文，不作回改。ctest 目标总数仍为 **15**，审计不注册为 ctest 目标（§4.6 不变）。
3. **基线与清理范围**：本票同步清零 `sdk/` 下全部 5 处裸方括号 SKIP `printf`（`TestSdkSuite.cpp` 1 处、`RealMediaFixture.hpp` 1 处、`test_bad_input.cpp` 3 处），落地后基线为 **0 命中、零白名单**。`TestSdkSuite.cpp` 维持 #568 双轨（不接 `SkipGuard`），本次触碰 `TestSdkSuite.cpp` 的 D-2 证据由 M1a / M1b / M1c / M3a / M3b / M3c 双向取证充当（记录于票面 res）。

### `audit_no_bare_skip` 判据（D-1）

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| `sdk/test` 下 C++ 源码与注释零裸方括号 SKIP 输出，跳过统一走 `skipCase` | 脚本审计（非 doctest 套件） | `audit_no_bare_skip()`（默认模式与 `--ctest` 模式均执行） | `hits` 为空时计 `ok`、脚本 exit 0；`hits` 非空时 `bad("裸 [SKIP] 旁路", "0 处", ...)` 报文件行号、脚本 exit 1 | 在 `sdk/test/unit/` 任一受跟踪 `.cpp` 的注释或字符串字面量中临时写入一行含 `"[SKIP]"` 的文本（M4），分别跑默认模式与 `--ctest` 模式审计脚本验证均非零退出，`git checkout --` 还原后两模式均 exit 0 |

## 文档 ctest 过滤参数守卫时点注记（T-02）

本注记只追加记录，既有行（含 §12 E-B1 表行、§13 状态表与 #566 / #580 注记）一字未改，不回填 `docs/research/*`：

1. **新增常驻审计 `audit_doc_ctest_filter()`**：挂在 `scripts/audit_invariants.py` `main()` 的无条件执行段（默认模式与 `--ctest` 模式均执行，`invariants.yml` 零构建门禁与 `sdk-coverage.yml` / `sdk-windows.yml` 的 `--ctest` 门禁均生效）。纯 Python 标准库只读检查，不依赖 `build/`、不调用外部 `ctest`、零白名单、不存基线计数阈值。
   - **目标集合**：取脚本已有 4 个常量并集 `set(CTEST_LEGACY_TIMEOUT_60 + CTEST_BADINPUT_TIMEOUT_60 + CTEST_UNIT_TIMEOUT_180 + (CTEST_APP_UI,))`（15 个真实目标），不新增第二真相源。
   - **扫描文件集**：`os.walk(ROOT)`，`dirs[:]` 剔除 `.git`、`3rdparty` 与名字以 `build` 开头的目录；收集后缀 `.md/.yml/.yaml/.sh/.cmake/.py` 及文件名恰为 `CMakeLists.txt` 的文件（本票基线 120 个受跟踪文件，与 `core.quotepath` 无关；相对路径统一 `as_posix()`，读取走脚本 `read()` 的 `utf-8` / `errors="replace"`）。
   - **命令段提取**：CMake 文件只取每行首个 `#` 起的注释文本；合并行尾 `\` 续行（直接拼接，行号记逻辑段起始行）；按 shell **引号外**分隔符 `&&` / `||` / `;` / `|` 切段（`split_shell_segments()`：单/双引号内的 `|`、`;` 等属参数内容不切分），仅处理含独立 `ctest` token（前后非 `[A-Za-z0-9_]`）的命令段。提取旗标 `-R`（后接空白或 `=`，参数支持单引号、双引号、无引号裸参且裸参遇反引号截断）并去掉首尾空白。**接缝精确化说明**：若无视引号直接裸切 `|`，`'^(sdk_unit_tests|sdk_streaming_tests)$'` 这类组合正则会从内部 `|` 处被截断成未闭合单引号而整行漏提（M2 组合样例实际未被检查），且幽灵组合正则可借引号内 `|` 逃逸审计；引号外切分符合 shell 分隔符本义，且在 120 文件基线上与全行裸切结果完全一致（102 处、31 文件、17 种正则集合逐项相同、0 误报）。
2. **判据规则**：
   - **非字面豁免**：仅当参数含 shell 变量 `$VAR` / `${VAR}`、`$(` 或 `<` / `>` 占位符时跳过；**单独的 `$`（含行尾锚点 `$`）绝不豁免**。
   - **安全子集与可编译**：字面参数含 `(?`、`{`、`[:` 或 `\w`/`\d`/`\s`（CTest 不支持或语义漂移的结构，会在 CTest 下静默 0 匹配）或 `re.compile` 抛 `re.error`（如未闭合 `[`，CTest 下编译失败并返回 0 测试）→ 判 `bad`（报文件、行号与参数原文），脚本 exit 1。
   - **真实目标命中**：通过上项后，用 `re.search(pattern, t)` 对 15 个目标逐个做搜索匹配，至少命中 1 个才通过；命中 0 个即判幽灵过滤、报 `bad` 并 exit 1。基线实测 102 处过滤、31 文件、17 种正则全部命中，与真实 `ctest -N` 匹配集合偏差 0。
3. **审计项计数口径**：按 `main()` **实际调用函数个数**计——默认模式执行审计 **13 → 14 项**，`--ctest` 模式执行审计 **15 → 16 项**（`def audit_*` 定义总数 15 → 16）。根 `AGENTS.md` 与 #580 注记及 T-01 注记的历史口径数字保留原文；ctest 目标总数仍为 **15**，不新增 ctest 目标。
4. **活指南与纯注释欠账补齐（Q5 范围）**：`sdk/test/AGENTS.md` 的 `## REAL MEDIA FIXTURE` 规则句与 `if (!fixture.exists("music.wav"))` 反向守卫示例按 §12 E-B1 已裁文案补齐（§13 的 E-B1「已落地」历史行不改，仅在此记录文档接缝欠账已补）；`sdk/test/unit/AGENTS.md` 去掉写死的「26 个」计数（改指 `UNIT_TEST_SOURCES`）并将 `LOCAL CHECKS` 拆分为 doctest `UnitTests` 派生目标与 legacy `TestSdkSuite` 目标两组（命令参数全为真实目标）；`sdk/test/CMakeLists.txt` 两处耗时注释（`sdk_streaming_tests` 与 `sdk_interaction_tests`）更新为带时点的 2026-12 CI 实测值，`TIMEOUT 180` 及其余属性不动。按 Q5 裁决**不纳入 `fixture.exists` 窄审计**。

### 文档 ctest 过滤参数守卫判据（D-1）

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| 命令段内 `ctest` 过滤的字面参数必须在 CTest 安全子集内可编译且至少命中 1 个真实目标（支持前缀/锚定/组合正则，不误判组合写法） | 脚本审计（非 doctest 套件） | `audit_doc_ctest_filter()`（默认模式与 `--ctest` 模式均执行） | 全部字面参数命中 ≥1 目标时计 `ok`、脚本 exit 0；出现 CTest 不支持结构、`re.error` 或 0 命中目标时 `bad(...)` 报文件行号与参数原文、脚本 exit 1；`sdk_`、`^sdk_unit_tests$` 与组合交替正则样例均计通过 | M1：向受跟踪 `.md` 临时追加一条 `ctest` 过滤命令，`-R` 参数独立写成不存在的目标名 `` `sdk_player_unit_tests` ``，另分别换用未闭合括号字符 `[` 开头的正则参数与含区间花括号的 `sdk_[a-z]{4,12}_tests`（写作参数文本与旗标分离描述），验证三种注入下默认与 `--ctest` 两模式均非零退出，`git checkout --` 还原后均 exit 0；M1d：向受跟踪 `.md` 注入一条 `ctest` 过滤命令，`-R` 参数独立写成两个幽灵分支交替的引号组合正则 `` `^(sdk_ghost_a\|sdk_ghost_b)$` ``，验证引号感知切分下完整提取并判非零退出（对照：切片内退回不区分引号的裸分隔符切分时该样本漏提而 exit 0 假绿）；M2：注入 `sdk_`、`^sdk_unit_tests$` 与 `^(sdk_unit_tests\|sdk_streaming_tests)$` 三条样例验证两模式通过且字面计数 +3（证明组合样例被真实提取并命中），再在 `audit_doc_ctest_filter` 函数体切片内仅把 `re.search(pattern, t)` 改为 `pattern == t`（count==1），跑真实基线两模式均非零退出，`git checkout --` 还原后均 exit 0 |
| 非字面豁免仅限 shell 变量、`$(` 与尖括号占位；含单独 `$` 尾锚的字面参数不豁免且须真实命中目标 | 脚本审计（非 doctest 套件） | `audit_doc_ctest_filter()`（豁免分支与尾锚判定） | 参数含 `$VAR` / `${VAR}` / `$(` / `<` / `>` 时跳过不计违规（exit 0）；仅含尾锚 `$` 的字面参数照常参与匹配，0 命中时计 `bad`（exit 1） | M3：向受跟踪 `.md` 注入三条 `ctest` 过滤命令，每条 `-R` 参数分别独立写 `$suite`、`${suite}`、`<suite>`（旗标与参数以文字分隔描述），验证两模式 exit 0；再注入参数为 `^sdk_nonexistent$` 的命令验证两模式必 exit 1；保留前三条豁免样本并临时改坏脚本 `r_var` 豁免正则使其不匹配 `$`，验证样本转为非零退出，`git checkout --` 还原脚本与文档后两模式均 exit 0 |

## ENV-7 环境依赖跳过点实测基数时点注记（T-07 K6 后最新口径，2026-12-28）

本注记仅追加新节，原 `:157`（2026-12-16 #567 时点注记）与 `:383` 及所有历史行一字不改，也不在本文件另立判据 D-1 表（遵守 `:240`）。

- `:157` 所记「29 处（`no usable audio device…` 27 + `device queue never accumulated…` 2）」是 **2026-12-16 #567 时点快照值**，其后历史提交曾修改其中 1 处设备能力跳过字面，使 T-07 前当前 master 实测精确字符串基数为 **28 处**（`skipCase("no usable audio device: play never reached Playing")` **26 处** + `device queue never accumulated…` **2 处**），且 `sdk/test/` 下 `env-dep` 代码注释为 **0 命中**。
- T-07 新增 K6（`PublicPlayer Interactive Paths` 的 `Playing clearPlaylist emits PL then SC once without TC or position`）按 ENV-7 既有设备能力守卫惯例，在进入 Playing 超时分支采用单行 `// env-dep: ENV-7` 注释紧邻 `skipCase("no usable audio device: play never reached Playing");` 后 `return;`；进入 Playing 之后的所有断言均为 `REQUIRE`/`CHECK`、不再跳过。
- **K6 合入后的最新实测终值**：设备能力 `skipCase` 合计为 **29 处**（`no usable audio device…` **27** + `device queue never accumulated…` **2**），`// env-dep:` 代码注释从 **0 → 1**（本处即唯一带 `env-dep: ENV-7` 标记的跳过点）。
- 口径不变：`SDL_AUDIODRIVER=dummy` 由 CI workflow 与本地验收统一注入，虚拟声卡下稳定进入 Playing，`skipCase` 不命中；若 `CI=true` 下真命中 `skipCase` 仍由 SkipGuard `FAIL_CHECK` 判红。本注记不以 `audit_invariants.py` 新增 ENV-7 计数审计（双模式审计维持既有规则）。
