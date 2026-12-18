# 首方测试代码债底盘盘点（票 #615 / 地图 #614）

> 本文件是**时点快照**（2026-12-18，`master @ cf3507ddc8555180f40e2eb0eb537cb5ecfc2c68`，`Merge pull request #613 from wt159/techdebt/landing`），不是规格承诺。
> 只读盘点：未改任何既有的生产/测试/文档/CMake/脚本/CI；仅新增本文件。临时分析脚本只放在 `.workbuddy/tmp/techdebt2-research/`（gitignore，不入库），ctest 本地实跑只写 `build/`（untracked）。
> 判定口径：**实测**=本次命令输出 / 源码行号；**记录**=仓库内既有文档或 CI run 的时点数据（引用时标出处与 run id）；**未验证**=本轮未实测。数字以 `cf3507ddc` 源码与本文件列出的命令为准；与既有注记冲突时以源码为准并标差额。
> 范围：首方测试代码 `sdk/test/**` + `app/tests/**` 的 C++ 源（`.cpp/.hpp/.h`），排除 `sdk/test/thirdparty/doctest`、`scripts/`、CI 配置、生产 `ForTest` 接缝本体。行数口径=`splitlines()`。**只观察不裁决**，不提出「该不该删/该不该迁」的结论。

## 0. 结论速览

| 维度 | 实测数字（`cf3507ddc`） | 出处 / 命令 |
|---|---|---|
| 文件 / 行数 | **48 文件 / 29,126 行**（unit 33/20,722；fixtures 8/890；mocks 3/1,352；`sdk/test` 根 2/1,462；`app/tests` 2/4,700） | `a_list.py`（§附 A1） |
| doctest 用例 | **695 个 `TEST_CASE` / 94 个 `TEST_SUITE` / 0 个 `SUBCASE`**；`--list-test-cases` 实跑同为 695，`skipped=0` | §1.4 |
| 旧框架 `TestSdkSuite` | 9 个 `test_*` 定义（8 入口 + 助手 `test_extractor_single`），`check()` 调用点 **143**（业务 142 + `init_logger` 1），`extractor_iso` 路径 0 条 `check()` | §1.4 |
| Qt `AppUiTests` | 4,534 行、**112 个测试 slot** + 3 个生命周期 slot，Qt 断言宏 **883** 处 | §1.5、§5.1 |
| 长函数/长用例（>120 行） | **仅 4 处**：`test_player_api` 339、`HttpMocks::handle` 332、`test_extractor_spec` 212、1 个 `TEST_CASE` 132；≥100 行 10 处，≥80 行 26 处，≥60 行 64 处 | §1.3 |
| 断言宏 | doctest **3,442**；Qt **883**；`check()` 调用点 143+25（LiveSmoke）= 168 | §5.1 |
| 轮询等待 helper | **28 个 `wait*/poll*/drain*` 定义分布在 16 个文件**（27 个本地、1 个 `waitForHangReady` 在 `HttpMocks.hpp`），无共享轮询头；成对相似度最高 100% | §2.2 |
| 跳过 | `QSKIP` 0、`DOCTEST_SKIP` 0；`skipCase(...)` 调用点 **214**（8 文件） | §3.1 |
| 无断言 / 恒真断言 | 7 个 `TEST_CASE` 体内无任何断言宏（1.01%）；`CHECK(true)` 11 处 + `REQUIRE(true)` 1 处 | §3.2 |
| 未引用素材 | 受版本控制的 `sdk/test/6-48000_fltp_2.aac` 在全部受控文件中 0 引用 | §3.4 |
| 运行耗时 | Windows CI `-j4` 15 目标合计 **70.53 s**（`sdk_unit_tests` 70.37 s 为关键路径）；Linux CI 串行 **132.37 s**；本机 `-j4` **81.82 s** | §4 |
| 覆盖率（记录） | 本提交 Linux CI：行 **80.2%**（7332/9142）、函数 87.1%（718/824）；`doc/test-integrity-spec.md:306` 的 #573 注记为 80.1%（7310/9129，run `49816608988`） | §5.4 |
| `ForTest` 耦合 | 测试代码内 **101 处**标识符、分布在 7 个 unit 文件；生产侧 4 个头文件 14 个 `*ForTest` 成员 | §5.3 |

三处与题面/旧注记的差额（只记录）：(1) 题面/`sdk/test/AGENTS.md` 记「doctest 702 例」是 2026-12-16 时点，当前源码 695 例；2026-12-18 `6029121ab`（#609）删了 `test_cosmos.cpp` 的 8 个 `TEST_CASE`（`Range`×4、`MakeGuard`、`Dismiss`、`Range size`、`Range operator access`）等。(2) `doc/test-integrity-spec.md:382` 记 `skipCase` 87 处（7 文件），当前为 214 处（8 文件），增量几乎全在 `test_player_integration.cpp`（126 处）。(3) 题面提的「AppUiTests.cpp 135 处引用」在受控文件中未复现：`git grep -oF AppUiTests -- . ':(exclude)sdk/3rdparty'` 全仓受控文件 169 次 = 测试文件自身 120（`app/tests/AppUiTests.cpp`）+ 外部 49。外部 49 中 11 次落在 5 个 `docs/research/` 快照；排除 `docs/research` 与 `app/tests` 后，按字面 `AppUiTests.cpp` 为 **3 文件 / 15 次**（`app/CMakeLists.txt` 1、`doc/app-ui-spec.md` 12、`scripts/audit_invariants.py` 2），不带后缀的 `AppUiTests` 为 **6 文件 / 38 次**（另加 `docs/adr/0011:1`、`0017:3`、`0024:1`）。见 §6.1。

---

## 1. 结构与体量

### 1.1 目录与体量分布（实测）

| 目录 | 文件数 | 行数 | 备注 |
|---|---:|---:|---|
| `sdk/test/unit` | 33 | 20,722 | 32 个 `test_*.cpp` + `UnitTestsMain.cpp`；编进唯一可执行 `UnitTests` |
| `sdk/test/fixtures` | 8 | 890 | `RealMediaFixture.hpp`、`SkipGuard.hpp`、`SyntheticAiff.hpp`、`SyntheticWav.hpp`、`SyntheticWavFixture.hpp`、`TempMediaDir.hpp`、`TestProcess.{hpp,cpp}` |
| `sdk/test/mocks` | 3 | 1,352 | `HttpMocks.hpp` 871、`PlayerMocks.hpp` 345、`AudioDeviceDouble.hpp` 136 |
| `sdk/test` 根 | 2 | 1,462 | `TestSdkSuite.cpp` 1,161（legacy）+ `LiveSmoke.cpp` 301（独立可执行，不注册 ctest） |
| `app/tests` | 2 | 4,700 | `AppUiTests.cpp` 4,534 + `FakeCommandPort.hpp` 166 |
| **合计** | **48** | **29,126** | 与题面基线一致 |

另有非 C++ 资产（受版本控制）：`sdk/test/1-44100_s16le_2.pcm`、`6-48000_fltp_1.aac`、`6-48000_fltp_2.aac`、`music.wav`、`sdk/test/AGENTS.md`、`unit/AGENTS.md`（注：`find` 计得 C++ 源 49 个，多出的 1 个是 `sdk/test/thirdparty/doctest/doctest.h`，按口径排除）。`sdk/test/log/` 是运行期产物（`.gitignore:13` 忽略；本机现有 47 个文件 / 21 MB，未入库）。

### 1.2 逐文件清单（行数 / 函数 / >120 行体 / 用例 / 断言）

口径：函数=花括号匹配解析出的函数/方法定义（lambda 并入宿主，不单列）；`>120`=函数体或 `TEST_CASE` 体 >120 行（含首尾行）；断言列：doctest 断言宏（`REQUIRE*`/`CHECK*`/`CHECK_MESSAGE` 等，去注释与字符串后计数）或 Qt 断言宏（`QVERIFY`/`QVERIFY2`/`QCOMPARE`）；`check` 列是旧框架 `check(...)` 调用点。

| 文件 | 行 | 函数 | >120 | 用例 | 断言 | check |
|---|---:|---:|---:|---:|---:|---:|
| `app/tests/AppUiTests.cpp` | 4534 | 144 | 0 | 112 slots | 883 (Qt) | – |
| `app/tests/FakeCommandPort.hpp` | 166 | 2 | 0 | – | – | – |
| `sdk/test/LiveSmoke.cpp` | 301 | 9 | 0 | – | – | 25 |
| `sdk/test/TestSdkSuite.cpp` | 1161 | 18 | 2 | 9 `test_*` | – | 144* |
| `sdk/test/mocks/HttpMocks.hpp` | 871 | 30 | 1 | – | – | – |
| `sdk/test/mocks/PlayerMocks.hpp` | 345 | 6 | 0 | – | – | – |
| `sdk/test/mocks/AudioDeviceDouble.hpp` | 136 | 9 | 0 | – | – | – |
| `sdk/test/fixtures/RealMediaFixture.hpp` | 117 | 3 | 0 | – | – | – |
| `sdk/test/fixtures/SyntheticAiff.hpp` | 180 | 7 | 0 | – | – | – |
| `sdk/test/fixtures/SyntheticWav.hpp` | 85 | 5 | 0 | – | – | – |
| `sdk/test/fixtures/SyntheticWavFixture.hpp` | 88 | 2 | 0 | – | – | – |
| `sdk/test/fixtures/TempMediaDir.hpp` | 81 | 4 | 0 | – | – | – |
| `sdk/test/fixtures/TestProcess.hpp` | 77 | 2 | 0 | – | – | – |
| `sdk/test/fixtures/TestProcess.cpp` | 191 | 7 | 0 | – | – | – |
| `sdk/test/fixtures/SkipGuard.hpp` | 71 | 6 | 0 | – | – | – |
| `sdk/test/unit/UnitTestsMain.cpp` | 26 | 1 | 0 | – | – | – |
| `sdk/test/unit/test_player_integration.cpp` | 2602 | 11 | 0 | 51 | 270 | – |
| `sdk/test/unit/test_bad_input.cpp` | 2542 | 48 | 0 | 55 | 372 | – |
| `sdk/test/unit/test_streaming_budget.cpp` | 1456 | 12 | 0 | 24 | 175 | – |
| `sdk/test/unit/test_decode.cpp` | 1325 | 13 | 0 | 51 | 272 | – |
| `sdk/test/unit/test_http_source.cpp` | 1244 | 8 | 0 | 54 | 265 | – |
| `sdk/test/unit/test_stream_decoder.cpp` | 1105 | 9 | 0 | 44 | 178 | – |
| `sdk/test/unit/test_extractor.cpp` | 1075 | 12 | 0 | 50 | 175 | – |
| `sdk/test/unit/test_playlist.cpp` | 996 | 8 | 0 | 50 | 202 | – |
| `sdk/test/unit/test_packet_factory.cpp` | 715 | 3 | 1 | 11 | 125 | – |
| `sdk/test/unit/test_extractor_isolated.cpp` | 626 | 1 | 0 | 20 | 139 | – |
| `sdk/test/unit/test_random_bag.cpp` | 529 | 7 | 0 | 12 | 106 | – |
| `sdk/test/unit/test_playback_lifecycle.cpp` | 506 | 8 | 0 | 6 | 77 | – |
| `sdk/test/unit/test_resample_formats.cpp` | 491 | 2 | 0 | 22 | 63 | – |
| `sdk/test/unit/test_switch_pending.cpp` | 472 | 6 | 0 | 9 | 140 | – |
| `sdk/test/unit/test_scan_thread.cpp` | 470 | 12 | 0 | 7 | 63 | – |
| `sdk/test/unit/test_live_source.cpp` | 456 | 4 | 0 | 6 | 100 | – |
| `sdk/test/unit/test_playlist_advance.cpp` | 418 | 7 | 0 | 19 | 44 | – |
| `sdk/test/unit/test_cosmos.cpp` | 408 | 0 | 0 | 34 | 54 | – |
| `sdk/test/unit/test_utils.cpp` | 346 | 0 | 0 | 24 | 62 | – |
| `sdk/test/unit/test_error.cpp` | 335 | 0 | 0 | 36 | 132 | – |
| `sdk/test/unit/test_player.cpp` | 332 | 0 | 0 | 17 | 58 | – |
| `sdk/test/unit/test_audio_device.cpp` | 294 | 0 | 0 | 24 | 62 | – |
| `sdk/test/unit/test_playback_position.cpp` | 276 | 4 | 0 | 6 | 38 | – |
| `sdk/test/unit/test_audio_common.cpp` | 268 | 1 | 0 | 14 | 51 | – |
| `sdk/test/unit/test_mock_publish_order.cpp` | 223 | 3 | 0 | 10 | 32 | – |
| `sdk/test/unit/test_log_housekeeping.cpp` | 210 | 7 | 0 | 5 | 26 | – |
| `sdk/test/unit/test_media_coverage.cpp` | 197 | 1 | 0 | 2 | 12 | – |
| `sdk/test/unit/test_audio_device_lifecycle.cpp` | 186 | 0 | 0 | 12 | 44 | – |
| `sdk/test/unit/test_audio.cpp` | 177 | 2 | 0 | 10 | 34 | – |
| `sdk/test/unit/test_file_search.cpp` | 146 | 2 | 0 | 5 | 40 | – |
| `sdk/test/unit/test_packet_supply.cpp` | 116 | 1 | 0 | 1 | 9 | – |
| `sdk/test/unit/test_stream_decoder_contract.cpp` | 154 | 3 | 0 | 4 | 22 | – |
| **合计** | **29,126** | **450** | **4** | **695** | **3,442 + 883** | **143 + 25** |

