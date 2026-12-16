# 事实快照：覆盖率目标档位与反回退机制（2026-12-16 实测）

> 时点：**2026-12-16**，`master` = `6f23f38b4db5cf466afbf87013e3c483eb324495`（`6f23f38b4`，合并 PR #570 / 地图 #561 · #569 落地之后）。
> 取证票：#572（父地图 #571「覆盖率门禁的遗留（目标值规格 · 反回退机制）」）。
> 取证方式：只读 `gh run list` / `gh run view <id> --log` / `gh api actions/runs`、`git show` / `git diff` / `git count-objects`、本地直读 `scripts/coverage/run_linux.sh`、`sdk/test/CMakeLists.txt`、`.github/workflows/sdk-coverage.yml`、`scripts/audit_invariants.py`、`doc/test-integrity-spec.md`、`AGENTS.md`；外部包与工具事实取自 Ubuntu noble 包索引（packages.ubuntu.com）、lcov v2.0/v2.2 manpage 源码、diff-cover v7.4.0 源码/README 与 PyPI 元数据（curl）。**未跑本地覆盖率、未改任何代码 / CI / 文档规格 / 门禁**；快照仅通过 git plumbing 写入分支 `research/coverage-target-and-regression-facts`，主工作树保持 `master` 且干净。
> 事实与推断分开标注；行号会漂移，以「文件:行 + 原句」为准。上一份快照为 `docs/research/coverage-gate-facts.md`（分支 `research/coverage-gate-facts`，时点 `c3603f7c3`，2026-12-15）；本快照用当前 master 与最新 run 复核现值，不照抄旧值。

## 0. 结论（先看这里）

1. **现值复核 = 80.1%（7310 / 9129 行，46 个 CU）**：最新成功 run `49816608988` @ `6f23f38b4`（2026-12-16T14:12:35Z，push，`lines......: 80.1% (7310 of 9129 lines)`、`Minimum threshold: 33%`、`PASS: coverage meets threshold`、`Found 46 entries.`、`Removed 423 files`）。同日 PR run `49813185971` @ `3e9aa38b3` 同为 7310 / 9129（80.074%）。#566 落地后新增 2 个成功 run（另 1 个 PR run 失败是**故意的审计红取证**，见 §1.3），无走势反转。
2. **最近 21 个成功 run（2026-12-12 ~ 2026-12-16）分布更窄**：min **79.655%**（`48969149296`，7149/8975）、max **80.107%**（`49438634374`，7313/9129）；均值 **79.861%**、样本标准差 **0.148pp**（总体 0.144pp）、全距 0.453pp。按 lcov 打印的一位小数分布为 **79.7% ~ 80.1%**（21 个样本中 80.0/80.1 共 7 个，79.7 共 4 个，79.8 共 10 个）。
3. **相对现值的档位余量（按最新 7310 / 9129 与门禁实际比较口径：一位小数 `LINES_PCT < MIN_PERCENT` 判红）**：70% 余量 **924 命中行 / 可吸收 1321 行新增 0% 覆盖代码**；75% 余量 **467 行 / 可吸收 624 行**；78% 余量 **193 行 / 可吸收 248 行**；79% 余量 **102 行 / 可吸收 130 行**；**80% 余量仅 11 行 / 可吸收 14 行**。近 21 样本过线次数：33/35/70/75/78/79% 均 **21/21**；**80% 仅 6/21（精确口径）或 7/21（一位小数口径）**。
4. **低覆盖 CU 仍是两个历史遗留文件**：`sdk/extractor/asf/ASFExtractor.cpp` 129/579 = **22.3%**（未覆盖 450 行）、`sdk/extractor/mp3/ID3.cpp` 121/436 = **27.8%**（未覆盖 315 行），二者合计 765 / 1819 = **42.1%** 的全部未覆盖行、占分母 11.1%。若把二者补满，总命中 7310 → 8075 / 9129 = **88.45%**，足以给 78% 目标留出厚缓冲；补一个也到 83.5% ~ 85.0%。**可行性存在，但属产品/测试投入决策，不是数值上不可达。**
5. **双阈值语义**：现规格 `doc/test-integrity-spec.md:300-304`（§7.3 F-3）与 `:428`（§11.5）已钉死「33% 维持：门禁只防腰斩、不表达目标」「否决把覆盖率目标写进本规格 / 调高门禁」，且 #566 注记 `:304` 明写「不实施反回退/基线对比，另开规格」。本快照不改该立场，只给数值依据：**若保留目标，最稳做法是 33% 继续做唯一 CI 硬门禁，目标只做报告（非门禁步骤，参照现有 `Report streaming budget instruments (observation only, non-gating)` 的 `continue-on-error: true` 先例，`.github/workflows/sdk-coverage.yml:128-133`）**；若坚持把目标写成硬门禁，数值上只有 **70% / 75%** 还保有「地板」性质（余量 ≥ 467 命中行、可吸收 ≥ 624 行 0% 新代码）；**78% 起变成紧贴现值的棘轮；80% 余量仅 11 命中行，任何 0% 新 CU > 14 行或正常波动即红，不建议。**
6. **反回退方案 C（变更行覆盖）**：`lcov --diff` 在 noble 的 lcov 2.0 中存在但**语义不是 diff-coverage 百分比**——它是「用 unified diff 把旧版本的 tracefile 行号映射到新源码」（manpage 原文见 §4.1），且 lcov 2.2 manpage 已标 **deprecated and will be removed**；**不能拿 `lcov --diff` 当变更行覆盖门禁**。真正的变更行覆盖工具是 `diff-cover`：Ubuntu 24.04 noble universe 有 apt 包 **`diff-cover 7.4.0-3`**（all，42.6 kB，安装后 188 kB；依赖 `python3-chardet` / `python3-jinja2` 等），其源码自带 `LcovCoverageReporter`（直接吃 `business.info` 的 `SF:`/`DA:` 行，7.4.0 的 `COVERAGE_FILE_HELP = "coverage report (XML or lcov.info)"`）；PyPI 最新 `diff-cover 12.0.0` 要求 `Python >= 3.11`。**关键成本事实**：diff-cover 只用「HEAD 自己的覆盖率报告 + `git diff <base>...HEAD`」，**不需要基线 `.info`、不需要第二遍构建**；但 `actions/checkout` 默认 `fetch-depth: 1`，要补取 base commit（`fetch-depth: 2` 或 `git fetch --depth 1 origin <sha>`），**不能 `fetch-depth: 0`**（本仓 pack 336.75 MiB，本机 `git count-objects -vH` 实测）。增量时长估算 **< 1 分钟**（+base 补取与 apt 安装各数秒到数十秒，推断），现 job 14m57s、`timeout-minutes: 150`（`.github/workflows/sdk-coverage.yml:60`），余量充足。
7. **方案 A（同 job 双跑 merge-base vs HEAD）与方案 B（存 master 基线）复核**：A 需要第二遍覆盖率构建+测试，按最新分步实测（cmake 构建 3m38s + ctest 124.90s + lcov/genhtml 8s ≈ 5m52s，若 3rdparty 复用；完整冷跑则 +14~16 分钟），job 约 21~31 分钟，仍在 150 分钟超时内，但只比总 %，仍会被 0% 新 CU / 大重构误伤，改动面最大；B 需新增 artifact 上传/下载与基线对齐（过期、按 base 取、master 自身波动 79.7~80.1 约 0.45pp），失败模式多，收益同样只是总 % 对比。**若要做反回退，C 的 diff-cover 路线性价比最高（无需基线、无第二遍构建）；若只维持现状，不改门禁、只在规格里加时点注记，改动面为零。**

