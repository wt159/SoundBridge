# 事实快照：扫描并行化与句柄峰值上限（ADR 0019 注记② / ADR 0021 决策 1 核对）

> **时点：2026-12-17，基线 `master` = `9621403e6`（`9621403e616e5f09608184f65b1c5396b58a3583`，提交时间 2026-12-17 10:45:25 +0800，工作树干净；跟踪文件 85,115 个：`git ls-tree -r --name-only HEAD | wc -l` → 1 行，值 `85115`）。**
> 取证票：GitHub issue [#601](https://github.com/wt159/SoundBridge/issues/601)（地图 [#596](https://github.com/wt159/SoundBridge/issues/596)）。
> 性质：**只读时点快照**，不改源码 / 测试 / 规格 / CI / 仓库设置，不实现、不裁决。**与源码冲突以源码为准**；所有行号为该时点值，可能漂移，以实测为准。
> 探针与命令输出只落 `.workbuddy/tmp/wayfinder-chart-20261217/b-research/`（未进 tracked 文件）。
> 本快照不跑耗时全量构建；动态证据来自既有测试源码与 `scripts/audit_invariants.py`（含 `--ctest`）。

---

## 0. 速览（结论先行，细节与引用见后文）

- 【事实】扫描只有**一条**专用线程（`ScanExecutor`，队列深度 1，新作业替换未开始旧作业），遍历与逐文件探测都在其上**顺序**执行；没有并行探测池。见 `sdk/ScanExecutor.h:20-27`、`sdk/MusicPlayList.cpp:1068-1101`。
- 【事实】句柄计数在 `FileSource` 的构造 / `acquire()` / `release()` / 析构的 0↔1 边界维护：`openInternal()` 成功时 `g_openHandles++` 并 CAS 更新 `g_peakHandles`，`closeInternal()` 真正关闭时 `--`（`sdk/extractor/FileSource.cpp:130-135`、`:139-155`）。
- 【事实】当前判据的代码落点：扫描正对照 `peakOpenHandleCount() == 1`（`test_scan_thread.cpp:266`、`test_playlist.cpp:806`），扫描线程 + 控制线程并发单条上界 `<= 2`（`test_scan_thread.cpp:291`），切歌窗口 `peak <= 2`（`test_playlist.cpp:836`）。源码中**没有** `kScanProbeConcurrency` 符号；该词只出现在 ADR 0021 反悔条件一处（`docs/adr/0021-scan-thread-model-and-handle-budget.md:100`，1 行）。
- 【事实】`datasource_open_handles` / `datasource_open_peak` 是 L2 gauge「只记录、CI 不可见」，不设阈值；判据直接读 `FileSource` 静态计数（`doc/observability-contract.md:174-181`）。
- 【事实】`doc/app-ui-spec.md` §8.6 的「千曲量级可接受，约数十毫秒」原文指的是**播放列表面板打开时全量填充**（`doc/app-ui-spec.md:817`），同节 2026-11-22 注明确说「面板填充本身仍是 UI 侧全量填充」（`:826`）；它不是 SDK 目录扫描耗时，当前 master 也**没有**「千曲目录扫描总耗时」的生产指标或预算（`doc/streaming-playback-spec.md:159` 只规定 `initScanUs` 只记录、不设阈值）。
- 【事实】本机 `Get-PhysicalDisk` 只有两块 NVMe SSD（KINGSTON OM8PDP3512B-AA1、WDC PC SN530 SDBPNPZ-512G-1114，均 `MediaType=SSD`、`BusType=RAID`），无网络盘 / 机械盘；ADR 0021 决策 1 已登记「并行收益在本机不可证」（`docs/adr/0021-scan-thread-model-and-handle-budget.md:26`）。
- 【事实】硬不变量经 `scripts/audit_invariants.py --ctest` 全部 `[ok]`：判据 115（102/10/3）、锚点 39、命令口 22、ABI 2、`AppUiPorts` 4 字段、ctest 15 目标、工厂注册表 19 / 扫描白名单 18 / 覆盖度矩阵 24 行 × 18 扩展名（输出 44 行；`doc/error-and-instrumentation-spec.md:213`）。

---

## 1. 现行扫描与句柄机制

### 1.1 ADR 原文核对

【事实】**ADR 0019 决策 4**（`docs/adr/0019-datasource-open-close-lease.md:33-35`）：
> 「### 4. 探测租约在 `getAudioSpec()` 之后立即释放」
> 「WorkQueue 串行，扫描期峰值句柄数为 1。不做批量延迟关闭：峰值不可控，且没有收益。」

【事实】**ADR 0019 负向代价**（`:57-62` 节选，`:60`）：
> 「探测期仍要读头，扫描总耗时不变。`doc/app-ui-spec.md` §8.6 的「千曲量级约数十毫秒」是否仍然准确，由判据票（#279）核对，本 ADR 不改该数值。」

【事实】**ADR 0019 反悔条件 ③**（`:68`）：
> 「若引入并行扫描（`addMusicDir` 并发探测），峰值句柄数不再为 1，需要重新给上限并补判据。」

【事实】**ADR 0019 收口注记（2026-11-22）**（`:70`）：
> 「**收口注记（2026-11-22）**：来源地图 [#273] 已关闭，但本 ADR 的两条未决项**不随之闭环**：①切歌 `open()` 在网络盘 / 机械盘上的延迟仍未测；②并行扫描的句柄峰值上限仍未裁决。两者都属新决策（见上两条反悔条件），需各自另开地图，不在本图上继续。」

【事实】**ADR 0021 决策 1**（`docs/adr/0021-scan-thread-model-and-handle-budget.md:22-26`）：
> 「新增 `ScanExecutor`（1 条线程）。目录遍历与逐文件探测都在这条线程上**顺序**执行。调用线程提交一次扫描请求即返回。」
> 「**不引入并行探测池。** 慢盘上扫描总时长不变，这是显式接受的代价：目的地是「不顶住控制面」，串行搬线程已完全满足；并行收益（延迟受限介质上数倍）**在本机不可证**（两块 NVMe，探测亚毫秒级），而代价（序号重排、句柄判据拆分、取消代际）是常驻的。与 [ADR 0020 决策 6] 拒绝预取用的是同一条推理。」

【事实】**ADR 0021 决策 3（顺序与背压）**（`:34-38`）：
> 「扫描线程**串行**产出结果 ⇒ 到达控制队列的顺序 == 扫描顺序 ⇒ `doc/app-ui-spec.md:196`「扫描顺序即列表顺序」保住，**不需要 seq 重排槽**。」
> 「但回投必须**有界**：控制队列中「已回投未插入」的条数上限 `kScanInsertOutstandingMax = 8`，达到上限扫描线程等待（在请求对象上等条件变量）。」

【事实】**ADR 0021 决策 4（不复用 `SwitchOpenExecutor`）四条缺口原文**（`:40-44`）：
> 「四条事实缺口：①它是单线程，复用后探测仍串行却要与切歌抢同一条线程；②`runBounded` 的语义是「等不到就放弃」，与扫描「每条都必须有结果并递减计数」相反；③`shutdown` 会静默丢弃排队 job 且不给完成信号，直接套用会让扫描计数永久不为 0；④队列无界，并发上限需外部另设。」
> 「[ADR 0020] 反悔条件③（「扫描并行化后 IO 执行器是否复用给探测路径」）由此得到答复：**不复用**。」

【事实】**ADR 0021 决策 7（退场与对 ADR 0020 决策 5 的扩展）**（`:62-66`）：
> 「析构时置 `cancelled` → 最多等 `kScanShutdownGraceMs = 200` → 仍未返回则 `detach`。」
> 「**必须显式记录**：ADR 0020 决策 5 的原文写「此条**只**适用于 IO 执行器」。本 ADR 把该让步的适用范围扩展为**两类 IO 线程**（切歌执行器、扫描执行器），理由不变。这是一处对既有措辞的扩展，不是静默改写——ADR 0020 正文不动，由本 ADR 承接。」

【事实】**ADR 0020 对应注记（2026-11-25）**（`docs/adr/0020-switch-open-bounded-wait.md:120`）：
> 「决策 5 的 detach 让步，其适用范围已由 [ADR 0021] 决策 7 **扩展为「两类 IO 线程」（切歌执行器、扫描执行器）**，理由同源（`open` 不可取消 + 线程只碰自有状态）。」

【事实】**ADR 0021 反悔条件全文**（`:98-103`）：
> 「- 真机网盘 / 机械盘上实测「千曲扫描耗时不可接受」且用户可感知 ⇒ 重新评估并行池，并把句柄上限与判据一并重裁（届时 `kScanProbeConcurrency + 1` 成为新上界，既有 `peak == 1` 判据才需要作废重写）。
> - 扫描线程与控制线程并发探测被证明常态化（扫描窗口峰值长期 > 1 且伴随句柄失败）⇒ 需要把两条探测路径合并到单一执行器。
> - 若 `WorkQueue` 改成 FIFO 或引入优先级（推翻本 ADR 背景段的时间戳优先事实），决策 2 的「不需插队机制」需重新论证。
> - 若用户实测反馈「不希望扫描中途能播」（认为半截列表不可信）⇒ 改回「等扫描完起播」，需重开票。」

【事实】**ADR 0021 考虑过的替代方案 (a)**（`:70`）：
> 「**(a) 并行探测池（4 路）。** 否决：收益在本机不可证（NVMe 上探测亚毫秒级），代价是常驻复杂度——序号重排槽、`datasource_open_peak` 判据拆成稳态/扫描两条、取消代际要处理乱序完成。若将来真机慢盘实测证明千曲扫描不可接受，再按反悔条件重开。」

### 1.2 代码现状（线程模型、提交 / 等待 / 关闭、扫描路径）

【事实】**`ScanExecutor` 线程模型**（`sdk/ScanExecutor.h:13-27` 注释、`:28-57` 声明；`sdk/ScanExecutor.cpp:6-32`）：
- 单线程循环取 `Shared::pending`（深度 1）；停止优先于待执行作业（`ScanExecutor.cpp:15-26`）。
- `submit()` 直接替换 `pending` 并 `notify_one`，不阻塞（`ScanExecutor.cpp:39-50`，原句「深度为 1：尚未开始的旧作业被替换。正在执行的那一份不在队列里，由调用方通过请求的 cancelled 位作废（ADR 0021 决策 6）」）。
- 析构固定 `shutdown(std::chrono::milliseconds(200))`（`ScanExecutor.cpp:34-37`）；`shutdown()` 置 `stopping`、清空 `pending`、`wake.notify_all()`，在 `graceMs` 内等 `exited` 后 `join`，超时 `m_thread.detach()`（`:52-81`，原句「超时：线程还卡在 open() / read() 里。ADR 0021 决策 7 明确允许 detach」）。
- 类注释明确「本执行器**不**做有界等待，作业自己负责把结果回投控制队列」（`ScanExecutor.h:20-22`）。

【事实】**`SwitchOpenExecutor` 仍只服务切歌重开**（`sdk/SwitchOpenExecutor.h:14-24`、`.cpp:44-63`、`:65-101`）：
- `runBounded(waitMs, job)` 将 job 入 `std::deque` 并最多等待 `waitMs` 返回 `Completed / TimedOut / Stopped`（`SwitchOpenExecutor.h:27-38`）。
- 析构同样 `200 ms` 后 detach（`SwitchOpenExecutor.cpp:39-42`、`:98-101`）。
- 扫描路径未调用它；`MusicPlayList.cpp` 中唯一 `runBounded` 调用在 `beginSwitch`（`sdk/MusicPlayList.cpp:1621`，`SwitchExecutor::WaitResult` 分支 `:1646`、`:1651`）。

【事实】**`MusicPlayList` 的扫描 / 执行器字段**（`sdk/MusicPlayList.h`）：
- `kScanInsertOutstandingMax = 8`（`:214-216`）；
- `m_openExecutor`（`:466-467`）、`m_scanExecutor`（`:468-469`）、`m_scanMutex` / `m_scanRequest` / `m_scanGeneration`（`:470-477`）；
- 构造初始化 `m_openExecutor(new SwitchOpenExecutor())`、`m_scanExecutor(new ScanExecutor())`（`sdk/MusicPlayList.cpp:316-317`）；析构先 `cancelScan()` 再 `m_scanExecutor->shutdown(200ms)`，再 `cancelPendingSwitch(false)` 与 `m_openExecutor->shutdown(200ms)`，最后 `stopCurrentTask()`（`:325-345`，`m_scanExecutor` 关闭在 `:330-333`）。

【事实】**扫描请求对象 `MusicPlayList::ScanRequest`**（`sdk/MusicPlayList.cpp:217-251`）：
- 成员：`generation`、`rootPath`、`std::atomic<bool> cancelled`、`std::atomic<int> pending`、`mutex` + `condition_variable space`、`std::deque<ScanProbeOutcome> ready`、`bool scanFinished`、`bool summaryReported`、`rejectMutex` + `rejects` / `causes`（`:219-243`）。
- 注释原文：「**ready.size() 就是决策 3 的「已回投未插入」条数**（outstandingInserts）：不再另放一个原子镜像，避免两处真源分叉；读它一律持 mutex。」（`:233-234`）。
- `ScanProbeOutcome` 字段：`path` / `properties` / `ok` / `code` / `detail` / `cause` / `openMs`（`:206-215`）。

【事实】**扫描入口与路径**：
1. 生产入口 `MusicPlayer::Impl::addMusicDir`：`LOG_INFO ...; if (isShuttingDown()) return; m_musicList->scanDirectory(dir);`（`sdk/MusicPlayer.cpp:237-246`）；公开面 `Player::addMusicDirectory` 经 `player_impl.cpp:172` → `MusicPlayer::addMusicDir`（`sdk/MusicPlayer.cpp:1431-1434`）。
2. `MusicPlayList::scanDirectory(rootPath)`（`sdk/MusicPlayList.cpp:365-382`）：调用线程先 `cancelScan()`（`:370`），新建 `ScanRequest`、在 `m_scanMutex` 下 `request->generation = ++m_scanGeneration; m_scanRequest = request;`（`:374-378`），再 `m_scanExecutor->submit([weakSelf, request]() { runScanRequest(weakSelf, request); });`（`:380-381`），提交即返回。
3. `cancelScan()`（`:386-398`）：在 `m_scanMutex` 下 `request.swap(m_scanRequest)`，置 `cancelled=true` 并 `space.notify_all()`；无在途请求为空操作。调用点：析构 `:330`、`scanDirectory` `:370`、`clearPlaylistSync` `:1272`（原句「清空是终态命令：在途扫描一并作废（ADR 0021 决策 6，与 ADR 0020 决策 3 同形）」）。
4. `runScanRequest()`（`:1068-1101`）：`recursiveFileSearch(request->rootPath)`（`:1071`）→ 循环每个路径：文件边界检查 `cancelled`（`:1075-1077`）→ `probeMusicFile(paths[i])`（`:1078`）→ 在 `request->mutex` 下背压等待 `request->space.wait(... ready.size() < kScanInsertOutstandingMax)`（`:1080-1086`）→ `cancelled` 再检查（`:1087-1089`）→ `ready.push_back(std::move(outcome))`、`pending.fetch_add(1)`（`:1090-1091`）→ `postScanResultsReady(weakSelf, request)`（`:1093`）；遍历完置 `scanFinished=true` 并补一次 `postScanResultsReady`（`:1095-1100`）。
5. `postScanResultsReady()`（`:1105-1119`）：`weakSelf.lock()` 失败或 `m_workQueue == nullptr` 即返回；否则 `m_workQueue->asyncRunTask([weakSelf, request]() { ... onScanResultsReady(request); })`。
6. `onScanResultsReady()`（`:1122-1144`，控制线程）：循环从 `request->ready` 队首取 `ScanProbeOutcome`（`:1124-1133`）、`space.notify_one()`（`:1134`）、`pending.fetch_sub(1)`（`:1135`）；再按 `cancelled || !isCurrentScan(request)` 丢弃（不产生回调，`:1136-1140`），否则 `insertProbedTrack(outcome, false, request)`（`:1141`）；最后 `maybeFinishScan(request)`（`:1143`）。
7. `maybeFinishScan()`（`:1147-1169`）：要求 `scanFinished && pending == 0`，再要求未取消且仍是当前请求，`summaryReported` 只发一次，调 `reportScanSummaryFor(request)` 与 `_updateList()`（`:1167-1168`）。
8. `insertProbedTrack()`（`:1023-1059`）：`index = m_musicListProperties.size()`（`:1032`）；失败条目记入 request 的 `rejects` / `causes` 并 `reportError`（`:1033-1041`）；成功条目记 `open_file_ms`（`:1044-1046`）、赋 `uid`、`push_back`、`m_count.store(size)`（`:1047-1050`）、首曲登记与 `putMusicPlayListCurBuf`（`:1051-1056`）。
9. `probeMusicFile()`（`:894-1019`）：本地文件走 `new FileSource(musicPath.c_str())`（`:968`）；`source->initCheck() != OK` 时按 `openStatus()` 生成 detail / cause 并返回 `FileOpenFailed`（`:975-982`）；`createExtractor` 返回空时先 `processProperties.source->release()` 再返回（`:992-1001`）；成功后 `auto openEnd` 计算 `outcome.openMs`（`:1003-1007`），填 `processProperties.extractor` / `signalProperties.spec` / `durationMs`（`:1008-1012`），最后 `processProperties.source->release()`（`:1015`，原句「探测结束即释放构造租约……条目只留数据源对象、extractor 与已解析元数据，常驻句柄数不再随条目数增长。播放前由 PlaybackTask 重开」）。
10. 遍历：`recursiveFileSearch()`（`sdk/extractor/FileSearch.cpp:11-45`）用 `boost::filesystem::recursive_directory_iterator`（`:23-24`），按 `normalizeExtractorExtension(extension)` 查 `extractorMap`（`defaultExtractorMap` 默认参数，`FileSearch.h:8-11`），收集 regular file 路径（`FileSearch.cpp:29-35`），每次 `increment(ec)` 并记录错误（`:37-42`）。

【事实】**`FileSource` 租约与句柄计数**（`sdk/extractor/FileSource.h`、`sdk/extractor/FileSource.cpp`）：
- 声明：`acquire()` / `release()` / `openStatus()`（`FileSource.h:28-33`）；静态 `openHandleCount()` / `peakOpenHandleCount()` / `resetHandleStatsForTest()`（`:35-40`，注释原句「计数在 acquire/release 的 0↔1 边界维护（控制线程）。这里不是测试专用钩子——生产路径的两个 L2 gauge 也从同一对计数取值；只有 reset 是测试专用。」）。
- 构造：可选 `g_probeDelayMs` 睡眠后，加 `m_lock` 调 `openInternal()`，成功才 `m_openRefs.store(1)`（`FileSource.cpp:56-67`）；构造失败保持 0。
- `openInternal()`（`:78-137`）：Windows `_wfopen(wide, L"rb")`（`:97`），POSIX `m_file.open(...)`（`:113`），失败 `mapOpenErrno(errno)` 并 `m_lastOpenStatus.store(status)`（`:99-102`、`:115-119`）；成功后 `g_openHandles.fetch_add(1)` 并用 CAS 提升 `g_peakHandles`（`:130-135`）。
- `closeInternal()`（`:139-155`）：真正关闭 `fclose` / `m_file.close()` 时才 `g_openHandles.fetch_sub(1)`（`:143-146`、`:149-152`）。
- `acquire()`（`:185-206`）：先读 `g_openDelayMs` 并睡眠（拿锁之前，`:189-192`），再加 `m_lock`；`m_openRefs == 0` 时 `openInternal()`，失败直接返回错误（不增计数），成功 `m_openRefs.store(1)`；否则 `fetch_add(1)` 返回 OK（`:195-205`）。
- `release()`（`:208-222`）：加 `m_lock`；`current <= 0` 直接返回（防御不配对）；`current == 1` 时 `closeInternal()` 并 `m_openRefs.store(0)`；否则 `fetch_sub(1)`。
- `openHandleCount()` / `peakOpenHandleCount()` 直接 `load()` 两个原子（`:224-232`）；`resetHandleStatsForTest()` 把峰值设为**当前值**而非清零（`:234-238`，原句「采样当前值而不是清零：别的测试可能仍持有句柄，峰值必须以现状为基线」）。
- 析构：加锁，`m_openRefs > 0 || isOpen()` 时 `closeInternal()`，并 `m_openRefs.store(0)`（`:69-76`）。
- `mapOpenErrno()`：`EMFILE / ENFILE / ENOMEM → NO_MEMORY`，`EACCES / EPERM → PERMISSION_DENIED`，`ENOENT / ENOTDIR → NO_INIT`，其余 `UNKNOWN_ERROR`（`:157-183`）。

【事实】**控制队列仍为时间戳优先队列**：`WorkQueue::CompareTasks` 按 `runTimePointUs` 比较（`sdk/cosmos/WorkQueue.hpp:39-46`）；扫描结果只投递「取出并插入」的小任务（`onScanResultsReady`），不再把逐文件探测投进 `WorkQueue`。

### 1.3 句柄预算判据与源码 / 测试对应

- 【事实】**ADR 0021 扫描期峰值口径原文**（决策 1 `:24-26`、决策 3 `:36`；另见 `doc/observability-contract.md:181`）：
  > 「扫描探测改由专用扫描线程串行执行（不进控制队列），无并发单条添加时峰值为 1；扫描线程与控制线程各处理一条时上界为 **2**（扫描线程 1 + 控制线程 1），对应判据 `CHECK(FileSource::peakOpenHandleCount() <= 2)`。」（`doc/observability-contract.md:181`）
- 【事实】**`doc/observability-contract.md` §5.1 的 2026-11-25 注记**（`:181` 全文见上）：保留「`1000` 条入列后 `datasource_open_peak == 1`」原文与判定（该用例不启扫描线程，是串行探测正对照），追加扫描窗口上界；取数点不新增，`Metrics` 仍是 L2「只记录、CI 不可见」，§8.3 O2 裁决不变。
- 【事实】**`doc/streaming-playback-spec.md` §4.5 的 2026-11-25 注记**（`:149`）：
  > 「本节上文「WorkQueue 串行，因此**扫描期峰值句柄数 = 1**」的**理由已失效**——逐文件探测不再进入控制用 `WorkQueue`，改由一条专用扫描线程串行执行。数值在「扫描期无并发单条添加」情形下**仍为 1**……当扫描线程与控制线程各处理一条（扫描期用户单条 `addMusic` / `addTrack`）时，扫描窗口峰值上界为 **2**（扫描线程 1 + 控制线程 1）。」
  §4.5 更早的「探测后关闭」原文（`:132`）为「`getAudioSpec()` 之后立即 `release()` 探测租约。WorkQueue 串行，因此**扫描期峰值句柄数 = 1**」；构造租约（`:133`）。
- 【事实】**测试对应**：
  - `test_scan_thread.cpp:240-268`「`scan inserts every file in traversal order and releases every handle`」：`resetHandleStatsForTest()`（`:249`）→ `playlist->scanDirectory(temp.dir())` → `CHECK(peakOpenHandleCount() == 1)`（`:266`）、`CHECK(openHandleCount() == 0)`（`:267`）；同时断言顺序与 `publishCount == 1`（`:254-265`）。
  - `test_scan_thread.cpp:272-293`「`a concurrent single add keeps the scan window at no more than two handles`」：`ScopedProbeDelay delay(25)`（`:283`），`scanDirectory` 期间 `addTrack(singlePath)`（`:286-288`），`CHECK(peakOpenHandleCount() <= 2)`（`:291`）、`CHECK(openHandleCount() == 0)`（`:292`）。
  - `test_playlist.cpp:791-809`「`probing a thousand tracks keeps the handle budget at one`」：循环 `addMusic(path)` 1000 次（`:801-803`，**不启扫描线程**），`CHECK(peakOpenHandleCount() == 1)`（`:806`）、`CHECK(openHandleCount() == 0)`（`:807`）；对应 `doc/observability-contract.md:180-181` 的「`1000` 条入列后 `datasource_open_peak == 1`」正对照。
  - `test_playlist.cpp:812-859`「`switching keeps at most two handles and replay never closes the live one`」：50 轮切歌后 `CHECK(peakOpenHandleCount() <= 2)`（`:836`）、`CHECK(openHandleCount() <= 2)`（`:837`），重播同曲后 `openHandleCount() == 1`（`:849`），stop 后 `== 0`（`:858`）。
  - `test_scan_thread.cpp:320`：取消后等待 `FileSource::openHandleCount() == 0`（5 s 内）。
  - 计数复算：`git grep -n 'peakOpenHandleCount\|openHandleCount\|resetHandleStatsForTest' -- sdk/test app/tests` → **18 行**（test_playlist 11 行 + test_scan_thread 7 行；无 app/tests 命中）。

---

## 2. 句柄预算与失败面上限

### 2.1 平台上限与 ADR 0019 方案 (e) 否决理由

【事实】**Windows / MinGW msvcrt 并发流上限 512、`_setmaxstdio` 返回 -1** 的仓内记录来源是 ADR 0019 背景（`docs/adr/0019-datasource-open-close-lease.md:11`）：
> 「Windows / MinGW 的 msvcrt 并发流上限是 512，且 `_setmaxstdio` 在该运行时返回 `-1`。实测同一文件入列 500 条后，第 509 条起 `FileSource initCheck failed`，`getMusicCount()` 停在 508（[#270]）。Linux 侧上限是 `ulimit -n`（通常 1024），同一形态只是阈值不同。」

【事实】**方案 (e) 否决理由原文**（`docs/adr/0019-datasource-open-close-lease.md:47`）：
> 「**(e) 调高 CRT 并发流上限。** 否决：`_setmaxstdio` 在本项目使用的 MinGW msvcrt 上返回 `-1`（实测），不可用；且即便可用，Linux 侧仍受 `ulimit -n` 约束，只是把阈值推远。」
另见方案 (b) 全局句柄池否决（`:41`）：「跨平台阈值问题仍在（512 / 1024 只是数字不同）」。

【推断】上述 512 / `_setmaxstdio` / `ulimit -n` 是 ADR 记录的实测与平台事实，本次快照**未**重新编译运行 `_setmaxstdio` 探针（只读核对，未改代码）；当前 `FileSource` 已改为探测后关闭，`#270` 的「第 509 条起失败」在探测路径上不再由常驻句柄数触发（`doc/app-ui-spec.md:826` 的 #273 注记同此表述）。

### 2.2 打开失败的错误路径与预算耗尽时的可观测行为

【事实】预算耗尽（`EMFILE` / `ENFILE`）路径：
1. `FileSource::openInternal()` 的 `_wfopen` / `open` 失败 → `mapOpenErrno(errno)` 返回 `NO_MEMORY`（`FileSource.cpp:157-167`，`EMFILE`/`ENFILE` 映射到 `NO_MEMORY`）→ 记录 `m_lastOpenStatus` 与错误日志（`:99-102` / `:115-119`）。
2. `probeMusicFile()` 中 `source->initCheck() != OK` → `openFailureDetailForStatus(NO_MEMORY)` 返回文本 `"open failed: too many open files"`（`MusicPlayList.cpp:43-55` 的 `case NO_MEMORY`，调用 `:975-982`）；`outcome.code = ErrorCode::FileOpenFailed`、`detail` 与 `cause` 同为该文案。
3. `insertProbedTrack()` 对失败条目：`recordScanRejection(request, outcome.code)`、`recordScanRejectCause(request, outcome.cause.c_str())`、`reportError(...)`（`:1033-1041`）；`userInitiated=true` 时不记扫描拒绝（`addTrack` 失败契约另走）。
4. 扫描汇总 `reportScanSummaryFor()`：`recordHandleGauges(...)`（`:846`）；按 `ErrorCode` 聚合发 `onMusicPlayListError(code, detail, -1, "")`（`:850-861`），追加成因日志 `scan summary causes <cause>=<n> ...`（`:863-874`）；错误码仍为既有 `FileOpenFailed`，不新增 `ErrorCode`（`doc/observability-contract.md:178` 原文：「失败成因分级只落在文本面，不落在错误码面……对外错误码仍是既有的 `FileOpenFailed`，**不新增 `ErrorCode`**」）。
5. 打开成功路径的 `_wfopen` / size seek 等阻塞点在 `FileSource.cpp:97`、`:105-108`、`:300-303`（`readAt`）。

### 2.3 gauge 记录点与 L2 口径

【事实】**代码记录点**（`sdk/MusicPlayList.cpp:57-65`）：
```cpp
// 句柄预算的两个 L2 gauge（observability-contract.md §5.1）：只在扫描汇总 / 切歌完成
// 两个边界记录，避免千曲扫描产生 O(n) 条仪表日志。
inline void recordHandleGauges(const MetricTags &tags)
{
    Metrics::RecordGauge("datasource_open_handles",
                         static_cast<double>(FileSource::openHandleCount()), tags, "count");
    Metrics::RecordGauge("datasource_open_peak",
                         static_cast<double>(FileSource::peakOpenHandleCount()), tags, "count");
}
```
调用点（3 处）：
- `reportScanSummary()` 无当前请求分支：`recordHandleGauges(MetricTags(currentTraceId(), std::string(), -1));`（`:825-831`，`:829`）；
- `reportScanSummaryFor()`：`recordHandleGauges(MetricTags(currentTraceId(), std::string(), -1));`（`:835-846`，`:846`，注释「挂在这个边界上，千曲扫描不会产生 O(n) 条仪表日志」）；
- `installSwitchTask()` 切歌完成边界：`recordHandleGauges(MetricTags { traceId, musicProperties->fileProperties.fullPath, static_cast<int>(musicProperties->index) });`（`:1532` 起函数内，`:1577-1578`，注释「切歌完成边界的句柄预算快照（observability-contract.md §5.1，L2 只记录）」）。
复算：`git grep -n 'datasource_open_handles\|datasource_open_peak' -- sdk` → **2 行**（均 `MusicPlayList.cpp:61` / `:63`）。

【事实】**L2「只记录、CI 不可见」口径**：
- `doc/observability-contract.md:174-175` 表两行：「只记录 | **不可见**（L2）」；
- `:180`：「判据可断言的部分：`1000` 条入列后 `datasource_open_peak == 1`、切歌窗口内 `datasource_open_handles <= 2`。成因文案只能人工看日志，**不作为门禁**。」
- `:161-163`：`initScanUs`（µs）与 `open_file_ms`（ms）不是同一量的两次测量，禁止跨源相减 / 比较 / 换算；`initScanUs` 属「已可见但不定标」，`open_file_ms` / `track_switch_ms` 属「代码已记录但 CI 不可见」；「让后者在 CI 可见是图外 O2，且**不得为可见性去跑播放器生产链、不得新增耗时 gate**」。
- `:271` / `:284`：O2「让 `open_file_ms` / `track_switch_ms` 在 CI 可见」已由 `#106` 裁「**已裁决不实现**」，理由「#104 永久不设阈值后可见性无消费方」；`#104` 的「维持只记录、不设任何数值阈值」见 `:325` 与 `:277`。
- `:181` 末句：「`Metrics` 仍是 L2「只记录、CI 不可见」，§8.3 的 O2 裁决不变。」

### 2.4 测试缝 `setProbeDelayForTest` 与其它延迟注入

【事实】**声明与实现**：
- `FileSource::setProbeDelayForTest(uint32_t ms)` 声明 `sdk/extractor/FileSource.h:53-56`（注释原句：「仅供测试（地图 #313 → #322）：把**探测**放慢，用来制造确定性的「扫描中」窗口。落点是构造期的首次打开（探测专属：播放任务复用既有对象、只走 acquire()），与 setOpenDelayForTest 同一纪律：默认 0、只在测试设、测完必须归零。」）；实现 `sdk/extractor/FileSource.cpp:26`（`std::atomic<uint32_t> g_probeDelayMs(0);`）与 `:250-253`（`g_probeDelayMs.store(ms, std::memory_order_release)`）；消费点 `FileSource.cpp:59-62`（构造函数体开头，`load(acquire)` 后 `sleep_for`，位于加锁与 `openInternal()` 之前）。
- `setOpenDelayForTest(uint32_t ms)`：声明 `FileSource.h:48-51`，实现 `FileSource.cpp:21`、`:245-248`；消费点 `acquire()` 入口、拿锁之前（`:187-192`）。
- `setReadDelayForTest(uint32_t ms)`：声明 `FileSource.h:42-46`，实现 `FileSource.cpp:17`、`:240-243`；消费点 `readAt()` 持锁后、仅 `size >= 4096` 时睡眠（`:290-295`）。
复算：`grep -n "setProbeDelayForTest" sdk/extractor/FileSource.h sdk/extractor/FileSource.cpp sdk/test/unit/test_scan_thread.cpp` → **5 行**（`:56`、`:250`、test `:4`/`:64`/`:65`）。

【事实】**生效范围与复位纪律**：
- 三个注入均为进程级静态原子，默认 0；消费点先 `if (delayMs > 0)` 再睡眠（零默认开销）。
- `setProbeDelayForTest` 落在 **`FileSource` 构造**，不是某个调用点专属：任何经由 `probeMusicFile` 的探测（目录扫描、`addMusic`、`addTrack`）都会经过 `new FileSource(...)`（`MusicPlayList.cpp:968`），因此都会生效；播放期重开走已有对象的 `acquire()`，不受它影响（`FileSource.h:53-55` 注释）。
- 测试 RAII 复位：`test_scan_thread.cpp:63-66` 的 `ScopedProbeDelay`（构造设值、析构 `setProbeDelayForTest(0)`）；`test_switch_pending.cpp:27-32` 的 `ScopedOpenDelay`（析构 `setOpenDelayForTest(0)`）；`test_player_integration.cpp:122-123` 的 `ScopedReadDelay`（析构 `setReadDelayForTest(0)`）。`app/tests` 无使用（`Grep` 0 命中）。
- `setProbeDelayForTest` 仅 `test_scan_thread.cpp` 使用：`ScopedProbeDelay delay(25)`（`:283`）、`delay(20)`（`:309`、`:406`）、`delay(30)`（`:341`）、`delay(60)`（`:374`、`:434`）。`setOpenDelayForTest` 仅 `test_switch_pending.cpp` 使用（`ScopedOpenDelay delay(300)` 8 处 + `delay(400)` 1 处，共 9 处，文件共 9 个 `TEST_CASE`；`grep -n "ScopedOpenDelay delay" sdk/test/unit/test_switch_pending.cpp` 9 行）；`test_switch_pending.cpp:451` 的 `addMusicDir` 在 `MusicPlayer Pending Switch` 组。
- `setReadDelayForTest` 仅 `test_player_integration.cpp` 使用（`ScopedReadDelay`，`grep` 命中 `:122-123` 及用例内使用）。

【事实】**这些测试缝能证明什么 / 不能证明什么**：
- 【事实】能证明：在确定性「探测中」窗口内（注入 ms 级 sleep），取消位在文件边界被检查、第二次扫描「后者胜」并丢弃迟到结果、背压与代际守卫不串台、`clearPlaylist` 后不再插入且句柄归零、扫描期 `play()` 可作用于已入列条目而后续插入不打断（`test_scan_thread.cpp:240-469` 共 **7 个 TEST_CASE**；复算：`grep -c TEST_CASE sdk/test/unit/test_scan_thread.cpp` → 7，1 行输出）。
- 【事实】不能证明：真实慢介质（SMB/NFS、机械盘）上的扫描总耗时或用户可感知延迟；注入延迟只加在 `FileSource` 构造的固定 sleep，不模拟目录遍历耗时、系统调用不可取消阻塞、网络重试、缓存冷热差异。ADR 0021 决策 1 明确「本机不可证」（`:26`）；测试文件头亦写「每条判据对应 ADR 的一条决策，且都能在无真实慢盘的环境里确定性复现：用 FileSource::setProbeDelayForTest 造「扫描中」窗口」（`test_scan_thread.cpp:1-5`）。
- 【事实】`setProbeDelayForTest` 在测试中同时拖慢同一时刻的 `addTrack` 探测（第二用例 `delay(25)`），并不区分「扫描线程探测」与「控制线程单条添加」；这与该用例验证「两条路径各持一个句柄」的意图一致（`test_scan_thread.cpp:270-293`）。

---

## 3. 扫描耗时的既有口径与真机取证清单

### 3.1 `doc/app-ui-spec.md` §8.6 原文与出处

【事实】`doc/app-ui-spec.md` §8.6（`### 8.6 播放列表面板`）中该句原文在 `:817`：
> 「- **规模**：打开时全量填充（千曲量级可接受，约数十毫秒）；`setUniformItemSizes(true)`。」

【事实】同节 2026-11-22 注记（地图 #273，`:826`）：
> 「本节「规模：千曲量级可接受，约数十毫秒」的**前置限制已解除**——入列的探测租约在 `getAudioSpec()` 之后即释放（[`streaming-playback-spec.md`](streaming-playback-spec.md) §4.5），列表条目不再每曲常驻一个打开的文件句柄，因此 [#270] 取证的「第 509 条起 `fopen` 失败」不再成立。面板填充本身仍是 UI 侧全量填充，既有数值与措辞一字不动；本注记只登记「千曲可入列」这一前提已由 SDK 侧满足。」

【事实】与扫描顺序相关原文在 §3.5（`:354`）：「扫描顺序即列表顺序；本文不承诺排序规则（归 SDK）。」ADR 0021 决策 3 引用的「`doc/app-ui-spec.md:196`」在时点 master 已漂移到 `:354`。

【事实】`doc/streaming-playback-spec.md` §4.5（`:108-151`）是数据源开合与持有契约，**不含**扫描时间预算；其 §5 判据表（`:153-166`）在首播延迟行（`:159`）只写「init 只读扫描耗时单独记「启动开销」，不进判据、不设阈值」；`:297` 启动开销行写「提取器 init 期只读扫描耗时；测试仪表 `StreamMetrics::initScanUs`（微秒），生产链另有 `open_file_ms`（毫秒，`Metrics::RecordTiming`）。随素材大小增长，不进首播判据」。

【事实】`initScanUs` 仪表范围：
- 定义 `sdk/audio/decode/StreamMetrics.h:27-32`（`uint64_t initScanUs = 0;`，注释「提取器 init 只读扫描耗时（微秒）……只记录启动开销，不进首播判据、不设阈值」）；
- 取值与转出：`sdk/audio/decode/AudioStreamDecoder.cpp:151`（`m_initScanUs.store(m_extractor->initScanMicros());`）、`:296`（`out.initScanUs = m_initScanUs.load();`）；提取器侧由 `ExtractorHelper::setInitScanMicros` / `initScanMicros`（`sdk/extractor/ExtractorHelper.hpp:193-194`）在工厂构造后回填（`:189-192` 注释「由 ExtractorFactory 在构造后回填（构造就是 init），解码器在 start() 时抄进 StreamMetrics」）；
- 测试断言：`sdk/test/unit/test_streaming_budget.cpp:294`（`CHECK_MESSAGE(observation.metrics.initScanUs > 0, "init 只读扫描耗时没有记上")`）、`:986-987`（`CHECK(first.metrics.initScanUs > 0); CHECK(second.metrics.initScanUs > 0);`）——只断言 > 0，无上界。
- 它不是目录递归扫描（`recursiveFileSearch`）或 `scanDirectory` 总耗时：`initScanUs` 是单次播放/单曲提取器初始化的测量点（`AudioStreamDecoder::start` 时抄入），与 `doc/observability-contract.md:161` 的跨源禁令一致。

【推断】ADR 0019 `:60` 所说「§8.6 的『千曲量级约数十毫秒』是否仍然准确，由判据票（#279）核对」与当前 §8.6 原文存在**对象错位**：§8.6 `:817` 的数值限定在「面板打开时全量填充」，不是 SDK 目录扫描耗时；`#279` 之后 master 未给目录扫描总耗时设任何数值或预算（`grep` `doc/streaming-playback-spec.md` 与 `doc/observability-contract.md` 均无「千曲扫描耗时」限值）。因此把 §8.6 的数十毫秒当作扫描耗时口径不成立（以源码/规格原文为准）。

### 3.2 真机慢盘千曲扫描取证清单（供后续 HITL 任务票；以下为【建议】，不含虚构数值）

【事实】当前本机边界：`Get-PhysicalDisk` 输出仅两块 NVMe SSD，无 SMB/NFS 网络盘、无机械盘；ADR 0021 决策 1（`:26`）与替代方案 (a)（`:70`）明确本机不可证并行收益；ADR 0021 反悔条件 1（`:100`）要求「真机网盘 / 机械盘上实测「千曲扫描耗时不可接受」且用户可感知」。`doc/observability-contract.md:196` 对切歌也登记了「真机慢盘判据（人工 / 待验证，验证环境 = 真机网盘或机械盘）……不作为门禁」。

【建议】取证环境字段（每次取证记录为一行 JSON/Markdown 表）：
- 介质 / 协议：本地 NVMe（对照基线）/ SATA SSD / HDD 机械盘；SMB（版本 2/3）、NFS（硬/软挂载与 `timeo`/`retrans`）、本地文件系统（NTFS / ext4 等）；协议与挂载参数原文。
- OS / 架构 / 构建：Windows 版本（`winver`）或 Linux 内核（`uname -a`）、构建配置（Debug/Release）、`sdk` commit sha（记录 `git rev-parse HEAD`）。
- 缓存与冷热：重启后首次（冷缓存、HDD 停转冷启动）、同进程第二次（热缓存）；若网络盘，记录服务器端冷热；每次样本标注冷/热。
- 曲目集：目录树深度 / 子目录数、曲目数量（千曲量级，如 1000 首）、格式与容器分布（对照 `defaultExtractorMap` 18 个扩展名，见 `doc/error-and-instrumentation-spec.md:213` / `sdk/extractor/ExtractorHelper.hpp:33-60`）、单曲文件大小分布（min/median/max）、是否存在坏文件 / 不可读文件（若有，记录数量与路径）。
- 扫描入口：`addMusicDirectory`（公开面）/ `addMusicDir`（`MusicPlayer::Impl`）/ `scanDirectory`（`MusicPlayList`）/ app UI 的曲库根扫描或拖入目录（记录 `doc/app-ui-spec.md:1006-1029` 的路径：`clearPlaylist` → 等空帧 → `addMusicDirectory`）；记录是否同时有单条 `addTrack` 或播放中操作。
- 记录前置观测面：进程级句柄当前/峰值（`FileSource::openHandleCount()` / `peakOpenHandleCount()` 或日志 gauge `datasource_open_handles` / `datasource_open_peak`，L2 只在扫描汇总与切歌完成边界打点，见 `MusicPlayList.cpp:1577-1578` 与 §2.3）、每首成功入列的 `open_file_ms`（`MusicPlayList.cpp:1044-1046`，标签 `traceId`/路径/index）、`initScanUs`（单位 µs，**禁止与 ms 指标相减 / 换算**，`doc/observability-contract.md:161`）。

【建议】操作步骤与测量口径：
1. 准备固定目录（1000 首量级，记录上述曲目集字段），在测量前用同一环境做 1 次预热或明确记录冷态状态。
2. 计时起点的精确位置：调用 `addMusicDirectory` / 触发 app 扫描命令前一刻（`steady_clock` 或日志时间戳）；记录 UI 侧首次可交互时间（若为 app：窗口首帧、列表首次出现行、对话框返回后到列表出现首行）。
3. 「从提交扫描到首曲入列完成」：轮询 `Player::trackCount()` / `MusicPlayList::getMusicCount()` 至 ≥1（测试中用 `waitFor` 轮询，如 `test_scan_thread.cpp:68-77`、`:169-179`）；或监听 `onPlaylistChanged` 某帧的 `size` 从 0 变为 >0 的时刻（注意扫描增量插入会发多帧，`doc/app-ui-spec.md:1009` / `:1029`；`PlayerCallbacks` 无扫描完成/成功汇总信号，`:1029` 原文）。
4. 「从提交扫描到全部入列完成」：轮询 `getMusicCount() == 文件总数`（或列表条数稳定且达到预期数）的时刻；同时记录扫描汇总日志（`reportScanSummaryFor()` 在 `pending == 0 && scanFinished` 后发出，`MusicPlayList.cpp:1147-1168`），或 app 侧列表帧达到最终条数的时刻。注意取消 / 第二次扫描会「后者胜」且不产汇总（`MusicPlayList.cpp:1136-1140`、`:1157-1159`；`doc/app-ui-spec.md:1029`），取证期间不要触发第二次 `addMusicDirectory`。
5. 用户可感知性记录：控制面响应（扫描期间按 `stop` / `pause` / `seek` / 切换列表项的响应时间，参照 ADR 0020 的 100 ms 控制预算与 50 ms 等待窗，`MusicPlayList.h:211-213`；ADR 0020 决策 1 `:27-32`）；UI 是否显示「扫描中」状态（规格明确「不新增『扫描中』状态、不做进度指示」，`doc/app-ui-spec.md:1009`）；播放中扫描是否欠流（可用 `silenceFills` 等既有仪表，`doc/streaming-playback-spec.md:159-160`，仅记录不定标）；首帧是否被阻塞（ADR 0021 背景 `:9-14`）。
6. 采样次数与复算：按「介质 × 缓存状态」分组，每组记录逐次原始值（建议至少多次重复，冷态重启后与热态分别采集；不预设通过阈值，沿用 `#104`「不设数值阈值」与 `#106` O2 不实现可见性的口径，`doc/observability-contract.md:277`、`:284`）；复算给出每次的 `T_first`、`T_all`、每首 `open_file_ms` 的 min/median/max 与总和、失败数 / 拒绝汇总、峰值句柄与结束时句柄。**禁止**把注入延迟（`setProbeDelayForTest`）当作真机数据；**禁止**用 `initScanUs`（µs）与 `open_file_ms`（ms）跨源相减或换算（`:161`）。若后续要接入自动化，须另开票；本次只列取证口径，不实现、不裁决是否引入并行池。
7. 复算命令示例（取证时保存原始 log 后在临时目录执行，不进 tracked 文件）：
   - `grep -E "metric=open_file_ms" scan.log | sed -n 's/.*value=\([0-9.]*\).*/\1/p' | sort -n | awk '{a[NR]=$1} END{print "n="NR, "min="a[1], "median="a[int((NR+1)/2)], "max="a[NR]}'`（字段顺序以 `doc/error-and-instrumentation-spec.md:213` 相邻的 `LogMetric` 顺序为准；实际日志字段以生产 `Metrics.cpp` 输出为准，本文未跑生产链）；
   - 峰值 / 当前句柄以取证时的 `datasource_open_peak` / `datasource_open_handles` 日志行或测试侧静态计数为准（L2、CI 不可见）。

---

## 4. 若将来引入并行探测池的影响面（只列事实，不代裁）

### 4.1 `kScanProbeConcurrency` 是否存在

【事实】仓库内唯一出现是 ADR 0021 反悔条件 1（`docs/adr/0021-scan-thread-model-and-handle-budget.md:100`）：
> 「（届时 `kScanProbeConcurrency + 1` 成为新上界，既有 `peak == 1` 判据才需要作废重写）」

复算：`git grep -n "kScanProbeConcurrency"` → **1 行**（仅 `docs/adr/0021-scan-thread-model-and-handle-budget.md:100`）。代码（`sdk/`、`app/`、`sdk/include/`）中无声明、无定义、无使用；它是反悔条件里的**假想量**，不是既有常量。
类似地，`kScanShutdownGraceMs` 也只出现在 ADR 0021:64，代码用字面量 `std::chrono::milliseconds(200)`（`MusicPlayList.cpp:332`、`ScanExecutor.cpp:36`）；`outstandingInserts` 只出现在 ADR 0021:54 与代码注释 `sdk/MusicPlayList.cpp:233`（成员真源是 `ready.size()`，无单独原子字段）。

### 4.2 并行池会触及的文件（事实性盘点，不含取舍）

- `sdk/ScanExecutor.h` / `sdk/ScanExecutor.cpp`：当前单线程、深度 1、`submit` 替换 pending、`shutdown` 200 ms 后 detach（`ScanExecutor.h:28-57`、`.cpp:6-81`）。并行池需要改变线程数 / 作业队列 / 完成汇合与退场；ADR 0021 决策 1 明确「不引入并行探测池」（`:24-26`）。
- `sdk/MusicPlayList.h` / `sdk/MusicPlayList.cpp`：
  - `ScanRequest` 当前只有单消费队列 `ready`（`std::deque<ScanProbeOutcome>`）+ `pending` + `space` 背压（`MusicPlayList.cpp:219-251`）；`runScanRequest` 串行循环（`:1068-1101`）；`onScanResultsReady` 按 `ready.front()` 到达序插入（`:1122-1144`）；`insertProbedTrack` 在插入时按 `m_musicListProperties.size()` 赋 `index`（`:1032`）。
  - ADR 0021 决策 3 原文：「扫描线程**串行**产出结果 ⇒ 到达控制队列的顺序 == 扫描顺序 ⇒ `doc/app-ui-spec.md:196`「扫描顺序即列表顺序」保住，**不需要 seq 重排槽**。」（`:34-36`）
  - 背压上限 `kScanInsertOutstandingMax = 8`（`MusicPlayList.h:214-216`、`MusicPlayList.cpp:1083-1086`）；并行后若乱序完成，`ready` 单一 FIFO 只能表示**到达序**，不是扫描顺序（此句为【推断】自源码结构）。
  - 取消与代际：`ScanRequest::cancelled`（原子）、`generation` 与 `m_scanGeneration`、`isCurrentScan`（`MusicPlayList.cpp:219-251`、`:365-410`）；`cancelScan()` 仅置 `cancelled` 并 `space.notify_all()`（`:386-398`）；扫描线程在文件边界检查（`:1075-1077`、`:1087-1089`），控制线程在 `onScanResultsReady` 再做「取消 + 代际」双守卫（`:1138-1140`）；被取消请求零回调、不产汇总（`:1157-1159`、`:1164-1167`）。
  - 第二次 `scanDirectory` = `cancelScan()` + 新请求，后者胜（`:365-382`；测试 `test_scan_thread.cpp:325-361`）。
- `sdk/extractor/FileSource.h` / `sdk/extractor/FileSource.cpp`：句柄计数为进程级原子 `g_openHandles` / `g_peakHandles`（`.cpp:30-31`、`:130-135`、`:139-155`），`peakOpenHandleCount()` 无按线程 / 阶段的区分；`resetHandleStatsForTest()` 以当前值为基线（`:234-238`）。ADR 0021 替代方案 (a) 记录并行池代价含「`datasource_open_peak` 判据拆成稳态/扫描两条」（`docs/adr/0021-...:70`）。
- 测试判据：
  - `sdk/test/unit/test_scan_thread.cpp:266`（扫描窗口 `peak == 1`）、`:291`（并发单条 `peak <= 2`）；
  - `sdk/test/unit/test_playlist.cpp:806`（1000 条 `addMusic` 正对照 `peak == 1`，不启扫描线程）、`:836`（切歌窗口 `peak <= 2`）；
  - `sdk/test/unit/test_scan_thread.cpp:240-469` 其余顺序 / 取消 / 背压 / 迟到结果用例（7 个 `TEST_CASE`）。
- 规格 / 文档：`doc/observability-contract.md:181`（2026-11-25 判据追加）、`doc/streaming-playback-spec.md:149`（§4.5 扫描线程化注记）、`docs/adr/0019-datasource-open-close-lease.md:68`（反悔条件 ③）、`docs/adr/0021-scan-thread-model-and-handle-budget.md:70`、`:100`（替代方案与反悔条件）。
- 生产指标：`Metrics.cpp` 只有 `datasource_open_handles` / `datasource_open_peak` 两个 L2 gauge（`MusicPlayList.cpp:57-65`、`:829`、`:846`、`:1577-1578`），无扫描并发度 / 扫描耗时指标；`open_file_ms` 是每首成功条目在插入时记录（`:1044-1046`）。

### 4.3 复用 `SwitchOpenExecutor` 被否决的四条缺口（原文）

【事实】`docs/adr/0021-scan-thread-model-and-handle-budget.md:42` 原文见 §1.1；摘要逐条对应代码现状：
1. 「它是单线程，复用后探测仍串行却要与切歌抢同一条线程」——`SwitchOpenExecutor` 只有一个 `m_thread`（`SwitchOpenExecutor.cpp:5-37`），切歌 `beginSwitch` 使用 `runBounded`（`MusicPlayList.cpp:1621`）。
2. 「`runBounded` 的语义是「等不到就放弃」，与扫描「每条都必须有结果并递减计数」相反」——`runBounded` 超时返回 `TimedOut`（`SwitchOpenExecutor.cpp:58-62`）；扫描以 `ScanRequest::pending` 计数并在 `maybeFinishScan` 等 `pending == 0`（`MusicPlayList.cpp:1154`）。
3. 「`shutdown` 会静默丢弃排队 job 且不给完成信号，直接套用会让扫描计数永久不为 0」——`SwitchOpenExecutor.shutdown` 会把未执行 job 标记 `finished = true` 唤醒等待方但 job 不执行（`SwitchOpenExecutor.cpp:78-84`）；`ScanExecutor` 则没有排队 job 完成信号，靠 `cancelled` 位与 `pending` 计数（`MusicPlayList.cpp:1068-1101`、`:1135`）。
4. 「队列无界，并发上限需外部另设」——`SwitchOpenExecutor::Shared::jobs` 是 `std::deque` 无容量上限（`SwitchOpenExecutor.h:52-59`）。

【事实】ADR 0020 反悔条件 ③（`:117`）原文：
> 「若将来 `addMusicDir` 的扫描并行化落地（ADR 0019 反悔条件 ③），IO 执行器是否复用给探测路径，需另裁。」
ADR 0021 决策 4（`:44`）已给出答复：**不复用**。

### 4.4 硬不变量清单（时点实测）

【事实】权威汇总在 `doc/error-and-instrumentation-spec.md:213`：
> 「判据 **115**（自动 102 / 半自动 10 / 人工 3）· 锚点 **39** · `PlayerCommandPort` **22** · `SOUNDBRIDGE_ABI_VERSION` **2** · `AppUiPorts` 4 字段 · ctest **15** 目标 · 坏输入 **55 例 / 400 断言** · 工厂注册表 19 / 扫描白名单 18 / 覆盖度矩阵 24 行 × 18 扩展名。」

复算命令与输出（输出落 `.workbuddy/tmp/wayfinder-chart-20261217/b-research/`）：
- `PYTHONUTF8=1 python scripts/audit_invariants.py --ctest` → **44 行输出**，末行「全部一致」；逐项 `[ok]`：
  - `§9.7.2 判据 id 唯一: 115`、`最新计数陈述（真源）: 115 = 102/10/3`、`计数陈述出处: doc/app-ui-spec.md:1896`、`判据 总数/自动/半自动/人工 一致: 115 / 102 / 10 / 3`；
  - `锚点 kAnchors ...: 39`；
  - `命令口 PlayerCommandPort（virtual 行 − 虚析构）: 22`；
  - `SOUNDBRIDGE_ABI_VERSION: 2（version.h ↔ doc/error-and-instrumentation-spec.md:213）`；
  - `AppUiPorts 字段: 4`；
  - `ctest 目标: 15`、`ctest 目标名集合: 15 个`、`ctest TIMEOUT: legacy+badinput=60 / unit+streaming+interaction=180 / app_ui=120`；
  - `工厂注册表扩展名: 19`、`defaultExtractorMap 扩展名: 18`、`覆盖度矩阵: 24 行 / 18 扩展名`。
- `PYTHONUTF8=1 python scripts/audit_invariants.py`（不带 `--ctest`）→ **39 行输出**，末行「全部一致」。
- 该审计脚本是 CI 硬门禁：`.github/workflows/invariants.yml:44-45`（静态）、`.github/workflows/sdk-coverage.yml:94-95`（`--ctest`）、`.github/workflows/sdk-windows.yml:158-163`（`--ctest`）；`doc/error-and-instrumentation-spec.md:209`（2026-12-16 #565 注记）登记「静态不变量审计已作为 CI 硬门禁落地」。
- 坏输入用例数复算：`grep -c TEST_CASE sdk/test/unit/test_bad_input.cpp` → **55**（1 行输出）。断言数 400 的时点口径见 `doc/bad-input-spec.md:717-718`（「四段实跑变为 **55 用例 / 400 断言**（203+36+57+104，2026-12-13 复测）」「本文所有「396 断言」与 2026-11-15 注记里的「398 断言」均为时点值」；同文 `:110` / `:154` 保留较早的「55 条 / 396 断言」原文）。
- `工厂注册表 19 / 扫描白名单 18` 的真源在 `scripts/audit_invariants.py:253-301` 的 `audit_formats()`（`ExtractorHelper.hpp:33-60` 的 `defaultExtractorMap` 与工厂注册表比对），输出见上。

---

## 5. 与 ADR / 规格原文的差异与漂移记录（【事实】，不裁决）

1. **`outstandingInserts`**：ADR 0021 决策 6 写请求持有「`outstandingInserts`（原子）」（`docs/adr/0021-...:54`）；代码没有该成员，`sdk/MusicPlayList.cpp:233-235` 注释说明「`ready.size()` 就是决策 3 的「已回投未插入」条数（outstandingInserts）……不再另放一个原子镜像」。
2. **`kScanShutdownGraceMs`**：ADR 0021 决策 7 写「`kScanShutdownGraceMs = 200`」（`:64`）；代码用字面量 `200`（`sdk/MusicPlayList.cpp:332`、`sdk/ScanExecutor.cpp:36`），无同名常量符号。
3. **取消位置**：ADR 0021 决策 6 写「取消位由**控制线程**置（`clearPlaylist` / 析构 / 新的 `addMusicDir`）」（`:56`）；代码 `scanDirectory()` 在**调用线程**直接 `cancelScan()`（`MusicPlayList.cpp:370`），`clearPlaylistSync()` 才在控制线程调用（`:1272`）；`m_scanMutex` 同时保护 `m_scanRequest` 与 `m_scanGeneration`（`MusicPlayList.h:470-477`、`MusicPlayList.cpp:386-410`）。
4. **API 命名**：ADR 0021 背景 / 决策 6 使用 `addMusicDir`；生产链 `MusicPlayer::Impl::addMusicDir`（`MusicPlayer.cpp:237-245`）→ `MusicPlayList::scanDirectory`（`MusicPlayList.cpp:365`）；公开面 `Player::addMusicDirectory`（`sdk/include/soundbridge/player.h:60`、`sdk/player_impl.cpp:172`）。
5. **文档行号漂移**：ADR 0021 决策 3 引用 `doc/app-ui-spec.md:196`，时点 master `扫描顺序即列表顺序` 在 `doc/app-ui-spec.md:354`。
6. **§8.6「数十毫秒」对象**：原文与 2026-11-22 注记均指面板打开时 UI 全量填充（`doc/app-ui-spec.md:817`、`:826`），不是目录扫描耗时；ADR 0019 `:60` 把它作为「扫描总耗时」相关待核数值引用，两者对象不一致（见 §3.1）。
7. **gauge 调用点清单**：`doc/error-and-instrumentation-spec.md:105-106` 表写 `MusicPlayList.cpp:61` / `:63`（调用 `:829` / `:846`），时点代码还有第三处调用 `:1577-1578`（`installSwitchTask` 切歌完成边界，见 `MusicPlayList.cpp:1576-1578`）。
8. **`m_pendingAdd`**：ADR 0021 决策 6（`:59`）称其「是 `store` 语义（`sdk/MusicPlayer.cpp:243`）」；时点 master `sdk/` 内 `m_pendingAdd` 0 命中（`MusicPlayer.cpp:243-245` 现在是 `addMusicDir` 的注释与 `m_musicList->scanDirectory(dir);`；本快照不追溯其历史删除点）。
9. **`doc/error-and-instrumentation-spec.md:213` 与 `doc/bad-input-spec.md:110` 的断言数口径**：前者写「坏输入 55 例 / 400 断言」，后者旧段落保留「55 条 / 396 断言」；`doc/bad-input-spec.md:717-718` 已说明 400 为 2026-12-13 四段复测值、396/398 为时点值（事实记录，不修改任何文档）。
10. **本快照未改任何文档 / 代码 / 测试 / CI**；以上差异仅是时点核对，不构成裁决或实现建议。