\* 含 `check` 函数定义自身 1 行；`check` 调用点为 143。`LiveSmoke.cpp` 的 25 是调用点（文件内 `check(` 共 26 处含定义行）。

### 1.3 长函数 / 长用例（>120 行及阈值分布）

口径：`b_struct.py` 花括号匹配求函数体/`TEST_CASE` 体起止行，`len = end - start + 1`（含签名行与右花括号行）。实测（`c_long.py` / `j_misc.py`）：

| 行数 | 起止行 | 名称 | 文件 | 类别 |
|---:|---|---|---|---|
| 339 | 406–744 | `test_player_api` | `sdk/test/TestSdkSuite.cpp` | legacy 函数（58 处 check） |
| 332 | 431–762 | `HttpMocks::handle` | `sdk/test/mocks/HttpMocks.hpp` | 桩的 HTTP 请求处理 |
| 212 | 856–1067 | `test_extractor_spec` | `sdk/test/TestSdkSuite.cpp` | legacy 函数（58 处 check） |
| 132 | 583–714 | `TEST_CASE("wav and aiff packet factory yields pcm slices without holding the payload")` | `sdk/test/unit/test_packet_factory.cpp` | 唯一 >120 行的 doctest 用例 |

阈值分布（函数 + `TEST_CASE` 合并统计）：≥120 行 **4**；≥100 行 **10**；≥80 行 **26**；≥60 行 **64**。紧随 120 下方的是 `AppUiTests::l8_duration_slot_format_and_layout` 117 行（947–1063）、`test_player_integration` 的 `TEST_CASE("removing a track above the current one keeps playback audible")` 113 行（2178–2290）、`AppUiTests::v4_state_channels_pairwise_distinct` 112 行（1807–1918）。**观察**：体量集中在「文件宽」而非「单函数深」——最大的三个文件分别是 112 slot / 4,534 行、51 用例 / 2,602 行、55 用例 / 2,542 行，平均单用例 40–50 行。

### 1.4 用例计数

| 计数体系 | 数量（实测） | 命令/位置 |
|---|---:|---|
| doctest `TEST_CASE(` | **695** | 源码正则（去注释/字符串）；`UnitTests.exe --list-test-cases` 输出同值：`unskipped test cases passing the current filters: 695`，尾行 `skipped=0` |
| doctest `TEST_SUITE(` | **94**（unit 32 文件） | 同上 |
| doctest `SUBCASE(` | **0** | 全范围无子用例 |
| `DOCTEST_SKIP` / `QSKIP` | **0 / 0** | 跳过走 `skipCase`（§3.1） |
| `TestSdkSuite` `test_*` 定义 | **9**（8 入口 + 助手 `test_extractor_single`） | `TestSdkSuite.cpp:164-1075` 函数表见下 |
| `TestSdkSuite` `check(` | 文本 144（含定义 1 行）/ 调用点 **143**（业务 142 + `init_logger` 1） | `f_suite.py`；与 `doc/test-integrity-spec.md:389` 的 #568 注记一致 |
| `TestSdkSuite` 分组 | 8 个 `run_group` 分支：`core`、`resample`、`decode`、`media`、`extractor`、`extractor_iso`、`player`、`all`（手动，无 ctest） | `TestSdkSuite.cpp:1067-1126` |
| `AppUiTests` Qt slot | **112 个测试 slot** + `initTestCase`/`init`/`cleanup` 3 个 = 115 个 `void AppUiTests::*` 定义 | `AppUiTests.cpp:295-451`（声明）、定义起于 453 |
| `LiveSmoke` `check` 调用点 | 25（不注册 ctest） | `sdk/test/LiveSmoke.cpp:207-301` 等 |
| ctest 目标 | **15**（与 ADR 0017 / `audit_invariants.py` 钉数一致；`ctest -N` 实测 `Total Tests: 15`） | `sdk/test/CMakeLists.txt` + `app/CMakeLists.txt:124` |

`TestSdkSuite.cpp` 逐函数（行数 / `check` 调用）：`check` 130–140（定义行 1）、`init_logger` 140–152（1）、`wait_for_condition` 152–164（0）、`test_audio_common` 164–176（4）、`test_file_search` 176–197（3）、`test_resample` 197–245（5）、`test_decode` 245–275（8）、`get_env_or_default` 275–284（0）、`get_env_int` 284–293（0）、`lower_ext` 293–304（0）、`normalize_ext_filter` 304–316（0）、`test_media_smoke` 316–406（6）、`test_player_api` 406–744（58）、`test_extractor_single` 744–796（0）、`test_extractor_isolated` 796–856（0）、`test_extractor_spec` 856–1067（58）、`run_group` 1067–1126（0）、`main` 1128–1161（0）。

### 1.5 `app/tests/AppUiTests.cpp` 内部结构（4,534 行）

- 行 1–60：文件头注释 + 包含（`FakeCommandPort.hpp`、`listrow.h`、`lyrics.h`、`lyricsview.h`、`mainwindow.h`、`runtimeshape.h`、`TestProcess.hpp`、`<QtTest>` 及 20 个 Qt 头）。
- 行 61–293：匿名命名空间（辅助层）：常量 `kPlayingRole`；纯函数 `sameRowVisual` 64–72；fixture/临时文件工具 `makeLyricsDir` 119–125、`writeTextFile` 127–135；窗口构造 `btnOf` 135–140、`makeWindow` 140–149、`makeWindowWithPorts` 149–158；`DropTestWindow` 161–169；INI/便携标记 `removeIni` 180–185、`inject` 187、`seedIni` 189–193、`portableMarkerPath` 199、`seedPortableMarker` 201–209、`removePortableMarker` 211；RAII `PortableMarkerGuard` 214–217、`TempDirGuard` 221–238；`topLevelCount` 240；日志/样式 `pidLogRoot` 242–247、`waitForLogText` 249–266、`qssText` 268–277、`StyleSheetScope` 279–291。
- 行 295–451：`class AppUiTests : public QObject`（`Q_OBJECT`）：`private slots:` 112 个测试 slot + 3 个生命周期（声明 300–447），`private: QPointer<MainWindow> m_lastWindow`。
- 行 453–477：`initTestCase()`（pid 化曲库/歌词目录）、`init()`（每用例清 QSettings）、`cleanup()`（删 `m_lastWindow`）。
- 行 479–4500：测试区按注释分段（`// ============ …区 ============`）：S 479、L 830、T 1313、E 1451、P 1589、V 1710、F 2063、VOL 2153、M 2210、D 2587、D 续 2852、L 续（过滤）3036、L 续（排序）3236、LIB 3411、LYR 4063。段间另有一组辅助函数 2854–2898（`lastMoveArgs` 2854–2865、`orderArgs` 2865–2878、`positionOfIndex` 2878–2883、`applyOrder` 2883–2898）。
- 行 4503–4532：自定义 `main()`（不走 `QTEST_MAIN`：初始化 `QApplication`、pid 化日志与 `QSettings::IniFormat` 路径、`qExec`），行 4534 `#include "AppUiTests.moc"`。
- slot 按前缀分组（实测）：`s` 12、`l` 21、`t` 7、`e` 7、`p` 5、`v` 8、`f` 4、`vol` 2、`m` 8、`d` 11、`lib` 17、`lyr` 9、`shape` 1。

### 1.6 其他大文件内部结构（要点）

