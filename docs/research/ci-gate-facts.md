# 事实核对：CI 可插点、预算与警告/审计底盘（地图 #561 · 票 #562）

> 时点快照：**2026-12-16**，`master` = `c3603f7c3a80471b2ca6abba36674e7d9c59fee7`
> （2026-12-15 09:28 +0800，合并 PR #560）。
> 取证方式：只读读取源码 / 配置 / CMakeLists 行号；`gh run view <id> --log` / `--json jobs`
> 两份原始日志（run `49438634374` = `sdk-coverage`，run `49438634485` = `sdk-windows`，同一
> SHA `c3603f7c3` 的 push，均 `success`）；本机 Windows 执行 `python scripts/audit_invariants.py`
> 与 `--ctest`；本机按 `build/compile_commands.json` 97 个 TU 用同一编译命令改 `-fsyntax-only`
> 复测警告（MinGW g++ 7.3.0）；`gh api` 读取 `actions/runner-images` README。
> **未改任何生产代码 / CI 配置 / 文档规格；仅把本快照放到 `research/ci-gate-facts`。**
> 事实与推断分开标注；行号会漂移，以「文件:行 + 原句」为准。

## 0. 结论速览

1. **两条 workflow 都不调用 `audit_invariants.py`**，也都不跑 `PKG-A13` 之外的静态审计；
   `scripts/audit_invariants.py` 在当前 `master` 上本机 Windows `python` 直接跑全绿（exit 0），
   `--ctest` 也全绿（`ctest 目标: 15`）；脚本纯标准库，耗时约 **0.46 s**（不带 `--ctest`）/
   **1.0 s**（带 `--ctest`，本机 Windows）。
2. **`paths` 过滤不含 `doc/**` / `docs/**`**：只改文档的提交两条 workflow 都不触发。已用纯
   doc 提交 `14de623c5`（4 个文档，571 行）实测 `gh run list --commit 14de623c5` 返回 `[]`。
   `scripts/**` 在两条 workflow 的 paths 内，所以改脚本会触发两端。
3. **预算**：两条 job 均 `timeout-minutes: 150`、`cancel-in-progress: true`，均无 `if:` 门控；
   最新一轮（热缓存）`sdk-coverage` 实际 **16m08s**（`01:29:15→01:45:23Z`），
   `sdk-windows` 实际 **5m29s**（`01:29:15→01:34:44Z`）；Windows 冷缓存注释记 24m05s
   （`sdk-windows.yml:8-9`，run `42341337832`）。
4. **`-Werror` 只在 ARM toolchain**（`cmake/toolchain/toolchain.linux_arm_gnueabihf_gcc.cmake:17-18`），
   且该 toolchain 硬编码 `/usr/local/arm/gcc-linaro-4.9.4-.../bin/...` 与 `/home/cosmos/...`
   前缀，两条 workflow 均未引用。两条正式 x86_64 toolchain 只有 `-Wall`（Linux 另由
   `cmake/utils.cmake:44` 追加 `-Wno-format`；Windows MinGW 7.3 不满足 `>=8.0.0` 故无此追加）。
5. **警告存量**：Linux CI 最新一轮日志共 **239 条 `warning:` 行** = `Build 3rdparty deps`
   步骤 **228 条**（全是第三方源码，`h264idct_template.c` 145、`svq1enc.c` 12、`dashenc.c` 7、
   `h264_loopfilter.c` 7…）+ 项目构建步骤 **11 条**（4 个文件）；Windows CI 最新一轮共
   **13 条**（3rdparty 走缓存未重编，全是项目测试侧：`HttpMocks.hpp` 11、`test_resample_formats.cpp` 1、
   `doctest.h` 1）；本机 MinGW 7.3.0 对 97 个 TU 做 `-fsyntax-only` 得 11 条 warning 行。
6. **直接加 `-Werror` 的爆炸半径**：
   - 改 toolchain：Linux `Build 3rdparty deps` 用同一个 `toolchain.linux_x86_64_gcc.cmake`
     （`sdk-coverage.yml:76`）→ 先撞第三方 228 条；Windows toolchain 文件在 3rdparty 缓存 key
     的 `hashFiles(...)` 里（`sdk-windows.yml:96`）→ 改它会让缓存 miss，重走冷构建（约 24m）
     且 `setup_windows_env.ps1:182` 用同一 toolchain 编 3rdparty。
   - 仅加在首方（例如根 `CMakeLists.txt` `include(utils.cmake)` 之后、`add_subdirectory(sdk)` 之前）：
     Linux 项目侧现有 11 条 warning 行、Windows 项目侧 13 条行；本机 MinGW 7.3 `-Werror`
     实测 **97 个 TU 中 5 个失败**（均为测试侧：`UnitTestsMain.cpp`、`test_resample_formats.cpp`、
     `test_http_source.cpp`、`test_live_source.cpp`、`LiveSmoke.cpp`），生产代码本机 0 失败。
7. **ctest 15 目标**：注册在 `sdk/test/CMakeLists.txt`（14 个，其中 7 个 legacy + 7 个 UnitTests/分段）
   与 `app/CMakeLists.txt:124`（第 15 个 `sdk_app_ui_tests`）；Linux 经
   `scripts/coverage/run_linux.sh:29` 的 `ctest --test-dir build -R sdk_` 全跑，Windows 经
   `sdk-windows.yml:170` 的 `ctest --test-dir build -R sdk_ -j4` 全跑，15 个名字都以 `sdk_` 开头。
8. **最便宜的插点**：在 `sdk-coverage.yml` 的 `Configure coverage build`（`:88-89`）之后插一步
   `python3 scripts/audit_invariants.py --ctest`；在 `sdk-windows.yml` 的 `Export PATH for later steps`
   （`:131-139`）之后 / `Verify package data tables (PKG-A13)`（`:151-153`）之后插一步
   `python scripts/audit_invariants.py --ctest`（Windows 需加 `PYTHONUTF8=1`）。两端增量均约 **1–2 s**，
   **不需要** `actions/setup-python`（runner 预装 Python：Linux 3.12.3、Windows 3.12.10）。
   若要覆盖只改文档的提交，需要另加轻量 workflow（或把 `doc/**` 加进现有 paths，代价是每篇文档
   改动触发 16m Linux + 5.5m Windows）。

