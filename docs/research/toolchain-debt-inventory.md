# 工具链债务底盘盘点（脚本 · cmake 打包 · workflows · installer）

> 研究快照（票 #629，地图 #628）。时点：`master @ c169bb86c`（2026-12-18），工作树干净。
> 范围：`scripts/**`、`cmake/**`（`#628` 锁定不动的 `cmake/toolchain/**` 与 `cmake/utils.cmake` 仅为引用面列出）、`.github/workflows/**`、`installer/**`、根 `CMakeLists.txt` 的打包/测试接线。
> 方法：只读源码/规格/测试/git 历史/issue 评论；除只读的 `python scripts/audit_invariants.py --ctest` 与 `ctest -N` 外未执行构建。**本文件只记事实、差异、选项与证据，不做裁决**；行号均为上述时点，优先给符号/键名。

---

## 1. 盘点与引用矩阵

### 1.1 `scripts/**`（11 个被跟踪文件；`scripts/__pycache__/*.pyc` 为本地未跟踪产物）

| 文件 | 行数 | 职责 | 运行时机 | 被谁引用（时点行号） |
|---|---:|---|---|---|
| `scripts/audit_invariants.py` | 768 | 静态不变量审计（13 项：判据/锚点/命令口/ABI/AppUiPorts/格式三清单/覆盖率门禁两源/错误码与文案/未上报码/trace 守卫/指标/`--ctest` 属性；另有 `audit_ctest()` 目标数） | PR CI + master push：`sdk-coverage`（带 `--ctest`，gating）、`sdk-windows`（带 `--ctest`，gating）；`invariants`（PR 无条件 / push paths，不带 `--ctest`）；本地手动 | `sdk-coverage.yml:94-95`；`sdk-windows.yml:158-164`；`invariants.yml:44-45`；`AGENTS.md:87-90,105-107`；`doc/test-integrity-spec.md:304,316`；`docs/research/*` 多份 |
| `scripts/audit_src_deps.py` | 218 | 离线核对「上游 tarball + diff == 构建树」（`#359` / §6.3 源码归档闭环）；`EXPECTED_ADDED={'build.sh','build_linux_arm.sh'}` | 无 CI、无 CMake；仅发布/升依赖前手动 | `doc/distribution-spec.md:357-369`（复核入口 `:368`）；自身 docstring `:22-33`；无 README/AGENTS/workflow 引用 |
| `scripts/coverage/run_linux.sh` | 95 | Linux 覆盖率跑测 + lcov/genhtml + 行长覆盖门禁，`MIN_PERCENT` 默认 33（`:17`） | CMake `coverage` target（Linux，`sdk/test/CMakeLists.txt:327`，传 `SB_BUILD_DIR` / `SB_COVERAGE_MIN_PERCENT=33`）；由 `sdk-coverage.yml:97-98` 触发 | `sdk/test/CMakeLists.txt:327`；`scripts/audit_invariants.py:40,303-330`（`audit_coverage_gate` 读 `:17` 的 `SB_COVERAGE_MIN_PERCENT:-(\d+)`）；`AGENTS.md:93`；`doc/test-integrity-spec.md:276,284,304,350`；`docs/adr/0017-...md:13,22`；`scripts/setup_linux_env.sh:96` |
| `scripts/metrics_report.py` | 254 | 离线聚合 `metric=` 日志行（`--by name/traceId`、`--json`、`--all-fields`），无门禁、不接 CI | 仅本机手动 | `doc/observability-contract.md:359`；`doc/error-and-instrumentation-spec.md:27,145-150`；无 README/AGENTS/workflow/CMake 引用 |
| `scripts/run_player.ps1` | 108 | Windows 开发态启动器：拼 PATH 后 `Start-Process` 启动 `build/app/SoundBridge.exe`；可选 `-Rebuild`/`-TailLog`/`-Wait` | 本地手动 | `README.md:116-126`；错误提示反向引用 `run_sdk_tests.ps1`（`:64`） |
| `scripts/run_sdk_tests.ps1` | 60 | 旧式 SDK 测试运行目录装配：把 `build/sdk/test/TestSdkSuite.exe`、dist DLL、3 份样本复制到 `package/SoundBridge_test_runtime`，调 `windeployqt`，顺序跑 `core/resample/decode/all` | 本地手动（无 CI/workflow） | `README.md:316,321,327`（仍称「一键脚本 / 优先使用」）；`scripts/run_player.ps1:64`（错误提示） |
| `scripts/setup_linux_env.sh` | 100 | WSL/Ubuntu-24.04 开发环境幂等准备：apt 安装、克隆仓库、源码构建 `sdk/3rdparty` 到 `dist/linux_x86_64_gcc_debug`；末尾只打印后续原生命令 | 本地 WSL 手动 | 仅自身 docstring/echo（`:12,96`）；无 README/AGENTS/workflow/CMake/规格引用 |
| `scripts/setup_windows_env.ps1` | 228 | Windows 一键环境：CMake 3.31.6 下载、pip+aqtinstall（qtbase 默认 / `-FullQt` 全量）、MinGW 7.3.0、3rdparty 源码构建、Boost DLL 复制、根工程配置 | Windows CI 两条 workflow 的 setup 步调用（`sdk-windows.yml:125`、`release-windows.yml:153`）；本地手动（README） | 4 处 `hashFiles(...)` 缓存键输入之一（`sdk-windows.yml:96,223`；`release-windows.yml:133,189`）；`README.md:51`；`AGENTS.md:115-118`；workflow 注释 `sdk-windows.yml:100-107` |
| `scripts/smoke_install.ps1` | 343 | `PKG-A11` 安装/卸载结构冒烟（静默安装 `/S /D=`、集合比对、卸载键/开始菜单、运行中卸载拒绝、清理不完整保留入口、卸载后设置键保留） | 仅 `release-windows.yml:237-243`（tag 发布 build job） | `release-windows.yml:241`；`doc/distribution-spec.md:490,605`；`installer/windows/SoundBridge.nsi:105-145,188-219` 语义对应；无 README/AGENTS 引用 |
| `scripts/ui.py` | 710 | Win32 ctypes GUI 截图/字符图/查询/点击工具（零第三方依赖；子命令 `shot/map/where/click`） | 本地手动（Windows） | `README.md:131-140`；`docs/adr/0012-app-ui-contract.md:11`；`docs/research/app-ui-test-feasibility.md` 等 |
| `scripts/verify_package.ps1` | 549 | 便携包判据执行器：`Invoke-DataChecks`（A13）；`Invoke-StageChecks`（A1–A10 + `PKG-BUDGET`）；`-DataOnly` 只跑 A13 | ① CMake `package_portable` target 最后一条 COMMAND（root `CMakeLists.txt:101-108`，任何人打包时）；② PR CI `sdk-windows.yml:151-153`（`-DataOnly -Whitelist cmake/package_whitelist.txt`） | `CMakeLists.txt:87-88,101-108`；`sdk-windows.yml:151-153`；`README.md:174,212,307`；`doc/distribution-spec.md:32-33,188,480-492,605-606`；`cmake/package_whitelist.txt:4`；`cmake/package_portable.cmake:9`；`release-windows.yml:251-252`（同源注释） |

### 1.2 `cmake/**`

| 文件 | 行数 | 职责 | 运行时机 | 被谁引用 / 备注 |
|---|---:|---|---|---|
| `cmake/package_portable.cmake` | 114 | Windows 便携 stage 生成：按 `package_whitelist.txt` 逐项拷贝（exe、`qt.conf` 写入、Qt DLL/插件、MinGW、3rdparty DLL），补 `music/README.txt`，复制 `LICENSE`、`THIRD-PARTY-NOTICES.txt`、`licenses/`；**不做校验** | `cmake -P`，root `CMakeLists.txt:89-100`（`package_portable` target 第一条 COMMAND）；本地打包与 `release-windows.yml:196` | `CMakeLists.txt:89-112`；`cmake/package_whitelist.txt`（`file(STRINGS)` `:42`）；`doc/distribution-spec.md:32,188`；`README.md:202-212` |
| `cmake/package_portable_linux.cmake` | 94 | Linux 便携 stage 生成：`ldd` 解析非系统依赖（`FOLLOW_SYMLINK_CHAIN`）+ `THIRD_PARTY_LIB_DIR/*.so*` glob，写 `run.sh`（`LD_LIBRARY_PATH`），写 `music/README.txt`；不读白名单、不拷许可文件、无校验 | root `CMakeLists.txt:115-129`（`UNIX AND NOT APPLE` 分支的 `package_portable` target） | **无任何 workflow / CI / 测试调用**；README Linux 打包段（`:265-285`）仅文档；无规格条目（自身 `:76` 自述「Linux 分发形态本身不在该契约内」） |
| `cmake/package_whitelist.txt` | 83 | 数据表：22 条目 = 20 DLL + `SoundBridge.exe` + `qt.conf`（`:3`，条目 `:28-83`）；`${SDL2_NAME}` 按 Debug/Release 替换 | 打包时读（`package_portable.cmake:42-52`）；校验时读（`verify_package.ps1:53-66`） | `CMakeLists.txt:93,105`；`verify_package.ps1`；`README.md:174,202,238`；`doc/distribution-spec.md:32,480,491`；map #628 列为锁定数据表 |
| `cmake/license_components.txt` | 32 | 数据表：12 行 × 8 列（数据行 `:21-32`；表头 `:3`） | 被 `verify_package.ps1:124,346,353` 读取（A6/A8/A13） | `doc/distribution-spec.md:33,480-492`；`verify_package.ps1:179-182`（A13 要求本表与 README、NOTICES、RELEASE_TEMPLATE 不得含 VERSION 字面量）；锁定数据表 |
| `cmake/license_checksums.txt` | 14 | 数据表：10 条 `licenses/*` SHA256（`:5-14`） | 被 `verify_package.ps1:125,382-411`（A7/A13） | `doc/distribution-spec.md:33,484`；`README.md:307-308`；锁定数据表 |
| `cmake/sb_version.h.in` | 9 | `sb_version.h` 模板（`@SB_VERSION@` 等宏） | 配置期由 `cmake/version.cmake:50-51` 生成到 `<build>/generated/` | `app/main.cpp`、`app/version.rc.in`（`version.cmake:53-56` 生成 `version.rc`）；`doc/distribution-spec.md:31,59` |
| `cmake/version.cmake` | 60 | 读根 `VERSION`（唯一读取处，`:3`）、校验 SemVer/`-rc.N`、生成 `sb_version.h` 与 Windows `version.rc` | 每次 CMake 配置（root `CMakeLists.txt:20`） | `CMakeLists.txt:18-20`；`doc/distribution-spec.md:31,59`（ADR 0023）；`app/CMakeLists.txt:72-78` |
| `cmake/utils.cmake` | 49 | C++/C11 标准、目标名与 `COMMON_FLAGS`（`-O2/-O3 -DEXE_NAME=...`，GCC≥8 时 `-Wno-format`） | root `CMakeLists.txt:5` include；亦被 `sdk/3rdparty/CMakeLists.txt` include（`CMakeLists.txt:12-13` 注释） | **#628 锁定不动面**；仅列出 |
| `cmake/toolchain/toolchain.linux_x86_64_gcc.cmake` | 18 | Linux x86_64 gcc 工具链，`CMAKE_TARGET_BUILD_TYPE=Debug`，`-Wall` | 配置期（`-DCMAKE_TOOLCHAIN_FILE`） | `sdk-coverage.yml:76,89`；`scripts/setup_linux_env.sh:75,98`；`AGENTS.md:95,109`；**锁定不动面**；头注释 `:1` 写 `toolchain.windows_mingw.cmake`（陈旧） |
| `cmake/toolchain/toolchain.windows_x86_64_mingw.cmake` | 35 | Windows MinGW 7.3.0 / Qt 5.14.2 工具链；`QT_ROOT_PATH` 优先 `$ENV{QT_ROOT_PATH}`，默认 `F:/Qt/Qt5.14.2`（`:13-17`） | 配置期（根与 3rdparty） | 4 处 `hashFiles` 缓存键输入；`sdk-windows.yml`/`release-windows.yml`（经 setup 脚本）；`setup_windows_env.ps1:184,218`；**锁定不动面**；头注释 `:1` 亦写旧名 |
| `cmake/toolchain/toolchain.linux_arm_gnueabihf_gcc.cmake` | 20 | ARM gcc-linaro 工具链（路径写死 `/usr/local/arm/...`、`/home/cosmos/...`） | 无 workflow 调用 | **锁定不动面**；头注释 `:1`、用法注释 `:3` 与文件不符 |