| 文件 | 结构 |
|---|---|
| `test_player_integration.cpp` 2,602 行 | 匿名命名空间 helper 行 28–153（`waitForState` 31–42、`waitFor` 42–53、`waitForSteadyPositionRate` 53–77、`readAllBytes` 81–92、`writeAllBytes` 94–104、`keepPercent` 104–109、`ScopedReadDelay` 119–…、`waitForQueuedBytes` 126–134）；8 个 `TEST_SUITE`（154–188、188–389、389–404、404–465、465–514、514–542、542–1681、1681–2602），51 例；最大两套件 `MusicPlayer Interactive Paths` 20 例 / 1,140 行、`PublicPlayer Interactive Paths` 14 例 / 922 行 |
| `test_bad_input.cpp` 2,542 行 | 行 34–922 为匿名命名空间（`TempFileSet` 50–105、`readWholeFile` 109、`readWholeFile`/`writeWholeFile`/`drainUntilSettled` 150–179、`makeDevSpec` 34–46、`makePlayList` 252–266、`waitFor` 266–279、`patchWav*`/`writeU32*` 等字节手术 helper）；四个 `TEST_SUITE`：`BadInput Rejection` 923–1788（30 例）、`BadInput Frames` 1790–1987（9 例）、`BadInput Duration` 1989–2224（8 例）、`BadInput Tags` 2226–2542（8 例） |
| `test_streaming_budget.cpp` 1,456 行 | 单个 `TEST_SUITE("StreamingBudget")` 30–1456，24 例；helper 12 个：`makeDevSpec` 35–48、`drainRing` 70–88、`isSilenceWindow` 88–94、`seekAndCatchSilenceWindow` 94–123、`playWithExtractor` 134–221（88 行）、`playWholeTrack` 221–238、`devBytesToMs` 238–247、`declaredDurationMs` 247–263、`measurePacketProfile` 374–397、`probeTrack` 405–428、`checkBoundaryRecomputedFormat` 1364–1423；类 `PlaybackObservation` 57–70、`WholeViewExtractor` 432–485 |
| `test_decode.cpp` 1,325 行 | 7 个 `TEST_SUITE`（始行 31/60/298/557/745/810/865）；helper 13 个（`loadBinaryFile` 167–189、`waitForDecoderState` 203–222、`waitForDecoderStateWithDrain` 222–249、`concatenatePacketPayload` 254–282 等）；类 `TestDecodeCallback`、`ChunkedDecodeCallback`、`TestProcessExtractor` 等 |
| `test_http_source.cpp` 1,244 行 | 5 个 `TEST_SUITE`（`HttpSource` 25 例、`PlaylistUrlDispatch` 6、`AbortSignalWiring` 4、`HlsUrlDirect` 16、`AbortInterruptContract` 3）；helper 8 个：`loadPlayList` 406–438、`makeHlsPlaylist` 639–658、`makeEventPlaylist` 658–673、`makeMasterPlaylist` 673–683、`makeFileEscapePlaylist` 683–696、`fileUrlFromPath` 696–717、`waitForDecoderStateWithDrain` 727–757、`drainRingBytes` 757–778 |
| `test_stream_decoder.cpp` 1,105 行 | 9 个 `TEST_SUITE`、44 例；helper 含 `makeDevSpec` 19–31、`waitForDecoderState` 31–50、`waitForDecoderStateWithDrain` 50–77、`MockExtractor` 95–131 |
| `test_extractor.cpp` 1,075 行 | 5 个 `TEST_SUITE`、50 例；`MockDataSource` 29–89、`unitTempDir` 179–200、`sniffUnitMagic` 370–381、`makeMagicHeader` 381–407 等 |
| `test_playlist.cpp` 996 行 | 5 个 `TEST_SUITE`、50 例；`makeMusicPlayListForTest` 22–36、`makeMusicPlayListWithOneTrack` 36–57、`makeMusicPlayListWithTracks` 57–80、`makePositionedTwoTrackPlayList` 80–88、`makeEditPlayList` 130–142、`writeBytes` 142–152、`waitForCount` 152–165 |
| `sdk/test/mocks/HttpMocks.hpp` 871 行 | 命名空间 `sb_httpmock`：socket/大小端工具（49–140）、`fixtureBytes()` 156、`mp3FixtureBytes()` 164、`liveSegmentBytes()` 188–…、`class MockHttpServer` 243–871（`handle(Socket)` 431–762 共 332 行 + `serve()` 418–431 线程入口 + 失败/挂起窗口脚本 `setPlaylistFailWindow`/`setSegmentFailWindow`/`setSegmentHangWindow`/`setPlaylistHangWindow` 等）；`waitForHangReady` 854–868 |
| `sdk/test/fixtures/SyntheticWav.hpp` / `SyntheticAiff.hpp` | 85 / 180 行，纯 inline 合成媒体：`makeWavBytes`（重载 17–71 / 73–76）、`makeSilentWavBytes` 78、`makeToneWavBytes` 80、`makeToneWavBytesAt` 82–85；`makeAiffBytes` 93–169（77 行）、`makeToneAiffBytesAt` 169–178 |
| `sdk/test/mocks/PlayerMocks.hpp` 345 行 | 2 个类：`MockPlayerCallbacks`（`soundbridge::PlayerCallbacks` 记录器）、`MockMusicPlayerListener`（`sdk::MusicPlayerListener` 记录器 + `countEvents`/`firstEvent`/`reset` 等） |
| `sdk/test/mocks/AudioDeviceDouble.hpp` 136 行 | 单个 `AudioDeviceDouble : IAudioDevice` 装饰器（全直通 + 按次失败脚本） |
| `sdk/test/LiveSmoke.cpp` 301 行 | `LogInit` 45–55、`check` 58–66、`loadPlayList` 84–111、`decoder` 133–135、`sample` 135–166、`printStates`、`steadyPlay`、`printCounts`、`main` 207–301 |

---

## 2. 重复与夹具

### 2.1 共享夹具 / 替身与被包含面（实测，`#include` 取原始行）

| 文件 | 行 | 被哪些测试 TU 包含（文件数） | 主要使用面 |
|---|---:|---|---|
| `fixtures/RealMediaFixture.hpp` | 117 | 15 个 TU（`TestSdkSuite`、`test_bad_input`、`test_decode`、`test_error`、`test_extractor`、`test_extractor_isolated`、`test_http_source`、`test_live_source`、`test_media_coverage`、`test_packet_factory`、`test_packet_supply`、`test_player_integration`、`test_playlist`、`test_stream_decoder`、`test_streaming_budget`；另被 `HttpMocks.hpp`、`LiveSmoke.cpp` 包含） | 真实 `music/` 媒体路径、`openOrSkip`、`coverageToleranceMs` |
| `fixtures/TempMediaDir.hpp` | 81 | 12 个 TU（`test_audio_common`、`test_extractor_isolated`、`test_file_search`、`test_log_housekeeping`、`test_playback_lifecycle`、`test_player`、`test_player_integration`、`test_playlist`、`test_playlist_advance`、`test_random_bag`、`test_scan_thread`、`test_switch_pending`）+ `SyntheticWavFixture.hpp` | 标识符出现 128 次 / 15 文件（含定义头） |
| `fixtures/SyntheticWav.hpp` | 85 | 9 个 TU + `SyntheticWavFixture.hpp` | `makeToneWavBytes` 69 次 / 9 文件；`makeSilentWavBytes` 14 次 / 3 文件；`makeWavBytes` 7 次 / 2 文件（另 `SyntheticWavFixture.hpp`、`test_stream_decoder.cpp`） |
| `fixtures/SyntheticWavFixture.hpp` | 88 | 4 个 TU（`test_bad_input`、`test_extractor_isolated`、`test_stream_decoder`、`test_streaming_budget`） | 标识符 24 次 / 5 文件 |
| `fixtures/SyntheticAiff.hpp` | 180 | 2 个 TU（`test_extractor_isolated`、`test_file_search`） | `makeAiffBytes` 8 次 / 2 文件；`makeToneAiffBytesAt` 2 次 / 2 文件 |
| `fixtures/SkipGuard.hpp` | 71 | 8 个 TU（`test_bad_input`、`test_extractor_isolated`、`test_media_coverage`、`test_packet_factory`、`test_packet_supply`、`test_player_integration`、`test_stream_decoder`、`test_streaming_budget`） | `skipCase`（§3.1） |
| `fixtures/TestProcess.{hpp,cpp}` | 77 + 191 | 5 个 TU（`TestSdkSuite`、`test_http_source`、`test_log_housekeeping`、`LiveSmoke`、`UnitTestsMain`） | `processId()` 12 次 / 7 文件；`prepareLogDir` 5 次；`pruneAbandonedLogs` 10 次 / 3 文件 |
| `mocks/PlayerMocks.hpp` | 345 | 5 个 TU（`test_mock_publish_order`、`test_player`、`test_player_integration`、`test_scan_thread`、`test_switch_pending`） | `MockMusicPlayerListener` 63 次 / 6 文件（含头）；`MockPlayerCallbacks` 36 次 / 4 文件 |
| `mocks/HttpMocks.hpp` | 871 | 3 个 TU（`LiveSmoke`、`test_http_source`、`test_live_source`） | `MockHttpServer` 94 次 / 4 文件；`fixtureBytes` 52 次 / 4 文件；`mp3FixtureBytes` 3 次；`waitForHangReady` 2 次 |
| `mocks/AudioDeviceDouble.hpp` | 136 | 1 个 TU（`test_player_integration`） | 标识符 7 次 / 2 文件（含头） |
| `app/tests/FakeCommandPort.hpp` | 166 | 仅 `AppUiTests.cpp` | `FakeCommandPort` 114 次（`AppUiTests` 内）+ 头文件自身 1 次 |

> `HttpMocks` vs 生产 `HttpSource`：`HttpMocks.hpp:10,42` 自述是本地 mock HTTP/HLS 服务器（真实 socket + 脚本化失败/挂起窗口），与生产 `HttpSource` 为**有意的测试替身**关系；此处只记录相似/差异事实，不裁决。
> 全部 11 个 `fixtures/`+`mocks/` 头文件都有测试 TU 包含，未发现完全无人包含的辅助头文件（单个符号的未用面见 §3.4）。

### 2.2 轮询等待 helper 重复（实测，`m_poll.py`）

没有共享轮询头：`wait*/poll*/drain*` 形态的 helper 共 **28 个定义，分布 16 个文件**；27 个是各测试文件自己的本地实现，仅 `waitForHangReady`（`HttpMocks.hpp:854-868`）放在共享 mock 头里。按名字聚合（行号范围）：

| 名称 | 份数 | 位置（行范围，行数） |
|---|---:|---|
| `waitFor` | 4 | `test_bad_input.cpp:266-279`(14)、`test_player_integration.cpp:42-53`(12)、`test_scan_thread.cpp:66-77`(12)、`test_switch_pending.cpp:86-98`(13) |
| `waitForState` | 2 | `test_player_integration.cpp:31-42`(12)、`test_switch_pending.cpp:108-114`(7) |
| `waitForCount` | 2 | `test_playlist.cpp:152-165`(14)、`test_scan_thread.cpp:167-173`(7) |
| `waitForDecoderState` | 2 | `test_decode.cpp:203-222`(20)、`test_stream_decoder.cpp:31-50`(20) |
| `waitForDecoderStateWithDrain` | 3 | `test_decode.cpp:222-249`(28)、`test_stream_decoder.cpp:50-77`(28)、`test_http_source.cpp:727-757`(31) |
| `drainBytes` | 2 | `test_playback_lifecycle.cpp:99-122`(24)、`test_playback_position.cpp:71-94`(24) |
| 单份 | 13 | `waitUntil`(test_playback_lifecycle 86–99)、`waitForNewCallback`(test_playlist_advance 42–63)、`waitForLatestIndex`(test_playlist_advance 63–77)、`waitForAtLeast`(test_scan_thread 173–179)、`drainUntilSettled`(test_bad_input 150–179)、`drainRing`(test_streaming_budget 70–88)、`drainRingBytes`(test_http_source 757–778)、`pollUntil`(test_live_source 124–139)、`waitForQueuedBytes`(test_player_integration 126–134)、`waitForSteadyPositionRate`(test_player_integration 53–77)、`wait_for_condition`(TestSdkSuite 152–164)、`waitForLogText`(AppUiTests 246–266)、`waitForHangReady`(HttpMocks 854–868) |

成对相似度（`difflib`，按去缩进行序列；`j_misc.py`）：

| 相似度 | 对 |
|---:|---|
| 100.0% | `test_decode.cpp:222-249` vs `test_stream_decoder.cpp:50-77` `waitForDecoderStateWithDrain`（逐行相同） |
| 100.0% | `test_playlist.cpp:142-152` vs `test_switch_pending.cpp:98-108` `writeBytes`（11 行逐行相同） |
| 95.8% | `test_playback_lifecycle.cpp:99-122` vs `test_playback_position.cpp:71-94` `drainBytes`（24 行） |
| 92.9% | `test_playback_lifecycle.cpp:40-53` vs `test_playback_position.cpp:30-43` `makeSpec`（14 行） |
| 92.3% | `test_bad_input.cpp:476-482` vs `test_player_integration.cpp:104-109` `keepPercent` |
| 90.9% | `test_playlist.cpp:142-152` vs `test_scan_thread.cpp:29-39` `writeBytes` |
| 90.0% | `test_decode.cpp:203-222` vs `test_stream_decoder.cpp:31-50` `waitForDecoderState`（20 行） |
| 88.1% | `test_decode.cpp:222-249` vs `test_http_source.cpp:727-757` `waitForDecoderStateWithDrain` |
| 80.0% | `test_bad_input.cpp:453-462` vs `test_streaming_budget.cpp:238-247` `devBytesToMs`；`test_player_integration.cpp:42-53` vs `test_switch_pending.cpp:86-98` `waitFor` |
| 31.6–53.8% | 其余 `waitFor` 变体（签名/步长/谓词类型不同） |