---

## 1. 两条 workflow 的一手事实

### 1.1 步骤清单与实测时长

**`.github/workflows/sdk-coverage.yml`**（job `coverage`，`runs-on: ubuntu-24.04`，
`:58`；`timeout-minutes: 150`，`:60`；concurrency `:52-54`）。
取证 run `49438634374`（2026-12-15，`push` master `c3603f7c3`，整体 `01:29:15→01:45:23Z` = **16m08s**）。
时长来自 `gh run view 49438634374 --json jobs` 的 steps `startedAt/completedAt`：

| # | 步骤（workflow 行） | 时长 | 备注 |
|---|---|---|---|
| 1 | `actions/checkout@v7`（`:62`） | 14 s | 默认 shell bash |
| 2 | `Install coverage tools`（`:64-65`） | 26 s | `sudo apt-get install -y lcov libpulse-dev qtbase5-dev` |
| 3 | `Build 3rdparty deps`（`:67-86`） | 8m36s | **复用** `toolchain.linux_x86_64_gcc.cmake`（`:76`），含 228 条 warning |
| 4 | `Configure coverage build`（`:88-89`） | <1 s | `cmake -S . -B build ... -DENABLE_COVERAGE=ON`，日志 `01:38:33.059→01:38:33.576` |
| 5 | `Build coverage target`（`:91-94`） | 6m30s | `cmake --build build --target coverage`；内部跑 `run_linux.sh`（先 `ctest -R sdk_` 再 lcov/genhtml/阈值） |
| 6 | `Upload coverage HTML`（`:95-100`） | 1 s | artifact `build/coverage/html` |
| 7 | `Report coverage matrix numbers`（`:105-110`） | 2 s | **门禁**（无 `continue-on-error`） |
| 8 | `Report streaming budget instruments (observation only, non-gating)`（`:122-127`） | 16 s | **`continue-on-error: true`（`:123`）** + `|| true` |

最新一轮结果：`100% tests passed, 0 tests failed out of 15`（日志 line 23265）、
`Lines coverage : 80.1%`（line 24077）、`PASS: coverage meets threshold`（line 24079）。
编译器识别：`GNU 13.3.0`（日志 line 1257/1258、22934/22935）；`COMMON_FLAGS` 含
`-O2 -DEXE_NAME=SoundBridge -Wno-format`（line 1272/22949，对应 `cmake/utils.cmake:44`）。

**`.github/workflows/sdk-windows.yml`**（job `windows`，`runs-on: windows-latest`，
`:68`；`timeout-minutes: 150`，`:70`；concurrency `:62-64`）。
取证 run `49438634485`（2026-12-15，`push` master `c3603f7c3`，整体 `01:29:15→01:34:44Z` = **5m29s**，
热缓存；runner 日志 `Operating System: Microsoft Windows Server 2025`）。

| # | 步骤（workflow 行） | 时长 | 备注 |
|---|---|---|---|
| 1 | `actions/checkout@v7`（`:81`） | 31 s | |
| 2 | `Restore 3rdparty dist cache`（`:91-98`） | 6 s | 命中（key 含 `cmake/toolchain/toolchain.windows_x86_64_mingw.cmake`、`scripts/setup_windows_env.ps1` 等，`:96`） |
| 3 | `Setup toolchain (Qt / MinGW / CMake) and 3rdparty`（`:108-125`） | 91 s | `scripts/setup_windows_env.ps1`；缓存命中时 `SkipThirdParty=true`；**脚本 §5 会配置根工程**（`setup_windows_env.ps1:210-220`）→ 日志 line 494 `-- Build files have been written to: .../build` |
| 4 | `Export PATH for later steps`（`:131-139`） | 1 s | 把 MinGW、Qt、`C:\tools\cmake-3.31.6-windows-x86_64\bin` 写入 `GITHUB_PATH`（`:134-138`） |
| 5 | `Drop 3rdparty build tree`（`:142-145`） | skipped | `if: steps.dist.outputs.cache-hit != 'true'` |
| 6 | `Verify package data tables (PKG-A13)`（`:151-153`） | <1 s | 现有「零依赖、约 5 s、放构建之前」的静态检查先例（`:147-150` 注释） |
| 7 | `Build`（`:155-159`） | 1m59s | `cmake --build build --parallel` |
| 8 | `Run SDK tests`（`:167-171`） | 1m11s | `ctest --test-dir build -R sdk_ -j4 --output-on-failure` |
| 9 | `Report coverage matrix numbers`（`:188-198`） | 3 s | **`continue-on-error: true`（`:189`）**，shell bash |
| 10 | `Save 3rdparty dist cache`（`:207-212`） | skipped | `if: (!cancelled()) && steps.setup.outcome == 'success' && steps.dist.outputs.cache-hit != 'true'` |

最新一轮结果：`100% tests passed, 0 tests failed out of 15`（日志 line 769）。

### 1.2 失败语义（哪些步骤会红）

- 失败默认即门禁（无 `continue-on-error`）：除上述两处观测步骤（coverage `:123` 与 windows `:189`）外，
  所有步骤失败都会使 job 失败。
- 现有 `PKG-A13`（Windows）是 gating；`Report coverage matrix numbers` 在 Windows 是
  continue-on-error（注释 `:173-187` 明确与 Linux 侧同名步骤门禁属性不同），Linux 侧该步骤是 gating。
- 无 `if: always()` 步骤；前置步骤失败后后续步骤默认跳过（Windows 的 `Save cache` 用
  `!cancelled()` 是特例）。