---

## 1. 现值复核（一手证据）

取证命令（所有 gh 命令前置 `HTTP_PROXY= HTTPS_PROXY=`）：

```bash
gh run list --workflow sdk-coverage.yml --limit 60 --json databaseId,headSha,conclusion,createdAt,event,attempt
gh run view <id> --log | grep -E "lines\.+:|Lines coverage :|Minimum threshold|PASS: coverage|Removed .* files|Found .* entries"
gh run view <id> --json jobs   # 分步耗时
```

### 1.1 最近 21 个成功 run（时间倒序，覆盖 `#566` 落地前后）

| # | run id | commit | 创建时间 (UTC) | 事件 | hit / lines | 精确 % | 日志一位小数 |
|---:|---|---|---|---|---:|---:|---:|
| 1 | `49816608988` | `6f23f38b4`（= 当前 master） | 2026-12-16T14:12:35Z | push | 7310 / 9129 | 80.074% | 80.1% |
| 2 | `49813185971` | `3e9aa38b3` | 2026-12-16T13:55:36Z | pull_request | 7310 / 9129 | 80.074% | 80.1% |
| 3 | `49438634374` | `c3603f7c3`（旧快照时点） | 2026-12-15T01:29:13Z | push | 7313 / 9129 | 80.107% | 80.1% |
| 4 | `49436106318` | `687eb615e` | 2026-12-15T01:12:13Z | pull_request | 7310 / 9129 | 80.074% | 80.1% |
| 5 | `49185098673` | `f8dbd8efb` | 2026-12-14T00:27:14Z | push | 7279 / 9095 | 80.033% | 80.0% |
| 6 | `49134118586` | `755f79b58` | 2026-12-13T16:27:13Z | push | 7279 / 9095 | 80.033% | 80.0% |
| 7 | `49131086124` | `282f335b2` | 2026-12-13T15:58:59Z | push | 7272 / 9095 | 79.956% | 80.0% |
| 8 | `49071651281` | `134fa2182` | 2026-12-13T05:26:50Z | push | 7193 / 9011 | 79.825% | 79.8% |
| 9 | `49070106343` | `c7ae5d7d5` | 2026-12-13T05:08:24Z | pull_request | 7193 / 9011 | 79.825% | 79.8% |
| 10 | `49068105179` | `fa6753bd8` | 2026-12-13T04:44:24Z | push | 7193 / 9011 | 79.825% | 79.8% |
| 11 | `49066911660` | `41cb8561c` | 2026-12-13T04:30:15Z | pull_request | 7193 / 9011 | 79.825% | 79.8% |
| 12 | `49001205833` | `97ad37c71` | 2026-12-12T17:02:09Z | push | 7189 / 9011 | 79.780% | 79.8% |
| 13 | `48999627702` | `6141a7dae` | 2026-12-12T16:46:46Z | pull_request | 7192 / 9011 | 79.813% | 79.8% |
| 14 | `48993255294` | `86a2e3d85` | 2026-12-12T15:44:36Z | push | 7186 / 9008 | 79.774% | 79.8% |
| 15 | `48991676112` | `a4e260cfe` | 2026-12-12T15:29:07Z | pull_request | 7182 / 9008 | 79.729% | 79.7% |
| 16 | `48987595359` | `348f6d452` | 2026-12-12T14:48:45Z | push | 7190 / 9009 | 79.809% | 79.8% |
| 17 | `48985631982` | `f942e4527` | 2026-12-12T14:28:42Z | pull_request | 7187 / 9009 | 79.776% | 79.8% |
| 18 | `48978095860` | `e8d46a7e7` | 2026-12-12T13:09:48Z | push | 7158 / 8979 | 79.719% | 79.7% |
| 19 | `48976238096` | `a5752458b` | 2026-12-12T12:49:53Z | pull_request | 7158 / 8979 | 79.719% | 79.7% |
| 20 | `48969149296` | `bb4d04c2c` | 2026-12-12T11:32:29Z | push | 7149 / 8975 | 79.655% | 79.7% |
| 21 | `48951998919` | `b222b111a` | 2026-12-12T08:23:49Z | push | 7145 / 8969 | 79.663% | 79.7% |

> 每条均核对：`Minimum threshold: 33%`、`PASS: coverage meets threshold`、`Found 46 entries.`；`Removed` 文件数 420 → 423（随窗口演进：48951998919~48941121679 为 420，48969149296 之后为 421，49185098673 起为 423）。
> 第 1 行日志原文：`lines......: 80.1% (7310 of 9129 lines)` / `Lines coverage : 80.1%` / `Minimum threshold: 33%` / `PASS: coverage meets threshold` / `Found 46 entries.` / `Removed 423 files`。
> 第 4 行 `687eb615e` 的 7310/9129 与旧快照一致；第 3 行 `c3603f7c3` 为 7313/9129（旧快照时点值）。

### 1.2 统计（21 个样本）

| 指标 | 值 |
|---|---|
| 样本数 n | 21（2026-12-12 ~ 2026-12-16；其中 8 个 pull_request run） |
| 最小 | 79.655%（run `48969149296`，7149 / 8975；日志 79.7%） |
| 最大 | 80.107%（run `49438634374`，7313 / 9129；日志 80.1%） |
| 均值 | 79.861% |
| 样本标准差 / 总体标准差 | 0.148pp / 0.144pp |
| 全距 | 0.453pp |
| 一位小数分布 | 80.1%×4、80.0%×3、79.8%×10、79.7%×4 |
| 仅取最新 20 个样本（去掉 #21） | min 79.655% / max 80.107% / 均值 79.871% / 样本标准差 0.144pp |