全范围 `sleep_for`/`sleep` 调用（去注释后）合计 **89 处**，分布 22 文件；最多 `test_player_integration.cpp` 24 处、`test_cosmos.cpp` 10 处、`test_scan_thread.cpp` / `test_stream_decoder.cpp` 各 6 处。`unit/AGENTS.md` 的约定是「异步接口沿用 `std::promise/std::future` 或轮询 helper，而不是裸 sleep」；上述 28 个 helper 即该约定的本地实现形态。

### 2.3 合成媒体与 WAV/AIFF 字节构造（实测）

- **共享合成头**：`SyntheticWav.hpp`（85 行：`makeWavBytes`×2、`makeSilentWavBytes`、`makeToneWavBytes`、`makeToneWavBytesAt`）与 `SyntheticAiff.hpp`（180 行：`makeAiffBytes` 77 行、`makeToneAiffBytesAt`）在 `fixtures/`；`SyntheticWavFixture.hpp`（88 行）把 `TempMediaDir` + `makeToneWavBytesAt(25,16000,1)` 包成与 `RealMediaFixture` 同接口的替身。
- **本地另写的字节构造器（未走共享头）**：
  - `test_extractor_isolated.cpp:15-67` `makeFloatWavBytes(formatTag, bitsPerSample, extensible)`（53 行，自行写 `RIFF`/`WAVE`/`fmt `/`fact`/`data` chunk）——与 `SyntheticWav.hpp` 的 WAV 头构造是第二套实现（相似度 46% 的行级比对仅说明结构不同，不裁决）。
  - `test_bad_input.cpp` 的字节手术组：`patchWavSampleRate` 698–726、`patchWavChannels` 848–890、`writeU32BE/LE` 566–608、`writeU64BE/LE`、`dropTailBytes` 484、`keepPercent` 476–482、`breakHeader`（test_scan_thread.cpp:46-60）等。
  - `HttpMocks.hpp:218-232` 内联造 44 字节 WAV 头（`liveSegmentBytes`）。
  - `AppUiTests.cpp:4092-4302` 用 `writeTextFile(..., "RIFF")` 写 4 字节伪 WAV（10 处）给曲库/歌词/排序用例当占位文件。
- **与真实素材的混用**：`test_stream_decoder.cpp` 同时包含 `RealMediaFixture.hpp`、`SyntheticWavFixture.hpp`；`test_streaming_budget.cpp` 同理。`test_media_coverage.cpp` 仅 2 例（`checkCoverage` 长用例 83–159，77 行）覆盖 `kMediaCases` 表。

### 2.4 临时目录 / 进程隔离 / 日志初始化样板（实测）

- **临时目录实现 4 套**：共享 `TempMediaDir`（`fixtures/TempMediaDir.hpp`，81 行，12 TU 包含）＋ 本地 `TempFileSet`（`test_bad_input.cpp:50-105`，56 行，自带 `_mkdir`/pid 前缀/析构清理，42 处使用）＋ `test_extractor.cpp:179-200` `unitTempDir()`/`createUnitFilePath` 200–205（env 回退链 `SB_TEST_TMP→TMPDIR→TEMP→TMP→.`）＋ `AppUiTests.cpp:221-238` `TempDirGuard` 与 `initTestCase` 里 pid 化 `g_musicDir`/`g_lyricsDir`、`main()` 里 `app_ui_tests_<pid>`。`#ifdef _WIN32` 的 `_getpid`/`getpid` 与 `_mkdir`/`mkdir` 分支在 3 个文件各写一遍（`TempMediaDir.hpp:30-38,45-50`、`TestProcess.hpp:27-40`、`test_bad_input.cpp:61-63,90-92`）。
- **进程/日志隔离**：`TestProcess.{hpp,cpp}`（`processId()`、`prepareLogDir`、`pruneAbandonedLogs`，含 4 条注释记录：`ctest -j4` 下 `./log/unittest_<秒>` 撞名 EIO、`sdk/test/log` 涨到 10,402 文件 / 1.9 GB 时 `sdk_badinput_rejection_tests` 从 28 s 涨到 64 s）。`UnitTestsMain.cpp:11-23`、`TestSdkSuite.cpp:140-152`、`LiveSmoke.cpp:45-55`、`AppUiTests.cpp:4501-4532` 各自写了一份日志初始化（4 份 `LogInit`/`init_logger`/`main` 内联调用）。
- **`./log` 字面量**：全测试代码 78 处（`test_player_integration.cpp` 51 处、`test_player.cpp` 12 处等）——多数是 `MusicPlayer(&listener, "./log")` 的构造参数，再被 `TestProcess` 的 pid 化 CWD 兜住。
- **Qt 初始化样板**：仅 `AppUiTests.cpp` 一份（单 TU 单可执行，无重复）；`StyleSheetScope` 279–291、`PortableMarkerGuard` 214–217、`TempDirGuard` 221–238、`pidLogRoot` 242–247 为该文件内部夹具。

### 2.5 重复常量 / 素材名（实测，原始字符串字面量）

| 字面量 | 出现次数 | 主要文件 |
|---|---:|---|
| `"music.wav"` | 151 | `test_player_integration` 37、`test_playlist` 29、`test_bad_input` 17、`test_playlist_advance` 16、`test_random_bag` 12、`test_player_integration` 内 `"media missing: music.wav"` 固定串 18 次等 |
| 真实素材名 `"小镇姑娘-陶喆.flac"` 28、`"萨克斯机.asf"` 24、`"Ringtones-耳聆网.ogg"` 21、`"music-ape.ape"` 20、`"music-mkv.mkv"` 19、`"摇滚乐_Freesound.m4a"` 18、`"十七岁-陶喆.96.wma"` 14、`"小镇姑娘-陶喆.128.mp3"` 14、`"俱乐部音乐循环-Freesound.aiff"` 13、`"WavinFlag.aac"` 13 等 | 跨 3–5 个文件重复（同一素材名在 extractor / stream_decoder / streaming_budget / bad_input / TestSdkSuite 各写一遍） |
| 测试本地文件名 `"t0.wav"` 16、`"t1.wav"` 14、`"t2.wav"` 7（`test_switch_pending.cpp`）、`"first.wav"` 12、`"second.wav"` 10、`"alpha.wav"` 8、`"bravo.wav"` 6、`"charlie.wav"` 6（`test_player_integration.cpp`） | – | 各文件内部重复 |
| 扩展名清单 `.wav` 75、`.aac` 42、`.flac` 35、`.mp3` 32、`.m4a` 28、`.ogg` 25、`.mkv` 22、`.asf` 21 等 | – | `test_media_coverage.cpp` 的 `kMediaCases` 是覆盖矩阵真源（`audit_invariants.py` 钉 `kMediaCases`），其余按需内联 |
| `"./log"` | 78 | 见 §2.4 |
| `"library/music_root"` 13、`"/song.wav"` 7、`"a.flac"`/`"b.flac"`/`"A.flac"`/`"B.flac"` 等 | – | `AppUiTests.cpp` 内部 |

### 2.6 其他成对/成组重复 helper（实测）

- `makePlayList` ×4：`test_bad_input.cpp:252-266`、`test_playback_lifecycle.cpp:146-161`、`test_random_bag.cpp:39-52`、`test_scan_thread.cpp:155-167`（同名不同签名；两两相似度 33.3–58.1%）。
- `makeDevSpec` ×3：`test_bad_input.cpp:34-46`、`test_stream_decoder.cpp:19-31`、`test_streaming_budget.cpp:35-48`。
- `loadPlayList` ×3：`LiveSmoke.cpp:84-111`、`test_http_source.cpp:406-438`、`test_live_source.cpp:50-77`。
- `writeBytes` ×3（见 §2.2）；`makeSpec` / `drainBytes` 成对 92–96%；`waitForDecoderStateWithDrain` ×3（最高 100%）。
- 测试内各自重新实现的 mock/记录器：`TestSdkSuite.cpp` 自带 `DecodeCollector`、`LegacyPlayerProbe`、`PublicPlayerProbe`（41–130），与 `PlayerMocks.hpp` 的 `MockPlayerCallbacks`/`MockMusicPlayerListener` 记录同一组回调（`TestSdkSuite` 因是 legacy 入口不包含 `PlayerMocks.hpp`）；`test_player_integration.cpp` 另定义 `ScopedReadDelay` 121–…，与 `test_scan_thread.cpp:63-66` `ScopedProbeDelay`、`test_switch_pending.cpp:28-30` `ScopedOpenDelay` 为同形 RAII（各自 2–7 行）。
- `test_local` 私有提取器替身：`test_extractor.cpp:311-353`、`test_stream_decoder.cpp:95-131` `MockExtractor`、`test_streaming_budget.cpp:432-485` `WholeViewExtractor`、`test_decode.cpp:142-167` `TestProcessExtractor`、`test_playback_lifecycle` 等各有子类，未共享基类。

---

## 3. 死测试与失效注释

### 3.1 跳过机制与调用点（实测）

- `QSKIP` 0 处、`DOCTEST_SKIP` 0 处、`QEXPECT_FAIL` 0 处；跳过统一走 `fixtures/SkipGuard.hpp` 的 `skipCase(reason)`（`SkipGuard.hpp:49-61`）：打印 `SKIP: <reason>`、计数、`CI∈{true,1}` 时 `FAIL_CHECK("skip not allowed in CI: ...")`；`atexit` 打印 `skipped=<n>`。
- `skipCase(` 文本 215（含 `SkipGuard.hpp` 定义行 1 处）→ 调用点 **214**，分布 8 文件：

| 文件 | 调用点 | 形态（抽读） |
|---|---:|---|
| `test_player_integration.cpp` | **126** | `if (!...media...) { skipCase("media missing: music.wav"); return; }`、合成两轨失败、playlist 未加载、`no usable audio device: play never reached Playing` 等 |
| `test_bad_input.cpp` | 35 | `real-media: <文件名> 未随仓库下发` 等守卫 |
| `test_streaming_budget.cpp` | 18 | `real-media: ...` 守卫 |
| `test_stream_decoder.cpp` | 14 | 同上 |
| `test_extractor_isolated.cpp` | 12 | 同上 |
| `test_packet_factory.cpp` | 7 | 同上 |
| `test_media_coverage.cpp` | 1 | 同上 |
| `test_packet_supply.cpp` | 1 | 同上 |

- 运行时实测：本机 `UnitTests.exe --list-test-cases` 尾行 `skipped=0`；`doc/test-integrity-spec.md:382` 记「`CI=true` 下当前 0 次跳过（`music/` 27 素材覆盖全部依赖）」。与 #568 注记的 87 处差额见 §0。

### 3.2 无断言 / 冒烟用例与恒真断言（实测）

- **体内 0 个断言宏的 `TEST_CASE`：7 / 695（1.01%）**（仅按 `REQUIRE*/CHECK*/FAIL*/QVERIFY*/QCOMPARE/check(` 字面统计，未把「内部含断言」的 helper 调用展开）：