- `timeout-minutes: 150` 是唯一硬墙：Linux 最新 16m08s（约 11% 预算），Windows 热 5m29s
  （冷缓存注释 24m05s，均远低于 150m）。

### 1.3 `paths` 触发过滤（push/master 与 pull_request 共用同一套清单）

两份 workflow 的事件结构相同：`push.branches: [master]` + `pull_request` + `workflow_dispatch`，
带 `paths` 过滤。逐项对照：

| 路径 | `sdk-coverage.yml`（push `:10-30` / PR `:32-49`） | `sdk-windows.yml`（push `:20-40` / PR `:42-59`） |
|---|---|---|
| `CMakeLists.txt` | 有（`:11`/`:33`） | 有（`:21`/`:43`） |
| `cmake/**` | 有 | 有 |
| `app/**` | 有 | 有 |
| `scripts/**` | **有（`:14`/`:36`）** | **有（`:24`/`:46`）** |
| `sdk/**` | 有 | 有 |
| 自身 workflow 文件 | `.github/workflows/sdk-coverage.yml` | `.github/workflows/sdk-windows.yml` |
| `.github/workflows/release-windows.yml` | 有（`:19`/`:36` 注释说明 G3 陷阱） | 有（`:29`/`:49`） |
| `VERSION` / `THIRD-PARTY-NOTICES.txt` / `licenses/**` / `installer/**` | 有（`:24-30` 等） | 有（`:34-40` 等） |
| `doc/**` | **没有** | **没有** |
| `docs/**` | **没有** | **没有** |
| 另一条 workflow 文件 | 不包含 `sdk-windows.yml` | 不包含 `sdk-coverage.yml` |

一手实证：纯文档提交 `14de623c5`（`docs(spec): 列表视图能力落成规格（搜索 / 排序 / 重排）`，
只改 `doc/app-ui-spec.md`、`doc/player-state-contract.md`、`docs/adr/0018-...`、
`docs/research/list-view-filter-facts.md`，571 insertions）→ `gh run list --commit 14de623c5`
返回 `[]`。**推断**：`audit_invariants.py` 读取的 3 份规格（`doc/app-ui-spec.md`、
`doc/player-state-contract.md`、`doc/error-and-instrumentation-spec.md`，见脚本 `:31-37`、
`:275-283`）若只在文档提交里被改坏，现有两条 workflow 不会被触发，审计也就不会跑；
反之改 `scripts/**`、`sdk/**`、`app/**` 等会触发。

### 1.4 Python 可用性

| 环境 | 证据 | 结论 |
|---|---|---|
| Linux `ubuntu-24.04` runner | 日志 line 17 `Image: ubuntu-24.04`；`gh api repos/actions/runner-images/contents/images/ubuntu/Ubuntu2404-Readme.md` 列出 `Python 3.12.3`、包表 `python-is-python3` | 预装 Python 3；`python3` 可用（`python` 也可能由 `python-is-python3` 提供，**推断**，未在该 run 里执行过 Python 命令） |
| Windows `windows-latest` runner | 日志 line 11-12 `Operating System: Microsoft Windows Server 2025`；日志 line 292/342 `aqtinstall(aqt) v3.3.0 on Python 3.12.10 [CPython MSC v.1943 64 bit (AMD64)]`（由 `scripts/setup_windows_env.ps1:106/139/148` 调用 `python`）；Windows2025 README 列出 `Python 3.12.10`；脚本注释 `:24` 声明需要 Python 3.9+ | 预装 Python 3.12.10，`python` 在 PATH 可用（本 run 的 Setup 步骤已实际用 `python` 跑通） |
| 本机 Windows | `python --version` → `Python 3.13.14` | 本机实测运行脚本用 |

**Windows 输出编码坑（已在本机复现）**：`PYTHONIOENCODING=cp1252 python scripts/audit_invariants.py >/dev/null`
会使脚本在 `print("终态不变量核验")` 处 `UnicodeEncodeError` 以致 exit 1（traceback 在
`scripts/audit_invariants.py:564`）。**推断**：GitHub Windows runner 默认管道编码若为 cp1252，
直接运行中文输出脚本会假红；插步骤时应显式加 `env: PYTHONUTF8: 1`（或 `PYTHONIOENCODING: utf-8`）。
本机在 bash 下默认 UTF-8 则正常 exit 0。

---

## 2. `scripts/audit_invariants.py` 的事实

### 2.1 11 个审计函数 + 可选 `--ctest`

脚本前缀注释 `:9-13` 声明设计约束：不引入第二真相源（期望值从文档/源码读）、只读、纯标准库、
`--ctest` 可选（需要已配置 `build/`，只跑 `ctest -N`）。实际导入的标准库见 `:22-27`：
`argparse, os, re, subprocess, sys, pathlib`，**没有任何第三方包**。

| 函数 | 定义行 | 读取对象 | 本机耗时（ms，含 import 后调用） | 本次 master 观测输出（notes 摘要） |
|---|---|---|---|---|
| `audit_criteria` | `:90` | `doc/app-ui-spec.md` §9.7.2 表 + 最新计数陈述 | 4.67 | 115 = 102/10/3；出处 `doc/app-ui-spec.md:1896` |
| `audit_anchors` | `:164` | `app/tests/AppUiTests.cpp` `kAnchors` | 1.23 | 39 |
| `audit_command_port` | `:176` | `app/playerport.h` `virtual` 行 | 0.33 | 22 |
| `audit_abi` | `:184` | `sdk/include/soundbridge/version.h` | 0.21 | 2 |
| `audit_app_ui_ports` | `:192` | `app/playerport.h` `AppUiPorts` | 0.19 | 4 |
| `audit_formats` | `:208` | `ExtractorFactory.cpp` / `ExtractorHelper.hpp` / `test_media_coverage.cpp` | 0.92 | 19 / 18 / 24 行 18 扩展名；差额 `['.m3u8']` |
| `audit_error_text` | `:336` | `sdk/ErrorCode.hpp`、`app/playercontroller.cpp` | 0.79 | case 集合 14、无 `default:`、不借 `GetErrorInfo` |
| `audit_unreported_codes` | `:371` | `doc/player-state-contract.md` + `os.walk(sdk)`（排除 3rdparty/test，`:390-391`） | **211.46** | 3 码零新增引用 |
| `audit_trace_guard` | `:425` | `sdk/MusicPlayer.cpp` 三个函数体 | 0.35 | 3 项全「是」 |
| `audit_error_codes` | `:449` | `error.h` / `ErrorCode.hpp/.cpp` | 2.33 | 14 对齐；GetErrorInfo 14；3 个兄弟枚举 8/4/5 |
| `audit_metrics` | `:486` | `doc/error-and-instrumentation-spec.md` 表 + `os.walk(sdk)` | 18.44 | 6 指标；type 一致；LogMetric 字段顺序 |
| `audit_ctest`（可选） | `:258` | `ROOT/build` + `subprocess.run(["ctest","-N"], cwd=build)`（`:263-265`） | 随进程，约 +0.5 s | `ctest 目标: 15` |

