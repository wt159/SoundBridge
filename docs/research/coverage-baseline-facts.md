# 事实核对：覆盖率口径（门禁 33% / 33.17% / 77.6% / 79.7%）

> 时点快照：**2026-11-29**，`master` = `7912e9aaf`。取证票：#342（父地图 #338）。
> 取证方式：只读源码行号 + `gh run view <id> --log` 原始日志 + `gh run list` / `gh api` + 只读 `git log`。
> **未改任何文档 / 源码，未跑本地覆盖率，未动 git（无分支、无 commit、无 push）。** 事实与推断分开标注；行号会漂移，以「文件:行 + 原句」为准。

## 0. 结论

1. **门禁真源 = 33%**，两处硬编码一致：`scripts/coverage/run_linux.sh:17` 与 `sdk/test/CMakeLists.txt:309`。`35%` 自提交 `35476f5ee`（2026-04-12「ci: lower coverage gate to baseline」）起作废。
2. **最近实测 = 79.7%（7136 / 8955 行）**，run `46172946103`（`7912e9aaf`，2026-11-28）；同日更早的 `46171072155`（`fc936578f`）同为 79.7%。
3. **`77.6%` 不是另一个口径**：它是同一条 coverage 作业在 2026-11-11 的输出（5691 / 7334 行），只是分母比今天小 1621 行。**已确证**，非局部 extract、非旧脚本。
4. **`33.17%` 是 2026-04-08 首测值**（同一 `--extract` 口径），此后 7 个月无人更新；两份设计文档与 `sdk/test/AGENTS.md` 仍在引用它。
5. **过期记载**：`35%`（两文档 4 处）与 `33.17%`（3 处引用）已过期；`77.6%` 数字为真但缺时点标注，易被误读为现值。

## 1. 逐个数字的四列核对

| 数字 | 出处（文件:行 + 原句） | 统计范围 | 是否仍成立 |
| --- | --- | --- | --- |
| **33%**（门禁） | `scripts/coverage/run_linux.sh:17` `MIN_PERCENT="${SB_COVERAGE_MIN_PERCENT:-33}"`；`sdk/test/CMakeLists.txt:309` `"SB_COVERAGE_MIN_PERCENT=33"` | 不随实测变化，只比对行覆盖率 | **成立，且是唯一真源** |
| **35%**（门禁，旧写） | `doc/test_coverage_design.md:5`「建立 Linux-only 覆盖率采集、报告与 35% CI 门禁」；`:45`「Linux 门禁 35%」；`:183`「CI 门禁改为 35%」；`doc/testing_arch_design.md:136`「Linux 门禁 35%」；`:247`「35% 门禁之上」 | 同上 | **过期**（2026-04-12 起为 33%） |
| **33.17%**（实测） | `sdk/test/AGENTS.md:54-55`「## CODE COVERAGE (Linux only, 2026-04) / 当前整体 SDK 覆盖率：**33.17%**」；`doc/test_coverage_design.md:45`；`doc/testing_arch_design.md:15`、`:123`、`:136` | sdk 业务 cpp（排除 `sdk/test`、`sdk/3rdparty`），行覆盖 | **过期**（2026-04-08 首测，现值 79.7%） |
| **77.6%**（实测） | 根 `AGENTS.md:126`「attempt 2 `completed/success`（14/14、73.48s、`Lines coverage 77.6% ≥ 33%`）」 | 同一脚本、同一 extract 范围，分母 7334 行 | **数字成立、时点过期**（2026-11-11）；`≥` 句式非日志原文，见 §4 |
| **79.7%**（实测） | 本次取证：run `46172946103` / `46171072155` 日志 | 46 个 CU / 8955 可执行行 | **现值（2026-11-28）** |
| 66.3% → 75.5%（另一套「提升记录」） | `doc/test_coverage_design.md:47-56` | 未说明（与同文件 33.17% 表并列且互斥） | **口径不明，勿引用** |

## 2. 脚本的实际统计范围（`--extract` 清单与排除项）

- **执行**：`ctest --test-dir "${BUILD_DIR}" -R sdk_`（`run_linux.sh:29`）——只跑注册名以 `sdk_` 开头的用例：`sdk_core_tests` / `sdk_resample_tests` / `sdk_decode_tests` / `sdk_player_tests` / `sdk_all_tests` / `sdk_media_smoke` / `sdk_extractor_spec_tests` / `sdk_unit_tests` / `sdk_streaming_tests` / 四个坏输入目标 / `sdk_interaction_tests`（`sdk/test/CMakeLists.txt:76-260`）。
- **采集**：`lcov --capture --directory "${BUILD_DIR}"`（`:33-37`），`--rc branch_coverage=0`（`:18`）→ **只算行覆盖，不算分支**。
- **保留（白名单）**：`find "${ROOT_DIR}/sdk" -type f \( -name '*.cpp' -o -name '*.cc' -o -name '*.cxx' \) ! -path "${ROOT_DIR}/sdk/test/*" ! -path "${ROOT_DIR}/sdk/3rdparty/*"`（`:41-46`）→ 当前 48 个业务 CU，`lcov --extract`（`:53-58`）后 genhtml 报 **46 entries / 8955 可执行行**。
- **排除（黑名单，日志原文）**：`app/*.cpp|.h`、`app/tests/*`、`build/**/moc_*.cpp`、`build/**/qrc_res.cpp`、`sdk/3rdparty/dist/include/{boost,FLAC++}/*`、`/usr/include/x86_64-linux-gnu/qt5/**`；总计 `Removed 401 files`。不统计头文件。
- **门禁判据**：只解析 summary 的 `lines`（`:79`），`awk` 比较 `< MIN_PERCENT`（`:90`）。