| 文件:行 | 行数 | 用例名 | 体内实际内容 |
|---|---:|---|---|
| `test_decode.cpp:746-751` | 6 | `Construction`（FLACDecode） | 构造 `FLACDecode decode(&callback)`，无断言 |
| `test_decode.cpp:768-777` | 10 | `Set abort flag` | `decode.setAbortFlag(&abortFlag); abortFlag = true;`，无断言 |
| `test_decode.cpp:811-816` | 6 | `Construction`（VorbisDecode） | 构造，无断言 |
| `test_decode.cpp:824-833` | 10 | `Set abort flag`（Vorbis） | 同上 |
| `test_player_integration.cpp:392-403` | 12 | `setPosition updates position` | 构造 + `sleep 100ms`×2 + `setPosition(5000)`，无断言 |
| `test_playlist.cpp:507-513` | 7 | `setTraceId updates trace ID` | 仅调用 `setTraceId("test-trace-123")` |
| `test_resample_formats.cpp:85-101` | 17 | `resample with minimum valid sample rate` | 构造后仅调 `resample.initCheck()`，不判返回值 |

- **恒真断言**：`CHECK(true)` 11 处（`test_audio_device.cpp` 9、`test_decode.cpp` 1、`test_player_integration.cpp` 1）+ `REQUIRE(true)` 1 处（`test_audio_device.cpp`）——多处在 do-while(0) 风格的写入/动作槽后充当「执行到这里」占位。
- **仅退出码无消息的 legacy 路径**：`test_extractor_isolated()` / `test_extractor_single()`（`TestSdkSuite.cpp:744-856`）0 处 `check()`，用 `bool ok = extHelper && extHelper->initCheck() == sdk_utils::OK` 与 `&=` 累加、经 `main` 退出码回传；失败时无「哪个格式」的消息（与 `docs/research/testsdksuite-migration-eval.md` 所述一致，已注册为 `sdk_extractor_iso_tests`）。
- `AppUiTests.cpp` 的 slot 无「无断言」项（`ASSERT` 形态 883 处）；个别兜底断言带注释说明非恒真（如 `QVERIFY(rescan != nullptr); QVERIFY(rescan->isEnabled()); /* 保证下面这次点击不是空转 */`，`AppUiTests.cpp` 末尾附近）。

### 3.3 注释掉的测试代码（实测）

- 行扫描 `^\s*/\*+\s*(REQUIRE|CHECK|TEST_CASE|QVERIFY|QCOMPARE)`：**0** 处；`^\s*//\s*(REQUIRE|CHECK|TEST_CASE|QVERIFY|QCOMPARE|assert)(...)`：**0** 处。
- 命中的 5 条 `// …CHECK/REQUIRE…` 都是**叙述/历史**而非可执行的禁用代码：`HttpMocks.hpp:272`（参数说明）、`test_live_source.cpp:155`（判据公式）、`test_mock_publish_order.cpp:41`（为何用 CHECK 不用 REQUIRE）、`test_player_integration.cpp:79`（「显式跳过的实现已提到 fixtures/SkipGuard.hpp（#351）」）、`test_playlist_advance.cpp:155`（变异测试判红记录 `#357 res`）。
- 结论（事实层）：本时点**未见整块注释掉的测试用例**；若历史上有过，已由 #351/#357 等清理。

### 3.4 未被引用的辅助项与素材（实测）

- **受控素材零引用**：`sdk/test/6-48000_fltp_2.aac` —— `git grep -n '6-48000_fltp_2' -- . ':(exclude)sdk/3rdparty'` 输出为空（源码、脚本、文档、CI 均无）；同目录 `6-48000_fltp_1.aac` 7 处命中、`1-44100_s16le_2.pcm` 被 `TestSdkSuite.cpp:201`、`test_audio_common.cpp:85`、`scripts/run_sdk_tests.ps1:40` 引用；`sdk/test/music.wav` 被 `TestSdkSuite::test_file_search` 经 `recursiveFileSearch(".")` 间接断言（`TestSdkSuite.cpp:184,194`），并被 `scripts/run_sdk_tests.ps1:42` 复制。
- **fixture/mock 文件**：11 个头/源文件全部至少被 1 个测试 TU 包含（§2.1），无整文件未引用项。
- **符号级抽检**：`MockHttpServer` 的方法在外部的引用（不含头内自调）：`url` 64、`port` 41、`handle` 29、`requestCount` 10、`setPlaylistFailWindow` 4、`setPlaylistHangWindow` 2、`setSegmentFailWindow` 2、`setSegmentHangWindow` 2；`serve`/`holdOpenWithoutBody` 0（仅头内使用）、`hangReady` 0（经 `waitForHangReady` 使用）。`PlayerMocks.hpp` 的 `countEvents`/`firstEvent`/`reset` 各有 2 份同名重载（分别属两个 mock 类）。
- **`sdk/test/log/`**：47 个 `*.log` / 21 MB 的本地残留（gitignore，未入库），文件名格式 `sdk_test_suite_<pid>_<日期>_<时间>_00000.log`；`TestProcess` 的 `pruneAbandonedLogs` 负责回收（§2.4）。

### 3.5 失效的行号/符号注释与陈旧计数注记（实测 + 抽检）

- 测试代码里的 `文件:行` 引用共 **7 处**（`git grep` 正则 `.cpp|.hpp|…:[0-9]+`），逐条对照当前源码：

| 注释位置 | 注释内容 | 当前实际 | 判定 |
|---|---|---|---|
| `test_audio_device_lifecycle.cpp:16` | `getDeviceSpec()` 在 `AudioDevice.cpp:100-104` | `AudioDevice.cpp:103-107` 是 `getAudioSpec`（`getDeviceSpec` 包装在 `AudioDevice.cpp:301-305`）；`100-104` 落在 `selectDevice` 末尾 | 已漂移（约 4 行） |
| `test_audio_device_lifecycle.cpp:17` | 先例 `test_audio_device.cpp:157-167` | 157–167 正是 `TEST_CASE("Default audio spec values")` | 对齐 |
| `test_audio_device_lifecycle.cpp:51` | 重复 open 被拒 `AudioDevice.cpp:108-110` | `open()` 起于 109，`m_isOpen` 拒绝在 111–114 | 漂移 2–3 行 |
| `test_audio_device_lifecycle.cpp:71` | 未 open 失败 `AudioDevice.cpp:148-151` | `start()` 起于 147，`if (!m_isOpen)` 在 152–156 | 漂移 ~4 行 |
| `test_audio_device_lifecycle.cpp:101` | 重复 start 幂等 `AudioDevice.cpp:152-154` | 幂等返回 0 在 157–159 | 漂移 ~5 行 |
| `test_player_integration.cpp:266` | `MusicPlayer.cpp:326-330 → onMusicPlayListError:707` | `MusicPlayer.cpp:326-330` 现为 `getMusicCount()`/`addTrack` 开头；`onMusicPlayListError` 定义在 `sdk/MusicPlayer.cpp:1254` | 已失效（行号跨度大） |
| `test_streaming_budget.cpp:28` | `drainUntilSettled` 见 `test_bad_input.cpp:151` | `drainUntilSettled` 签名在 152–153（150–151 是上一结构体结尾与空行） | 差 1–2 行 |

- **陈旧计数注记（注释/文档里的静态计数落后于源码）**：
  - `app/tests/AppUiTests.cpp:299` 写 `S 区（状态，10 条）`，该区现有 12 个 slot（`s1`…`s12`）；`:372` 写 `M 区（播放列表面板，5 条）`，现有 8 个 slot（`m1`…`m8`）。文件头 1–4 行已自述「不在此复制条数（#453 后停在 97、#466 后停在 99），需要时回 spec §9.7.2」——但区段头部的「N 条」仍是第二副本。
  - `sdk/test/AGENTS.md` 的 `#568` 注记写「doctest 702 例 / 32 文件 / 3292 处断言宏」（2026-12-16 时点），当前为 695 例 / 32 个 `test_*.cpp`（+Main）/ 3,442 断言宏（§1.4、§5.1）。
  - `doc/test-integrity-spec.md:382` 的 `skipCase` 87 处（7 文件），当前 214 处（8 文件）。
- **注释自述与实际一致性抽检**：`unit/AGENTS.md` 与 `sdk/test/AGENTS.md` 的路径/入口描述（`UnitTestsMain.cpp`、`LiveSmoke` 不注册 ctest、`HttpMocks`/`PlayerMocks` 位置）与当前目录结构一致；`sdk/test/AGENTS.md` 的覆盖率 33.17% 是 2026-04-08 首测快照（文档自标「勿作基线」）。

---

## 4. 运行耗时分布

### 4.1 CI 实测（同提交 `cf3507ddc`，Windows `-j4`）

来源：`gh run view 50201916922`（`sdk-windows`，windows job，结论 success，step `Run SDK tests` 01:35:57Z→01:37:08Z）；命令 `ctest --test-dir build -R sdk_ -j4 --output-on-failure`（`.github/workflows/sdk-windows.yml:181`）。以下为日志逐行摘录：

```text
 1/15 Test  #2: sdk_resample_tests ...............   Passed    0.05 sec
 2/15 Test  #1: sdk_core_tests ...................   Passed    0.07 sec
 3/15 Test  #3: sdk_decode_tests .................   Passed    0.06 sec
 4/15 Test  #7: sdk_extractor_spec_tests .........   Passed    0.07 sec
 5/15 Test  #5: sdk_extractor_iso_tests ..........   Passed    0.09 sec
 6/15 Test  #4: sdk_player_tests .................   Passed    2.14 sec
 7/15 Test  #6: sdk_media_smoke ..................   Passed    4.00 sec
 8/15 Test #11: sdk_badinput_duration_tests ......   Passed   16.12 sec
 9/15 Test  #9: sdk_badinput_rejection_tests .....   Passed   23.35 sec
10/15 Test #10: sdk_badinput_frames_tests ........   Passed   28.01 sec
11/15 Test #12: sdk_badinput_tags_tests ..........   Passed   14.26 sec
12/15 Test #15: sdk_app_ui_tests .................   Passed    7.46 sec
13/15 Test #13: sdk_streaming_tests ..............   Passed   20.28 sec
14/15 Test #14: sdk_interaction_tests ............   Passed   20.14 sec
15/15 Test  #8: sdk_unit_tests ...................   Passed   70.37 sec
100% tests passed, 0 tests failed out of 15
Total Test time (real) =  70.53 sec
```

### 4.2 Linux CI（同提交，串行）与本机实测（`-j4`）

- Linux CI 来源：`gh run view 50201916979`（`sdk-coverage`，coverage job，success）；ctest 由 `cmake --build build --target coverage` → `scripts/coverage/run_linux.sh:29` 调 `ctest --test-dir "${BUILD_DIR}" -R sdk_ --output-on-failure`，**不带 `-j`**；`Total Test time (real) = 132.37 sec`（`sdk_unit_tests` 57.31、`sdk_interaction_tests` 19.83、`sdk_streaming_tests` 16.59、`sdk_badinput_rejection_tests` 8.29、`frames` 7.82、`tags` 6.18、`duration` 5.14、`sdk_app_ui_tests` 5.24、`sdk_media_smoke` 3.89、`sdk_player_tests` 1.96、其余 ≤0.02）。
- 本机实测（2026-12-18，Windows / MinGW，`build/` 已有产物，`ctest --test-dir build -j4 --output-on-failure`，exit 0）：`Total Test time (real) = 81.82 sec`（`sdk_unit_tests` 81.41、`sdk_streaming_tests` 59.32、`sdk_badinput_frames_tests` 28.27、`sdk_badinput_tags_tests` 26.65、`sdk_badinput_rejection_tests` 25.66、`sdk_interaction_tests` 23.17、`sdk_badinput_duration_tests` 15.52、`sdk_app_ui_tests` 9.08、`sdk_media_smoke` 4.78、`sdk_player_tests` 2.77、其余 ≤0.08）。