整进程实测（本机 Windows，bash `time`）：
- `python scripts/audit_invariants.py` → **0.458 s**，exit 0，末尾「全部一致」；
- `python scripts/audit_invariants.py --ctest` → **0.996 s**，exit 0，末尾 `[ok] ctest 目标: 15`。
耗时结构（推断，按上表）：约一半是 `audit_unreported_codes` 的 `os.walk(sdk)`；在 CI runner 上
文件数相同，量级应相同（未在 runner 单独计时）。

### 2.2 `--ctest` 的前置条件与失败语义（脚本 `:258-270`、`:561-562`）

- 先看 `ROOT/build` 是否为目录（`:259-261`）：**不存在 → 只追加 `[skip] ctest：build/ 不存在` 并照常
  exit 0**（不算失败）。
- 目录存在则执行 `ctest -N`（`cwd=build`），必须从 stdout+stderr 匹配 `Total Tests: N`；
  匹配不到 → `failures.append("  [FAIL] ctest -N 未给出 Total Tests（build/ 是否已配置？）")`（`:266-268`），
  最终 exit 1。故「`build/` 目录存在但未配置」会红；`ctest` 必须在 PATH 上。
- 其余 11 个审计不依赖 `build/`，只读仓库文件；`main()` 依次调用 11 个后按 `--ctest` 决定是否调
  `audit_ctest()`（`:550-562`）；有 failures 返回 1（`:573`），否则 0（`:575`）。

**当前 master 全绿证据**：2026-12-16 本机 Windows（Python 3.13.14）运行 `python scripts/audit_invariants.py --ctest`：
输出「终态不变量核验」+ 上表全部 `[ok]` + `[ok] ctest 目标: 15` + 「全部一致」，exit 0。
同一命令 `ctest --test-dir build -N` 直接输出 15 个测试（均为 `sdk_*`，见 §4）。
**推断**：Linux / Windows CI 的 fresh checkout 与本地同一组 tracked 文件，脚本只用标准库且
路径由 `Path(__file__).resolve().parent.parent` 推导（`:29`），因此 checkout 后可直接运行；
Linux 侧与 Windows 侧唯一需要额外准备的是 `--ctest` 的已配置 `build/` 和 PATH 上的 `ctest`。

### 2.3 在你的 workflow 里现成可用性

- Linux（`sdk-coverage.yml`）：`Configure coverage build`（`:88-89`）之后 `build/` 已由 CMake 配置
  （日志 line 22921 起、`-- The C compiler identification is GNU 13.3.0`），`ctest` 已随 runner 的
  CMake 存在（`run_linux.sh:29` 直接调用 `ctest` 且上一轮 15/15 通过可证）；`python3` 预装。
  → 在 `:89` 与 `:91` 之间插 `--ctest` 步骤时，两个前置都满足，且脚本不需要任何构建产物
  （`ctest -N` 只读 `CTestTestfile.cmake`）。
- Windows（`sdk-windows.yml`）：`build/` 在 Setup 步骤（`:108-125`）内由
  `scripts/setup_windows_env.ps1:210-220` 配置完成（日志 line 494 可证）；`ctest.exe` 在
  `Export PATH for later steps`（`:131-139`）中随 `C:\tools\cmake-3.31.6-windows-x86_64\bin`
  进入 `GITHUB_PATH`（`:134-138`）；`python` 预装且有 Setup 实际使用证据（§1.4）。
  → 在 `Export PATH` 之后插步骤即可 `--ctest`；若放在 Export PATH 之前，依赖 runner 默认 PATH
  上的 cmake/ctest 版本（`sdk-windows.yml:76-77` 提示 runner 自带可能为 CMake 4.x），不推荐。

---

## 3. 编译器警告存量

### 3.1 两套正式 toolchain 的警告选项（+ 项目级追加）

