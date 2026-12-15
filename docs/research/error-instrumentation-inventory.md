# 错误面与观测面现状盘点 · 事实快照（票 #550 / 地图 #549）

> **归档说明（2026-12-15，地图 [#549](https://github.com/wt159/SoundBridge/issues/549) / 落地票 [#555](https://github.com/wt159/SoundBridge/issues/555)）**：本文原产于 `research/error-instrumentation-inventory` 分支提交 `bced62017`（票 #550 的一手盘点），现随落地票归档进 `master`，正文未改。本文是**时点快照**（基线 `master @ f8dbd8efbf`）：所有 `文件:行号` 与计数均对应该时点；与源码或新规格冲突处以源码与 [`doc/error-and-instrumentation-spec.md`](../error-and-instrumentation-spec.md) 为准。文内「3 处埋点」（旧口径）已被本图实测更正为 6 指标 / 7 条 `Record*` 语句（#554 决议）。


> **时点**：`2026-12-14`。**基线**：`master @ f8dbd8efbf0a800e52cc869437a5176f0a5c7d15`（`git rev-parse HEAD`，核对前工作区无未提交改动）。
> **本文件是时点快照；凡与源码冲突，一律以源码为准。**
> 由 `research` skill 流程产出：逐条回到一手来源（本仓库源码、公开头、规格、ADR、CI workflow 文本、本机 `package/` 现场日志），每个断言附 `文件:行号`。
> **只给事实与证据，不做决策、不改任何生产代码 / 规格 / 判据**；本文件唯一变更。文中计数**全部由命令产出**，命令与输出见 §0。

---

## 0. 方法与命令清单（所有计数的来源）

Grep 限定显式文件列表或 `--include`，未对 `sdk/3rdparty` 做任何全仓搜索（`sdk/3rdparty/dist` 含二进制）。

| # | 命令 | 输出 |
|---|---|---|
| C1 | `git rev-parse HEAD` | `f8dbd8efbf0a800e52cc869437a5176f0a5c7d15` |
| C2 | `awk '/^enum class ErrorCode/,/^};/' sdk/ErrorCode.hpp \| grep -cE '^\s+[A-Za-z]+\s*='` | `14`（枚举值总数，含 `Ok`） |
| C3 | 同上再 `\| grep -vc '^    Ok '` | `13`（非 `Ok` 码数） |
| C4 | `grep -n "ErrorCode::" sdk/MusicPlayList.cpp sdk/MusicPlayer.cpp sdk/audio/decode/AudioStreamDecoder.cpp \| grep -v "ErrorCode::Ok" \| awk -F'ErrorCode::' '{split($2,a,"[ ,);]"); print a[1]}' \| sort \| uniq -c` | `AudioDeviceOpenFailed 1 / AudioDeviceStartFailed 1 / DataCorrupted 11 / DataTruncated 2 / DecodeInitFailed 11 / ExtractorInitFailed 3 / ExtractorUnsupported 1 / FileOpenFailed 9 / PlayerNoCurrent 1`；`ResampleInitFailed` / `ResampleFailed` / `PlaylistEmpty` / `Unknown` **不在输出中（0）** |
| C5 | `grep -c "case soundbridge::ErrorCode::" app/playercontroller.cpp` | `6`（专属文案 case） |
| C6 | `grep -rn "Metrics::Record" sdk/ --include=*.cpp \| grep -v "Metrics.cpp:" \| wc -l` | `6`（生产链调用点；另有 3 行是 `sdk/Metrics.cpp` 的定义，已排除） |
| C7 | `grep -rho 'Metrics::Record[A-Za-z]*("[a-z_]*"' sdk/ --include=*.cpp \| sort \| uniq -c` | 5 个单行名，各 1 次：`RecordCount("switch_open_pending_total"`、`RecordGauge("datasource_open_handles"`、`RecordGauge("datasource_open_peak"`、`RecordTiming("switch_open_ms"`、`RecordTiming("track_switch_ms"`；第 6 个 `open_file_ms` 因跨行调用未被此正则捕获（`sdk/MusicPlayList.cpp:1044-1045`） |
| C8 | `grep -rn "metric=" scripts/ .github/ cmake/ --include=*.py --include=*.ps1 --include=*.sh --include=*.yml \| wc -l` | `0`（全仓工具链无任何 `metric=` 解析者） |
| C9 | 逐码 `grep -rn "ErrorCode::<Code>" sdk/test/ app/tests/ --include=*.cpp --include=*.hpp \| grep -v "test_error.cpp" \| grep -E "CHECK\(\|REQUIRE\(\|QCOMPARE\|QVERIFY" \| wc -l` | `FileOpenFailed 10`、`ExtractorUnsupported 1`、`ExtractorInitFailed 2`、`DataTruncated 8`、`DataCorrupted 10`、`AudioDeviceOpenFailed 1`；`DecodeInitFailed 0`、`PlayerNoCurrent 0`、`AudioDeviceStartFailed 0` |
| C10 | `grep -c "metric=" package/SoundBridge_portable/log/soundbridge_20261205_214006_00000.log` | `38`（现场样本；该路径被 `.gitignore:7` 忽略，属本机 `package/` 未纳管产物，非提交内容） |
| C11 | 同 C10 按名聚合 | `open_file_ms 16`、`datasource_open_handles 6`、`datasource_open_peak 6`、`switch_open_ms 5`、`track_switch_ms 5`、`switch_open_pending_total 0` |
| C12 | 同 C10 按标签聚合 | `traceId=` **38/38**；` index=` **36/38**；` file=` **36/38** |
| C13 | `grep -rn "status_t" sdk/ --include=*.h --include=*.hpp \| grep -v "/test/" \| wc -l` | `96`（`status_t` 出现行数）；其中作为返回类型的函数 `52` 处（`grep -E "status_t +[A-Za-z_]+ *\("`）；公开头 `sdk/include/` 内 **0** 处 |
| C14 | `grep -rn "StreamMetrics" sdk/MusicPlayer.cpp sdk/MusicPlayer.h sdk/audio/decode/AudioStreamDecoder.cpp \| wc -l` | `9`（均为取数 / 转出，非落日志） |
| C15 | `grep -rn "grep -E" .github/workflows/*.yml \| wc -l` | `5`，其中只有 1 处针对观测字段（`sdk-coverage.yml:127`：`peakHeldBytes\|silenceFills\|startToFirstPcmUs\|initScanUs\|packets\|boundaryMicros`），**无一处匹配 `metric=`** |

---

## 1. 总览

| 量 | 实测 | 命令 |
|---|---|---|
| `ErrorCode` 枚举值 | 14（`Ok` + 13） | C2 / C3 |
| 有生产点的码 | 9 | C4 |
| 零生产点的码 | 4（`ResampleInitFailed` / `ResampleFailed` / `PlaylistEmpty` / `Unknown`） | C4 |
| `errorReasonText` 专属 case | 6 | C5 |
| 落到 `default`（内部英文 `toUpper()`）的码 | 7 | §2 表 |
| `Metrics::Record*` 生产链调用点 | 6（指标名 6 个） | C6 / C7 |
| `metric=` 行解析者 | 0 | C8 |
| 有 E2E 上报判据（断言上报的码值）的码 | 6 | C9 |

---

## 2. 表 A · 逐码四问（13 个非 `Ok` 码）

图例：**上报**=生产链是否有到 `onMusicPlayerError` 的路径（同步=调用方线程内直接回调；异步=跨线程/延后）；**index/path**=回调参数是否绑定曲目；**文案**=`app/playercontroller.cpp` 的 `errorReasonText`（`:11-29`）；**判据**=钉住该码的测试；**日志**=上报前是否 `LogPrintfWithTrace`（带 `m_traceId`）。

| 码 | 生产点（文件:行） | 上报路径 / 同步性 / index·path | 用户文案 | 判据 | 带 `traceId` 日志 |
|---|---|---|---|---|---|
| `FileOpenFailed` `0x010001` | `sdk/MusicPlayList.cpp:210`（贮存默认）、`:936`、`:957`、`:971`、`:979`（open 失败分支）、`:1832`+`:1839`（播放期重开失败） | ①探测/入列失败 → `reportError`（`:1845`）→ `onMusicPlayListError` → `sdk/MusicPlayer.cpp:1254`（**同步**，控制线程）→ `onMusicPlayerError`；**用户显式命令 index 固定 -1**（`:1848-1857`），批量扫描绑 index；path 恒绑。②播放期重开失败 → `reportPlaybackOpenFailure`（`:1823`，绕过扫描降噪门槛）→ 独立回调 `onPlaybackOpenFailed` → `sdk/MusicPlayer.cpp:1188`（同步；pending 切歌路径由控制队列回投，**异步**）→ `onMusicPlayerError`，index+path 全绑 | 专属 `:18` `FILE CANNOT BE OPENED` | **E2E 10 处**（`sdk/test/unit/test_http_source.cpp:518`/`:862`/`:966`/`:988`、`test_live_source.cpp:452`、`test_player_integration.cpp:2557`、`test_playlist.cpp:879`、`test_switch_pending.cpp:202`/`:426` 等）；Info 表 `test_error.cpp:16-23`、action 表 `:163`、FormatError `:221`/`:333`；**无码值钉** | ✓ `sdk/MusicPlayList.cpp:1858`、`:1830` |
| `ExtractorUnsupported` `0x020001` | `sdk/MusicPlayList.cpp:994`（扩展名未注册 → 探测即拒，`extensionRegistered` 判定） | `reportError`（`:1845`）→ `onMusicPlayListError` → `sdk/MusicPlayer.cpp:1254`（**同步**）；扫描时 index 绑条目下标，用户命令时 -1；path 绑 | 专属 `:14` `FORMAT NOT SUPPORTED` | Info `test_error.cpp:25`、action `:149`、**E2E 1**（`sdk/test/unit/test_bad_input.cpp:1390`）；无码值钉 | ✓ `sdk/MusicPlayList.cpp:1858` |
| `ExtractorInitFailed` `0x020002` | `sdk/MusicPlayList.cpp:993`（已注册但 extractor 构造失败）、`:1512`（`replacePlaybackTask` 见 extractor 空）、`:1591`（`beginSwitch` 见 extractor 空） | 同 `reportError` → `onMusicPlayListError`（**同步**）；后两处 index 恒绑（非用户命令，`userInitiated` 默认 `false`，见 `sdk/MusicPlayList.h:425-426`）；path 绑 | 专属 `:16` `FILE IS DAMAGED - CANNOT PLAY` | Info `test_error.cpp:34`、action `:151`、**E2E 2**（`test_bad_input.cpp:1373` 等）；无码值钉 | ✓ `sdk/MusicPlayList.cpp:1858` |
| `DecodeInitFailed` `0x030001` | `sdk/audio/decode/AudioStreamDecoder.cpp` 11 处（`:141`、`:184`、`:570`、`:590`、`:598`、`:604`、`:676`、`:682`、`:911`、`:1074`、`:1113`）→ `setError`；另有 `sdk/MusicPlayer.cpp:510`（`startCurrentTask` 失败兜底） | ①解码线程置 ERROR → **消费线程轮询** `handleDecodeError`（`sdk/MusicPlayer.cpp:1055`，**异步**，且必须等 ring 播空才报，`:1012-1016`）→ `onMusicPlayerError`，index+path 全绑；②`:510` 走 `onMusicPlayListError`（**同步**） | 专属 `:20` `FILE CANNOT BE DECODED` | Info `test_error.cpp:43`、action `:153`；**E2E 0**；**无码值钉** | ✓ `sdk/MusicPlayer.cpp:1071`（异步路）/ `:1273`（同步路） |
| `DataTruncated` `0x030003` | `sdk/audio/decode/AudioStreamDecoder.cpp:411`、`:445` | `handleDecodeError`（**异步**，等 ring 播空）→ `onMusicPlayerError`，index+path 绑 | 专属 `:24` `FILE MAY BE INCOMPLETE` | Info `test_error.cpp:52-59`（**缺 `severity` 断言**）、action `:155`、**码值钉 `:58`（`== 0x030003`）**、**E2E 8** | ✓ `sdk/MusicPlayer.cpp:1071` |
| `DataCorrupted` `0x030004` | `AudioStreamDecoder.cpp:406`、`:430`、`:637`、`:659`、`:705`、`:725`、`:829`、`:858`、`:1113`、`:1177`、`:1198` | 同上（**异步**） | 专属 `:22` `FILE IS CORRUPTED` | Info `test_error.cpp:61-68`（**缺 `severity` 断言**）、action `:157`、**码值钉 `:67`**、**E2E 10** | ✓ `sdk/MusicPlayer.cpp:1071` |
| `ResampleInitFailed` `0x040001` | **无**（重采样初始化失败被记成 `DecodeInitFailed`：`AudioStreamDecoder.cpp:184`、`:911`，detail 为 `"resample init failed"`） | 无上报路径（表里 `recoverable=true` / `action=SkipTrack` 从未被生产链使用） | `default` → `RESAMPLE INIT FAILED` | 仅 Info `test_error.cpp:70`、action `:169`；**E2E 0**、无码值钉 | —（不上报） |
| `ResampleFailed` `0x040002` | **无** | 无上报路径 | `default` → `RESAMPLE FAILED` | 仅 Info `test_error.cpp:79`、action `:171`；**E2E 0** | — |
| `PlaylistEmpty` `0x050001` | **无** | 无上报路径 | `default` → `PLAYLIST IS EMPTY` | 仅 Info `test_error.cpp:88`、action `:167`；**E2E 0** | — |
| `PlayerNoCurrent` `0x060001` | `sdk/MusicPlayer.cpp:498`（`_play` 时无当前曲目） | **直接**调 `onMusicPlayerError`（**同步**，控制线程），`index=-1`、`path=""` | `default` → `NO CURRENT TRACK`（`recoverable=true`，`positionMs>0` 时还会拼 ` AT mm:ss`） | 仅 Info `test_error.cpp:97`、action `:165`；**E2E 0** | **✗ 无**：只有 `:496` `LOG_ERROR(LOG_TAG, "m_curMusicProperties is nullptr")`，不带 trace |
| `AudioDeviceOpenFailed` `0x070001` | `sdk/MusicPlayer.cpp:519` | `onMusicPlayListError` → `sdk/MusicPlayer.cpp:1254`（**同步**），先停设备（`:1276-1279`）再 `onMusicPlayerError`；index+path 绑 | `default` → `AUDIO DEVICE OPEN FAILED`（`recoverable=true` → 会拼 ` AT mm:ss`） | Info `test_error.cpp:106`、action `:159`、**E2E 1**（`test_player_integration.cpp:325`） | ✓ `:1273` |
| `AudioDeviceStartFailed` `0x070002` | `sdk/MusicPlayer.cpp:534` | 同上（**同步**），index+path 绑 | `default` → `AUDIO DEVICE START FAILED` | 仅 Info `test_error.cpp:115`、action `:161`；**E2E 0** | ✓ `:1273` |
| `Unknown` `0x7fffffff` | **无**（仅 `sdk/ErrorCode.cpp:86-88` 的 `default` 分支兜底，对任意未知数值同样生效） | 无上报路径；仅当外部把未知数值塞进 `ErrorCode` 才会出现 | `default` → `UNKNOWN ERROR` | `test_error.cpp:124-131`（`static_cast<ErrorCode>(999)`）、`:133-140` | — |

### 2.1 会以**内部英文术语**外显到 UI 的完整码清单

`errorReasonText` 的 `default`（`app/playercontroller.cpp:26-27`）返回 `GetErrorInfo(code).message` 的 `toUpper()`，共 **7 个码**（13 − 6）：

- **今天可达**（有生产点）：`PlayerNoCurrent` → `NO CURRENT TRACK`；`AudioDeviceOpenFailed` → `AUDIO DEVICE OPEN FAILED`；`AudioDeviceStartFailed` → `AUDIO DEVICE START FAILED`。
- **今天不可达**（零生产点，但只要将来新增上报点就立刻外显）：`ResampleInitFailed` → `RESAMPLE INIT FAILED`；`ResampleFailed` → `RESAMPLE FAILED`；`PlaylistEmpty` → `PLAYLIST IS EMPTY`；`Unknown` → `UNKNOWN ERROR`。

三条附带事实：

1. 该回落**是规格明写的行为**（`doc/app-ui-spec.md:519` 行「其它 → `GetErrorInfo(code).message` 的全大写」），不是漏写 case；但没有任何测试钉住 `default` 分支的 7 条文案（C9 的 `grep` 在 `app/tests`、`sdk/test`、`docs`、`doc` 内对 `RESAMPLE`/`AUDIO DEVICE`/`NO CURRENT TRACK`/`PLAYLIST IS EMPTY`/`UNKNOWN ERROR` 全部 0 命中）。
2. 弹窗通道同样外显内部英文：`buildErrorMessageBoxText`（`app/mainwindow.cpp:1820-1841`）输出 `Message: <FormatError(code, detail)>`（`detail` 是内部术语，如 `"open failed: permission denied"`）+ `Module/Severity/Action` 英文枚举名。即 autoSkip 关闭时用户看到的是「英文 + 内部术语」的两层。
3. 批量扫描汇总档（`trackIndex < 0` 且 `path` 空）显示 `detail.toUpper()`（`:45-47`），该 `detail` 由 `sdk/MusicPlayList.cpp:850-857` 拼成 `"N files cannot be played"`，非内部术语；显式命令失败（`trackIndex < 0` 且 `path` 非空）走 `:40-42` 只给基础文案，**不外显 detail**——这条收窄见 `doc/app-ui-spec.md:531`。

---

## 3. 表 B · 埋点盘点

### 3.1 六个指标、六个调用点

| 指标 | 类型 | 调用点 | 标签实填（traceId / file / index） | 失败路径 |
|---|---|---|---|---|
| `open_file_ms` | timing（ms） | `sdk/MusicPlayList.cpp:1044-1047` | `currentTraceId()` ✓ / `outcome.path` ✓ / 条目 `index` ✓ | **不计**：失败在 `:1033-1041` 提前 `return nullptr`，只有在**成功入列**分支才计时 |
| `track_switch_ms` | timing（ms） | `sdk/MusicPlayList.cpp:1573-1575` | `traceId` ✓ / `fullPath` ✓ / `index` ✓ | **不计**：解码器 `start()` 失败在 `:1556-1559` 提前 `return false` |
| `switch_open_ms` | timing（ms） | `sdk/MusicPlayList.cpp:1633-1634`（IO 执行器线程内） | 取自 `PendingSwitch` 快照（`:1611-1613`）✓ / ✓ / ✓ | 失败 open 也计时（`openMs` 在 `acquire` 返回后立即算） |
| `switch_open_pending_total` | count | `sdk/MusicPlayList.cpp:1668-1669` | ✓ / ✓ / ✓ | 只在**超窗 >50 ms** 时 +1；C11 现场样本 0 条 |
| `datasource_open_handles` | gauge（count） | `:61`（helper `recordHandleGauges`，调用点 `:829`、`:846`、`:1577`） | `currentTraceId()` ✓ / **空** ✗ / **-1** ✗（扫描汇总处） | — |
| `datasource_open_peak` | gauge（count） | `:63`（同上三个调用点） | 同上 | — |

**结论：`RecordCount` / `RecordGauge` 并非零调用者**——`RecordCount` 1 个生产调用点、`RecordGauge` 2 个（经 helper 共 3 个调用者）。指标名 6 个、调用点 6 个（C6 / C7），与「3 处埋点」的票面措辞不符（该措辞对应 2026-11-08 的 `docs/research/observability-facts.md` 快照，此后 §5.1 / §5.2 的 gauge / count 已落地）。

**标签填充率（按调用点）**：`traceId` 6/6 站点都传；`file` 4/6 站点有值（两个 gauge 在扫描汇总边界传空串）；`index` 4/6 站点有值（同上传 `-1`）。
**现场样本（C12，本机 `package/` 日志 38 行）**：`traceId=` 38/38、` index=` 36/38、` file=` 36/38——与调用点口径一致。

`MetricTags` 只在为空时才省略字段（`sdk/Metrics.cpp:32-40`），因此「缺标签」在日志里表现为**字段不存在**而非空值，下游 grep 无法区分「未填」与「旧版本无此字段」。

### 3.2 `metric=` 行的消费者：全仓为零

- 工具链侧 **0 个解析者**（C8：`scripts/`、`.github/`、`cmake/` 内 `.py/.ps1/.sh/.yml` 全部 0 命中；`scripts/audit_invariants.py`、`audit_src_deps.py`、`verify_package.ps1` 均不碰 `metric=`）。
- **CI 里出现不了**，三重原因：① CI 只跑测试二进制（`ctest -R sdk_`，`sdk-windows.yml:170`、`release-windows.yml:181`）与 `coverage` target（`sdk-coverage.yml:92`），**从不运行播放器生产链**；② `Metrics` 经 `LogMessage`（`sdk/Metrics.cpp:41`）走 `LogWrapper`（g3log 写文件，`sdk/log/LogWrapper.h:15`），不落 stdout；③ 唯一针对观测字段的 grep（`sdk-coverage.yml:127`）只匹配测试仪表字段，**不含 `metric=`**（C15）。
- 反证：`metric=` 行确实会被生产出来——本机 `package/SoundBridge_portable/log/soundbridge_20261205_214006_00000.log` 有 38 行（C10 / C11）。也就是说「已记录、无消费者、无 CI 可见性」是**同时成立**的三件事。

### 3.3 关键路径缺口

| 关键路径 | 现状埋点 | 缺口 |
|---|---|---|
| 打开文件（扫描探测 `MusicPlayList::probeMusic`） | `open_file_ms`（`:1044`） | 只有**成功**样本；毫秒精度；无失败计数 |
| 打开文件（**播放期重开** `replacePlaybackTask`，`sdk/MusicPlayList.cpp:1516-1524`） | **无** | 首播 / 暂停后恢复的重开既不记 `open_file_ms`（那只在探测分支）也不记 `switch_open_ms`（那只在 `beginSwitch` 的 IO job 内）——本条路径零计时 |
| 首次解码 / 首帧出音 | 仅测试仪表 `StreamMetrics`：`startToFirstPcmUs`（`AudioStreamDecoder.cpp:1038` 写、`:295` 转出）、`initScanUs`（`:151` 写、`:296` 转出），只经 `StreamingBudget` 的 `MESSAGE` 输出 | 生产链**无指标**；`StreamMetrics` 在 `sdk/` 生产文件里 9 处引用全为取数/转出（C14），从不到日志 |
| 切歌 | `track_switch_ms` + `switch_open_ms` + 两个 gauge | 成功才有 `track_switch_ms`；无切歌失败计数 |
| 设备打开 / 启动 | **零** | `sdk/MusicPlayer.cpp:518`（`open()`）、`:533`（`start()`）无任何计时或计数，只有失败时的错误码 |
| 重采样初始化 | **零** | `AudioStreamDecoder.cpp:184`、`:911` 只 `setError`；无耗时、无成功/失败计数 |
| 错误本身（全部错误路径） | **零** | 除了 `switch_open_pending_total`，没有任何错误计数 / 错误率指标；`Metrics` 与 `ErrorCode` 之间没有交叉 |

---

## 4. 表 C · 双真源候选清单

「现状真源」= 今天真正决定行为的那一份；「静默漂移」= 改哪一边不会让编译或测试变红。

| # | 同一事实的两处（或多处）独立定义 | 现状真源 | 改哪边会静默漂移 |
|---|---|---|---|
| C-1 | `ErrorCode` 枚举：`sdk/ErrorCode.hpp:31-46`（内部）与 `sdk/include/soundbridge/error.h:31-46`（公开）手抄两份；`sdk/error_impl.cpp:8-16` 只用 `static_assert` 钉了 `ErrorModule` / `ErrorSeverity` / `ErrorAction`，**没有钉 `ErrorCode` 数值** | 两份互为镜像，无单一真源 | 只改一边（新增码或改数值）编译通过、测试不红；`error.h` 改了但 `ErrorCode.cpp` 没加 case 时，会静默落到 `default`（`Unknown` 信息：`ReportBug`、`recoverable=false`） |
| C-2 | 「给用户看的原因」：`ErrorCodeInfo.message`（`sdk/ErrorCode.cpp:26-85`）vs `errorReasonText`（`app/playercontroller.cpp:11-29`） | 6 个专属码以 app 层为准；其余 7 个**真源是 sdk 的 `message`**（default 分支直接 `toUpper()`） | 改 `sdk/ErrorCode.cpp` 的 `message` 会静默改 7 个码的 UI 文案（含 3 个今天可达的码），`sdk/test/unit/test_error.cpp` 只通过 `FormatError` 间接钉住 3 条字符串 |
| C-3 | 六条专属文案三处：规格表 `doc/app-ui-spec.md:513-519`、实现 `app/playercontroller.cpp:14-25`、测试表 `app/tests/AppUiTests.cpp:89-96` | 实现 | 新增第 7 条专属 case：测试只遍历表里的 6 条（`AppUiTests.cpp:1526-1538`），仍全绿；规格表不会更新。改文案只改实现 → `e6_six_reason_texts_are_distinct_and_exact` 变红（这一路是红的，属于**已钉**） |
| C-4 | 处置口径：`ErrorAction` 实现（`sdk/ErrorCode.cpp`）+ `docs/adr/0001-error-code-expresses-cause.md` + action 表（`test_error.cpp:147-173`）+ 生产两处判定（`sdk/MusicPlayer.cpp:1070`、`:1286`） | 实现 | ADR 原文已写明「新增错误码时必须同时填 `recoverable` 与 `action`，否则编译期发现不了」。action 表只覆盖 12 个码的 `action` 一列，`module`/`severity`/`message` 三列靠各码独立 case 各自钉 |
| C-5 | trace 生命周期：写 `m_traceId` 的三个点——构造 `sdk/MusicPlayer.cpp:218`、`play`（`:485`）、`beginSegmentSwitch`（`:808`）；另有 `MusicPlayList::setTraceId`（`sdk/MusicPlayList.cpp:495`）与 `beginSwitch` 抄进 `PendingSwitch`（`:1611-1613`）的副本 | 「最后一个 `bumpTraceId` 调用点」隐式决定 | 新增一个 bump 点 = 静默改变所有下游日志与 metric 的 trace 归属；没有任何文档或函数定义「一次 trace 何时开始/结束」（只有 `:1408` 一条 `trace start reason=%s` 日志），也没有测试钉住 trace 生命周期。注意 `state->traceId` 的注释（`:1610`）已声明「等待期 traceId 可能已被后续命令刷新」 |
| C-6 | 指标名 / 单位 / 落点：规格 `doc/observability-contract.md:156-162`、`:186-189`、`doc/streaming-playback-spec.md:297-298` vs 代码 `sdk/MusicPlayList.cpp` | 代码 | 规格里写的行号已漂移：规格记 `sdk/MusicPlayList.cpp:288-290`（`open_file_ms`）与现实 `:1044-1047`、记 `:431`（`track_switch_ms`）与现实 `:1573` 不符；行号是手写的，无命令校验（本轮 C6/C7 才第一次用命令取值）。指标名本身双方一致 |
| C-7 | trace 的日志 join 键：sdk 侧 `traceId=`（`sdk/LogApi.cpp:111`、metric 行 `sdk/Metrics.cpp:33`）vs app 侧 `trace=`（`app/mainwindow.cpp:1860`、规格 `doc/app-ui-spec.md:502`） | 两侧各写各的 | 同一 trace 在「SDK 日志 / metric 行」与「app 日志」里键名不同，跨面 join 必须先知道这条；没有任何测试覆盖 app 侧键名与 sdk 侧键名的一致性（`AppUiTests.cpp:1456` 只钉 app 侧 `trace=trace-e1`） |
| C-8 | 重采样失败的事实：码 `DecodeInitFailed` + detail `"resample init failed"`（`AudioStreamDecoder.cpp:184`、`:911`）vs 枚举里专设的 `ResampleInitFailed` / `ResampleFailed`（`sdk/ErrorCode.hpp:39-40`） | 生产链行为 = `DecodeInitFailed`；枚举里的两个 Resample 码无人使用 | 两处 action 目前都是 `SkipTrack`（`sdk/ErrorCode.cpp:58`、`:63` 与 `:43`），所以「今天等价」；一旦有人把 `ResampleInitFailed` 的 action 改掉，或给生产链换成专用码，行为会静默分叉（`test_error.cpp:169-172` 会红，仅此一处） |

附注（同一族的次级事实）：`0x030002` 是**空洞**——`docs/adr/0001-error-code-expresses-cause.md` 记载 `DecodeFailed` 已被删除，`sdk/ErrorCode.hpp` 里没有该值。任何假定「同前缀连续」的遍历式判据会踩空。

---

## 5. 与票面措辞不符之处（以实测为准）

| 票面 | 实测 | 证据 |
|---|---|---|
| 「15 个 `sdk::ErrorCode`」 | **14 个枚举值**（`Ok` + 13） | C2 / C3 |
| 「3 处埋点；`RecordCount` / `RecordGauge` 是否零调用者」 | **6 个调用点 / 6 个指标名**；`RecordCount` 1 个调用点、`RecordGauge` 2 个（经 helper 3 个调用者），**均非零** | C6 / C7 / §3.1 |
| 「`errorReasonText` 现已知 6 个」 | 一致，6 个 | C5 |
| 「51 处 `status_t` 返回面」 | 按「`status_t` 作为返回类型的函数声明/定义（`sdk/` 非测试）」口径为 **52**；`status_t` 出现行 96 行；公开头 0 处（`status_t` 不出现在 `sdk/include/`，仍是内部类型） | C13 |

---

## 6. 给裁决票的选项表输入（不做结论）

- **错误码面**：可上报 9 个 / 不可上报 4 个；`default` 文案 7 个（3 可达、4 不可达）；E2E 判据 6 个（`DecodeInitFailed`、`PlayerNoCurrent`、`AudioDeviceStartFailed` 零 E2E）。
- **观测面**：6 个指标全部「已记录、零消费者、CI 不可见」；失败路径系统性缺样本（`open_file_ms` / `track_switch_ms` 只记成功）；设备打开、重采样初始化、首帧出音在生产链零埋点。
- **真源面**：8 条双真源候选，其中 C-1（枚举两份、数值无 `static_assert`）、C-2（`message` → UI 的 7 码回落）、C-6（规格行号已漂移）是「改一边不红」的直接证据。