| 目标 | TIMEOUT(s) | 用例数 | Windows CI 秒 | Linux CI 串行秒 | 本机 `-j4` 秒 |
|---|---:|---:|---:|---:|---:|
| `sdk_core_tests` | 60 | legacy：`core`（7 check） | 0.07 | 0.01 | 0.05 |
| `sdk_resample_tests` | 60 | legacy：`resample`（5 check） | 0.05 | 0.01 | 0.05 |
| `sdk_decode_tests` | 60 | legacy：`decode`（8 check） | 0.06 | 0.01 | 0.06 |
| `sdk_player_tests` | 60 | legacy：`player`（58 check） | 2.14 | 1.96 |2.77 |
| `sdk_extractor_iso_tests` | 60 | legacy：`extractor_iso`（0 check） | 0.09 | 0.02 | 0.08 |
| `sdk_media_smoke` | 60 | legacy：`media`（6 check） | 4.00 | 3.89 | 4.78 |
| `sdk_extractor_spec_tests` | 60 | legacy：`extractor`（58 check） | 0.07 | 0.02 | 0.06 |
| `sdk_unit_tests` | 180 | doctest 582 | 70.37 | 57.31 | 81.41 |
| `sdk_badinput_rejection_tests` | 60 | doctest 30 | 23.35 | 8.29 | 25.66 |
| `sdk_badinput_frames_tests` | 60 | doctest 9 | 28.01 | 7.82 | 28.27 |
| `sdk_badinput_duration_tests` | 60 | doctest 8 | 16.12 | 5.14 | 15.52 |
| `sdk_badinput_tags_tests` | 60 | doctest 8 | 14.26 | 6.18 | 26.65 |
| `sdk_streaming_tests` | 180 | doctest 24 | 20.28 | 16.59 | 59.32 |
| `sdk_interaction_tests` | 180 | doctest 34 | 20.14 | 19.83 | 23.17 |
| `sdk_app_ui_tests` | 120 | Qt 112 slots | 7.46 | 5.24 | 9.08 |
| **合计（日志 Total）** | – | 695 + 112 + legacy | **70.53** | **132.37** | **81.82** |

口径说明：Windows CI 的 `sdk_unit_tests` 计入的 582 = 695 − 55（BadInput 四段）− 24（StreamingBudget）− 34（两个交互套件）；用例数已用 `UnitTests.exe --list-test-cases -ts=<suite>` 逐一核对（582/24/34/30/9/8/8）。三组计时不是同机同负载：Linux 串行 132 s 与 Windows `-j4` 70.5 s 的差主要是并行度；本机 `-j4` 的 `sdk_streaming_tests` 59.32 s 明显高于 CI 的 20.28 s（同一 24 例、同一二进制接口），本轮未定位原因，只记录差异（本机同时段有其他负载；`-j4` 下它与 81 s 的 `sdk_unit_tests` 重叠）。`sdk_streaming_tests` 在本机是除 `sdk_unit_tests` 外最长的目标，但 CI 上 BadInput `frames` 段（28.01 s）比它长。

### 4.3 BadInput 四段拆分事实

- 用例数按套件：`BadInput Rejection` 30、`BadInput Frames` 9、`BadInput Duration` 8、`BadInput Tags` 8（合计 55）。
- 拆分依据（`test_bad_input.cpp:915-922` 注释原文要点）：55 条用例曾共 94 s，是串行 ctest 里最大的一块；按 `-d` 实测耗时切成四段（当时单段约 24/27/15/28 s），套件名即分段含义：
  - `Rejection`：错误上报、批量拒绝、头部与工厂校验、各种截断（923–1788，866 行）
  - `Frames`：坏帧「跳过继续」与不可解包上限（1790–1987，198 行）
  - `Duration`：坏帧不可检的静音、时长与规格声明的真伪（1989–2224，236 行）
  - `Tags`：标签定位 clamp 与容器字段不外泄（2226–2542，317 行）
- 切分只影响 ctest 调度：`sdk/test/CMakeLists.txt:225-263` 为四段各注册一个目标（`-ts=<suite>`，`TIMEOUT 60`），`sdk_unit_tests` 用 `-tse=...` 排除它们。CMake 注释同时记载：2026-11-07 的旧「单段 24/27/15/28 s、关键路径 95 s」记录已作废；2026-11-29 复测 5 轮 `-j4` 最坏值 duration 17.14 / frames 28.65 / tags 25.38 / rejection 28.88 s，`TIMEOUT 60` 取 28.88×2=57.76 向上取整；曾有一次 rejection 段 >120 s 超时未复现，登记为观察项。本轮实测（§4.1/§4.2）落在这些量级内。

### 4.4 `-j4` 并行稳定性相关事实（记录）

- `sdk/test/CMakeLists.txt:77-78,222-224`（#567 注记）：7 个 legacy 目标 TIMEOUT 1500→60，理由为 CI run `49438634485` 实测最慢 `sdk_media_smoke` 3.85 s、`sdk_player_tests` 2.13 s；60 s ≈ 15.6× 余量。
- `.github/workflows/sdk-windows.yml:168-176` 注释：`-j4` 可用前提是每个测试进程只写自己的文件（`./log/unittest_<秒>` 撞名 EIO，10 次里 1 次假红，已由 `TestProcess.hpp` 的 pid 化修复）；实测串行 197.58 s → `-j4` 58~76 s；`-j4` 连跑 10 轮、`-j8` 超订连跑 5 轮 0 假红。
- `AppUiTests` 的并行前提（`AppUiTests.cpp:13-15`）：日志目录与 QSettings 路径全部 pid 化；`app/CMakeLists.txt:113-127` 记录 `QT_QPA_PLATFORM=offscreen` + `SDL_AUDIODRIVER=dummy`，TIMEOUT 120（`audit_invariants.py` 钉 15 个目标名、TIMEOUT 分组与 9 个 `SB_MEDIA_DIR` 注入目标）。
- 本轮本机 `-j4` 单轮 15/15 通过（§4.2）；未做多轮复测。

### 4.5 最慢用例线索（记录）

- 分用例墙钟未在本次实跑中采集（ctest 只报目标级耗时）；可引的记录：`sdk/test/CMakeLists.txt:210-213` 记 2026-11-06 全量 184 s（`StreamingBudget` 59 s / 24 例，其余套件合计 30 s / 413 例，`MusicPlayer Interactive Paths` 2 s）；`test_bad_input.cpp:915` 记 55 例 94 s（拆分前）；`test_player_integration.cpp` 注释记 `MusicPlayer Interactive Paths` 涉及真实播放推进（`sleep_for` 24 处，含 `position advances during real playback` 84 行、`seek to middle moves position forward` 77 行等）。本轮实测目标级分布（`sdk_streaming_tests` 20–59 s、`sdk_badinput_frames_tests` 7.8–28 s、`sdk_player_tests` 2–2.8 s）与这些记录同量级。

---

## 5. 断言质量与覆盖耦合

### 5.1 断言宏分布（实测，去注释/字符串）

| 宏族 | 计数 | 说明 |
|---|---:|---|
| doctest `REQUIRE` | 1,536 | 致命 |
| `REQUIRE_FALSE` | 26 | |
| `REQUIRE_MESSAGE` | 154 | 带消息致命 |
| `REQUIRE_THROWS` | 1 | |
| `CHECK` | 1,367 | 非致命 |
| `CHECK_FALSE` | 21 | |
| `CHECK_MESSAGE` | 336 | |
| `CHECK_NOTHROW` | 1 | |
| **doctest 断言合计** | **3,442** | 32 个 `test_*.cpp`；`MESSAGE` 30、`INFO` 13、`FAIL_CHECK` 1（`SkipGuard.hpp`，不在 unit 统计内）等辅助不计 |
| Qt `QVERIFY` | 329 | `AppUiTests.cpp` |
| Qt `QVERIFY2` | 62 | |
| Qt `QCOMPARE` | 492 | |
| **Qt 断言合计** | **883** | 3 个宏 |
| 旧框架 `check(...)` | 143（TestSdkSuite 调用点）+ 25（LiveSmoke 调用点）= 168 | 不含 2 处定义行 |

- doctest 断言密度：3,442 / 695 例 ≈ 4.95 处/例；每文件最多 `test_bad_input.cpp` 372、`test_decode.cpp` 272、`test_player_integration.cpp` 270、`test_http_source.cpp` 265；每文件最少 `test_packet_supply.cpp` 9（1 例）、`test_media_coverage.cpp` 12（2 例）、`test_stream_decoder_contract.cpp` 22（4 例）。
- 本机 `#568` 注记记「3292 处断言宏」（2026-12-16）；本轮 3,442 的规则是上表 8 个宏的正则计数（去注释与字符串），差额主要来自 2026-12-17/18 的测试改动与 #609 删除（`test_cosmos.cpp` 删 8 例、约 10 处断言），未逐条对账。

### 5.2 弱断言 / 无断言比例

- 无断言 `TEST_CASE`：7 / 695 = **1.01%**（清单见 §3.2）。
- 恒真断言：`CHECK(true)` 11 + `REQUIRE(true)` 1 = **12 处**，占 doctest 断言 0.35%。
- 旧框架 `extractor_iso`：2 个函数 / 0 条 `check()`，仅以退出码呈现（§3.2）。
- 其余断言形态抽检：`test_bad_input.cpp` 的 372 条中 195 条 `REQUIRE`、175 条 `CHECK`；`test_error.cpp` 132 条全为 `CHECK`（无 `REQUIRE`）；`test_player_integration.cpp` 的 270 条中 `CHECK_MESSAGE` 146、`REQUIRE_MESSAGE` 40（以非致命带消息为主，符合其「多步状态机持续收集」的写法）；`test_random_bag.cpp` 106 条中 `REQUIRE_MESSAGE` 25 + `CHECK_MESSAGE` 37。
- `AppUiTests.cpp`：883 条 Qt 断言 / 112 slot ≈ 7.9 处/slot；无 `QSKIP`/`QEXPECT_FAIL`。

### 5.3 对生产私有头 / 内部成员 / `ForTest` 钩子的耦合（实测）

- **包含面**：所有 32 个 `test_*.cpp` 均包含至少 1 个 SDK 内部头（非 `<soundbridge/...>` 公共头）。单文件包含内部头数最多：`test_bad_input.cpp` 9 个（`AudioCommon.hpp`、`AudioRingBuffer.h`、`AudioStreamDecoder.h`、`ErrorCode.hpp`、`ExtractorFactory.h`、`ExtractorHelper.hpp`、`FileSource.h`、`MusicPlayList.h`、`MusicPlayer.h`）、`test_decode.cpp` 7 个、`test_extractor.cpp` 8 个、`test_http_source.cpp` 7 个（含 `HttpSource.h`、`UrlSource.h`、`AbortInterrupt.hpp`）、`test_stream_decoder.cpp` 8 个。被测试直接包含的内部头去重后约 30 个（`sdk/` 下同名头：`AudioBuffer.h`、`AudioRingBuffer.h`、`AudioResample.h`、`AudioCommon.hpp`、`PcmGain.hpp`、`AudioDecode.h`、`AudioDecodeProcess.h`、`FLACDecode.h`、`VorbisDecode.h`、`AudioStreamDecoder.h`、`AudioDevice.h`、`IAudioDevice.h`、`AbortInterrupt.hpp`、`DataSource.hpp`、`ExtractorFactory.h`、`ExtractorHelper.hpp`、`FileSearch.h`、`FileSource.h`、`HttpSource.h`、`UrlSource.h`、`Utf8Path.h`、`LogWrapper.h`、`ErrorUtils.h`、`ErrorCode.hpp`、`MusicPlayList.h`、`MusicPlayer.h`、`cosmos/{Lazy,Optional,Timer,WorkQueue,type_name}.hpp` 等）。
- `AppUiTests.cpp` 包含 app 内部头 6 个：`mainwindow.h`、`listrow.h`、`lyrics.h`、`lyricsview.h`、`runtimeshape.h`、`ExtractorFactory.h`；`FakeCommandPort.hpp` 包含 `playerport.h`。测试直接构造 `MainWindow`、访问 `listrow::RowVisual`、用 `kPlayingRole = Qt::UserRole + 1` 复制 `mainwindow.cpp` 匿名命名空间常量（`AppUiTests.cpp:62-64`）、复制 `kAnchors`（`:75`，被 `audit_invariants.py:172` 钉住存在）、以及 `renderPlayerViewState` 注入。
- **`ForTest` 标识符**：测试代码内 **101 处**、7 个 unit 文件：