| Toolchain / 文件 | 警告相关原句 | 事实 |
|---|---|---|
| Windows x86_64 MinGW | `toolchain.windows_x86_64_mingw.cmake:30-31`：`set(CMAKE_C_FLAGS "-Wall")` / `set(CMAKE_CXX_FLAGS "-Wall")` | 直接覆盖为仅 `-Wall`；无 `-Wextra`、无 `-Werror` |
| Linux x86_64 GCC | `toolchain.linux_x86_64_gcc.cmake:17-18`：`set(CMAKE_C_FLAGS "-Wall")` / `set(CMAKE_CXX_FLAGS "-Wall")` | 同上；另有 `:10` `CMAKE_EXPORT_COMPILE_COMMANDS ON` |
| Linux ARM gnueabihf | `toolchain.linux_arm_gnueabihf_gcc.cmake:17-18`：`set(CMAKE_C_FLAGS "-Werror ")` / `set(CMAKE_CXX_FLAGS "-Werror")` | 只有 `-Werror`（没有 `-Wall`）；不在 CI，原因见 §3.4 |
| 项目公共追加 | `cmake/utils.cmake:41-44`：`if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS "8.0.0")` 仅 `message(WARNING ...)`，否则 `set(COMMON_FLAGS "${COMMON_FLAGS} -Wno-format")`；`:35/37` Debug `-O2 -DEXE_NAME=SoundBridge` / 其他 `-O3 ...`；`:48-49` 追加到 `CMAKE_C_FLAGS/CXX_FLAGS` | 该文件被根 `CMakeLists.txt:5` 与 `sdk/3rdparty/CMakeLists.txt:5` 双方 include；Linux GCC 13.3 有 `-Wno-format`（日志 line 1272/22949），本机 MinGW 7.3 无（compile_commands 命令为 `-Wall -O2 -DEXE_NAME=SoundBridge -g -std=gnu++11`） |
| Linux CI coverage 追加 | `CMakeLists.txt:14-19` `if(ENABLE_COVERAGE AND ... Linux)` 追加 `--coverage -fprofile-arcs -ftest-coverage` | 仅 Linux coverage workflow 传入 `-DENABLE_COVERAGE=ON`（`sdk-coverage.yml:89`） |

### 3.2 Linux CI 构建日志里的 `-Wall` warning（run `49438634374`，GCC 13.3.0）

统计口径：`gh run view 49438634374 --log` 中匹配 `file:line(:col): warning:` 的行数（包含
`warning:   ... [-Wreorder]` 这类续行；因此「条数」是日志行数，不是去重诊断数）。

- **总计 239 行**；按 step 切分（日志行号边界来自 `##[group]Run ...`）：
  - `Build 3rdparty deps`（日志 lines 1227–22920）：**228 行**，全部来自第三方源码：
    - 按类别：`-Warray-bounds=` 132、`-Warray-parameter=` 31、`-Wformat-truncation=` 20、
      `-Wstringop-overread` 13、`-Wstringop-overflow=` 9、`-Wpessimizing-move` 5、
      `-Wuninitialized` 4、`-Wmisleading-indentation` 4、`-Waggressive-loop-optimizations` 2、
      `-Wstringop-truncation` 2、`-Wdeprecated-declarations` 2、`-Wdiscarded-qualifiers` 2、
      `-Wmaybe-uninitialized` 2。
    - 按文件 Top：`h264idct_template.c` 145、`svq1enc.c` 12、`dashenc.c` 7、
      `h264_loopfilter.c` 7、`sinkhandle.hpp` 5、`wchar_from_mb.hpp` 4、
      `smoothstreamingenc.c` 4、`aacps.c` 4、`hevcdec.c` 4、`jrevdct.c` 4、`block.c` 3…
      （FFmpeg 4.4.4 / Boost / vorbis / g3log 等第三方，非本仓库业务代码）。
  - `Build coverage target`（日志 lines 23058–24080，项目 15 个目标 + AppUiTests 构建）：**11 行**：
    - `sdk/extractor/HttpSource.cpp`：2 行 `-Wunused-function`（`:33` `wsaMutex()`、`:39` `wsaRefCount()`，
      均为非 Windows 下未用的匿名命名空间函数；Linux 专属出现）。
    - `sdk/test/mocks/HttpMocks.hpp`：7 行 = 2 组 `-Wreorder`（`Config()` 初始化顺序，`:286/:283/:287`
      各 3 行）+ 1 行 `-Wunused-function`（`:859` `waitForHangReady`）。
    - `sdk/test/unit/test_resample_formats.cpp`：1 行 `-Wunused-variable`（`:52` `result`）。
    - `sdk/test/thirdparty/doctest/doctest.h`：1 行 `warning: "CHECK" redefined`（`:2969`）。
    - 生产代码（排除 test/doctest/HttpSource 两行）**0 行**。

### 3.3 Windows CI 与本地 MinGW 7.3.0 的警告

**CI 日志（run `49438634485`，`Build` steps 日志 lines 529–724）：13 行 warning**，
因为 3rdparty 命中缓存未重编，13 行全部是项目侧：
- `-Wreorder` 9 行（`Config()` 初始化顺序，`HttpMocks.hpp:283/286/287`，3 组×3 行）
- `-Wunused-function` 2 行（`HttpMocks.hpp:859` `waitForHangReady`）
- `-Wunused-variable` 1 行（`test_resample_formats.cpp:52` `result`）
- 宏重定义 1 行（`doctest.h:2969` `"CHECK" redefined`）
按文件：`HttpMocks.hpp` 11、`test_resample_formats.cpp` 1、`doctest.h` 1。
（其他 4 行 `warning` 是 Node deprecation / CMake 配置警告，不属于编译器 `-Wall`，未计入。）

**本机 Windows 复测（2026-12-16）**：`build/CMakeCache.txt` 为 MinGW Makefiles、`CMAKE_BUILD_TYPE=Debug`，
`build/compile_commands.json` 有 97 个 `.cpp` 编译条目（g++ 7.3.0，`D:\Qt\Tools\mingw730_64\bin\g++.exe`）。
对每个条目把 `-o <obj> -c` 替换为 `-fsyntax-only` 重跑（不改任何文件），结果：
- 97/97 exit 0，**11 行 warning**：`-Wreorder` 9（`HttpMocks.hpp`，3 组）、
  `-Wunused-variable` 1（`test_resample_formats.cpp:52`）、`"CHECK" redefined` 1（`doctest.h:2969`）。
  生产代码（`sdk/*.cpp` 与 `app/**`）0 条。
- 与 CI Windows 13 行的差异：本地未复现 `waitForHangReady` 的 2 行 `-Wunused-function`（方法差异：
  本地 `-fsyntax-only` 复测；CI 为真实 `cmake --build`）。不影响「警告只在测试/头文件」的结论。

### 3.4 若加 `-Werror`（或子集）的爆炸半径

