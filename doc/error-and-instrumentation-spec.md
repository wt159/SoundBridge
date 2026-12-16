# 错误码与观测出口规格

> **时点**：`2026-12-15`（地图 [#549](https://github.com/wt159/SoundBridge/issues/549) 收口，五张裁决票 [#551](https://github.com/wt159/SoundBridge/issues/551) / [#552](https://github.com/wt159/SoundBridge/issues/552) / [#553](https://github.com/wt159/SoundBridge/issues/553) / [#554](https://github.com/wt159/SoundBridge/issues/554) / [#556](https://github.com/wt159/SoundBridge/issues/556) 落地）。
> **定位**：错误语义与观测出口的**单点规格**。它把既有规格里分散、时点化的陈述收成可核验的条文，并给 `scripts/audit_invariants.py` 提供机械期望值。
> **真源优先级**：源码 > 本规格 + 各 ADR > `docs/research/*` 事实快照。本文与既有规格冲突处，走 §6 更正注记；既有规格的原文行一律不动（纯新增注记已分别落在 `doc/app-ui-spec.md`、`doc/player-state-contract.md`、`doc/observability-contract.md`、`doc/bad-input-spec.md`）。

## 1. 目的地与边界（不重裁声明）

**本规格不重裁**以下两份规格的任何既有裁决，只引用、不复制、不改写：

- `doc/observability-contract.md`：L0–L3 等级总纲、§3.1 非门禁标准措辞、§3.2 定标五步、§3.5 「永久不设数值阈值」与 O1 / O2 / O3 的既有裁决。
- `doc/player-state-contract.md`：播放器三态、回调顺序、`ErrorAction` 表、「必须上报清单」与 §6.2 的既有条文（本规格只补注记，见 §3.2）。

**本规格的收债对象**（地图 #549 的目的地）：同一事实两处独立定义时的**可静默漂移**，以及「已记录、无读者、无守卫」的**观测出口**。所有改动**零新增错误码、零新增公开能力位、零数值阈值、零 ctest 判据增减**。

## 2. 术语（就地定义；`GLOSSARY.md` 冻结不动）

| 词 | 定义 |
|---|---|
| **有码但不承诺上报** | 在 `sdk/ErrorCode.cpp` 有查表项、值集合冻结期内保留、生产链**零上报点**的码。① 不是「将来会报」的能力承诺；② 不是「仅供诊断输出」的码。`doc/observability-contract.md` §3 写作「有码不承诺上报」指同一事。 |
| **可达码** | 生产链存在至少一个上报点的枚举值；与「有码但不承诺上报」互为补集（`Ok` 不参与分组：它不是错误）。 |
| **用户文案** | subtitle 通道上显示给用户的串，唯一真源是 `doc/app-ui-spec.md` §5.2 的穷尽表（§3.3）。 |
| **诊断面** | 仅 `autoSkipOnError` 关闭时出现的 `QMessageBox`（`doc/app-ui-spec.md` §5.4）：`FormatError(code, detail)` + 英文枚举名 + `Trace:`。内部英文术语只许出现在这里与日志。 |
| **段（播放会话）** | `traceId` 的聚合单位：两个刷新点之间的一段播放，不是「一次连续收听」（详见 `doc/player-state-contract.md` §6.2 的 2026-12-14 #553 注记）。 |
| **必打点指标** | `Metrics::RecordTiming/Count/Gauge` 落到 `metric=` 日志行的量；本规格 §4.1 表是唯一清单。 |
| **线格式** | §4.3 冻结的 `metric=` 行字段顺序与取值约定。 |
| **离线取数** | 人工在本机对日志文件运行 `scripts/metrics_report.py`；非门禁、不接 CI（§4.5）。 |

## 3. 错误面

### 3.1 码表与两份枚举

**真源形态**：公开头 `sdk/include/soundbridge/error.h` 与内部头 `sdk/ErrorCode.hpp` 各有一份手抄的 `ErrorCode` / `ErrorModule` / `ErrorSeverity` / `ErrorAction` 与 `ErrorInfo` / `ErrorCodeInfo`。本图**不合并**两份定义（否决 `.def` 宏表：会迫使公开 include 目录新增文件并降低公开枚举的改动摩擦）。

**编译期补强**（ADR 0001 的补强段，不改 ADR 原文）：`sdk/error_impl.cpp` 内 31 条 `static_assert` 钉住四个枚举的**全部成员数值**（`ErrorCode` 14 + `ErrorModule` 8 + `ErrorSeverity` 4 + `ErrorAction` 5），5 条 `offsetof` + `sizeof` 钉住 `ErrorInfo` 的字段偏移与总大小。任一侧改值、换序、对调字段 ⇒ 构建失败。

**限度（必须照实读）**：

1. `-Wswitch` 在本仓两个 toolchain 只随 `-Wall` 开、**无 `-Werror`**（`-Werror` 仅 `linux_arm_gnueabihf`，不在 CI），且 `GetErrorInfo` 有 `default:` 使 `-Wswitch` 失活。因此「公开头新增码、内部表缺 case」**编译期抓不到**，只由 §4.6 审计项与 review 纪律挡。
2. 编译期守卫只保证**数值对齐**，不保证 `recoverable` / `action` 两列的填充质量（语义正确性由判据与 review 负责）。
3. `0x030002` 是既有空洞（ADR 0001 删除 `DecodeFailed` 后留下），**不得补洞**；审计与解析一律按显式名值对，禁止「同前缀连续」遍历假设。
4. 审计脚本不在 CI → 它是**纪律门禁**，不是构建门禁。

> **2026-12-16 #565 注记（原文不改，定向推翻以本条为准）**：第 4 条「审计脚本不在 CI」已过期——静态不变量审计（`scripts/audit_invariants.py`）现已作为 CI 硬门禁：`sdk-coverage.yml` / `sdk-windows.yml` 各插一步 `--ctest`（Windows 设 `PYTHONUTF8=1`），并新增轻量 `invariants.yml` 覆盖纯文档提交（不带 `--ctest`）。改释边界：**静态不变量审计**（判据 / 锚点 / 命令口 / ABI / 格式三清单 / 错误码 / 指标 / ctest 数量）属 CI 门禁；**观测（指标数值）** 仍永久非门禁、不设阈值（`observability-contract.md` §3.1 / §3.5 / O2 不动）。§4.6「不进 ctest」与 ctest 15 目标维持不变。另：根 `CMakeLists.txt` 已对首方目标启用 `-Werror`（#565 D4），但第 1 条结论不变——`GetErrorInfo` 的 `default:` 仍使 `-Wswitch` 失活。

### 3.2 上报清单与「有码但不承诺上报」

**必须上报清单**的唯一真源是 `doc/player-state-contract.md` §6.2（含其 2026-11-22 / 2026-12-14 两条注记）。本规格不复写清单；只登记口径：

- 「**有码但不承诺上报**」今日 = `PlaylistEmpty` / `ResampleInitFailed` / `ResampleFailed`（定义与行号更正见 `doc/player-state-contract.md` §6.2 的 2026-12-14 #552 注记，测试注释 `sdk/test/unit/test_error.cpp` 只留指针）。
- **再开条件**：给清单内任一号新增上报点属契约变更，须同批重审其 `action`、补判据、追加 §6.2 更正。不得以「测试注释早写了」为由直接加调用点。
- **§6.2 表内 `Resample*` 的读法**：指重采样失败会被汇总上报为 `DecodeInitFailed`，不是那两个枚举值（原文一字不动，按注记读）。
- 审计白名单：三码在 `sdk/` 非 `test/`、非 `ErrorCode.{hpp,cpp}` 中只允许出现在 `sdk/include/soundbridge/error.h` 的枚举行，以及 `sdk/error_impl.cpp` 的 `static_assert` 行（#556 的数值守卫，仅编译期）。其余任何引用 ⇒ 审计红。

### 3.3 用户文案穷尽表（13 行 / 10 个不同串）

`doc/app-ui-spec.md` §5.2 的 2026-12-14 注与表是唯一真源；下表是裁决时的口径记录（表内行为不可漂移的机械期望由 §4.6 审计与 `UI-E6` 守）：

| 码 | 文案 | 类别 |
|---|---|---|
| `ExtractorUnsupported` | `FORMAT NOT SUPPORTED` | 可达专属 |
| `ExtractorInitFailed` | `FILE IS DAMAGED - CANNOT PLAY` | 可达专属 |
| `FileOpenFailed` | `FILE CANNOT BE OPENED` | 可达专属 |
| `DecodeInitFailed` | `FILE CANNOT BE DECODED` | 可达专属 |
| `DataCorrupted` | `FILE IS CORRUPTED` | 可达专属 |
| `DataTruncated` | `FILE MAY BE INCOMPLETE` | 可达专属 |
| `PlayerNoCurrent` | `NO TRACK SELECTED` | 可达专属 |
| `AudioDeviceOpenFailed` | `AUDIO DEVICE CANNOT BE OPENED` | 可达专属 |
| `AudioDeviceStartFailed` | `AUDIO DEVICE CANNOT BE STARTED` | 可达专属 |
| `ResampleInitFailed` | `PLAYBACK ERROR` | 零上报共用 |
| `ResampleFailed` | `PLAYBACK ERROR` | 零上报共用 |
| `PlaylistEmpty` | `PLAYBACK ERROR` | 零上报共用 |
| `Unknown` | `PLAYBACK ERROR` | 零上报共用（cast 兜底） |

- **`Ok` 不进表**：不是错误，`errorReasonText(Ok)` 返回空串（零生产调用，登记为例外）。
- **9 条可达文案两两不同**；4 条零上报共用 `PLAYBACK ERROR`，与 9 条两两不同 ⇒ **10 个不同串**。「每码一句、禁止共用」只约束 9 个可达码；4 个零上报共用的依据是 §3.2 的登记。
- `Unknown` 不属「预留码」：它是 cast 值的兜底枚举值，从无上报点，就地定性。
- **cast 未知数值**（`static_cast<ErrorCode>(999)`）：走 `errorReasonText` 尾随 `return` 得 `PLAYBACK ERROR`（旧行为 `UNKNOWN ERROR`）——行为变化，已登记。
- `errorReasonText` 是 14 标签的穷举 `switch`、**无 `default:`**；内部术语 `ErrorInfo.message` 与 `detail` **禁止进 subtitle**，只许出现在弹窗（§3.4）与日志。**例外**：批量扫描汇总档（规则 3）的 `detail` 是 SDK 拼好的用户句。

### 3.4 三档拼接与后缀规则

基础文案 + 后缀规则 1/2/3 的原文与表在 `doc/app-ui-spec.md` §5.2（含 2026-11-30、2026-12-06、2026-12-14 注）。本规格只登记裁决增量：**规则 1 增加合取项 `action != None`**——仅 `recoverable == true`、`action != None`、`positionMs > 0` 三者同时满足才追加 ` AT mm:ss`。`PlayerNoCurrent`（`recoverable == true`、`action == None`）在位置残留时不得出现 ` NO TRACK SELECTED AT 00:42` 式自相矛盾。

弹窗（`doc/app-ui-spec.md` §5.4）保持诊断面原样、一字不动；同一错误在两通道用两套措辞是**通道差异**，不是双真源。

### 3.5 错误面机械守卫（不进 ctest）

`scripts/audit_invariants.py` 的三项（期望值由源码解析，脚本内无字面计数）：

1. `sdk/ErrorCode.hpp` 的枚举**全集合（含 `Ok`）** == `app/playercontroller.cpp` `errorReasonText` 的 `case` 标签集合（14 标签，`Ok` 返回空串）；
2. 该 `switch` 内无 `default:`；
3. `errorReasonText` 函数体内不出现 `GetErrorInfo`（防回到 `message` 外显；字面「文案 ≠ `toUpper(message)`」形式对 `DataCorrupted` / `DataTruncated` 恒假，见 §6.1）。

## 4. 观测面

### 4.1 必打点清单（冻结现状 = 6 个指标名）

| 指标名 | type | unit | 触发条件 | 落点 |
|---|---|---|---|---|
| `open_file_ms` | timing | ms | 入列成功分支（失败在 `:1044` 前 `return nullptr`，不记） | `sdk/MusicPlayList.cpp:1044-1046` |
| `track_switch_ms` | timing | ms | `commitSwitch` 成功收尾（旧任务退役 → 新任务 `start()` 返回） | `sdk/MusicPlayList.cpp:1573-1575` |
| `switch_open_ms` | timing | ms | IO 执行器 job 内 `acquire()` 返回后（成败都记，状态作废除外） | `sdk/MusicPlayList.cpp:1633-1634` |
| `switch_open_pending_total` | count | count | 切歌 open 超 50 ms 等待窗、转 pending | `sdk/MusicPlayList.cpp:1668-1669` |
| `datasource_open_handles` | gauge | count | 扫描汇总 / 切歌完成两边界（经 helper） | `sdk/MusicPlayList.cpp:61`（调用 `:829` / `:846`） |
| `datasource_open_peak` | gauge | count | 同上 | `sdk/MusicPlayList.cpp:63`（调用 `:829` / `:846`） |

- **「必」的语义**：6 个指标是**冻结的清单**，不是「以后每条关键路径都要打点」的承诺。`Metrics` 在内部头 `sdk/Metrics.h`（公开面零命中），增删埋点不碰 ABI。
- 新增指标名须先在 `doc/app-ui-spec.md` §5.2 同级的清单记录（即本表）加行并写理由；删/改名由 §4.6 审计项挡。

### 4.2 明确不补（各有理由；反悔须另开票）

| 缺口 | 裁决 | 理由 |
|---|---|---|
| 首次解码 / 首帧出音 / 设备打开 / 重采样初始化 | 不补 | §3.5 永久不设阈值 ⇒ 无消费方、无基线；首播延迟已有 L0 判据 `startToFirstPcmUs`（测试仪表）；O1 实测解码线程写入会放大 `-j4` flake（`observability-contract.md` §4.4） |
| `open_file_ms` / `track_switch_ms` 失败分支 | 不补 | 同名指标混「成功耗时 / 失败耗时」会污染聚合；分开须加 `outcome=` 字段 ⇒ 破字段集冻结且旧日志不可互读；失败存在性与成因由错误面与 `scan summary causes` 覆盖 |
| `app/` 侧埋点 | 不补 | `app/` 有日志面（公开 `soundbridge::LogMessage/LogPrintf`）但零 `metric=`；观测面留在 `sdk/`。UI 首帧耗时属新量、无基线 |

**反悔通道**：将来要补失败耗时须**另开新票**，同批重裁字段集（引入 `outcome=` 或独立指标名）与 §4.3 冻结条文。

### 4.3 字段集冻结（线格式）

实测样例（`build/app/log/`）：

```
[2026-11-22 12:54:34.127675] [0x0000c248] [I] - [Metrics] metric=open_file_ms type=timing value=1 unit=ms traceId=1795323274125-1 index=0 file=D:/workspace/SoundBridge/music\48000_fltp_1.aac
```

**进契约（稳定）**：

1. 字段顺序固定：`metric= type= value= [unit=] [traceId=] [index=] [file=]`。
2. 可选字段**缺省即不出现**：`unit` 空不输出（`RecordTiming` 恒 `ms`、`RecordCount` 恒 `count`、gauge 由调用方给，现为 `"count"`）；`traceId` 空不输出；`index < 0` 不输出；`file` 空不输出。
3. **`file` 永远是末字段，值吞到行尾**（`SanitizeTagValue` 只去 CR/LF ⇒ 单行，空格 / `=` 原样保留）；**`file` 之后不得新增字段**。
4. `value` 为十进制数（timing/count 整数；gauge 固定 3 位小数）；`traceId` 非空时不带空白（格式「毫秒-每实例序号」，见 `player-state-contract.md` §6.2 注记）。
5. 解析须从 `[Metrics]` 之后的 `metric=` 起定位；禁止按整行空格切通用 `k=v`（`file` 含空格会破）；未知键忽略（向前兼容）。

**稳定但不承诺**：日志前缀（时间戳 / 线程 / `[I]` / `[Metrics]` tag）、`unit` 的取值集合（只承诺 `timing→ms`、`count→count`）、gauge 小数位以外的格式细节、日志轮转命名与目录。

**不改**：`SanitizeTagValue` 与 `Metrics.cpp` / `Metrics.h` 一字不动。

### 4.4 traceId 归属（只写指针）

`traceId` 的段定义、四个刷新点、被拒绝的切歌也刷新、两类指标标签归属、公开面承诺与行号更正，**唯一落点**是 `doc/player-state-contract.md` §6.2 的 2026-12-14 #553 注记。本规格不重写、不复述。

### 4.5 最小消费者：`scripts/metrics_report.py`

**定位**：L2 的**离线取数工具**。**不进 CI**（`observability-contract.md` O2 已裁「维持 CI 不可见」）、**不设阈值、不输出 PASS/FAIL**；文件头带 §3.1 标准措辞。

```
python scripts/metrics_report.py [paths...] [--by name|traceId] [--json] [--all-fields]
```

- `paths`：文件或目录（目录递归收集 `*.log`，排序后读取）；缺省 `./log`。
- `--by name`（缺省）：按名聚合全体；`--by traceId`：按 `(name, traceId)` 分组。
- 文本表列：`NAME | TYPE | UNIT | N | MIN | MEDIAN | MAX | SUM | LAST`（`--by traceId` 时最左加 `TRACE`）；不适用填 `-`。timing 给 `n/min/median/max`；count 给 `n/sum`；gauge 给 `n/min/max/last`。
- `--json`：`{"rows":[{"name","type","unit","traceId","n","min","median","max","sum","last"}]}`（不适用为 `null`）。
- `--all-fields`：不聚合，逐条输出解析到的字段（排障用）。
- 退出码：`0` 正常（**含 0 匹配行**；无匹配 ≠ 失败）；`2` 输入路径不存在 / 不可读。

### 4.6 观测面机械守卫（`audit_invariants.py`，不进 ctest）

`audit_metrics()` 三项（期望值从本规格 §4.1 表解析，脚本内不硬编码 6 个名字）：

1. 指标名集合 == `sdk/`（排除 `3rdparty/`、`test/`、`Metrics.cpp`）中 `RecordTiming(` / `RecordCount(` / `RecordGauge(` 首参字面量集合；
2. 每名 `type` 与所用 `Record*` 函数一致（`RecordTiming↔timing`、`RecordCount↔count`、`RecordGauge↔gauge`）；
3. `sdk/Metrics.cpp` 的 `LogMetric` 函数体内 `oss <<` 键字面量次序为 `metric= < type= < value= < unit= < traceId= < index= < file=`。

## 5. 机械守卫总表（与其它票的合流）

`scripts/audit_invariants.py` 在既有七项之外新增下列断言，**均不进 ctest**，任一项失败返回码非 0、与既有项同一输出：

| 来源票 | 检查函数 | 断言数 |
|---|---|---|
| #551 | 错误文案（case 集合 / 无 `default:` / 无 `GetErrorInfo`） | 3 |
| #552 | 有码但不承诺上报三码的引用白名单 | 1 |
| #553 | `beginSegmentSwitch` 调 `bumpTraceId(` / `bumpTraceId` 调 `setTraceId(` / `Impl` 构造体内有 `m_traceId = newTraceId()` | 3 |
| #556 | 公开与内部枚举 `(name,value)` 相等 / `GetErrorInfo` case 集合 / 兄弟枚举成员集合 | 3 |
| #554 | 指标名集合 / type 一致 / `LogMetric` 键序 | 3 |

行为侧：`sdk_interaction_tests` 新增 1 个 `TEST_CASE`（空列表两次 `play()` 的 `last_trace_id` 非空且不同，**不是新判据**）；`sdk_app_ui_tests` 的 `UI-E6` 等量扩写（同 id / 同类 / 同数）、`UI-E3` 扩负例（`PlayerNoCurrent` + 5000 ms 不含 ` AT `）。

## 6. 更正注记

### 6.1 落地期更正（2026-12-15）

1. **#551 审计断言 3 的字面形式对两码恒假**：`DataCorrupted`（`FILE IS CORRUPTED`）与 `DataTruncated`（`FILE MAY BE INCOMPLETE`）的既有专属文案本就和 `toUpper(GetErrorInfo(code).message)` 逐字相同，故「任一码的 app 文案 ≠ `toUpper(message)`」在正确实现上也会红。落地改为**源码级守卫**：`errorReasonText` 函数体内不出现 `GetErrorInfo`（等价于「没有任何分支回到 message 外显」），与断言 1、2 合起来仍是完整守卫。
   **断言 1 同步修正**：#551 决议正文写「非 `Ok` 集合 == case 标签集合」，而同票代码改写项要求 14 标签穷举（含 `Ok` → 空串）。落地按后者：审计比较**枚举全集合（含 `Ok`）** == case 标签集合。
2. **#552 白名单增加 `sdk/error_impl.cpp` 的 `static_assert` 行**：#556 的 31 条编译期数值断言会引用全部三个预留码名，属编译期对齐、不是上报点。白名单允许该文件内只出现在 `static_assert` 行，其余引用仍红。
3. **#556 兄弟枚举与偏移守卫**：`ErrorInfo` 的两个 `bool`/枚举槽位对调可保持 `sizeof == 24`，故同批补 5 条 `offsetof` + 1 条 `sizeof(bool)`。

### 6.2 既有规格注记落点（既有行一字不动）

| 文件 | 落点 |
|---|---|
| `doc/app-ui-spec.md` | §5.2 表追加 7 行 + 2026-12-14 #551 注；§5.5 `UI-E6`、§9.2 `UI-A6`、§9.7.1 E 行文案同步；§9.7.2 计数不变注；§11 变更记录 |
| `doc/player-state-contract.md` | §6.2 #552 五段注 + #553 六段注 |
| `doc/observability-contract.md` | 文末时点注记（§5 落点行号更正 + 指针） |
| `doc/bad-input-spec.md` | §8.3 时点陈述注 |
| `docs/research/error-instrumentation-inventory.md` | 研究快照归档（文首归档说明） |

## 7. 界外

- 新增公开能力位 / 新增错误码值 / ABI 升到 3；合并两份枚举真源。
- 指标数值阈值、把观测或审计接成 CI 门禁（`observability-contract.md` §3.1 / §3.5 / O2 永久裁决）。
- `status_t` 全量重构、日志系统本体（g3log 封装 / 轮转 / 格式）、`GLOSSARY.md` 任何改动。
- 用户文案的国际化 / 视觉重设计；弹窗面重排；`app/` 侧埋点。
- BadInput 55 例 / 400 断言基线改动；`doc/app-ui-spec.md` 既有行改写。

> **2026-12-16 #565 注记（原文不改，定向推翻以本条为准）**：本节第 2 条中「审计」二字只对**观测数值**有效——指标数值阈值、把观测接成 CI 门禁仍属界外（`observability-contract.md` §3.1 / §3.5 / O2 永久裁决）；**静态不变量审计**已作为 CI 硬门禁落地（两条主 workflow 的 `--ctest` 步 + 轻量 `invariants.yml`），不在界外。见 §3.1 的 2026-12-16 #565 注记。

## 8. 不变式

判据 **115**（自动 102 / 半自动 10 / 人工 3）· 锚点 **39** · `PlayerCommandPort` **22** · `SOUNDBRIDGE_ABI_VERSION` **2** · `AppUiPorts` 4 字段 · ctest **15** 目标 · 坏输入 **55 例 / 400 断言** · 工厂注册表 19 / 扫描白名单 18 / 覆盖度矩阵 24 行 × 18 扩展名。