> 与旧快照（21 样本 2026-12-10 ~ 12-15：min 79.585 / max 80.107 / 均值 79.775 / 样本标准差 0.170pp）相比：均值 +0.086pp、标准差从 0.170 降到 0.148pp，区间下沿上移（79.585 → 79.655），**走势仍是窄幅上行/横盘，未见 #566 落地后的反向变化**。

### 1.3 #566 落地后的新 run（含失败与取消）

| run id | commit | 事件 | 结论 | 证据 |
|---|---|---|---|---|
| `49816608988` | `6f23f38b4` | push | success | `Lines coverage : 80.1%`（7310 / 9129），job 14:12:37 → 14:27:34Z（**14m57s**） |
| `49813185971` | `3e9aa38b3` | pull_request | success | 7310 / 9129 = 80.074%，job 13:55:40 → 14:10:35Z（**14m55s**） |
| `49811225245` | `09ad59eb7`（`test(ci): 临时破坏规格计数以取证审计门禁真红（取证后回退）`） | pull_request | **failure** | 失败在 `Audit invariants (static, gate)` 步：日志 `[FAIL] 判据 总数: 期望 116，实测 115` + `##[error]Process completed with exit code 1.`；**不是覆盖率门禁失败**（未到 Build coverage target） |
| `49810997928` | `dc1db2a7e`（同一 PR 的前一个 push） | pull_request | cancelled | `concurrency.cancel-in-progress: true`（`.github/workflows/sdk-coverage.yml:52-54`）取消的中间态 |

> 近 60 个 `sdk-coverage` run 结论分布：`Counter({'success': 50, 'cancelled': 8, 'failure': 2})`；两个 failure 分别是 `49811225245`（上表，故意红）与 `48732629159`（2026-12-11 `sdk_app_ui_tests` 像素断言红，旧快照已记录），**近 60 run 内无一次覆盖率门禁失败**。
> 事实：`49811225245` 表明「审计已是硬门禁」在 CI 中真实可红；回退提交 `3e9aa38b3` 的 PR run 随即绿。

### 1.4 逐 CU / 模块 / 分档（run `49816608988` @ `6f23f38b4`，从日志 `Processing file` + `lines= hit=` 逐块解析，46 个 CU 汇总 7310 / 9129 = 80.074%，未覆盖 1819 行）

**低覆盖端（最低 10 个 CU）**

| 文件 | hit / lines | 行覆盖 | 未覆盖行 |
|---|---:|---:|---:|
| `sdk/extractor/asf/ASFExtractor.cpp` | 129 / 579 | **22.3%** | 450 |
| `sdk/extractor/mp3/ID3.cpp` | 121 / 436 | **27.8%** | 315 |
| `sdk/logging_impl.cpp` | 19 / 29 | 65.5% | 10 |
| `sdk/extractor/ape/APEExtractor.cpp` | 96 / 142 | 67.6% | 46 |
| `sdk/LogApi.cpp` | 36 / 51 | 70.6% | 15 |
| `sdk/extractor/aac/AACFrameReader.cpp` | 78 / 107 | 72.9% | 29 |
| `sdk/extractor/wav/WAVExtractor.cpp` | 121 / 163 | 74.2% | 42 |
| `sdk/extractor/asf/ASFPacketReader.cpp` | 120 / 159 | 75.5% | 39 |
| `sdk/extractor/ape/APEPacketReader.cpp` | 127 / 159 | 79.9% | 32 |
| `sdk/audio/decode/VorbisDecode.cpp` | 172 / 214 | 80.4% | 42 |

**模块聚合（行数合计 = 9129，hit 合计 = 7310，未覆盖 1819）**

| 模块目录 | CU 数 | lines | hit | 行覆盖 | 未覆盖行 |
|---|---:|---:|---:|---:|---:|
| `sdk/extractor/asf` | 2 | 738 | 249 | 33.7% | 489 |
| `sdk/extractor/mp3` | 3 | 823 | 447 | 54.3% | 376 |
| `sdk/extractor/ape` | 2 | 301 | 223 | 74.1% | 78 |
| `sdk/extractor/wav` | 1 | 163 | 121 | 74.2% | 42 |
| `sdk/audio/device` | 1 | 197 | 160 | 81.2% | 37 |
| `sdk/extractor/hls` | 1 | 130 | 107 | 82.3% | 23 |
| `sdk/extractor/aiff` | 1 | 166 | 137 | 82.5% | 29 |
| `sdk/extractor/aac` | 2 | 251 | 213 | 84.9% | 38 |
| `sdk/extractor/mkv` | 2 | 259 | 221 | 85.3% | 38 |
| `sdk/audio/decode` | 5 | 1589 | 1368 | 86.1% | 221 |
| `sdk/extractor/m4a` | 2 | 349 | 301 | 86.2% | 48 |
| `sdk/audio/resample` | 1 | 230 | 200 | 87.0% | 30 |
| `sdk`（根目录 .cpp） | 10 | 2375 | 2119 | 89.2% | 256 |
| `sdk/extractor/ogg` | 1 | 95 | 85 | 89.5% | 10 |
| `sdk/utils` | 4 | 178 | 163 | 91.6% | 15 |
| `sdk/extractor`（core 5 文件：`FileSource.cpp` 135/144、`UrlSource.cpp` 139/150、`ExtractorFactory.cpp` 163/173、`HttpSource.cpp` 361/398、`FileSearch.cpp` 18/20） | 5 | 885 | 816 | 92.2% | 69 |
| `sdk/extractor/flac` | 2 | 315 | 296 | 94.0% | 19 |
| `sdk/log`（`LogWrapper.cpp`） | 1 | 85 | 84 | 98.8% | 1 |
| **合计** | **46** | **9129** | **7310** | **80.1%** | **1819** |

**覆盖分档**：`[0,50%)` 2 CU / 1015 行（未覆盖 765）；`[50%,80%)` 7 CU / 810 行（未覆盖 213）；`[80%,90%)` 20 CU / 4490 行（未覆盖 648）；`[90%,100%]` 17 CU / 2814 行（未覆盖 193）。无 0% CU。4 个 100% CU：`sdk/ErrorCode.cpp` 96/96、`sdk/error_impl.cpp` 49/49、`sdk/utils/PrefillGate.cpp` 7/7、`sdk/utils/AudioRingBuffer.cpp` 61/61。
> 与旧快照（`c3603f7c3`，7313/9129）逐 CU 对比：模块与低覆盖文件数值一致；差异仅 `sdk/extractor` core 5 文件 819 → 816 hit（-3 行，+3 未覆盖行，885 行不变），总量 7313 → 7310（-0.033pp）。`git diff --stat c3603f7c3..6f23f38b4 -- sdk ':!sdk/test'` 仅 `sdk/extractor/HttpSource.cpp | 4 ++++`（4 行均为 `#ifdef _WIN32` 与注释，无 Linux 功能改动）。**归因推断**：-3 行命中落在 core 5 文件窗口内、与 `HttpSource.cpp` 的预处理器包裹时间吻合，但不改变任何档位结论。