1. **加在两套 x86_64 toolchain 的 `-Wall` 旁边（不推荐）**：
   - Linux：`sdk-coverage.yml:72-76` 用 `toolchain.linux_x86_64_gcc.cmake` 配置
     `sdk/3rdparty`，所以 `-Werror` 会同时作用于第三方构建 → 现有 **228 行第三方警告**
     （vorbis / FFmpeg / Boost / g3log 等，如 `-Warray-bounds`、`-Wformat-truncation`）会先把
     `Build 3rdparty deps` 搞红。项目侧还会再撞 11 行（见 §3.2）。
   - Windows：`toolchain.windows_x86_64_mingw.cmake` 是 `sdk-windows.yml:96` 3rdparty 缓存 key
     的 `hashFiles(...)` 输入之一；改动它 → **缓存失效**、`sdk-windows.yml:119-124` 走
     `SkipThirdParty` 不传、`setup_windows_env.ps1:170-192` 用同一 toolchain 从源码编 3rdparty
     （脚本 `:172` 自述首次约 40~70 分钟；workflow 注释 `sdk-windows.yml:8` 记冷缓存一轮约 24m05s）。
     即便缓存不失效，项目侧也会撞 13 行（§3.3）。
2. **只限首方代码（可行形态）**：把 `-Werror` 放到根 `CMakeLists.txt`（`CMakeLists.txt:5` `include(utils.cmake)`
   之后、`:49` `add_subdirectory(sdk)` 之前，如 `add_compile_options(-Werror)`），不改 toolchain、
   不影响 3rdparty 独立配置、不动 Windows 缓存 key。但会立即遇到现有警告：
   - Linux 项目侧 11 行（`HttpSource.cpp` 2 + `HttpMocks.hpp` 7 + `test_resample_formats.cpp` 1 +
     `doctest.h` 1）；
   - Windows 项目侧 13 行（`HttpMocks.hpp` 11 + `test_resample_formats.cpp` 1 + `doctest.h` 1）。
   - 本机 MinGW 7.3.0 对 97 个 TU 追加 `-Werror` 的实测：**5 个 TU 失败**（5 个全部为测试侧文件，
     生产代码 0 失败）：
     - `sdk/test/unit/UnitTestsMain.cpp`（`doctest.h:2969` `"CHECK" redefined`）
     - `sdk/test/unit/test_resample_formats.cpp`（`:52` unused variable）
     - `sdk/test/unit/test_http_source.cpp`（`HttpMocks.hpp` reorder ×3 行）
     - `sdk/test/unit/test_live_source.cpp`（`HttpMocks.hpp` reorder ×3 行）
     - `sdk/test/LiveSmoke.cpp`（`HttpMocks.hpp` reorder ×3 行；注：`LiveSmoke` 不在 coverage
       目标依赖里，Linux coverage 只编 `coverage` 依赖，所以 Linux 侧失败 TU 集合会少 `LiveSmoke`，
       但因 GCC 13 还多 `HttpSource.cpp` 2 行 unused-function，预计仍会红；Linux 侧未实跑 `-Werror`，
       这是**推断**）。
   - 若只选子集：例如只 `-Werror=switch` / `-Werror=return-type` 当前首方 0 条告警（见上，
     `-Wall` 类现有告警是 reorder/unused-function/unused-variable/宏重定义），不会炸现有构建；
     但覆盖的是新告警类别，对当前存量无效，需先修存量或仅门禁特定类别。
3. **ARM toolchain 为何不在 CI 跑**：
   - `toolchain.linux_arm_gnueabihf_gcc.cmake:13-14` 把编译器写死为
     `/usr/local/arm/gcc-linaro-4.9.4-2017.01-x86_64_arm-linux-gnueabihf/bin/arm-linux-gnueabihf-gcc/g++`，
     `:20-21` 把 `CMAKE_PREFIX_PATH` 指向 `/home/cosmos/workspace/imx6ull_alientek/nfs/rootfs/usr`
     与 `.../usr/qt5`；这些都是开发者本机路径，GitHub runner 上不存在。
   - 两条 workflow 只传入 `toolchain.linux_x86_64_gcc.cmake`（`sdk-coverage.yml:76/89`）与
     `toolchain.windows_x86_64_mingw.cmake`（`sdk-windows.yml` 经 `setup_windows_env.ps1:184/218`），
     没有任何 ARM job/矩阵；仓库内唯一引用在 `README.md:82-87` 的嵌入式 Linux 手工构建段落。
   - 该 toolchain 的 flags 只有 `-Werror` 没有 `-Wall`（`:17-18`），不能当作 Linux x86 的 `-Wall -Werror`
     先例。

---

## 4. 现有 ctest 15 目标与两条 workflow 的对应

本地 `ctest --test-dir build -N` 输出（与 `--ctest` 的 `Total Tests: 15` 一致）：

| # | 名称 | 注册处 | 备注 |
|---|---|---|---|
| 1 | `sdk_core_tests` | `sdk/test/CMakeLists.txt:77` | TestSdkSuite，TIMEOUT 1500（`:84`） |
| 2 | `sdk_resample_tests` | `:86` | TestSdkSuite，TIMEOUT 1500 |
| 3 | `sdk_decode_tests` | `:95` | TestSdkSuite，TIMEOUT 1500 |
| 4 | `sdk_player_tests` | `:104` | TestSdkSuite，TIMEOUT 1500 |
| 5 | `sdk_extractor_iso_tests` | `:117` | TestSdkSuite，TIMEOUT 1500（替代旧 `sdk_all_tests`） |
| 6 | `sdk_media_smoke` | `:127` | TestSdkSuite，TIMEOUT 1500 |
| 7 | `sdk_extractor_spec_tests` | `:136` | TestSdkSuite，TIMEOUT 1500 |
| 8 | `sdk_unit_tests` | `:230` | UnitTests，TIMEOUT 180（`:239`） |
| 9–12 | `sdk_badinput_rejection_tests` / `sdk_badinput_frames_tests` / `sdk_badinput_duration_tests` / `sdk_badinput_tags_tests` | `:246-256` foreach | 四段坏输入，TIMEOUT 60（`:256`） |
| 13 | `sdk_streaming_tests` | `:259` | UnitTests，TIMEOUT 180 |
| 14 | `sdk_interaction_tests` | `:270` | UnitTests，TIMEOUT 180 |
| 15 | `sdk_app_ui_tests` | `app/CMakeLists.txt:124` | AppUiTests，TIMEOUT 120（`:127`）；Qt offscreen + dummy 音频 |

