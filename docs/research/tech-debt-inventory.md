# 技术债底盘盘点（时点快照）

> **时点**：2026-12-18，`master @ 8564a0f4d`（起点工作树干净；本文件在 `research/tech-debt-inventory` 分支新增，未改任何生产代码、既有文档、CMake、测试或脚本）。
> **来源**：研究票 #607（地图 #606 子票）。只读盘点，**不做裁决**。
> **以源码为准**：本文所有数字与结论均为该时点实测；若日后与源码冲突，以源码为准。行号均为该时点 `master` 行号。
> **口径**：文件行数采用「按行文本」口径（Python `splitlines()`：最后一行无换行符也计 1 行），与 #606 Notes 的 125 / 27,472 一致；`wc -l` 只数换行符，因 7 个生产文件末尾无换行而少 7 行（见 §0）。

---

## 0. 范围、方法、总量

- 首方生产代码 = `sdk/`、`app/` 下 `.cpp/.h/.hpp/.c`，排除 `sdk/3rdparty`、`sdk/test`、`app/tests`、`sdk/cosmos`、`build*`、`package`、`log`。
- 测试代码 = `sdk/test/**`、`app/tests/**` 的 C++ 源码（排除 `sdk/test/thirdparty/doctest`）。
- 检索一律限定目录/用 Python 遍历，未在仓库根做无范围 `grep -rn`（避开 `sdk/3rdparty` 约 8 万文件）。
- 临时分析脚本只放在 `.workbuddy/tmp/techdebt-chart/`（已 gitignore、未提交）；文内命令块为实际执行过的命令/输出摘录。

```text
$ PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/sb.py
prod files 125 newlines 27465          # +7 个无末尾换行文件 = 27472
test files 56 newlines 29846           # +1 个无末尾换行文件 = 29847
no-trailing-nl prod: ['sdk/audio/common/AudioCommon.hpp', 'sdk/audio/decode/AudioDecodeProcess.h',
 'sdk/audio/resample/AudioResample.h', 'sdk/extractor/DataSource.hpp', 'sdk/log/LogWrapper.cpp',
 'sdk/log/LogWrapper.h', 'sdk/utils/ByteUtils.h']
$ PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/facts.py
== LOC prod: (27472, 125)
== LOC test: (29847, 56)
== AppUiTests lines: 4534
== TestSdkSuite lines: 1161
```

**与 #606 Notes 的统计口径更正（汇总，详见各节）**

