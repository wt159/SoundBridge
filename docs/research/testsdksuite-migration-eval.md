# TestSdkSuite 是否迁入 doctest —— 评估（#359 / E-G1）

> 时点快照（2026-11-29，master `000d3d191`）。结论若与源码冲突，以源码为准。
> 本文件只做评估，**不实施迁移**。

## 1. 结论

1. **不迁移实体**，保留双轨。迁移的收益（`-ts` 分组、单例运行、统一计数）在 132 处断言、~8.5 s 的体量下不足以抵消改写成本与回归风险。
2. 真正的问题不是「双轨」，而是**双轨里的重复与漏跑**：`sdk_all_tests` 把五个分目标的内容又跑了一遍；`extractor_iso` 分组**根本没有注册**，`test_extractor_isolated()` 在 CI 里从未执行。
3. 建议本轮只做三件事：**把 `sdk_all_tests` 换成 `sdk_extractor_iso_tests`**（目标数仍为 15）、在规格里写死「两套计数分开报」、迁移留待格式矩阵在 doctest 侧有对等覆盖之后再议。

## 2. 事实

### 2.1 体量与分组

`sdk/test/TestSdkSuite.cpp`，1042 行，9 个 `test_*` 函数、**131 处 `check()` 调用点**（`check(bool, const char*)`，自造判定函数，不是 doctest 宏）。`grep -c "check("` 得 132，多出的 1 处是 `:132` 的函数定义行自身；下表合计 130 处，余下 1 处在 `init_logger()`。

| 函数 | check 数 | 所属分组 | 是否注册为 ctest |
|---|---:|---|---|
| `test_audio_common()` | 4 | `core` | 是（`sdk_core_tests`） |
| `test_file_search()` | 3 | `core` | 是 |
| `test_resample()` | 5 | `resample` | 是（`sdk_resample_tests`） |
| `test_decode()` | 8 | `decode` | 是（`sdk_decode_tests`） |
| `test_player_api()` | 46 | `player` | 是（`sdk_player_tests`） |
| `test_media_smoke()` | 6 | `media` | 是（`sdk_media_smoke`） |
| `test_extractor_spec()` | 58 | `extractor` | 是（`sdk_extractor_spec_tests`） |
| `test_extractor_isolated()` + `test_extractor_single()` | **0** | `extractor_iso` | **否** |

> `extractor_iso` 这两个函数里没有一处 `check()`：判定是裸的 `bool ok = extHelper && extHelper->initCheck() == sdk_utils::OK` 加 `&=` 累加、靠退出码回传。接上 ctest 能红，但失败时拿不到「哪个格式」的消息。

### 2.2 重复：`sdk_all_tests` 是四个分目标的超集

`run_group("all")` 依次调用 `audio_common` + `file_search` + `resample` + `decode` + `extractor_spec` + `player_api`——即 `sdk_core_tests` + `sdk_resample_tests` + `sdk_decode_tests` + `sdk_player_tests` + `sdk_extractor_spec_tests` 的并集（共 124 处 check）。

CI 跑 `ctest -R sdk_ -j4`，两类目标都会执行 ⇒ **124 处断言每轮跑两次**。

### 2.3 漏跑：`extractor_iso` 无注册

`run_group` 支持 `extractor_iso` 分组，`TestSdkSuite` 的 `Valid groups` 提示里却没有它，`sdk/test/CMakeLists.txt` 也没有对应 `add_test`。结果是 `test_extractor_isolated()` 既不在 7 个老目标里，也不在 `all` 里。

### 2.4 耗时（本机实测，`ctest -R` 单目标串行）

| 目标 | 耗时 |
|---|---:|
| `sdk_core_tests` | 0.18 s |
| `sdk_resample_tests` | 0.06 s |
| `sdk_decode_tests` | 0.07 s |
| `sdk_player_tests` | 2.45 s |
| `sdk_all_tests` | 2.49 s |
| `sdk_media_smoke` | 3.18 s |
| `sdk_extractor_spec_tests` | 0.08 s |
| **合计** | **≈ 8.5 s** |

七个目标的 `TIMEOUT` 都是 **1500 s**：余量约 176 倍。相对 `sdk_unit_tests` 的 180 s / 实测 80 s（2.2 倍），这批目标的超时设置几乎没有保护作用。

## 3. 三问

### 3.1 迁移收益

- 得到：`-ts` 套件过滤、`--list-test-cases`、`-tc` 单例运行、与其他 30 个文件的统一计数、失败时带 `文件:行`。
- 得不到：更细的分辨力。现有 `check()` 的消息字符串已经能定位到「哪个格式的哪个字段」（如 `ExtractorSpec wav sampleRate`）。
- **边际收益最高的其实是「失败即中止」**：现在 `if (!check(...)) return false;` 会让后续断言全部不执行，一次只看到一个失败；doctest 的 `CHECK` 会继续跑完同例。这是迁移唯一的实质改进，但 `test_extractor_spec` 已用 `ok &=` 累加，实际影响有限。

### 3.2 迁移成本

