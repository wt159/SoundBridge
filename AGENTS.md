# PROJECT KNOWLEDGE BASE

**Generated:** 2026-04-03
**Commit:** aa517ed07
**Branch:** master

## OVERVIEW
SoundBridge 是 C++11 + Qt5 Widgets 的跨平台音乐播放器；核心工作集中在 `sdk/` 的解码、重采样、设备输出、元数据提取，以及 `app/` 的桌面 UI。

## STRUCTURE
```text
./
├── app/                  # Qt Widgets 前端；看 app/AGENTS.md
├── sdk/                  # 核心库：audio / extractor / log / utils / test
│   ├── audio/            # decode / device / resample；看 sdk/audio/AGENTS.md
│   ├── extractor/        # 按格式拆分的提取器族；看 sdk/extractor/AGENTS.md
│   ├── test/             # TestSdkSuite + doctest；看 sdk/test/AGENTS.md
│   ├── cosmos/           # header-only 通用组件
│   └── 3rdparty/         # 供应商代码；默认不改
├── cmake/                # toolchain / portable packaging
├── doc/                  # 设计说明；不是运行真相源
└── music/                # 回归样本媒体
```

## AGENTS HIERARCHY
- `sdk/audio/AGENTS.md`：音频链路、SDL/FFmpeg/swr 约束、模块级回归入口。
- `app/AGENTS.md`：UI 入口、状态流、Qt 约束。
- `sdk/test/AGENTS.md`：测试入口、分组、fixture/冒烟规则。
- `sdk/extractor/AGENTS.md`：提取器工厂、格式子目录、FFmpeg/数据源陷阱。

## WHERE TO LOOK
| 任务 | 位置 | 备注 |
|------|------|------|
| 应用入口 | `app/main.cpp` | QApplication、字体与主窗体启动 |
| 主界面交互 | `app/mainwindow.cpp` | 按钮/列表/错误提示都在这里 |
| UI 与 SDK 桥接 | `app/playercontroller.cpp` | `PlayerCallbacks` → `PlayerViewState` |
| SDK 聚合入口 | `sdk/MusicPlayer.cpp`, `sdk/player_impl.cpp` | 遗留接口 + 新公开 API |
| 音频链路 | `sdk/audio/{decode,resample,device}/` | 解码、重采样、输出分层 |
| 提取器工厂 | `sdk/extractor/ExtractorFactory.cpp` | 扩展名注册 + magic sniff |
| 公共错误/状态 | `sdk/utils/ErrorUtils.h`, `sdk/ErrorCode.hpp` | 内部 `status_t` vs 对外 `ErrorCode` |
| 构建入口 | `CMakeLists.txt`, `sdk/CMakeLists.txt`, `app/CMakeLists.txt` | 根负责 toolchain / package_portable |
| 测试总入口 | `sdk/test/CMakeLists.txt`, `sdk/test/TestSdkSuite.cpp`, `app/CMakeLists.txt` | CTest 分组从这里注册；`sdk_app_ui_tests` 注册在 `app/CMakeLists.txt:124-128` |

## CODE MAP
| 符号/组件 | 位置 | 角色 |
|-----------|------|------|
| `MainWindow` | `app/mainwindow.*` | Qt 视图层；直接连按钮与列表控件 |
| `PlayerController` | `app/playercontroller.*` | 适配 `soundbridge::Player` 与 Qt signal |
| `soundbridge::Player` | `sdk/include/soundbridge/player.h`, `sdk/player_impl.cpp` | 新 API 面向 app |
| `sdk::MusicPlayer` | `sdk/MusicPlayer.*` | 遗留接口；测试仍大量覆盖 |
| `AudioStreamDecoder` | `sdk/audio/decode/AudioStreamDecoder.*` | 解码线程 + 惰性重采样 |
| `AudioDevice` | `sdk/audio/device/AudioDevice.*` | SDL 输出设备 |
| `ExtractorFactory` | `sdk/extractor/ExtractorFactory.*` | 提取器注册、sniff、实例化 |
| `TestSdkSuite` | `sdk/test/TestSdkSuite.cpp` | 自定义回归/媒体冒烟入口 |
| `UnitTests` | `sdk/test/unit/*.cpp` | doctest 单元测试 |

## CONVENTIONS
- 依赖方向固定：`utils → LogWrapper → Audio* → Extractor → sdk → app`；新功能优先放在最低可用层。
- 构建前必须先准备 `sdk/3rdparty/dist/<platform>`；根 `CMakeLists.txt` 会直接 `FATAL_ERROR`。
- 根文档只放跨仓库规则；进入 `app/`、`sdk/test/`、`sdk/extractor/` 时优先读取该子目录 AGENTS。
- 代码风格继续沿用现状：WebKit 风格、4 空格、指针/引用右靠、`#pragma once`、导入顺序“项目 → 系统 → 第三方”。
- 错误处理分两层：内部返回 `sdk_utils::status_t`，对外 API 走 `soundbridge::ErrorCode`/`sdk::ErrorCode`。
- **跨平台改动必须双端验证**：凡是改到平台条件编译（`#ifdef _WIN32` / `__unix__`）、POSIX 头（`dirent.h` / `sys/stat.h` / `unistd.h`）、文件或目录/进程 API，本地 Windows 编译与测试全绿**不算完成**；要逐项确认非 `_WIN32` 分支用到的每个符号都有对应头文件与实现，并等 Linux 侧 `sdk-coverage` 工作流编译通过（用 `gh run list` / `gh run watch` 核对，不能只看本地 ctest）。

## ANTI-PATTERNS (THIS PROJECT)
- 不要改 `sdk/3rdparty/` 来“修业务问题”；先在自有代码层面适配。
- 不要跨层新增依赖或把 UI 逻辑塞回 `sdk/`。
- 不要在业务代码扩散 `#ifdef _WIN32`；编码/路径转换集中到边界工具，例如 `sdk/utils/Utf8Path.h`。
- 不要继续使用 `off64_t` 作为新增公开接口类型；Windows 兼容性差，优先 `size_t` / `uint64_t`。
- 不要把 POSIX 头拆到三分支的 `#else` 里：Linux 命中 `#elif defined(__unix__)` 时会漏掉 `dirent.h` / `sys/stat.h`，`mkdir` / `opendir` / `readdir` / `closedir` 全部未声明；Windows/POSIX 二分即可，三个头统一放进非 `_WIN32` 分支（2026-11-04 CI 编译红灯，修复见 `d5c261ed1`）。