| 文件 | 次数 | 具体符号（次数） |
|---|---:|---|
| `test_random_bag.cpp` | 30 | `randomBagForTest` 17、`randomBagBuiltForTest` 9、`setShuffleForTest` 2、`trackUidForTest` 2 |
| `test_playlist.cpp` | 29 | `trackUidForTest` 13、`makeMusicPlayListForTest` 10、`resetHandleStatsForTest` 3、`retiredTaskForTest` 2、`trackRefForTest` 1 |
| `test_player_integration.cpp` | 20 | `queuedBytesForTest` 6、`metricsForTest` 6、`setAudioDeviceForTest` 5、`setReadDelayForTest` 2、`retiredTaskExpiredForTest` 1 |
| `test_switch_pending.cpp` | 8 | `trackUidForTest` 6、`setOpenDelayForTest` 2 |
| `test_scan_thread.cpp` | 6 | `setProbeDelayForTest` 2、`resetHandleStatsForTest` 2、`trackRefForTest` 1、`setAudioDeviceForTest` 1 |
| `test_bad_input.cpp` | 3 | `trackUidForTest` 3 |
| `test_stream_decoder_contract.cpp` | 3 | `pendingSeekMsForTest` 2、`setPendingSeekForTest` 1 |
| `test_playback_lifecycle.cpp` | 2 | `retiredTaskForTest` 2 |

  生产侧声明这些缝隙的头 4 个：`sdk/extractor/FileSource.h:40-56`（`resetHandleStatsForTest`、`setReadDelayForTest`、`setOpenDelayForTest`、`setProbeDelayForTest`）、`sdk/audio/decode/AudioStreamDecoder.h:100-101`（`setPendingSeekForTest`、`pendingSeekMsForTest`）、`sdk/MusicPlayList.h:275-306`（`retiredTaskForTest`、`trackUidForTest`、`trackRefForTest`、`setShuffleForTest`、`randomBagBuiltForTest`、`randomBagForTest`；另有 `makeMusicPlayListForTest` 仅出现在测试侧/生产 `MusicPlayList.h` 未见同名声明，属测试本地 helper 名）、`sdk/MusicPlayer.h:104-112`（`queuedBytesForTest`、`metricsForTest`、`retiredTaskExpiredForTest`、`setAudioDeviceForTest`）。另有 `MusicPlayList.h` 的 `m_shuffleForTest` 成员（`:460`）。
- 生产侧注释自标 ADR：`MusicPlayer.h:107`（ADR 0011）；`FileSource.h:49-56`、`AudioStreamDecoder.h` 等注明「默认 0、只在测试设、测完必须归零」；测试侧用 RAII guard（`ScopedReadDelay`、`ScopedProbeDelay`、`ScopedOpenDelay`）归零。`docs/adr/0011-device-double-and-injection-surface.md` 为注入面记录。

### 5.4 覆盖率记录与本轮观测

- **本提交 Linux CI 实测**（`gh run view 50201916979`，coverage job，`lcov` 输出摘录）：`lines......: 80.2% (7332 of 9142 lines)`、`functions..: 87.1% (718 of 824 functions)`、`branches...: no data found`、`Lines coverage : 80.2%`。
- 仓库既有记录：`doc/test-integrity-spec.md:306`（#573 注记，2026-12-16）「现值 80.1%（7310 / 9129 行，46 CU，run `49816608988`）；近 21 个成功 run 区间 79.655%–80.107%」；`sdk/test/AGENTS.md` 的 33.17% 是 2026-04-08 首测值（自标勿作基线）；门禁阈值 33%（`scripts/coverage/run_linux.sh:17` 与 `sdk/test/CMakeLists.txt:327` 两处真源，`audit_invariants.py` 只比对两源相等）。
- 测试侧盲区线索（只列事实，不裁决）：覆盖率白名单 `sdk/**.cpp` 排除 `sdk/test/` 与 `sdk/3rdparty/`，口径为行覆盖、无分支数据（`branches no data found`）；`sdk/test/unit/AGENTS.md` 自列「`test_decode.cpp` 和 `test_extractor.cpp` 是最接近集成边界的 doctest 组」；`test_media_coverage.cpp` 仅 2 例但承担 `kMediaCases`（14 格式行）覆盖矩阵真源（`audit_invariants.py:39,267`）；`test_extractor_isolated.cpp` 的 20 例覆盖 WAVE_FORMAT_EXTENSIBLE / float / 64-bit 等分支。仓库内未见按文件的行覆盖明细快照（本轮未重新生成 `build/coverage` 报告）。

---

## 6. 改动风险与守卫可行性观察

### 6.1 牵动面（实测）

- **测试侧包含/使用面最大的夹具**：`RealMediaFixture.hpp` 15 TU 包含（标识符 184 次 / 15 文件）；`TempMediaDir.hpp` 12 TU（128 次 / 15 文件）；`SyntheticWav.hpp` 9 TU + 1（`makeToneWavBytes` 69 次 / 9 文件）；`SkipGuard.hpp` 8 TU（214 调用点）；`PlayerMocks.hpp` 5 TU（`MockMusicPlayerListener` 63 次 / 6 文件）；`TestProcess.{hpp,cpp}` 5 TU；`SyntheticWavFixture.hpp` 4 TU；`HttpMocks.hpp` 3 TU（`MockHttpServer` 94 次 / 4 文件、`fixtureBytes` 52 次 / 4 文件）；`AudioDeviceDouble.hpp` 1 TU（`test_player_integration.cpp` 5 处）。
- **测试文件在受控非测试文件里的被引用面**（`git grep -lF <名>` 排除 `sdk/test`、`app/tests`、`docs/research`）：`test_player_integration.cpp` 8 文件 / 38 处（含 `doc/test-integrity-spec.md`、`doc/buffering-switching-spec.md` 等）；`TestSdkSuite.cpp` 11 文件 / 17 处；`test_decode.cpp` 5 / 11；`test_playlist.cpp` 5 / 6；`test_media_coverage.cpp` 4 / 5（`scripts/audit_invariants.py` 钉 `kMediaCases`）；`test_stream_decoder.cpp` 4 / 8；`test_bad_input.cpp` 2 / 5；`test_streaming_budget.cpp` 3 / 4；`test_extractor_isolated.cpp` 3 / 7；`test_http_source.cpp`、`test_live_source.cpp`、`test_packet_factory.cpp`、`UnitTestsMain.cpp`、`LiveSmoke.cpp` 各 0–1 文件。`AppUiTests.cpp`：按字面 `AppUiTests.cpp` 排除 `docs/research` 与 `app/tests` 后 15 处 / 3 文件（`app/CMakeLists.txt` 1、`doc/app-ui-spec.md` 12、`scripts/audit_invariants.py` 2）；按 `AppUiTests` 再加 3 个 ADR（`docs/adr/0011` 1、`0017` 3、`0024` 1）为 6 文件 / 38 处；另 5 个 `docs/research/` 快照 11 处、`AppUiTests.cpp` 自身 120 处。
- **脚本/守卫对测试结构的钉死点**（`scripts/audit_invariants.py`，`wc -l` 768 行）：`APP_TESTS = app/tests/AppUiTests.cpp`（`:34`）与 `audit_anchors()` 在 `AppUiTests.cpp` 中找 `kAnchors` 初始化列表（`:168-178`）；`MATRIX = sdk/test/unit/test_media_coverage.cpp`（`:39`）与 `kMediaCases`（`:267`）；`audit_ctest()` 只读 `ctest -N` 的 `Total Tests`；`audit_ctest_properties()`（`:385-465`）用 `ctest --show-only=json-v1` 钉 15 个目标名、三档 TIMEOUT（7×60 / 4×60 / 3×180 / app_ui 120）、9 个 `SB_MEDIA_DIR` 注入目标、`sdk_app_ui_tests` 的 `QT_QPA_PLATFORM=offscreen` + `SDL_AUDIODRIVER=dummy`；`audit_coverage_gate()` 只比对两处真源（`:303`）。`audit_invariants.py --ctest` 已在 `sdk-windows.yml:163` 与 `sdk-coverage.yml:95` 作为门禁步；`invariants.yml` 跑不带 `--ctest` 的文档/静态审计。
- **`ForTest` 缝隙集中点**：`MusicPlayList.h`（6 个）+ `MusicPlayer.h`（4 个）牵动 `test_random_bag`/`test_playlist`/`test_switch_pending`/`test_scan_thread`/`test_player_integration`/`test_bad_input`/`test_playback_lifecycle` 7 个文件；`FileSource.h` 的 4 个开关牵动 3 个文件（`test_playlist`、`test_scan_thread`、`test_player_integration`）；`AudioStreamDecoder.h` 的 2 个只牵动 `test_stream_decoder_contract`。`MusicPlayList::*ForTest` 与 `MusicPlayer::*ForTest` 是测试侧最宽的耦合面。

### 6.2 纯搬运 / 抽 helper 的边界观察（仅事实）

- **已有成功先例**（文件注释自述）：`SkipGuard.hpp` 由 #351 从 `test_player_integration` 的局部实现提为公共头（`SkipGuard.hpp:7-16`、`test_player_integration.cpp:79`）；`SyntheticWavFixture.hpp`（#360 批 2）把 `RealMediaFixture` 同接口替身提为公共头（`SyntheticWavFixture.hpp:11-28`）；`SyntheticWav.hpp`/`SyntheticAiff.hpp`（#518/#520 批）为公共合成素材头；`TempMediaDir` 已被 12 TU 复用；`TestProcess` 由并行隔离需求抽出（`TestProcess.hpp:5-14`）。
- **仍为本地副本的块**：28 个轮询 helper（§2.2）、`makePlayList`×4、`makeDevSpec`×3、`loadPlayList`×3、`rewriteBytes`/`writeBytes`×3、`drainBytes`×2（95.8%）、`TempFileSet`（56 行）vs `TempMediaDir`（81 行）、`makeFloatWavBytes`（53 行）vs `SyntheticWav.hpp`、4 份日志初始化。它们都在各自 `.cpp` 的匿名命名空间内，签名/返回类型相近（`bool (…, int timeoutMs)`、`std::vector<char>` 等），依赖仅标准库 + 少量 SDK 头（如 `TempMediaDir` 仅依赖 `<cstdio>/<cstdlib>/<fstream>` 与 `_getpid/getpid`）。`TestSdkSuite.cpp` 与 `AppUiTests.cpp` 各自带了独立的 check/窗口夹具，不共享 unit 夹具（`TestSdkSuite` 只包含 `RealMediaFixture`、`TestProcess`）。
- **边界事实**：`HttpMocks.hpp` 871 行中 `handle` 单函数 332 行、`MockHttpServer` 类含 20 余个失败/挂起窗口状态成员（`m_failPlaylistFromSeq`… 847–853），其调用面只有 2 个测试 TU（`test_http_source` 72 处、`test_live_source` 12 处）+ `LiveSmoke.cpp`（5 处）；`PlayerMocks.hpp` 345 行被 5 TU 包含；`AppUiTests.cpp` 4,534 行单 TU、无其他测试文件可引用其匿名命名空间 helper（`sameRowVisual`、`waitForLogText`、`StyleSheetScope`、`TempDirGuard` 等 25 个本地 helper），跨文件搬运会同时动 `kAnchors`（被 `audit_invariants.py:172` 钉住存在性）与 `main()` 的 pid 化初始化。
- 未知/未验证：若抽取共享轮询 helper，需处理各副本不同的参数（`timeoutMs` 默认值 3000/5000/15000、`stepMs` 20/50/100、谓词类型 lambda/`std::function`/`std::atomic` 读取）——本次只列出签名差异事实，未评估改动成本。

