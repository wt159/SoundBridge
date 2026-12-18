# 文档时效债全量盘点（票 #636，地图 #635）

> 时点快照（2026-12-19，master `050487359`）。本文只做只读盘点，**不修改任何既有文档**；表内「建议处置」是给地图 #635 的裁决拆分建议（#637 / #638 / #639），不是已实施的改动。
> 口径：每条 `文件:行` 与「当前摘录」均按 `master @ 050487359` 的跟踪内容；「事实真源」均回到当前 CMake / 脚本 / workflow / 源码 / 已裁定规格核对，不凭票面转述。

## 0. 范围、方法与处置定义

- **基线**：`master @ 050487359`（2026-12-18 23:54 +0800，Merge PR #634）；盘点日期 2026-12-19；核对期间工作树干净（仅新建本快照所在分支 `research/doc-timeliness-inventory`）。
- **范围内**：受跟踪的 `README.md`（377 行）、`AGENTS.md`（183 行）、`doc/**`（21 个 `.md` + 2 个类图文件；另有 2 份参考规范 PDF/DOC 不在文档债范围）、`docs/adr/**`（24 个 ADR）、`docs/agents/**`（3 个）、`docs/superpowers/**`（1 个计划）。共 **51 个 Markdown + 2 个类图文件**。
- **范围外（按票面与既有裁决）**：`GLOSSARY.md`；代码、构建、测试、脚本、workflow；`docs/research/**` 既有 27 份快照（不回填，#611 D3）；#611 D3 已裁的「既有 `文件:行` 漂移不回填、不设机械检查」（本盘点遇见的漂移只在 §6 登记，不提出回填）；通用技能文档的重写。
- **方法**：先对范围内全部文本做模式扫描（`14 个` / `14/14` / `14 目标` / `14 → 15` / `8 组` / `废弃` / `deprecated` / `todo` / `TIMEOUT 120|1500` / 相对链接等），再逐条回真源核对：`CMakeLists.txt`、`sdk/test/CMakeLists.txt`、`app/CMakeLists.txt`、`scripts/**`、`.github/workflows/**`（4 个文件）、`sdk/extractor/ExtractorFactory.{h,cpp}`、`sdk/audio/device/AudioDevice.h`、`sdk/test/unit/` 清单、`git log` 日期与 `gh label` 实测；计数口径以 `doc/test-integrity-spec.md` 的 #568 / #580 / #618 注记与 `sdk/test/CMakeLists.txt` 注释互证。
- **四类建议处置**（每条只取一个主处置）：

| 处置 | 含义 | 适用 |
|---|---|---|
| **现状修正** | 直接改文字/删占位，使文档与当前真源一致 | 入口与现状类文档（#637） |
| **纯新增注记** | 既有行一字不动，仅追加带日期的更正注记/指针 | 规格、ADR、时点记录（#638），或历史文档的计数续注 |
| **历史横幅** | 文首加「历史文档/时点快照」横幅并指向现行真源，正文不回写 | 旧计划、旧分析、旧迁移计划、旧图（#639） |
| **维持界外** | 不改：脚本/既有快照/`GLOSSARY.md` 等范围外项、已有注记已覆盖的旧行、#611 D3 行号漂移 | 见各行说明 |

### 0.1 计数总表

| 类别 | 条目数 | 现状修正 | 纯新增注记 | 历史横幅 | 维持界外 |
|---|---:|---:|---:|---:|---:|
| 1 失效命令 / 路径 / 目标名 / 脚本调用 | 8 | 7 | 0 | 0 | 1 |
| 2 占位或残缺文档 | 5 | 5 | 0 | 0 | 0 |
| 3 矛盾或过期状态 | 3 | 2 | 1 | 0 | 0 |
| 4 规格 / ADR 的时点计数陈述 | 8 | 0 | 3 | 0 | 5 |
| 5 旧计划 / 分析类文档的横幅状态 | 9 | 0 | 1 | 6 | 2 |
| 6 边角面（`AGENTS.md` / `docs/agents/**`） | 7 | 5 | 0 | 0 | 2 |
| **合计** | **40** | **19** | **5** | **6** | **10** |

### 0.2 事实真源基线（2026-12-19 静态核对）

**ctest 目标共 15 个，全部以 `sdk_` 开头**（7 个 legacy `TestSdkSuite` + 7 个 `UnitTests` + 1 个 `app/` 注册）：

| ctest 目标 | 注册处 | 程序 / 参数 | TIMEOUT |
|---|---|---|---:|
| `sdk_core_tests` | `sdk/test/CMakeLists.txt:80-87` | `TestSdkSuite core` | 60 |
| `sdk_resample_tests` | `sdk/test/CMakeLists.txt:89-96` | `TestSdkSuite resample` | 60 |
| `sdk_decode_tests` | `sdk/test/CMakeLists.txt:98-105` | `TestSdkSuite decode` | 60 |
| `sdk_player_tests` | `sdk/test/CMakeLists.txt:107-114` | `TestSdkSuite player` | 60 |
| `sdk_extractor_iso_tests` | `sdk/test/CMakeLists.txt:120-127` | `TestSdkSuite extractor_iso`（#367 替换 `sdk_all_tests`） | 60 |
| `sdk_media_smoke` | `sdk/test/CMakeLists.txt:130-137` | `TestSdkSuite media` + `SB_MEDIA_DIR` | 60 |
| `sdk_extractor_spec_tests` | `sdk/test/CMakeLists.txt:139-146` | `TestSdkSuite extractor` + `SB_MEDIA_DIR` | 60 |
| `sdk_unit_tests` | `sdk/test/CMakeLists.txt:236-245` | `UnitTests -tse=BadInput 四套件,StreamingBudget,交互套件` | 180 |
| `sdk_badinput_rejection_tests` | `sdk/test/CMakeLists.txt:252-263` | `UnitTests -ts=BadInput Rejection` | 60 |
| `sdk_badinput_frames_tests` | 同上 | `-ts=BadInput Frames` | 60 |
| `sdk_badinput_duration_tests` | 同上 | `-ts=BadInput Duration` | 60 |
| `sdk_badinput_tags_tests` | 同上 | `-ts=BadInput Tags` | 60 |
| `sdk_streaming_tests` | `sdk/test/CMakeLists.txt:265-274` | `UnitTests -ts=StreamingBudget` | 180 |
| `sdk_interaction_tests` | `sdk/test/CMakeLists.txt:276-286` | `UnitTests -ts=MusicPlayer Interactive Paths,PublicPlayer Interactive Paths` | 180 |
| `sdk_app_ui_tests` | `app/CMakeLists.txt:124-128` | `AppUiTests`（`QT_QPA_PLATFORM=offscreen;SDL_AUDIODRIVER=dummy`，**不在** `sdk/test/CMakeLists.txt` 注册） | 120 |

- **TIMEOUT 档位现值**：7 个 legacy 目标 60（`sdk/test/CMakeLists.txt:77-79`，#567 由 1500 降为 60）；4 个 badinput 目标 60（`:248-251`、`:262`，由 120 收到 60）；`sdk_unit_tests` / `sdk_streaming_tests` / `sdk_interaction_tests` 180；`sdk_app_ui_tests` 120。
- **已不存在的目标**：`sdk_all_tests`（`sdk/test/CMakeLists.txt:116-119` 注释：#367 改为 `sdk_extractor_iso_tests`）。`LiveSmoke` 是独立可执行，不注册 `add_test`（`sdk/test/CMakeLists.txt:290-296`，D23）。
- **workflow 共 4 个文件**：`sdk-windows.yml`、`sdk-coverage.yml`、`invariants.yml`、`release-windows.yml`（新增于 2026-12-03 `c87862f77`）。`sdk-windows.yml` / `sdk-coverage.yml` 的 push（仅 `master`）与 `pull_request` paths 自 2026-12-18 #631 起含 `.github/workflows/**`、`VERSION`、`THIRD-PARTY-NOTICES.txt`、`licenses/**`、`installer/**`（`sdk-windows.yml:16-48`），仍不含 `doc/**`、`docs/**`。`release-windows.yml:25-29` 由 `push.tags: ['v*']` 与 `workflow_dispatch` 触发。`invariants.yml`：`pull_request` 无 paths（#579），`push` 仅 `master` + paths。
- **覆盖率双真源**：`scripts/coverage/run_linux.sh:17`（`MIN_PERCENT="${SB_COVERAGE_MIN_PERCENT:-33}"`）与 `sdk/test/CMakeLists.txt:327`（`SB_COVERAGE_MIN_PERCENT=33`）；`:309` 现为 `add_executable(UnitTests ...)`，不是门禁值。