| 项 | 估计 |
|---|---|
| 132 处 `check()` → `CHECK` / `CHECK_MESSAGE` 改写 | 机械但需逐条确认消息语义，`ok &=` 与 `return false` 的控制流要重新表达 |
| 分组 → 套件映射 | 7 个分组拆成 7 个 `TEST_SUITE`，`test_extractor_spec` 的 58 处按格式再拆（wav/aiff/flac/ape/…） |
| 辅助类型迁移 | `LegacyPlayerProbe`、`Collector`、`RealMediaFixture::openOrSkip` 需改成 fixture 或 test-local |
| 目标收敛 | 迁完后 7 个老目标可删，但 ADR 0017 把目标数钉在 15，需同步调整（新增 doctest 套件不等于新增目标，因为都进 `UnitTests`） |
| 回归风险 | 中：`test_media_smoke` 有环境分支（`SB_MEDIA_DIR` / `SB_MEDIA_FILTER` / `SB_MEDIA_LIMIT`），迁移时容易把「跳过」变成「静默通过」 |

整体估 **3–5 个 PR**。按当前 CI 每轮 ~15 min 计，验证成本高于代码成本。

### 3.3 不迁移的代价

- 计数口径分裂：132 处断言不在 doctest 的 557 例里，任何「用例数」叙事都要额外一句解释。
- 失败定位差：只有消息字符串，没有行号。
- **但这三条都不是判据可信度问题**——`check()` 是普通布尔断言，能红能绿，只是不好看。

## 4. 建议

**甲：保留双轨，本轮只做收口（推荐）**

1. `sdk/test/CMakeLists.txt`：把 `sdk_all_tests` 的 `add_test` 改为 `sdk_extractor_iso_tests`（`COMMAND ... TestSdkSuite extractor_iso`），目标数不变（15），消除 124 处重复、接上从未执行的 12 个格式验证（该分组无 `check()`，仅以退出码判定）。同时在 `run_group` 的 `Valid groups` 提示里补 `extractor_iso`。**（已落地，见 §6。）**
2. `doc/test-integrity-spec.md` §2 写明计数口径：**doctest 557 例 / TestSdkSuite 132 处 `check()` 分开报**，禁止合并成一个数字。
3. 迁移留作独立事项，前置条件：`test_extractor_spec` 的格式矩阵在 doctest 侧有对等覆盖（当前 `test_extractor.cpp` / `test_extractor_isolated.cpp` 不覆盖 11 种容器的 spec 字段）。

**乙：全量迁移** —— 收益（失败定位、单例运行）不足以抵消 3–5 个 PR 的成本与 `test_media_smoke` 的环境分支风险。**否决**。

**丙：直接删除老套件** —— `test_extractor_spec` 的 58 处格式矩阵与 `test_media_smoke` 的整库冒烟在 doctest 侧**没有对等覆盖**，删除即丢覆盖。**否决**。

## 5. 证据

- `sdk/test/TestSdkSuite.cpp:132`（`check()` 实现）、`:166-1010`（9 个函数）、`:1011`（`main`）、`run_group` 的分组映射。
- `sdk/test/CMakeLists.txt:74-140`（7 个老目标的 `add_test` 与 `TIMEOUT 1500`）。
- `build/ctest -N`：15 个目标，其中 7 个来自 `TestSdkSuite`。
- 本机 `ctest -R` 单目标耗时（见 §2.4）。
- `check()` 计数：`grep -c "check("` = 132；按函数分布见 §2.1。

## 6. 落地（#367，2026-11-29）

§4 的建议 1 已实施；建议 2（把两套计数分开报写进规格）与建议 3（迁移留后）各自成立，无需动作。

改动两处：

- `sdk/test/CMakeLists.txt`：`sdk_all_tests` → `sdk_extractor_iso_tests`（`COMMAND ... TestSdkSuite extractor_iso`）。
- `sdk/test/TestSdkSuite.cpp:1005`：`Valid groups` 提示补 `extractor_iso`。

实测（Windows / MinGW g++ 7.3 / Debug）：

| 项 | 改前 | 改后 |
|---|---|---|
| `ctest -N` 目标数 | 15 | 15 |
| `extractor_iso` | 未注册、从未执行 | 12 个格式全部 `initCheck: OK`、零 `[SKIP]`，0.09 s |
| 该槽位目标的耗时 | `sdk_all_tests` 2.49 s（§2.4） | `sdk_extractor_iso_tests` 0.09 s |
| 重复执行的断言 | 运行时 **121** 条 `[PASS]`：1 条 `LogWrapper init` + 120 条来自六个被测函数 | 0 |

121 与 125 的关系是这一票的实证：五个分目标各自跑一遍 `init_logger()`，合计 125 条 `[PASS]`
（5 条 init + 120 条函数体）；`all` 只跑一次 init，得 121 条（1 + 120）。**函数体那 120 条逐条相同，
`sdk_all_tests` 没有一条新增覆盖。**

`ctest -R sdk_ -j4` 全量 15/15 通过，106.19 s。

**本票未修（已知缺口）**：`extractor_iso` 两个函数没有一处 `check()`，失败只体现为退出码非零，
没有「哪个格式失败」的消息。补 `check()` 不新增 ctest 目标即可做，属 §11.8 的「计数口径重构」，
不在 #367 票面，未动。