### 1.5 最新 run 的分步耗时（run `49816608988`，`gh run view --json jobs`）

| 步骤 | 耗时 | 证据 |
|---|---|---|
| Run actions/checkout@v7 | 16s | 14:12:40 → 14:12:56Z |
| Install coverage tools | 39s | 14:12:56 → 14:13:35Z |
| Build 3rdparty deps | 7m46s | 14:13:35 → 14:21:21Z |
| Configure coverage build | <1s | 14:21:21Z |
| Audit invariants (static, gate) | 1s | 14:21:21 → 14:21:22Z（日志 `[ok] 覆盖率门禁两源一致: 33%`，`audit_coverage_gate` 已随 #566 在 CI 执行） |
| Build coverage target | **5m51s** | 14:21:22 → 14:27:13Z |
| └ cmake 构建段 | ~3m38s | 日志 14:21:22 → `Test project` 14:25:00Z |
| └ ctest（15 目标） | 124.90s | 日志 `Total Test time (real) = 124.90 sec`、`100% tests passed, 0 tests failed out of 15` |
| └ lcov capture/extract/genhtml/summary | ~8s | 14:27:05 → 14:27:13Z（`--- Running SDK tests ---` 14:25:00、`--- Coverage summary ---` 14:27:13） |
| Upload coverage HTML | 1s | 14:27:13 → 14:27:14Z |
| Report coverage matrix numbers | 3s | 14:27:14 → 14:27:17Z |
| Report streaming budget instruments（非门禁） | 15s | 14:27:17 → 14:27:32Z |
| **job 合计** | **14m57s** | 14:12:37 → 14:27:34Z；`timeout-minutes: 150`（`.github/workflows/sdk-coverage.yml:60`），余量约 135 分钟 |

> 对照旧 run：`49438634374` 为 16m08s（14:29:15? 实为 01:29:15 → 01:45:23Z）；`49436106318` 为 15m06s；最新两次约 14m55s ~ 14m57s，较旧快照略快（推断：与 `sdk-coverage.yml` 新增审计步 +1s 相比，构建/测试波动更大）。

---

## 2. 目标档位分析

### 2.1 阈值余量表（基准：最新 7310 / 9129 = 80.074%；门禁脚本按 lcov summary 的一位小数 `LINES_PCT` 与整数 `MIN_PERCENT` 比较，`scripts/coverage/run_linux.sh:79-94`）

| 阈值 T | 过线所需最小 hit（lines=9129，一位小数四舍五入后 ≥T） | 距现值仍需新增覆盖行 | 相对现值可丢命中行（余量） | hit 固定 7310 时可吸收的新增 0% 覆盖行 | 近 21 样本过线（精确 ≥T） | 近 21 样本过线（一位小数口径，即门禁实际口径） |
|---:|---:|---:|---:|---:|---:|---:|
| 33%（现状） | 3009 | 0（余量 +4301） | 4301 | 13056 | 21/21 | 21/21 |
| 35%（旧值） | 3191 | 0（余量 +4119） | 4119 | 11786 | 21/21 | 21/21 |
| 70% | 6386 | 0（余量 +924） | 924 | 1321 | 21/21 | 21/21 |
| 75% | 6843 | 0（余量 +467） | 467 | 624 | 21/21 | 21/21 |
| 77% | 7025 | 0（余量 +285） | 285 | 370 | 21/21 | 21/21 |
| 78% | 7117 | 0（余量 +193） | 193 | 248 | 21/21 | 21/21 |
| 79% | 7208 | 0（余量 +102） | 102 | 130 | 21/21 | 21/21 |
| 80% | 7299 | 0（余量 +11） | **11** | **14** | **6/21** | **7/21** |

> 说明：当前 80.074% 已高于全部候选档位，因此「距现值所需新增覆盖行数」在静态账面上为 0；上表把「所需」换成更有决策意义的两个量——**可丢命中行余量**与**可吸收的 0% 新代码行数**（分母增长而 hit 不变）。
> 80% 档过线 7/21 的明细（一位小数口径）：80.1%（49816608988 / 49813185971 / 49438634374 / 49436106318）、80.0%（49185098673 / 49134118586 / 49131086124）；其余 14 个样本为 79.7/79.8。精确口径 6/21（`49131086124` 79.956% < 80.0）。
> 历史反例：2026-11-11 的 `43059521478` 为 77.60%（5691/7334，旧快照记录），在 ≥78% 的任何档位都会红；2026-12-10 ~ 12-12 的 79.6~79.8 区间在 80% 档连续多日红。

### 2.2 灵敏度：hit 固定 7310、分母增加 S 行 0% 覆盖新代码（基准 9129 行）

| 新增未覆盖行 S | 新百分比 | 一位小数 |
|---:|---:|---:|
| +20 | 79.90% | 79.9% |
| +50 | 79.64% | 79.6% |
| +100 | 79.21% | 79.2% |
| +200 | 78.36% | 78.4% |
| +248（78% 可吸收上限附近） | 77.93% | 77.9% |
| +300 | 77.53% | 77.5% |
| +500 | 75.92% | 75.9% |
| +800 | 73.62% | 73.6% |
| +1000 | 72.17% | 72.2% |

> 解读：78% 档在 hit 不增时只容得下约 **248 行** 0% 覆盖新代码——对照现盘一个中等 extractor/decoder CU 的体量（`HlsExtractor.cpp` 130 行、`UrlSource.cpp` 150 行、`FrameReader` 107~147 行），新加 2 个未测 CU 或 1 个大 CU + 正常改动即可能触线；70/75% 档分别容得下 1321 / 624 行。

### 2.3 低覆盖 CU 与达成可行性

- **事实**：最低两个 CU 合计占分母 1015 行（11.1%）、占未覆盖 765 行（42.1%）。若二者全部补齐：hit 7310 → 8075 / 9129 = **88.45%**；只补 `ASFExtractor.cpp` 450 行 → 7760 / 9129 = **85.00%**；只补 `ID3.cpp` 315 行 → 7625 / 9129 = **83.53%**。在 88.45% 下，78% 档可再吸收约 1226 行 0% 新代码、80% 档可吸收约 1030 行。
- **推断**：ASF/ID3 是历史遗留的真实媒体路径，补齐依赖素材/用例人力而非技术障碍；在未补之前，78%/80% 的「门禁」实际上要求每个 PR 都不引入超过 248 / 14 行未覆盖业务代码。**数值可行但误伤面大**。若裁决目标是「逐步改善覆盖面」，更合理的是把 70/75% 作为报告线或把补齐 ASF/ID3 立为专项，而不是把 78/80 写进硬门禁。