| # | #606 Notes | 本快照实测 | 说明 |
|---|---|---|---|
| 1 | 长函数（>120 行，生产 `.cpp`，粗略括号匹配）15 个 | **18 个**（`a_giant` 多行签名感知括号匹配） | 原 15 个数值全部复现一致；粗匹配漏掉 3 个多行签名函数：`ASFExtractor::parsePayloadData` 217、`MP3Extractor.cpp` 的静态 `Resync` 172、`AudioDecode::Impl::Impl` 132（§A.2） |
| 2 | 「19 个 extractor」「注册扩展名 19 / map 18」 | 注册项 19 条；**extractor C++ 类 11 个** | 19 是 `REGISTER_EXTRACTOR*` 注册扩展名条数（`ExtractorFactory.cpp:317-347`），不是 19 个类（§C.1） |
| 3 | 首方生产 125 文件 / 27,472 行；测试 56 / 29,847 | 一致 | `wc -l` 为 27,465 / 29,846，差 7 / 1 行纯粹是 7 + 1 个文件无末尾换行（§0 命令） |
| 4 | `FileSource` 4 个静态注入 | 4 个测试钩子中 3 个是延迟注入 setter，**`resetHandleStatsForTest` 是峰值基线重置不是延迟注入** | 另外 `g_openHandles` / `g_peakHandles` 是生产 L2 gauge 的共享静态（§D.2） |
| 5 | `sdk/cosmos` 5 个 5 字节空头 | 一致（均为 `EF BB BF 0D 0A` = UTF-8 BOM + CRLF） | 其中 `SyncQueue.hpp` 被 `ThreadPool.hpp:3` include，而 `ThreadPool.hpp` 本身首方零引用（§B.1） |
| 6 | `test_cosmos.cpp` 479 行仍在测这批头 | 479 行；**7 套件 / 42 用例 / 64 次断言宏调用（静态计数）** | 测的是 `Optional/Lazy/ScopeGuard/Range/Timer/type_name/WorkQueue`，不含 5 个空头、也不含 `ThreadPool.hpp`（§B.2） |
| 7 | 测试接缝 67 处行 | 一致（8 文件：18+8+8+11+2+2+9+9） | 逐项表见 §D.1 |
| 8 | 文档 `file:line`：doc/*.md + AGENTS + README 257 处 / 17 文件；docs/** 1,196 处 / 46 文件 | 一致（257/17；1196/46） | 抽样 52 处核验：**10 命中 / 42 漂移**（严格行号口径），另有 8 处越界引用；见 §E.2 |
| 9 | 平台条件编译：HttpSource.cpp 13 · FileSource.cpp 5 · MusicPlayList.cpp 4 · FileSource.h 1 · mainwindow.cpp 1 ·（utils 各 4） | 一致（生产总计 32 行：24 非工具 + 8 边界工具） | 判断见 §E.1；另测试侧 11 文件 29 行 |

---

## A. 结构债：巨型单元与长函数

解析方法：先屏蔽注释/字符串（保留换行），按花括号配对切出函数定义（含类内联、构造/析构、自由函数；排除 lambda 与控制语句），再对函数体统计分支关键字 `if|for|while|case|catch`、三元 `?`、`&&/||` 与最大花括号嵌套。命令：`PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/a_giant.py`、`a_table.py`。

### A.1 Top 6 巨型文件总表

| 文件 | 行数 | 函数定义数 | >120 行长函数 | 分支关键字 | 三元 `?` | 最大花括号嵌套 | 被测试引用（文件数） |
|---|---:|---:|---:|---:|---:|---:|---|
| `sdk/MusicPlayList.cpp` | 1,874 | 98 | 1（`probeMusicFile` 126） | 183 | 9 | 6 | 13 个测试文件（`test_playlist.cpp` 58 次、`test_random_bag.cpp` 22、`test_http_source.cpp` 22、`test_switch_pending.cpp` 19、`test_scan_thread.cpp` 11、`test_live_source.cpp` 11、`test_playlist_advance.cpp` 10、`test_playback_lifecycle.cpp` 9、`LiveSmoke.cpp` 8、`test_bad_input.cpp` 3、`test_streaming_budget.cpp` 2、`test_player_integration.cpp` 1 等） |
| `app/mainwindow.cpp` | 1,866 | 74 | 2（`musicLayout` 351、`renderPlayerViewState` 172） | 167 | 27 | 5 | 2 个（`app/tests/AppUiTests.cpp` 135 次、`FakeCommandPort.hpp` 2）；**无其他 ctest 目标引用** |
| `sdk/MusicPlayer.cpp` | 1,565 | 97 | 1（`Impl::consumeAudioData` 135） | 138 | 8 | 7 | 12 个（`test_player_integration.cpp` 51、`TestSdkSuite.cpp` 8、`test_player.cpp` 5、`test_switch_pending.cpp` 4、`test_scan_thread.cpp` 4、`test_bad_input.cpp` 4、未编译 `TestMusicPlayer.cpp` 3、其余 5 文件各 1） |
| `sdk/audio/decode/AudioStreamDecoder.cpp` | 1,286 | 45 | 2（`threadFunc` 307、`runFfmpegPacketLoop` 135） | 129 | 11 | 6 | 13 个（`test_stream_decoder.cpp` 59、`test_decode.cpp` 20、`test_playback_position.cpp` 9、`test_playback_lifecycle.cpp` 9、`test_streaming_budget.cpp` 8、`test_live_source.cpp` 8、`LiveSmoke.cpp` 7、`test_stream_decoder_contract.cpp` 6、`test_http_source.cpp` 5、`test_bad_input.cpp` 4、`test_extractor.cpp` 2、`test_packet_supply.cpp` 1） |
| `sdk/extractor/mp3/ID3.cpp` | 1,018 | 26 | 3（`parseV2` 208、`Iterator::findFrame` 169、`Iterator::getstring` 146） | 142 | 3 | 5 | 直接符号引用仅 `test_bad_input.cpp`（3 次）；间接经 MP3 素材：`test_extractor.cpp:756-759`、`TestSdkSuite.cpp:817,923-930`；方法名（≥5 字符）被测试引用 4/21（`getData/initCheck/readAt/version`） |
| `sdk/extractor/asf/ASFExtractor.cpp` | 947 | 21 | 2（`parsePayloadData` 217、`parseDataObject` 208） | 130 | 7 | 6 | 3 个直接（`TestSdkSuite.cpp` 2、`test_extractor_isolated.cpp` 1、`test_extractor.cpp` 1）；间接经 `.wma` 素材：`test_extractor.cpp:827-859`、`TestSdkSuite.cpp:845,1039-1044`；方法名引用 5/16 |

> 命令输出（摘录）：
> ```text
> $ PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/a_giant.py
> == sdk/MusicPlayList.cpp: lines=1874 functions=98 >120=1 branch_kw=183 ternary=9 max_brace_nest=6
> == app/mainwindow.cpp: lines=1866 functions=74 >120=2 branch_kw=167 ternary=27 max_brace_nest=5
> == sdk/MusicPlayer.cpp: lines=1565 functions=97 >120=1 branch_kw=138 ternary=8 max_brace_nest=7
> == sdk/audio/decode/AudioStreamDecoder.cpp: lines=1286 functions=45 >120=2 branch_kw=129 ternary=11 max_brace_nest=6
> == sdk/extractor/mp3/ID3.cpp: lines=1018 functions=26 >120=3 branch_kw=142 ternary=3 max_brace_nest=5
> == sdk/extractor/asf/ASFExtractor.cpp: lines=947 functions=21 >120=2 branch_kw=130 ternary=7 max_brace_nest=6
> Total functions in 6 files: 361  >120: 11
> $ PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/a_tests.py
> == sdk/MusicPlayList.cpp: test files referencing MusicPlayList: 13
> == app/mainwindow.cpp: test files referencing MainWindow: 2
> == sdk/MusicPlayer.cpp: test files referencing MusicPlayer: 12
> == sdk/audio/decode/AudioStreamDecoder.cpp: test files referencing AudioStreamDecoder: 13
> == sdk/extractor/mp3/ID3.cpp: test files referencing ID3: 1
> == sdk/extractor/asf/ASFExtractor.cpp: test files referencing ASFExtractor/ASF::: 3
> ```

### A.2 全部生产 `.cpp` 中 >120 行的函数（实测 18 个）

| 行数 | 位置 | 函数 | 分支关键字 | `?` | `&&/\|\|` | 花括号嵌套 |
|---:|---|---|---:|---:|---:|---:|
| 351 | `app/mainwindow.cpp:305-655` | `MainWindow::musicLayout` | 6 | 1 | 0 | 2 |
| 307 | `sdk/audio/decode/AudioStreamDecoder.cpp:557-863` | `AudioStreamDecoder::threadFunc` | 45 | 1 | 12 | 6 |
| 217 | `sdk/extractor/asf/ASFExtractor.cpp:678-894` | `ASFExtractor::parsePayloadData` † | 43 | 1 | 0 | 5 |
| 208 | `sdk/extractor/mp3/ID3.cpp:113-320` | `ID3::parseV2` | 35 | 0 | 4 | 5 |
| 208 | `sdk/extractor/asf/ASFExtractor.cpp:469-676` | `ASFExtractor::parseDataObject` | 36 | 0 | 3 | 5 |
| 206 | `sdk/extractor/wav/WAVExtractor.cpp:110-315` | `WAVExtractor::init` | 36 | 2 | 16 | 6 |
| 172 | `sdk/extractor/mp3/MP3Extractor.cpp:59-230` | `Resync` † | 21 | 0 | 2 | 5 |
| 172 | `sdk/audio/decode/AudioDecodeProcess.cpp:61-232` | `AudioDecodeProcess::init` | 29 | 0 | 1 | 5 |
| 172 | `app/mainwindow.cpp:1595-1766` | `MainWindow::renderPlayerViewState` | 25 | 4 | 17 | 5 |
| 169 | `sdk/extractor/mp3/ID3.cpp:702-870` | `ID3::Iterator::findFrame` | 32 | 0 | 5 | 5 |
| 146 | `sdk/extractor/mp3/ID3.cpp:525-670` | `ID3::Iterator::getstring` | 13 | 0 | 3 | 3 |
| 145 | `sdk/extractor/mp3/MP3Extractor.cpp:232-376` | `MP3Extractor::MP3Extractor` | 16 | 0 | 2 | 5 |
| 145 | `sdk/extractor/flac/FLACExtractor.cpp:96-240` | `FLACExtractor::init` | 17 | 0 | 0 | 5 |
| 143 | `sdk/extractor/aiff/AIFFExtractor.cpp:90-232` | `AIFFExtractor::init` | 19 | 3 | 2 | 5 |
| 135 | `sdk/audio/decode/AudioStreamDecoder.cpp:1068-1202` | `AudioStreamDecoder::runFfmpegPacketLoop` | 19 | 1 | 4 | 5 |
| 135 | `sdk/MusicPlayer.cpp:909-1043` | `MusicPlayer::Impl::consumeAudioData` | 22 | 0 | 11 | 6 |
| 132 | `sdk/audio/decode/AudioDecode.cpp:68-199` | `AudioDecode::Impl::Impl` † | 21 | 0 | 1 | 3 |
| 126 | `sdk/MusicPlayList.cpp:894-1019` | `MusicPlayList::probeMusicFile` | 9 | 2 | 5 | 5 |

† = #606 的 15 个清单未含（多行签名被单行正则漏掉）。原 15 个的行数/起止行逐项一致。复现命令：`PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/a_table.py`。

### A.3 逐文件可拆边界观察（只观察，不裁决）

| 文件 | 函数分布（起止行区间） | 改动风险 | 可拆边界观察 |
|---|---|---|---|
| `sdk/MusicPlayList.cpp` | 匿名辅助/路径归一 `:43-177`；`deriveMusicId` `:253-304`；随机袋 `:556-741`；`*ForTest` `:769-811`；扫描拒绝/汇总 `:813-885`；探测/入列 `:886-1169`；列表编辑 sync `:1171-1349`；选曲 `:1351-1372`；播放任务/切换状态机 `:1393-1867`（`beginSwitch` `:1583-1673` 91 行） | 高：单 TU 同时持扫描、随机、列表编辑、播放任务切换 5 组状态；`beginSwitch`/`installSwitchTask`/`commitSwitch` 依赖同一组 mutex 与回调时序（`putMusicPlayListCurBuf`/`onMusicPlayListError`） | 明显边界：①扫描（匿名扫描 + 探测/拒绝汇总）②随机袋（`reshuffleRandomBag`/`tryRandomCandidates` 等）③列表编辑 ④播放任务/切换状态机。但共享成员多、匿名 helper 在文件内；需先抽内部头再拆，非纯搬文件 |
| `app/mainwindow.cpp` | 匿名/列表委托 `:30-204`；构造 `:206-303`；`musicLayout` 305-655（351 行，UI 搭建）；窗口状态/事件 `:657-1133`；列表过滤模型 `:1135-1321`；排序/扫描动作 `:1327-1503`；拖放/初始化/渲染 `:1505-1866`（`renderPlayerViewState` 172 行） | 中高：`AppUiTests` 135 处引用；`musicLayout` 把控件创建/布局/信号连接揉在一处，任何控件改动集中冲突 | 可拆：①布局构建与控件初始化（`musicLayout` 可按区块拆小函数）②`renderPlayerViewState` 纯状态投影 ③列表过滤/可见行模型（`computeVisibleGlobals`/`rebuildRows`/`applyFilter`）。但大量成员控件直接互连，抽类需改 `app_core` 成员与 UI 测试可达面 |
| `sdk/MusicPlayer.cpp` | `Impl` 声明 `:22-180`；构造/析构 `:181-235`；控制命令入队 `:237-427`；`*ForTest` `:437-476`；播放控制/设备 `:478-826`；预填充/消费/错误 `:828-1118`；列表回调/切歌收尾 `:1139-1328`；位置/状态/工具 `:1330-1422`；`MusicPlayer` 薄转发 `:1424-1564`（约 30 个 4 行 wrapper） | 中高：控制队列/解码回调/位置上报三线在同一 `Impl`；`consumeAudioData` 135 行含 ring→write 与位置节流 | 可拆：①`MusicPlayer` 公共转发层（薄）②`Impl` 播放控制/列表编辑回调③消费与预填充循环④错误/位置上报。注意 `MusicPlayer.cpp` 的 `Impl` 在头文件仅前置声明（`MusicPlayer.h:115-116`），内部拆分不改公开头可行，但会新增内部 TU 与 CMake 源列表，须过 ctest 目标数锁定（不新增 ctest 目标即可） |
| `sdk/audio/decode/AudioStreamDecoder.cpp` | 构造/启动/停止/seek `:25-288`；度量/回调 `:290-530`；`threadFunc` 557-863；回调与写 ring `:865-1047`；FFmpeg 包循环 `:1050-1202`；live 重连 `:1204-1286` | 高：线程生命周期 + 原生/FFmpeg 双解码路径 + seek/abort 共用一个状态机；改动直接落在解码线程 | 可拆：①线程主循环 `threadFunc` 内原生解码分支与 FFmpeg 分支分离②FFmpeg 包循环 `runFfmpegPacketLoop`③live 重连状态机 `reconnectForLiveCore`④指标访问器。但 `threadFunc` 与成员状态耦合最紧，拆函数不改善并发风险 |
| `sdk/extractor/mp3/ID3.cpp` | `MemorySource` `:20-37`；构造/析构 `:44-86`；同步安全解析 `:99-111`；`parseV2` `:113-320`；去同步化 `:322-429`；`Iterator` `:431-870`；`getAlbumArt` `:890-982`；`parseV1` `:984-1018` | 中：纯解析、无并发；但 `parseV2` 208 行 + `Iterator::findFrame` 169 + `getstring` 146，坏输入边界多，改动易破坏输入 55 例/格式矩阵 | 可拆：①ID3v2 头/帧解析与 Iterator 游标②去同步化工具③封面提取④v1 尾标。可独立成 `id3_*` 内部源（但当前 extractor 是 `GLOB_RECURSE`，自动编译，见表露风险） |
| `sdk/extractor/asf/ASFExtractor.cpp` | 头部/工具 `:17-105`；构造 `:107-125`；`init`/FFmpeg 分支 `:127-301`；packet 定位 `:303-356`；`parseHeaderObject` `:370-468`；`parseDataObject` `:469-676`；`parsePayloadData` `:678-894`；对象 dump `:896-947` | 中高：三段解析 99+208+217 行共享 offset/GUID 校验；`parseDataObject` 与 `parsePayloadData` 的越界/padding 分支密集 | 可拆：对象读取器（Header/Data/Payload 三个函数，含公共 GUID/offset helper 抽小函数）与 FFmpeg demux 初始化路径分离。主要收益是降单函数长度而非删代码 |

---

## B. 死代码 / 空壳头

### B.1 `sdk/cosmos` 头文件实测（`Any.hpp` 等 5 个空头 + 4 个零引用头）

```text
$ wc -lc sdk/cosmos/Any.hpp sdk/cosmos/SharedptrUtil.hpp sdk/cosmos/SyncQueue.hpp sdk/cosmos/Variant.hpp sdk/cosmos/function_traits.hpp
  1  5 sdk/cosmos/Any.hpp
  1  5 sdk/cosmos/SharedptrUtil.hpp
  1  5 sdk/cosmos/SyncQueue.hpp
  1  5 sdk/cosmos/Variant.hpp
  1  5 sdk/cosmos/function_traits.hpp
$ PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/b_facts2.py
Any.hpp                len=5 hex=ef bb bf 0d 0a
SharedptrUtil.hpp      len=5 hex=ef bb bf 0d 0a
SyncQueue.hpp          len=5 hex=ef bb bf 0d 0a
Variant.hpp            len=5 hex=ef bb bf 0d 0a
function_traits.hpp    len=5 hex=ef bb bf 0d 0a
```

5 个头的内容**只有 UTF-8 BOM + CRLF**，没有任何声明/注释（解析结果 `textlines=1`）。首方全部源码（含 `sdk/test`、`app/tests`）中对它们的 include/文本引用：

| 头文件 | 字节 | 首方 include 数 | 说明 |
|---|---:|---:|---|
| `sdk/cosmos/Any.hpp` | 5 | 0 | 0 文本引用 |
| `sdk/cosmos/SharedptrUtil.hpp` | 5 | 0 | 0 文本引用 |
| `sdk/cosmos/SyncQueue.hpp` | 5 | 1 | 仅 `sdk/cosmos/ThreadPool.hpp:3` `#include "SyncQueue.hpp"` |
| `sdk/cosmos/Variant.hpp` | 5 | 0 | 0 文本引用 |
| `sdk/cosmos/function_traits.hpp` | 5 | 0 | 0 文本引用 |
| `sdk/cosmos/Range.hpp` | 2,313 | 1（`test_cosmos.cpp`） | 生产零引用 |
| `sdk/cosmos/ScopeGuard.hpp` | 891 | 1（`test_cosmos.cpp`） | 生产零引用 |
| `sdk/cosmos/ThreadPool.hpp` | 8,179 | 0 | **含测试在内零引用**；仅自身 include 空头 `SyncQueue.hpp` |
| `sdk/cosmos/Timer.hpp` | 2,987 | 2（`WorkQueue.hpp`、`test_cosmos.cpp`） | 生产仅经 `WorkQueue.hpp` 间接使用；直接生产引用 0 |

其余 cosmos 头有引用：`Lazy.hpp`→1（`AudioStreamDecoder.h`）、`NonCopyable.hpp`→26 处 include、`Optional.hpp`→1、`WorkQueue.hpp`→3、`type_name.hpp`→4（含测试）。生产/测试引用数命令：`PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/deadscan.py`（索引 181 个首方源文件；输出见上）。

### B.2 `sdk/test/unit/test_cosmos.cpp` 覆盖

```text
$ wc -l sdk/test/unit/test_cosmos.cpp
479 sdk/test/unit/test_cosmos.cpp
$ grep -c "TEST_SUITE(" sdk/test/unit/test_cosmos.cpp   → 7
$ grep -c "TEST_CASE("  sdk/test/unit/test_cosmos.cpp   → 42
$ grep -oE "\b(CHECK|REQUIRE)[A-Z_]*\(" sdk/test/unit/test_cosmos.cpp | wc -l → 64
$ grep -oE "\b(CHECK|REQUIRE)[A-Z_]*\(" sdk/test/unit/test_cosmos.cpp | sort | uniq -c
     21 CHECK(       40 REQUIRE(       1 CHECK_FALSE(   1 REQUIRE_FALSE(   1 REQUIRE_THROWS(
```

| 套件（TEST_SUITE） | 起始行 | TEST_CASE 数 | 被测头 |
|---|---:|---:|---|
| `Cosmos::Optional` | 18 | 13 | `Optional.hpp` |
| `Cosmos::Lazy` | 116 | 2 | `Lazy.hpp` |
| `Cosmos::ScopeGuard` | 159 | 2 | `ScopeGuard.hpp`（零引用头） |
| `Cosmos::Range` | 174 | 6 | `Range.hpp`（零引用头） |
| `Cosmos::Timer` | 228 | 7 | `Timer.hpp`（生产仅经 WorkQueue 用） |
| `Cosmos::type_name` | 290 | 5 | `type_name.hpp` |
| `Cosmos::WorkQueue` | 333 | 7 | `WorkQueue.hpp`（含 #142 修复后的 7 用例） |
| **合计** | — | **42** | 7 套件；64 次断言宏调用（静态计数，运行时因循环可能更多） |

`#include` 清单（`test_cosmos.cpp`）：`Lazy.hpp, Optional.hpp, Range.hpp, ScopeGuard.hpp, Timer.hpp, WorkQueue.hpp, type_name.hpp, doctest.h` + STL。**5 个空头与 `ThreadPool.hpp` 均不在任何测试 include 中**（`ThreadPool.hpp` 无任何首方引用）。

### B.3 首方其它零引用头 / 零调用函数 / 未编译源文件候选

1. **其它零引用头（生产+测试全首方范围，排除 cosmos）**：仅 1 个 —— `sdk/test/mocks/AudioMocks.hpp`（34 行，定义 `MockAudioDecodeCallback` / `MockAudioDataCallback`），`#include` 0、文件名文本引用 0、两个类名在其它文件出现 0。命令：`PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/b_more.py` 输出 `sdk/test/mocks/AudioMocks.hpp nameMentions=0 cmakeMentions=False`。生产头没有其它零引用头（公共头 `sdk/include/soundbridge/*.h` 均由 app/sdk 引用）。
2. **零调用函数候选（按标识符全首方出现次数=1 筛，排除构造/析构/运算符）**：
   - `sdk/utils/ByteUtils.cpp:39-44` `vx_htons`：标识符全首方只出现 1 次（定义处；头文件未声明）；**互逆的 `vx_ntohs`（`:30-35`）同样只出现 1 次**（`vx_` 四函数中 `vx_ntohs/vx_htons` 均无调用；`vx_ntohl` 被 `ntohl` 调用、`vx_htonl` 被 `htonl`/`hton64` 调用）。
   - `ByteUtils.h/.cpp` 的 `MakeFourCCString` 仅在 `test_utils.cpp` 调用、`ieee754_80bits_to_long_double` 仅 `AIFFExtractor.cpp` 调用；`ntohl/htonl/ntoh64/hton64` 生产零调用（`test_utils.cpp` 单测；`DataSource.hpp` 用 `ntoh64`？见 `b_facts2.py` 输出 `ntoh64`：`DataSource.hpp:1` 为注释/引用）。
   - `ThreadPool.hpp` 内全部成员函数（260 行）在全首方无任何调用/实例化（零 include）；`Range.hpp`/`ScopeGuard.hpp`/`Timer.hpp` 的函数生产零调用、仅 `test_cosmos.cpp` 使用。
   - 证据命令/输出：
     ```text
     $ PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/b_facts2.py
     vx_ntohs        total_files=1 ByteUtils.cpp:1
     vx_htons        total_files=1 ByteUtils.cpp:1
     vx_ntohl        total_files=1 ByteUtils.cpp:2
     vx_htonl        total_files=1 ByteUtils.cpp:4
     ntohl           total_files=4 DataSource.hpp:1, test_utils.cpp:2, ByteUtils.cpp:1, ByteUtils.h:1
     htonl           total_files=3 test_utils.cpp:2, ByteUtils.cpp:1, ByteUtils.h:1
     ntoh64          total_files=4 DataSource.hpp:1, test_utils.cpp:2, ByteUtils.cpp:1, ByteUtils.h:1
     hton64          total_files=3 test_utils.cpp:2, ByteUtils.cpp:1, ByteUtils.h:1
     ```
3. **未被编译进任何目标的 `.cpp`（实测 7 个，全部在 `sdk/test/` 根，旧独立 main 测试）**：
   `TestAudioDecode.cpp`(185 行, hasMain)、`TestAudioDevice.cpp`(149, hasMain)、`TestAudioResample.cpp`(138, hasMain)、`TestFFmpegAudioDecode.cpp`(1 行, 空文件无 main)、`TestFileSearch.cpp`(40, hasMain)、`TestLogWrapper.cpp`(26, hasMain)、`TestMusicPlayer.cpp`(75, hasMain)；合计 614 行。`sdk/test/CMakeLists.txt` 与其它 CMakeLists 均未引用（`compiled_check.py` 扫描 12 个 CMakeLists、100 个 `.cpp`）。生产 `.cpp` 全部被编译：`sdk/extractor/CMakeLists.txt:14` 用 `GLOB_RECURSE "*.cpp"`，其余库由显式源列表覆盖。

---

## C. 重复实现

### C.1 Extractor 族（19 条注册 / 11 个类）

- **注册面**：`sdk/extractor/ExtractorFactory.cpp:317-347` 共 19 条 `REGISTER_EXTRACTOR*`（`grep -c "^REGISTER_EXTRACTOR" sdk/extractor/ExtractorFactory.cpp` → 19）。类只有 11 个：`WAV, AAC, MP3, FLAC, M4A, OGG, AIFF, ASF, APE, MKV, HLS`（`.wav/.aac/.mp3/.flac/.m4a/.ogg/.aiff/.aif/.asf/.ape/.mkv/.wma/.mka/.au/.w64/.nsp/.amr/.opus/.m3u8`；`.aif` 复用 AIFF、`.wma` 复用 ASF、`.ma/.w64/.nsp/.amr/.opus` 复用 MKV）。
- **代码规模**（`wc -l`，11 个 `.cpp` 合计 3,760 行）：AAC 245、AIFF 274、APE 265、ASF 947、FLAC 240、HLS 256、M4A 175、MKV 179、MP3 450、OGG 212、WAV 315。
- **共同套路实测**（`PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/c_extractors.py`）：
  - `readHeader(DataSourceBase*, uint8_t*, size_t)` 同名静态 helper **9 份逐字同构**（AIFF:11、APE:70、ASF:17、FLAC:8、M4A:10、MKV:10、MP3:12、OGG:98、WAV:10；各 7 行左右）；AAC 另有 5 参数版 `readHeader(source, offset, buf, size)`（`:23`）。
  - 10/11 个类有 `sniff(DataSourceBase*)`（HLS 无）；9 个有 `reader()` 惰性建帧/包读取器；10 个有 `packetAt(size_t)`；7 个有 `seekPacketByte`；9 个有 `packetBytePosition()`；6 个在构造函数 `m_initCheck = init()`（AAC/AIFF/ASF/FLAC/OGG/WAV）；11 个都出现 `normalizeAudioSpec` 与 `AUDIO_CODEC_ID_*`。
  - 9 个 `packetAt` 同构（21–24 行）：`index == 0` 时复位/回段首 + `m_nextPacketIndex = 0`，`else if (index != m_nextPacketIndex) return nullptr`，再 `nextPacket` 并 `++m_nextPacketIndex`。差值主要是 reader 类型（`FLACFrameReader/MP3FrameReader/PcmPacketReader/PacketCursor`）与 AIFF 多一步 `AudioBuffer2HostEndian`（`AIFFExtractor.cpp:80`）。
  - 7 个 `seekPacketByte` 几乎同构（AAC 15 / APE 13 / ASF 13 / FLAC 13 / M4A 13 / MKV 13 / MP3 15 行）。
- **FLAC / AIFF / WAV / MP3 细比**（四份 init 结构）：

| 项 | `FLACExtractor::init` `:96-240`（145 行） | `AIFFExtractor::init` `:90-232`（143 行） | `WAVExtractor::init` `:110-315`（206 行） | `MP3Extractor` 构造 `:232-376`（145 行；无 `init()`） |
|---|---|---|---|---|
| 入口 | 读 4B `"fLaC"` 魔数；失败 `NO_INIT` | 循环 chunk：`FORM`→`AIFF/AIFC` 判格式 | 读 12B `RIFF/WAVE` 头；校验 | `Resync()` 找首帧（`:59-230` 静态函数 172 行） |
| 元数据循环 | `while(1)` 读 4B meta 块头（type/len），只处理 STREAMINFO，其余只 `offset += size`（`:113-205`） | `while(1)` chunk：COMM/FVER/SSND，未知 chunk 跳过计上限 15、循环尾统一偶数字节 padding（`:200-222`） | `while(remainingSize >= 8)` chunk：fmt/data，白名单 + 位深/通道校验 + EXTENSIBLE 分支（`:125-312`） | `Resync` 内部找连续 3 帧校验；跳过 ID3v2；无块循环 |
| `AudioSpec` 来源 | STREAMINFO 位域解析 `:147-183` | COMM 18B + 80-bit sampleRate `:128-147` + `commonChunk2AudioSpec` `:234-244` | `fmt ` 块位域 `:167-255`；data 块 `:256-308` | 首帧头 `:261-314` + 估算时长（首帧码率）`:291-312` |
| 尾部/收尾 | 预读 4B 帧同步仅日志 `:207-224`；`normalizeAudioSpec`；返回 `NO_ERROR` | `normalizeAudioSpec`；返回 `OK` | `normalizeAudioSpec`；返回 `OK`（在 data 分支 `:307-308`） | ID3 `COM`/`COMM` 扫描 iTunSMPB 日志 `:317-349`；去掉尾部 128B `TAG` `:362-369`；`normalizeAudioSpec`；`m_initCheck = OK` |
| 播放期 | 惰性 `FLACFrameReader` + `packetAt`/`seekPacketByte` | 惰性 `PcmPacketReader` + `packetAt`（逐包大端换序） | 惰性 `PcmPacketReader` + `packetAt` | 惰性 `MP3FrameReader` + `packetAt`/`seekPacketByte`/`getMetaData` |

  共享的只是骨架（读头→循环块→填 `AudioSpec`→`normalizeAudioSpec`→惰性 reader+顺序 `packetAt`），各格式字节布局完全不同：四处 `init` 之间**逐行完全相同行 0–11 行（仅 `{`、`break;`、`return NO_INIT;`、`normalizeAudioSpec` 等模板行）**。**真源**是各格式解析器自身；可抽的是 9 份 `readHeader`、7 份 `seekPacketByte`、9 份 `packetAt` 顺序守卫和 `readHeader`/`normalizeAudioSpec`/包顺序约定，不是格式解析本身。**改哪边会静默漂移**：`ExtractorHelper` 的包顺序约定或 `ExtractorFactory` 出口契约改了而某个 extractor 的 `packetAt`/`seekPacketByte` 复制体没跟改 → 该格式静默读错位置或漏拒绝。

### C.2 Audio Decode 族（`FLACDecode` / `VorbisDecode` / `AudioDecode` / `AudioDecodeProcess`）

- 规模：`AudioDecode.cpp` 533 行 / 22 函数；`FLACDecode.cpp` 440 / 22；`VorbisDecode.cpp` 397 / 17；`AudioDecodeProcess.cpp` 232 / 5。`AudioStreamDecoder.cpp` 1,286 / 45 为总调度。
- 三路解码器共同接口/套路（`c_decode.py` 实测）：
  - 方法名交集：`decode(const char*, ssize_t)` 与 `decode(AudioBufferPtr&)` 在 `AudioDecode`、`FLACDecode`、`VorbisDecode` 三处都有；`setAbortFlag(std::atomic<bool>*)` 在 `FLACDecode.cpp:175` 与 `VorbisDecode.cpp:386` 两份 4 行实现逐字同构。
  - 共享成员：`m_callback`（AudioDecode 5 次 / FLAC 2 / Vorbis 3）、`m_abortFlag`（FLAC 6 / Vorbis 4）、`onAudioDecodeCallback` 发射路径 3 处各 1；`m_decSpec` 行缓冲分配/释放模式在两处重复：`FLACDecode.cpp:373-410` 与 `VorbisDecode.cpp:129-176`（`lineData/lineSize` 按声道 new[]/delete[] + `bitsPerSample>>3` + `getAudioFormatByBitPreSample`）。FLAC 返回 `NO_ERROR` 语义、Vorbis `decodeOne()` 返回 0/1/<0、AudioDecode 返回 0/<0——**三套错误返回约定并存**（调用点 `AudioStreamDecoder.cpp:865-1047` 与 `AudioDecodeProcess.cpp:114-231` 分别适配）。
  - `AudioDecodeProcess::init` 里 **3 份逐字重复的收尾块**（`:125-135`、`:167-177`、`:218-229`）：`mergeDecodeBuffer(m_decBuf, m_decBufVec); m_decBufVec.clear(); bytesPreMs = ...; if (bytesPreMs == 0) ... else m_spec.durationMs = m_decSize*1000/bytesPreMs;`。命令：
    ```text
    $ grep -n "bytesPreMs == 0" sdk/audio/decode/AudioDecodeProcess.cpp | wc -l  → 3
    $ grep -n "bytesPreMs" sdk/audio/decode/AudioDecodeProcess.cpp
    127,128,134, 169,170,176, 221,222,228   （三组同构）
    ```
- **真源 / 漂移风险**：`AudioCodecID` 与 codec 能力由 `sdk/audio/common/AudioCommon.hpp` 定义，三路各自解释。改「单包跳过/连续失败阈值」（`AudioDecode.cpp:439-459` 与 `VorbisDecode.cpp:291` 的 `OV_HOLE`/`m_consecutiveHoles` 各自实现）或改「seek 语义」，只改一边会静默产生两套坏输入行为；`AudioDecodeProcess` 的 3 份时长收尾块若只改 1 处，则同一 `AudioDecodeProcess` 对 FLAC/Vorbis/ffmpeg 的 `durationMs` 口径分叉。

### C.3 `sdk/player_impl.cpp` 的 `PlayerCallbacksAdapter` 快照 vs 引擎状态

- 新公开 API 层：`sdk/include/soundbridge/player.h`（138 行）为公开契约；`sdk/player_impl.cpp`（427 行）里 `PlayerCallbacksAdapter`（`:9-154`）实现 `sdk::MusicPlayerListener` 并**自持一份镜像快照**：

| 适配器快照字段 | 声明 | 写入点 | 读出口 | 引擎真源 |
|---|---|---|---|---|
| `m_currentIndex`（int，初值 -1） | `player_impl.cpp:153` | `:39`（onListCurrentIndex） | 仅用于查名 `:94` | `MusicPlayer::Impl::m_curMusicProperties`（`MusicPlayer.cpp:130`）/ `MusicPlayList::m_selectMusicProperties` |
| `m_currentTrackName`（string） | `:150` | `:41`、`:95` | `currentTrackName()` `:122-126` → `Player::currentTrackName()` `:382-385` | `MusicIndex` / `FileProperties::fileName` |
| `m_duration`（uint64，0） | `:151` | `:52`（onDuration） | `duration()` `:110-114` | `property->signalProperties.durationMs`（`MusicPlayList.h:88`，`MusicPlayer.cpp:1157` 发布） |
| `m_position`（uint64，0） | `:152` | `:63`（onPosition） | `position()` `:116-120` | `AudioStreamDecoder::positionMs()` / `signalProperties.curPositionMs`（`MusicPlayList.h:87`） |
| `m_trackNames`（map<int,string>） | `:147` | 仅 `onPlaylistChanged` `:84-93` | `:40` 查当前名 | `MusicPlayList::m_musicListProperties`（`MusicPlayList.h:225`） |
| `m_durations`（map<int,uint64>） | `:148` | 仅 `:84-93`（整表 clear+重建） | `trackDuration(index)` `:130-135` | 同上 `signalProperties.durationMs` |
| `m_directories`（map<int,string>） | `:149` | 仅 `:84-93` | `trackDirectory(index)` `:137-142` | 同上 `fileProperties.fileDir`（URL 置空，`MusicPlayer.cpp:1179-1181`） |
| `m_mutex`（mutable std::mutex） | `:146` | 全部快照读写加锁 | — | — |

- 引擎事件入口：`MusicPlayer::Impl::putMusicPlayListCurBuf`（`MusicPlayer.cpp:1139-1162`）按 `TC → DC → PC` 同步调 listener；`updateMusicList`（`:1164-1186`）构造 `std::list<MusicIndex> m_musicListIndex`（`:132` 成员）再 `onMusicPlayerMusicListChanged`；`onMusicPlayerError` 直接转发（`player_impl.cpp:102-108`）。
- **真源是引擎侧 `MusicPlayList::m_musicListProperties` / `signalProperties`，不是适配器 map**（适配器只缓存「发布点快照」，见 `player_impl.cpp:89-91` 注释与 `player.h:100-115` 契约注释）。**改哪边会静默漂移**：① 引擎若在发布后更新某条 `durationMs`（例如探测补值）或新增列表字段，`MusicIndex` 与适配器 map 不会自动跟改，`Player::trackDuration()` 静默返回旧值；② 引擎改回调发射条件/顺序（如 `putMusicPlayListCurBuf` 三连发、`updateMusicList`）而 `PlayerCallbacksAdapter` 的 `m_trackNames/m_currentIndex` 推导逻辑（`:35-46, 94-95`）未同步 → `currentTrackName`/`trackDuration` 静默错位；③ `Player::Impl` 对 `duration/position/currentTrackName/trackDuration/trackDirectory` 全部只读适配器（`:214-222`），没有回查引擎的兜底。
- 规模：适配器 154 行，占 `player_impl.cpp` 427 行的 36%；7 个状态字段 + 1 mutex 中 3 个是 `std::map` 副本。

### C.4 测试 helper 与生产 helper 的重复样本

| 重复样本 | 生产侧 | 测试侧 | 规模/相似度 | 真源 / 静默漂移 |
|---|---|---|---|---|
| Socket 平台 helper | `sdk/extractor/HttpSource.cpp:66-112`（`Socket`/`closeSocket`/`setSocketTimeout`/`sendAll`） | `sdk/test/mocks/HttpMocks.hpp:45-98`（`closeSocket`/`ensureWinsock`/`setRecvTimeout`/`sendAll`） | `closeSocket` 1.00、`sendAll` 0.91（`difflib.SequenceMatcher` 行文本比）；`_WIN32` 指令：HttpSource 13 条 vs HttpMocks 3 条 | 真源是生产 `HttpSource`（对端语义）。mock 另抄一份平台分支，若生产改 `send` 超时/返回语义而 mock 不改，测试对真实链路假绿 |
| 头部/整数解析 helper | `HttpSource.cpp:307-328`（`lowerCopy` 8 行、`parseInt64` 12 行） | `HttpMocks.hpp:101-138`（`lowerCopy` 7 行、`parseInt64` 12 行、`parseRange`） | 相似度 `lowerCopy` 0.77、`parseInt64` 0.71（逻辑等价、类型/迭代器写法不同）；`parseRange` 只在 mock 侧为服务端 Range 报文单独实现 | 真源在 `HttpSource` 的报文解析；mock 自己的 Range 解析若与生产对 `Content-Range`/`Range` 解释不一致 → 测试覆盖的是 mock 的假设 |
| 合成容器素材 vs 生产解析 | `WAVExtractor.cpp:110-315` / `AIFFExtractor.cpp:90-274` | `SyntheticWav.hpp`（85 行，写 44B RIFF 头+PCM/24bit）、`SyntheticAiff.hpp`（180 行，写 FORM/COMM/SSND、80-bit 采样率、chunk padding）、`SyntheticWavFixture.hpp`（88 行） | 两套独立编解码实现（写入器 265 行 vs 解析器 589 行）；测试只按写入器布局断言 | 真源是格式规范 + 生产 parser；测试 fixture 是另一份手工实现。生产 parser 若调整接受边界（如 EXTENSIBLE、padding、24-bit），fixture 不会自动跟随；只改 fixture 或只改 parser 都会让判据/真实素材覆盖悄悄错位 |
| 回调监听者替身 | `sdk/MusicPlayer.h:45-56`（`MusicPlayerListener` 6 虚方法）+ `MusicPlayer.cpp` 发射序列 | `sdk/test/mocks/PlayerMocks.hpp`（345 行：`MockPlayerCallbacks` + `MockMusicPlayerListener`）；`sdk/test/TestSdkSuite.cpp`/`TestMusicPlayer.cpp` 内的 listener 定义 | 回调签名在 3 处以上重复实现（`PlayerMocks.hpp`、未编译 `TestMusicPlayer.cpp`、`TestSdkSuite.cpp`） | 真源 `MusicPlayer.h` 虚接口；新增回调时编译器会报未覆写（protected），但顺序断言（`eventSequence`）是替身自己的状态机，引擎顺序变化时由测试侧维护 |
| 音频设备替身 | `sdk/audio/device/AudioDevice.cpp`（351 行）/`IAudioDevice.h`（39 行） | `sdk/test/mocks/AudioDeviceDouble.hpp`（136 行，实现同一 `IAudioDevice` 并记录 `openCalls/startCalls/writeCalls/zeroWriteCalls`、`getQueuedBytes`/`clearQueue`） | 同接口 14 个虚方法的重实现；替身仅 136 行 | 真源 `IAudioDevice.h` 语义（如 `start` 幂等成功、`getQueuedBytes` 口径）。设备实现语义变动而 double 未改 → 测试把旧语义当真 |

---

## D. 生产测试接缝（`ForTest` / 「仅供测试」67 处行）

检索口径：生产 `.cpp/.h/.hpp` 中同时匹配子串 `ForTest` 或 `仅供测试` 的行（`facts.py` 输出与 #606 完全一致：18+8+8+11+2+2+9+9 = 67）。命令：

```text
$ PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/facts.py
sdk/MusicPlayer.cpp                           18 lines: [53, 54, 55, 56, 123, 437, 443, 455, 460, 463, 1546, 1548, 1551, 1553, 1556, 1558, 1561, 1563]
sdk/MusicPlayer.h                              8 lines: [103, 104, 105, 106, 107, 109, 110, 112]
sdk/MusicPlayList.cpp                          8 lines: [601, 769, 777, 786, 789, 794, 800, 1399]
sdk/MusicPlayList.h                           11 lines: [273, 275, 292, 294, 295, 298, 300, 302, 304, 306, 460]
sdk/audio/decode/AudioStreamDecoder.cpp        2 lines: [368, 373]
sdk/audio/decode/AudioStreamDecoder.h          2 lines: [100, 101]
sdk/extractor/FileSource.cpp                   9 lines: [16, 19, 23, 187, 234, 240, 245, 250, 290]
sdk/extractor/FileSource.h                     9 lines: [40, 42, 46, 48, 49, 51, 53, 55, 56]
```

### D.1 67 处逐项表

记号：`声明` / `定义` / `注释` / `调用点`；`实例` = 对象成员，`静态` = 进程级 static/类静态。跨测试污染风险按「同一测试进程顺序执行（UnitTests 单进程；`-j4` 为多进程）」评估。

| # | 文件:行 | 标记/符号 | 形式 | 默认值 / 归零纪律 | 现有清除/守卫 | 跨测试污染风险 |
|---:|---|---|---|---|---|---|
| 1 | `sdk/MusicPlayer.h:103` | `queuedBytesForTest` 注释（ADR 0010） | 注释 | — | — | — |
| 2 | `sdk/MusicPlayer.h:104` | `size_t queuedBytesForTest() const;` | 声明·实例 | 无设备/未 open 返回 0 | 不适用（纯读） | 无（实例） |
| 3 | `sdk/MusicPlayer.h:105` | `metricsForTest` 注释（ADR 0010） | 注释 | — | — | — |
| 4 | `sdk/MusicPlayer.h:106` | `StreamMetrics metricsForTest() const;` | 声明·实例 | 无任务/无解码器返回 `StreamMetrics{}`（零值） | 不适用（纯读快照） | 无 |
| 5 | `sdk/MusicPlayer.h:107` | `retiredTaskExpiredForTest` 注释（ADR 0011） | 注释 | — | — | — |
| 6 | `sdk/MusicPlayer.h:109` | `bool retiredTaskExpiredForTest() const;` | 声明·实例 | `m_musicList==nullptr` → true；只观察不回收 | 不适用（只读 weak_ptr） | 无 |
| 7 | `sdk/MusicPlayer.h:110` | `setAudioDeviceForTest` 注释（ADR 0011） | 注释 | — | — | — |
| 8 | `sdk/MusicPlayer.h:112` | `bool setAudioDeviceForTest(shared_ptr<IAudioDevice>);` | 声明·实例 | 非测试不调；设备已 open 或 null 拒绝 | 仅 play 前；由对象生命周期释放 | 无（实例级；见下 m_replacedAudioDev） |
| 9 | `sdk/MusicPlayer.cpp:53` | `Impl::queuedBytesForTest` 声明 | 声明·实例 | — | — | — |
| 10 | `sdk/MusicPlayer.cpp:54` | `Impl::metricsForTest` 声明 | 声明·实例 | — | — | — |
| 11 | `sdk/MusicPlayer.cpp:55` | `Impl::retiredTaskExpiredForTest` 声明 | 声明·实例 | — | — | — |
| 12 | `sdk/MusicPlayer.cpp:56` | `Impl::setAudioDeviceForTest` 声明 | 声明·实例 | — | — | — |
| 13 | `sdk/MusicPlayer.cpp:123` | `m_replacedAudioDev` 注释（保留被换下真实设备防 SDL_Quit） | 注释 | — | — | — |
| 14 | `sdk/MusicPlayer.cpp:437` | `Impl::queuedBytesForTest()` 定义 | 定义·实例 const | `m_audioDev ? getQueuedBytes() : 0` | 无 | 无（实例） |
| 15 | `sdk/MusicPlayer.cpp:443` | `Impl::metricsForTest()` 定义 | 定义·实例 const | 无 list/currentTask/decoder → `StreamMetrics{}` 零值 | 无 | 无 |
| 16 | `sdk/MusicPlayer.cpp:455` | `Impl::retiredTaskExpiredForTest()` 定义 | 定义·实例 const | 无 list → true | 无 | 无 |
| 17 | `sdk/MusicPlayer.cpp:460` | `m_musicList->retiredTaskForTest().expired()` | 调用点·实例 | 返回 weak_ptr 过期判断 | `MusicPlayList` 侧 `:1399` 加 `m_taskMutex` | 无 |
| 18 | `sdk/MusicPlayer.cpp:463` | `Impl::setAudioDeviceForTest()` 定义 | 定义·实例 | 拒绝 null/已 open；成功时 `m_replacedAudioDev = m_audioDev` 并替换 `m_audioDev` | `m_replacedAudioDev` 只在 Impl 析构释放，从不恢复/清空；同对象重复调用会覆盖前一次被换下的设备 | 实例内多次调用有语义覆盖风险（非跨测试） |
| 19 | `sdk/MusicPlayer.cpp:1546` | `MusicPlayer::queuedBytesForTest` 转发声明 | 声明·实例 | — | — | — |
| 20 | `sdk/MusicPlayer.cpp:1548` | 转发 `m_impl->queuedBytesForTest()` | 定义·实例 | — | — | 无 |
| 21 | `sdk/MusicPlayer.cpp:1551` | `MusicPlayer::metricsForTest` 转发声明 | 声明·实例 | — | — | — |
| 22 | `sdk/MusicPlayer.cpp:1553` | 转发 `m_impl->metricsForTest()` | 定义·实例 | — | — | 无 |
| 23 | `sdk/MusicPlayer.cpp:1556` | `MusicPlayer::retiredTaskExpiredForTest` 转发声明 | 声明·实例 | — | — | — |
| 24 | `sdk/MusicPlayer.cpp:1558` | 转发 `m_impl->retiredTaskExpiredForTest()` | 定义·实例 | — | — | 无 |
| 25 | `sdk/MusicPlayer.cpp:1561` | `MusicPlayer::setAudioDeviceForTest` 转发声明 | 声明·实例 | — | — | — |
| 26 | `sdk/MusicPlayer.cpp:1563` | 转发 `m_impl->setAudioDeviceForTest(move(device))` | 定义·实例 | — | — | 无 |
| 27 | `sdk/MusicPlayList.h:273` | `retiredTaskForTest` 注释（ADR 0011） | 注释 | — | — | — |
| 28 | `sdk/MusicPlayList.h:275` | `std::weak_ptr<PlaybackTask> retiredTaskForTest() const;` | 声明·实例 | 无任务返回空 weak_ptr | 不适用（只读） | 无 |
| 29 | `sdk/MusicPlayList.h:292` | `trackUidForTest` 注释（ADR 0011/0018） | 注释 | — | — | — |
| 30 | `sdk/MusicPlayList.h:294` | `uint64_t trackUidForTest(size_t) const;` | 声明·实例 | 越界/空指针 → 0 | 纯读 | 无 |
| 31 | `sdk/MusicPlayList.h:295` | `trackRefForTest` 注释 | 注释 | — | — | — |
| 32 | `sdk/MusicPlayList.h:298` | `std::weak_ptr<MusicProperties> trackRefForTest(size_t) const;` | 声明·实例 | 越界 → 空 weak_ptr（不延寿） | 纯读 | 无 |
| 33 | `sdk/MusicPlayList.h:300` | `setShuffleForTest` / 袋观测注释（ADR 0022 D2/D3） | 注释 | — | — | — |
| 34 | `sdk/MusicPlayList.h:302` | `void setShuffleForTest(std::function<void(vector<uint64_t>&)>);` | 声明·实例 | 空 function = 复位到 `std::shuffle`；非空注入替代洗牌 | 测试用 `ScopedShuffle` 析构传 `nullptr`（`test_random_bag.cpp:74-76`） | 无（实例成员，锁保护）；若测后不复查则实例内污染后续用例断言 |
| 35 | `sdk/MusicPlayList.h:304` | `bool randomBagBuiltForTest() const;` | 声明·实例 | — | — | 见 #41（有状态副作用） |
| 36 | `sdk/MusicPlayList.h:306` | `std::vector<uint64_t> randomBagForTest() const;` | 声明·实例 | 空/失效 → 空 vector；按 cursor 返回副本 | — | 见 #42 |
| 37 | `sdk/MusicPlayList.h:460` | `std::function<...> m_shuffleForTest;` 成员 | 实例成员 | 默认空（`std::function`） | `m_randomBagMutex` 保护；`ScopedShuffle` 复位 | 无 |
| 38 | `sdk/MusicPlayList.cpp:601` | `injector = m_shuffleForTest;`（锁内拷贝后解锁调用） | 调用点·实例 | 空→`std::shuffle` | `m_randomBagMutex` 锁内拷贝（ADR 0022 D2） | 无 |
| 39 | `sdk/MusicPlayList.cpp:769` | `trackUidForTest()` 定义 | 定义·实例 | 越界/空 → 0 | 纯读 | 无 |
| 40 | `sdk/MusicPlayList.cpp:777` | `trackRefForTest()` 定义 | 定义·实例 | 越界 → 空 weak_ptr | 纯读 | 无 |
| 41 | `sdk/MusicPlayList.cpp:786` | `setShuffleForTest()` 定义 | 定义·实例 | `nullptr`/空 function 复位；锁内 move | `m_randomBagMutex` | 无 |
| 42 | `sdk/MusicPlayList.cpp:789` | `m_shuffleForTest = std::move(fn);` | 调用点·实例 | 同上 | 同上 | 无 |
| 43 | `sdk/MusicPlayList.cpp:794` | `randomBagBuiltForTest()` 定义：调用 `ensureRandomBagValid()` | 定义·实例 const | **观测有副作用**：会因模式/代次失配丢弃旧袋（ADR 0022 D3） | 调用方理解为观测；实际改动随机袋状态 | 实例内低-中：const 观察者可改变袋生命周期，用例顺序依赖袋状态时可能互相影响 |
| 44 | `sdk/MusicPlayList.cpp:800` | `randomBagForTest()` 定义：同样先 `ensureRandomBagValid()` 再锁内切片 | 定义·实例 const | 同 #43；返回 `[cursor,end)` 副本 | `m_randomBagMutex` | 同 #43 |
| 45 | `sdk/MusicPlayList.cpp:1399` | `retiredTaskForTest()` 定义：`lock_guard m_taskMutex; weak_ptr(m_retiredTask)` | 定义·实例 | 无任务为空 weak；不延长生命周期 | `m_taskMutex` | 无 |
| 46 | `sdk/audio/decode/AudioStreamDecoder.h:100` | `void setPendingSeekForTest(int64_t);` | 声明·实例 | — | — | — |
| 47 | `sdk/audio/decode/AudioStreamDecoder.h:101` | `int64_t pendingSeekMsForTest() const;` | 声明·实例 | — | — | — |
| 48 | `sdk/audio/decode/AudioStreamDecoder.cpp:368` | `setPendingSeekForTest()` 定义 | 定义·实例 | 写 `m_seekRequestMs.store(targetMs, release)`；初值 -1（`:41`） | 生产写槽在 `seekToMs`/`start`/`stop`（`:271/:195/:254`，后者清 -1）；契约用例 `test_stream_decoder_contract.cpp:145-152` 调 `stop()` 验证清回 -1 | 无（实例）；但写槽与生产 seek 共用同一原子槽，调用者须在控制线程、无并发消费时用 |
| 49 | `sdk/audio/decode/AudioStreamDecoder.cpp:373` | `pendingSeekMsForTest()` 定义 | 定义·实例 const | load acquire 返回当前槽值（-1 表示空） | 同上 | 无（实例） |
| 50 | `sdk/extractor/FileSource.cpp:16` | `g_readDelayMs` 注释（ADR 0010） | 注释 + 静态定义 `std::atomic<uint32_t> g_readDelayMs(0)` | **默认 0**；生产路径零开销 | RAII `ScopedReadDelay` 析构置 0（`test_player_integration.cpp:121-124`） | 进程级静态；若裸设不复位/进程未析构→后续用例受影响；RAII 正常路径无残留 |
| 51 | `sdk/extractor/FileSource.cpp:19` | `g_openDelayMs` 注释（ADR 0011 / #285） | 注释 + 静态定义 | 默认 0；只在 `acquire()` 调用线程睡眠 | RAII `ScopedOpenDelay`（`test_switch_pending.cpp:29-30`） | 同 #50 |
| 52 | `sdk/extractor/FileSource.cpp:23` | `g_probeDelayMs` 注释（#313→#322） | 注释 + 静态定义 | 默认 0；只在 `FileSource` 构造首次打开前睡眠 | RAII `ScopedProbeDelay`（`test_scan_thread.cpp:64-65`） | 同 #50 |
| 53 | `sdk/extractor/FileSource.cpp:187` | `acquire()` 内 open 延迟注释 | 注释 | 同上（延迟在 `m_lock` 之前） | — | — |
| 54 | `sdk/extractor/FileSource.cpp:234` | `resetHandleStatsForTest()` 定义 | 静态 | `g_peakHandles.store(g_openHandles.load())`：以当前值作峰值基线，**不是清零** | 测试按需直接调用（`test_scan_thread.cpp:249,284`、`test_playlist.cpp:799,829,873`） | 进程级静态；若测试外/并发有句柄未释放，基线被抬高，后续峰值断言变宽 |
| 55 | `sdk/extractor/FileSource.cpp:240` | `setReadDelayForTest(uint32_t)` 定义 | 静态 | `g_readDelayMs.store(ms, release)`；默认 0 | `ScopedReadDelay` 复位 0 | 见 #50 |
| 56 | `sdk/extractor/FileSource.cpp:245` | `setOpenDelayForTest(uint32_t)` 定义 | 静态 | `g_openDelayMs.store(ms, release)`；默认 0 | `ScopedOpenDelay` 复位 0 | 见 #50 |
| 57 | `sdk/extractor/FileSource.cpp:250` | `setProbeDelayForTest(uint32_t)` 定义 | 静态 | `g_probeDelayMs.store(ms, release)`；默认 0 | `ScopedProbeDelay` 复位 0 | 见 #50 |
| 58 | `sdk/extractor/FileSource.cpp:290` | `readAt()` 内 read 延迟注释（仅 `size>=4096`） | 注释 | 读侧 acquire load；<4096B 不延迟 | 同上 RAII | 见 #50；解码线程落点（显式例外） |
| 59 | `sdk/extractor/FileSource.h:40` | `static void resetHandleStatsForTest();` | 声明·静态 | 同上（峰值基线=当前） | 同 #54 | 同 #54 |
| 60 | `sdk/extractor/FileSource.h:42` | `setReadDelayForTest` 注释（ADR 0010） | 注释 | — | — | — |
| 61 | `sdk/extractor/FileSource.h:46` | `static void setReadDelayForTest(uint32_t);` | 声明·静态 | 默认 0 | RAII 复位 | 同 #50 |
| 62 | `sdk/extractor/FileSource.h:48` | `setOpenDelayForTest` 注释（ADR 0011 / #285 / ADR 0020） | 注释 | — | — | — |
| 63 | `sdk/extractor/FileSource.h:49` | 与 `setReadDelayForTest` 同纪律注释 | 注释 | — | — | — |
| 64 | `sdk/extractor/FileSource.h:51` | `static void setOpenDelayForTest(uint32_t);` | 声明·静态 | 默认 0 | RAII 复位 | 同 #50 |
| 65 | `sdk/extractor/FileSource.h:53` | `setProbeDelayForTest` 注释（#313→#322） | 注释 | — | — | — |
| 66 | `sdk/extractor/FileSource.h:55` | 「默认 0、只在测试设、测完必须归零」注释 | 注释 | — | — | — |
| 67 | `sdk/extractor/FileSource.h:56` | `static void setProbeDelayForTest(uint32_t);` | 声明·静态 | 默认 0 | RAII 复位 | 同 #50 |

**汇总**：67 行中真正的测试钩子面 = 18 个可调用方法/成员（`MusicPlayer` 4 个 + `MusicPlayList` 6 个 + `AudioStreamDecoder` 2 个 + `FileSource` 4 个静态 + 相关成员/转发），其余是重复声明、转发定义、注释与内部调用行；**只有 `FileSource` 4 个是进程级静态**，其余均为实例级。

### D.2 `FileSource` 4 个静态注入的线程安全与吞吐影响

- 5 个进程级静态（`FileSource.cpp:11-31`）：`g_readDelayMs`、`g_openDelayMs`、`g_probeDelayMs`（测试注入，`std::atomic<uint32_t>`，默认 0）与 `g_openHandles`/`g_peakHandles`（`std::atomic<int>` 生产 L2 gauge + 测试观察）。设置/读取用 release/acquire，计数用 `fetch_add/fetch_sub` + `compare_exchange_weak` 更新峰值；无锁睡眠。
- 落点与吞吐：
  - `g_probeDelayMs`：只在 `FileSource` 构造函数、加锁前睡（`:59-63`）。作用每次构造（探测/扫描路径）；扫描并发下每个新 `FileSource` 多 `ms` 延迟，串行扫描 N 个文件 ≈ N×ms。
  - `g_openDelayMs`：`acquire()` 每次调用、拿锁前睡（`:189-192`）。注意不是仅 0→1 真开文件时睡——已打开对象每次 `acquire()` 也睡；影响切歌/重开路径，控制线程阻塞 `ms`。
  - `g_readDelayMs`：`readAt()` 内、仅 `size >= 4096` 时睡（`:290-294`），发生在**调用方线程**（播放链是解码线程，ADR 0010 显式例外登记在 `FileSource.h:44-48`）。每个 ≥4 KiB 读增加 `ms`；读写总吞吐 ≈ 受 `(4 KiB / ms)` 上限约束（实际还受 ring/设备拉动节拍影响）。默认 0 时只多一次 atomic acquire load + `size` 比较。
  - `resetHandleStatsForTest()`：`g_peakHandles.store(g_openHandles.load())`（`:234-238`）。两条独立原子操作，不是原子对；若其它线程在 load 与 store 之间开/关句柄，可能把峰值基线写低/写高。现有约定「计数维护只在 acquire/release 的 0↔1 边界、全部发生在控制线程」（`:28-29` 注释），测试也在单控制线程调用（`test_scan_thread.cpp:249,284`、`test_playlist.cpp:799,829,873`）。
- 守卫现状：3 个延迟 setter 均有测试侧 RAII guard 在析构复位 0（`test_player_integration.cpp:121-124`、`test_switch_pending.cpp:28-31`、`test_scan_thread.cpp:64-66`）；`resetHandleStatsForTest` 无 RAII（幂等基线操作，不需复位）。风险仅在「新用例裸调 `set*ForTest` 不复位」或「测试进程被强杀后同进程无后续用例可污染（进程已退出）」；跨用例污染面限于同二进制内顺序执行。

---

## E. 平台条件编译与文档-行号耦合

### E.1 生产代码 `_WIN32` / POSIX 条件分支（按文件）

检索命令：`PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/e_platform.py`（匹配 `^\s*#\s*(if|ifdef|ifndef|elif).*(_WIN32|__unix__|__linux__|WIN32)`，排除 `sdk/3rdparty`、测试、`sdk/cosmos`）。

| 文件 | 指令数 | 位置（行） | 内容摘要 | 对照 AGENTS「集中到边界工具」判断 |
|---|---:|---|---|---|
| `sdk/utils/Utf8Path.h` | 4 | 6, 15, 30, 56 | UTF-8 ↔ 宽字符 / ANSI 转换（`WideCharToMultiByte` 等） | **边界工具本身**（AGENTS 点名示例），合规 |
| `sdk/utils/ErrorUtils.h` | 4 | 8, 14, 32, 51 | `status_t` typedef、`NO_ERROR` 重定义、POSIX/Win errno 枚举值映射 | **边界工具**（错误码映射），合规 |
| `sdk/extractor/HttpSource.cpp` | 13 | 12, 31, 51, 66, 76, 89, 120, 136, 147, 155, 187, 213, 221 | winsock2/ws2tcpip vs POSIX socket 头；Winsock 引用计数（WSAStartup/WSACleanup）；`Socket` typedef、`closeSocket`、超时超参、`select`/`recv` 分支 | **越界（未收口到 utils 边界工具）**：平台网络层集中在单文件内，但 `sdk/utils/` 无 socket 抽象；`HttpMocks.hpp` 又自抄 3 条（测试侧），第二处网络源会出现第三套。属文件内自包含、不是散落多业务文件，但不符合「集中到边界工具」 |
| `sdk/extractor/FileSource.cpp` | 5 | 35, 89, 141, 257, 297 | 构造成员初始化（`FILE*` vs `ifstream`）；`openInternal` `_wfopen` vs `ifstream::open`；`closeInternal`；`readAt` `_fseeki64/fread` vs `seekg/read`；`isOpen` | **灰色/部分越界**：文件 I/O 平台 API 全部在 `FileSource` 内，未抽 `sdk/utils` 文件句柄边界；编码转换复用了 `Utf8Path.h`（合规部分） |
| `sdk/extractor/FileSource.h` | 1 | 72 | 成员类型 `FILE *m_fp` vs `std::ifstream m_file` | 同上，平台类型泄漏到类布局头文件（1 处） |
| `sdk/MusicPlayList.cpp` | 4 | 21, 80, 160, 264 | `direct.h/sys/stat` 条件头；`isSeparator(char)` 反斜杠；`pathIsDirectory` `_wstat` vs `stat`；`deriveMusicId` 宽字符 `_wgetcwd`/`towlower` vs `getcwd` 窄路径 | **越界**：业务层直接做目录 stat 与路径归一化的平台分支；路径/编码平台处理应在 `sdk/utils` 边界工具（如 `Utf8Path` 扩展），当前把 Win/POSIX 两套路径逻辑写进播放列表 |
| `app/mainwindow.cpp` | 1 | 1566 | `mediaPlayerInit` 内日志目录：`_WIN32` → `<appDir>/log`，否则 `/var/log/<EXE_NAME>` | **越界**：UI 层业务代码决定平台路径策略，应属边界/配置工具 |
| **合计** | **32（非工具 24 + 边界工具 8）** | — | — | 与 #606 Notes 的逐文件数字一致（13+5+4+1+1=24；utils 4+4=8） |

补充：生产其它地方未命中平台宏条件（除 `sdk/log/LogWrapper.cpp:8` 直接 `#include <unistd.h>` 之类的既有平台头，不在条件分支统计内）；测试侧另有 11 文件 29 行 `_WIN32`/POSIX 条件（`TestSdkSuite.cpp` 2、`TempMediaDir.hpp` 4、`TestProcess.cpp` 4、`TestProcess.hpp` 3、`HttpMocks.hpp` 3、`test_bad_input.cpp` 4、`test_extractor.cpp` 2、`test_http_source.cpp` 1、`test_log_housekeeping.cpp` 4、`test_player_integration.cpp` 1、`test_playlist.cpp` 1），其中 `HttpMocks.hpp` 与 `HttpSource.cpp` 是重复平台分支（见 §C.4）。未逐项做跨平台构建验证（只读盘点，未改任何代码）。

### E.2 文档 `file:line` 引用：257 处 / 17 文件 + 抽样核验

```text
$ PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/facts.py
== doc line refs in doc/*.md + AGENTS + README: 257 across 17 files
    57 doc\bad-input-spec.md          55 doc\test-integrity-spec.md
    44 doc\player-state-contract.md   22 doc\app-ui-spec.md
    18 doc\live-source-spec.md         9 doc\2026-04-02-sdl-push-mode-refactor-plan.md
     9 doc\buffering-switching-spec.md 8 doc\observability-contract.md
     ...（其余 9 文件共 35 处）
== doc line refs in docs/**: 1196 across 46 files
$ PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/e_docrefs.py  # 引用提取 + 按 basename 解析
total refs: 257 files with refs: 17
resolved: hit_file=249, oor=8（8 处行号超出目标文件长度）
```

引用形态说明：`doc/*.md` 引用多为裸 basename（如 `MusicPlayList.cpp:564`、`player.h:37`、`test_playlist.cpp:515`），解析时按 basename 唯一映射到当前仓库文件（无歧义）。**所有 257 处目标文件都存在**；8 处（7 个引用文本、5 个不同目标）行号超过文件长度：
`M4AExtractor.cpp:327`（实际 175 行，2 次）、`APEExtractor.cpp:290`（实际 265 行，2 次）、`MKVExtractor.cpp:200`（实际 179 行，2 次）、`MKVExtractor.cpp:202`、`ExtractorFactory.cpp:348`（实际 347 行）——均在 `doc/bad-input-spec.md:441,552,648` 与 `doc/live-source-spec.md:277`。

**抽样核验（52 处，按文件分层等距抽取；命令 `PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/e_sample.py` + 逐条对照目标行）**
判定口径：**严格行号口径** —— 引用行（或其注明的行区间）必须覆盖被引符号/断言/代码形态所在行；落在空白行、错 1 行、指向无关代码、区间起点错位未覆盖被引行，均记「漂移」。

| 类别 | 文件（引用处） | 抽样数 | 命中 | 漂移 |
|---|---|---:|---:|---:|
| 规格/契约类（既有行不可改，只可纯新增注记） | `doc/bad-input-spec.md` 9、`doc/test-integrity-spec.md` 9、`doc/player-state-contract.md` 8、`doc/app-ui-spec.md` 5、`doc/live-source-spec.md` 4、`doc/buffering-switching-spec.md` 2、`doc/observability-contract.md` 2、`doc/streaming-playback-spec.md` 2、`doc/distribution-spec.md` 1、`doc/error-and-instrumentation-spec.md` 1、`doc/format-support.md` 1、`doc/network-audio-source-spec.md` 1 | 45 | 9 | 36 |
| 叙述/规则类（可随文修订的叙述性引用） | `AGENTS.md` 2、`doc/2026-04-02-sdl-push-mode-refactor-plan.md` 2、`doc/SoundBridge_Complete_Analysis.md` 1、`doc/parallel-implementation-env.md` 1、`doc/testing_arch_design.md` 1 | 7 | 1 | 6 |
| **合计** | 17 文件中 12 个规格文件共 238 处（92.6%）；5 个叙述/规则文件共 19 处（7.4%） | **52** | **10（19.2%）** | **42（80.8%）** |

抽样明细（H=命中，D=漂移；编号对应 `e_sample.py` 输出 S01–S52）：

| 编号 | 引用（doc:行 → 目标:行） | 判定 | 证据要点 |
|---:|---|---|---|
| S01 | `bad-input-spec.md:30` → `ExtractorHelper.hpp:46` | D | 目标行为 `MKV_EXTRACTOR` 注释；被引「sampleRate/numChannel 必须有效」不在该行 |
| S02 | `bad-input-spec.md:268` → `VorbisDecode.cpp:257` | D | 目标为 abort 检查 `return -1;`；`OV_HOLE` 处理实际在 `VorbisDecode.cpp:291-292` |
| S03 | `bad-input-spec.md:381` → `MusicPlayList.cpp:337` | D | 目标为析构期 `cancelPendingSwitch(false)` 注释；`shouldNotify` 语义现于 `:1845-1864` |
| S04 | `bad-input-spec.md:514` → `ID3.cpp:169` | **H** | `:169` 即 `if (size > kMaxMetadataSize) {`，与被引「超限直接 return false」一致 |
| S05 | `bad-input-spec.md:526` → `FLACExtractor.cpp:124` | D | 目标为元数据块头解析；PICTURE 分支现于 `:194-199` |
| S06 | `bad-input-spec.md:629` → `FLACExtractor.cpp:78` | D | 目标为 `seekPacketByte` 的 `{`；`std::vector` STREAMINFO 解析在 `:137-146` |
| S07 | `bad-input-spec.md:643` → `AudioDecode.cpp:327` | **H** | `:327-328` 是 `err: return ret;` 错误退出路径（同函数内 `:298-303` 已有 `skipFailedPacket` 分流） |
| S08 | `bad-input-spec.md:648` → `ASFExtractor.cpp:322` | D | 目标在 `packetAt` 的 `index == 0` 分支；被引时长字段读取行为该文件时长估算/元数据区域，不在 322 |
| S09 | `bad-input-spec.md:654` → `playercontroller.cpp:171` | D | 目标为 `seekSeconds` 的 `return;`；提示文案逻辑在错误格式化处，不在该行 |
| S10 | `test-integrity-spec.md:66` → `PlayerMocks.hpp:66` | **H** | 目标即 `state_sequence.push_back(state);`（锁内先入列） |
| S11 | `test-integrity-spec.md:78` → `test_player_integration.cpp:2250` | D | 目标为 `last_track_index == currentIndex - 1` 检查；被引「AND 谓词绑计数单调与位置」不在该行 |
| S12 | `test-integrity-spec.md:97` → `test_player_integration.cpp:2236` | D | `:2236` 为空白行；当前附近门控已是 `>= trackChangesBefore + 1`（`:2246`） |
| S13 | `test-integrity-spec.md:175` → `AudioDevice.cpp:100` | D | `:100` 是 `selectDevice` 的 `return -1;`；`getAudioSpec` 在 `:103-107`，恒返 0 在 `:106`（引用区间 `100-104` 未覆盖） |
| S14 | `test-integrity-spec.md:194` → `MusicPlayer.cpp:210` | D | 目标为 `logConfig.maxFileCount = 20;`；`make_shared<AudioDevice>()` 在 `:214` |
| S15 | `test-integrity-spec.md:266` → `test_playlist_advance.cpp:167` | D | `:167-177` 为 `CurrentItemOnce` 场景；被引「两曲列表洗牌集合」不在该区间 |
| S16 | `test-integrity-spec.md:304` → `sdk/test/CMakeLists.txt:309` | D | 该注记本身写明旧 `:309 → :321`；现 `:309` 是 `Threads::Threads`，覆盖阈值在 `:327` |
| S17 | `test-integrity-spec.md:350` → `sdk/test/CMakeLists.txt:309` | D | 同 S16；F-1 覆盖门禁阈值现于 `sdk/test/CMakeLists.txt:327`（`SB_COVERAGE_MIN_PERCENT=33`） |
| S18 | `test-integrity-spec.md:449` → `IAudioDevice.h:29-30` | D | 目标 `:29-32` 现写「重复 start 是幂等成功」；被引旧陈述「重复 start 视为失败」已不在该处（文档自身把它列为已修漂移） |
| S19 | `player-state-contract.md:37` → `sdk/include/soundbridge/player.h:11` | D | `:11` 为空白行；`enum class PlayerState { Playing, Paused, Stopped }` 在 `:12` |
| S20 | `player-state-contract.md:136` → `MusicPlayList.cpp:750` | D | 目标为 `markTrackFailed` 加锁行；`reportError`/`shouldNotify` 现于 `:1845-1864` |
| S21 | `player-state-contract.md:218` → `test_player_integration.cpp:786` | D | `:786` 是上一用例的 `}`；被引用例在 `:792`（`TEST_CASE("next at last track and previous at first track clamp")`） |
| S22 | `player-state-contract.md:313` → `test_playback_position.cpp:216` | D | 目标为「未知时长降级」注释；`durationMs` 恒常断言在 `:261-272` |
| S23 | `player-state-contract.md:331` → `MusicPlayer.cpp:964` | D | 目标为软件增益注释；同段紧邻注记本身写明旧行号已漂移、不得当导航 |
| S24 | `player-state-contract.md:344` → `MusicPlayer.cpp:745` | D | 目标为 `_removeTrack` 的 `clearQueue()`；traceId 刷新不在此 |
| S25 | `player-state-contract.md:451` → `test_player_integration.cpp:726` | D | 目标为 `skipCase` 中的 `return;`；历史崩溃栈行号 `:726` 已随测试改写移位 |
| S26 | `player-state-contract.md:463` → `WorkQueue.hpp:160/168` | D | `WorkQueue.hpp:160` 空白、`:168` 为 `begin` 收尾 `}`；旧 `m_taskQueue.pop()` 位置经 #142 重写后不在此两行 |
| S27 | `app-ui-spec.md:247` → `HlsExtractor.cpp:151` | **H** | `:151` 即 `m_audioSpec.durationMs = ... m_declaredDurationUs / 1000;` |
| S28 | `app-ui-spec.md:1193` → `test_playlist.cpp:515` | **H** | `:515` 即 `TEST_CASE("updateList with empty playlist does not call callback")` |
| S29 | `app-ui-spec.md:1205` → `MusicPlayList.cpp:564` | D | 目标为补位顺序注释；同句自身写明实际落点为 `_updateList():1328-1333` |
| S30 | `app-ui-spec.md:1887` → `test_playlist.cpp:515` | **H** | 同 S28（`:515` 精确命中） |
| S31 | `app-ui-spec.md:1893` → `ExtractorFactory.cpp:342` | **H** | `:342` 为 `.amr` 注册行，与所在审计注记的格式注册落点相符 |
| S32 | `live-source-spec.md:43` → `DataSource.hpp:173` | D | `:173` 为私有拷贝构造；`reconnectAtOffset` 在 `:185` |
| S33 | `live-source-spec.md:55` → `HlsExtractor.cpp:170` | D | 目标为 `LOGI` 的 duration 输出行；被引 `index != m_consumed` 判断在 `:190-191` |
| S34 | `live-source-spec.md:173` → `HlsExtractor.cpp:188` | D | `:188-191` 为 rewind/index 守卫；读错误保存与 `consumeLastReadError` 在 `:208,229,234-237` |
| S35 | `live-source-spec.md:365` → `DataSource.hpp:173` | D | 同 S32（`reconnectAtOffset` 在 `:185`） |
| S36 | `buffering-switching-spec.md:12` → `sdk/MusicPlayer.cpp:315` | D | 目标为 `previous()` 入队；`_play()` 顺序在 `:480-540`，已新增预填充路径 |
| S37 | `buffering-switching-spec.md:348` → `StreamMetrics.h:20` | **H** | `:20-23` 即「稳态静音填充次数」注释（既有误述只登记不修的对象） |
| S38 | `observability-contract.md:143` → `test_player_integration.cpp:1297` | D | `:1297` 为空白；`:1298-1301` 是切换失败队列保留断言，非 seek 位置单调 |
| S39 | `observability-contract.md:358` → `MusicPlayList.cpp:431` | D | 目标为 `removeTrack` 日志；注记自身写明现行落点 `:1573-1575` |
| S40 | `streaming-playback-spec.md:22` → `MusicPlayList.cpp:346` | D | `MusicPlayList.cpp` 已无 `startStreaming` 符号；`:346` 为析构尾部，播放任务起点在 `:1405-1423` 等 |
| S41 | `streaming-playback-spec.md:334` → `AudioStreamDecoder.cpp:546` | D | `:546` 为空白；`m_abortDecode.store(false)` 在 `:249,628,656,701,708,722,768,1104,1173,1195` 等多处，不含 546 |
| S42 | `distribution-spec.md:43` → `package_portable.cmake:33` | D | 目标为 `SDL2_NAME` Debug/Release 分支；windeployqt/`build/app` 逻辑不在该行 |
| S43 | `error-and-instrumentation-spec.md:101` → `sdk/MusicPlayList.cpp:1044` | **H** | `:1044-1046` 即 `Metrics::RecordTiming("open_file_ms", ...)` |
| S44 | `format-support.md:55` → `MusicPlayer.cpp:912` | D | 目标为切换窗口注释；`applyGainRamp(... m_devSpec.format, ...)` 在 `:969` |
| S45 | `network-audio-source-spec.md:45` → `HlsExtractor.cpp:92` | D | `:92` 为 `avformat_alloc_context()`；`interrupt_callback` 挂接在 `:100-101` |
| S46 | `AGENTS.md:133` → `test_player_integration.cpp:726` | D | 同 S25（历史日志行号；目标为 `skipCase` 的 `return;`） |
| S47 | `AGENTS.md:140` → `WorkQueue.hpp:168` | D | 目标为 `start()` 收尾 `}`；`threadLoopFunc` 的 `pop()` 不在此行（#142 后重写） |
| S48 | `refactor-plan.md:28` → `AudioDevice.h:8` | D | 目标为类头注释起始；被引「移除 AudioDataCallback」的声明改动上下文已不在该行 |
| S49 | `refactor-plan.md:233` → `MusicPlayer.cpp:64` | D | 目标为 `_releaseAudio` 注释；消费线程相关声明/实现已改（`startConsumerThread` `:1120-1127`） |
| S50 | `SoundBridge_Complete_Analysis.md:158` → `MusicPlayer.cpp:622` | D | 目标为 `_setPosition` 的 `seekToMs`；`startTimerTask(true,10,...)` 在 `:1125` |
| S51 | `parallel-implementation-env.md:101` → `sdk/test/CMakeLists.txt:62` | **H** | 引用区间 `:62-65` 覆盖 `:65` 的 `set(SDK_TEST_PATH ...;$ENV{PATH})`（区间起点偏移但命中） |
| S52 | `testing_arch_design.md:161` → `sdk/test/CMakeLists.txt:309` | D | `:309` 为 `Threads::Threads`；覆盖率阈值真源在 `sdk/test/CMakeLists.txt:327` + `scripts/coverage/run_linux.sh:17` |

**3–5 个漂移例子（精选）**
1. `doc/bad-input-spec.md:30` 引 `sdk/extractor/ExtractorHelper.hpp:46-48`，该处现在是 `MKV_EXTRACTOR` 的注册说明注释，不再是「sampleRate / numChannel 必须有效」契约原文。
2. `doc/bad-input-spec.md:648` 引 `M4AExtractor.cpp:327` / `APEExtractor.cpp:290` / `MKVExtractor.cpp:200`（同文件 `:441` 重复），这三个文件当前只有 175 / 265 / 179 行，**行号直接越界**。
3. `doc/player-state-contract.md:37` 引 `sdk/include/soundbridge/player.h:11`，该行是空白，三态枚举在 `:12`（off-by-one）。
4. `doc/distribution-spec.md:43` 引 `cmake/package_portable.cmake:33-34`，现为 `SDL2_NAME` 的 Debug/Release 选择，不是 `windeployqt` 目标目录缺陷说明所在。
5. `doc/player-state-contract.md:136` 引 `MusicPlayList.cpp:750-754` 的 `shouldNotify`/`reportError` 降噪门槛，现 750 行是 `markTrackFailed` 的 mutex 加锁，`reportError`/`shouldNotify` 已移到 `:1845-1864`。

**两类引用处理边界（对应地图 #606 锁定）**
- **规格裁决原文（不可改，只能纯新增注记）**：12 个规格/契约文档共 238 处引用（`bad-input-spec` 57、`test-integrity-spec` 55、`player-state-contract` 44、`app-ui-spec` 22、`live-source-spec` 18、`buffering-switching-spec` 9、`observability-contract` 8、`streaming-playback-spec` 8、`distribution-spec` 7、`error-and-instrumentation-spec` 6、`format-support` 2、`network-audio-source-spec` 2）。这些文件里已多次出现「行号注记」自证漂移（如 `player-state-contract.md:331`、`app-ui-spec.md:1205`、`observability-contract.md:358`、`test-integrity-spec.md:304`）；按锁定原文一字不动，只能追加纯新增注记。
- **叙述性引用**：`AGENTS.md` 7 处（历史取证/踩坑账叙述）、`2026-04-02-sdl-push-mode-refactor-plan.md` 9 处（重构计划）、`SoundBridge_Complete_Analysis.md` 1、`parallel-implementation-env.md` 1、`testing_arch_design.md` 1，共 19 处。可按叙述维护，但不在本快照修改范围。
- `docs/**`（含 `docs/research/*` 时点快照）另有 1,196 处 / 46 文件，按纪律不回填、本快照不动。

---

## 附：复现命令索引（本仓库、本时点）

所有脚本仅位于 `.workbuddy/tmp/techdebt-chart/`（未跟踪）；对应本文数字的关键命令与产出摘要如下，口径与 `master @ 8564a0f4d` 绑定：

```text
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/inv.py        # 生产 125 文件 / 测试 56 文件与 Top 文件
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/facts.py      # ForTest 67 行、_WIN32 文件计数、doc refs 257/1196、test_cosmos 结构
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/a_giant.py    # Top6 函数数/分支/长函数
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/a_table.py    # 生产 >120 行长函数 18 个
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/a_tests.py    # 巨型文件的测试引用面
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/b_dead.py     # cosmos 5 字节空头、include 引用
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/b_facts2.py   # ByteUtils 零调用、7 个未编译 .cpp、AudioMocks/ThreadPool
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/c_extractors.py # extractor 族共同套路与 init 对比
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/c_decode.py   # FLAC/Vorbis/AudioDecode 方法/标记与 Http helper 相似度
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/d_for_test.py # 67 处逐行 + 测试引用
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/e_platform.py # 平台条件编译逐文件
PYTHONUTF8=1 python .workbuddy/tmp/techdebt-chart/e_docrefs.py && e_resolve.py && e_sample.py  # doc refs 解析与抽样
wc -l sdk/cosmos/*.hpp sdk/test/CMakeLists.txt sdk/extractor/ExtractorFactory.cpp  # 直接可复跑
```
