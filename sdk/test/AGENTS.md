# SDK TEST KNOWLEDGE BASE

## OVERVIEW
`sdk/test/` 同时承载两套测试入口：遗留 `TestSdkSuite` 回归/媒体冒烟，以及 doctest `UnitTests` 单元测试。

> 2026-12-16 #568 注记：`TestSdkSuite` 双轨**已裁维持**（不迁移、不删除）；两套计数体系分开报、**只说明规模不作门禁**——doctest 702 例 / 32 文件 / 3292 处断言宏（2026-12-16 时点），legacy 9 个 `test_*` 定义（8 入口 + 助手 `test_extractor_single`）/ 8 个 group（7 个 ctest + 手动 `all`）/ `check()` 调用点 143（`grep -c "check("` = 144 含定义行）；ctest 目标仍 15（ADR 0017）。规则见 `doc/test-integrity-spec.md` §8.3 与 §11 第 8 条的 #568 注记。

## STRUCTURE
```text
sdk/test/
├── CMakeLists.txt            # 所有 CTest 名称都在这里注册
├── TestSdkSuite.cpp          # 自定义 check(...) 框架
├── unit/*.cpp                # doctest 主力测试；看 unit/AGENTS.md
├── fixtures/                 # 真实媒体 / 并行隔离工具
│   ├── RealMediaFixture.hpp  # 真实媒体路径获取（推荐使用）
│   └── TestProcess.hpp       # processId() / prepareLogDir()：并行测试的路径隔离 + 日志回收
│       TestProcess.cpp       # 回收实现（windows.h 隔离在这里，不污染头文件）
├── mocks/                    # 音频 mock
└── thirdparty/doctest/       # 本地 doctest 头文件；不要手改
```

## AGENTS HIERARCHY
- `unit/AGENTS.md`：doctest 入口、模块套件分布、异步/时序测试习惯。

## WHERE TO LOOK
| 任务 | 位置 | 备注 |
|------|------|------|
| 增删测试分组 | `CMakeLists.txt` | `sdk_core_tests` 等名字都在这里 |
| 回归/冒烟入口 | `TestSdkSuite.cpp` | 输出 `[PASS]/[FAIL]`，支持 `core\|decode\|media...` |
| Extractor 单测 | `unit/test_extractor.cpp` | DataSource / FileSource / 真实媒体路径 |
| Audio/Device 单测 | `unit/test_audio*.cpp`, `unit/test_decode.cpp` | doctest 风格 |
| Playlist 单测 | `unit/test_playlist.cpp` | 播放列表行为 |

## REAL MEDIA FIXTURE
**真实容器素材用 `RealMediaFixture`；合成素材（PCM/WAV）用 `TempMediaDir` / `SyntheticWav`（路径仍走 fixture/临时目录，禁止硬编码相对路径）**

```cpp
#include "fixtures/RealMediaFixture.hpp"
#include "fixtures/SkipGuard.hpp"

// 正确：真实容器路径仍用 fixture.mediaPath
RealMediaFixture fixture;
std::string mediaPath = fixture.mediaPath("music.wav");
std::string mediaDir = fixture.mediaDir();

// 素材缺失走 skipCase 反向守卫（本地计入 skipped，CI strict 下判红）
if (!fixture.exists("music.wav")) {
    skipCase("media missing: music.wav");
    return;
}
```

## CONVENTIONS
- 旧框架断言只能用 `check(condition, message)`；新增到 `TestSdkSuite.cpp` 的测试要保持这种输出格式。
- 新单元测试优先放 `unit/*.cpp` 并使用 doctest；只有需要复用旧入口参数、真实媒体冒烟或分组兼容时再放 `TestSdkSuite.cpp`。
- 真实媒体路径由 `SB_MEDIA_DIR` / `SB_MEDIA_FILTER` / `SB_MEDIA_LIMIT` 控制；不要把机器本地绝对路径写死在测试里。
- Windows 运行测试依赖 `SOUNDBRIDGE_QT_TEST_BIN_DIR`；改测试启动方式时别破坏这条注入链。

## CODE COVERAGE (Linux only, 2026-04-08 首测快照)
当前整体 SDK 覆盖率：**33.17%**（2026-04-08 首测值，勿作基线；现值见 CI 的 `Lines coverage` 行）