### 2.4 双阈值语义（33% 地板 + 目标）

- **事实**：现规格 `doc/test-integrity-spec.md:302`：「**33% 维持**：门禁只防腰斩、**不表达目标**……目标值不属本规格」；`:304` #566 注记「① **33% 维持**（……不实施反回退/基线对比，另开规格）」；`:428` §11.5「**把覆盖率目标写进本规格 / 调高门禁**：门禁只防腰斩（§7.3）」；§8.3 `:367` 表行「覆盖率目标值 | 属产品覆盖面决策，不是完整性问题 | 另开规格」。真源只有两处：`scripts/coverage/run_linux.sh:17` `MIN_PERCENT="${SB_COVERAGE_MIN_PERCENT:-33}"` 与 `sdk/test/CMakeLists.txt:327` `"SB_COVERAGE_MIN_PERCENT=33"`；两处由 `scripts/audit_invariants.py:260-291` 的 `audit_coverage_gate()` 只断言「相等且为 1..100 整数」，不硬编码 33。
- **推断（若裁决采用目标）**：
  - **硬门禁仍是 33%**（`run_linux.sh` 唯一 `exit 1` 判红点）：`LINES_PCT ≥ 33` 即绿；无论目标是 70/75/78/80，目标只做**非门禁报告**（独立 step 加 `continue-on-error: true`，或脚本内只 echo「Target X%: MET/BELOW」不参与退出码）。行为：`< 33%` → CI 红；`33% ≤ 覆盖 < 目标` → CI 绿但报告标 BELOW（供看板/评审关注）。优点：不撞 §7.3/§11.5 的规格立场，不产生贴现值棘轮；缺点：目标没有强制力。
  - **若目标也做硬门禁**：目标 T > 33% 时，触发顺序上永远是 `LINES_PCT < T` 先红，33% 地板被完全遮蔽（仅在将来把 T 调回 ≤33 或移除目标时才重新生效），等价于「调高门禁」，需新规格显式推翻 §7.3 F-3 / §11.5 第 5 条，并同步 `audit_coverage_gate()` 或新增审计项（否则两处真源只互相校验、不校验目标值语义一致性）。超线（≥T）绿，破线（<T 且 ≥33）红，破地板（<33）红——此时「破地板」与「破目标」在 CI 上不可区分。
  - **安全档位排序（若必须选一个数字）**：70%（余量 924 命中行 / 吸收 1321 行）> 75%（467 / 624）> 78%（193 / 248）≫ 79%（102 / 130）> 80%（11 / 14，仅 6~7/21 样本过线）。结合 §2.3，**不建议 78% 及以上作硬门禁**；70/75% 也只在「接受门禁兼作存量目标」时成立，与「地板」原意已不同。

---

## 3. 反回退方案 C（变更行覆盖 / diff-coverage）

### 3.1 工具可用性与一手事实

| 项 | 事实（来源） |
|---|---|
| 现 workflow 依赖 | `.github/workflows/sdk-coverage.yml:64-65`：`sudo apt-get update && sudo apt-get install -y lcov libpulse-dev qtbase5-dev`（ubuntu-24.04 runner；run `49816608988` 该步 39s） |
| noble 的 lcov 版本 | **`2.0-4ubuntu2`**（universe；packages.ubuntu.com/noble/lcov） |
| `lcov --diff` 语义 | lcov 2.0 manpage：`--diff tracefile difffile` — "Convert coverage data in *tracefile* using source code diff file *difffile*… will try to map source code lines between those versions and adjust the coverage data… Note that lines which are not present in the old version will not be counted as instrumented… converted coverage data should only be used for overview purposes as the process itself introduces a loss of accuracy." 即**跨版本行号映射**，不是「新增/修改行覆盖率」，输出仍是 tracefile 而非门禁百分比。 |
| `lcov --diff` 生命周期 | lcov **2.2** manpage `lcov.1:268`：`NOTE: the --diff option is deprecated and will be removed in a subsequent release - see below.` 依赖它做长期门禁有被上游移除风险。 |
| `diff-cover` apt 包 | Ubuntu noble universe **`diff-cover 7.4.0-3`**（Architecture all，包 42.6 kB、安装 188 kB；依赖 `python3-chardet`、`python3-jinja2`、`python3-pkg-resources` 等；packages.ubuntu.com/noble/diff-cover） |
| `diff-cover` PyPI | 最新 **`12.0.0`**，`requires_python: >=3.11`，依赖 `chardet>=3.0.0, jinja2>=2.7.1, pluggy<2,>=0.13.1, pygments<3,>=2.19.1`（pypi.org/pypi/diff-cover/json） |
| runner 上 Python 工具 | Ubuntu 24.04 runner 镜像预装 `Pip 24.0`、`Pipx 1.16.7`（runner-images `Ubuntu2404-Readme.md`）；noble 系统 python3 为 externally-managed（推断：PEP 668，直接 `pip install` 需 `--break-system-packages` 或 pipx/venv），**apt 安装更贴合现有模式且无需外网 PyPI** |
| diff-cover 是否吃 lcov | 7.4.0 源码 `diff_cover/diff_cover_tool.py`：`COVERAGE_FILE_HELP = "coverage report (XML or lcov.info)"`、`LcovCoverageReporter.parse()`；`LcovCoverageReporter` 只读 `SF:` / `DA:` 行（忽略 TN/FN/FNDA/LH/LF/BRF/BRH/BRDA），返回未执行次数为 0 的行作为 violations；XML 与 lcov 混用会抛 `Mixing LCov and XML reports is not supported yet`。README 7.4.0 明确列出 "LCov format" 为支持格式。 |
| diff-cover 的基线需求 | README/源码：输入是 `coverage report + git diff`，**不需要旧版本覆盖率报告**（即不需要基线 `.info`）；它只用当前 HEAD 的 lcov 报告与 git diff 判定新增/修改行里哪些未覆盖。 |
| 与 git 的耦合 | 7.4.0 `git_diff.py`：`diff_range = "{branch}{notation}HEAD"`，默认 `compare_branch="origin/main"`、三点 `...`（需要 merge-base）；CLI 有 `--compare-branch`、`--diff-range-notation {...,..}`、`--fail-under`、`--exclude`、`--src-roots`、`--ignore-whitespace`（7.4.0 源码）；`--diff-file` 在 12.0.0 有、7.4.0 无。默认 `fail_under=0`。 |
| checkout 深度 | `actions/checkout` 默认 `fetch-depth: 1`（action.yml `default: 1`），`include` 只取单个提交；本仓 `.git` pack 实测 **336.75 MiB**（`git count-objects -vH`：4 packs，96149 objects） |