### 1.3 `.github/workflows/**`（4 个文件）

| 文件 | 行数 | 触发 | 作业 / 关键步骤 | 引用 |
|---|---:|---|---|---|
| `invariants.yml` | 45 | push→`master` 带 `paths`（`:17-27`）；`pull_request` **无 paths**（`:28`，无条件）；`workflow_dispatch` | `invariants`（ubuntu-24.04，timeout 10）：checkout + `python3 scripts/audit_invariants.py`（不带 `--ctest`，`:44-45`） | 分支保护唯一 required check（`doc/test-integrity-spec.md:318`、`AGENTS.md:106`）；注释 `:3-12,42-43` |
| `sdk-coverage.yml` | 133 | push→`master` 带 paths（`:10-30`）；PR 带 paths（`:32-49`）；dispatch | `coverage`（ubuntu-24.04，timeout 150）：apt `lcov libpulse-dev qtbase5-dev`（`:65`）；源码构建 3rdparty（`:67-86`）；配置 `ENABLE_COVERAGE=ON`（`:89`）；`audit_invariants.py --ctest` 硬门禁（`:94-95`）；`cmake --build build --target coverage`（`:98`）；上传 HTML（`:102-106`）；打印 MediaCoverage 数值（`:111-116`）；观测 StreamingBudget（`:128-133`，`continue-on-error`） | `doc/distribution-spec.md:420`（G3 对象）；`AGENTS.md:93-109`；`doc/test-integrity-spec.md:276,304-316`；`docs/adr/0010:13` 等 |
| `sdk-windows.yml` | 223 | push→`master` 带 paths（`:20-40`）；PR 带 paths（`:42-59`）；dispatch | `windows`（`windows-latest`，timeout 150，env `:71-78`）：restore 3rdparty cache（`:91-98`）；setup 调 `setup_windows_env.ps1`（`:108-125`）；Export PATH（`:131-139`）；Drop build tree（`:142-145`）；`verify_package.ps1 -DataOnly`（`:151-153`）；`audit_invariants.py --ctest` + `PYTHONUTF8=1`（`:158-164`）；build（`:166-170`）；`ctest -R sdk_ -j4`（`:178-182`）；观测 MediaCoverage（`:199-209`，`continue-on-error`）；save cache（`:218-223`） | 文件头注释 `:3-15`（成本/热冷、qtbase）；G3 对象；`AGENTS.md:105,115-124`；`doc/test-integrity-spec.md:316` |
| `release-windows.yml` | 442 | push tags `v*`（`:22-24`）；`workflow_dispatch`（`dry_run` 默认 true，`:25-30`）；**无 PR / master push 触发** | `preflight`（ubuntu，G1 tag==VERSION / G2 tag 在 master / G3 该 SHA 上 sdk-windows+sdk-coverage 均 success，`:56-95`）；`build`（`windows-2022`，env `:103-110`，restore release cache `:128-135`，setup `:137-153`，Export PATH `:155-163`，Drop tree `:165-168`，Build `:170-174`，ctest 15（`:178-182`），save cache `:184-189`，`package_portable`（`:193-197`），便携 zip（`:201-222`），NSIS（`:224-235`），`smoke_install.ps1` A11（`:237-243`），`SHA256SUMS`（`:245-264`），体积预算（`:267-296`），渲染正文（`:299-345`），上传 artifact（`:347-356`））；`publish`（ubuntu，仅写权限，A12 结构校验 `:377-417`，创建草稿 Release `:419-437`，干跑提示 `:439-442`） | `doc/distribution-spec.md:394-459,605-606`；`AGENTS.md:105` 未列该 workflow（只列三条常驻）；`README.md:261` |

### 1.4 `installer/**`

| 文件 | 行数 | 职责 | 运行时机 | 被谁引用 |
|---|---:|---|---|---|
| `installer/windows/SoundBridge.nsi` | 233 | NSIS 3.10 安装器：per-user `$LOCALAPPDATA\Programs\SoundBridge`、免 UAC、无文件关联；`APP_VERSION` 必传（`:29-33`）；安装/卸载前 `tasklist` 判运行中且不杀进程（`.onInit:75-102`、`un.onInit:116-145`）；卸载先备份 `uninstall.exe` 到 `%TEMP%`，`RMDir /r` 后校验目录残留并回滚卸载入口（`:194-233`）；卸载保留 `HKCU\Software\SoundBridge`（`:230`） | 仅发布：`release-windows.yml:224-235` 以 `makensis /INPUTCHARSET UTF8 /DAPP_VERSION=… /DSTAGE_DIR=… /DOUT_FILE=…` 调用；本机无 NSIS（`release-windows.yml:108`、`doc/distribution-spec.md:258`） | `doc/distribution-spec.md:256-295,480-492,583-593`；`release-windows.yml:224-235`；`RELEASE_TEMPLATE.md:21-23,37-39,81-86`；`smoke_install.ps1`（行为判据） |
| `installer/windows/RELEASE_TEMPLATE.md` | 86 | Release 正文模板：六段固定结构 + 文末人工验收 `PKG-M1..M8`；占位符 6 个（`:7`） | `release-windows.yml:327-345` 读取并替换 5 个实际出现于正文的占位符 + `{{TAG}}`（模板正文无 `{{TAG}}`） | `release-windows.yml:327-345`；`doc/distribution-spec.md:453`；`verify_package.ps1:182`（A13 禁止含 VERSION 字面量） |

### 1.5 根 `CMakeLists.txt` 的打包/测试接线与数据表关系

- 根 `CMakeLists.txt` 130 行；打包/测试相关：`cmake_minimum_required(VERSION 3.5)`（`:1`）；`include(CTest)`（`:6`）；`include(cmake/version.cmake)`（`:20`）；`SOUNDBRIDGE_QT_TEST_BIN_DIR` 默认 `${QT_TOOLS_BIN_PATH}`（`:64-67`）；`SOUNDBRIDGE_STAGE_DIR` 默认 `<root>/package/SoundBridge_portable`（`:69-72,116-119`）；Windows 分支查找 `powershell/pwsh`（`:74-77`）、检查 `QT_MINGW_PATH/bin` 与 `plugins` 存在（`:81-85`）；`package_portable` 自定义目标（`:89-112`）：先 `cmake -P cmake/package_portable.cmake` 传 `APP_EXE/PACKAGE_DIR/WHITELIST_FILE/THIRD_PARTY_DLL_DIR/QT_BIN_DIR/QT_PLUGIN_DIR/MINGW_BIN_DIR/CMAKE_BUILD_TYPE/ROOT_DIR`，再同一 target 第二条 COMMAND 调 `scripts/verify_package.ps1 -Stage … -AppExe $<TARGET_FILE:SoundBridge> -Whitelist cmake/package_whitelist.txt -VersionFile VERSION -BuildType …` 且 `CMAKE_BUILD_TYPE==Release` 时追加 `-ExpectRelease`（`:108`）；`DEPENDS SoundBridge`。
- Linux 分支（`:115-129`）：同名 `package_portable` target 只调 `cmake/package_portable_linux.cmake`（`APP_EXE`/`PACKAGE_DIR`/`THIRD_PARTY_LIB_DIR`），**无第二条校验 COMMAND**。
- 数据表引用关系：`cmake/package_whitelist.txt` 被 root `CMakeLists.txt:93,105` 传给 `package_portable.cmake` 与 `verify_package.ps1`；`cmake/license_components.txt` / `cmake/license_checksums.txt` 不在 root CMake 出现，仅由 `verify_package.ps1` 以 `Split-Path -Parent $Whitelist` 同目录推导（`:123-125,346,382`）读取。
- 测试接线：`sdk/test/CMakeLists.txt:327-328` 定义 `coverage` 目标（`SB_COVERAGE_MIN_PERCENT=33`，依赖 `TestSdkSuite UnitTests`，执行 `scripts/coverage/run_linux.sh`）；`app/CMakeLists.txt:121-138` 注册第 15 个 ctest `sdk_app_ui_tests`（TIMEOUT 120）并复制 `qoffscreen.dll`（`:101-112`）。root `CMakeLists.txt` 本身除 `include(CTest)` 与打包目标外不注册 ctest。

---

## 2. 重复与漂移候选

### 2.1 四条 workflow 的 `paths` 逐项矩阵

（`push` 均限定 `master`；`release-windows.yml` 为 tag `v*` + dispatch，无 paths。）