- 两条 workflow 都按 `sdk_` 投影全选这 15 个：Linux 在 `coverage` 目标的
  `scripts/coverage/run_linux.sh:29` `ctest --test-dir "${BUILD_DIR}" -R sdk_ --output-on-failure`；
  Windows 在 `sdk-windows.yml:170` `ctest --test-dir build -R sdk_ -j4 --output-on-failure`。
  `LiveSmoke` 明确**不注册 add_test**（`sdk/test/CMakeLists.txt:283-286` 注释），不计入 15。
- `audit_invariants.py --ctest` 只核对 `Total Tests` 数字 = 15，不核对 15 个名字，也不执行用例；
  两条 workflow 均未调用该脚本（仓库 tracked 文件里 workflow/CMake 无 `audit_invariants` 引用；
  本机 `python scripts/audit_invariants.py --ctest` 输出 `[ok] ctest 目标: 15`）。
- Linux 的 coverage 目标构建依赖 `TestSdkSuite UnitTests`（`sdk/test/CMakeLists.txt:320-325`）并
  在 coverage workflow 下补挂 `AppUiTests`（`app/CMakeLists.txt:133-135`）；Windows 的
  `cmake --build build --parallel` 还会构建 `LiveSmoke`（`sdk/test/CMakeLists.txt:288`，未设
  `EXCLUDE_FROM_ALL`）。

---

## 5. 可落地候选插入点与代价估算

| 候选 | 位置 / 命令 | 增量耗时 | 额外依赖 | 失败面 / 备注 |
|---|---|---|---|---|
| **A. Linux 现有 workflow 插步（推荐先做）** | `sdk-coverage.yml` 在 `Configure coverage build`（`:88-89`）之后、`Build coverage target`（`:91`）之前，加 step：`run: python3 scripts/audit_invariants.py --ctest` | 实测脚本 1.0 s（本机 Windows；Linux 同量级） | 无（runner 预装 Python 3.12.3 与 ctest；`build/` 此时已配置） | 默认 gating（无 continue-on-error），11 项 + ctest 数不过就红；放在 6m30s 构建之前可快速失败。只在现有 paths 触发时运行，`doc/**` only 仍不跑。 |
| **B. Windows 现有 workflow 插步（推荐先做）** | `sdk-windows.yml` 在 `Export PATH for later steps`（`:131-139`）之后、现有 `Verify package data tables (PKG-A13)`（`:151-153`）之后 / `Build`（`:155`）之前，加 step（`shell: pwsh`）：`python scripts/audit_invariants.py --ctest`，并设 `env: PYTHONUTF8: 1`，随后 `if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }`（与 `:159/:171` 同风格） | 实测 1.0 s（本机，另加 pwsh 启动） | 无（Windows runner 预装 Python 3.12.10 且 Setup 已用 `python`；`build/` 已由 setup 配置；ctest 已在 Export PATH 中） | 默认 gating；已有 `PKG-A13` 是「构建前静态检查」先例（`:147-150`）。必须加 `PYTHONUTF8=1` 否则有 cp1252 打印假红风险（§1.4）。 |
| **C. 独立轻量 workflow（覆盖文档改动）** | 新 workflow（如 `.github/workflows/invariants.yml`），`on: push/pull_request paths` 纳入 `doc/**`、`docs/**`、`app/**`、`sdk/**`、`scripts/**`、`cmake/**`、`VERSION`、自身；`ubuntu-24.04` 上 checkout 后 `python3 scripts/audit_invariants.py`（不带 `--ctest`，不需 build） | runner 启动 + checkout ~20–40 s + 脚本 ~0.5 s（未在 runner 实跑，按 checkout 14 s 量级估） | 无额外包；不建 build 则 `--ctest` 只能 `[skip]`，ctest 15 检查留给 A/B | 能抓住只改规格（`doc/**`）导致的审计红；代价是新增第三个 check/workflow 与其 paths 维护。若把 `doc/**` 直接塞进现有两条 workflow，则每次文档改动都会触发 16m + 5.5m 的全量构建，代价大得多。 |
| **D. 编译器警告守卫（首方 `-Werror`）** | 根 `CMakeLists.txt` 在 `:5 include(utils.cmake)` 之后、`:49 add_subdirectory(sdk)` 之前加 `add_compile_options(-Werror)`（或仅对选定 target 设 `-Werror` / `-Werror=<subset>`）；**不要改两个 toolchain 文件** | 0 s（仅编译选项，无新 step；可能略微增加编译器负担，可忽略） | 无 | 需先清存量：Linux 项目侧 11 行（4 文件）、Windows 项目侧 13 行（3 文件）；本机 MinGW `-Werror` 实测 5/97 TU 失败（全是测试侧，`HttpMocks.hpp` reorder、`waitForHangReady` unused、`test_resample_formats.cpp` unused var、doctest `CHECK` redefined；Linux 另多 `HttpSource.cpp` 2 个非 Windows 平台未用函数）。改 toolchain 会撞第三方 228 行并毁 Windows 3rdparty 缓存 key（§3.4）。GCC 13 与 MinGW 7.3 差异会使两端警告集合不完全相同（如 `-Wno-format` 只在 Linux 追加）。 |
| **E. 先观测后门禁（可选过渡）** | 同 A/B 位置但 `continue-on-error: true`（参照 `sdk-coverage.yml:123` / `sdk-windows.yml:189` 的观测做法） | 1–2 s | 同上 | 不阻塞 PR，只把审计结果/失败留在日志；不能作为门禁。 |