### 3.2 基线 `.info` 来源与持久化

- **选 diff-cover 路线：不需要基线 `.info`**。HEAD 的 `build/coverage/business.info` 已由 `scripts/coverage/run_linux.sh:53-58` 产出（lcov tracefile，46 个 CU 白名单：`sdk/` 下 `.cpp/.cc/.cxx`，排除 `sdk/test/` 与 `sdk/3rdparty/`），diff-cover 可直接读取。需要补的只是 git 侧的 base：
  - push（仅 master）：base = `github.event.before`（上一 master sha）；PR：base = `github.event.pull_request.base.sha`（checkout 默认取 merge commit 时也可用其第一父提交）。
  - 最小改动：`.github/workflows/sdk-coverage.yml:62` 的 `actions/checkout@v7` 加 `with: fetch-depth: 2`（或单独 `git fetch --depth=1 origin <base_sha>` 步），再 `diff-cover build/coverage/business.info --compare-branch=<base_sha>`（或配 `--diff-range-notation ..` 避免 merge-base）；**不要 `fetch-depth: 0`**（336.75 MiB pack 全拉，推断会显著拖慢 checkout）。
  - 推断：补取 1~2 个提交增量约数秒（未实测）。
- **若走 lcov 基线对比路线**（备选）：需要基线 `business.info`——要么同 job 对 merge-base 二次构建+测试（即方案 A 的成本，§4），要么在 master push 时上传 artifact 再在 PR 下载（方案 B 的维护成本）。**diff-cover 路线省掉了这整块基座成本。**

### 3.3 判据设计、误伤面与失败语义（推断/建议，供裁决）

- **判据候选**：
  1. 仅报告（`--fail-under=0` + 打印判定，或 `continue-on-error: true`）：对 PR 给出「变更行覆盖率 = X%（需覆盖 a/b 行）」；零误伤。
  2. 变更行门禁：`diff-cover business.info --compare-branch=<base> --fail-under=<K>`，K 取 70/75/80 或「只要变更行里有任何不可执行行不计」。注意 `--fail-under` 是**变更行**的覆盖率百分比，与 33%/80% 的**全仓**覆盖率是两个不同分母，不能互相替代。
  3. 带余量判据：变更行覆盖率 < K 且全仓未上升才红（需要自己解析两个百分比做二次判断，超出现成 `--fail-under` 能力）。
- **排除规则**：`sdk/test/**`、`sdk/3rdparty/**`、`app/**` 天然不在 `business.info` 白名单（`run_linux.sh:44-46`），diff-cover 对报告里没有的文件不计入 measured，所以加测试代码/文档/头文件不会误红；纯注释/空行改动不在 lcov 行集合内，也不计入；`--ignore-whitespace` 可排除纯空白改动；`--exclude PATTERN` 可排除未来出现的生成文件（当前 `sdk` 业务 .cpp 未发现生成的源，未专项扫描）。
- **误伤面**：
  - **大重构 / 整文件搬移**：git 重命名检测未命中或搬移+改动较多时，整文件行都会被算作「新增行」→ 变更行覆盖率骤降；即使检测为 rename，大改部分仍按新行计。比全仓总 % 更敏感。
  - **新增未测 CU**：新增 `.cpp` 编译进 SDK 后 `business.info` 里该文件全部 DA 行为 0，会被 diff-coverage 直接计为未覆盖新行并红（恰是反回退目的，但与「先合后补」的开发习惯冲突）。
  - **未编译/宏裁剪分支**：`.hpp` 模板/内联、条件编译未生效的行不在 lcov 中 → diff-cover 不计 measured，不会误红，但也意味着「改了但未被插桩」不设防。
  - **路径匹配**：`LcovCoverageReporter._cache_file` 先按 `git` 绝对路径匹配 `SF:`，再按相对路径匹配；CI runner 上每次都是同一 workspace 绝对路径（`/home/runner/work/<repo>/<repo>/...`），预计能匹配；但 `--src-roots` 默认不是 C++ 目录，若改本地/容器路径需验证（推断：需在首个接入 PR 实测 `diff-cover` 输出中文件是否被识别，而非只看汇总数字）。
  - **无变更行可测时**：diff-cover 对「No lines with coverage information in this diff」的已知行为是不失败（README 7.4.0 亦记录该 issue），需确认退出码符合预期（推断：文档/纯测试 PR 应绿）。
  - **`--fail-under` 的粒度**：只改 1 行且未覆盖 → 0% 红；改 100 行覆盖 80 行 → 80% 可能绿；阈值 K 需要裁决，没有「放之四海皆准」的默认。
- **与 33% 地板的关系**：现 `Build coverage target` 步（`:97-100`）先跑 `run_linux.sh`，若 `< 33%` 脚本 `exit 1`，后续步骤（含 diff-cover）不会执行——天然「先过 33% 地板，再判变更行」。若 diff-cover 作硬门禁，则 PR 侧多一道独立失败语义；若作报告，则参考 `:128-133` 的 `continue-on-error: true` 非门禁步先例。两套门禁互不覆盖对方分母，不改变 33% 真源两处数值，也不触发 `audit_coverage_gate()` 失败。

### 3.4 CI 时长增量估算（对照 job 14m57s、timeout 150 分钟）

| 增量项 | 估算（推断，标注依据） |
|---|---|
| apt 安装 `diff-cover`（追加到 `:65` 的 `apt-get install -y`） | +5 ~ 20s（现 `Install coverage tools` 含 `apt-get update` 共 39s；diff-cover 安装体积 188 kB + 若干 python3 依赖，未实测） |
| checkout 取 base（`fetch-depth: 2` 或 `git fetch --depth 1 origin <sha>`） | +2 ~ 10s（未实测；若用 `fetch-depth: 0` 则可能 +数十秒到分钟级，禁止） |
| `diff-cover build/coverage/business.info ...` 运行 | <5s（46 文件、1819 未覆盖行、diff 通常几十~几百行；纯 Python 解析，未实测） |
| **合计增量** | **约 +10 ~ 40s**，即 job ≈ 15m10s ~ 15m40s，`timeout-minutes: 150` 余量 > 130 分钟 |
| 备选（基线 artifact 路线，若不用 diff-cover） | 上传/下载 `business.info`（数百 KB 级，推断）+<30s，但新增 artifact 过期 / 基线对齐 / 下载失败等故障模式 |
| 备选（方案 A 双跑） | 见 §4，+5m52s（复用 3rdparty）至 +14~16m（完整冷跑） |

---

## 4. 方案 A / B 与其它方案成本复核