## COMMANDS
```bash
# 配置（Linux x86_64）
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain/toolchain.linux_x86_64_gcc.cmake -G "Unix Makefiles"

# 构建
cmake --build build

# 最常用回归
ctest --test-dir build -R sdk_core_tests --output-on-failure
ctest --test-dir build -R sdk_decode_tests --output-on-failure
ctest --test-dir build -R sdk_unit_tests --output-on-failure
ctest --test-dir build -R sdk_player_tests --output-on-failure
ctest --test-dir build -R sdk_ --output-on-failure

# 终态不变量核验（只读；判据 / 锚点 / 命令口 / ABI / 格式三处清单 / 错误码 / 指标 / 覆盖率门禁两源 / ctest 目标数与属性）
# 已是 CI 硬门禁：sdk-coverage.yml / sdk-windows.yml 各执行一次 --ctest（Windows 需 PYTHONUTF8=1）；
# 纯文档提交由轻量 invariants.yml 执行不带 --ctest 的版本。
python scripts/audit_invariants.py --ctest
# 期望值一律从文档自身读（§9.7.2 的最新计数注记、`kAnchors`、`defaultExtractorMap`），脚本不存基线数字；返回码 ≠ 0 即不一致。

# 覆盖率报告（Linux only，33% 门禁；真源 = sdk/test/CMakeLists.txt 的 SB_COVERAGE_MIN_PERCENT 与 scripts/coverage/run_linux.sh 的 MIN_PERCENT 默认值，2026-11-11 修正，旧写 35% 已作废）
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain/toolchain.linux_x86_64_gcc.cmake -DENABLE_COVERAGE=ON -G "Unix Makefiles"
cmake --build build --target coverage
# HTML 报告：build/coverage/html/index.html
# Summary：build/coverage/summary.txt

# 打包
cmake --build build --target package_portable
```

## NOTES
- `doc/` 与 `README.md` 提供背景，但真实构建/测试入口以当前 `CMakeLists.txt` 为准。
- **CI 有四个工作流**：`sdk-coverage`（Linux x86_64，含覆盖率门禁）、`sdk-windows`（windows-latest + MinGW）、`invariants`（轻量静态审计，覆盖 `doc/**` / `docs/**` 等纯文档提交）与 `release-windows`（Windows 发布流水线：tag `v*` / `workflow_dispatch` 触发，preflight 跑 G1–G3（仅 tag push）、build 跑 G4，只创建草稿 Release）。静态不变量审计已是 CI 硬门禁：前两者各在构建前跑 `python3 scripts/audit_invariants.py --ctest`（Windows 用 `python` 并设 `PYTHONUTF8=1`，否则默认 cp1252 下中文输出会 `UnicodeEncodeError` 假红），`invariants.yml` 跑不带 `--ctest` 的版本。
  - **分支保护（2026-12-17 #579）**：`master` 启用 classic branch protection（`enforce_admins: true`，禁 force push / 删分支），唯一 required status check 是 `invariants`（check 名 = job id）；`invariants.yml` 的 `pull_request` 无条件跑（无 `paths`），`push` 仍按 paths。**不要**把 `coverage` / `windows` 设 required——纯文档 PR 不触发它们，会永久 Pending。
  - **审计项 13**（#580 新增 `audit_ctest_properties()`，随 `--ctest` 用 `ctest --show-only=json-v1` 校验 15 个目标的 `TIMEOUT` 与 `SB_MEDIA_DIR=` / `sdk_app_ui_tests` 环境）。**警告面（#580 定向推翻 #565 D4 的「不扩 -Wextra」一句）**：根 `CMakeLists.txt` 对首方目标 `-Werror -Wextra`；两套 toolchain / `cmake/utils.cmake` / ARM / 第三方 228 条告警不动。
  `invariants` / `sdk-windows` / `sdk-coverage` 的 `push` 都只对 `master` 生效且带 `paths` 过滤，分支验证走 `pull_request`（`invariants` 的 `pull_request` 无条件跑，两条主 workflow 的 `pull_request` 带 `paths`；`release-windows` 不随分支 push 触发，仅 tag push `v*` / `workflow_dispatch` 触发）；需要单独验证某个分支用
  `gh workflow run <name> --ref <branch>`。Windows 侧的 3rdparty 走 `sdk/3rdparty/dist` 缓存，
  实测冷缓存约 24 分钟、缓存命中约 7 分钟（2026-11-07：run 42346594655 热 7m33s；改为只装
  qtbase 后 run 42372880538 热 7m13s，setup 那一步 141s → 97s）；改动 `sdk/3rdparty` 的构建输入（CMakeLists / build_option /
  toolchain / ffmpeg 与 boost 构建脚本）会让缓存失效。Windows 任务用脚本装好的 CMake 3.31.6 绝对路径，
  因为 runner 自带的 CMake 4.x 对 `cmake_minimum_required(3.5)` 直接报错。
- **Qt 只装 qtbase，不需要全量**。项目只在 app 侧 `find_package(Qt5 Widgets)`；`UnitTests.exe`
  与 `TestSdkSuite.exe` 经 `objdump -p` 核对**不链接任何 Qt**（依赖只有 KERNEL32 / SDL2 /
  avcodec / FLAC / vorbis / MinGW 运行时）。`setup_windows_env.ps1` 默认走 `--archives qtbase`，
  需要 `windeployqt`（`package_portable` target）时加 `-FullQt`。脚本用 `bin\qmake.exe` 判断
  「Qt 是否已装」，不能用 `windeployqt.exe`——后者在 qttools 里，精简安装时不存在。