| 路径模式 | invariants push (`:17-27`) | invariants PR (`:28`) | sdk-coverage push (`:10-30`) | sdk-coverage PR (`:32-49`) | sdk-windows push (`:20-40`) | sdk-windows PR (`:42-59`) |
|---|:--:|:--:|:--:|:--:|:--:|:--:|
| `doc/**` | ✓ | 无 paths（全跑） | ✗ | ✗ | ✗ | ✗ |
| `docs/**` | ✓ | 全跑 | ✗ | ✗ | ✗ | ✗ |
| `AGENTS.md` | ✓ | 全跑 | ✗ | ✗ | ✗ | ✗ |
| `CMakeLists.txt` | ✓ | 全跑 | ✓ | ✓ | ✓ | ✓ |
| `cmake/**` | ✓ | 全跑 | ✓ | ✓ | ✓ | ✓ |
| `app/**` | ✓ | 全跑 | ✓ | ✓ | ✓ | ✓ |
| `scripts/**` | ✓ | 全跑 | ✓ | ✓ | ✓ | ✓ |
| `sdk/**` | ✓ | 全跑 | ✓ | ✓ | ✓ | ✓ |
| `VERSION` | ✓ | 全跑 | ✓ | ✓ | ✓ | ✓ |
| `THIRD-PARTY-NOTICES.txt` | ✗ | 全跑 | ✓ | ✓ | ✓ | ✓ |
| `licenses/**` | ✗ | 全跑 | ✓ | ✓ | ✓ | ✓ |
| `installer/**` | ✗ | 全跑 | ✓ | ✓ | ✓ | ✓ |
| `.github/workflows/invariants.yml` | ✓ | 全跑 | ✗ | ✗ | ✗ | ✗ |
| `.github/workflows/sdk-coverage.yml` | ✗ | 全跑 | ✓ | ✓ | ✗ | ✗ |
| `.github/workflows/sdk-windows.yml` | ✗ | 全跑 | ✗ | ✗ | ✓ | ✓ |
| `.github/workflows/release-windows.yml` | ✗ | 全跑 | ✓ | **✗（缺）** | ✓ | **✗（缺）** |

事实要点：
- **`pull_request.paths` 在 `sdk-coverage.yml:32-49` 与 `sdk-windows.yml:42-59` 均不含 `.github/workflows/release-windows.yml`**，而两者 `push.paths` 都含（`:19` / `:29`）。因此仅改 `release-windows.yml` 的 PR 只触发 `invariants`（无条件 PR）；PR 阶段不会跑 `sdk-coverage` / `sdk-windows`。合并入 master 后，push 侧因含该路径会触发两条主 workflow（即 #412 的「0d2ce64a7 发布流水线改动纳入双端 CI 触发」只覆盖了 push 侧）。
- 该缺口与 **G3 的联动**：`release-windows.yml:82-92` 的 G3 对 tag 的 `$sha` 查询 `sdk-windows.yml` / `sdk-coverage.yml` 的**已完成 success** run。改 `release-windows.yml` 合并后立刻打 tag，若 master push 的两条 run 尚未完成（`select(.status=="completed")` 为空 → `none`）G3 直接失败；若等 push run 完成则可通过。PR 侧缺失意味着发布流水线脚本（G1/G2/G3 逻辑、打包/NSIS/SHA256/体积/正文渲染）在 PR 阶段没有任何构建/测试验证，只有 `invariants` 的静态审计（且审计不读 workflow）。
- `invariants.yml` 的 `push.paths` 不含 `installer/**`、`licenses/**`、`THIRD-PARTY-NOTICES.txt` 与其它三个 workflow 文件；`pull_request` 无条件全跑。`AGENTS.md:105` 称「CI 有三个工作流」，仓库实际 4 个 workflow 文件（第四条仅 tag / dispatch）。
- 注释级重复：`sdk-coverage.yml` 的 VERSION/THIRD-PARTY-NOTICES 注记在 push（`:20-23`）与 PR（`:39-42`）重复；installer 注记在 `:27-29` 与 `:46-48` 重复；`sdk-windows.yml` 同类注记在 `:30-33`/`:49-52` 与 `:37-39`/`:56-58` 重复；`release-windows.yml` 中 G3 说明的「master 无分支保护」见 §3.4。

### 2.2 缓存键 `hashFiles(...)` 4 处副本

4 处输入清单**逐字节一致**（7 个输入，顺序相同）：

1. `sdk-windows.yml:96`（Restore，前缀 `3rdparty-win-`，path `sdk/3rdparty/dist/windows_x86_64_gcc_debug`）
2. `sdk-windows.yml:223`（Save，同键同路径）
3. `release-windows.yml:133`（Restore，前缀 `3rdparty-rel-win-`，path `sdk/3rdparty/dist/windows_x86_64_gcc_release`）
4. `release-windows.yml:189`（Save，同键同路径）

输入清单（逐字）：
`sdk/3rdparty/CMakeLists.txt`、`sdk/3rdparty/build_option.cmake`、`cmake/toolchain/toolchain.windows_x86_64_mingw.cmake`、`sdk/3rdparty/ffmpeg-4.4.4/build.sh`、`sdk/3rdparty/boost_1_81_0/windows_build.bat`、`sdk/3rdparty/boost_1_81_0/bootstrap.bat`、`scripts/setup_windows_env.ps1`。

- 四个文件都存在的上述 7 个输入文件在时点均存在（ffmpeg `build.sh`、boost 两个 `.bat`、`build_option.cmake` 实测存在）。
- 命中语义：`cache-hit == 'true'` 才设 `SkipThirdParty`（`sdk-windows.yml:119-121`、`release-windows.yml:149-151`）；`actions/cache/restore` 的 `cache-hit` 仅主键精确命中为 true（`restore-keys` 前缀只恢复文件），改任一输入 ⇒ 主键变化 ⇒ 重新源码构建并保存新键。
- 缓存键**不含** `.github/workflows/*.yml`、`scripts/verify_package.ps1`、`scripts/smoke_install.ps1`、`cmake/package_*.cmake`、`cmake/package_whitelist.txt`、`cmake/license_*`、`installer/**`。

### 2.3 `env` 与 setup / Export PATH / Drop tree 步骤在两条 Windows workflow 的重复

| 项 | `sdk-windows.yml` | `release-windows.yml` | 关系 |
|---|---|---|---|
| `runs-on` | `windows-latest`（`:68`） | `windows-2022`（`:101`） | 不同（规格 `doc/distribution-spec.md:396` 仅要求 release 钉 `windows-2022`） |
| timeout | 150（`:70`） | 150（`:102`） | 相同 |
| job `env` | `SDL_AUDIODRIVER: dummy`、`QT_ROOT: C:\Qt`、`TOOLS_ROOT: C:\tools`、`CMAKE_BIN: C:\tools\cmake-3.31.6-windows-x86_64\bin`（`:73-78`） | 同 4 项（`:104-107`）+ `SEVEN_ZIP`（`:109`）+ `MAKENSIS`（`:110`） | 4 项逐字相同；release 多 2 项 |
| 缓存前缀 / 路径 | `3rdparty-win-` / `windows_x86_64_gcc_debug` | `3rdparty-rel-win-` / `windows_x86_64_gcc_release` | 刻意不同（`doc/distribution-spec.md:459`；`sdk-windows.yml:86-90`） |
| Setup 参数 | `QtRoot/ToolsRoot/Jobs=4/QtMirror=https://download.qt.io/PyPIIndex=https://pypi.org/simple`（`:112-118`）；命中时 `SkipThirdParty=$true`（`:119-121`） | 同 5 项 + `BuildType='Release'`（`:141-148`）；命中时同样设 `SkipThirdParty`（`:149-152`，无 else 文案） | 仅 `BuildType` 与 else 日志不同；`BuildType` 未传时脚本默认 `Debug`（`setup_windows_env.ps1:33`） |
| Export PATH | `:131-139`：写 `QT_ROOT\Tools\mingw730_64\bin`、`QT_ROOT\5.14.2\mingw73_64\bin`、`TOOLS_ROOT\cmake-3.31.6-windows-x86_64\bin` 到 `GITHUB_PATH`，写 `QT_ROOT_PATH=$QT_ROOT` 到 `GITHUB_ENV` | `:155-163`：逐字相同 9 行 | 完全重复 |
| Drop 3rdparty build tree | `:142-145`：`if cache-hit != 'true'` `Remove-Item -LiteralPath sdk/3rdparty/build -Recurse -Force` | `:165-168`：同逻辑同命令 | 完全重复（仅注释多少不同） |
| Save cache 条件 | `:219`：`if: (!cancelled()) && steps.setup.outcome == 'success' && steps.dist.outputs.cache-hit != 'true'` | `:185`：同条件 | 相同 |
| 版本号脱钩点 | 无版本读取步骤 | `Read VERSION`（`:114-122`）正则校验 `^\d+\.\d+\.\d+(-rc\.\d+)?$` | release 独有 |

注释重复：两条 workflow 都含同类长注释（`setup_windows_env.ps1` splat 哈希表坑 `sdk-windows.yml:104-107`、`cache-hit`/`-j4`/PATH 烘焙 `:127-130,172-177` 等）。

### 2.4 `release-windows.yml` SHA256 与 `verify_package.ps1`

- `release-windows.yml:245-264` 内联用 .NET：`[System.Security.Cryptography.SHA256]::Create()` → `File::OpenRead` → `ComputeHash` → `BitConverter::ToString(...) -replace '-'` → `ToLowerInvariant()`，写 LF 的 `SHA256SUMS.txt`（`:259-264`）。注释 `:251-252` 明言「用 .NET 而不是 Get-FileHash：与 scripts/verify_package.ps1 保持同一手法」。
- `verify_package.ps1:86-104` 的 `Get-Sha256` 是同一手法（SHA256.Create / OpenRead / ComputeHash / BitConverter / ToLowerInvariant），并带模块自动加载失败的长注释（`:86-90`）。
- 附带：`verify_package.ps1` 内 `Get-Sha256` 被 A7（`:399`）与 A10（`:483-484`）复用；`release-windows.yml` 是第二份同源实现。

### 2.5 `scripts/setup_linux_env.sh` vs `sdk-coverage.yml`

| 面 | `sdk-coverage.yml` | `scripts/setup_linux_env.sh` | 差异 |
|---|---|---|---|
| apt 清单 | `lcov libpulse-dev qtbase5-dev`（`:65`） | `build-essential cmake lcov qtbase5-dev libpulse-dev pkg-config nasm yasm`（`:30`） | 脚本是 CI 三项的超集（+5：`build-essential`、`cmake`、`pkg-config`、`nasm`、`yasm`）；脚本注释 `:29` 称「CI list + nasm/yasm insurance」未提另外 3 个 |
| 3rdparty 配置 | `cmake -S sdk/3rdparty -B sdk/3rdparty/build -Wno-unused-cli -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_BUILD_TYPE=Debug -DCMAKE_TOOLCHAIN_FILE=<ws>/cmake/toolchain/toolchain.linux_x86_64_gcc.cmake -G "Unix Makefiles" -DBUILD_OPTION_{BOOST,FFMPEG,FLAC,OGG,VORBIS,SDL2,ZLIB}=ON`（`:72-84`） | 同选项集合同 7 个 `-DBUILD_OPTION_*=ON`、同 `-Wno-unused-cli`、同 `-DCMAKE_POLICY_VERSION_MINIMUM=3.5`、同 `Debug`、同 toolchain、同 `Unix Makefiles`（`:71-83`） | 仅路径（绝对 `$REPO_DIR` vs 相对 `sdk/3rdparty`）与并行环境变量（脚本 `MAKEFLAGS=-j$(nproc)`、`CMAKE_BUILD_PARALLEL_LEVEL`，`:69-70`） |
| 构建/安装 | `cmake --build sdk/3rdparty/build`；`cmake --install sdk/3rdparty/build`（`:85-86`） | `cmake --build "$REPO_DIR/sdk/3rdparty/build"`；`cmake --install …`（`:84-85`） | 相同 |
| 幂等/缓存 | 每次 CI 新 runner 全量构建 | `$DIST_DIR/lib` 存在则跳过（`:63-64`） | 脚本独有 |
| 根配置/覆盖率 | 配置 `-DENABLE_COVERAGE=ON` 并构建 `coverage`（`:88-98`） | 只 echo 命令示例（`:88-100`），不执行 | CI 真正跑 |