| 方案 | 做法 | 增量耗时（实测/估算） | 改动面 | 误伤面 / 风险 |
|---|---|---|---|---|
| **A. 同 job 双跑（merge-base vs HEAD）** | 同一 ubuntu-24.04 job 内取 merge-base，二次 checkout + `cmake -DENABLE_COVERAGE=ON` + 构建 + 测试 + lcov，比较两者总 % | 最新实测构成：cmake 构建段 3m38s、ctest 124.90s、lcov+genhtml+summary 8s ≈ **5m52s/遍**（若 3rdparty 依赖可复用；否则还要 +7m46s 3rdparty + 配置，约 +14~16m）。job 预计 **21~31 分钟**，仍在 150 分钟 timeout 内（余量约 119~129 分钟） | 最大：`.github/workflows/sdk-coverage.yml`（checkout / 新步骤 / merge-base 解析 / 两套目录）、可能 `scripts/coverage/run_linux.sh`（支持外部构建目录或对比模式） | 仅比总 %，仍被 0% 新 CU、大重构、删除高覆盖代码误伤；两次构建到同一 workspace 需隔离目录避免 3rdparty/gcda 互相污染；维护两套 cmake 缓存 |
| **B. 存 master 基线（artifact / 数字）** | master push 成功时上传 `business.info` 或 summary 为 artifact；PR 下载基线后比总 %（或对基线跑 `lcov --diff`） | +<1 分钟（上传/下载小文件）；但增加对 actions artifact API / 权限 / 保留期的依赖 | `.github/workflows/sdk-coverage.yml`（上传、下载、按 base 选择 artifact）；可能 `actions: read` 权限 / API 调用 | 基线 artifact 过期（默认保留期）或缺失 → 失败/静默跳过；master 自身波动（本样本 79.7~80.1，约 0.45pp）需容差；只比总 %，无逐行语义；仍会被正常增量误伤 |
| **C. diff-cover（变更行覆盖）** | HEAD `business.info` + `git diff base...HEAD`；先过 33% 地板再判变更行 | +10~40s（§3.4）；job ≈ 15m10s~15m40s | 最小：`sdk-coverage.yml:65` 加 apt 包、`:62` 加 fetch-depth 或加 fetch 步、新增一个 step（可选加 `run_linux.sh` 的 echo/环境变量） | 大重构/搬移、新增未测 CU 会被逐行判红（反回退的应有之义但比总 % 敏感）；`--fail-under` 阈值需裁决；lcov `--diff` 不可用作此门禁 |
| **C′. 自写纯 Python 变更行统计** | 用仓库已有 `scripts/audit_invariants.py` 同风格的标准库脚本解析 `business.info` 与 `git diff -U0`，不引入新依赖 | 与 C 的运行耗时同量级（<5s）；无需 apt/pip | 新增脚本 + workflow step + 规格 | 自维护解析器（lcov 格式简单但需处理路径/重命名）；好处是零外部依赖、无 lcov `--diff` 弃用与 diff-cover 版本差异风险。**推断性建议，未在票面要求内** |
| **D. 维持现状（不改门禁）** | 33% 地板不动，只在规格/研究快照记录现值 | 0 | 无（或仅纯新增时点注记） | 无慢性下滑中间保护；但近 21 样本 79.7~80.1、标准差 0.148pp，历史 2026-11-11 77.6% 也远高于 33%，尚无证据表明需要中间层 |

> 结论（推断）：如果这张地图最终裁决「做反回退」，C 的投入产出最好（不需要基线产物与第二遍构建，增量 <1 分钟）；如果裁决「维持 33%」，A/B/C 都不做，仅按 §5 纯新增注记。**不推荐 A**（成本最高、语义最粗、仍误伤），B 只在必须保留 lcov 生态且已有 artifact 基建时考虑。

---

## 5. 改动面清单（按「改 / 不改」分支）

**事实：当前 master（`6f23f38b4`）基线状态**
- `scripts/coverage/run_linux.sh:17`：`MIN_PERCENT="${SB_COVERAGE_MIN_PERCENT:-33}"`；`:79-94` 解析一行百分比 + `awk` 比较 + `FAIL` `exit 1`。
- `sdk/test/CMakeLists.txt:321-329`：`if(COVERAGE_ENABLED)` / `add_custom_target(coverage ... COMMAND ${CMAKE_COMMAND} -E env "SB_BUILD_DIR=..." "SB_COVERAGE_MIN_PERCENT=33" ".../run_linux.sh" ...)`；`DEPENDS TestSdkSuite UnitTests`；`:333-338` `coverage_clean`。
- `.github/workflows/sdk-coverage.yml`：`:57-60` job `coverage` / `runs-on: ubuntu-24.04` / `timeout-minutes: 150`；`:62` `actions/checkout@v7`（无 fetch-depth）；`:64-65` 安装 lcov 等；`:88-89` Configure coverage build；`:94-95` `Audit invariants (static, gate)`（`python3 scripts/audit_invariants.py --ctest`，无 continue-on-error）；`:97-100` `Build coverage target`；`:102-106` Upload HTML；`:111-116` 矩阵报告；`:128-133` `Report streaming budget instruments (observation only, non-gating)`（`continue-on-error: true`，非门禁观测先例）；paths 过滤 `:10-30` / `:32-49`（含本 workflow 自身）。
- `scripts/audit_invariants.py:38-39`（`COVERAGE_SCRIPT` / `TEST_CMAKE`）、`:260-291` `audit_coverage_gate()`（只读两处 `SB_COVERAGE_MIN_PERCENT` 正则并断言相等且 1..100；不硬编码 33；CI 日志实测输出 `[ok] 覆盖率门禁两源一致: 33%`）；`:591` 调用；`audit_ctest()` `:293-305`。
- `doc/test-integrity-spec.md`：`:274-278` §7.1 真源（仍写 `:309` 旧行号）；`:280-291` §7.2 数字处置表（含 `33%` 真源、`35%`/`33.17%`/`77.6%`/`79.7%` 等旧数字）；`:300-304` §7.3 门禁语义 F-3 + `#566` 注记；`:306-314` §7.4 F-4 + `#565` 注记；`:357-372` §8.3 未补齐项（`:367`「覆盖率目标值…另开规格」）；`:422-428` §11.5 否决「把覆盖率目标写进本规格 / 调高门禁」。
- `AGENTS.md`：`:87-90` 审计说明（已是 CI 硬门禁）；`:93` 覆盖率报告说明（`33% 门禁；真源 = sdk/test/CMakeLists.txt 的 SB_COVERAGE_MIN_PERCENT 与 scripts/coverage/run_linux.sh 的 MIN_PERCENT 默认值`）；`:95-97` 命令与 HTML/summary 位置；`:105-106` 三工作流说明；`:127` paths 过滤说明。
- 其它提及：`sdk/test/AGENTS.md:57-58`（2026-04-08 首测 33.17%，现值见 CI）；`scripts/setup_linux_env.sh:96`（echo 已去数字）、`:30` 本地安装包列表 `lcov`。