| Category | Coverage |
|----------|----------|
| Audio Decode | 40.63% |
| Audio Device | 43.56% |
| Audio Resample | 44.70% |
| Extractor Core | 46.05% |
| Extractors | 27.25% |
| Log | 55.63% |
| SDK Core | 31.98% |
| Utils | 45.95% |

生成覆盖率报告：
```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug \
  -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain/toolchain.linux_x86_64_gcc.cmake \
  -DENABLE_COVERAGE=ON -G "Unix Makefiles"

cmake --build build --target coverage

# HTML 报告：build/coverage/html/index.html
# Summary：build/coverage/summary.txt
```

## ANTI-PATTERNS
- 不要手改 `thirdparty/doctest/doctest.h`。
- 不要把覆盖率结果当成 `audio/device` 的唯一真相；SDL 回调线程和覆盖率采样都有盲区。
- 不要只新增测试文件、不补 `CMakeLists.txt`；那样 CTest 根本不会执行。
- 禁止硬编码媒体路径（如 `"../../music"`），必须使用 `RealMediaFixture`。

## LOCAL CHECKS
```bash
cmake --build build --target TestSdkSuite
cmake --build build --target UnitTests
ctest --test-dir build -R sdk_unit_tests --output-on-failure
ctest --test-dir build -R sdk_player_tests --output-on-failure
ctest --test-dir build -R sdk_extractor_spec_tests --output-on-failure
ctest --test-dir build -R sdk_media_smoke --output-on-failure
```

## CTest 分组与并行
`ctest -R sdk_` 共 14 个目标：7 个 `TestSdkSuite` 分组 + 7 个 `UnitTests` 分组
（快集 / 坏输入四段 / 边解边播 / 交互）。`sdk-windows.yml` 用 `ctest -j4` 跑。

**目标数例外（2026-11-22，地图 [#248](https://github.com/wt159/SoundBridge/issues/248) / ADR 0017）**：
14 → 15 一次性显式例外已批准，第 15 个目标 `sdk_app_ui_tests`（app 层 UI 自动化，
`TIMEOUT 120`，offscreen + dummy 音频）注册在 `app/CMakeLists.txt`（`app_core` 之后），
随其执行票落地；此后任何新增目标仍需另开例外，不自动延展。

**并行前提：每个测试进程写出去的路径必须带进程号**（`fixtures/TestProcess.hpp` 的
`sb_test::processId()`）。反例：曾经四个 `UnitTests` 进程共用 `./log/unittest_<秒级时间戳>.log`，
同一秒启动就撞名字，先打开的那个轮转时另一个 `open` 直接 EIO。
`TempFileSet`（`test_bad_input.cpp`）、`TempMediaDir`（`test_player_integration.cpp`）
都已经是 pid 前缀；新增临时目录请照抄。

**代价与回收**（票 [#387](https://github.com/wt159/SoundBridge/issues/387)）：带 pid 的代价是
LogRotate 的 `maxArchiveLogCount` 只管同一个基名，目录只增不减。
`sdk/test/log` 曾积到 10,402 个文件 / 1.9 GB，使 rejection 段多付 36 s 并顶穿
60 s TIMEOUT（假红）。现在两个入口都走 `sb_test::prepareLogDir()`：
建目录 + 回收「写它的进程已退出」的日志，只留最新
`kKeepAbandonedLogFiles`（40）个；本进程与仍在跑的兄弟进程、以及不认识的文件一律不动。
**不要再用裸 `ensureDirectory` 初始化日志目录。**

## NOTES
- `doc/testing_arch_design.md` 是测试设计背景；当前命令与注册名仍以本目录 `CMakeLists.txt` 为准。
- `sdk/test/log/` 是测试运行产物，不是源码目录。

## 2026-12-18 计数实测注记（#618 / 落地 #620）

- 上文 #568 注记的「doctest 702 例 / 32 文件 / 3292 处断言宏」是 2026-12-16 时点；2026-12-18 实测为 **doctest 695 例**（`UnitTests --list-test-cases` 同值，`skipped=0`）/ 32 个 `test_*.cpp`（另有 `UnitTestsMain.cpp`）/ **3,442** 处 doctest 断言宏（#618 补 1 处后 **3,443**）；Qt `AppUiTests` 112 个测试 slot / **883** 处 Qt 断言；`skipCase` 调用点 **214**（8 文件）。差额主要来自 #609 删除 `test_cosmos.cpp` 的 8 例与后续测试增改。既有行保留原样；计数只说明规模，**不作门禁**（#619 决议）。