---

## 1. 失效命令、路径、目标名、脚本调用

| # | 文件:行 | 当前摘录 | 事实真源 | 建议处置 |
|---|---|---|---|---|
| 1-1 | `README.md:340` | `ctest -R sdk_all_tests --output-on-failure` | `sdk_all_tests` 已于 #367 改名为 `sdk_extractor_iso_tests`（`sdk/test/CMakeLists.txt:116-127`）；当前 ctest 15 个目标中无 `sdk_all_tests`。该节其余目标名（`sdk_core_tests` / `sdk_resample_tests` / `sdk_decode_tests`）均存在 | **现状修正**（#637） |
| 1-2 | `README.md:37` | `根 CMakeLists.txt 声明 cmake_minimum_required(VERSION 3.2)，CMake 4 已移除对 <3.5 的兼容` | 根 `CMakeLists.txt:1`、`sdk/CMakeLists.txt:1`、`app/CMakeLists.txt:1`、`sdk/test/CMakeLists.txt:1` 均为 `cmake_minimum_required(VERSION 3.5)`；「CMake 4 已移除对 <3.5 的兼容」的结论仍成立，引用版本写错 | **现状修正**（#637） |
| 1-3 | `README.md:330-351` | `### CTest 分组（与 AGENTS.md 一致）`；`cmake --build . --target TestSdkSuite` + 仅 4 条 `ctest -R`（core / resample / decode / all）；`:349 # 运行所有单元测试` → `ctest -R sdk_unit_tests --output-on-failure` | ① 当前 15 个目标，该节漏 `sdk_player_tests`、`sdk_extractor_iso_tests`、`sdk_extractor_spec_tests` 与 UnitTests 拆分后的 6 个目标；② `sdk_unit_tests` 的 `-tse=` 排除了 BadInput 四套件、StreamingBudget、交互套件（`sdk/test/CMakeLists.txt:238-240`），不是「所有单元测试」；③ 标题称「与 AGENTS.md 一致」，但 `AGENTS.md:81-85` 也只列 5 个 `sdk_` 命令（见 6 类），两者并不完整一致 | **现状修正**（#637） |
| 1-4 | `README.md:376` | `extractor / 媒体格式兼容：ctest -R sdk_decode_tests ... + ctest -R sdk_media_smoke ...` | extractor 专属目标 `sdk_extractor_iso_tests`（`sdk/test/CMakeLists.txt:120-127`）与 `sdk_extractor_spec_tests`（`:139-146`）未列入；仅跑 decode + media_smoke 盖不到 extractor 规格与隔离面 | **现状修正**（#637） |
| 1-5 | `README.md:321,327`；`scripts/run_sdk_tests.ps1:45` | README：`.\\scripts\\run_sdk_tests.ps1`、`-QtRootPath ... -QtVersion ... -QtMingwDir ...`；脚本：`$tests = @("core","resample","decode","all")` | README 的脚本路径与三个参数与 `run_sdk_tests.ps1:1-5` 的 `param($QtRootPath, $QtVersion = "5.14.2", $QtMingwDir = "mingw73_64")` 匹配；但脚本硬编码只跑 legacy `TestSdkSuite` 分组（`all` 是 `TestSdkSuite` 的 CLI 分组，不是 ctest 目标），不覆盖 UnitTests / `sdk_app_ui_tests`。README `:312` 自称「先使用一键脚本准备运行目录，再执行 CTest」，未声称脚本覆盖 CTest，故不构成错误 | **维持界外**（脚本不改；#637 改写测试章节时可补一句「脚本只准备目录并跑 legacy 分组」） |
| 1-6 | `doc/testing_arch_design.md:160` | `覆盖率门禁的唯一真源是 scripts/coverage/run_linux.sh:17 与 sdk/test/CMakeLists.txt:309（两处必须同时改）` | `run_linux.sh:17` 正确；`sdk/test/CMakeLists.txt:309` 现为 `add_executable(UnitTests ...)`，门禁值在 `:327`（`"SB_COVERAGE_MIN_PERCENT=33"`）。该行前半句的「2026-04 时点快照」限定仍准确 | **现状修正**（#637；该文件被点名，属现状文档，不按 #611 D3 留漂移） |
| 1-7 | `doc/testing_arch_design.md:68`、`:242` | `│   └── test_media_smoke.cpp          # 媒体冒烟测试`；`- [x] test_media_smoke.cpp (媒体冒烟测试)` | `sdk/test/unit/` 下无 `test_media_smoke.cpp`（实测 35 个文件；媒体冒烟现为 legacy `TestSdkSuite media` / ctest `sdk_media_smoke`，见 `sdk/test/CMakeLists.txt:130-137`；覆盖率套件文件名为 `test_media_coverage.cpp`） | **现状修正**（#637） |
| 1-8 | `doc/testing_arch_design.md:97-100` | `ctest --test-dir build -R sdk_ --output-on-failure`；`# 运行单元测试 (主入口)` → `ctest --test-dir build -R sdk_unit_tests --output-on-failure` | `:97` 伞命令有效；`:99-100` 把 `sdk_unit_tests` 称作单元测试主入口，但它通过 `-tse=` 排除 BadInput 四套件、StreamingBudget、交互套件（`sdk/test/CMakeLists.txt:238-240`），全量须 `-R sdk_`（含 `sdk_app_ui_tests`） | **现状修正**（#637） |

**已核对通过、不记债（类别 1）**：

- `README.md` 中其余 `ctest -R` 名称（`sdk_core_tests`、`sdk_resample_tests`、`sdk_decode_tests`、`sdk_media_smoke`、`sdk_unit_tests`、`sdk_`）与 `cmake --build . --target TestSdkSuite / UnitTests / package_portable / coverage` 全部存在；`README.md:367` `.\sdk\test\TestSdkSuite.exe media .m4a` 的 `media` 与过滤参数受支持（`sdk/test/CMakeLists.txt:131-132`、`sdk/test/TestSdkSuite.cpp` 的 `argv` 处理）；`README.md:321` 的 `.github/workflows/release-windows.yml` 存在。
- `README.md:135-140` 的 `scripts/ui.py shot/map/where/click` 子命令与参数（`--window` / `--pid` / `--hwnd` / `--client` / `--dry-run` / `--full-window`）在 `scripts/ui.py` 中均有定义；`scripts/ui.py`、`scripts/run_player.ps1`、`scripts/setup_windows_env.ps1`、`scripts/verify_package.ps1`、`scripts/run_sdk_tests.ps1` 全部存在，README 所用开关与各自 `param(...)` 匹配。
- `README.md:41-46` 的 `QT_ROOT_PATH` 回退 `F:/Qt/Qt5.14.2` 与 `cmake/toolchain/toolchain.windows_x86_64_mingw.cmake:13-16` 一致；`README.md:225-240` 的包内清单与 `cmake/package_whitelist.txt`（22 个条目：19 DLL + exe + qt.conf + `${SDL2_NAME}`）一致。
- `AGENTS.md:81-85` 的 5 条最常用回归命令目标名全部存在（第 84 行 `sdk_player_tests` 亦存在）；`AGENTS.md:90`、`doc/testing_arch_design.md:103` 的 `audit_invariants.py --ctest` / `--target coverage` 命令有效。