**若裁决「不设目标 / 维持 33% 地板」**
- 不改任何代码 / CI / 门禁；只允许在 `doc/test-integrity-spec.md` §7.3 或 §8.3 末尾**纯新增**一条时点注记（保持既有规格行不动），必要时更新 `AGENTS.md` 说明（纯新增/不改语义）；本快照作为数值底座。改动面：0 个功能文件。

**若裁决「设目标档位（70/75/78/80 或区间）」**
- 若目标仅作报告：优先在 `.github/workflows/sdk-coverage.yml` 的 `Build coverage target` 后新增一个 `continue-on-error: true` 的非门禁 step（参考 `:128-133` 写法），或在 `run_linux.sh:86-94` 的 PASS 段后**追加**只 echo 不改变退出码的目标行；避免动 `:17` / `CMakeLists.txt:327` 的 33%（否则审计两源要同步）。
- 若目标做成硬门禁：必须同时改 `scripts/coverage/run_linux.sh:17` 与 `sdk/test/CMakeLists.txt:327`（否则 `audit_coverage_gate()` 会红），或新增独立环境变量/第二阈值（`audit_coverage_gate()` 的正则只匹配 `SB_COVERAGE_MIN_PERCENT`，新增变量不会破坏审计，但需要在 `doc/test-integrity-spec.md` 纯新增注记中说明并评估是否新增审计项）；规格侧按约束「不改既有规格行、只纯新增注记」，需在 §7.3 / §8.3 / §11 附近加注记（不能在旧行上改写），并承认与 §7.3 F-3 / §11.5 的冲突需新规格显式推翻。约束：**不新增 ctest 目标**（仍 15；`audit_invariants.py` 的 ctest 计数检查依赖 `build/`）；硬不变量（`audit_invariants.py` 的 12 项既有检查）不变。

**若裁决「做反回退（方案 C 优先）」**
- `.github/workflows/sdk-coverage.yml`：`:65` 追加 `diff-cover`（或自备脚本则不改 apt）；`:62` 加 `fetch-depth: 2` 或新增 base fetch step；在 `Build coverage target`（`:97-100`）之后新增 diff-coverage step（先报告/后门禁按裁决）；`paths` 不必改。
- `scripts/coverage/run_linux.sh`：若只在 workflow step 调用 diff-cover，则本文件可 0 改动；若要内聚到脚本则在 `:79-94` 后追加新段（需传入 `SB_DIFF_COVER_*` 环境变量，勿改 `:17` 的 33% 与 `MIN_PERCENT` 正则形态）。
- `sdk/test/CMakeLists.txt`：可 0 改动（若传新 env 则在 `:327` 同一 COMMAND 追加环境变量，不改 `SB_COVERAGE_MIN_PERCENT=33` 字面量）。
- `scripts/audit_invariants.py`：可 0 改动；若新增真源/阈值需考虑同步审计项（注意审计项计数在文档里写为 12）。
- 文档：`doc/test-integrity-spec.md` §7.3/§8.3（及 §11 附近）仅纯新增注记；`AGENTS.md:93/105` 可按需纯新增说明；不改既有规格行、不新增 ctest 目标、硬不变量不变。

---

## 6. 复核命令（可重放）

```bash
# 时点与工作树
git rev-parse master && git branch --show-current && git status --short
# 最近 run 列表与结论分布
gh run list --workflow sdk-coverage.yml --limit 60 --json databaseId,headSha,conclusion,createdAt,event,attempt
# 最新成功 run 数值（示例）
gh run view 49816608988 --log | grep -E "lines\.+:|Lines coverage :|Minimum threshold|PASS: coverage|Removed .* files|Found .* entries"
# 分步耗时
gh run view 49816608988 --json jobs
# 故意审计红的失败 run
gh run view 49811225245 --log | grep -E "\[FAIL\]|Process completed with exit code"
# 门禁真源与审计
grep -n 'MIN_PERCENT=' scripts/coverage/run_linux.sh
grep -n 'SB_COVERAGE_MIN_PERCENT' sdk/test/CMakeLists.txt
grep -n 'def audit_coverage_gate' scripts/audit_invariants.py
# 两版代码差异
git diff --stat c3603f7c3..6f23f38b4 -- sdk ':!sdk/test'
# 外部包事实（2026-12-16 抓取）
curl -sL https://packages.ubuntu.com/noble/lcov            # 2.0-4ubuntu2
curl -sL https://packages.ubuntu.com/noble/diff-cover      # 7.4.0-3, universe
curl -sL https://raw.githubusercontent.com/linux-test-project/lcov/v2.0/man/lcov.1 | grep -n -A10 -- '--diff'
curl -sL https://raw.githubusercontent.com/linux-test-project/lcov/v2.2/man/lcov.1 | grep -n -i 'deprecated'
```

> 注：`lcov --diff` 的 manpage 节选来自 lcov `v2.0` / `v2.2` 标签的 `man/lcov.1` 原文（2026-12-16 抓取）；Ubuntu noble 实装 `lcov 2.0-4ubuntu2` 对应 v2.0 行为。

## 7. 取证边界

1. 只读 GitHub Actions 日志与仓库文件；未重跑覆盖率、未安装 diff-cover、未实测 `diff-cover` 输出与耗时——§3.4 的增量时长为基于现有步骤耗时与包体积的**估算**，已在表中逐项标注「推断/未实测」。
2. 21 个样本全部逐条从 `--log` grep 到 `lines......: X% (h of l lines)`、`Lines coverage :`、`Minimum threshold: 33%`、`PASS: coverage meets threshold`；精确 % 由日志分子分母复算（四舍五入 3 位），一位小数为日志原文。逐 CU 数值来自 lcov/genhtml 的 `Processing file` 输出，与 summary 汇总一致（46 CU / 9129 / 7310）。
3. 外部工具事实以 2026-12-16 当日抓取的包索引与上游源码为准；`diff-cover` 在 noble 的实际 apt 安装体积/依赖树未在 runner 实测，`--include` 等 CLI 选项在 7.4.0 中不存在（若选用需按 7.4.0 CLI 复核）。
4. 未改任何 tracked 文件；快照仅通过 git plumbing 写入分支 `research/coverage-target-and-regression-facts` 的 `docs/research/coverage-target-and-regression-facts.md`，主工作树保持 `master`（`6f23f38b4db5cf466afbf87013e3c483eb324495`）且 `git status --short` 干净。