### 2.6 `setup_windows_env.ps1` 与两条 Windows workflow 的分工

- 脚本职责（`setup_windows_env.ps1`）：CMake 3.31.6 下载/解压到 `$ToolsRoot\cmake-3.31.6-windows-x86_64`（`:75-89`）；`aqtinstall` + curl UA 包装器，默认 `--archives qtbase`、`-FullQt` 全量（`:97-154`）；MinGW 7.3.0（`:146-150`）；写用户级 `QT_ROOT_PATH` 与用户 PATH（`:159-165`）；3rdparty 源码构建（`:170-205`，固定 `-DVERSION=2.1.0 -UBUILD_OPTION_G3LOG -UBoost_USE_STATIC_LIBS`，`:185`；Boost DLL 从 `lib/` 复制到 `bin/`，`:197-204`）；根工程 `cmake ..` 配置（`:210-222`）。
- workflow 职责：restore/save 缓存、按命中决定 `SkipThirdParty`、向 `GITHUB_PATH`/`GITHUB_ENV` 显式导出（脚本内 `$env:Path` 不跨 step）、清 `sdk/3rdparty/build`、构建/ctest/打包等后续步骤。分工边界清晰，无第二套安装逻辑。
- 脚本注释 `:72-73` 称「项目 `cmake_minimum_required(VERSION 3.2)`」与根 `CMakeLists.txt:1`（3.5）、`app/CMakeLists.txt:1`（3.5）不符。

### 2.7 `cmake/package_portable.cmake` vs `cmake/package_portable_linux.cmake`

| 维度 | Windows `package_portable.cmake` | Linux `package_portable_linux.cmake` |
|---|---|---|
| 平台守卫 | `NOT WIN32` FATAL（`:11-13`） | `NOT UNIX OR APPLE` FATAL（`:4-6`） |
| 入参校验 | 9 个变量逐个检查（`:15-20`）+ `APP_EXE`/`WHITELIST_FILE` 存在 | 3 个变量（`APP_EXE/PACKAGE_DIR/THIRD_PARTY_LIB_DIR`）+ `APP_EXE` 存在（`:8-21`）；`THIRD_PARTY_LIB_DIR` 缺失仅 WARNING（`:71-73`） |
| 内容来源 | 白名单 22 条（`package_whitelist.txt`），固定根搜索顺序 dist/bin → Qt bin → MinGW bin，含 `/` 的仅从 Qt plugins 取 | `ldd` 解析非系统依赖（排除 `^/(lib\|usr/lib($\|/))`）+ glob `THIRD_PARTY_LIB_DIR/*.so*`；无白名单 |
| flavor | `CMAKE_BUILD_TYPE` 必须 Debug/Release，决定 `${SDL2_NAME}`（`:30-36`） | 无 flavor 概念 |
| 许可/曲库 | 拷 `LICENSE`、`THIRD-PARTY-NOTICES.txt`、`licenses/`；写 `music/README.txt`（含 74 MB 说明） | 不拷任何许可文件；只写 `music/README.txt`（短版） |
| 启动配置 | 写 `qt.conf`（`[Paths]\nPlugins=.\n`，`:60-64`） | 写 `run.sh`（`LD_LIBRARY_PATH=${SCRIPT_DIR}/lib:…`，`:83-91`） |
| CMake 版本面 | 使用 `file(REMOVE_RECURSE/MAKE_DIRECTORY/COPY/STRINGS/WRITE)` 等 3.5 可用特性 | 使用 `file(CHMOD …)`（CMake 3.19 引入，`:30-31,90-91`），而根 `CMakeLists.txt:1` 声明 3.5 |
| 校验面 | 校验不内嵌，由 root `CMakeLists.txt:101-108` 的同一 target 第二条 COMMAND 调 `verify_package.ps1`（A1–A10 + BUDGET）；发布时另有 A11/A12 | **无任何校验**，root `CMakeLists.txt:121-129` 仅一条 COMMAND |
| CI/测试覆盖 | 每次 `package_portable` 都校验；PR 有 A13（`sdk-windows.yml:151-153`）；tag 发布有 A1–A12 | **无任何 workflow、ctest、脚本或审计调用 `package_portable_linux.cmake` / Linux `package_portable`**；`sdk-coverage.yml` 只构建 `coverage` 目标 |

### 2.8 PowerShell 脚本间公共 helper、重复常量与可共享面

| 重复/共享面 | 出现位置 | 形态 |
|---|---|---|
| `Add-Pass` / `Add-Fail` + `$script:Passes` / `$script:Failures` + 末尾汇总 exit 1 | `verify_package.ps1:42-46,538-549`；`smoke_install.ps1:41-45,332-343` | 两套独立实现；签名不同（verify 带 `$Id`，smoke 不带） |
| 相对路径集合枚举（`Get-ChildItem -Name` 规避 8.3 短名） | `verify_package.ps1:68-79`（`Get-RelativePaths`，返回哈希值含 `FullName`）；`smoke_install.ps1:57-69`（`Get-RelativeSet`，返回值 `$true`） | 同根因注释；verify 的注释 `:69-72` 写「`PKG-A11` 首次真跑就在这上面翻车」但函数在 verify 内用，A11 在 smoke 内另有同注 |
| .NET SHA256（不用 `Get-FileHash`） | `verify_package.ps1:86-104`；`release-windows.yml:245-264` | 语义相同两处 |
| SDL2 flavor 映射 `Debug→SDL2d.dll / Release→SDL2.dll` | `cmake/package_portable.cmake:30-36`；`verify_package.ps1:48-51`；`cmake/package_whitelist.txt:22,83` 占位符；`license_components.txt:30` 占位符 `:${SDL2_NAME}` | 三处代码 + 两处数据表占位符；cmake 与 verify 各一份 if/else（verify 用 `Get-Sdl2Name`） |
| 体积预算 70 / 36 / 28 MB 与 2× 硬失败 | `release-windows.yml:271-275`（三档，pt-BR：stage/zip/setup）；`verify_package.ps1:510-511`（仅 stage 70，`-ExpectRelease` 时）；`RELEASE_TEMPLATE.md:40-42`（文案三档）；`doc/distribution-spec.md:188` | stage 70 两处实现；36/28 只在 release 内联；`-ExpectRelease` 时同一 stage 预算在两处分别判一次（release 的 package 步 + Size budget 步） |
| 12 主体 / 许可期望值 | `verify_package.ps1:435`（硬写期望 `12`）；`cmake/license_components.txt`（12 数据行）；`doc/distribution-spec.md:488` | 硬写 12 与数据表行数未互推导 |
| 安装器结构常量 | `smoke_install.ps1:53-55`（卸载键 `HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\SoundBridge`、设置键 `HKCU:\Software\SoundBridge\SoundBridge`、开始菜单目录）；`:327`（`%TEMP%\SoundBridge-uninstall.exe`）；`installer/windows/SoundBridge.nsi:158-172,197-198,229-230` | 键名/临时文件名两处各自字面量；NSIS 里开始菜单 3 个 `.lnk`（`:159-161,223-225`），smoke 仅显式断言 `SoundBridge.lnk`（`:166`）与目录被删（`:302-306`） |
| 相对路径集合/大小统计 | `verify_package.ps1:507-508`（遍历 `Get-ChildItem -Recurse -File` 累加长度）；`release-windows.yml:278-282`（同样累加）；`smoke_install.ps1:65-67` | 三处同型遍历，无共享 helper |
| `tasklist` 运行中判定 | `installer/windows/SoundBridge.nsi:77-81,117-121`（`cmd /c tasklist … /FO CSV /NH` 首字符 `"`）；`smoke_install.ps1:180-183`（`tasklist.exe /FI … /FO CSV /NH` 首行 `"`） | 两个语言各一份，语义相同 |
| 测试样本与测试清单 | `run_sdk_tests.ps1:40-45`（固定 3 份样本 + `core,resample,decode,all` 四组） | 与 `sdk/test/CMakeLists.txt` 的 ctest 注册清单无共享源；`TestSdkSuite` 实际支持 8 组（含 `media/extractor/extractor_iso/player`，见 `TestSdkSuite.cpp:1123-1124`） |

---

## 3. 死代码 / 失效引用 / 陈旧注记

### 3.1 `scripts/run_sdk_tests.ps1` 与 `run_player.ps1`

- **仍被引用**：`README.md:316`（称测试依赖样本和 DLL 时「优先使用 `scripts/run_sdk_tests.ps1`」）、`:321`（一键执行）、`:327`（自定义 Qt 路径示例）；`scripts/run_player.ps1:64` 错误提示「先跑 scripts\run_sdk_tests.ps1 -QtDeploy 或手动 windeployqt」。无 workflow/CMake/审计引用。
- **默认路径与参数口径**：`run_sdk_tests.ps1:3` `$QtRootPath` 回退 `F:\Qt\Qt5.14.2`；`:4` `$QtVersion="5.14.2"`；`:16` 再拼 `"$QtRootPath\$QtVersion\$QtMingwDir\bin\windeployqt.exe"` ⇒ 默认展开为 `F:\Qt\Qt5.14.2\5.14.2\mingw73_64\bin\windeployqt.exe`（二级版本目录）。对照：`setup_windows_env.ps1:27-30` 默认 `QtRoot=D:\Qt`、`QtVersion=5.14.2`（展开 `D:\Qt\5.14.2\mingw73_64`）；toolchain `:16` 默认 `F:/Qt/Qt5.14.2` 且`:23` 同样再拼 `${QT_VERSION}`（也成二级）。`:7` `[string]$QtDeploy` 为字符串参数（路径），不是开关——若真按 `run_player.ps1:64` 字面执行 `-QtDeploy` 而不带值，PowerShell 会报缺参数。
- **实际产出**：`:19` `$pkg = <root>\package\SoundBridge_test_runtime`；`:36-38` 复制 `build\sdk\test\TestSdkSuite.exe` 到该目录并对该目录 exe 调 `windeployqt --force --compiler-runtime`；`:38` 复制 `sdk\3rdparty\dist\$ThirdPartyDistName\bin\*.dll`；`:40-42` 复制 `sdk\test\1-44100_s16le_2.pcm`、`6-48000_fltp_1.aac`、`music.wav`；`:44-54` 在 `$pkg` 内依次跑 `TestSdkSuite.exe core|resample|decode|all`。**脚本完全不写 `build\app`**。
- **与 `run_player.ps1:63-64` 的不一致**：`run_player.ps1` 检查 `build\app\Qt5Core.dll`，缺失时提示跑 `run_sdk_tests.ps1 -QtDeploy`；该脚本既不会向 `build\app` 部署 Qt，`-QtDeploy` 也是需值的 `[string]` 参数；且仓内多处文档（`AGENTS.md:115`、`docs/research/testsdksuite-migration-eval.md`）记载 `TestSdkSuite`/`UnitTests` 不链接 Qt，对 `TestSdkSuite.exe` 调 `windeployqt` 的产出目标本身与「Qt5Core.dll 缺失」不是同一问题。另 `README.md:110-111`、`run_player.ps1:6-9,63` 称 `build/app` 里已部署 Qt 运行时，但仓内 CMake 除 `AppUiTests` 的 `qoffscreen.dll`（`app/CMakeLists.txt:101-112`）外未搜到把 Qt DLL 复制到 `build/app` 的规则（`grep POST_BUILD/copy_if_different/windeployqt` 于 `app/sdk/CMakeLists/cmake` 仅上述命中）。
- `run_player.ps1` 参数组合：`Wait` 分支（`:97-101`）先 `exit`，因此同时给 `-Wait -TailLog` 时 `TailLog` 不执行；`-Rebuild` 调 `cmake --build $BuildDir --target SoundBridge`（`:69`）依赖 PATH 中的 cmake。所有 5 个参数均有使用。