### 6.3 机械守卫候选与成本观察（只观察，不裁决）

| 观察对象（现状） | 可机械读取的事实 | 现成基础设施 / 成本线索 |
|---|---|---|
| 15 个 ctest 目标名、TIMEOUT 三档、9 个 `SB_MEDIA_DIR` 注入、`sdk_app_ui_tests` 环境 | 已被 `audit_invariants.py --ctest` 在 CI 钉住（§6.1） | 既有门禁，零新增 |
| `kAnchors`（`AppUiTests.cpp:75`）、`kMediaCases`（`test_media_coverage.cpp:36`） | `audit_invariants.py` 已只读检查存在/解析 | 既有审计 |
| doctest 用例数 695、`TEST_SUITE` 94、`SUBCASE` 0、`QSKIP`/`DOCTEST_SKIP` 0 | 可由源码正则或 `UnitTests --list-test-cases` 直接得 | 当前无守卫记录（`sdk/test/AGENTS.md` 的 702 已漂移；`test-integrity-spec.md:389` 明言「计数不作门禁、不设审计项」） |
| `skipCase` 调用点 214（8 文件） | 源码正则可得；`SkipGuard` 的 `CI` 严格模式已使运行期跳过即红 | 调用点计数无守卫 |
| 无断言 `TEST_CASE` 7 个；`CHECK(true)`/`REQUIRE(true)` 12 处 | 对 `TEST_CASE` 体做宏计数即可得 | 无守卫；`AppUiTests.cpp:1-4` 自述「计数不复制」与 `:299/:372` 区段计数失配属静态注释问题 |
| 7 处 `文件:行` 注释中 6 处已漂移 | 正则抽取 + 对照文件行数可机械检查，但行号语义对齐需人工 | 无守卫 |
| 重复 helper（28 轮询、4 `makePlayList`、3 `makeDevSpec`…） | 函数名/相似度可机械统计 | 无守卫；`coverage` 白名单排除 `sdk/test/`，覆盖率不反映测试侧重复 |
| `ForTest` 101 处 / 7 文件 / 14 个生产成员 | `git grep -o '\w*ForTest'` 可得 | `audit_invariants.py` 现有 `audit_abi()` 等不统计此面（本轮未逐行核实其全部子项） |

---

## 7. 口径与局限

1. **时点**：全部源码计数针对 `cf3507ddc`。本机 `ctest` 与 `UnitTests.exe --list-test-cases` 使用 `build/` 内 2026-12-18 09:12 构建的产物（提交时间 09:32）；若期间有非测试源码改动，只影响耗时，不影响用例/行数计数（行数与源码脚本直接读 `cf3507ddc` 工作树）。
2. **函数/长体解析**：`b_struct.py` 是简化 C++ 词法（去注释/字符串/字符字面量后按花括号配对）；把 `TEST_CASE`/`TEST_SUITE`/`SUBCASE` 宏体单独归为 case/suite，不计入「函数」；lambda 体并入宿主函数；宏展开/预处理条件（如 `#ifdef _WIN32`）未做求值，两个平台分支都会计入。函数起止行对匿名命名空间/含初始化列表的构造已有少量已知偏差（例如 `makeWavBytes` 重载在头文件内的行段），凡表中引用的具体行号均经人工复读校对；不入表的仅用于聚合阈值计数。`FakeCommandPort.hpp`、`SkipGuard.hpp` 等头文件内的 inline 辅助也按函数计入（450 含头文件中的 inline/类方法）。
3. **断言计数**：对去注释与字符串后的代码做宏名正则（`k_table.py`）；`CHECK_MESSAGE`/`REQUIRE_MESSAGE` 单列，不计入 `CHECK`/`REQUIRE`；`FAIL`/`MESSAGE`/`INFO` 不计。旧框架 `check(` 为函数而非宏，单独统计。`AppUiTests` 的 883 只统计 `QVERIFY`/`QVERIFY2`/`QCOMPARE`（无 `QTRY_*`、`QFAIL`、`QEXPECT_FAIL`、`QWARN`）。
4. **重复度量**：相似度为去缩进行序列的 `difflib.SequenceMatcher.ratio()`，只比较同名 helper 的成对实例；不是语义等价证明。
5. **耗时**：CI 数据来自同提交的 GitHub Actions run（`50201916922` sdk-windows、`50201916979` sdk-coverage）；本机 `ctest -j4` 只跑 1 轮，且与开发机其他负载共存，`sdk_streaming_tests` 本机 59.32 s 与 CI 20.28 s 的差异原因未验证。未采集分用例耗时。
6. **未覆盖**：未重新生成 lcov/覆盖率 HTML（仅引用 CI 输出与既有注记）；未对 `ForTest` 的生产实现体做行为审查；未检查 `sdk/test/thirdparty/doctest`；未把 `docs/research/` 既有 28 份快照纳入计数。

---

## 附：复现命令索引

以下命令均在仓库根目录（Windows Git Bash）执行；脚本位于 `.workbuddy/tmp/techdebt2-research/`（gitignore，未随本快照提交）；`gh` 需 `HTTP_PROXY= HTTPS_PROXY=` 前缀。

| 编号 | 目的 | 命令（输出摘录或结论） |
|---|---|---|
| A1 | 文件清单与行数 | `PYTHONUTF8=1 python .workbuddy/tmp/techdebt2-research/a_list.py` → `TOTAL 29126 FILES 48`；目录聚合见 §1.1 |
| A2 | 逐文件函数/长体/用例/断言 | `PYTHONUTF8=1 python .workbuddy/tmp/techdebt2-research/k_table.py`（行 `path \| lines \| funcs \| >120 \| lam \| cases \| doctest_assert \| qt_assert \| check_call`，尾行 `TOTAL {'lines': 29126, 'funcs': 450, 'long': 4, 'lam': 0, 'cases': 695, 'da': 3442, 'qa': 883, 'chk': 169}`） |
| A3 | >120 行长函数/用例 | `PYTHONUTF8=1 python .workbuddy/tmp/techdebt2-research/c_long.py` → 4 条（§1.3） |
| A4 | 套件分布/用例归属 | `PYTHONUTF8=1 python .workbuddy/tmp/techdebt2-research/h_suites.py`；`grep -c 'TEST_CASE(' sdk/test/unit/*.cpp` 交叉核对 |
| A5 | 运行时用例数 | `cd sdk/test && PATH="/d/workspace/SoundBridge/sdk/3rdparty/dist/windows_x86_64_gcc_debug/bin:$PATH" ../../build/sdk/test/UnitTests.exe --list-test-cases \| tail -3` → `… passing the current filters: 695` / `skipped=0`；分组例数：`--list-test-cases "-ts=StreamingBudget"`=24、`"-ts=Music Player Interactive Paths,PublicPlayer Interactive Paths"`=34、`"-ts=BadInput Rejection"`=30 / `Frames`=9 / `Duration`=8 / `Tags`=8、`-tse=…`=582 |
| A6 | 宏与断言计数 | `PYTHONUTF8=1 python .workbuddy/tmp/techdebt2-research/d_counts.py`（§5.1 全表） |
| A7 | 重复 helper / 轮询 / 字面量 / 无断言用例 | `PYTHONUTF8=1 python .workbuddy/tmp/techdebt2-research/g_rep.py`（同名函数、89 处 sleep、字面量 Top、零断言表）；`…/j_misc.py`（相似度、阈值分布、恒真断言）；`…/m_poll.py`（28 个 wait/poll/drain 定义） |
| A8 | 夹具/含面/ForTest | `PYTHONUTF8=1 python .workbuddy/tmp/techdebt2-research/e_refs.py`（注意其 `#include` 匹配跑在被去字符串的代码上，include 清单以 `i_inc.py` 为准）；`…/i_inc.py`（15 个 include fixtures/mocks 的文件、标识符计数、ForTest 逐符号、内部头包含）；`…/l_http.py`（`MockHttpServer` 方法外部引用） |
| A9 | TestSdkSuite 逐函数 check | `PYTHONUTF8=1 python .workbuddy/tmp/techdebt2-research/f_suite.py sdk/test/TestSdkSuite.cpp`、`… sdk/test/LiveSmoke.cpp` |
| A10 | 跳过 / 注释掉代码 / 文件:行 注释 | `grep -rn 'skipCase(' sdk/test/unit \| wc -l`；`grep -rnE '^\s*//\s*(REQUIRE\|CHECK\|TEST_CASE\|QVERIFY\|QCOMPARE)' sdk/test app/tests --include='*.cpp' --include='*.hpp' \| grep -v thirdparty`；`grep -rnE '\.(cpp\|hpp\|h\|py\|md\|sh\|txt\|ps1):[0-9]+' sdk/test app/tests --include='*.cpp' --include='*.hpp' \| grep -v thirdparty`（7 处，逐条见 §3.5） |
| A11 | 素材引用 | `git grep -n '6-48000_fltp_2' -- . ':(exclude)sdk/3rdparty'`（空）；`git grep -n '6-48000_fltp_1\|1-44100_s16le_2' -- . ':(exclude)sdk/3rdparty'`；`grep -n 'music.wav' scripts/run_sdk_tests.ps1 sdk/test/TestSdkSuite.cpp` |
| A12 | CI 耗时与覆盖率 | `HTTP_PROXY= HTTPS_PROXY= gh run view 50201916922 --log > ci.log` → `grep -nE 'Passed\|Total Test time' ci.log`（Windows `-j4` 70.53 s）；`HTTP_PROXY= HTTPS_PROXY= gh run view 50201916979 --log > cov.log` → `Total Test time (real) = 132.37 sec`、`lines......: 80.2% (7332 of 9142 lines)`、`functions..: 87.1% (718 of 824 functions)` |
| A13 | 本机计时 | `ctest --test-dir build -j4 --output-on-failure` → 15/15 passed，`Total Test time (real) = 81.82 sec`（日志：`.workbuddy/tmp/techdebt2-research/ctest_j4.log`） |
| A14 | 目标/属性与审计面 | `ctest --test-dir build -N` → `Total Tests: 15`；`grep -n '^def \|^APP_TESTS\|^MATRIX\|^CTEST' scripts/audit_invariants.py`；`grep -n 'ctest' .github/workflows/*.yml scripts/coverage/run_linux.sh` |
| A15 | 外部引用面 | 对每个测试/夹具名：`git grep -oF <名> -- . ':(exclude)sdk/test' ':(exclude)app/tests' ':(exclude)sdk/3rdparty' ':(exclude)docs/research' \| wc -l` 与 `git grep -lF <名> -- …`（§6.1 数字） |
| A16 | #609 删除量（用例数差额对照） | `git show --stat 6029121ab -- sdk/test`；`git show 6029121ab -- sdk/test/unit/test_cosmos.cpp \| grep '^-' \| grep -c 'TEST_CASE'` → 8 |