---

## 2. 占位或残缺文档

| # | 文件:行 | 当前摘录 | 事实真源 | 建议处置 |
|---|---|---|---|---|
| 2-1 | `doc/README.md:11` | `todo`（`## 整体架构` 下唯一内容） | 无正文；整体架构说明可指向根 `README.md:5-21` 与 `doc/testing_arch_design.md` §2，或删去空节 | **现状修正**（#637） |
| 2-2 | `doc/README.md:15` | `todo`（`## app` 下唯一内容） | 无正文；app 层现行规格为 `doc/app-ui-spec.md`（另有 `doc/distribution-spec.md`、ADR 0004/0012/0015/0016/0017） | **现状修正**（#637） |
| 2-3 | `doc/README.md:25` | `[UML类图介绍](https://zhuanlan.zhihu.com/p/109655171)` | 第三方知乎文章外链，与仓库内 `class-uml.*` 无来源关系、不在仓库可控范围；文档 `:6-7` 自称只维护设计与架构说明。是否仍可访问本盘点未联网核验（仅确认非仓库来源） | **现状修正**（#637：删去或替换为仓库内来源） |
| 2-4 | `doc/README.md:23-27` | `### 类图` / `[UML类图介绍](...)` / `![uml](class-uml.png)` | 所嵌 `doc/class-uml.png` / `.drawio` 最后改动为 2023-09-23 / 2023-10-03（`a05e12b63`、`baaf4a514`），反映 2023 年架构（见 5-9）；目录把它作为当前类图入口，无年代标注 | **现状修正**（#637：移除旧图入口或改为带年代标注的历史链接；图本身处置见 5-9 / #639） |
| 2-5 | `doc/README.md:1-27`（整篇） | 全文仅「整体架构 / app / sdk / 类图」四节，无规格、ADR、研究快照与历史文档索引 | 当前 `doc/` 已有 21 个 Markdown（含 `app-ui-spec.md`、`bad-input-spec.md`、`buffer-switching` 等 9 份 `*-spec`/契约、`format-support.md`、`distribution-spec.md`、`test-integrity-spec.md`、`testing_arch_design.md` 等）、`docs/adr/` 24 份、`docs/research/` 27 份；入口页缺索引，新读者无法从 `doc/README.md` 找齐真源 | **现状修正**（#637） |

---

## 3. 矛盾或过期状态

| # | 文件:行 | 当前摘录 | 事实真源 | 建议处置 |
|---|---|---|---|---|
| 3-1 | `docs/adr/0017-app-ui-test-host-and-target-budget.md:1,11,20` | `:1 # 0017 UI 测试宿主抽 app_core STATIC，第 15 个 ctest 目标获一次性例外`；`:11 目标数纪律：ctest -R sdk_ 共 14 个目标（分组真源 sdk/test/CMakeLists.txt:185-192，记载于 sdk/test/AGENTS.md「CTest 分组与并行」）。TIMEOUT 现有档位：老 TestSdkSuite 目标 1500、坏输入四段 120（实测 24/27/15/28 s 的 4 倍余量）、快集/交互 180。`；`:20 ... 目标数 14 → 15 为一次性显式例外` | 同文自相矛盾：标题与 `:20` 已是 15；当前实际 15 个目标（§0.2）。`:11` 的 TIMEOUT 档位亦过时：legacy 目标 1500 → 60（`sdk/test/CMakeLists.txt:77-79`，#567），坏输入四段 120 → 60（`:248-251`、`:262`），快集/streaming/交互 180、`sdk_app_ui_tests` 120。「24/27/15/28 s」已由 `sdk/test/CMakeLists.txt:214-216` 明示作废（2026-11-29 复测 `-j4` 最坏值 17.14 / 28.65 / 25.38 / 28.88 s）。`:11` 的分组真源行号 `sdk/test/CMakeLists.txt:185-192` 已漂移（现为 `UNIT_TEST_SOURCES` 中段，add_test 在 `:80-146`、`:236-286` 与 `app/CMakeLists.txt:124`），属 #611 D3 界外；`:33`「`TIMEOUT 1500` 照抄老档……否决」是 2026-11-22 的备选方案裁决记录，不算债 | **纯新增注记**（#638：行 `:11` 一字不动，在 ADR 末尾补一条 2026-12-19 现状注记，写清 15 目标与 TIMEOUT 现值（legacy 60 / 坏输入四段 60 / 快集·streaming·交互 180 / `sdk_app_ui_tests` 120）与 #611 D3 漂移声明；`:33` 不改） |
| 3-2 | `doc/testing_arch_design.md:10,41,55` | `:10 \| **TestSdkSuite** \| 遗留自定义测试 \| ⚠️ 已废弃 (保留向后兼容) \|`；`:41 │ deprecated │`；`:55 ├── TestSdkSuite.cpp # 遗留入口 (已废弃,保留兼容)` | #568 裁决**维持双轨**（不迁移、不删除；`doc/test-integrity-spec.md:389` `TestSdkSuite 双轨已裁维持…不再作为待清欠账挂账、不再标「出图候选」`，`:443` `TestSdkSuite 双轨维持（不迁移、不删除；#359 结论维持）…#367 已把 sdk_all_tests 换成 sdk_extractor_iso_tests，目标数仍 15`）。现文档把仍在 CI 注册 7 个目标的 TestSdkSuite 标为「已废弃」，与维持裁决直接冲突 | **现状修正**（#637：改为「双轨之一（#568 裁维持）」并保留兼容说明） |
| 3-3 | `doc/testing_arch_design.md:9,14,17,240-242` | `:9 \| **Doctest** \| 单元测试主力 \| ✅ 统一框架 \|`；`:14 1. **统一测试框架**：所有测试使用 doctest`；`:17 4. **简化维护**：单一断言风格，单一入口`；`:240 - [x] Phase 2: Legacy 测试迁移到 doctest`；`:242 - [x] test_media_smoke.cpp (媒体冒烟测试)`（该文件不存在，见 1-7） | 与 #568 双轨维持裁决矛盾（`doc/test-integrity-spec.md:389`、`:443`；legacy 侧当前 8 个 group / 7 个 ctest 目标仍在 `sdk/test/CMakeLists.txt:80-146`）；`:240-247` 的迁移进度清单把 legacy 面当作已迁完/取消，「单一入口」也不再是目标 | **现状修正**（#637：目标与进度改为双轨表述） |

**同类扫描的排除项（不记债）**：`doc/testing_arch_design.md:15,110-135` 的 33.17% 覆盖率数字已带「2026-04 首测 / 2026-04 快照，现值见 CI」限定，门禁现值由 `scripts/coverage/run_linux.sh:17` 与 `sdk/test/CMakeLists.txt:327` 的 33% 构成，不冲突；`doc/parallel-implementation-env.md:27-29` 的 14 目标问题列在 5-7；`AGENTS.md` 的问题列在第 6 类。

---

## 4. 规格 / ADR 的时点陈述（陈旧计数：14 目标 / 14/14 / 8 组 / 旧 TIMEOUT）

> 说明：以下均为规格或 ADR 中**既有行**，按仓库纪律「既有行一字不动、只做纯新增注记」处理；「附近是否有注记」列已写明是否被后续时点注记覆盖。