### 3.2 TestSdkSuite legacy 现状

- `sdk/test/CMakeLists.txt:46-53` 注释「Legacy TestSdkSuite (deprecated - for backward compatibility)」仍编译 `TestSdkSuite`；7 个 legacy ctest 目标：`sdk_core_tests`、`sdk_resample_tests`、`sdk_decode_tests`、`sdk_player_tests`、`sdk_extractor_iso_tests`（`#367` 替换原 `sdk_all_tests`，`:116-124`）、`sdk_media_smoke`、`sdk_extractor_spec_tests`（`:80-144`）。`ctest -N` 共 15 目标（实测）。
- `sdk/test/TestSdkSuite.cpp` 现 1161 行；`run_group` 支持 `core|resample|decode|media|extractor|extractor_iso|player|all`（`:1099-1124`），`all` 仅本地手动入口（注释 `:1109-1112`），不含 `media`/`extractor_iso`。
- 决策现状：`docs/research/testsdksuite-migration-eval.md`（时点 2026-11-29 `000d3d191`，128 行）§1/§4/§6 结论「不迁移实体、保留双轨」；`doc/test-integrity-spec.md:443`（`#568` 注记）维持双轨、不迁移不删除，重开条件为 doctest 补齐三类独有覆盖并显式推翻 #359/ADR 0017；`:479` 登记 `sdk_all_tests` → `sdk_extractor_iso_tests`。
- 该快照中的计数（1042 行、131 处 `check()`、132 grep）为 2026-11-29 时点值，与当前 1161 行不同属历史快照，不回填。

### 3.3 `ui.py`、`audit_src_deps.py`、`metrics_report.py`、`run_player.ps1` 的未用/边角与引用

- **`scripts/ui.py`（710 行）**：AST 扫描无未被引用的函数；四个子命令 `shot/map/where/click` 均有 parser（`:661-694`）与处理函数（`:478/502/553/583`），无未用子命令。可记的边角事实：
  - `UiError.__init__(message, code=1)` 默认码 1（`:101`），但全文所有 `raise UiError` 都显式传 2/3/4/5；docstring「退出码」（`:70-74`）只列 `0/2/3/4/5`，默认 1 不可达。
  - `cmd_where` 的 `coords` 是 `nargs="*"`（`:680`），`:560` 直接 `x, y = args.coords`：给 1 个或 3+ 个整数会抛 `ValueError` 栈而非 `UiError`（`main` 只捕获 `UiError`，`:702-706`）。
  - `--full-window` 对 `where`/`click` 不存在；`shot --all` 忽略 `--full-window` 与裁切逻辑；`--no-activate` 在 `--dry-run`/`--post` 下无作用（条件路径使然）。
  - `map --region x,y,w,h`：`x0=max(0,parts[0])` 后 `x1=min(width, x0+parts[2])`（`:518-521`），负 `x` 被钳到 0 时宽度区间整体右移而非裁剪。
  - 引用：`README.md:131-140`、`docs/adr/0012:11`、`doc/app-ui-spec.md:1510`（人工判据操作入口）、`docs/research/app-ui-test-feasibility.md` 等。
- **`scripts/audit_src_deps.py`（218 行）**：AST 无未用函数/参数；4 个 CLI 参数（`--tarball/--extracted/--tree/--diff-out`，`:112-115`）均有使用；`--extracted` 与 `--tarball` 同给时后者仅用于 round-trip 重解压（`:179`）；无 `--tarball` 时 round-trip 打 `SKIPPED (no --tarball to re-extract)`（`:181`）。引用仅 `doc/distribution-spec.md:368`（复核入口）与自身 docstring；无 workflow/README/AGENTS 引用。
- **`scripts/metrics_report.py`（254 行）**：AST 无未用函数/参数；选项 `paths/--by/--json/--all-fields` 全被解析使用；`--by` 在 `--all-fields` 下无效果（`:238-243` 提前 return，不报错不提示）。引用：`doc/observability-contract.md:359`、`doc/error-and-instrumentation-spec.md:27,145-150`；无 CI。
- **`scripts/run_player.ps1`（108 行）**：参数全用（见 §3.1）。陈旧点：`:64` 的 `run_sdk_tests.ps1 -QtDeploy` 指引；`:6-9` 对 `build/app` 已含 Qt 运行时的前提描述与仓内未找到对应部署规则并存。

### 3.4 workflow / 脚本注释中的事实性陈述逐条核对