**补充事实（对代价判断有用）**：
- `sdk-windows.yml:96` 与 `release-windows.yml:133/189` 的 3rdparty 缓存 key 都包含
  `cmake/toolchain/toolchain.windows_x86_64_mingw.cmake` 与 `scripts/setup_windows_env.ps1`；
  动这两个文件会触发 Windows 冷缓存（注释值约 24 分钟；脚本自述 3rdparty 首次 40~70 分钟）。
  根 `CMakeLists.txt`、`cmake/utils.cmake` 不在该缓存 key 内，但 `utils.cmake` 被
  `sdk/3rdparty/CMakeLists.txt:5` include，若在 utils 里加 `-Werror`，缓存 miss 时第三方也会中招。
- Linux `sdk-coverage.yml` 未缓存 3rdparty，每次 `Build 3rdparty deps` 重编（最新一轮 8m36s，
  占整轮 16m08s 的约 53%）；把审计步骤放在 `Configure coverage build` 之后不会影响它。
- Linux 侧 `Report coverage matrix numbers` 是 gating，Windows 同名步骤是 `continue-on-error`
  （`sdk-windows.yml:185-187` 注释），两条 workflow 的门禁范围本身不完全对称。
- 两条 workflow 都在 `concurrency` 中 `cancel-in-progress: true`；新增快速失败的审计步骤
  可在重复 push 时随整条 run 被取消，不额外占用配额。

---

## 6. 事实 / 推断分界与未验证项

**已实测（本机或 CI 日志/命令直接输出）**
- 两条 workflow 的行号、paths、步骤表与 step 时长（§1）；最新 run id / 结果 / 日志行号（§1–§4 内文）。
- 纯 doc 提交 `14de623c5` 无 CI run（`gh run list --commit 14de623c5` → `[]`）。
- `audit_invariants.py` 11 函数 + 可选 `--ctest` 的本机耗时与全绿输出；`PYTHONIOENCODING=cp1252`
  下 exit 1；本机 `ctest -N` 15 个名字。
- Linux CI 日志 239 条 warning 行（228 + 11）及类别/文件分布；Windows CI 日志 13 条及类别/文件。
- 本机 MinGW 7.3.0 97 TU 的 `-fsyntax-only` 11 条 warning；追加 `-Werror` 后 5 个 TU 失败及具体
  诊断（`doctest.h:2969`、`test_resample_formats.cpp:52`、`HttpMocks.hpp:286/283/287`）。
- runner-images README 中的 Python 版本条目；Windows 日志中 `aqtinstall` 的 Python 3.12.10 行。

**推断 / 未在 CI 实跑**
- Linux `ubuntu-24.04` 上 `python3` 命令在本 repo 的 workflow 里尚未被实际调用过（仅 runner 镜像
  README 列出 Python 3.12.3 与 `python-is-python3`）；Windows runner 上 `PYTHONUTF8=1` 的必要性
  是从本机 cp1252 复现推出的，未在 GH runner 上直接跑该步骤。
- Linux 若加首方 `-Werror` 的确切失败 TU 集合未在 Linux runner 实跑（由 warning 位置推断：
  `HttpSource.cpp` + 测试 TUs；`LiveSmoke` 不在 coverage 目标依赖，Windows 本机 5 个失败 TU 中含它）。
- Windows 冷缓存（3rdparty 源码构建）在 MinGW `-Werror` 下的警告/失败情况未测。
- 分支保护是否要求 check 名称、以及 `docs/research/` 新增文件是否应受 paths 触发，需由仓库
  设置/裁决票确认（本次未查 GitHub branch protection API）。

---

## 7. 证据索引（可复跑）

- 配置/源码：
  - `.github/workflows/sdk-coverage.yml`（`:10-49` paths、`:52-54` concurrency、`:60` timeout、
    `:62-127` steps）
  - `.github/workflows/sdk-windows.yml`（`:20-59` paths、`:62-64`、`:70`、`:81-212` steps、`:96` cache key）
  - `cmake/toolchain/toolchain.linux_x86_64_gcc.cmake:10,17-18`；
    `cmake/toolchain/toolchain.windows_x86_64_mingw.cmake:30-31`；
    `cmake/toolchain/toolchain.linux_arm_gnueabihf_gcc.cmake:13-21`
  - `cmake/utils.cmake:1-2,35-49`；`CMakeLists.txt:5,12-19,25-34,49-51`；
    `sdk/3rdparty/CMakeLists.txt:5`；`sdk/test/CMakeLists.txt:77-143,230-280,288,320-325`；
    `app/CMakeLists.txt:117-135`；`scripts/coverage/run_linux.sh:17,29`；
    `scripts/setup_windows_env.ps1:24,106,139,148,170-192,210-220`
  - `scripts/audit_invariants.py:9-13,22-37,90,164,176,184,192,208,258-270,275-283,336,371,425,449,486,545-575`
- CI 运行（只读拉取）：
  - `gh run list --workflow=sdk-coverage.yml --limit 8 --json ...` / `--workflow=sdk-windows.yml`
  - `gh run view 49438634374 --log`（coverage，日志行号引用见上）与 `--json jobs`
  - `gh run view 49438634485 --log`（windows）与 `--json jobs`
  - `gh run list --commit 14de623c5 --json ...`（返回 `[]`）
- 本机复跑：
  - `python scripts/audit_invariants.py`；`python scripts/audit_invariants.py --ctest`；
    `ctest --test-dir build -N`
  - `PYTHONIOENCODING=cp1252 python scripts/audit_invariants.py >/dev/null`（exit 1，traceback 在 :564）
  - 用 `build/compile_commands.json`（97 个 .cpp，MinGW 7.3.0）逐条改为 `-fsyntax-only`
    （临时脚本在 `.workbuddy/tmp/`，未入库），再逐条追加 `-Werror` 统计失败 TU。