- **ctest 可以并行，前提是「每个测试进程只写自己的文件」**。2026-11-07 之前 `-j4` 的假红全部来自
  这一点：四个 `UnitTests` 进程共用 `./log/unittest_<秒级时间戳>.log`，同一秒启动就撞名，先打开的
  那个轮转/删除时另一个 `open` 直接 EIO（实测 5 轮 1 次，报 `Failed to open file for writing:
  Input/output error`）。现在日志名与临时目录都带进程号（`sdk/test/fixtures/TestProcess.hpp` 的
  `sb_test::processId()`），坏输入 55 例按 2026-11-29 复测耗时切成四段（最坏值 duration 17.14 / frames 28.65 / tags 25.38 / rejection 28.88 s；口径见 `sdk/test/CMakeLists.txt:214-216`，旧记 24/27/15/28 s 已作废）摊到各核，
  `sdk-windows.yml` 用 `ctest -j4`。实测：串行 197.58s → `-j4` 58~76s；`-j4` 连跑 10 轮、
  `-j8` 超订连跑 5 轮全绿。新增用例若往固定名字的共享路径写东西，会把这个稳定性还回去。
- **`if:` 不含状态检查函数时，Actions 会自动套一层隐式 `success()`**。所以「构建成功就回写缓存」这类
  步骤必须显式写 `(!cancelled()) && ...`，否则前面的用例一红它就跟着被跳过（2026-11-07 踩过：
  冷构建 24 分钟做完、缓存没写回，下一轮又白等一次冷构建）。