| 位置 | 陈述 | 现状核对 |
|---|---|---|
| `release-windows.yml:14` | 「G3 …（master 无分支保护，这是唯一兑现处）」 | 失真：#579（2026-12-17）已对 `master` 启用 classic branch protection（`required_status_checks.contexts=["invariants"]`、`enforce_admins=true`、禁 force push/删除；`doc/test-integrity-spec.md:318`、`AGENTS.md:106`）。G3 仍是唯一在发 tag 前强制「双平台均 success」的机制（required 里没有 coverage/windows），但「无分支保护」半句已不成立。同口径陈旧句也在 `doc/distribution-spec.md:423`（规格既有行，边界内不改）。 |
| `release-windows.yml:15` | 「G4 在 build 里：Release 配置上 ctest 15/15 + PKG-A1–A11」 | 与 `doc/distribution-spec.md:421`「G4 … `PKG-A1`–`PKG-A13` 全绿」不一致：实际 A12 在 `publish` job（`:377-417`），A13 在 PR 的 `sdk-windows.yml:151-153`，release `build` job 只跑 A1–A11（`:193-243`）。另 `doc/distribution-spec.md:408` 写 build job「A1–A11」与本条一致。 |
| `release-windows.yml:108` | 「7-Zip 与 NSIS 都是 windows-2022 镜像预装；本机没有 NSIS，所以这一层只能在 CI 验」 | 与 `doc/distribution-spec.md:258-259` 一致（镜像预装 NSIS 3.10 / 7zip；本机未装）。 |
| `sdk-windows.yml:7-9` | 冷缓存约 24 分钟、热约 7~8 分钟；run 42341337832 冷 24m05s / run 42346594655 热 7m33s | 与 `AGENTS.md:119-120` 同源；`doc/distribution-spec.md:408` 对 release 另记热 ~9 / 冷 ~33 min。属历史实测记录。 |
| `sdk-windows.yml:11-15` | Qt 只装 qtbase；UnitTests/TestSdkSuite 不链 Qt；全量 20+ 模块 ~95MB/561MB，qtbase 31MB/199MB，本地装 36 秒；setup 141s~992s | 与 `AGENTS.md:115-118` 一致；`setup_windows_env.ps1:39-43` 同口径。 |
| `sdk-windows.yml:86-90` | 缓存前缀必须在第一个连字符后分叉：`3rdparty-win-` vs `3rdparty-rel-win-` | 实际键均符合（`sdk-windows.yml:96`、`release-windows.yml:133`）；`doc/distribution-spec.md:459` 同口径。 |
| `sdk-windows.yml:147-150` | PKG-A13 白名单/许可/哈希三表交叉一致，零依赖约 5 s；完整打包校验 A1–A10 挂 `package_portable`，PR CI 不装 `-FullQt`、也没有 Release dist | 与 `doc/distribution-spec.md:492,608-610` 一致；`-DataOnly` 只跑 A13（`verify_package.ps1:532-536`）。 |
| `sdk-windows.yml:172-177` | `-j4` 的前提与实测（串行 197.58s → 58~76s；BadInput 55 例切四段） | 与 `AGENTS.md:121-124` 一致；`test_bad_input.cpp` 实测 `TEST_CASE` 55 个、4 个 `TEST_SUITE`。 |
| `sdk-windows.yml:184-198` | MediaCoverage 观测步与 Linux 门禁属性不同（`#68`）；Windows 直接起 exe 需补 DLL 目录 | 代码 `:199-209` 为 `continue-on-error: true` 与 `sdk-coverage.yml:111-116`（无 `continue-on-error`）一致；`:197-198` 自陈「门禁属性不同」。 |
| `sdk-windows.yml:211-217` | Save cache 只在 job 成功时跑 post，故显式保存；`!cancelled()` 不可省 | 当前 `:218-219` 条件符合描述。 |
| `sdk-coverage.yml:4-6` | push 只对 master；分支提交由 PR 触发；需要单独验证用 dispatch | 与 `:7-9,31,50` 一致。 |
| `sdk-coverage.yml:20-23,27-29,46-48` | VERSION/THIRD-PARTY-NOTICES/licenses/installer 进 paths 是为 G3 陷阱（#412，2026-12-03） | 与 git 提交 `0d2ce64a7`、`doc/distribution-spec.md:420` 一致；但 PR 侧漏了 `release-windows.yml`（见 §2.1）。 |
| `sdk-coverage.yml:59` | timeout 150 与 sdk-windows 对齐（#92） | 两文件 timeout 均 150（`sdk-coverage.yml:60`、`sdk-windows.yml:70`）。 |
| `sdk-coverage.yml:108-110` | 覆盖度矩阵「14 行『declared / measured』」 | 计数口径多处不一：该注释写 14 行；`doc/observability-contract.md:34,46,151` 写「覆盖度 15 行」；`audit_invariants.py` 实测输出「覆盖度矩阵: 24 行 / 18 扩展名」（读 `sdk/test/unit/test_media_coverage.cpp`）。本快照只记差异，不裁决。 |
| `sdk-windows.yml:15` | 「需要 windeployqt 做便携打包时用脚本的 -FullQt」 | `setup_windows_env.ps1:39-44,136-143` 一致；但 `cmake/package_portable.cmake:4-5` 明确不调 `windeployqt`（只用 Qt 安装根的 bin/plugins 目录），仅需 `QT_MINGW_PATH/bin` 与 `plugins` 存在（root `CMakeLists.txt:81-85`）。「windeployqt 做便携打包」的措辞与实际打包脚本不符（windeployqt 仅被旧 `run_sdk_tests.ps1:37` 调用）。 |
| `invariants.yml:4-8` | sdk-coverage/sdk-windows paths 不含 doc/**、docs/**，纯文档提交实测零 run；不改两条主 workflow paths | 与矩阵一致（两条主 workflow 无 doc/docs/AGENTS）；注释 `:3-8` 为 #561/#565 时点记录。 |
| `invariants.yml:9-12` | #579：PR 不带 paths（无条件），唯一 required check 是 `invariants`；push paths 保留 | 与 `:28`、`doc/test-integrity-spec.md:318` 一致。 |
| `verify_package.ps1:1-3` | `.SYNOPSIS`：「PKG-A1–A5、A9、A10（-DataOnly 时只跑 A13）」 | 与实际执行不符：`Invoke-StageChecks` 还执行 A6（`:343-379`）、A7（`:381-412`）、A8（`:414-441`）与 `PKG-BUDGET`（`:498-518`）。帮助文本漏 A6–A8 与 BUDGET。 |
| `verify_package.ps1:8` | `-DataOnly` 在 PR CI「零依赖、约 5 s」 | 与 `sdk-windows.yml:147,150`、`doc/distribution-spec.md:606` 同口径。 |
| `verify_package.ps1:143-149,154` | A13 版本字面量检查 | 事实性缺陷：`:144-149` 在 `$problems` 定义（`:154`）之前就 `$problems += "VERSION missing…"`，随后 `:154` 重置为空数组——若 VERSION 文件缺失，该条问题被清空且不会再查字面量。当前 `VERSION` 存在（0.1.2），不触发。 |
| `verify_package.ps1:365-366` | 注释举例「否则『15 个许可文件』这类计数…」 | 举例数字；实际 A6 期望集合去重后由数据表决定（12 行表的许可列并集 + THIRD-PARTY-NOTICES），非固定 15。 |
| `setup_windows_env.ps1:72-73` | 「项目 `cmake_minimum_required(VERSION 3.2)`」 | 失真：根 `CMakeLists.txt:1` 与 `app/CMakeLists.txt:1` 均为 `3.5`；`sdk/3rdparty` 子项目另有更低的 `cmake_minimum_required`（`sdk-coverage.yml:69-71` 注释：zlib/ogg/vorbis/SDL/g3log 等 <3.5，需 `CMAKE_POLICY_VERSION_MINIMUM=3.5` 兜底）。 |
| `setup_windows_env.ps1:185` | `-DVERSION=2.1.0`（g3log 版本号跳过 git 推导） | 固定字面量，注释 `:177` 说明用途；与根 `VERSION`（0.1.2）无关。 |
| `run_sdk_tests.ps1:2` | 「默认优先读环境变量 `QT_ROOT_PATH`，与 cmake/toolchain 的解析顺序保持一致」 | 读取顺序一致，但回退默认值形态不同：脚本回退 `F:\Qt\Qt5.14.2` 再拼版本（二级）；toolchain 回退 `F:/Qt/Qt5.14.2` 再拼版本；setup 写 `D:\Qt`（一级）。 |
| `run_linux.sh:17` 与 `sdk/test/CMakeLists.txt:327` | 门禁 33% 两源 | 两处均 33，`audit_invariants.py` `audit_coverage_gate` 实测一致。 |
| `cmake/package_whitelist.txt:3` | 「22 lines = 20 DLLs + exe + qt.conf」 | 非注释条目实测 22 条（`:28` 至 `:83`）。 |
| `cmake/license_components.txt:3` | 「12 行 × 8 列」 | 非注释数据行 `:21-32` 实测 12 行；`verify_package.ps1:435` 期望 12 主体。 |
| `cmake/toolchain/*`（锁定面，仅记） | 三个文件 `:1` 头注释均写 `# toolchain.windows_mingw.cmake`；ARM 文件 `:3` 用法示例指向 `toolchain.linux_x86_64_gcc.cmake` | 文件名/用途不符（陈旧拷贝注释）；`#628` 锁定不改。 |
| `README.md:340` | `ctest -R sdk_all_tests --output-on-failure` | 陈旧：目标已于 `#367` 改名 `sdk_extractor_iso_tests`（`sdk/test/CMakeLists.txt:116-124`、`doc/test-integrity-spec.md:479`），当前 `ctest -N` 无 `sdk_all_tests`。 |
| `docs/adr/0017:13`、`docs/adr/0010:13` | 引用 `scripts/coverage/run_linux.sh:45-49`、`sdk-windows.yml:46-48`、`sdk-coverage.yml:68-...` | 行号漂移（当前 `run_linux.sh` find 在 `:44-46`；`sdk-windows.yml:46-48` 现为 PR paths 条目；`sdk-coverage.yml` 当前 SDL_AUDIODRIVER 在 `:99-100`）。ADR 为既有文档，边界内不改。 |
| `sdk-windows.yml` 的「ctest 15 targets」相关 | 搜索词「15」：文件未直接写「ctest 15 targets」；`release-windows.yml:15,176-178` 写「ctest 15/15」「15 个目标」；`sdk/test/CMakeLists.txt` 注册 15 个目标（`ctest -N` 实测 15），`-R sdk_` 覆盖全部 15 个（9 个 `sdk_*` + 4 个 badinput + streaming + interaction；含 `sdk_app_ui_tests` 在 `app/CMakeLists.txt:121-138` 注册）。`AGENTS.md:107` 记录 15。 | 计数与现状一致；`--show-only=json-v1` 审计项 `audit_ctest_properties` 亦校验 15。 |

### 3.5 `installer/windows/SoundBridge.nsi`、`RELEASE_TEMPLATE.md` 与 `doc/distribution-spec.md` / workflow 的一致性

- **NSIS**：规格 `:256-258` 声明 NSIS 3.10 + MUI2 + LZMA solid + Unicode，脚本 `:21-25` 对应；规格安装落点 §5 与脚本 `:43,167-172`、模板 `:21-23`、`smoke_install.ps1:53-55` 一致（per-user、`HKCU`、免 UAC）；规格 §5.3「不杀进程 / 卸载保留设置」与 `.onInit:75-102`、`un.onInit:116-145`、`:230` 一致；`#412` 半卸载防护（`:188-219`）与规格 `:583-593`、`smoke_install.ps1` 第 4/5 段一致。脚本头示例如 `:8,10` 仍写 `0.1.0`（历史示例，A13 不检查 NSI，只检查 `THIRD-PARTY-NOTICES.txt` / `license_components.txt` / `README.md` / `RELEASE_TEMPLATE.md`，且 NSI 不在 A13 的禁止字面量清单）。
- **RELEASE_TEMPLATE.md**：
  - 占位符注释 `:7` 列 6 个含 `{{TAG}}`，正文仅出现 `{{VERSION}}`（`:1,18,21`）、`{{CHANGELOG}}`（`:27`）、`{{STAGE_MB}}`/`{{ZIP_MB}}`/`{{SETUP_MB}}`（`:40`）；`{{TAG}}` 未在正文使用，`release-windows.yml:330` 仍执行 `.Replace('{{TAG}}', $tag)`（无副作用）。
  - 六段结构与规格 `:453` 一致：安装（`:14-23`）/ 变更（`:25-27`）/ 已知限制（`:29-42`）/ 许可与源码（`:44-51`）/ 校验（`:53-61`）/ 已知风险（`:63-68`）；人工验收 `PKG-M1..M8`（`:72-86`）与规格 §8.3 / `doc/distribution-spec.md:612` 一致；`M8` 的 `#401 已关闭` 注记（`:86`）与 `release-windows.yml:18-19,427-428` 一致。
  - 体积预算 70/36/28（`:41`）与 `release-windows.yml:272-274` 一致；`:40` 三档占位符与 `release-windows.yml:331-334` 替换键 `SIZE_STAGE/SIZE_ZIP/SIZE_SETUP` 一致（`:294` 写 `SIZE_*`，注释 `:292-293` 记录曾拼成 `SIZE_SIZE_STAGE`）。
  - 许可与源码段 `:50` 固定写 `releases/tag/src-deps-v1`，与 `doc/distribution-spec.md:355-369` 当前世代一致。
  - 模板 `:7` 声明占位符由 workflow 替换，但 `{{TAG}}` 无消费者内容；模板 `:10-11` 声明「发布验收」不计入六段，实际 `render release body` 上传整份 `RELEASE_BODY.md` 作为 Release 正文（不剥离该节），未见规格/脚本做裁剪。
  - `verify_package.ps1:182` 将模板列入「不得含 VERSION 字面量」清单，与 `doc/distribution-spec.md:140-143` 的 §2.2 落地一致。
- **workflow 与规格的其他差异事实**：`doc/distribution-spec.md:421` 写 G4 覆盖 A1–A13，而 `release-windows.yml:15,193-243` 与规格 `:408` 是 A1–A11（A12 在 publish、A13 在 PR sdk-windows）；`doc/distribution-spec.md:423` 仍写「master 无分支保护」（#579 后失真）；`doc/distribution-spec.md:396` 钉 `windows-2022` 仅 release 满足，`sdk-windows.yml:68` 用 `windows-latest`；`release-windows.yml` 实际 `preflight` 用 `ubuntu-latest`（`:46`）、`publish` 用 `ubuntu-latest`（`:361`），规格 `:407` 概述未细分。`RELEASE_TEMPLATE.md` 与 NSIS 之间无直接变量引用（模板不嵌入安装器脚本）。

---

## 4. 守卫与验证面现状

### 4.1 `scripts/audit_invariants.py` 现状（只列事实）

- 文件共 14 个 `audit_*` 函数：12 个静态（`audit_criteria` `:94`、`audit_anchors` `:168`、`audit_command_port` `:180`、`audit_abi` `:188`、`audit_app_ui_ports` `:237`、`audit_formats` `:253`、`audit_coverage_gate` `:303`、`audit_error_text` `:523`、`audit_unreported_codes` `:558`、`audit_trace_guard` `:612`、`audit_error_codes` `:636`、`audit_metrics` `:673`）+ 2 个仅 `--ctest` 执行（`audit_ctest` `:336`、`audit_ctest_properties` `:385`）。`AGENTS.md:107` 与 `doc/test-integrity-spec.md:304,316` 以「审计项 13（#580 加 `audit_ctest_properties`）」叙述；`main` 调用顺序见 `:739-755`。
- 读取的文件常量（`:33-41,462-470`）：`doc/app-ui-spec.md`、`app/tests/AppUiTests.cpp`、`app/playerport.h`、`sdk/include/soundbridge/version.h`、`sdk/extractor/ExtractorFactory.cpp`、`sdk/extractor/ExtractorHelper.hpp`、`sdk/test/unit/test_media_coverage.cpp`、`scripts/coverage/run_linux.sh`（仅 `audit_coverage_gate` 正则读 `SB_COVERAGE_MIN_PERCENT:-(\d+)`）、`sdk/test/CMakeLists.txt`（正则 `SB_COVERAGE_MIN_PERCENT=(\d+)` + `--ctest` 时的 ctest 求值）、`sdk/ErrorCode.hpp/.cpp`、`sdk/include/soundbridge/error.h`、`sdk/error_impl.cpp`、`app/playercontroller.cpp`、`doc/player-state-contract.md`、`sdk/MusicPlayer.cpp`、`sdk/Metrics.cpp`、`doc/error-and-instrumentation-spec.md`。
- **是否触及 `scripts/**`**：仅 `scripts/coverage/run_linux.sh:17` 的门禁数值正则（`audit_coverage_gate`）；不读其它脚本（`verify_package.ps1`、`smoke_install.ps1`、`setup_*`、`run_*`、`ui.py`、`metrics_report.py`、`audit_src_deps.py` 均未引用）。
- **是否触及 `.github/workflows/**`**：否（文件内无任何 workflow 路径常量或读取）。
- **是否触及 `installer/**`**：否（`RELEASE_TEMPLATE.md`、`SoundBridge.nsi` 均未引用；`doc/distribution-spec.md` 也未被审计读取）。
- **是否触及 `cmake/**` 打包**：否（`cmake/package_portable.cmake`、`package_portable_linux.cmake`、`package_whitelist.txt`、`license_*.txt` 均未引用；`cmake/toolchain`、`cmake/utils.cmake` 亦未引用）。
- 实测输出（`PYTHONUTF8=1 python scripts/audit_invariants.py --ctest`，exit 0）：判据 115=102/10/3、锚点 39、命令口 22、ABI 2（`SOUNDBRIDGE_VERSION_STRING` 1.0.0）、AppUiPorts 4、扩展名 19 / map 18 / 矩阵 24 行 18 扩展名、覆盖率门禁两源 33%、errorReasonText 14、ErrorCode 14、指标 6、LogMetric 字段序、ctest 目标 15、ctest 名称 15、TIMEOUT 分档（legacy+badinput=60 / unit+streaming+interaction=180 / app_ui=120）、`SB_MEDIA_DIR` 注入 9 目标、`sdk_app_ui_tests` 环境。

### 4.2 `verify_package.ps1 -DataOnly` 在 PR CI 的覆盖与缺口

- PR 调用点：`sdk-windows.yml:151-153`：`./scripts/verify_package.ps1 -DataOnly -Whitelist cmake/package_whitelist.txt`（pwsh，无 `VersionFile`；`verify_package.ps1:144` 未传时按 `Split-Path -Parent $cmakeDir`（即仓库根）拼 `VERSION`）。
- **覆盖**（`Invoke-DataChecks`，`:120-234`）：
  1. `license_components.txt` 与 `license_checksums.txt` 存在（`:127-134`）；
  2. 按 `BuildType`（默认 Debug，`:35,136`）解析白名单 → 取 `*.exe|*.dll` 二进制清单（`:137-138`）；
  3. 许可表每行 ≥8 列（`:159-162`）；`SoundBridge 本体` 行第 2 列必须为 `—`（`:165-167`）；
  4. 第 5 列（包内文件模式）并集去 `${SDL2_NAME}` 后必须覆盖白名单每个二进制（缺归属 → 问题；`:197-201`）；反之第 5 列引用的文件（除 `qt.conf`）必须在白名单内（`:202-206`）；
  5. 第 4 列许可文本中 `licenses/*` 必须在 `license_checksums.txt` 有条目（`:219-227`）；哈希行格式校验（64 hex + 路径，`:208-218`），重复/未引用条目**不**在此检查；
  6. 版本字面量守卫（`:144-195`）：`THIRD-PARTY-NOTICES.txt`、`cmake/license_components.txt`、`README.md`、`installer/windows/RELEASE_TEMPLATE.md` 不得包含根 `VERSION` 全文（当前 `0.1.2`）。
- **不覆盖**：
  - 不计算任何文件哈希：`licenses/*` 实际 SHA256 与 `license_checksums.txt` 是否相等（A7）只在 `Invoke-StageChecks:381-412`；DataOnly 只查「有条目 + 格式正确」；
  - 不检查许可文本/通知/`LICENSE` 文件是否实际存在、内容与 A6 集合是否相等（A6）、`THIRD-PARTY-NOTICES.txt` 的 BOM/占位符/Markdown 表格/12 主体覆盖（A8）；
  - 不运行 A1–A5、A9、A10（需 stage）与 `PKG-BUDGET`；
  - 不检查 `package_whitelist.txt` 条目在磁盘/安装根可解析（只读文本）；不检查 `package_portable.cmake` 的构建配置校验收割（Debug/Release、`${SDL2_NAME}` 逻辑正确性）；
  - 不检查 `release-windows.yml` 占位符替换集合与模板一致性、不检查 `SoundBridge.nsi`；
  - 不检查任何 workflow `paths`/缓存键/`release-windows.yml` 的 G1–G4/A12、不检查 PowerShell 脚本间常量一致性（70/36/28、12、注册表键、DLL 名）。
- 其它验证面现状：A11 只在 tag 发布的 `build` job 跑（`release-windows.yml:237-243`），A12 只在 `publish` job（`:377-417`）；A1–A10 只在有人执行 `package_portable` 时跑（PR CI 不跑该目标；`doc/distribution-spec.md:608-610` 自述该缺口）；Linux 打包 0 覆盖；`sdk-coverage.yml` 无 `verify_package.ps1` 步骤。

### 4.3 防漂移机制候选（只列选项与证据，不裁决）

| 候选 | 具体形态（可行落点） | 成本/影响面证据 |
|---|---|---|
| A. 新增审计项 | 在 `scripts/audit_invariants.py` 增 `audit_*`（如 workflow paths 矩阵/缓存键副本一致性/脚本常量交叉核对）；或独立脚本 | 触碰 `audit_invariants.py` 审计项；`#628` 锁定「`scripts/audit_invariants.py` 的审计项与判据（只读参考）」未经裁决不得触碰；`#616/#619` 已裁「不新增机械守卫 / 不新建脚本 / 不加检查步骤」（本轮测试域）；审计随 `--ctest` 进两条主 workflow（`sdk-coverage.yml:94-95`、`sdk-windows.yml:158-164`），纯文档 PR 由 `invariants.yml` 跑；verify/audit 耗时约 0.5 s–几秒（`invariants.yml:43`、`sdk-windows.yml:147`）。改 `audit_invariants.py` 会触发三条 workflow（`scripts/**` 在三条 paths 中；PR 时三条都跑）。 |
| B. 注释交叉引用 | 在 `release-windows.yml`/`sdk-windows.yml`/`sdk-coverage.yml`/`verify_package.ps1`/`setup_linux_env.sh`/`run_sdk_tests.ps1` 等加「与 X 处保持同步」注释或事实更正（如 #579 后删/改「master 无分支保护」） | 改动 `release-windows.yml` 仅触发 PR `invariants`（PR paths 缺该文件，§2.1）与 master push 两条主 workflow；改 `sdk-windows.yml`/`sdk-coverage.yml` 各自触发自身 + PR `invariants`；改 `scripts/**` 触发三条 workflow；**不触碰** `hashFiles` 输入（除非改 `scripts/setup_windows_env.ps1`）→ 不失效 3rdparty 缓存；无新增门禁，漂移靠人工/评审。 |
| C. 不新增 | 仅登记重开条件与现有事实 | 零改动/零 CI 成本；漂移风险保持现状（已有实例：PR paths 漏 `release-windows.yml`、`README.md:340` 旧目标名、`setup_windows_env.ps1:72` 3.2、`release-windows.yml:14` 无分支保护、verify synopsis 漏 A6–A8）。 |

---

## 5. 约束核对与影响面

### 5.1 硬不变量核对（只读实测）

- `PYTHONUTF8=1 python scripts/audit_invariants.py --ctest`：exit 0；判据 **115 = 102/10/3**；锚点 **39**；`PlayerCommandPort` **22**；`SOUNDBRIDGE_ABI_VERSION` **2**；`AppUiPorts` **4**；ctest **15**（`ctest -N` 实测 15，与 `audit_ctest` 一致）；扩展名 19 / map 18 / 矩阵 24 行；覆盖率门禁 33% 两源一致。
- BadInput：`sdk/test/unit/test_bad_input.cpp` 实测 `TEST_CASE` **55** 个（4 个 `TEST_SUITE`：BadInput Rejection / Frames / Duration / Tags）；「400 断言」为地图 `#628` 起图时点基线（本快照只读未运行测试复算 400）。ctest 15 目标 TIMEOUT 分档由 `audit_ctest_properties` 校验通过。
- 锁定不动面（来自 `#628`）：本快照未改任何既有文件；`cmake/toolchain/**`、`cmake/utils.cmake`、发布数据表、`scripts/audit_invariants.py` 审计项/判据、`sdk/**`、`app/**` 均未触碰。分支 `research/toolchain-debt-inventory` 仅新增本文件。

### 5.2 改动目标文件 → 触发的 workflow 矩阵（PR = pull_request；push = master push）

| 改动文件 | PR 触发 | master push 触发 | 失效 Windows 3rdparty 缓存？ |
|---|---|---|---|
| `scripts/*`（除 `setup_windows_env.ps1`） | `invariants`（全跑）+ `sdk-coverage` + `sdk-windows`（`scripts/**`） | 三条全触发（`invariants` `:24`、cov `:14`、win `:24`） | 否（不在 7 个 hashFiles 输入内） |
| `scripts/setup_windows_env.ps1` | 同上三条 | 同上三条 | **是，debug + release 两键同时失效**（4 处键均含该文件）→ 下次 `sdk-windows` 冷构建（头注 `:7-8` 冷约 24m05s / 热约 7m33s）；下次 tag 的 `release-windows` 冷构建（规格 `:408` 冷约 33 min / 热约 9 min） |
| `cmake/package_portable.cmake`、`package_portable_linux.cmake`、`package_whitelist.txt`、`license_components.txt`、`license_checksums.txt`、`sb_version.h.in`、`version.cmake` | 三条全触发（`cmake/**` 在三条） | 三条全触发 | 否 |
| `cmake/toolchain/toolchain.windows_x86_64_mingw.cmake`（锁定） | 三条全触发 | 三条全触发 | **是，两键同时失效**（在 7 输入内） |
| `cmake/toolchain/toolchain.linux_*.cmake`、`cmake/utils.cmake`（锁定） | 三条全触发 | 三条全触发 | 否 |
| `installer/windows/SoundBridge.nsi`、`RELEASE_TEMPLATE.md` | `invariants`（全跑）+ `sdk-coverage` + `sdk-windows`（`installer/**`，`sdk-coverage.yml:30,49`；`sdk-windows.yml:40,59`） | `sdk-coverage` + `sdk-windows`；**`invariants` push 不触发**（paths 无 `installer/**`） | 否 |
| `.github/workflows/release-windows.yml` | **仅 `invariants`**（`sdk-coverage`/`sdk-windows` PR paths 缺此文件） | `sdk-coverage` + `sdk-windows`（push paths 均含，`:19`/`:29`）；`invariants` push 不触发 | 否（但 release 侧改动不直接改 hashFiles 输入） |
| `.github/workflows/sdk-windows.yml` | `sdk-windows` + `invariants`（`sdk-coverage` PR paths 不含） | `sdk-windows`（self）；`invariants`/`sdk-coverage` push 不含它 | 否 |
| `.github/workflows/sdk-coverage.yml` | `sdk-coverage` + `invariants` | `sdk-coverage`（self）；另两条 push 不含它 | 否 |
| `.github/workflows/invariants.yml` | `invariants`（无 paths） | `invariants`（self）；两条主 workflow paths 不含它 → 该 SHA 无 cov/win run，**若就此 SHA 打 tag，G3 找不到已完成 success run** | 否 |
| 根 `CMakeLists.txt` | 三条全触发 | 三条全触发 | 否 |
| `VERSION` / `THIRD-PARTY-NOTICES.txt` / `licenses/**` | 三条全触发（invariants PR 无条件；cov/win PR 含 VERSION、NOTICES、licenses） | cov/win 触发；`invariants` push 仅 `VERSION` 触发（无 NOTICES/licenses） | 否 |

冷构建代价引用（时点文本）：`sdk-windows.yml:7-9` 冷 24m05s / 热 7m33s（run 42341337832 / 42346594655）；`AGENTS.md:119-120` 同源并补「改 `sdk/3rdparty` 构建输入（CMakeLists / build_option / toolchain / ffmpeg 与 boost 构建脚本）会让缓存失效」；`doc/distribution-spec.md:408` release `build` job 热 ~9 min / 冷 ~33 min；`sdk-coverage.yml:59-60` timeout 150；`sdk-windows.yml:69-70` timeout 150；`invariants.yml:38` timeout 10（PR 整 run 约 21–22 s，`doc/test-integrity-spec.md:318`）。

### 5.3 PR 触发与 G3 联动（事实链）

- G3（`release-windows.yml:82-92`）：对 `for wf in sdk-windows sdk-coverage` 执行 `gh run list --workflow "${wf}.yml" --commit "${sha}" --limit 20 --json conclusion,status --jq '[.[] | select(.status=="completed")] | .[0].conclusion // "none"'`；非 `success`（含 `none`）即失败。preflight 只在 `github.event_name == 'push'` 跑（`:45`）；`workflow_dispatch` 走 `build` 干跑（`:100,420,440`）。
- 因此 G3 的成立条件 = tag 指向的 commit 上两条主 workflow 都有已完成的 success run。触发依赖 master push 的 `paths`：当前 push 侧包含 `release-windows.yml`、`CMakeLists.txt`、`cmake/**`、`app/**`、`scripts/**`、`sdk/**`、`VERSION`、`THIRD-PARTY-NOTICES.txt`、`licenses/**`、`installer/**` 与各自自身 workflow 文件；**不包含** `doc/**`、`docs/**`、`AGENTS.md`、`.github/workflows/invariants.yml`、以及「另一条主 workflow 的 yml」（例如只改 `sdk-windows.yml` 的 commit 不会触发 `sdk-coverage`；只改 `sdk-coverage.yml` 不会触发 `sdk-windows`；只改 `invariants.yml` 两条都不触发）。这类 commit 若成为 tag 的 HEAD，G3 会因 `none` 失败。
- PR 侧缺口：改 `release-windows.yml` 的 PR 不跑 `sdk-windows`/`sdk-coverage`（只跑 `invariants`）；合并后 push 侧才跑两条主 workflow。即发布流水线的变更在 PR 阶段没有编译/测试验证；G3 在 tag 时只检查「该 SHA 上已有 success run」，不会因改动文件类型缺 run 而豁免。

### 5.4 先例（只列时点可核对事实）

- **#579 分支保护**（CLOSED；决议 comment 摘要）：`master` 启用 classic branch protection（`PUT repos/wt159/SoundBridge/branches/master/protection`）；`required_status_checks={strict:false, contexts:["invariants"]}`；`enforce_admins=true`；`required_pull_request_reviews=null`；不启 ruleset（保持空）；`required_linear_history=false`（保留 merge commit）；`invariants.yml` 的 `pull_request` 去掉整个 `paths`（无条件跑，实测 run `49846607172`；整 run 21–22 s），`push` 保留 paths；两条主 workflow paths 不动（`doc/test-integrity-spec.md:318`、`AGENTS.md:106`、`invariants.yml:9-12`）。
- **#580 警告面与审计扩项**（CLOSED；决议）：新增 `audit_ctest_properties()`（审计项 12→13，仅随 `--ctest`）；根 `CMakeLists.txt` 对首方目标 `-Werror -Wextra`，清存量 11 条；**定向推翻 #565 D4 的「不扩 `-Wextra`」一句**，其余保留（仅根 `CMakeLists.txt`，不改两条 toolchain / `cmake/utils.cmake` / ARM / 第三方 228 条）；不做 `// env-dep:` 与 ENV 计数进审计、`TestSdkSuite` 计数不作门禁、不新增独立脚本/ctest 目标、不改 BadInput 基线（`doc/test-integrity-spec.md:316`、`AGENTS.md:107`、`CMakeLists.txt:8-16`）。
- **#561 / #565 / #577 门禁**（均 CLOSED）：#561 为测试与门禁收口地图；#565 裁决静态不变量审计与警告守卫 CI 落点（候选 A+B+C：两条主 workflow 各插 gating `--ctest` 步 + 新增轻量 `invariants.yml`；审计即门禁无 `continue-on-error`）；#577 为「门禁硬化（分支保护 · 机械守卫拓宽 · 警告面扩展）」地图，派生 #579/#580（`AGENTS.md:105-107`、`doc/test-integrity-spec.md:304-318`、commit `dc1db2a7e`/`ab8ce55af`）。
- **#616–#619 测试域裁决**（均 CLOSED，2026-12-18，决议见各票 comment；证据 `docs/research/test-code-debt-inventory.md` #615）：#616 不设文件/函数行数机械门槛（不新增脚本/审计项）；#617 仅收口逐字相同 helper 到 `sdk/test/fixtures/TestHelpers.hpp`；#618 删零引用素材 `6-48000_fltp_2.aac`（comment 明记 `scripts/run_sdk_tests.ps1` 只复制 `6-48000_fltp_1.aac`）、陈旧 `文件:行` 注释改符号引用、`AppUiTests.cpp` 去陈旧条数；#619 Q4 **不新增机械守卫**——不新建脚本、不改 `scripts/audit_invariants.py`、不改 workflow（#571/#580/#611 已否形态不得原样重提），现有 CI 13 项静态审计继续，doctest 695 例/断言 3,442/Qt 883/`skipCase` 214 仅作时点记录不作门禁。约束行明写「生产代码零改动、不新增 ctest 目标、不改 `scripts/audit_invariants.py` / `cmake/` / `sdk/3rdparty` / `scripts/` / workflow」。**注意：这些先例的「不新增机械守卫」落在测试代码债语境，其票面约束含不改 `scripts/`、workflow；与工具链票 #628/#629 的范围是否可类比属裁决面，本快照不裁决。**
- **#622 边界**（CLOSED 地图；决议限两项：停发分片判据与 `start()` 失败清理语义；边界：只这两项、不扫其他历史遗留、不新增 ADR、既有行一字不动只纯新增注记、`scripts/audit_invariants.py` / `cmake/` / `sdk/3rdparty` / `scripts/` / workflow 不动；`docs/research/*` 历史快照不回填）。相关研究快照 `docs/research/legacy-closeout-facts.md`（`research/legacy-closeout-facts` @ `159a961fd`）。
- **#629 自身**：地图 #628 锁定不动面（§5.1）；授权「开放问题按 AI 推荐直接裁定」；落地要求双轴评审 + 三条 workflow attempt 1 全绿（只认 `gh run view <id> --json status,conclusion,attempt`）；`docs/research/*` 历史快照不回填。

---

## 6. 验证命令与结果（只读，时点 `c169bb86c`）

| 命令 | 结果 |
|---|---|
| `git status --short`（分支起点） | 空（干净）；当前分支 `research/toolchain-debt-inventory` 自 `master @ c169bb86c` 切出；仅新增 `docs/research/toolchain-debt-inventory.md` |
| `PYTHONUTF8=1 python scripts/audit_invariants.py` | exit 0；31 条 `[ok]` 全一致（判据 115=102/10/3、锚点 39、命令口 22、ABI 2、AppUiPorts 4、扩展名 19/18/24、覆盖率门禁 33% 等） |
| `PYTHONUTF8=1 python scripts/audit_invariants.py --ctest` | exit 0；追加 `ctest 目标: 15`、`ctest 目标名集合: 15 个`、`TIMEOUT` 三档、`SB_MEDIA_DIR` 9 目标、`sdk_app_ui_tests` 环境 |
| `ctest --test-dir build -N` | `Total Tests: 15`（`sdk_core_tests` … `sdk_app_ui_tests`，含 `sdk_extractor_iso_tests`，无 `sdk_all_tests`） |
| `python` AST 扫描 `scripts/ui.py` / `audit_src_deps.py` / `metrics_report.py` / `audit_invariants.py` | 无未被引用的顶层函数；仅 `ui.py:215` lambda 占位参数 `_` 未用（非缺陷） |
| `grep -c TEST_CASE sdk/test/unit/test_bad_input.cpp` | 55 |
| `find scripts cmake .github installer -type f` + `git ls-files` | 范围内被跟踪 29 个文件（scripts 11、cmake 12 含 3 个 toolchain、workflows 4、installer 2）；`scripts/__pycache__/*.pyc` 为本地未跟踪产物（`git ls-files` 未列） |
| `wc -l` | 逐文件行数见 §1 表；范围合计 5,253 行（workflows 843、scripts 3,433、cmake 528、installer 319、root `CMakeLists.txt` 130），与地图 `#628` 的「约 5.0k 行」同量级；本快照 `docs/research/toolchain-debt-inventory.md` 359 行 |