## 3. 证据：最近两条成功 run（+ 77.6% 那次）

| run | commit | 时间（UTC） | 日志原文（截取） |
| --- | --- | --- | --- |
| `46172946103` | `7912e9aaf` | 2026-11-28 17:54 | `Found 46 entries.` / `lines......: 79.7% (7136 of 8955 lines)` / `Lines coverage : 79.7%` / `Minimum threshold: 33%` / `PASS: coverage meets threshold` |
| `46171072155` | `fc936578f` | 2026-11-28 17:33 | `Found 85 data files …` / `Removed 401 files` / `lines......: 79.7% (7136 of 8955 lines)` / `Minimum threshold: 33%` |
| `43059521478`（attempt 2） | `c1e8b43da` | 2026-11-11 17:27 | `lines......: 77.6% (5691 of 7334 lines)` / `Lines coverage : 77.6%` / `Minimum threshold: 33%` |

> 注：2026-04-08 ~ 2026-05 的早期 run 日志 GitHub 已回收（`gh run view` 返回 `HTTP 410`），`33.17%` 无法再用日志复验，只能靠文档 + 降门槛提交交叉印证（`35476f5ee` 说明「align with the repository's current documented SDK coverage」，即把 35 降到当时实测基线）。

## 4. `77.6%` 的来源判定

- **确证**：该数是同一条 coverage 作业（`run_linux.sh` 第 5 步）打印的 `Lines coverage : 77.6%`，与 `Minimum threshold: 33%` 同屏，分母 7334 行。**不是**局部目录 extract，**不是**历史脚本变体——脚本三个提交（`7a50f9b88` / `482aef79d` / `35476f5ee`）的 `--extract` 规则完全一致，只有门禁默认值从 35 改到 33。
- **推断**：根 `AGENTS.md:126` 写成 `` `Lines coverage 77.6% ≥ 33%` ``，这个 `≥` 句式脚本从不输出（脚本输出 `Lines coverage : X%`、`Minimum threshold: Y%`、`PASS: coverage meets threshold`），是作者对两条日志的合并转写。数字真，句式是二手。
- **推断（33.17% → 77.6% 为何差 2.3 倍）**，按证据强弱：
  1. **测试真实增长（主因）**：11 月五次实测 76.6 → 76.7 → 77.6 → 79.7 → 79.7（`42347865774` / `42442016087` / `43059521478` / `46171072155` / `46172946103`），单调上升；同期分母 7334 → 8955 行，说明代码与用例同时在长。4 月时 extractor / decoder 大量路径依赖真实媒体素材，CI 上跑不动，这些 CU 的分子接近 0。
  2. **分母口径变化（弱，无法验证）**：若 4 月那次 `--extract` 因路径前缀不匹配而近乎全放行，`app/`、`3rdparty` 的计行会把百分比稀释到 33% 量级。但脚本 `--extract` 逻辑自首版未变，且早期日志已 410，**无证据支持**，仅作备选。
  3. **lcov 版本差异（弱）**：`482aef79d`「harden for lcov 2.x」之前用的是 1.x，对「有 gcno 无 gcda」CU 的计入方式不同，可能压低分子/分母。同样无法复验。

## 5. 建议

- **真源定在代码，不写进文档**：门禁唯一事实是 `scripts/coverage/run_linux.sh:17` + `sdk/test/CMakeLists.txt:309`（两者必须同时改，否则 CMake 传入值覆盖脚本默认值）。文档一律写「阈值见这两处」，不复制数字。
- **实测值不进文档**（2 周内就从 77.6 变 79.7）。若必须写，格式固定为 `run <id>@<sha> = X%（分母 N 行）`。
- 四处旧记载的处置：
  - `doc/test_coverage_design.md` → **改写**：`:5` 的 35% 换成「门禁见脚本」；`:45` 表脚注「Linux 门禁 35%」→ 33%；`:183` 保留为历史条目但补「已于 `35476f5ee` 降为 33」；`:47-56` 的 66.3%/75.5% 表标「口径不明，勿引用」（与同文件 33.17% 表互斥）。
  - `doc/testing_arch_design.md` → **标过期**：`:15`、`:123`、`:136`、`:247` 加「2026-04 快照 / 旧门禁 35%，现值见 CI」，正文不重写。
  - `sdk/test/AGENTS.md:54-66` → **改写**：`当前整体 SDK 覆盖率：33.17%` 改为「2026-04-08 首测 33.17%（现值见 CI）」，分类表加同一时点标注（该表本身就是 2026-04 数据）。
  - 根 `AGENTS.md:126` → **保留**（flake 观测留痕，不是基线声明），只把 `Lines coverage 77.6% ≥ 33%` 换成日志原文 `Lines coverage : 77.6%` 并补 `(5691/7334 行, 2026-11-11)`；根 `AGENTS.md:87` 已正确声明 33% 与真源位置，**不动**。