- **判定 CI 成败只认 `gh run view <id> --json status,conclusion,attempt`**。`gh run watch <id> --exit-status | tail` 未加 `set -o pipefail` 时退出码取 `tail` 的 0，失败 run 会被看成成功（2026-11-08 踩过一次假绿）。纯 `doc/` / `docs/` / `AGENTS.md` 提交不触发 `sdk-coverage` / `sdk-windows`：两者的 `push` 与 `pull_request` 都带 `paths` 过滤（`CMakeLists.txt` / `cmake/**` / `app/**` / `scripts/**` / `sdk/**` / `.github/workflows/**`（#631 收敛）/ `VERSION` / `THIRD-PARTY-NOTICES.txt` / `licenses/**` / `installer/**`），这类提交不出现在这两条 workflow 的 run 列表里属预期；它们只由轻量 `invariants` 工作流跑静态审计（见上），别误判成「CI 挂了没跑」。
- **判 flake 四条证据**：① 同一代码在 PR run 已绿；② 失败目标不在本次改动文件；③ 该目标常态耗时吻合；④ `gh run rerun <id> --failed` 全绿。Linux 侧有低概率单目标 flake（2026-11-08：`sdk_badinput_rejection_tests` 的 `getMusicCount()==1` 20s 等待超时；PR #111 合并后 `sdk_interaction_tests` 的 `seek to middle moves position forward` 还出现过 `SIGSEGV` 进程崩溃、14 断言全过的新形态）。**别为此放宽超时或改动 BadInput 55 例基线**，只做一次 rerun 取证。当 ② 不成立时用替代取证：比对 merge commit 与 PR 分支头的 tree（相同即逐字节同代码）、用 doctest suite 过滤器确认失败用例与新增用例零交集、确认生产包装层默认关闭时行为等价。日志里 grep 到的 `sigsegv` 多数是 g3log 示例 `main_sigsegv.cpp` 的编译输出，别当成历史崩溃。
- **异步事件的会话起点一律按事件内容定位，不要用固定快照下标猜**（2026-11-09 `afterMonotonic` 基线假红，[#115](https://github.com/wt159/SoundBridge/issues/115) / [#116](https://github.com/wt159/SoundBridge/issues/116)）：`sdk/test/unit/test_player_integration.cpp` 的 `position callbacks stay monotonic and a legal seek still rewinds` 曾用 `beforeCount+1` 当「seek 后的新会话起点」，但 `Player::seek` 经 `m_workQueue.asyncRunTask` 异步生效，`first` 快照到 seek 生效之间旧会话仍会追加 position；只要追加 ≥1 个值，合法回退 100 就落在 `beforeCount+k`，被 `afterMonotonic` 误判为「新会话内回退」→ `sdk_interaction_tests` 低概率假红（11-09 PR #114 稳定性对照两组各 9/10、11-08 C1/C5 master 9/10 同源）。正解是在序列中定位实际回退点 `rewindAt`（首个 `< before`），只检查其后的新会话单调；真回退仍会被抓到、断言条数与所有数值不变，**这不是放宽判据**。修判据前必须先抓到失败序列实证（临时诊断只写 stdout、取证后零残留），再做「注入真回退必红 / 还原绿」的变异验证与同轮数 `-j4` 对照；备选「生产 `resetFloor` 二次上报」若成立须另开新票，不在测试票里改生产代码。**本 effort 只解决基线假红**；`42488656322` 的 SIGSEGV 根因仍未定位（无复现、无栈，CI=Linux / 本机=Windows 不可外推），不随本票修复。#115 / #116 已按全套闸门放行，PR [#117](https://github.com/wt159/SoundBridge/pull/117) 合并为 `b482b900e`；实测修复版 10/10 全绿 0 假红、master 同轮数 9/10 且第 5 轮自然复现同一假红。
- **新增测试专用钩子（哪怕默认关闭）也要走稳定性闸门**：release/acquire 内存序、只在控制线程读写、绝不落解码线程 / 消费主循环 / 判据主循环；放行前必须做 master 与分支**同轮数** `ctest -j4` 对照（2026-11-08 C1/C5：分支 10/10 vs master 9/10 才放行），单目标串行绿不算证据。落在解码线程或判据主循环的额外写会把 `-j4` 假红率从 0 抬到约 30%（O1 对照实验）。（2026-11-09 反例：#112 / #113 / PR #114 的 `stop()` 清槽 + 两个测试钩子，虽通过变异验证、两轴 review 与 PR 阶段 CI 双绿，但分支两组 `-j4` 各 9/10、master 同轮数 10/10，按「假红率高于基线即撤回」的闸门**全部撤回、PR 关闭、改动未进 master**；取证与 resolution 见 [PR #114](https://github.com/wt159/SoundBridge/pull/114)。CI 双绿不能替代同轮数对照；失败用例与改动零交集也不是事后放宽闸门的理由。）
- **`SIGSEGV` flake 的「反复出现」门槛（方向②闸门）**：截至 2026-11-08，全历史 50 个 `sdk-coverage` run 里 `test case CRASHED: SIGSEGV` **仅 1 次**（push run `42488656322` attempt 1，`sdk_interaction_tests` / `test_player_integration.cpp:726` 的 `seek to middle moves position forward`），`rerun --failed` 后 attempt 2 全绿；其余 6 个历史 `failure` 分别是编译错误、`skip not allowed in CI`、断言失败、第三方 boost 拷贝、`Build coverage target` 等待超时，形态都不同。**满足任一才算「反复出现」、才另开票重审**：① 不同 `headSha` 上同形态 SIGSEGV ≥2 次且 `rerun --failed` 不能稳定消解；② 本机 `ctest -j4` 同轮数对照中该用例可稳定复现（≥2/10）；③ 拿到崩溃栈 / ASan 报告指向具体竞态。单次偶发 + rerun 全绿 → 维持观测，不改判据 / TIMEOUT / 坏输入 55 例基线。取证：`gh run list --workflow sdk-coverage.yml --limit 50 --json databaseId,conclusion,attempt` 列候选，再对每个 `failure` run 用 `gh run view <id> --log-failed | grep -Ei "CRASHED|SIGSEGV"`；**run 已是 attempt 2 成功时 `--log-failed` 看不到 attempt 1**，须用 `gh api repos/<owner>/<repo>/actions/runs/<id>/attempts/1/jobs` 补查（注意 `gh api` 不吃 `-R`）。 （2026-11-09 补：门槛②已实测 —— 本机 Windows / MinGW730 跑 10 轮 `ctest -j4` 全套 14/14 全绿（57–60s/轮，`sdk_interaction_tests` 13.58–14.21s）、**0 次 SIGSEGV**；另用 `UnitTests -ts="MusicPlayer Interactive Paths" -tc="seek to middle moves position forward"` 单用例连跑 100 次，**0 崩溃 0 非零退出**（127s）。**平台局限**：CI 那次 SIGSEGV 发生在 Linux ubuntu-24.04，本地实验是 Windows，不能等价外推；三条门槛至 11-09 均未命中，维持观测，不另开票、不改生产代码。）**2026-11-09 一次性破例留痕**：用户明确指令「强制重审」，主动打破本条门槛、不等第二次出现，开 [#112](https://github.com/wt159/SoundBridge/issues/112) / [#113](https://github.com/wt159/SoundBridge/issues/113) 并出 PR #114；该 effort 事前写死边界「无复现、无崩溃栈、CI 在 Linux / 本机在 Windows，交付状态契约加固 + 判据 + 稳定性对照，**不是修复 SIGSEGV**」，且因上述稳定性闸门未过而**全部撤回，终态仍是不改生产代码**。三条门槛本身不删、不放宽，本次破例不构成后续自动启动 effort 的先例；SIGSEGV 根因仍未定位，H1 在 Windows 侧 240 次窗口命中 0 崩溃已证伪、H2 未改、H3/H4 未验。取证与反悔条件见 `doc/player-state-contract.md` §10.4 与 `doc/streaming-playback-spec.md` §12.6。（2026-11-09 第十八轮补充：合并 PR #117 后的 push run `42607915236` attempt 1 又在 `sdk_interaction_tests` / `test_player_integration.cpp:726` 报**同形态 SIGSEGV**（14 断言全过、6.26s、headSha `b482b90`），是不同 `headSha` 上的第 **2** 次（首次 `8b36430`）；同 run 另有 `sdk_unit_tests` / `MusicPlayer Error Handling / play without track triggers error callback:256` 的 `CHECK(error_count > 0)` 断言失败（新形态）。`gh run rerun 42607915236 --failed` → attempt 2 `success`，与首次一样被 rerun **稳定消解**，故条件 ① 的「`rerun --failed` 不能稳定消解」**仍未满足**；② 本机 0/10、0/100；③ 仍无崩溃栈 / ASan。**三条门槛仍未命中，维持观测，不另开票、不改生产代码**，别把「第 2 次出现」直接读成门槛命中。本次「失败目标不在改动文件」不成立（同文件），按登记的替代取证：tree 对比 `209782555` vs `b482b900e` 为空、doctest suite 过滤器确认失败用例属 `MusicPlayer Error Handling` / `MusicPlayer Interactive Paths` 而与改动的 `PublicPlayer Interactive Paths` 零交集、PR 阶段同代码 run `42603640630` 已绿（常态 `sdk_unit_tests` 16.01s / `sdk_interaction_tests` 12.26s）、rerun 全绿。run 已是 attempt 2 时 `--log-failed` 看不到 attempt 1，须用 `gh api repos/<owner>/<repo>/actions/runs/<id>/attempts/1/jobs` 补查。）
- **第 3 次同形态 SIGSEGV（2026-11-11，P0 网络源实现 push run `43059521478`，headSha `c1e8b43da`）**：`sdk_interaction_tests` / `test_player_integration.cpp:726` / `seek to middle moves position forward` 仍是 14 断言全过、6.27s 后 `CRASHED: SIGSEGV`，attempt 1 `failure`（13/14 通过、67.71s）；`gh run rerun 43059521478 --failed` → attempt 2 `completed/success`（14/14、73.48s、`Lines coverage : 77.6%`（5691/7334，2026-11-11））。失败目标与测试文件不在该次 7 个改动文件内，同形态已在 `8b36430` / `b482b90` 出现，常态耗时吻合 → 判既存 flake。**三个不同 headSha 都被 rerun 稳定消解，条件 ① 的「不能稳定消解」仍不成立；② 本机 0/10、0/100；③ 仍无崩溃栈 / ASan —— 三条门槛依然未命中，维持观测，不另开票、不改生产代码 / 判据 / `TIMEOUT` / BadInput 55 例基线**。另更正：该 run 的 `Install coverage tools` / `Build 3rdparty deps` / `Configure coverage build` 均绿，**Linux gcc 编译可移植性已实测通过**；前两次 coverage run（`43051864584` / `43055885522`）才是 apt 卡死被 cancel。取证与后果见 [#134](https://github.com/wt159/SoundBridge/issues/134) 的更正 / 闭环两条 comment。
- **真触发时 seek 竞态的最小重审范围**（2026-11-08 只读勘察；日志无崩溃栈，以下均未证实为根因）：① `AudioStreamDecoder::seekToMs()`（`AudioStreamDecoder.cpp:219-233`）只写 `m_seekRequestMs` 单槽，native RA 定位在解码线程 `exchange(-1)` 后执行；`cancelRequested()` 把「槽内有值」当取消（`:457`），seek 期间刻意不置 `m_abortDecode`（`:226-231`，#59/#60/#65 已知时序坑），而 stop 靠 `m_stopRequest + m_abortDecode` 中断读回调 —— **「seek 槽未消费完就 stop」是最可疑的叠加窗口**。② 析构期已有 issue #70 的 `SDL_CloseAudioDevice` 双释放防护（`MusicPlayer.cpp:153-157`：`m_workQueue.shutdown()` 必须先于 `_releaseAudio()`）；`stop()` 是异步队列任务（`:219`），`_stop()` 已走过一次 `_releaseAudio()`（`:369-370`），析构再走一次，重复路径幂等性无专门判据覆盖。③ **已排除**：`m_seekBaseMs` / `m_seekDiscardBytes` 虽非 atomic，但只在解码线程内读写（seek 分支 `:538/:614/:677/:975` 与 EOS 汇总 `:345/:353/:366`）；消费线程经 `MusicPlayer.cpp:555` 调的 `positionMs()`（`:430-441`）只读 atomic `m_segmentBaseBytes` + `m_ring->readPos()`，**不构成数据竞争**，别重复怀疑这条。
- **取消信号只有一条，接口在 `DataSourceBase`（2026-11-12 P1，`#135`–`#139`，合入 `37c7265d9`）**：`AudioStreamDecoder::start()` 把 `&m_abortDecode` 经 `setAbortFlag()` 注入数据源，`stop()` 在 `join()` 之后解绑；`m_abortFlag` 是 `std::atomic<const std::atomic<bool> *>`（release 写 / acquire 读），**不要**另建取消标志、不要给 `ExtractorHelper` 加虚表项、不要在 `avioRead` 之外再造第二取消面。消费点：4 份 `*PacketReader.cpp` 的 `avioRead` 前置检查 + `avformat_open_input` 的 `interrupt_callback`（`sdk/extractor/AbortInterrupt.hpp`，返回 `AVERROR_EXIT`）、`HttpSource` 的连接分片与 5 处 `recv` 前检查。**`nextPacket()==false` 不一定是 EOS**：`AudioStreamDecoder.cpp` 通用 PCM 循环在 `finishAtEndOfStream()` 前必须先看 `m_stopRequest / m_abortDecode`，否则取消被写成「曲目正常结束」。新增 Extractor 若走非 AVIO 主路径，记得 override `getDataSource()`（基线只有 FLAC/OGG，P1 补齐 m4a/ape/asf/mkv/aac/aiff/mp3/wav），否则取消注入落空。
- **稳定性闸门要按「基线本身非零」设计样本量（2026-11-12 实测）**：这一台机器（Windows / MinGW730）跑 `ctest -R sdk_ -j4` 各 40 轮，**分支与 master 都是 39/40（各 1 次红，2.5%）**，且两次红的目标不同（分支 `sdk_interaction_tests` `Access violation` 17.05s；master `sdk_unit_tests`，同轮 `sdk_interaction_tests` 14.16s Passed）。结论有两条：① 10 轮对照（10/10 vs 9/10）**分辨不出** 2.5% 与 0%，要下「假红率不高于基线」的判断至少 40 轮同轮数对照；② 该 SIGSEGV 形态首次在本机（Windows）复现，说明它不是 Linux 专属，但定向单跑 `-R ^sdk_interaction_tests$` 30/30 打不出来——**需要 `-j4` 并发才现**。三条「反复出现」门槛（rerun 不能稳定消解 / 本机可稳定复现 ≥2/10 / 有栈或 ASan）**依然未命中**，仍不另开票、不改生产代码 / 判据 / `TIMEOUT` / BadInput 55 例基线。
- **测试内部的「守卫」取值必须宽于被测链路自己的超时预算（2026-11-12，[#140](https://github.com/wt159/SoundBridge/issues/140)，`51d4ac51c`）**：`PlaylistUrlDispatch` 的 `addMusicWithNotify` 守卫曾是 2s，恰好等于 `MockHttpServer` 的 `setRecvTimeout` 2s —— 服务端任一 `recv` 走满超时，客户端必然同时判超，四个 URL 用例在 Linux 覆盖构建 + `-j4` 下一起假红（27.24s vs 绿 19.63s，差 ≈ 4×2s）。放大因素：mock server 单线程 `accept` + 逐连接 `handle`，`loadPlayList()` 共用 `static WorkQueue` 串行执行，一次停顿即级联。现取 15s（>`服务端 2s + HttpSource 构造期 3 次探测 ×3s`）。判据与守卫要分开看：`UncancelledRead` / `CancelledRead` 那批以 2s **布尔结果为判据本体**的用例不许动；ctest `TIMEOUT` 也不许为假红让步。
- **SIGSEGV 门槛 ① 已于 2026-11-12 首次成立（[#141](https://github.com/wt159/SoundBridge/issues/141)）**：P1 合并后的 master push run `43172899252` 四次尝试的剧情是 a1 `SIGSEGV :1651` → a2 `sdk_unit_tests`（即 #140 的守卫缺陷，已修）→ **a3 又 `SIGSEGV :726`** → a4 绿。同形态已在 4 个 `headSha`（`8b36430` / `b482b90` / `c1e8b43da` / `37c7265d9`）上出现，且「一次 rerun 稳定消解」的既往规律不再成立。结论：**不再把「失败目标与改动零交集」「CI 双绿」当作维持观测的理由**；归因必须走 Linux 侧 P1 前后 A/B（`gh workflow run sdk-coverage.yml` 各 N 次比崩溃率）或 ASan 建栈，未拿到证据前不改生产代码 / 判据 / `TIMEOUT` / BadInput 55 例基线。本地静态分析（`stop()` 先 join 后解绑、`ProcessProperties` 内 `source` 后于 `extractor` 析构、列表运行期只有 `push_back`）暂未发现 P1 的悬垂窗口，但这不足以替代归因证据。
- **SIGSEGV 根因已定位到 `WorkQueue`，门槛 ③ 成立（2026-11-12，[#141](https://github.com/wt159/SoundBridge/issues/141) → [#142](https://github.com/wt159/SoundBridge/issues/142)）**：用「整轮 `ctest -R sdk_ -j4` + core dump」抓到栈，崩溃线程**不是解码线程**，是 `MusicPlayer` 控制队列的工作线程 —— `WorkQueue::threadLoopFunc`（`sdk/cosmos/WorkQueue.hpp:168` 的 `m_taskQueue.pop()`）在销毁一个控制块已被释放的 `shared_ptr`（`_M_release` 的 `this=0x55`、`task` 的 use count 为负）。从 core 直接读队列状态：`m_running=true`、`m_taskMap.size()=1`、**`m_taskQueue.c.size()=-1`**（`_M_finish` 已被减到 `_M_start` 之下）→ 队列自身的 vector 记账已坏；同 run 另一种表现是 `sdk_unit_tests (Timeout)` 180s 挂死，两者都能由「map 记账与实际队列内容不一致」解释。**归因结论**：`git log 19a0307c3..HEAD -- sdk/cosmos/` 为空、且 4 次历史事件里前两次（`8b364301` 11-08、`b482900` 11-09）早于 P0/P1 → **P0/P1 归因排除**；与 [#140](https://github.com/wt159/SoundBridge/issues/140)（守卫取值，报错文本是 `addMusicWithNotify did not complete within 2s`）也无关。**取证方法论（重要，别再重复踩）**：① 非插桩 Debug + gdb `handle SIGSEGV stop print nopass` 单独跑交互套件 4 并发 × 25 轮 = 100 次 **0 崩溃** → 该崩溃需要整轮 `-j4`（14 进程）的负载才现，单目标/单套件压力打不出来；② ASan 全量套件是死胡同：15 轮 15/15 全红但**零 ASan 报告**，红的是 `test_player_integration.cpp` 的 `skipped`/`playing`/`resumed`/`states.front()` 时序断言 —— 插桩把「靠采样撞短窗口」的判定拖坏，信噪比为负；③ 可复用配方 = `sudo sysctl -w kernel.core_pattern=/tmp/sbcore/core.%e.%p.%t` + `ulimit -c unlimited` + 整轮 `-j4` 循环直到落 core + `gdb -batch -ex "thread apply all bt" build-dbg/sdk/test/UnitTests <core>`，命中在第 4 / 第 2 轮；探针 workflow 留在 `probe/sigsegv-attribution` 分支（**只由 push 到 `probe/**` 触发，不并入 master**）。门槛 ① 与 ③ 均已成立 → 根因票 #142 已开（可疑点与验收在票内），**等授权前不改 `sdk/cosmos/`**，也不许拿「CI 双绿」当放行理由。
- **WorkQueue 堆损坏已修复（2026-11-12，[#142](https://github.com/wt159/SoundBridge/issues/142)，提交 `bc0fb24f4`）**：根因链条比取证时更具体——worker 在 `wait_for` 中持锁睡眠期间其它线程可插入 `runTimePointUs` 更早的任务成为新队顶，notify 落在「超时已触发、尚未重新加锁」窗口内会丢失；醒来后 worker 手里的 `task` 已过期，`pop()` 摘掉别人的任务、`erase()` 删自己的 map 条目 → map 与 queue 成员分叉（计数不变）：队列幽灵被摘时 erase 无操作 → map 多一条 → 旧代码用 `m_taskMap.size()` 当非空判据 → 空队列上 `top()/pop()`（core 实测的 `c.size()==-1`）；map 幽灵永不执行（`waitFor(error_count>0)` 挂死）。修复三层独立屏障（任何一层都能独立阻断崩溃链）：① `wait_for` 超时后复核 `task == m_taskQueue.top()` 否则 continue；② `task->id` 从对象地址改为原子单调计数器（0 保留为 `TaskID_Error`）；③ 非空判据改用 `m_taskQueue.empty()`。同批修掉：`m_running` 初始化 + 线程创建前置位、插入路径 `m_running` 判定移进锁内（stop 后任务仍入队窗口关闭）、repeat 任务先 pop 再改 key、`stop()` join 后清算残留队列（同步任务 promise 兑现为 false，`promiseFulfilled` 原子标志防双 set；生产无人用 `syncRunTask`，纯增量）。**判据保持**：`Cosmos::WorkQueue` 套件 7 用例全是「旧代码必挂死/必撞 id」的确定性判据（shutdown 竞态守卫 2s>>链路预算，遵守 #130 条教训）；变异验证 M1（移除清算）/ M2（id 回退地址）均确定性红、还原 15/15 绿。稳定性：本机 40 轮 39/40 = 基线 39/40（唯一红为 `sdk_media_smoke` 既存 flake：定向 20/20 绿、与 2 个改动文件零交集、该组不构造 WorkQueue）；Linux core 复核 probe 16/16 轮零 core（修复前同配方第 2/4 轮即落 core）；分支侧双平台 CI a1 双绿。**`sdk/cosmos/WorkQueue.hpp` 从此有结构不变量**：id 单调、队列自身为非空真源、`stop()` 后队列必清空。
- **Windows 上非 ASCII 文件名必须按宽字符打开**：`sdk/extractor/FileSource.cpp` 用 `_wfopen`
  + `sdk_utils::toWideString`；`toNativeString` 是 UTF-8 → ANSI(`CP_ACP`) 的有损转换，
  在 en-US runner 上中文变 `?`，只保留给确实需要 ANSI 的老 API。不要再用它打开文件。
- `sdk/cosmos/` 是 header-only 工具区；规则不够特殊，暂不单独挂子 AGENTS。
- `music/` 里包含真实媒体样本；涉及 extractor / decode 的改动，优先补 `sdk_media_smoke` 或 `sdk_extractor_spec_tests`。
- 用户口头说“提交一版”时，默认含义是：`git add` + `git commit` + `git push`；除非用户显式缩小范围，否则按这三个步骤执行。

## CODE SEARCH DISCIPLINE

Choose by the question, not by habit. CodeGraph is indexed at the repo root (`codegraph.json`); keep its scope in sync with this section.

| Question | Tool | Reason |
|---|---|---|
| Where does a literal / error string / local variable / comment appear? | Built-in Grep, **always scoped with `path`** to `app/`, `sdk/{audio,extractor,test,utils,cosmos,log,include}/`, `sdk/*.cpp`, `doc/` | CodeGraph is a symbol index: it does not see strings, locals or comments |
| Who calls X? What does changing X break? Which tests are affected? | CodeGraph CLI (`callers` / `callees` / `impact` / `affected`) or the `codegraph_explore` MCP tool | Pre-computed call graph; Grep returns lines, not relationships |
| Find a code *shape* (all `#ifdef _WIN32` blocks, all `make_unique<Foo>`) | ast-grep (install on demand) or scoped Grep | Structural match needs no index |
| Compiler-accurate definition / references under Qt macros and templates | clangd + `compile_commands.json` (Serena) | tree-sitter does not run the compiler; `#ifdef` and macro expansion are approximate |

Hard rules:
- **Never Grep from the repo root unscoped.** `sdk/3rdparty` has 84,717 tracked files (boost 74,095). Local A/B: one unscoped `git grep` = 1,831 ms vs 120 ms scoped (≈15×); a 10-query batch took 2m45s.
- `codegraph.json` is the single source of truth for index scope (`exclude` / `deprioritize` / `extensions`). `.gitignore` **cannot** exclude `sdk/3rdparty/` because those files are already tracked. Add any new first-party source directory there.
- `codegraph query` is symbol-level FTS5, not full-text. A/B: `measuredMs` → 1 symbol from CodeGraph vs 63 lines from scoped Grep. An empty CodeGraph result is NOT proof of absence; fall back to Grep.
- The index auto-syncs ~1 s after edits. Do not run `codegraph serve --mcp` by hand and do not commit `.codegraph/` (gitignored). After editing `codegraph.json`, run `codegraph index --force`.
- `git diff --name-only | codegraph affected --stdin --quiet` is a valid pre-test filter for this repo (verified: `ExtractorFactory.cpp` → 10 test files).

## Agent skills

### Issue tracker

Issues and specs live in GitHub Issues on `wt159/SoundBridge`, driven by the `gh` CLI. See `docs/agents/issue-tracker.md`.

### Triage labels

Default five-role vocabulary: `needs-triage`, `needs-info`, `ready-for-agent`, `ready-for-human`, `wontfix`. See `docs/agents/triage-labels.md`.

### Domain docs

Single-context: `GLOSSARY.md` + `docs/adr/` at the repo root, covering both `app/` and `sdk/`. See `docs/agents/domain.md`.
- **P2 HLS VOD 已落地（2026-11-12，票 [#143](https://github.com/wt159/SoundBridge/issues/143)–[#146](https://github.com/wt159/SoundBridge/issues/146)，提交 `339e0e7d2`→`f9e148318`）**：URL 直通路径（不传自定义 pb）接入 `MusicPlayList::_addMusic()` 分派——`http://` URL 统一经 `UrlSource` 构造期 `avio_open2` 头部嗅探（512KB 上限、3s per-op）判清单内容与 VOD 特征（ENDLIST / PLAYLIST-TYPE:VOD），VOD → `HlsExtractor` 直通 `avformat_open_input(url)` + `interrupt_callback` 复用 `AbortInterrupt`；LIVE/EVENT 联网后明确拒绝、`.mpd` 与 `https://` 维持网络外拒绝（`requestCount()==0`）、嗅探失败/非清单回落 P0 二选一。**契约**：`protocol_whitelist="http,tcp"`（不含 file=防恶意 playlist 本地盘逃逸、不含 https=Linux 无 tls、不含 crypto=判据素材未覆盖，理由在 #143 resolution）；取消接缝与 HttpSource 同构 → `AudioStreamDecoder` 注入链零改动；durationMs>0 走正常 seek，不新增公开能力位。**判据**：`HlsUrlDirect` 12 例 + `PlaylistUrlDispatch` 6 例（EVENT 拒绝 / file:// 逃逸本地盘零触碰 / master→variant 两级 / EOS / seek 位置合法），变异三组全可红（白名单去 tcp → 6 红；去 VOD 检查 → 3 红；加 file → 逃逸唯一红）。**踩坑账**：裸 wav segment 只能出第一段（hls demuxer 单 segment demuxer 流式续入）→ mock 用连续流模式；本构建 file URL 形态是 `file:D:/...`（`file:///` 是 ENOENT 假绿陷阱）；`StreamDecoderState::ERROR` 与 windows.h `ERROR` 宏撞名用 push_macro/pop_macro。**验证**：本机 40 轮 `ctest -j4` **40/40 全绿**（优于基线 39/40）；分支侧双平台 a1 绿；master push 双绿；Linux coverage 跑绿同时证实 `CONFIG_HLS_DEMUXER 1`。**登记不修**：构造期嗅探不可取消（与 HttpSource 构造期探测同风险等级，契约未要求；慢速 trickle 服务器最坏拖长分派，后续可给嗅探加整体预算）。
- **P3 HLS LIVE / ICY 已落地（2026-11-13，票 [#157](https://github.com/wt159/SoundBridge/issues/157)–[#159](https://github.com/wt159/SoundBridge/issues/159)，提交 `efaddd3ff`→`c39ff451e`，[PR #160](https://github.com/wt159/SoundBridge/pull/160)）**：`HlsExtractor` 增只读诊断旁路（读失败 / 流结束分离，`nullptr` 语义不扩展）+ 无状态重开原语 `reopenConnection`，`open()` 补 `rw_timeout=3000000`（D15 三条约束）；`AudioStreamDecoder` 解码线程持重连状态机（3 次 / 1 s / 总预算 ≤12 s、唯一终局 `FileOpenFailed`）+ `liveReconnectAttempts()` 事件计数仪表；`MusicPlayList` 按 `durationMs==0` 单一信号放行 LIVE / EVENT；`UrlSource` 嗅探补发 `Icy-MetaData: 1`。**契约**：`doc/live-source-spec.md` + ADR 0006 / 0007；不托管 FFmpeg 原生 `reconnect*`、不新增公开能力位 / 错误码、`pos==0` 归零例外在无限流上实现层短路。**判据**：`sdk/test/unit/test_live_source.cpp` 的 `LiveSourceReconnect` 3 例（事件计数、变异验证必红）+ `HlsUrlDirect` 改写；`sdk/test/LiveSmoke.cpp` 是 D23 独立可执行（不注册 ctest，仅手工冒烟）。**踩坑账**：hls.c 整条 LIVE 流只建一个 demuxer，wav `data` 块字节计数跨段全局 ⇒ mock 段须每段带头 + ≥4 s 音频 + data 声明极大；断流注入按 playlist 取回序号（seq）锚定（FFmpeg 404 后内部 burst 重试 3 次）；静态库单遍链接序 `AudioResample` 须在 `AudioDecode` 之后。**验证**：本地 `ctest -R ^sdk_ -j4` 14/14 ×2，PR 与 master push 共 6 个 CI run 全 `success` attempt 1。**界外未闭环**：D25 七项授权复核清单（human compliance，责任归档 #157），不得据此宣布整体准入。
- **D25 授权复核已人工闭环（2026-11-14，P3 整体准入解除）**：仓库 owner（人工）按 `doc/live-source-spec.md` §10.4 七项清单完成本轮复核并归档（归档载体 [#157 comment](https://github.com/wt159/SoundBridge/issues/157#issuecomment-6878511814)；#147 / #154 / #156 / #159 已挂更正 comment）。③「授权明确」命中，连同 2026-11-13 闭环的 `rw_timeout` 附加项，`live-source-spec.md` §11.2 两项准入检查项全部闭合。**上一行末尾「界外未闭环：D25…不得据此宣布整体准入」已过期**，按票纪律不回改、以本条为准。**边界不变**：规格不含任何具体电台结论；上位规格 §10 四条规范性措辞与三档归类一字不动；任何具体公网电台进产品冒烟 / 内嵌列表 / 分发前须按七项清单重核并补齐「条款页 URL + 抓取日期 + 版本」；第 6 项复核周期为永久流程项、不随本轮关闭。闭环依据是人工复核归档而非代码落地；本轮零代码 / 零用例 / 零 CI 改动。
- **三控件转正已落地（2026-11-21，地图 [#235](https://github.com/wt159/SoundBridge/issues/235) 规格 `30a242dae` + 执行票 [#245](https://github.com/wt159/SoundBridge/issues/245)）**：`btn_favorite` / `btn_menu` / `btn_volume` 三个占位控件转正。**SDK**：`TrackInfo` 增派生键 `id`（`MusicPlayList::_addMusic()` 唯一 choke point 做绝对化 + 词法归一 + 分隔符统一 `/` + Windows 宽字符小写；不碰文件系统、URL 原样），`MusicIndex` / `FileProperties` 同步；`SOUNDBRIDGE_ABI_VERSION` 1→2；新增 `PcmGain.hpp`（块内线性渐变）与 `Player::setVolume/volume/setMuted/muted` 四方法，增益落在 `consumeAudioData()` 的 ring→write 段，`IAudioDevice` 的 11 方法边界不动（ADR 0013 / 0014）。**app**：`PopupPanel`（自绘 `Qt::Popup`）承载音量浮层与只读播放列表面板，收藏集合落 `library/favorites`，死对象 `mListMask` 删除，`playback/volume` 与 `playback/muted` 走 400 ms 去抖写盘（ADR 0015）。**判据**：`MusicId` 7 例 / `PcmGain` 6 例 / `MusicPlayerVolume` 2 例；本机 `ctest -R ^sdk_ -j4` 14/14（69 s）全绿，`UnitTests` 全量不分组 615 例 / 51009 断言全绿。**三条不得忘的坑**：① `MusicPlayList.cpp` 引入 `Utf8Path.h` 会带进 `windows.h`，必须 `push_macro("ERROR")` + `undef` 才能保住 `StreamDecoderState::ERROR` 的枚举名（与 `HttpMocks.hpp` 同一处理）；② 规格只承诺音量「最终一致」（稳态设备队列 256 KiB ⇒ ≈1.5 s），**不得**写成毫秒级承诺；③ `deriveMusicId` 的盘符必须并进「前缀」而不是留在段里——留在段里时越根的 `..` 会把它当目录弹掉（`C:/a/../../b` → `b`），而「盘符保留」用例只测不越根路径，正好把这个缺口盖住（修于 `7f9ce789b`，另补 POSIX 越根 / 盘符越根 / UNC 三条用例）。**B 类冒烟未在自动化环境验证**：本机无法把窗口提到前台，`Qt::Popup` 会因应用失活立即关闭，投递式点击也进不到 `QPushButton`（`QListWidget` 可以），故浮层与收藏的可见行为留人工冒烟（规格 §9.3 步骤 13–17）。