| # | 文件:行 | 当前摘录 | 附近是否已有更正注记 | 性质 | 建议处置 |
|---|---|---|---|---|---|
| 4-1 | `doc/streaming-playback-spec.md:208,209,320,322,328` | `:208 各 TIMEOUT 120 ...`；`:209 ... 14 个 sdk_*（7 组 TestSdkSuite + 7 组 UnitTests 分组）是本地 CTest 注册。`；`:320 ... CI 实测 14 个 sdk_* 目标全绿、总测试时间 67–97 s ...`；`:322 ... Linux sdk-coverage 2026-11-08 实测 14/14 全绿。`；`:328 ... 现在是 **14 个 sdk_* 目标**，TIMEOUT 挂 7 组（快集 / streaming / interaction 180，坏输入四段 120）；...（sdk/test/CMakeLists.txt:223，TIMEOUT 180）...` | **无 14→15 / 60 的后续注记**。`:328` 本身就是 2026-11-08 的「8 组 → 14」事实更正，`:320` 是 2026-11-08 §12.4 裁决注记，均被后续 2026-11-22 第 15 个目标与 #567/#569 TIMEOUT 调整超越；`sdk/test/CMakeLists.txt:223` 行号亦漂移（`sdk_streaming_tests` 现注册于 `:265-274`） | 时点事实更正 / 裁决注记（2026-11-07/08），非现行总数 | **纯新增注记**（#638：文末追加一条 2026-12-19 续注：目标 15、TIMEOUT 档位 60/60/180/120、引 `sdk/test/CMakeLists.txt:214-216` 与 `:236-286`；行号漂移按 #611 D3 只登记不回填） |
| 4-2 | `doc/player-state-contract.md:386,444,448,450,452,455,456` | `:386 ... 14 个 sdk_* 目标、TIMEOUT ...`；`:444 ... 既有容差数值、坏输入 55 例、14 个 sdk_* 目标与 TIMEOUT 全部未动。`；`:448 ... 10 / 10 轮全绿 14/14；master ... 9 / 10 轮全绿 ...`；`:450 不新增 add_test 分组、不改 14 个目标 / TIMEOUT / CI 配置 ...`；`:452 ... 不放宽判据 / TIMEOUT / 坏输入 55 例基线 / 14 个 sdk_* 目标 / CI 配置。`；`:455 ... 全套 -j4 14/14 绿 59.38s。`；`:456 ... 每轮全套 14 目标。` | 文末 `:468-477` 有「时点注记（2026-12-13，收口后审计 [#533]）」，但只登记覆盖度矩阵 15 → 24 行（`:470-472`），**未登记** `sdk_*` 目标 14 → 15 与 TIMEOUT 档位变化 | 时点裁决 / 稳定性取证记录（2026-11-08..11-24 的 O1 闸门、变异验证、撤回记录） | **纯新增注记**（#638：续写文末 #533 时点注记，补第 2 条「sdk_* 目标 14 → 15、TIMEOUT 现值 60/60/180/120」；旧行不改） |
| 4-3 | `doc/observability-contract.md:46,71,95,136,232,250,262,298,305,315,316` | `:46 ... \| 14/14 全绿 \|`；`:71 ... CI 实测 14 个 sdk_* 目标全绿、总测试时间 67–97 s ...`；`:95 ... 14 个 sdk_* 目标与全部既有判据数值一字不动。`；`:136 \| 形态 \| -j4 全量 14 目标结果 \|`；`:232 ... 在 14 个 ctest 目标里长期跑着 ...`；`:250 以下一字不动：14 个 sdk_* ctest 目标（含 sdk_streaming_tests）、挂在 7 组上的 TIMEOUT（快集 / streaming / interaction 180，坏输入四段 120）...`；`:262 \| §8.1 零改动 \| 与 git diff / 14 目标全绿对照 \|`；`:298 ... 须重跑 ctest -j4 全部 14 个 sdk_* 目标 ...`；`:305 ... 更正「8 组 CTest」为 14 组 ...`；`:315 ... CI 实测 14/14、67–97 s。`；`:316 ... 现在是 14 个 sdk_* 目标，TIMEOUT 挂 7 组；...（sdk/test/CMakeLists.txt:223，TIMEOUT 180）...` | **已有**：`:340-353` 时点注记（2026-12-13，#533）第 3 条 `:349-350` 明写「`sdk_*` ctest 目标 14 → 15：第 15 个是 `sdk_app_ui_tests`……`ctest -N` 现列 15 个，全部以 `sdk_` 开头」。但它没有逐项更新 `:316` 的 TIMEOUT 档位（仍写坏输入 120）与 `sdk/test/CMakeLists.txt:223` 锚点 | 时点裁决 + §9.2 事实更正（2026-11-08..24），尾部有 #533 时点注记 | **维持界外**（既有 #533 注记已覆盖目标数；`：316` 的 120 与 `:223` 锚点随 4-1 的续注一并生效，不回改旧行） |
| 4-4 | `doc/network-audio-source-spec.md:193,244` | `:193 - 不改 14 个 sdk_* 目标、TIMEOUT、快 / 全量集划分、既有判据数值、BadInput 55 例 / 396 断言、覆盖度 15 行...`；`:244 \| 14 个 sdk_* 目标 / TIMEOUT / 快全量集 / 覆盖度 15 行 / ctest -j 每进程只写自己的文件 \| **一字不动**；§9.3 复核 \|` | **已有**：文末 `:296-297`（2026-12-13 #533）第 3 条「`sdk_*` ctest 目标 14 → 15：第 15 个是 `sdk_app_ui_tests`……`ctest -N` 现列 15 个」 | 时点约束陈述（BadInput 396 断言 / 覆盖度 15 行同为时点值，已有 BadInput 400 / 24 行续注） | **维持界外**（既有注记覆盖） |
| 4-5 | `doc/buffering-switching-spec.md:222,315,336,374` | `:222 **预算**：不新增 ctest 目标（保持 14 个），不放宽任何 TIMEOUT，BadInput 55 例 / 398 断言基线不动...`；`:315 **不变项**：不新增 ctest 目标（14 个）、不动任何 TIMEOUT...`；`:336 \| 14 个 sdk_* / TIMEOUT / BadInput 基线 \| **一字不动** \|`；`:374 \| 边界守恒 \| 10 ms push、positionMs、三态、公开面、14 目标、BadInput 基线 \| §8 \|` | **已有**：文末 `:390-400` 时点注记（2026-12-13 #533），其中 `:396-397` 写明「`sdk_*` ctest 目标 14 → 15……`ctest -N` 现列 15 个」 | 时点预算 / 不变项约束（规格定稿 2026-11-23 前后） | **维持界外**（既有注记覆盖） |
| 4-6 | `doc/live-source-spec.md:390` | `\| 14 个 sdk_* / TIMEOUT / 快全量集 / 覆盖度 / ctest -j 每进程只写自己的文件 \| **一字不动**；判据不注册 ctest、不放宽 TIMEOUT \|` | **已有**：文末时点注记 `:435-436`（2026-12-13 #533）写明「`sdk_*` ctest 目标 14 → 15……`ctest -N` 现列 15 个」；另 `:443-444` 已有 #611 行号断链注记（不回填） | 时点不变项（规格 §14 / §15 约束表） | **维持界外**（既有注记覆盖） |
| 4-7 | `doc/app-ui-spec.md:1525` | `- 研究结论（#224，快照见 docs/research/app-ui-test-feasibility.md）：QtTest + offscreen 本机可用（4 例 / 72 ms），但 MainWindow 没有状态注入缝，拆库/加渲染入口是一次 app 层 API 改动，且新增目标违反「14 个 ctest 目标」纪律。` | **已有（紧邻下一行）**：`:1528 > **落地更新（2026-11-22，地图 #248）**：上列三条毕业条件全部命中……③ 第 15 个 ctest 目标的 TIMEOUT 与纪律例外见 ADR 0017。上列三条原文保留为定稿时点的准入判据，不删改；现行状态以 §9.7 为准。` 且 `:1561` 写「目标数 \| 14 → 15，一次显式例外（ADR 0017）」、`:1734` 重申 14 → 15；全文别的「15 个目标」表述均为现行正确值 | 定稿时点的研究结论（#224，2026-11-21 前），连同 `:1526` 毕业条件一起作为准入判据保留 | **维持界外**（紧邻 `:1528` 注记已覆盖） |
| 4-8 | `docs/adr/0012-app-ui-contract.md:23,31` | `:23 - **暂不引入自动化 UI 测试**：QtTest + offscreen 本机可用（4 例 / 72 ms，见 docs/research/app-ui-test-feasibility.md），但 MainWindow 没有状态注入缝，拆库/加渲染入口是一次 app 层 API 改动；新增测试目标还违反「保持 14 个 ctest 目标」的既有纪律。毕业条件写进规格 §9.5。`；`:31 **(c) 首版直接引入 QtTest + offscreen 自动化。** ...且新增目标会打破 14 目标纪律，需要单独一次例外决策。` | **无后继注记**。ADR 状态「已接受」、日期 2026-11-21（`:3-4`）；次日 ADR 0017（2026-11-22，`:4`）批准了第 15 个目标的一次性例外并修改了 app 层构建形态，`:31` 的「需要单独一次例外决策」已被 ADR 0017 兑现；`:23` 的「暂不引入自动化 UI 测试」决策已由 ADR 0016 / 0017 落地（`doc/app-ui-spec.md:1528`、`:1556-1561`） | ADR 时点决策记录（2026-11-21，早于 ADR 0017 一日） | **纯新增注记**（#638：在 ADR 0012 末尾追加一行指针「目标数纪律的例外见 ADR 0017；UI 自动化落地见 ADR 0016 / `doc/app-ui-spec.md` §9.7」，旧行一字不动） |

**类别 4 交叉引用**：`docs/adr/0017...:11` 列在 3-1；`doc/parallel-implementation-env.md:27-29` 的「现在是 14 个目标」列在 5-7；`AGENTS.md:181,183` 的旧「14/14」（P3 2026-11-13 取证、三控件 2026-11-21 实测）是带日期的历史注记，列在 6-6 说明、不清算。

**类别 4 排除项（不是 ctest 计数 / 不是债）**：

- `doc/app-ui-spec.md:726` 与 `:1879` 的「8 组」是界面视觉映射组合（`paintBar == playing` 的 8 种状态组合），与 CTest 分组无关。
- `doc/live-source-spec.md:85`（D7 `reconnectAtOffset **废弃但不删、不改签名**`）与 `docs/adr/0007-reconnect-state-machine-ownership.md:26`（同一历史接缝）是现行已裁决策，不是过期状态。
- `doc/network-audio-source-spec.md:26`「RFC 7233 已废弃」是对 RFC 事实的引用（现行为 RFC 9110），无债。
- `doc/bad-input-spec.md:162` / `:632` 的「（23.8 / 27.3 / 15.3 / 27.9 s，TIMEOUT 120）」属 2026-11-07 时点更正、`:159` 的 `TIMEOUT 240` 属 2026-11-06 时点，均被 `doc/test-integrity-spec.md:320`（#580 注记：4 个 badinput 目标 `TIMEOUT 60`）与 `sdk/test/CMakeLists.txt:248-251,262` 超越；但盘点范围把「14 目标 / 8 组 / deprecated」列为主债，BadInput 的 120 → 60 作为同一族旧 TIMEOUT 值登记在此，供 #638 决定是否并入 `bad-input-spec.md` 的时点注记；按现有纪律属于「已有后续注记（`test-integrity-spec.md:320`）覆盖」，本表不单列条目。

---

## 5. 旧计划 / 分析类文档的横幅状态

| # | 文件（最后一次改动） | 顶部/文内是否已有历史横幅或时点注记 | 仍残留的过时事实 | 建议处置 |
|---|---|---|---|---|
| 5-1 | `doc/SoundBridge_Complete_Analysis.md`（451 行；最后改动 `cf6a95cdd` 2026-11-08） | **无顶部横幅**。仅有局部注记 `:158 > **2026-11-07 事实更正（#76 实测）**：以下 3.2 是**未落地的历史优化设想**，不是现状描述...`（只覆盖 §3.2） | 全文以未落地的「控制流/数据流双线程模型」为骨架：`:156` 标题 `### 3.2 优化方案：双线程模型` 之外的 `:164-175` 职责表与架构图、第四部分 `:267-321` 的双线程测试方案、`:428-437`（`### 4.8 CI/CD 集成建议`）、`:441-451` 参考文献（Chromium / Android Handler / Apple GCD / SDL wiki）都仍以现状口吻呈现；无成文日期或「历史」标识 | **历史横幅**（#639：文首加「2026 年历史分析报告，§3.2 及 §4 基于未落地的双线程设想，现行线程契约以 `doc/player-state-contract.md` 为准」） |
| 5-2 | `doc/开发方向建议.md`（166 行；最后改动 `bb87f6865` 2026-11-15） | **无顶部横幅**。局部注记：`:107`（2026-11-08 #94 口径）、`:118`（2026-11-07 地图 #75，保持三态）、`:142`（2026-11-11 网络音频源收口）；文末 `:156-166` 时点注记（2026-11-15，#168：P1/P2/P3 已落地、P4 DASH 不可行；六个方向与推荐优先级保留作历史记录） | `:8`「目前 `ExtractorFactory` 通过 `switch + enum` 创建提取器，新增格式时需同时改动 map/enum/factory 分支」已不成立：现行 `sdk/extractor/ExtractorFactory.h:47-67` 提供 `REGISTER_EXTRACTOR` / `REGISTER_EXTRACTOR_WITH_SNIFF` 注册宏，`.cpp:39` 有 `sniffExtensionByMagic`；`:12-17` 的「建议目标 / 分阶段落地（增加注册宏等）」已是既有实现；文末注记只声明「六个方向保留作历史记录」，但没有顶部横幅，正文「现状观察」仍会被当作现状 | **历史横幅**（#639：文首加历史横幅，指向 `streaming-playback-spec.md`、ADR 0004/0005、`live-source-spec.md` 等现行文件） |
| 5-3 | `doc/流式方案介绍.md`（188 行；最后改动 `b09b4e51f` 2026-11-05） | **已有完整顶部横幅**：`:3-13 > **历史文档（2026-11-05 标注）** ... 本文件不再维护，不得与新规格两套口径并存；保留作历史参考，偏差清单见 #43 的 resolution comment。`（指向 `streaming-playback-spec.md` 与 `GLOSSARY.md`）；`:15-18 > **后续偏差补充（2026-11-05，#59）** ...`；`:20` 说明「历史措辞不回改」 | 正文 original 8 处偏差均由横幅声明为历史保留，属预期；无未标注的现行口吻事实。仅 `:1` 文件头含 UTF-8 BOM（非内容债） | **维持界外**（已有横幅覆盖） |
| 5-4 | `doc/2026-04-02-sdl-push-mode-refactor-plan.md`（583 行；最后改动 `da8296bd2` 2026-04-03） | **无横幅**。`:3 > **For agentic workers:** ...` 是 superpowers 计划模板，不是时效声明；24 个 `- [ ]` 步骤、0 个 `- [x]` 已勾选 | 计划目标与任务均按重构前状态书写：「移除 `AudioDataCallback` 接口」（`:6`、`:19`、`:28`）、「新增 write/clearQueue/getQueuedBytes 接口」（`:17`、`:29`）；而现行 `sdk/audio/device/AudioDevice.h:12,37-39` 已是 push 模式（注释 `Push mode: use write() to push audio data, no callback needed.`；`write(const void *data, size_t len)`、`getQueuedBytes()`、`clearQueue()` 均已存在），`sdk/` 下已无 `AudioDataCallback`；任务复选框却全部未勾，易被误读为待办 | **历史横幅**（#639：文首加「2026-04 历史实施计划，重构已落地（SDL push 模式为现行实现），步骤复选框未回填」） |
| 5-5 | `doc/test_coverage_design.md`（185 行；最后改动 `2e4fb8a3b` 2026-11-29） | **无顶部横幅**。局部标注已有：`:3-5` `**文档版本**: v3.0` / `**更新日期**: 2026-04-08` / 目标含「当前 33%」；`:33` `## 2. v2.0 覆盖率快照（2026-04-08 首测，历史快照，勿作基线）`；`:47` `### 覆盖率提升记录（口径不明，勿引用）`；`:185` 注明 35% 后由 `35476f5ee` 降至 33%（现值见脚本） | `:85-90 ### 待实施` 与 `:144-152 ## 5. 后续提升计划` 仍把 `test_error_bridge.cpp`、`test_player_callbacks.cpp` 列为待新建测试文件，实测 `sdk/test/unit/` 无这两个文件（35 个文件中无此名）；`:180`「计划目标: 统一测试框架 + 覆盖率门禁」与现行双轨 + 15 目标口径不符；全文以「待实施」口吻叙述 2026-04 计划 | **历史横幅**（#639：文首加历史横幅，保留既有局部标注，指向 `scripts/coverage/run_linux.sh`、`sdk/test/CMakeLists.txt:327`、`doc/test-integrity-spec.md`） |
| 5-6 | `doc/test_implementation_plan.md`（373 行；最后改动 `dc1db2a7e` 2026-12-16） | **已有顶部注记**：`:7 > 2026-12-16 #566 注记：本计划为 2026-04-06 v1.1 历史文档，覆盖率数字口径不明且已过期，勿引用为门禁证据；:14 的 35% 是 MusicPlayer.cpp 分支覆盖，不是门禁阈值。当前门禁真源见 scripts/coverage/run_linux.sh。`；`:3-5` 版本 v1.1 / 2026-04-06 / 目标 66.3% → 80%+ | 正文 `:14-20` 的旧覆盖率表与「80%+」计划目标均被 `:7` 明确标为历史；旧文件引用（如 `AudioDecodeProcess.cpp`）作为历史计划对象保留，无新增未标注过期断言 | **维持界外**（已有顶部历史注记覆盖） |
| 5-7 | `doc/parallel-implementation-env.md`（127 行；最后改动 `ed02cf937` 2026-11-07） | **已有历史横幅**：`:1` 标题含「坏输入 effort，历史归档」；`:3-13 > **历史文档（2026-11-07 归档）** ... 分支名与目录已经过时 ... 第三节「五个坑」仍然有效 ... 测试分组见 sdk/test/CMakeLists.txt（2026-11-06 起按耗时拆为四组 ctest）。`；`:15-29 ## 哪些还有效（2026-11-07 复核）` 与「已过时：…」 | 横幅旁的计数仍过期：`:13`「按耗时拆为四组 ctest」不完整；`:27-29 已过时：集成分支名、ctest -R sdk_unit_tests 跑全量（现在是 14 个目标：7 个 TestSdkSuite 分组 + 快集 / 坏输入四段 / sdk_streaming_tests / sdk_interaction_tests，2026-11-07 起 sdk-windows.yml 用 ctest -j4 跑）...`——当前 **15 个目标**（漏 `sdk_app_ui_tests`，且 7 个 legacy 与 4 个 badinput 的 TIMEOUT 已改 60）；`:101` 的 `sdk/test/CMakeLists.txt:62-65` 已漂移（`SDK_TEST_PATH` 现于 `:65-69`，属 #611 D3 界外）；`:53`/`:68`/`:71`/`:89-90` 的旧 worktree 路径与单目标 `ctest` 命令受横幅声明约束，正文保留 | **纯新增注记**（#639：在 `:29` 的「已过时」条后追加一行「2026-12-19 #636 续注：ctest 现 15 目标（+`sdk_app_ui_tests`，ADR 0017）；legacy / 坏输入四段 TIMEOUT 60，快集 / streaming / 交互 180；行号 `:62-65` 漂移不回填」） |
| 5-8 | `docs/superpowers/plans/2026-03-30-extractor-doctest-migration.md`（144 行；最后改动 `00f89318d` 2026-03-31） | **无横幅**。`:3` 为 superpowers agentic 计划模板；14 个 `- [ ]` 步骤、0 个 `- [x]` | 计划写于 2026-03-30（早于 #359 评估与 #568 裁决）：`:7 Architecture: Keep the current dual-runner model. UnitTests remains the main doctest target for new work, while TestSdkSuite stays as the transitional smoke/spec harness.`（把 legacy 称作「过渡性」）；`:25` 只列 `sdk_unit_tests` / `sdk_extractor_spec_tests` / `sdk_media_smoke` 三个目标；`:35` 引用 `sdk/test/TestSdkSuite.cpp:576-827` 裸行号；全部任务复选框未勾选，易被当作待执行清单。现状：#359 评估与 #568（`doc/test-integrity-spec.md:389,443`）裁定双轨维持，extractor 已迁入 doctest（`sdk/test/unit/test_extractor.cpp` 存在） | **历史横幅**（#639：文首加「2026-03-30 历史迁移计划；#568 已裁维持双轨，不再迁移/删除；步骤复选框未回填」） |
| 5-9 | `doc/class-uml.drawio`、`doc/class-uml.png`（最后改动：drawio / png 均为 `baaf4a514` 2023-10-03；前序 `a05e12b63`、`5dc80ffbc` 2023-09-23） | **无任何横幅、日期或「历史」标注**；文件是 drawio 源与导出 PNG，被 `doc/README.md:27` 当现行类图嵌入 | 图内是 2023 年架构（drawio 中可检索到 `MusicPlayerImpl`、`CDataSource`、`WAVExtractor`、`ExtractorFactory`、`getSize` 等；`ExtractorFactory` 仍按当时签名，现行 `ExtractorFactory.h:47-67` 是宏注册 + `DataSourceBase*` 嗅探；现行 `sdk/` 已含网络源、HLS/ICY、流式播放任务、`SoundBridge` 公开 API 等大量新结构）。图没有说明年代或适用范围 | **历史横幅**（#639：在 `doc/README.md` 的图片段加「2023-09/10 历史类图」说明或移入历史区；按 #637 的索引改造由 `doc/README.md` 侧落地；图文件本身在 #639 裁是否保留旧图/重绘） |

---

## 6. 边角面：根 `AGENTS.md` 与 `docs/agents/**`

| # | 文件:行 | 当前摘录 | 事实真源 | 建议处置 |
|---|---|---|---|---|
| 6-1 | `AGENTS.md:42` | `\| 测试总入口 \| sdk/test/CMakeLists.txt, sdk/test/TestSdkSuite.cpp \| CTest 分组都从这里注册 \|` | 第 15 个目标 `sdk_app_ui_tests` 注册在 `app/CMakeLists.txt:124-128`（`sdk/test/CMakeLists.txt:219-221` 注释亦写明「注册在 app/CMakeLists.txt，不在本文件」）；`AGENTS.md:41` 仅把 `app/CMakeLists.txt` 列为构建入口 | **现状修正**（#637：补「`sdk_app_ui_tests` 在 `app/CMakeLists.txt`」） |
| 6-2 | `AGENTS.md:105` | `- **CI 有三个工作流**：sdk-coverage（Linux x86_64，含覆盖率门禁）、sdk-windows（windows-latest + MinGW）与 invariants（轻量静态审计，覆盖 doc/** / docs/** 等纯文档提交）。...` | 实际 `.github/workflows/` 有 **4 个**：上述三个 + `release-windows.yml`（Windows 发布流水线，新增于 2026-12-03 `c87862f77`；当前 HEAD `decd7dc53`）。`:105` 写于 2026-12-13（`134fa2182`），当时已漏 release-windows | **现状修正**（#637：改为四个工作流，补 `release-windows` 触发与 G1–G4 一句话） |
| 6-3 | `AGENTS.md:108` | `三个工作流的 push 都只对 master 生效，分支验证走 pull_request；需要单独验证某个分支用 gh workflow run <name> --ref <branch>。` | `sdk-coverage.yml` / `sdk-windows.yml` push 仅 `master` 且带 paths；`invariants.yml` push 仅 `master` + paths，但 `pull_request` **无条件**运行（无 paths，#579，`invariants.yml:11-12`）；`release-windows.yml:25-29` 由 `push.tags: ['v*']` 与 `workflow_dispatch` 触发，不是 push 到 master。「三个工作流 push 只对 master」以偏概全且漏 release | **现状修正**（#637：与 6-2 同批改写为四条 workflow 的触发摘要） |
| 6-4 | `AGENTS.md:129` | `...纯 doc/ / docs/ / AGENTS.md 提交不触发 sdk-coverage / sdk-windows：两者的 push 与 pull_request 都带 paths 过滤（CMakeLists.txt / cmake/** / app/** / scripts/** / sdk/** / workflow 自身），这类提交不出现在这两条 workflow 的 run 列表里属预期；...` | `doc/**`、`docs/**`、`AGENTS.md` 仍不在两条主 workflow 的 paths，主干结论成立；但 2026-12-18 #631 后 paths 是 `.github/workflows/**`（所有 workflow，不再是「workflow 自身」），并新增 `VERSION`、`THIRD-PARTY-NOTICES.txt`、`licenses/**`、`installer/**`（`sdk-windows.yml:16-48`、`sdk-coverage.yml` 同构） | **现状修正**（#637：括号内路径清单更新为 #631 后的 paths，保留「纯文档不触发主 workflow」结论） |
| 6-5 | `AGENTS.md:123` | `sb_test::processId()），坏输入 55 例按实测耗时切成四段（24/27/15/28 s）摊到各核，` | `sdk/test/CMakeLists.txt:214-216` 明写：2026-11-29 复测 `-j4` 最坏值为 duration 17.14 s / frames 28.65 s / tags 25.38 s / rejection 28.88 s，「2026-11-07 的单段约 24 / 27 / 15 / 28 s 与关键路径钉在 95 s 的旧记载作废」；`AGENTS.md:123` 仍在用作废数字说明分段依据 | **现状修正**（#637：改为 2026-11-29 复测值或改为不带数字的「按实测耗时切成四段」） |
| 6-6 | `AGENTS.md:3-5`（及历史注记 `:181`、`:183`） | `**Generated:** 2026-04-03` / `**Commit:** aa517ed07` / `**Branch:** master` | 头部三行是生成时点元数据；文件后续被多次追加（最后改动 `ab8ce55af` 2026-12-17），当前 master 为 `050487359`。文档内现行计数用「15 个目标」正确（`:107`：`audit_ctest_properties()` 校验 15 个目标），无过期目标计数；`:181`「本地 ctest -R ^sdk_ -j4 14/14 ×2」与 `:183`「本机 ctest -R ^sdk_ -j4 14/14（69 s）全绿」是带日期（2026-11-13 / 2026-11-21，早于第 15 个目标注册）的历史注记，按「既有行不动」保留。三行生成元数据不构成错误，但读者可能把 `aa517ed07` 当作最近一次同步点 | **维持界外**（#639 可裁：保留生成元数据即可，或加一行「生成后以追加注记为准；现状见 master」） |
| 6-7 | `docs/agents/issue-tracker.md`、`triage-labels.md`、`domain.md` | `issue-tracker.md:40-41`：`wayfinder:map` / `wayfinder:<type>`（`research`/`prototype`/`grilling`/`task`）与 GitHub 原生依赖；`triage-labels.md:5-11`：五角色 `needs-triage` / `needs-info` / `ready-for-agent` / `ready-for-human` / `wontfix`；`domain.md:7-15`：单上下文 `GLOSSARY.md` + `docs/adr/` 位于根 | 仓库 `gh label list` 实际含 `wayfinder:map`、`wayfinder:research`、`wayfinder:prototype`、`wayfinder:grilling`、`wayfinder:task` 及五个 triage 标签；`GLOSSARY.md` 已跟踪、`docs/adr/` 有 24 个 ADR。三份文档与现状一致，无过期计数或失效路径；其通用技能写法（`src/<context>/docs/adr/` 为条件分支、`GLOSSARY-MAP.md` 为「若存在」）不是本仓事实断言。`AGENTS.md:175` 只列五个默认 triage 角色、未列 `wayfinder:*`，但 `:171-173` 指向 `docs/agents/issue-tracker.md`，后者已覆盖，不构成矛盾 | **维持界外**（`docs/agents/**` 核对一致，无债；不在本次重写范围） |

**`AGENTS.md` 其他核对通过项**：`:80-91` 回归 / 审计命令与真源一致；`:93`「33% 门禁，真源 = `sdk/test/CMakeLists.txt` 的 `SB_COVERAGE_MIN_PERCENT` 与 `scripts/coverage/run_linux.sh` 的 `MIN_PERCENT` 默认值」准确；`:113` 的 `cmake_minimum_required(3.5)` 引用正确（与 README:37 的过期 3.2 形成对照）；`:107` 的 15 目标描述正确。

---

## 7. 界外与既有裁决登记

| 事项 | 登记位置（本次所见） | 依据 | 处置 |
|---|---|---|---|
| 既有 `文件:行` 漂移不回填、不设机械检查 | `docs/adr/0017...:11`（`sdk/test/CMakeLists.txt:185-192`）；`doc/observability-contract.md:316` 与 `doc/streaming-playback-spec.md:328`（`sdk/test/CMakeLists.txt:223`）；`doc/parallel-implementation-env.md:101`（`sdk/test/CMakeLists.txt:62-65`）；`doc/bad-input-spec.md:724`、`doc/live-source-spec.md:443-444` 为已登记的同类先例 | #611 D3（「42 处漂移不回填、不设机械检查」）；`doc/test-integrity-spec.md:495` 不回填 `docs/research/*`；`doc/format-support.md` 等已有同规则 | **维持界外**（仅登记；`doc/testing_arch_design.md:160` 的 `:309` 因该文件被 #637 点名作现状修正，见 1-6） |
| 脚本行为 | `scripts/run_sdk_tests.ps1:45` 硬编码 legacy 分组；`scripts/coverage/run_linux.sh:17` 等 | 票面约束「不修改代码/构建/测试/脚本/workflow」 | **维持界外**（见 1-5） |
| 既有 `docs/research/*.md` | 27 份 | 票面约束 + #611 D3 | **维持界外**（本文件为 `docs/research/` 新增一份盘点快照，不回填旧快照） |
| `GLOSSARY.md` | 根目录（已跟踪） | 票面约束 | **维持界外** |
| 代码/构建/测试/CI 配置 | — | 票面约束 | **维持界外** |

---

## 8. 建议地图 #635 裁决拆分

> 下面把 40 条按「谁改、怎么改」归到三张裁决票；同一文件的多条尽量同票，避免两张票改同一文件。§0.1 的计数可直接作为三票的 scope 计数。

### 8.1 #637 —— 入口与设计文档的现状修正（点名文件：`README.md`、`doc/README.md`、`doc/testing_arch_design.md`、`AGENTS.md`）

- **`README.md`**：1-1（`:340` `sdk_all_tests` → `sdk_extractor_iso_tests`）、1-2（`:37` VERSION 3.2 → 3.5）、1-3（`:330-351` CTest 分组与「所有单元测试」表述）、1-4（`:376` extractor 回归目标）；可选吸收 1-5 的一句澄清。
- **`doc/README.md`**：2-1、2-2（两处 `todo`）、2-3（知乎外链）、2-4（旧类图入口）、2-5（补齐规格/ADR/研究/历史索引；与 5-9 的 `doc/README` 侧同一处编辑）。
- **`doc/testing_arch_design.md`**：1-6（`:160` 门禁锚点 `:309` → `:327`）、1-7（`:68`/`:242` 不存在的 `test_media_smoke.cpp`）、1-8（`:99-100` `sdk_unit_tests` 不是全量）、3-2（`:10,41,55`「已废弃/deprecated」→ #568 双轨维持）、3-3（`:9,14,17,240-242` 统一 doctest / 迁移进度）。**不重写**已带「2026-04 快照」限定的覆盖率章节（`:15,110-135`）；`doc/testing_arch_design.md` 不在「既有行不动」的规格/ADR 名单内，故用现状修正而非纯注记。
- **`AGENTS.md`**：6-1（`:42` CTest 注册总入口）、6-2（`:105` 三个 → 四个工作流）、6-3（`:108` push 触发范围）、6-4（`:129` #631 后的 paths 清单）、6-5（`:123` 作废的 24/27/15/28 s → 2026-11-29 复测值）。6-6（生成元数据）与历史注记 `:181,183` 的 14/14 **不归本票**，留 #639 或维持。
- **建议验收口径**：改完后 `README.md`、`AGENTS.md` 中出现的每个 `ctest -R` 名称都能在当前 15 目标表里找到；`doc/testing_arch_design.md` 不再出现「已废弃」「所有测试使用 doctest」「`test_media_smoke.cpp`」「`sdk/test/CMakeLists.txt:309`」；`doc/README.md` 无 `todo`、无旧图直嵌。

### 8.2 #638 —— 规格 / ADR 时点陈述的注记口径（既有行一字不动）

- **需要新增注记（3 条）**：
  - 3-1 / `docs/adr/0017...:11`（自相矛盾：14 vs 标题 `:20` 的 15；TIMEOUT 1500/120 旧档；`24/27/15/28` 记录已作废）：在 ADR 末尾追加时点注记，写明现行 15 目标、TIMEOUT 现值（legacy 60 / badinput 60 / unit·streaming·interaction 180 / app_ui 120）、`sdk/test/CMakeLists.txt` 现行注册区间与 #611 D3 漂移声明；`:20` / `:33` 不动。
  - 4-1 / `doc/streaming-playback-spec.md:208,209,320,322,328`：文末续注 14 → 15、TIMEOUT 现值、`:223` 锚点漂移；`:320/:328` 保留为 2026-11-08 时点记录。
  - 4-2 / `doc/player-state-contract.md:386,444,448,450,452,455,456`：在文末 #533 时点注记（`:468-477`）续写第 2 条，登记 14 → 15 与 TIMEOUT 现值；已有覆盖度 15 → 24 行的第 1 条保持。
  - 4-8 / `docs/adr/0012-app-ui-contract.md:23,31`：末尾加一行指向 ADR 0016 / 0017 与 `doc/app-ui-spec.md` §9.7 的注记；不改「暂不引入自动化 UI 测试」的决策正文。
- **已有注记覆盖、仅确认即可（5 条）**：4-3（`observability-contract.md` 尾部 `:349-350`）、4-4（`network-audio-source-spec.md:296-297`）、4-5（`buffering-switching-spec.md:396-397`）、4-6（`live-source-spec.md:435-436`）、4-7（`app-ui-spec.md:1525` 紧邻 `:1528` 落地更新）。建议 #638 在裁决里写明「这 5 处维持原行，不再补第二条注记」；若要求「正文旧 14 行旁必须有就地指针」，则这 5 条改为纯新增指针行（需 #638 裁决口径）。
- **建议裁决口径（供 #638 采用）**：① 今后任何「目标数 / TIMEOUT / 用例数 / 覆盖度行数」类时点值变更，只在文档**文末统一的「时点注记（日期，#票）」**登记一次（如 #533 模式），不在旧行旁逐处插针；② 注记必须写「当时的数 → 现在的数 + 真源位置」，且**注明旧值所在行号**以便审计；③ 行号漂移按 #611 D3 只登记不回填；④ 规格/ADR 既有行永不改写为现值，避免二度腐败。
- **BadInput 120 → 60 的归属**：`doc/bad-input-spec.md:159,162,632` 的旧 TIMEOUT 值已被 `doc/test-integrity-spec.md:320,387` 覆盖；是否在 `bad-input-spec.md` 文末再补一条「四段 TIMEOUT 120 → 60」由 #638 按同一口径决定（本盘点不单列条目、不计入 §0.1 的 40 条）。

### 8.3 #639 —— 历史横幅与边角面（旧计划 / 分析、`docs/superpowers`、类图、`AGENTS.md` 边缘、`docs/agents`）

- **加历史横幅（6 条）**：5-1（`SoundBridge_Complete_Analysis.md`）、5-2（`开发方向建议.md`）、5-4（`2026-04-02-sdl-push-mode-refactor-plan.md`）、5-5（`test_coverage_design.md`）、5-8（`docs/superpowers/plans/2026-03-30-extractor-doctest-migration.md`）、5-9（`class-uml.drawio` / `.png`，配套 `doc/README.md` 的 2-4）。
- **纯新增注记（1 条）**：5-7（`parallel-implementation-env.md:27-29` 的 14 目标 → 15 目标 + TIMEOUT 现值；`:13` 的「四组 ctest」一并续注；`:101` 行号漂移只登记）。
- **已有横幅/注记覆盖，维持（2 条）**：5-3（`流式方案介绍.md` 顶部 2026-11-05 横幅 + #59 补充）、5-6（`test_implementation_plan.md:7` #566 顶部注记）。
- **边角面（2 条）**：6-6（`AGENTS.md:3-5` 生成元数据与历史注记 `:181,183` 的 14/14——建议维持，不要求刷新生成头）、6-7（`docs/agents/**` 三文件与仓库标签/目录实测一致，建议维持不重写；`AGENTS.md:175` 的五角色与 `issue-tracker.md` 的 `wayfinder:*` 分工可在 #639 一句话说明，不改表）。
- **建议验收口径**：上述 6 份（组）旧文档文首均可在 10 秒内看到「历史文档 / 时点 / 现行真源」三要素；`doc/README.md` 的旧类图入口与 2-4 同步处理；不改 `docs/agents/**` 的通用技能条款，不新增 workflow 或脚本。

---

## 9. 附：本次核对使用的一手命令/位置（可复现）

- 目标清单：`sdk/test/CMakeLists.txt:80-146`（7 legacy）、`:236-286`（7 UnitTests）、`app/CMakeLists.txt:124-128`（`sdk_app_ui_tests`）；`app/CMakeLists.txt:124` 的 `add_test(NAME sdk_app_ui_tests` 与 `:127` `TIMEOUT 120`。
- TIMEOUT 变更依据：`sdk/test/CMakeLists.txt:77-79`（legacy 1500 → 60）、`:214-216`（旧实测作废与 2026-11-29 复测值）、`:244-251,262`（180 / 60）。
- workflow 真源：`.github/workflows/sdk-windows.yml:16-48`（push / pull_request paths）、`.github/workflows/sdk-coverage.yml:1-28`、`.github/workflows/invariants.yml:11-17,42-43`、`.github/workflows/release-windows.yml:25-29`；`git log --diff-filter=A --format='%ci %h %s' -- .github/workflows/release-windows.yml` → `c87862f77 2026-12-03`。
- 双轨裁决：`doc/test-integrity-spec.md:389`（#568 注记）、`:443`（#568 注记（第 8 条））、`:320`（#580 注记：15 个目标属性）、`:495-500`（#618 计数 / 不回填 `docs/research/*`）。
- 提交日期：`git log -1 --format='%ci %h %s' -- <file>`：`AGENTS.md` → `ab8ce55af 2026-12-17`；`docs/adr/0012...` 日期见 `:4`（2026-11-21）；`docs/adr/0017...` 日期见 `:4`（2026-11-22）；`doc/class-uml.*` → `baaf4a514 2023-10-03`（前序 `a05e12b63` / `5dc80ffbc` 2023-09-23）。
- 标签核对：`gh label list`（含 `wayfinder:map` / `wayfinder:research` / `wayfinder:prototype` / `wayfinder:grilling` / `wayfinder:task` 与 `needs-triage` / `needs-info` / `ready-for-agent` / `ready-for-human` / `wontfix`）；`git ls-files GLOSSARY.md` 有输出；`ls docs/agents` → `domain.md`、`issue-tracker.md`、`triage-labels.md`。
- 扫描脚本与中间文件均在仓库外临时目录，未进入 git；本文件为本次唯一新增的受跟踪文件。
