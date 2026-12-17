# 切歌 open 延迟与预取反悔条件 · 事实底盘（时点快照）

> **时点**：2026-12-17，基线 `master @ 9621403e616e5f09608184f65b1c5396b58a3583`（`git rev-parse HEAD`，核对前 `git status --porcelain` 输出 0 行）。
> **研究票**：[#597](https://github.com/wt159/SoundBridge/issues/597)（地图 [#595](https://github.com/wt159/SoundBridge/issues/595)「切歌 open 延迟与预取反悔条件」）。分支 `research/switch-open-latency-facts`。
> **优先级**：本文是时点事实快照，行号会漂移，**与源码冲突以源码为准**；只给事实与后续取证输入，不做裁决、不改生产代码 / 测试 / 规格 / CI / 仓库设置，不关闭研究票。
> **标注**：【事实】= 源码、规格、命令实测；【推断】= 由事实推出但本机未实测；【建议】= 给后续 HITL 任务票的输入，不是决定。
> **探针与命令产物**：全部在 `.workbuddy/tmp/wayfinder-chart-20261217/a-research/`（`.gitignore:17` 忽略 `.workbuddy/`），未写入仓库根或其他 tracked 文件。本快照是唯一新增的 tracked 文件。

## 0. 摘要（先读这条）

- 【事实】切歌重开机制当前与 ADR 0020 的决策 1–6 一致：`beginSwitch()` 把 `SourceLease` 构造（`FileSource::acquire()`）投给 `SwitchOpenExecutor` 单线程，控制线程 `kSwitchOpenWaitMs = 50` ms 有界等待；超窗记 `switch_open_pending_total` 并返回 `Pending`；结果经 `postSwitchOpenCompleted` 回控制队列，`onSwitchOpenCompleted` / `commitSwitch` 用「代际 + uid/指针」双守卫后走公共收尾 `installSwitchTask()`（`sdk/MusicPlayList.cpp:1583-1706`、`sdk/MusicPlayList.h:213`）。
- 【事实】本机只有两块 NVMe SSD（`MediaType=SSD`、`BusType=RAID`，各约 512 GB，见 §4.1），卷 C/D/E 全为本地 NTFS `Fixed`，无网络盘 / 机械盘；本机没有任何真实慢盘切歌数据。本机唯一含 `switch_open_pending_total` 的日志来自**注入延迟测试**（`sdk/test/log/*.log` 48 行），本机 `package/` 现场日志该指标为 **0 行**（§2.4）。
- 【事实】L2 观测口径未变：`switch_open_ms`（`:1633-1634`）与 `switch_open_pending_total`（`:1668-1669`）只记录、不设阈值、CI 不可见；`doc/observability-contract.md` §3.5（#104）与 §8.3 O2（#106）维持「不设数值阈值 / CI 不可见」。真机慢盘「切歌到出声 ≤ 300 ms」登记为**人工 / 待验证**、无自动化入口（`doc/observability-contract.md:196`）。
- 【事实】`FileSource::setOpenDelayForTest(uint32_t ms)`（声明 `sdk/extractor/FileSource.h:51`、实现 `sdk/extractor/FileSource.cpp:245-248`）是进程级静态原子、默认 0、在 `acquire()` 入口**拿锁之前** sleep（`:185-193`），只注入 `acquire()` 延迟；不影响构造期探测（那是 `setProbeDelayForTest`）与 `readAt()`（那是 `setReadDelayForTest`）。
- 【事实】`sdk/test/unit/test_switch_pending.cpp` 现为 **9 个 `TEST_CASE`**（`MusicPlayList Pending Switch` 8 例 + `MusicPlayer Pending Switch` 1 例），断言宏共 **141 处**（`CHECK` 66 / `REQUIRE` 75）；注入延迟全部为 **300 ms ×8、400 ms ×1**，**没有** 1–49 ms 的「窗内同步路径」注入用例。它们证明 pending 路径的分支行为与时序，**不构成真机延迟数值**。
- 【事实】ADR 0020 决策 6 的两条反悔条件原文见 §1.2；ADR 0019 收口注记①「切歌 `open()` 在网络盘 / 机械盘上的延迟仍未测」仍未闭环（ADR 0020 2026-11-25 注记自述「未因 0021 闭环」）。
- 【事实】硬不变量在基线实测仍一致：`PYTHONUTF8=1 python scripts/audit_invariants.py` 退出码 0、输出 39 行、末行「全部一致」（判据 115 = 102/10/3、锚点 39、`PlayerCommandPort` 22、`SOUNDBRIDGE_ABI_VERSION` 2、ctest 15 等，见 §5.3）。

---

## 1. 现行机制与决策真源

### 1.1 ADR 0019（`docs/adr/0019-datasource-open-close-lease.md`，2026-11-22）

| 条目 | 原文 / 事实 | 位置 |
|---|---|---|
| 决策 1 | 「探测后关闭，而不是惰性打开」：入列仍按现序打开、`initCheck`、建 extractor、读头、取 `AudioSpec` 与 `durationMs`，随后立即释放句柄 | `:19-21` |
| 决策 2 | 「开合由 `FileSource` 内的引用计数决定」：原子 `m_openRefs` + `acquire()`（0→1 时打开并重求长度，失败回退到 0 并返回错误）/`release()`（归零时关闭）；`initCheck()` 退化为二态「此刻可否读」 | `:23-27` |
| 决策 3 | 「`PlaybackTask` 成员顺序固定为 `owner`（最前）、`lease`、`ring`、`decoder`（最后）。逆序析构 ⇒ decoder 先析构（`stop()` 内 join），随后释放租约。」 | `:29-31` |
| 决策 4 | 「探测租约在 `getAudioSpec()` 之后立即释放」；WorkQueue 串行，扫描期峰值句柄数为 1（该理由后来被 ADR 0021 更新，见 §1.5） | `:33-35` |
| 负向代价 | 「每次切歌多一次 `open()`。本地 SSD 上是亚毫秒级；网络盘或机械盘上的具体数值未测，属已知未知。若将来实测超过可接受窗口，可考虑「预开下一条」，但那会以句柄预算 +1 换取延迟，属新决策（已登记在地图 fog）。」 | `:59` |
| 反悔条件① | 「若目标硬件上切歌因 `open()` 出现可感知延迟（例如网络盘），且预开被证明必要，应另开 ADR，把「预取」与「句柄预算」一起重新裁决。」 | `:66` |
| 反悔条件②/③ | 格式若必须常驻 fd 需单独评估（`:67`）；「若引入并行扫描（`addMusicDir` 并发探测），峰值句柄数不再为 1，需要重新给上限并补判据。」（`:68`，属另一张独立地图） | `:67-68` |
| 收口注记（2026-11-22） | 「本 ADR 的两条未决项**不随之闭环**：①切歌 `open()` 在网络盘 / 机械盘上的延迟仍未测；②并行扫描的句柄峰值上限仍未裁决。两者都属新决策（见上两条反悔条件），需各自另开地图，不在本图上继续。」 | `:70` |

### 1.2 ADR 0020（`docs/adr/0020-switch-open-bounded-wait.md`，2026-11-23）

- 来源：地图 #285、线程模型契约票 #287、阻塞上限研究 #286；规格落点 `doc/player-state-contract.md` §4.1、`doc/buffering-switching-spec.md` §5、`doc/streaming-playback-spec.md` §4.5（`:5`）。

| 决策 | 原文要点 | 位置 |
|---|---|---|
| 1 | 「所有切歌重开一律经专用 IO 执行器，控制线程有界等待 50 ms」；`acquire()` 作为「重开请求」提交给专用 IO 执行器线程；「控制线程在请求上最多等 `kSwitchOpenWaitMs = 50`」；50 ms 内完成走同步提交路径，超时返回 `Pending`，IO 执行器继续等系统调用返回并把结果投回控制队列；「50 ms 而不是 100 ms：100 ms 是控制命令的硬预算，必须给「退役旧任务 + 建 decoder + 清设备队列」留余量」 | `:25-32` |
| 2 | 「切歌拆成 begin / commit 两阶段，净空只在 commit」；begin 校验条目与 extractor、提交重开请求、有界等待，失败按 #276 上报且「旧任务不动」；commit 退役旧任务（只置取消位）、建新 ring / decoder、`decoder->start()`、发布选中项、清设备队列；「Pending 时 `m_switching` 保持 true（seek 仍按既有行为丢弃），旧任务**继续出声**」；`nextSync()` / `previousSync()` / `setCurrentIndexSync()` / `skipToNextPlayable()` 的 `bool` 改为「**是否接受了切换意图**」（Pending 也算 true），另加 `switchPending()` 供调用方判断是否已 commit | `:34-43` |
| 3 | 「代际 + uid 双守卫，过期结果静默丢弃」：每次切换意图递增 `m_switchGeneration`；回投时校验「代际仍是当前值、目标 `uid` 仍在列表中且仍是目标」，任一不成立即丢弃、`release()` 租约、**不产生任何回调**；五条命令语义表：`stop`/`clearPlaylist` 递增代际立即执行既有停止路径；`removeTrack`（目标那条）递增代际；再次 `next`/`previous`/`setCurrentTrack` 递增代际只保留最新目标；`play` 只记「就绪后起播」意图；`seek` 维持既有 `m_switching` 丢弃语义 | `:45-59` |
| 4 | 「失败语义逐字沿用 #276」：「Pending 重开失败：一次 `onError(FileOpenFailed, index≥0, path)`、`markTrackFailed`、不重试、**播放状态不变**、旧任务继续播、设备队列不清空；只是额外清掉 pending 标记与 play 意图。自动跳轨的候选循环在 Pending 失败后从下一个候选继续，一次用户命令最多产生一个最终结果（切到某曲，或候选耗尽失败）。」 | `:61-63` |
| 5 | 「退场：标记失效，限时 200 ms，未返回则 detach」：`MusicPlayList` 析构时先把执行器标记为停止、最多等 200 ms，仍未返回就 detach；执行器只持有请求值与自有共享状态、不引用 `MusicPlayer::Impl` / `MusicPlayList` 裸指针；结果经弱引用投递；「此条**只**适用于 IO 执行器」（后被 ADR 0021 决策 7 扩为两类 IO 线程，见 `:120`） | `:65-69` |
| 6 | 「预取：不做（2026-11-23，预取裁决票 #288）」：四条理由（本机不可证、第三租约持有者代价常驻、等待期可见性已由 `SWITCHING` 兜底、票面条件式判据依赖介质现场数据与「不实测」矛盾）；**反悔条件**（出现其一即重开新票，不在本 ADR 上打补丁）：「`switch_open_pending_total` 在真实用户环境**常态化**出现（不设数值比例阈值——沿用 #104「不设数值阈值」的永久口径），且伴随用户可感知的换歌延迟反馈；」「真机慢盘上实测「切歌到出声 > 300 ms」且不可接受（验证环境 = 真机网盘 / 机械盘，见 `doc/observability-contract.md` §5.2 的待验证条目）。」以及「届时需一并重新裁决：槽位形态（单槽 / 双向双槽）、槽内容物（`SourceLease` + uid）、触发点、失效规则、失败是否静默、`datasource_open_peak` 判据的「稳态 / 切歌窗口」拆分。**不预裁**」 | `:71-85` |
| 后果·负向 | 两条 commit 出口必须共用同一 commit 函数（「实现期最需要变异验证的地方」）；每次切歌多一次线程投递；IO 执行器串行，在途 open 无法取消；退出可能 detach 一条仍在 `open()` 的线程 | `:106-111` |
| 后果·反悔条件 | ① 真机实测 50 ms 在主流 SSD 上频繁超时（如杀软实时扫描常态 >50 ms）应重评阈值而非放宽控制预算；② 连续跳播在慢介质上的等待不可接受 ⇒ 另开 ADR 评估并行 IO 池与取消语义；③ 扫描并行化后 IO 执行器是否复用给探测路径另裁（已由 ADR 0021 决策 4 答「不复用」） | `:113-117` |
| 归档注记（2026-11-23） | 取证快照 `docs/research/switch-open-blocking-facts.md` 已归档；其中 SYN 重传默认次数、离线映射盘链路、`pthread_cancel` 对 `TASK_KILLABLE` 三项未验证；「本 ADR 的决策只依赖「没有单次 open 超时」与「无法可靠取消」两条已核实事实」 | `:119` |
| 注记（2026-11-25） | 决策 5 detach 范围由 ADR 0021 决策 7 扩为「两类 IO 线程」；「本 ADR 的六条决策、五条命令语义表、反悔条件与决策 6「不做预取」的结论**全部不变**；决策 6 反悔条件②的「切歌到出声 > 300 ms」仍为真机待验证项，未因 0021 闭环。」 | `:120` |

### 1.3 现状代码：切歌路径逐段核对

**`sdk/MusicPlayList.h`**

- 【事实】等待窗常量：`static const int kSwitchOpenWaitMs = 50;`（`:213`；注释 `:211-212` 写「100 ms 控制预算的一半留给「退役旧任务 + 建 decoder + 清设备队列」，stop 恰逢等待起点时最坏 50 ms 生效」）。
- 【事实】`PlaybackTask` 成员声明序：`MusicPropertiesPtr owner;`（`:145`）→ `SourceLease lease;`（`:149`）→ `std::shared_ptr<AudioRingBuffer> ring;`（`:150`）→ `std::shared_ptr<AudioStreamDecoder> decoder;`（`:151`）→ `uint64_t trackUid;`（`:154`）；注释 `:146-148` 与 `:125-127` 写明「关闭晚于 join 由声明顺序结构性保证」。
- 【事实】`SwitchStart` 三态 `Failed / Committed / Pending`（`:325-329`）；`PendingSwitch` 前置声明（`:330`）；私有方法声明 `beginSwitch` / `commitSwitch` / `onSwitchOpenCompleted` / `postSwitchOpenCompleted` / `installSwitchTask` / `tryCandidates` / `settlePendingFailure` / `publishSelection` / `cancelPendingSwitch`（`:337-359`）。
- 【事实】成员：`std::unique_ptr<SwitchOpenExecutor> m_openExecutor;`（`:467`）、`std::shared_ptr<PendingSwitch> m_pendingSwitch;`（`:480`）、`std::atomic<bool> m_switchPending;`（`:482`）、`uint64_t m_switchGeneration;`（`:484`）。`switchPending()` 公开查询（`:272`，实现 `sdk/MusicPlayList.cpp:1805-1808` 返回 `m_switchPending.load()`）。

**`sdk/MusicPlayList.cpp`**

- 【事实】`PendingSwitch` 结构（`:181-201`）：`generation` / `uid` / `properties` / `lease`（`std::shared_ptr<SourceLease>`）/ `status` / `origin` / `order` / `nextCandidate` / `randomBag` / `begin` / `traceId` / `path` / `index`。注释 `:181-183`：「IO 线程只写 lease / status 两个字段，控制线程在 commit 时读；两者之间由 runBounded 的完成标志或 WorkQueue 回投任务建立 happens-before」。
- 【事实】构造：`m_openExecutor(new SwitchOpenExecutor())`（`:316`）。析构（`:325-345`）：`cancelScan()` → `m_scanExecutor->shutdown(200ms)`（`:330-333`）→ `cancelPendingSwitch(false)`（`:338`）→ `m_openExecutor->shutdown(200ms)`（`:339-341`）→ `stopCurrentTask()`（`:344`）。
- 【事实】`replacePlaybackTask()`（`:1505-1528`）是**唯一不走 IO 执行器**的重开路径（play-from-stop：首播、暂停后任务已死的恢复）：`SourceLease lease(processProperties.source);`（`:1521`）在控制线程同步执行，失败 `reportPlaybackOpenFailure`（`:1522-1525`），成功 `installSwitchTask(musicProperties, sharedLease, currentTraceId())`（`:1527`）。注释 `:1516-1518`：「这是调用方自己的命令在等自己的 open，不在 ADR 0020 的「切歌重开」范围内（切歌路径一律走 beginSwitch，见决策 1；慢盘上首播等待属于既有行为）」。
- 【事实】`beginSwitch()`（`:1583-1673`）：
  1. 空指针 / extractor 空直接 `Failed`（`:1586-1593`）；
  2. `m_pendingSwitch.reset(); ++m_switchGeneration;`（`:1598-1599`），随后 `joinRetiredTask()`（`:1602`，注释「先回收上一个退役任务：acquire 成功后新旧租约短暂并存，峰值保持在 2」）；
  3. 填 `PendingSwitch`：`state->begin = steady_clock::now()`、`traceId = currentTraceId()`、`path`、`index`（`:1604-1613`）；
  4. `weakState = state; weakSelf = shared_from_this();`（`:1618-1620`），`m_openExecutor->runBounded(std::chrono::milliseconds(kSwitchOpenWaitMs), lambda)`（`:1621-1644`）。lambda 内：`weakState.lock()` 失败即 `return`（「状态已作废：不打开、不回投，栈引用释放时租约为空」，`:1623-1626`）；`const auto openStart = steady_clock::now(); SourceLease lease(source); ... openMs = now - openStart;`（`:1627-1631`）；`Metrics::RecordTiming("switch_open_ms", ...)`（`:1633-1634`）；`s->lease = make_shared<SourceLease>(move(lease)); s->status = s->lease->status();`（`:1635-1636`）；`weakSelf.lock()` 失败即返回（`:1639-1642`），否则 `postSwitchOpenCompleted(weakState)`（`:1643`）；
  5. `WaitResult::Stopped` ⇒ `reportPlaybackOpenFailure(musicProperties, UNKNOWN_ERROR)` 并 `Failed`（`:1646-1650`）；`Completed` ⇒ 若 `state->lease == nullptr || !valid()` 则 `reportPlaybackOpenFailure` 并 `Failed`（`:1651-1658`），否则 `commitSwitch(state)` 成功返 `Committed`、失败返 `Failed`（`:1659-1663`，注释「commitSwitch 内部失败（decoder start 等）：与同步路径一致不上报，记账归调用方」）；
  6. 超窗：`Metrics::RecordCount("switch_open_pending_total", 1, MetricTags{...})`（`:1668-1669`）→ `m_pendingSwitch = state; m_switchPending.store(true);`（`:1670-1671`）→ 返回 `Pending`（`:1672`）。
- 【事实】`postSwitchOpenCompleted()`（`:1676-1691`）：`m_workQueue->asyncRunTask(...)` 捕获 `weakSelf` 与 `weakState`，回投到控制队列线程执行 `onSwitchOpenCompleted(s)`；`m_workQueue == nullptr` 直接返回（`:1678-1680`）。
- 【事实】`commitSwitch()`（`:1694-1706`）：`if (state->generation != m_switchGeneration) return false;`（`:1697-1699`）；`stillThere = findTrackByUid(state->uid); if (stillThere == nullptr || stillThere != state->properties) return false;`（`:1701-1704`，指针相等是第二道防线）；`return installSwitchTask(state->properties, state->lease, state->traceId);`（`:1705`）。
- 【事实】`onSwitchOpenCompleted()`（`:1709-1739`）：守卫 `if (m_pendingSwitch != state || state->generation != m_switchGeneration) return;`（`:1713-1715`）→ `m_pendingSwitch.reset(); m_switchPending.store(false);`（`:1716-1717`）→ `openOk`（`lease != nullptr && valid()`，`:1719`）→ 成功且 commit 成功：`publishSelection(state->properties)`，再 `m_callback->onPendingSwitchSettled(SwitchSettlement::Committed, state->origin)`（`:1720-1728`，注释「发布先于 settlement 通知」）；open 成功但 commit 失败：`settlePendingFailure`（`:1729-1733`，不上报）；open 失败：先 `reportPlaybackOpenFailure(...)`（`:1735-1737`）再 `settlePendingFailure(state)`（`:1738`）。
- 【事实】`settlePendingFailure()`（`:1742-1764`）：`randomBag` 为真时 `tryRandomCandidates(origin)`（`:1749-1752`）；否则若 `nextCandidate < order.size()` 且 `tryCandidates(order, nextCandidate, origin)` 成功则返回（`:1753-1756`）；`SeatReplacement` 耗尽时 `m_selectMusicProperties.reset()`（`:1757-1760`）；最后 `onPendingSwitchSettled(SwitchSettlement::Failed, state->origin)`（`:1761-1763`）。
- 【事实】`cancelPendingSwitch(bool notify = true)`（`:1780-1793`）：无 pending 直接返回（`:1782-1784`）；否则 `++m_switchGeneration; m_pendingSwitch.reset(); m_switchPending.store(false);`（`:1787-1789`），`notify` 为真时回调 `onPendingSwitchSettled(Cancelled, origin)`（`:1790-1792`）。调用点：`stopCurrentTask()`（`:1429`）、`clearPlaylistSync()`（`:1275`，另 `cancelScan()` 在 `:1272`）、`removeTrackSync()`（目标 uid 命中 `m_pendingSwitch->uid` 时 `:1220-1223`）、析构 `cancelPendingSwitch(false)`（`:338`）。
- 【事实】同步 commit 出口的收尾 `installSwitchTask()`（`:1532-1580`）：`switchStart = now`（`:1538`）→ `joinRetiredTask()`（`:1543`）→ `retireCurrentTask()`（`:1547`）→ 建 ring / decoder（`:1549-1552`）→ `decoder->start(extractor)`（`:1555`），失败 `decoder->stop(); return false;`（`:1556-1560`）→ `make_shared<PlaybackTask>(..., std::move(*lease))` 并写 `m_currentTask`（`:1562-1567`）→ `Metrics::RecordTiming("track_switch_ms", ...)`（`:1569-1575`）→ `recordHandleGauges(...)`（`:1577-1578`）。
- 【事实】调用方：`selectTrack()`（`:1351-1372`）按 `beginSwitch(next, SwitchOrigin::User)` 结果分派：`Failed → false`、`Pending → true`（不发布）、`Committed → publishSelection(next); return true`。`tryCandidates()`（`:710-741`）在 `Pending` 时把 `order` 与 `nextCandidate = i + 1` 写进 `m_pendingSwitch`（`:728-735`）；`tryRandomCandidates()`（`:680-703`）在 `m_pendingSwitch != nullptr` 时置 `m_pendingSwitch->randomBag = true`（`:696-699`）。`nextSync()` / `previousSync()` / `setCurrentIndexSync()` 都经 `selectTrack()`（`:464-490`）；`advanceToNextTrack()`（`:498-530`）与 `skipToNextPlayable()`（`:532-554`）走 `tryCandidates` / `tryRandomCandidates`。
- 【事实】`reportPlaybackOpenFailure()`（`:1821-1843`）：`markTrackFailed(uid)`（`:1829`）、记 `Error` 日志、`m_callback->onPlaybackOpenFailed(ErrorCode::FileOpenFailed, detail, index, fullPath)`（`:1839-1841`）；detail 来自 `openFailureDetailForStatus`（`:43-55`）。

**`sdk/SwitchOpenExecutor.h` / `.cpp`**

- 【事实】`WaitResult`：`Completed / TimedOut / Stopped`（`SwitchOpenExecutor.h:27-31`）；`runBounded(std::chrono::milliseconds waitMs, std::function<void()> job)`（`:38`）；`shutdown(std::chrono::milliseconds graceMs)`（`:41`）。类注释：执行器串行「同一时刻至多一次重开」；退场「shutdown 最多等 graceMs，仍未返回就 detach」「**不允许**为了「无线程泄漏」改成无限 join」（`:14-24`）。
- 【事实】`runBounded()`（`SwitchOpenExecutor.cpp:44-63`）：`stopping` 为真返 `Stopped`（`:50-53`）；入队、`notify_one`，在 `request->done.wait_for(lock, waitMs, finished)` 成功返 `Completed`，否则 `TimedOut`（`:54-62`）。工作线程循环取队首执行、置 `finished = true` 后 `notify_all`（`:9-35`）。
- 【事实】`shutdown()`（`:65-101`）：`m_shutdown` 去重（`:67-70`）；置 `stopping = true`，把尚未执行的排队 job 逐个 pop 并 `finished = true; notify_all()`（`:74-86`）；`idle.wait_for(lock, graceMs, exited)` 成功则 `join()`（`:91-97`），否则 `detach()`（`:98-100`）。析构函数调用 `shutdown(200ms)`（`:39-42`）。

**`sdk/extractor/FileSource.cpp` 的打开与租约**

- 【事实】`openInternal()`（`:78-137`）Windows：`m_fp = _wfopen(wide.c_str(), L"rb");`（`:97`），随后 `_fseeki64(m_fp, 0, SEEK_END)` + `_ftelli64` + `_fseeki64(m_fp, 0, SEEK_SET)`（`:104-108`）；POSIX：`m_file.clear(); m_file.open(..., in|binary);`（`:112-113`）、`seekg(0, end)` + `tellg()` + `seekg(0, beg)`（`:122-124`）；成功时 `g_openHandles.fetch_add(1)` 并更新 `g_peakHandles`（`:130-135`）。失败时按 errno 映射（`:98-103`、`:114-120`、`:157-183`）。
- 【事实】`acquire()`（`:185-206`）：先读 `g_openDelayMs` 并 sleep（`:189-192`，测试钩子，见 §3.1），再 `lock_guard(m_lock)`；`m_openRefs == 0` 时 `openInternal()`，成功 `m_openRefs.store(1)` 返 `OK`，失败返 status（不回退计数——计数本就是 0）；否则 `m_openRefs.fetch_add(1)` 返 `OK`（`:195-205`）。
- 【事实】`release()`（`:208-222`）：`current <= 0` 防御返回（`:211-214`）；`current == 1` 时 `closeInternal()` + `store(0)`（`:216-219`）；否则 `fetch_sub(1)`（`:221`）。
- 【事实】构造租约：`FileSource` 构造成功即 `m_openRefs.store(1)`（`:59-66`；注释 `:56-58`「构造即持有一个租约…探测路径在 getAudioSpec() 之后 release()」）。析构：若 `m_openRefs > 0 || isOpen()` 则 `closeInternal()`（`:69-76`）。
- 【事实】`SourceLease`（`sdk/extractor/DataSource.hpp:209-270`）：显式构造调用 `m_source->acquire()`（`:213-222`），`valid()` 为 `m_acquired`（`:248`），析构 `reset()` → `release()`（`:246`、`:253-261`）。`PlaybackTask::lease` 与 `PendingSwitch::lease` 都是 `SourceLease` 的持有者。

**`sdk/MusicPlayer.cpp` 对 pending 的承接（与 ADR 0020 决策 2/3/4 对应）**

- 【事实】`play()` 在等待期只记意图：`if (m_musicList->switchPending()) { m_pendingPlayIntent.store(true); return; }`（`MusicPlayer.cpp:248-259`）。
- 【事实】`beginSegmentSwitch()` 调 `bumpTraceId(reason)` 并置 `m_switching.store(true)`（`:806-810`）；`bumpTraceId()` 记 `trace start reason=<reason>`（`:1404-1410`）。`_next` / `_previous` / `_setCurrentIndex` 分别以 `"next"` / `"previous"` / `"setIndex"` 调 `beginSegmentSwitch`（`:631`、`:654`、`:676`），若 `accepted && switchPending()` 则直接 `return` 保持门闩（`:643-648`、`:666-671`、`:688-693`），否则 `endSegmentSwitch(accepted)`。
- 【事实】`endSegmentSwitch(false)` 只清 `m_switching`（`:814-819`）；`true` 时若设备打开则 `clearQueue()`（`:823-829`）；pending 的净空 / 起播延后到 `onPendingSwitchSettled(Committed, origin)`（`:1207-1255`）：`Committed` 分支先取走 `m_pendingPlayIntent`，按 origin / 意图决定 `clearQueue()` 与 `_play()`（`:1212-1231`）；`Failed` 清门闩并按 origin 落终态（AutoSkip 用 `m_pendingSkipTerminal`、EndOfStream `_stop()`、SeatReplacement `_stopAfterPlaylistEmptied()`，User 不改状态）（`:1232-1246`）；`Cancelled` 只清门闩（`:1247-1250`）。
- 【事实】EOS 自动前进（`MusicPlayer.cpp:1021-1041`）与 auto-skip（`:1095-1116`）在 `switchPending()` 时同样只保留门闩并等 `onPendingSwitchSettled`。
- 【事实】`putMusicPlayListCurBuf()` 记 `LogPrintfWithTrace(..., "putMusicPlayListCurBuf : %d(%s)")`（`:1139-1146`），即每次 TC（选中项发布）落一行带 `traceId` 的 Info 日志。

### 1.4 现状与 ADR 文字的核对

| 核对项 | 结论 | 依据 |
|---|---|---|
| ADR 0020 决策 1：专用 IO 执行器 + 50 ms 有界等待 | **一致**。`beginSwitch()` 走 `m_openExecutor->runBounded(milliseconds(kSwitchOpenWaitMs), ...)`，常量 50 | `MusicPlayList.h:213`、`MusicPlayList.cpp:1621-1622` |
| 决策 2：begin/commit；Pending 时旧任务不动、选中项不发布；bool 语义「接受意图」 | **一致**。`selectTrack()` Pending 返 true 且不调 `publishSelection`；`tryCandidates()` Pending 返 true 并冻结续做候选；`_next` 等凭 `switchPending()` 保持 `m_switching` | `MusicPlayList.cpp:1362-1369`、`:723-738`、`MusicPlayer.cpp:643-648` |
| 决策 2：净空延后到 commit | **一致**。pending 时 `_next` 早退不调 `endSegmentSwitch(true)`；`onPendingSwitchSettled(Committed)` 里 `clearQueue()` | `MusicPlayer.cpp:643-648`、`:1220-1223` |
| 决策 3：代际 + uid 双守卫 | **一致**（uid 用 `findTrackByUid`，并追加 `stillThere == state->properties` 指针相等） | `MusicPlayList.cpp:1697-1704`、`:1713-1715` |
| 决策 4：失败语义 | **一致**。`reportPlaybackOpenFailure` 一次 `FileOpenFailed`、`markTrackFailed`、不重试、不改状态；候选续做在 `settlePendingFailure` | `MusicPlayList.cpp:1821-1843`、`:1742-1764` |
| 决策 5：析构限时 200 ms、超时 detach、只持共享状态 | **一致**。`~MusicPlayList` 先 `cancelPendingSwitch(false)` 再 `m_openExecutor->shutdown(200ms)`；`SwitchOpenExecutor::shutdown` 超时 `detach()`；lambda 只捕获 `weak_ptr` | `MusicPlayList.cpp:334-341`、`SwitchOpenExecutor.cpp:91-100`、`MusicPlayList.cpp:1618-1644` |
| 决策 6：不做预取 | **一致**（源码中无预取槽 / 预开实现；`sdk/MusicPlayList.{h,cpp}`、`sdk/MusicPlayer.{h,cpp}` 搜索 `prefetch|预取|预开` 0 命中） | 见 §0 摘要复算命令 |
| ADR 0020 背景引用的 `FileSource.cpp:84-94` | **行号已漂移**：当前 `_wfopen` 在 `:97`、`_fseeki64(SEEK_END)` 在 `:105-107` | `FileSource.cpp:97`、`:104-108` |
| `doc/observability-contract.md:159` 表内旧落点 `MusicPlayList.cpp:431` | **行号已漂移**；该规格 `:356` 的 2026-12-15 注记已更正 `open_file_ms` / `track_switch_ms` 现行落点为 `:1044-1046` / `:1573-1575` | `doc/observability-contract.md:356` |
| `docs/research/error-instrumentation-inventory.md:110` 写 `Metrics` 走「g3log 写文件」 | **与现行构建不符**：`sdk/LogApi.cpp:3` include `log/boost_log/LogWrapper.h`；`sdk/CMakeLists.txt:14` 设 `LOG_WRAPPER_DIR ${SDK_ROOT_DIR}/log/boost_log`；`build/CMakeCache.txt:83-89` 链接 `boost_log` / `boost_log_setup`。以源码/构建为准 | `sdk/LogApi.cpp:3`、`sdk/CMakeLists.txt:14` |
| `doc/test-integrity-spec.md:66` 引用 `MusicPlayList.cpp:1659` / `:1664`（`commitSwitch` 先落 flag 再发 TC） | **行号已漂移**：现行 `onSwitchOpenCompleted` 在 `:1717` 先 `m_switchPending.store(false)`，`:1722` `publishSelection`（其内 `:1775` `putMusicPlayListCurBuf`） | `MusicPlayList.cpp:1716-1727`、`:1767-1776` |
| ADR 0020 决策 2 提到 `skipToNextPlayable()` bool 语义 | **一致**；另有 `advanceToNextTrack()` 同样以 `tryCandidates` 返回「是否接受意图」 | `MusicPlayList.cpp:498-554`、`:710-741` |

【推断】除上表行号漂移与「g3log → boost_log」这处旧快照措辞外，未发现 ADR 0019 / 0020 的规范文字与现状代码的行为冲突。

### 1.5 后续 ADR / 地图与本路径的交叠

| 来源 | 与本路径的交叠（事实） | 位置 |
|---|---|---|
| ADR 0021（扫描线程，2026-11-25） | 决策 4「不复用 `SwitchOpenExecutor`」：四条缺口（单线程争用、`runBounded` 语义相反、`shutdown` 静默丢弃排队 job 不给完成信号、队列无界），结论「扫描线程与切歌 IO 执行器**物理隔离**」；答复 ADR 0020 反悔条件③为「不复用」 | `docs/adr/0021-...md:40-44` |
| ADR 0021 | 决策 7 把 ADR 0020 决策 5 的 detach 让步扩为「两类 IO 线程（切歌执行器、扫描执行器）」（`kScanShutdownGraceMs = 200`） | `:62-66` |
| ADR 0021 | 扫描探测仍在扫描线程上调 `FileSource` 构造（探测租约），与切歌 `acquire()` 互斥于 `m_lock`；新增句柄判据：扫描窗口峰值上界 2（`CHECK(FileSource::peakOpenHandleCount() <= 2)`），测试在 `sdk/test/unit/test_scan_thread.cpp:291` | `doc/streaming-playback-spec.md:149`、`doc/observability-contract.md:181`、`sdk/test/unit/test_scan_thread.cpp:291` |
| ADR 0021 | `doc/player-state-contract.md:203`：扫描插入 append-only，「不改变既有条目的 index / uid，故 ADR 0020 pending 切换的 uid 校验不受影响」 | `doc/player-state-contract.md:203` |
| ADR 0022（Random 洗牌袋，2026-11-28） | 决策 3：段末前进从袋取 1 条，候选 open/commit 失败继续取 1 条；「`Random` 下不再重放 `m_pendingSwitch->order` 中冻结的下标序」；实现为 `tryRandomCandidates()` 在 pending 时置 `randomBag = true`、`settlePendingFailure()` 走该分支 | `docs/adr/0022-random-shuffle-bag.md:43`、`:138`；`MusicPlayList.cpp:680-703`、`:1749-1756` |
| ADR 0022 | 「`beginSwitch` 不是袋的变更点；`publishSelection` 只执行决策 6 的幂等移除」；`tryRandomCandidates` 与 `tryCandidates` 三入口收敛 | `docs/adr/0022-random-shuffle-bag.md:67-69`；`MusicPlayList.cpp:1767-1776` |
| 地图 #549 / 裁决 #554（2026-12-15） | 观测出口单点化：新增 `doc/error-and-instrumentation-spec.md`（§4.1 冻结 6 个指标名）与离线消费者 `scripts/metrics_report.py`；`audit_invariants.py` 增 `audit_metrics()` 三项（指标名集合 / type 一致 / `LogMetric` 字段序）。`switch_open_ms` / `switch_open_pending_total` 列入 §4.1 表 | `doc/error-and-instrumentation-spec.md:44`、`:97-109`、`:160-166`；`scripts/audit_invariants.py` |
| 地图 #565 / #577 / #580 前后（门禁硬化） | `scripts/audit_invariants.py` 已成为 CI 硬门禁（`sdk-coverage.yml` / `sdk-windows.yml` 各跑 `--ctest`，`invariants.yml` 跑纯文档版本）；`-Werror -Wextra`；`audit_ctest_properties()` 校验 15 个目标。新增指标名须先在 §4.1 表加行 | `doc/error-and-instrumentation-spec.md:44`、`:109`；`AGENTS.md:103-107` |
| #345（已关闭：「裁决：零断言用例的处置（改造 / 降级 / 删除）」） | 仓内文本检索 `#345` **0 命中**；可追溯的落地物是 `doc/test-integrity-spec.md`（来源地图 #338，#339–#348）。该规格 §6.2 把 `test_switch_pending.cpp` 列为「触碰即补（9 例、0 痕迹）」，§3.3 冻结其 3 处「无害」断言形态 | `doc/test-integrity-spec.md:3`、`:245`、`:88-90` |
| #354 / #357（执行票，2026-11-29 提交 `f1d7975e2`） | `test_switch_pending.cpp` 仅被两个提交改过：`e5fdb7582`（ADR 0020 落地）与 `f1d7975e2`（为 `switchPending()` 补「能红变异」注释；`test_switch_pending.cpp:129-130`）。现注释称该变异令「本套件 8 例 / 10 断言」判红 | `git log --oneline -- sdk/test/unit/test_switch_pending.cpp`；`sdk/test/unit/test_switch_pending.cpp:129-130`；`doc/test-integrity-spec.md:471` |

---

## 2. 观测面与取数

### 2.1 指标定义、记录条件、标签、口径（源码实测）

| 指标名 | 类型 | 单位 | 记录点与条件 | 标签（空则省略字段） | 窗口 / 口径 |
|---|---|---|---|---|---|
| `switch_open_ms` | timing | ms | `beginSwitch()` 的 IO 执行器 job 内，`SourceLease` 构造返回后立即记；**成败都记**；状态已作废（`weakState.lock()` 空）或执行器 job 未运行则无此行 | `traceId`（提交时抄入 `state->traceId`）、`file`（`fullPath`）、`index` | `openStart` → `SourceLease` 构造返回，即 `FileSource::acquire()` 时长；**不含** 50 ms 等待窗、不含 commit 收尾；整数毫秒（`duration_cast<milliseconds>` 截断） |
| `switch_open_pending_total` | count | count | `beginSwitch()` 的 `runBounded` 返回 `TimedOut`（超过 50 ms 等待窗）时记 `value=1` | 同上 | 每次转 pending 计 1；`metrics_report.py` 聚合 `sum` 即转 pending 次数 |
| `track_switch_ms` | timing | ms | `installSwitchTask()` 完成（`m_currentTask = task` 之后）才记；`decoder->start()` 失败早退不记 | `traceId`、`file`、`index` | `switchStart`（进入 `installSwitchTask` 时）→ 新任务接管；含 `joinRetiredTask` + `retireCurrentTask` + 建 ring/decoder + `decoder->start()` + 写 `m_currentTask`。**同步与 pending 两条出口都不含 `acquire()` / 等待窗口**（`switchStart` 在 `installSwitchTask` 内才取）；规格口径写「旧任务退役 → 新任务 `start()` 返回」 |
| `open_file_ms` | timing | ms | `insertProbedTrack()` 的成功入列分支，探测阶段的 `outcome.openMs`（`probeMusicFile()` 的 `openStart` 到 extractor 创建之后）；失败分支不记 | `currentTraceId()`、`outcome.path`、条目 `index` | 探测期（构造 `FileSource` + 打开 + `createExtractor` 读头），**不是**切歌重开；与 `switch_open_ms` 不是同一窗口 |
| `datasource_open_handles` / `datasource_open_peak` | gauge | count | `recordHandleGauges()`：`reportScanSummary()` 无在途请求分支（`:829`）、`reportScanSummaryFor()`（`:846`）、`installSwitchTask()` 完成（`:1577`）；各为 `FileSource::openHandleCount()` / `peakOpenHandleCount()` | 切歌边界带 `traceId` / `file` / `index`；扫描汇总边界带 `traceId`、`file` 空、`index=-1` | 进程级；3 位小数；峰值用 `resetHandleStatsForTest()` 采样当前值为基线 |

依据：`sdk/MusicPlayList.cpp:1627-1636`、`:1668-1669`、`:1569-1578`、`:898`、`:1003-1007`、`:1044-1046`、`:59-65`、`:829`、`:846`、`:1577`。字段输出顺序见 `sdk/Metrics.cpp:23-42`：`metric= type= value= [unit=] [traceId=] [index=] [file=]`；`RecordTiming` 固定 `unit=ms`（`:46-49`），`RecordCount` 固定 `unit=count`（`:51-54`），`RecordGauge` 固定 3 位小数（`:56-63`）。

【事实】`doc/error-and-instrumentation-spec.md:101-106` 的 §4.1「必打点清单（冻结现状 = 6 个指标名）」列出的就是上述 6 个名字（表内写 `open_file_ms` 落点 `:1044-1046`、`track_switch_ms` `:1573-1575`、`switch_open_ms` `:1633-1634`、`switch_open_pending_total` `:1668-1669`、两个 gauge 落点 `:61` / `:63`，调用 `:829` / `:846`；实际 gauge 另有 `:1577` 一处）。`doc/error-and-instrumentation-spec.md:108-109`：「6 个指标是**冻结的清单**」「新增指标名须先在 `doc/app-ui-spec.md` §5.2 同级的清单记录（即本表）加行并写理由；删/改名由 §4.6 审计项挡」。

### 2.2 规格原文摘录

**`doc/error-and-instrumentation-spec.md` §4**

- §4.1 表（`:99-109`）：见 §2.1。`switch_open_ms` 触发条件「IO 执行器 job 内 `acquire()` 返回后（成败都记，状态作废除外）」；`switch_open_pending_total`「切歌 open 超 50 ms 等待窗、转 pending」。
- §4.2「明确不补」（`:111-119`）：首次解码 / 首帧出音 / 设备打开 / 重采样初始化不补；`open_file_ms` / `track_switch_ms` 失败分支不补；`app/` 侧埋点不补。反悔须另开新票。
- §4.3 线格式冻结（`:121-139`）：样例
  `[2026-11-22 12:54:34.127675] [0x0000c248] [I] - [Metrics] metric=open_file_ms type=timing value=1 unit=ms traceId=1795323274125-1 index=0 file=D:/workspace/SoundBridge/music\48000_fltp_1.aac`；
  「字段顺序固定：`metric= type= value= [unit=] [traceId=] [index=] [file=]`」「`file` 永远是末字段，值吞到行尾」「解析须从 `[Metrics]` 之后的 `metric=` 起定位；禁止按整行空格切通用 `k=v`」。
- §4.5 离线取数 `scripts/metrics_report.py`（`:145-158`）：`python scripts/metrics_report.py [paths...] [--by name|traceId] [--json] [--all-fields]`；缺省扫 `./log`；不进 CI、不设阈值、不输出 PASS/FAIL；退出码 0 正常（含 0 匹配行）、2 输入不可读。
- §4.6 `audit_metrics()`（`:160-166`）：指标名集合 == 源码 `Record*` 首参字面量集合、type 一致、`LogMetric` 键序固定；属 `scripts/audit_invariants.py`。

**`doc/observability-contract.md`**

- §3 表（`:44-49`）：L2 = 「代码有埋点或定义，CI 取不到」；成员「`open_file_ms` / `track_switch_ms`、端到端 drift、契约漂移的跨版本记录」；CI 可见性「`metric=` 及两指标名 **0 匹配**；CI 只跑测试二进制 / ctest，不跑播放器生产链」。
- §3.1 标准措辞（`:51-57`）：「本节数值只作观测记录，**不作为失败门禁**；记录失败（素材缺失 / 命令异常 / 无输出）不得让 CI 失败，也不得被解读为判据通过。」并说明 `continue-on-error: true` 与 `|| true` 双保险都保留。
- §3.5（#104，`:83-99`）：`open_file_ms` / `track_switch_ms` 裁决为「**维持只记录，禁止拍板**；原写「先做 O2」，O2 已由 #106 裁为**不实现、维持 CI 不可见**」；「第 5 步的状态：本次未拍板任何阈值，故「生效前禁止」由暂时生效转为**永久生效**——不得写入断言、不得注册 `add_test` 分组、不得把观测 step 改成门禁」。反悔通道：若将来要设阈值，**另开一张新票**（不重开 #104）重走 §3.2 五步。
- §5 表（`:155-166`）：`initScanUs`（µs，只记录，L1）；`open_file_ms`（只记录，不可见 L2）；`track_switch_ms`（只记录，不可见 L2）；「`initScanUs` 与 `open_file_ms` **不是同一个量的两次测量**…规格禁止跨源相减、比较或互相换算」；2026-11-16 时点注记：`track_switch_ms` 在软取消后实测窗口改为「旧任务退役（只置取消位）→ 新任务 `start()` 返回」，指标名、单位、落点、CI 可见性不变。
- §5.1（2026-11-22 / #273 / #278，`:168-181`）：两个 gauge `datasource_open_handles` / `datasource_open_peak` 只记录、不设阈值、不可见（L2）；「两个量都是**进程级**口径」；「`1000` 条入列后 `datasource_open_peak == 1`、切歌窗口内 `datasource_open_handles <= 2`」；2026-11-25 追加：扫描窗口上界 `CHECK(FileSource::peakOpenHandleCount() <= 2)`，取数点不新增。
- §5.2 原文（2026-11-23，#285 / #290，`:183-197`）：
  - 「切歌重开经专用 IO 执行器（ADR 0020）后，等待窗口与收尾是两段，需要分开看。沿用 §5.1 模式：**不新增主表行、只加小节；只记录、不设阈值**（措辞按 §3.1）；`switch_open_ms` / `switch_open_pending_total` 与 `open_file_ms` / `track_switch_ms` 同属「代码已记录但 CI 不可见」（L2），O2 的既有裁决（不实现可见性）对它们同样适用。」（`:185`）
  - 表（`:187-190`）：`switch_open_ms`「IO 执行器 job 内单独计时：`acquire()` 进入 → 返回（**不含**等待窗口与 commit 收尾）；`Metrics::RecordTiming`，标签 `traceId` / 路径 / 下标」；`switch_open_pending_total`「`beginSwitch` 超窗（> 50 ms）时记 1，标签同上；控制面「有界等待生效了」的计数」。
  - 「**`track_switch_ms` 口径不变**：两阶段化后同步 commit 与 pending commit 共用同一收尾出口（`installSwitchTask`），取数窗口仍按上面 2026-11-16 时点注记的口径——「旧任务退役 → 新任务 `start()` 返回」。pending 路径上等待期不计入（已由 `switch_open_ms` 单独覆盖），两量相加不等于端到端切歌耗时，禁止跨量相减或换算（§5 既有规则）。」（`:192`）
  - 「**介质分类不做**：本图不实测（无网络盘 / 机械盘环境），分类只能依赖目标介质的现场数据——与前提矛盾。两个指标带路径标签，将来若需分类由日志面事后聚合，不新增运行时自适应逻辑。」（`:193`）
  - 「**等待期命令响应延迟不单独设指标**：控制面预算由线程模型保证（`kSwitchOpenWaitMs = 50` 是常量不是测量值），等待期内的命令在控制队列上照常排队执行，其延迟就是既有 WorkQueue 的延迟，不重复计量。」（`:194`）
  - 「**确定性判据（自动化）**：`FileSource::setOpenDelayForTest(uint32_t ms)` 注入慢 open——落在 `acquire()` 入口、拿锁**之前**（对生产开销严格为 0：原子读一个默认为 0 的静态值），进程级生效、默认 0、只在测试显式设置。`sdk_unit_tests` 的 `MusicPlayList Pending Switch` 组 8 例用它驱动 pending 路径：50 ms 等待窗与 300 ms 注入延迟两侧断言，判据不依赖真实慢盘。」（`:195`）
  - 「**真机慢盘判据（人工 / 待验证，验证环境 = 真机网盘或机械盘）**：切歌到出声 ≤ 300 ms 的预算在慢介质上**无自动化入口**（本机不实测，图内四裁之一）；登记为待验证，取证依赖真实慢盘上的 `switch_open_pending_total` 与日志时间戳，不作为门禁。」（`:196`）
  - 「**数值来源（预算，不是门禁）**：控制面 100 ms / 出声 300 ms 在 `doc/buffering-switching-spec.md` §5 与 ADR 0020 登记；`150 ms` 是 UI 迟滞常量（`doc/app-ui-spec.md` §2.7），**不与首播门槛 300 ms 复用同一常量**……」（`:197`）
- §8.3 O2（`:264-292`）：「O2 | 让 `open_file_ms` / `track_switch_ms` 在 CI 可见（可选，不新增耗时 gate）」；状态表（`:284`）「O2 | 已定义 | **已裁决不实现**（#106，已关闭）| §5 两条硬约束与「CI 只跑测试二进制 / ctest」互斥；#104 永久不设阈值后可见性无消费方。反悔须另开新票重审约束并重走 §3.2 五步」。
- 时点注记 2026-12-15（#549 / #554，`:356`）：§5 表落点行号更正；`metric=` 必打点 6 指标、字段集冻结、离线消费者 `scripts/metrics_report.py` 与 `audit_metrics()` 见 `doc/error-and-instrumentation-spec.md` §4；「`scripts/metrics_report.py` 只在离线运行、不接 CI（O2 维持「CI 不可见」）」。
- `doc/player-state-contract.md:351`：「指标标签归属分两类：`switch_open_ms` / `switch_open_pending_total` / `track_switch_ms` 携带**本次切歌开启的新 trace**；`open_file_ms` / `datasource_open_*` 携带**记录时刻的环境 trace**，与该曲是否被播放无关（…）。两类不得混作同一会话聚合。」

### 2.3 L2「只记录、CI 不可见」的具体含义

- 【事实】CI 只跑测试二进制 / ctest，不跑播放器生产链；`metric=` 由 `Metrics::LogMetric` 经 `LogMessage` 写入日志文件，不落 stdout；`.github/workflows/` 与 `scripts/`（除 `metrics_report.py` 自身与 `audit_invariants.py` 的字段序检查）对 `metric=` 无采集步骤（`grep -rn "metric=\|metrics_report" .github/workflows/ scripts/ cmake/` 只命中 `scripts/audit_invariants.py:724` 的键序常量与 `scripts/metrics_report.py` 本身）。`doc/observability-contract.md:48`、`:185`、`:284`、`:356-357`；`doc/error-and-instrumentation-spec.md:145-147`。
- 【事实】#104 裁决（`doc/observability-contract.md:83-97`）：L1/L2 一律只记录、不设数值阈值，且「生效前禁止」永久生效；#106 O2 裁决（`:284`）：不让 `open_file_ms` / `track_switch_ms` 在 CI 可见，`switch_open_ms` / `switch_open_pending_total` 同样适用（`doc/observability-contract.md:185`）。
- 【事实】六指标名是冻结清单，由 `scripts/audit_invariants.py` 的 `audit_metrics()` 作为 CI 硬门禁校验（`doc/error-and-instrumentation-spec.md:44`、`:160-166`；本机基线实测通过，见 §5.3）。
- 【事实】唯一现成取数工具是离线脚本 `scripts/metrics_report.py`（`doc/error-and-instrumentation-spec.md:145-158`）；不是 CI 入口，不设阈值、不输出 PASS/FAIL。

### 2.4 日志落点、格式与真机读数方法

- 【事实】路径：`Metrics::RecordTiming/RecordCount/RecordGauge` → `LogMetric()` 拼一行 `metric=...` → `LogMessage(SdkLogLevel::Info, "Metrics", oss.str())`（`sdk/Metrics.cpp:23-63`）→ `sdk::LogMessage` → `LogWrapper::getInstance()->log(INFO, safeTag, "%s", ...)`（`sdk/LogApi.cpp:72-82`）→ boost_log 同步 sink `file_sink`（`sdk/log/boost_log/LogWrapper.cpp:44`、`:105-109`、`:164-170`）。
- 【事实】日志行格式（`LogWrapper.cpp:119-125` formatter + `:69` tag 前缀）：`[YYYY-MM-DD HH:MM:SS.ffffff] [ThreadID] [Severity] - [<Tag>] <message>`；Severity 字母表 `I/W/E/F/D/V`（`:25-38`）；Metrics 行 `Tag = [Metrics]`。`auto_flush(true)`（`:109`）。文件名 `m_logDir + "/" + m_logFileName + "_%Y%m%d_%H%M%S_%5N.log"`（`:102`）；轮转大小默认 10 MiB、最多 20 个（`sdk/LogApi.h:12-13`、`LogApi.cpp:12-13`）。
- 【事实】日志目录：
  - app 主程序：`resolveLogDirectory()` 先试 `<exe目录>/log`，不可写才回落 `%LOCALAPPDATA%\SoundBridge\log`（`app/main.cpp:90-117`）；`MainWindow::mediaPlayerInit()` 在 Windows 用 `mAppDir + "/log"` 并在无注入端口时建目录、写 `PlayerConfig.logDirectory = mLogDir`（`app/mainwindow.cpp:1563-1590`）；`soundbridge::Player` 的实现把 `config.logDirectory` 传给 `InitializeLogging`（`sdk/player_impl.cpp:160-166`）。
  - 测试：`MusicPlayer` / `Player` 的 `logDir` 参数；`UnitTests` / `TestSdkSuite` 用 `./log` 或 `TempMediaDir` 等临时目录（如 `test_switch_pending.cpp:449` 用 `"./log"`，其余经 `addTrackSync` 直调 `MusicPlayList` 的用例根本不经过 `LogApi` 的目录初始化）。`sdk/test/log/` 是测试产物、被 `.gitignore:13` 忽略。
- 【事实】运行参数 / 开关：`app/main.cpp` 不解析任何日志命令行开关（`main()` 只把 `argc/argv` 交给 `QApplication`，`:166-175`）；`LogWrapper` 无 level 过滤 / `set_filter`；`sdk::LogApi` 的配置结构 `SdkLogConfig`（`sdk/LogApi.h:9-14`：`directory` / `filePrefix` / `singleFileSizeBytes` / `maxFileCount`）与公开 `soundbridge::LogConfig`（`sdk/include/soundbridge/logging.h:9-14`，同四字段）只控制落点与轮转，不提供「关闭日志」或「按级别过滤」的开关；若日志系统尚未初始化，`LogApi.cpp:36-46` 自动以 `./log`、前缀 `soundbridge` 初始化。结论：**运行期没有「打开指标日志」的开关——Info 级指标默认就写入日志文件**。
- 【事实】本机样本（2026-12-17 现场，均为 untracked 产物）：
  - `package/SoundBridge_portable/log/soundbridge_20261205_214006_00000.log`：`PYTHONUTF8=1 python scripts/metrics_report.py package/SoundBridge_portable/log --json` 退出码 0，输出 5 行指标聚合（`open_file_ms n=16 min=4 max=23`、`datasource_open_handles n=6 max=1.0`、`datasource_open_peak n=6 max=1.0`、`switch_open_ms n=5 min=0 max=0`、`track_switch_ms n=5 min=0 max=0`）；`switch_open_pending_total` 不在输出中（0 行；`grep -c "switch_open_pending_total" package/SoundBridge_portable/log/*.log` → 0）。该日志是 2026-12-05 的本机 app 现场日志，非真机慢盘。
  - `sdk/test/log/*.log`：`grep -h "switch_open_pending_total" sdk/test/log/*.log | wc -l` → 48 行，全部来自注入延迟用例（文件名含 `pendCommit` / `pendFail` / `pendStop` / `pendSup` / `pendSeat` / `pendEos` / `pendSkip` 等），样本行如
    `[2026-12-17 08:59:58.948068] [0x00006ae0] [I] - [Metrics] metric=switch_open_pending_total type=count value=1 unit=count index=1 file=C:\Users\25746\AppData\Local\Temp/sb_interaction_11276_pendCommit/t1.wav`（无 `traceId=` 字段是因为 `MusicPlayList` 直调用例未设 traceId，`Metrics.cpp:32-34` 空则省略）。
  - `sdk/test/log/unittest_11276_20261217_090003_00000.log:2438` 有 `switch_open_ms` 样本：`value=0 unit=ms index=1 file=http://127.0.0.1:49676/music.wav`（同样无 traceId）。
- 【建议】真机取证读数命令（供 HITL 任务票引用，不改任何代码）：
  - 全量指标按名聚合：`python scripts/metrics_report.py "<日志目录>" --json`（或 `--by traceId` 观察单次切歌；缺省按名聚合）。
  - 只筛切歌/open 指标：对日志目录 `grep -hE "metric=(switch_open_ms|switch_open_pending_total|track_switch_ms|datasource_open_handles|datasource_open_peak) " *.log`；再按 `traceId=` 对齐同一次切歌的三条记录（`trace start reason=...`、`putMusicPlayListCurBuf : ...`、`switch_open_ms`、`track_switch_ms` 都带同一 `traceId`）。
  - 用 `--all-fields` 保留每行原始字段（含 `file=` 到行尾的路径）逐一核对文件与下标。

### 2.5 当前是否有自动化取数入口

- 【事实】**没有**面向真机慢盘的自动化取数 / 判定入口：`doc/observability-contract.md:196` 明写「无自动化入口」「登记为待验证，取证依赖真实慢盘上的 `switch_open_pending_total` 与日志时间戳，不作为门禁」；CI 不跑播放器生产链、不采集 `metric=`（§2.3）。`scripts/metrics_report.py` 是人工离线聚合工具，不与 CI 或任何测试目标相连。
- 【事实】`sdk/test/unit/test_switch_pending.cpp` 的判据走的是 `FileSource::setOpenDelayForTest` 注入延迟，不读真实介质延迟；其 `switch_open_ms` 日志值由注入 sleep 决定（约等于注入毫秒数±截断），不能当介质数据。

---

## 3. 测试缝与行为证据

### 3.1 `FileSource::setOpenDelayForTest` 与同族注入缝

| 缝 | 声明 | 实现 | 生效点 | 默认 / 线程 / 复位 | 边界 |
|---|---|---|---|---|---|
| `setOpenDelayForTest(uint32_t ms)` | `sdk/extractor/FileSource.h:51`（注释 `:48-50`） | `sdk/extractor/FileSource.cpp:245-248` 写 `g_openDelayMs`（`release`） | `acquire()` 入口、**拿 `m_lock` 之前**：`if (openDelayMs > 0) sleep_for(ms)`（`:185-193`） | 静态 `std::atomic<uint32_t> g_openDelayMs(0)`（`:21`）；**进程级**，对所有线程的 `acquire()` 生效（包括 IO 执行器线程、以及任何直接调 `acquire()` 的线程；`release()` 不受影响）；测试用 RAII `ScopedOpenDelay` 析构归零（`test_switch_pending.cpp:27-33`） | 只影响 `acquire()`。不拖慢构造期探测（`FileSource` 构造不读 `g_openDelayMs`）；不影响 `readAt()`；在拿锁之前 sleep，所以不持锁阻塞其他读者（注释 `:187-188`） |
| `setProbeDelayForTest(uint32_t ms)` | `FileSource.h:56`（注释 `:53-55`） | `FileSource.cpp:250-253` 写 `g_probeDelayMs`（`:26`） | `FileSource` 构造体开头、拿 `m_lock` 之前（`:59-62`） | 默认 0；进程级；测试 `ScopedProbeDelay` 归零（`test_scan_thread.cpp:64-65`） | **只影响构造期探测**（播放任务复用既有对象只走 `acquire()`，不会被它拖慢） |
| `setReadDelayForTest(uint32_t ms)` | `FileSource.h:46`（注释 `:42-45`） | `FileSource.cpp:240-243` 写 `g_readDelayMs`（`:17`） | `readAt()` 内、持锁后，且仅 `size >= 4096`（`:292-295`） | 默认 0；读点落在解码线程，是对 AGENTS 规则「测试钩子绝不落解码线程」的**显式例外**（`FileSource.h:42-45`） | 制造稳态欠流用；不改变 `acquire()` / `openInternal()` |

【事实】`FileSource.h:35-40`：`openHandleCount()` / `peakOpenHandleCount()` 不是测试钩子而是生产 gauge 的同一对计数来源；只有 `resetHandleStatsForTest()` 是测试专用（`FileSource.cpp:234-238` 把峰值重置为当前句柄数而非清零）。

### 3.2 `sdk/test/unit/test_switch_pending.cpp` 现状

**计数（命令与输出）**

- `grep -c "TEST_CASE(" sdk/test/unit/test_switch_pending.cpp` → `9`（`MusicPlayList Pending Switch` 8 例：`:135`、`:177`、`:216`、`:250`、`:290`、`:324`、`:366`、`:393`；`MusicPlayer Pending Switch` 1 例：`:441`）。
- `grep -o 'CHECK(' ... | wc -l` → `66`；`grep -o 'REQUIRE(' ... | wc -l` → `75`；`grep -oE '(CHECK|REQUIRE|REQUIRE_MESSAGE)\(' ... | wc -l` → `141`（`REQUIRE_MESSAGE` 0 处）。
- `ScopedOpenDelay delay(...)`：9 处——`:153`、`:197`、`:233`、`:271`、`:308`、`:343`、`:382`、`:413` 为 `300` ms（8 处），`:458` 为 `400` ms（1 处）。
- 注册：`sdk/test/CMakeLists.txt:172` 把 `unit/test_switch_pending.cpp` 编入 `UnitTests`；`sdk_unit_tests` 目标 `-tse=BadInput…,StreamingBudget,"MusicPlayer Interactive Paths,PublicPlayer Interactive Paths"`（`sdk/test/CMakeLists.txt:230-239`，`-tse=` 在 `:239`），故本文件两个 suite 都跑在 `sdk_unit_tests` 内（`MusicPlayList Pending Switch` 与 `MusicPlayer Pending Switch` 均不在排除列表）。
- 变异注释：`:129-130`「能红变异：MusicPlayList::switchPending() 改成恒返回 false ⇒ 本套件 8 例 / 10 断言判红，消息 CHECK( false == true )（#357 res）。」

**逐例断言要点**

| 用例 | 注入延迟 | 验证的行为（断言要点） |
|---|---|---|
| `pending switch commits via the control queue and publishes selection once`（`:135-174`） | 300 ms | `nextSync()==true`、`switchPending()==true`；等待期 TC 计数不变、`currentTask()->trackUid` 仍是旧曲（`:154-160`）；之后恰好一次 TC 指向新曲、`switchPending()==false`、任务换成新 uid、settlement 恰好一次 `Committed(User)`（`:163-173`） |
| `pending open failure reports once and keeps the old task`（`:177-213`） | 300 ms | 入列后删除目标文件再切歌：`openFailureCount()==1`、`FileOpenFailed`、`index==1`、settlement `Failed(User)`、`switchPending()==false`、TC 计数不变、旧任务仍活（`:198-212`） |
| `stop cancels a pending switch and the late result is dropped`（`:216-247`） | 300 ms | `nextSync()` 后 `stopCurrentTask()`：`switchPending()==false`、settlement `Cancelled(User)`；等 500 ms 后 TC 不增、settlement 仍 1 次、`currentTask()==nullptr`（`:233-246`） |
| `a newer switch supersedes the pending one`（`:250-287`） | 300 ms | 连续 `nextSync()`（目标 t1）与 `setCurrentIndexSync(2)`（目标 t2）：执行器串行，被顶替者静默；最终 TC 指向 2、settlement 仅 1 次 `Committed`、无 open 失败（`:271-286`） |
| `removing the pending target cancels the switch`（`:290-320`） | 300 ms | `removeTrackSync(1)`：`switchPending()==false`、settlement `Cancelled`；500 ms 后 TC 不增、旧任务仍在（`:308-319`） |
| `cancelling a seat-replacement pending re-seats a new current track`（`:324-363`） | 300 ms | 删当前曲目转 pending（`CurrentReplaced`）再删补位目标：两次 settlement 依次 `Cancelled` / `Committed(SeatReplacement)`，最终任务为重新补位后的条目（`:343-362`） |
| `end-of-stream advance may go pending and stop cancels it`（`:366-389`） | 300 ms | `advanceToNextTrack()==true` 且转 pending；`stopCurrentTask()` 后 settlement `Cancelled(EndOfStream)`（`:382-388`） |
| `auto-skip continues from the next candidate after a pending failure`（`:393-434`） | 300 ms | 删 t1 后 `skipToNextPlayable()` 先对 t1 pending；失败后从 t2 续做并再 pending；最终 TC ≥2 且末项为 2、open 失败恰好 1 次（t1）、settlement 仅 1 次 `Committed(AutoSkip)`、任务 uid 为 t2（`:413-433`） |
| `play during a pending switch starts the committed track`（`MusicPlayer Pending Switch`，`:441-471`） | 400 ms | 经 `MusicPlayer`：`next()` 后立刻 `play()`，commit 后 TC 指向新曲并进入 `PlayingState`，200 ms 后仍 `Playing`、`error_count==0`（`:458-470`） |

**能证明什么、不能证明什么**

- 【事实】能证明：50 ms 窗超时后走 pending 分支的行为正确性——不提前发布、旧任务不被退役、迟到结果被代际/守卫丢弃、stop/删目标/清空作废、新意图顶替、补位重排、EOS/auto-skip 失败续做、等待期 `play` 意图延后兑现、`switchPending()` 门闩。这些用例在 `sdk_unit_tests` 内运行、由注入 sleep 制造确定性延迟。
- 【事实】**不能**作为真机慢盘延迟证据：注入是固定 `sleep_for(ms)`，`switch_open_ms` 日志值≈注入值（300/400 ms 级）与介质无关；没有真实 SMB/NFS/机械盘的 open 阻塞；也没有测量「切歌到出声」（测试里没有声卡出声、日志没有设备首写时间戳）。
- 【事实】本文件**没有**注入 1–49 ms 的「窗内同步 commit」用例；窗内路径由未注入延迟的其他套件覆盖（如 `test_playlist.cpp` 的切歌 / 句柄循环 `:806-837`，`test_playlist_advance.cpp` 的 `advanceToNextTrack` / `skipToNextPlayable`）。
- 【事实】`doc/observability-contract.md:195` 的「50 ms 等待窗与 300 ms 注入延迟两侧断言」对应的是「SSD 默认 0 延迟的同步路径 + 300 ms 注入的 pending 路径」两侧；本文件内注入值只有 300/400 ms（见上）。
- 【事实】`doc/test-integrity-spec.md:245` 把本文件记为「9 例、0 痕迹」（指尚无变异实测记录），列入「触碰即补」；`:88-90` 将 `:148/161/164`、`:277/280`、`:350` 三处断言形态冻结为无害。
- 【事实】相关但不在本文件的行为判据：`sdk/test/unit/test_playlist.cpp:791-808`「probing a thousand tracks keeps the handle budget at one」（`TEST_CASE` 在 `:791`；`peakOpenHandleCount() == 1`、`openHandleCount() == 0`）；`:812-859`「switching keeps at most two handles and replay never closes the live one」（`TEST_CASE` 在 `:812`；50 轮 `setCurrentIndexSync` 后 `peakOpenHandleCount() <= 2`、`openHandleCount() <= 2`，重播同曲后 `openHandleCount() == 1`，`stopCurrentTask()` 后 `== 0`）；`sdk/test/unit/test_scan_thread.cpp:266-292`（扫描期 `peak == 1`；扫描线程 + 控制线程并发时 `peak <= 2`）；`sdk/test/unit/test_playlist_advance.cpp` 含 19 例（`doc/test-integrity-spec.md:245`），其中 `advanceToNextTrack()` / `skipToNextPlayable()` 在 open 超 50 ms 时按 Pending 返回 true（`doc/test-integrity-spec.md:75` 的 S3 记录）。
- 【事实】`sdk/test/unit/test_switch_pending.cpp` 之外，`sdk/test` 下没有其它测试引用 `switchPending()` 或 `setOpenDelayForTest`（`grep -rn "switchPending" sdk/test --include=*.cpp --include=*.hpp` 排除本文件后 0 命中；`setOpenDelayForTest` 仅 `test_switch_pending.cpp:29-30` 使用）。

### 3.3 本机可用的构建与运行方式（供 HITL 取证步骤引用）

【事实】现有构建目录（`build/CMakeCache.txt`、`build-rel/CMakeCache.txt`）：

| 目录 | 构建类型 / 生成器 | 工具链缓存 | 关键产物（mtime） |
|---|---|---|---|
| `build/` | `Debug`，`MinGW Makefiles`（`CMAKE_MAKE_PROGRAM=D:/Qt/Tools/mingw730_64/bin/mingw32-make.exe`） | MinGW730 + Boost 1.81 静态库（`build/CMakeCache.txt:114`、`:211`、`:643`、`:83-89`） | `build/app/SoundBridge.exe`（61,884,359 B，2026-12-17 10:21）、`build/sdk/test/UnitTests.exe`（2026-12-17 10:21）、`build/sdk/libsdk.a` |
| `build-rel/` | `Release`，`MinGW Makefiles` | 同上 | `build-rel/app/SoundBridge.exe`（2026-12-05 14:38）、`build-rel/app/AppUiTests.exe`（2026-12-04 22:16）、`build-rel/sdk/test/UnitTests.exe`（2026-12-03 00:58）——比 HEAD（2026-12-17 10:45）旧，取证前需重新构建或用 Debug 版 |

- 【事实】`cd build && ctest -N` 输出 18 行，列出 15 个目标：`sdk_core_tests`、`sdk_resample_tests`、`sdk_decode_tests`、`sdk_player_tests`、`sdk_extractor_iso_tests`、`sdk_media_smoke`、`sdk_extractor_spec_tests`、`sdk_unit_tests`、`sdk_badinput_rejection_tests`、`sdk_badinput_frames_tests`、`sdk_badinput_duration_tests`、`sdk_badinput_tags_tests`、`sdk_streaming_tests`、`sdk_interaction_tests`、`sdk_app_ui_tests`；末尾 `Total Tests: 15`。
- 【事实】`build/app/log/` 有历史 app 日志（如 `soundbridge_20261212_131353_00037.log` 等）；`build-rel/app/log/` 亦有；测试日志在 `sdk/test/log/`。
- 【事实】本次研究**没有**构建或运行任何播放器/测试（仅运行了只读的 `ctest -N`、`scripts/audit_invariants.py`、`scripts/metrics_report.py` 与硬件查询）。

【建议】HITL 取证时的最小运行步骤（只描述操作，不改代码）：
1. 在目标机上准备并记录介质（见 §4.2），把待测曲目放入该介质上的目录，用 `build/`（Debug，较新）或先重新构建的 `build-rel/` 的 `SoundBridge.exe` 启动；启动后确认日志目录（优先 `<exe>/log`，不可写则 `%LOCALAPPDATA%\SoundBridge\log`，`app/main.cpp:92-106`）与启动行 `SoundBridge <ver> starting (...)`（`:124-126`）。
2. 应用内添加该介质目录（`addMusicDir`）并等待扫描完成；先 `play()` 播第一首，再按预定序列执行「下一首 / 上一首 / 选中某首」动作（UI 按钮或列表点击）。
3. 每次动作后记录墙钟时间与动作序号（可选：同时用秒表/录音记录「按下到听到新曲人声」的体感时间，见 §4.3 局限）；重复 N 次（样本数由任务票定，本快照不设数值阈值）。
4. 结束/退出应用后，从日志目录收集 `soundbridge_*.log`，用 §2.4 的命令聚合；按 `traceId=` 或时间戳逐条对照。

---

## 4. 真机慢盘取证清单（供后续 HITL 任务票使用）

### 4.1 本机边界（现场实测）

【事实】2026-12-17 本机探测（PowerShell `Get-PhysicalDisk` / `Get-Volume` / `Get-PSDrive -PSProvider FileSystem`）输出：

- 物理盘 2 块：`NVMe KINGSTON OM8PDP3512B-AA1`（`MediaType=SSD`、`BusType=RAID`、`Size=512110190592`）、`NVMe WDC PC SN530 SDBPNPZ-512G-1114`（`MediaType=SSD`、`BusType=RAID`、`Size=512110190592`）。
- 卷 3 个：C: / D: / E:，全部 `FileSystem=NTFS`、`DriveType=Fixed`（大小 214,137,364,480 / 512,108,785,664 / 297,026,260,992）。
- `Get-PSDrive -PSProvider FileSystem` 只列 C / D / E，**无映射网络盘**；`Get-PhysicalDisk` 无 HDD / USB / 外接盘。
- 与票面/地图 #595 的前提一致：本机只有两块 NVMe SSD，无网络盘 / 机械盘。ADR 0020 决策 6 理由 1 已登记「本图四裁之一是「不在本机实测」（两块 NVMe、无网络盘）」（`docs/adr/0020-switch-open-bounded-wait.md:75`）。

【建议】任务票中的「人员 / 环境限制」写法要点（基于上述事实，只给模板，不是决定）：
- 执行人须具备可写/可读的 SMB 或 NFS 共享（或可挂载的真实机械硬盘），并能记录共享协议、服务端/挂载参数与链路（局域网/无线/VPN 等，若可获取）。
- 若沿用本机，只能产出「NVMe SSD 快路径无 pending」的对照数据，不能命中反悔条件；任务票应把「真机慢介质环境」列为前置条件，并把「由谁提供环境 / 环境不可得时的处置」留给主会话或用户裁决。
- 不要用 `FileSource::setOpenDelayForTest` 或任何注入延迟冒充真机测量（`doc/observability-contract.md:195-196` 已区分自动判据与真机待验证项）。

### 4.2 要记录的操作与字段

【建议】字段清单（每条都是任务票要求执行人记录的最小集；不预设通过/失败阈值）：

| 类别 | 字段 | 说明 / 为什么需要 |
|---|---|---|
| 介质与环境 | 介质类型（网络盘 SMB / NFS，或机械硬盘 HDD，型号/转速若有） | 判定反悔条件②要求「验证环境 = 真机网盘 / 机械盘」（`doc/observability-contract.md:196`） |
| | 共享协议与版本 / 挂载方式（UNC 路径或盘符、SMB 版本、NFS 版本与 `hard`/`soft`、`timeo`/`retrans` 或 `echo_interval` 等；Windows 可记 `SessTimeout` 实际值） | §1.1/`docs/research/switch-open-blocking-facts.md` 已证明阻塞上限由挂载/注册表层决定；不记录就无法解释单次耗时 |
| | OS 版本与内核 / 构建类型（Debug / Release）、SoundBridge 版本（`VERSION` 与日志启动行） | 日志格式与可复现性 |
| | 链路 / 电源状态（局域网/无线、机械盘是否处于待机后冷启动、是否首次访问） | 区分冷/热路径 |
| 样本 | 曲目文件格式（容器 + 编解码）、大小（字节或 MB）、时长 | 读头成本与文件大小相关；`file=` 标签只给路径不给大小 |
| | 样本数与每样本切歌次数、动作类型（下一首 / 上一首 / 选中某首 / 自动跳轨若有） | 计数与分布的可解释性；样本量由任务票定，本快照不设数值 |
| | 冷 / 热缓存状态（首次访问 vs 再次访问；例如重新登录/重挂载/重启后第一次，或连续第二次） | 网络盘与机械盘冷热差异大 |
| 日志证据 | `switch_open_ms` 每次的值（`metrics_report.py --json` 的 n/min/median/max；或 `--all-fields` 逐条） | 直接量 `acquire()` 在介质上的耗时（不含等待窗与 commit） |
| | `switch_open_pending_total` 的总和（count 行数 / `sum`） | 反悔条件①的直接计数输入；「常态化」无阈值，需结合动作总数与主观反馈判断 |
| | `track_switch_ms` 每次的值（n/min/median/max） | 收尾开销（退役→新任务接管）；**不能**与 `switch_open_ms` 相加当成端到端耗时（`doc/observability-contract.md:192`） |
| | `datasource_open_handles` / `datasource_open_peak` | 确认切歌窗口句柄预算观测值（是否 ≤ 2；观察值，不是本图门禁） |
| | 同一次切歌的 `traceId` 及对应日志行时间戳（`trace start reason=...`、`putMusicPlayListCurBuf : ...`、`switch_open_ms`、`track_switch_ms`、错误行如有） | 日志时间戳推算见 §4.3 |
| 用户可感知 | 是否出现 `SWITCHING` 文案（UI 150 ms 迟滞，`doc/app-ui-spec.md:198`）；操作者主观体感（换歌延迟是否明显）；若可测，人工秒表/录音的「按下到听到新曲」耗时 | 反悔条件①的「伴随用户可感知的换歌延迟反馈」与②的「不可接受」都含人工判断 |

### 4.3 从日志时间戳推算「切歌到出声」的方法与局限

【事实】现有日志中与一次切歌相关、**带时间戳**的行（均在控制队列或 IO 执行器线程写入同一日志文件，线程号在日志 `[ThreadID]` 字段）：

1. 控制命令入口：`_next` / `_previous` / `_setCurrentIndex` 第一行 `LOG_INFO(LOG_TAG, "%s", __func__)` → 日志消息为 `next` / `previous` / `setIndex`（`MusicPlayer.cpp:628-631`、`:651-654`、`:673-676`）；随后 `beginSegmentSwitch(reason)` → `bumpTraceId(reason)` 记 `trace start reason=next`（或 `previous` / `setIndex`）并刷新 `traceId`（`:806-810`、`:1404-1410`）。注意这两行发生在 `WorkQueue` 实际执行命令时，不是 UI 按键瞬间。
2. IO 执行器：`switch_open_ms` 行由 IO 线程在 `SourceLease` 返回后写（`MusicPlayList.cpp:1633-1634`），其时间戳 = open 返回时刻；`switch_open_pending_total` 行由控制线程在 50 ms 等待窗超时后写（`:1668-1669`），其时间戳 ≈ 命令开始等待 + 50 ms。
3. commit：`track_switch_ms` 行在新任务接管后写（`:1573-1575`）；`putMusicPlayListCurBuf : <index>(<fileName>)` 行在 `publishSelection` → `putMusicPlayListCurBuf()` 中写（`MusicPlayer.cpp:1139-1146`；`MusicPlayList.cpp:1775`），时间戳 ≈ 选中项切换（TC）发出时刻。
4. 之后 `endSegmentSwitch` / `onPendingSwitchSettled(Committed)` 可能调用 `_play()`（`MusicPlayer.cpp:1227`），其第一行 `LOG_INFO(LOG_TAG, "%s", __func__)` 为 `_play`（`:480-482`）；再经设备 open/start（无日志、无计时，见 `docs/research/error-instrumentation-inventory.md:118` 与源码核对 `MusicPlayer.cpp:518`、`:533` 无日志）、首播 `prefill` 等待（`_play()` 在 `MusicPlayer.cpp:526` 调用 `waitForPrefill`；目标字节数按 `:828-836` 的 `kPrefillMs = 150` 折算，实际等待上限 300 ms 在 `:868-872`）、消费线程启动（`Consumer thread started, taskID=...`，`:1126`）。

【推断】可用的日志推算方式：
- **`switch_open_ms` 的直接读数**就是 `acquire()` 耗时，无需用时间戳相减。
- **pending 判定**：`switch_open_pending_total` 行存在 ⇔ 该次切歌的 `runBounded` 等待超过 50 ms；同 `traceId` 下可对上 `switch_open_ms` 的实测值。
- **近似的「命令开始 → TC 发出」**：用同一 `traceId` 的 `trace start reason=next` 行时间戳到 `putMusicPlayListCurBuf` 行时间戳之差，可覆盖「begin（含最多 50 ms 等待，若是 pending 则等于 open 返回 + 回投队列延迟）→ commit → 发布」。但两端都可能受 `WorkQueue` 排队影响。
- **不能**从现有日志直接得到「切歌到出声」：生产日志中没有任何「设备首次写出 PCM / 用户耳朵听到」的时间戳；`track_switch_ms` 只到新任务接管，`_play` 里设备 open/start 与首播 prefill 都没有计时或日志。任何把 `track_switch_ms`、`switch_open_ms` 相加或与 300 ms 比较得出的「切歌到出声」都属于跨量换算，`doc/observability-contract.md:192` 明令「两量相加不等于端到端切歌耗时，禁止跨量相减或换算（§5 既有规则）」。

【建议】若任务票需要「切歌到出声」证据：只能由人工在真机上用秒表 / 录屏 / 录音等外部计时方式记录（同时保留日志里的对应 `traceId` 与时间戳做参照），并在任务票中写明这是人工测量、非日志直出字段。

### 4.4 「反悔条件命中」如何认定（原文与可判定性）

【事实】ADR 0020 决策 6 原文（`docs/adr/0020-switch-open-bounded-wait.md:80-85`）：
- 「**反悔条件**（出现其一即重开新票，不在本 ADR 上打补丁）：」
- ①「`switch_open_pending_total` 在真实用户环境**常态化**出现（不设数值比例阈值——沿用 #104「不设数值阈值」的永久口径），且伴随用户可感知的换歌延迟反馈；」
- ②「真机慢盘上实测「切歌到出声 > 300 ms」且不可接受（验证环境 = 真机网盘 / 机械盘，见 `doc/observability-contract.md` §5.2 的待验证条目）。」
- 命中后「届时需一并重新裁决：槽位形态（单槽 / 双向双槽）、槽内容物（`SourceLease` + uid）、触发点、失效规则、失败是否静默、`datasource_open_peak` 判据的「稳态 / 切歌窗口」拆分。**不预裁**」。

【事实】可判定性边界：
- 可由日志可靠读出的：`switch_open_ms` 分布（每次 acquire 耗时，整数 ms）、`switch_open_pending_total` 计数（每次超 50 ms 等待窗 +1）、`track_switch_ms` 分布（收尾窗口）、对应 `traceId` / 路径 / index、两个句柄 gauge。
- 只能由人工判断 / 外部计时的：是否「常态化」（未设数值阈值，只能由样本频次 + 用户反馈综合裁定）；是否「用户可感知」/「不可接受」；「切歌到出声」是否 > 300 ms（现有日志无设备出声时间戳，只能人工计时或体感）。
- 不得凭空编造的：本机没有任何真机慢盘数值；`setOpenDelayForTest` 注入值不是介质数据；本快照不对「是否会命中反悔条件」作结论。

---

## 5. 若将来立项预取的已知影响面（只列事实，不代裁）

### 5.1 句柄模型与预算

- 【事实】租约对象：`SourceLease` 构造 `acquire()`、析构 `release()`（`sdk/extractor/DataSource.hpp:205-270`）；`PlaybackTask` 的成员声明序固定为 `owner`（最前）→ `lease` → `ring` → `decoder`（最后），另有 `trackUid` 最后（`sdk/MusicPlayList.h:128-155`）。`doc/streaming-playback-spec.md:122-127` 与 `doc/buffering-switching-spec.md:145-150` 把「关闭晚于 join」写成由声明顺序保证的结构性不变量。
- 【事实】当前句柄持有者：「当前任务 + 退役保活」≤ 2（`docs/adr/0020-switch-open-bounded-wait.md:76`；`doc/streaming-playback-spec.md:138`「本节租约模型的持有者维持两个（当前任务 + 退役保活任务），**不引入预取槽**——句柄预算推理、`datasource_open_peak` 判据（`<= 2`）与本节的计数语义全部不变」）。
- 【事实】句柄计数与判据：
  - `FileSource` 的 `g_openHandles` / `g_peakHandles` 在 `openInternal()` 成功时 +1、`closeInternal()` 时 -1（`sdk/extractor/FileSource.cpp:130-135`、`:139-155`）；`acquire()` 只在 `m_openRefs` 0→1 时真正打开（`:196-203`）。
  - `doc/observability-contract.md:180`：「判据可断言的部分：`1000` 条入列后 `datasource_open_peak == 1`、切歌窗口内 `datasource_open_handles <= 2`」；`:181` 追加扫描窗口上界 `CHECK(FileSource::peakOpenHandleCount() <= 2)`。
  - 测试落点：`sdk/test/unit/test_playlist.cpp:806`（`peak == 1`）、`:836-837`（切歌循环后 `peak <= 2`、`openHandleCount() <= 2`）、`:807` / `:830`（`openHandleCount() == 0`）；`sdk/test/unit/test_scan_thread.cpp:266`（`peak == 1`）、`:291`（扫描并发窗口 `peak <= 2`）。
  - 两个 gauge 只记录、不设阈值、CI 不可见（L2；`doc/observability-contract.md:170-181`），但同一计数被测试直接读取断言（`FileSource::openHandleCount()` / `peakOpenHandleCount()`）。
- 【事实】`FileSource::acquire()` 的 `m_openRefs` 在 `0 → 1` 才 `_wfopen` / `ifstream::open` 并重求 `m_length`（`FileSource.cpp:196-202`）；同一 `MusicProperties` 被两个任务先后持有会使计数为 2（`doc/streaming-playback-spec.md:126`）。

### 5.2 ADR 0020 决策 6 列出的待重裁项（原文 + 涉及文件）

【事实】原文（`docs/adr/0020-switch-open-bounded-wait.md:85`）：「届时需一并重新裁决：槽位形态（单槽 / 双向双槽）、槽内容物（`SourceLease` + uid）、触发点、失效规则、失败是否静默、`datasource_open_peak` 判据的「稳态 / 切歌窗口」拆分。**不预裁**——时机未到的预裁会成为无人验证的规格。」；另 `:82` 写反悔条件①「不设数值比例阈值——沿用 #104「不设数值阈值」的永久口径」。

【事实】与这些条目相邻的现状落点（只列位置，不含建议）：
- 切歌意图入口：`nextSync()` / `previousSync()` / `setCurrentIndexSync()`（`MusicPlayList.cpp:464-490`）与 `advanceToNextTrack()` / `skipToNextPlayable()`（`:498-554`）、`selectSeatReplacement()`（`:574-580`）、`selectTrack()`（`:1351-1372`）、`tryCandidates()` / `tryRandomCandidates()`（`:710-741`、`:680-703`）。
- 失效 / 作废点：`stopCurrentTask()`（`:1429`）、`clearPlaylistSync()`（`:1275`）、`removeTrackSync()`（`:1220-1223`）、`moveTrackSync()` / `setPlaylistOrderSync()`（`:1295-1349`，当前不改 pending guard，仅重排）、`~MusicPlayList()`（`:338`）、`beginSwitch()` 顶替旧 pending（`:1598-1599`）、`commitSwitch()` 的 uid/指针守卫（`:1697-1704`）、`onSwitchOpenCompleted()` 的 pending/代际守卫（`:1713-1715`）。
- 失败上报：`reportPlaybackOpenFailure()`（`:1821-1843`）；`settlePendingFailure()`（`:1742-1764`）；`onPendingSwitchSettled` 播放器侧（`MusicPlayer.cpp:1207-1255`）。
- 观测与判据：`doc/observability-contract.md` §5.1（`:168-181`）、§5.2（`:183-197`）、§3.5（`:83-99`）、§8.3 O2（`:271`、`:284`）；`doc/error-and-instrumentation-spec.md` §4.1（`:97-109`）、§4.6（`:160-166`）；`doc/streaming-playback-spec.md` §4.5（`:122-150`）；`doc/buffering-switching-spec.md` §5.1（`:143-166`）；`doc/player-state-contract.md` §4.1（`:172-203`）；`doc/app-ui-spec.md` §2.7（`:191-207`）。
- 代码：`sdk/MusicPlayList.h` / `.cpp`、`sdk/SwitchOpenExecutor.h` / `.cpp`、`sdk/extractor/FileSource.h` / `.cpp`、`sdk/extractor/DataSource.hpp`、`sdk/Metrics.h` / `.cpp`；测试：`sdk/test/unit/test_switch_pending.cpp`、`test_playlist.cpp`、`test_playlist_advance.cpp`、`test_scan_thread.cpp`；构建注册 `sdk/test/CMakeLists.txt:172`。

### 5.3 公开面 / 硬不变量（不能漂移的约束清单）

【事实】`doc/error-and-instrumentation-spec.md:213`：「判据 **115**（自动 102 / 半自动 10 / 人工 3）· 锚点 **39** · `PlayerCommandPort` **22** · `SOUNDBRIDGE_ABI_VERSION` **2** · `AppUiPorts` 4 字段 · ctest **15** 目标 · 坏输入 **55 例 / 400 断言** · 工厂注册表 19 / 扫描白名单 18 / 覆盖度矩阵 24 行 × 18 扩展名。」

【事实】基线实测（命令：`PYTHONUTF8=1 python scripts/audit_invariants.py`；输出保存为 `.workbuddy/tmp/wayfinder-chart-20261217/a-research/audit_invariants.txt`，39 行，退出码 0，末行「全部一致」）：
- 判据 id 唯一 115、计数 115 = 102/10/3（输出第 3–10 行）；
- 锚点 39（第 11 行）；`PlayerCommandPort` 22（第 12 行）；`SOUNDBRIDGE_ABI_VERSION: 2`（第 13 行，对照 `sdk/include/soundbridge/version.h:9`）；`AppUiPorts` 4（第 15 行）；
- 工厂注册表扩展名 19 / `defaultExtractorMap` 18 / 覆盖度矩阵 24 行 × 18 扩展名（第 16–21 行）；
- 指标名集合 == 规格必打点清单 6、type 一致、`LogMetric` 字段序（第 35–37 行）。
- `doc/error-and-instrumentation-spec.md:44`：静态不变量审计已是 CI 硬门禁（`sdk-coverage.yml` / `sdk-windows.yml` 各跑 `--ctest`；`invariants.yml` 跑不带 `--ctest` 的版本；Windows 需 `PYTHONUTF8=1`）。
- `AGENTS.md:103-107`（NOTES）：分支保护只把 `invariants` 设为 required；`audit_ctest_properties()` 校验 15 个目标的 `TIMEOUT` 与 `SB_MEDIA_DIR=` / `sdk_app_ui_tests` 环境；根 `CMakeLists.txt` 对首方目标 `-Werror -Wextra`。
- `SOUNDBRIDGE_ABI_VERSION` 定义：`sdk/include/soundbridge/version.h:9` `#define SOUNDBRIDGE_ABI_VERSION 2`。
- ctest 目标 15：`cd build && ctest -N` 实测 15 个（见 §3.3）。
- 观测口径的永久约束：`doc/observability-contract.md:83-99`（#104 不设数值阈值，第 5 步永久生效）、`:284`（O2 不实现 CI 可见性）；`doc/error-and-instrumentation-spec.md:119`（补失败耗时等须另开新票）、`:109`（新增指标名须先在 §4.1 表加行）。

### 5.4 其它与「若立项预取」直接相邻的既有条款（只列原文位置）

- `doc/streaming-playback-spec.md:138`：不预取注记（持有者维持两个；`datasource_open_peak` 判据 `<= 2` 与计数语义全部不变；测试缝指向 §5.2）。
- `doc/buffering-switching-spec.md:164`：「不预取（2026-11-23，#288）：等待期句柄预算维持「当前 + 退役保活」≤ 2，**不引入预取槽**……出声延迟的可感知代价由 UI 层 `SWITCHING` 文案兜底（`doc/app-ui-spec.md` §2.7），不是静默。」
- `doc/buffering-switching-spec.md:165`：双预算原文：「控制面响应 **≤ 100 ms**——`stop` / `pause` / `seek` 在 in-flight open 期间最坏 50 ms（等待窗口）+ 控制队列既有延迟内生效，是硬保证，由线程模型（ADR 0020）结构性成立；切歌到出声 **≤ 300 ms**——允许超窗（慢介质上等待 open 不可取消，#286），但超窗必须可见（`SWITCHING`，150 ms 迟滞），且旧曲继续出声不是静默。两者**不是同一常量的复用**，也**不与 §2 的首播门槛 300 ms（`prefillMs` 等待上限）共用语义**——首播是 `start()` 到设备首写，切歌出声含重开与收尾。数值可断言性见 `doc/observability-contract.md` §5.2；真机慢盘的出声预算属待验证条目。」
- `doc/app-ui-spec.md:191-207`（§2.7）：`SWITCHING` 文案；「切歌命令（下一首 / 上一首 / 选中）提交起计时，> **150 ms** 未收到换曲结果才上屏」；成功撤回以 `onTrackChanged` 到达为准；判据 `UI-S9` / `UI-S10`（`app/tests/AppUiTests.cpp:645`、`:683`；实现 `app/mainwindow.cpp:242`、`:1007`、`:1027`）；`doc/app-ui-spec.md:1462` 的冒烟步骤 21「本机 SSD 上连续点下一首数次全程不出现 `SWITCHING`」，`:1488` 注明慢盘路径不在本机可验、属待验证。
- `doc/observability-contract.md:78`（ADR 0020 决策 6 理由 4）：运行时自适应介质分类不做（「两个指标带路径标签，将来若需分类由日志面事后聚合，不新增运行时自适应逻辑」在 `doc/observability-contract.md:193`）。

---

## 6. 未验证 / 待核清单

1. 【事实】本机无网络盘 / 机械盘：切歌 `open()` 在 SMB / NFS / 机械盘上的真实延迟、`switch_open_pending_total` 在真实用户环境是否常态化、真机「切歌到出声」是否 > 300 ms —— **全部未测**（无任何本机或 CI 数据；本快照不编造数值）。
2. 【事实】「切歌到出声」在生产日志中没有直接时间戳（无设备首次写出 PCM 的日志/指标；`docs/research/error-instrumentation-inventory.md:118` 记录设备 open/start 零埋点，源码核对一致）；只能人工计时或体感。
3. 【事实】`docs/research/switch-open-blocking-facts.md` 自身列出的三项未验证（SYN 重传默认次数、离线映射盘是否与 UNC 同链、`pthread_cancel` 对 `TASK_KILLABLE` 的实际行为）在本次研究未重查，沿用其归档注记（`docs/adr/0020-switch-open-bounded-wait.md:119`）。
4. 【事实】`docs/research/error-instrumentation-inventory.md:110` 的「g3log」措辞与现行构建（Boost.Log / `sdk/log/boost_log`）冲突，以源码与 `build/CMakeCache.txt` 为准；该快照其余关于指标行数与标签的统计只代表其 2026-12-14 时点。
5. 【事实】`#345` 在本仓库文本中无直接引用；其在 `test_switch_pending.cpp` 上的可追溯影响只能通过 `doc/test-integrity-spec.md` 与 `#357`（提交 `f1d7975e2`）间接核对（见 §1.5）。
6. 【推断】`SwitchOpenExecutor::shutdown()` 会把**尚未执行**的排队 job 直接标记 `finished = true` 并唤醒等待方（`SwitchOpenExecutor.cpp:77-84`），使 `runBounded` 返回 `Completed` 而非 `Stopped`；在 `beginSwitch()` 侧该 job 从未写入 `lease`，因此走 `state->lease == nullptr → reportPlaybackOpenFailure(UNKNOWN_ERROR)`（`MusicPlayList.cpp:1653-1657`）。这只在析构竞态下可能发生（`~MusicPlayList` 与 `beginSwitch` 并发），本快照只记录现状语义，不判定是否缺陷。

---

## 7. 附录：复算命令与产物

以下命令均在本机仓库根 `D:/workspace/SoundBridge` 执行（Git Bash / Windows；`.workbuddy/tmp/wayfinder-chart-20261217/a-research/` 为产物目录，被 `.gitignore:17` 忽略）；`gh` / `curl` 均前置 `HTTP_PROXY= HTTPS_PROXY=`。

| # | 命令 | 输出 / 行数 |
|---|---|---|
| P1 | `git rev-parse HEAD`；`git status --porcelain \| wc -l` | `9621403e616e5f09608184f65b1c5396b58a3583`；`0` |
| P2 | `git ls-files \| wc -l`；`git ls-files sdk/3rdparty \| wc -l` | `85115`；`84717` |
| P3 | `cd build && ctest -N 2>&1 \| wc -l`（并看末尾） | `18` 行；末尾 `Total Tests: 15`，列出 15 个 `sdk_*` 目标 |
| P4 | `grep -c "TEST_CASE(" sdk/test/unit/test_switch_pending.cpp` | `9` |
| P5 | `grep -o 'CHECK(' sdk/test/unit/test_switch_pending.cpp \| wc -l`；`grep -o 'REQUIRE(' ... \| wc -l`；`grep -oE '(CHECK\|REQUIRE\|REQUIRE_MESSAGE)\(' ... \| wc -l` | `66`；`75`；`141` |
| P6 | `grep -c 'ScopedOpenDelay delay(300)' ...`；`grep -c 'ScopedOpenDelay delay(400)' ...` | `8`；`1` |
| P7 | `awk '/TEST_SUITE\(/{s=$0} /TEST_CASE\(/{c[s]++} END{for(k in c) print c[k], k}' sdk/test/unit/test_switch_pending.cpp` | `8 TEST_SUITE("MusicPlayList Pending Switch")`；`1 TEST_SUITE("MusicPlayer Pending Switch")` |
| P8 | `PYTHONUTF8=1 python scripts/audit_invariants.py > .workbuddy/tmp/wayfinder-chart-20261217/a-research/audit_invariants.txt 2>&1; echo $?` | 退出码 `0`；文件 39 行，末行「全部一致」（§5.3） |
| P9 | `PYTHONUTF8=1 python scripts/metrics_report.py package/SoundBridge_portable/log --json > .workbuddy/tmp/.../metrics_report_package.json` | 退出码 `0`；单行 JSON，5 个指标名（无 `switch_open_pending_total`）：`open_file_ms n=16`、`datasource_open_handles n=6`、`datasource_open_peak n=6`、`switch_open_ms n=5`（min/median/max=0）、`track_switch_ms n=5`（全 0） |
| P10 | `grep -c "switch_open_pending_total" package/SoundBridge_portable/log/*.log` | `0`（退出码 1，0 匹配） |
| P11 | `grep -h "switch_open_pending_total" sdk/test/log/*.log \| wc -l` | `48`（全部来自注入延迟用例日志） |
| P12 | `grep -rn "setOpenDelayForTest\|setProbeDelayForTest\|setReadDelayForTest" sdk app --include=*.cpp --include=*.h --include=*.hpp \| grep -v "sdk/test/log"` | 声明 3 处、实现 3 处、测试使用：`test_player_integration.cpp:122-123`（read）、`test_scan_thread.cpp:64-65`（probe）、`test_switch_pending.cpp:29-30`（open） |
| P13 | `grep -rn "prefetch\|预取\|预开\|m_switching"` 于 `sdk/MusicPlayList.*` / `sdk/MusicPlayer.*` | 预取/预开 0 命中；`m_switching` 见 `MusicPlayer.cpp` |
| P14 | `grep -rn "metric=\|metrics_report" .github/workflows/ scripts/ cmake/`（排除 `metrics_report.py` 自身与 `.pyc`） | 仅 `scripts/audit_invariants.py:724` 的字段序键列表；CI workflow 无 `metric=` 采集 |
| P15 | `git log --oneline -- sdk/test/unit/test_switch_pending.cpp` | `f1d7975e2`、`e5fdb7582` 两行 |
| P16 | PowerShell `Get-PhysicalDisk` / `Get-Volume` / `Get-PSDrive -PSProvider FileSystem` | 2 × NVMe SSD（`BusType=RAID`，512,110,190,592 B），C/D/E 全 NTFS Fixed，无网络盘/HDD（§4.1） |
| P17 | `git log --oneline e5fdb7582..HEAD -- sdk/MusicPlayList.cpp sdk/MusicPlayList.h sdk/SwitchOpenExecutor.* sdk/extractor/FileSource.*` | 6 行：`0ef19077d`、`203ebea29`、`0f2d529ec`、`085b9c2a0`、`5fbda9dd1`、`2d13afc1a`（ADR 0020 之后的触达提交，均未改切歌 open 机制本身） |
| P18 | `HTTP_PROXY= HTTPS_PROXY= gh issue view 597 --json title,body`；`gh issue view 595`、`345`、`357` | 本票 #597 OPEN（label `wayfinder:research`）；地图 #595 OPEN；#345 CLOSED「裁决：零断言用例的处置（改造 / 降级 / 删除）」；#357 CLOSED「执行：三个零痕迹文件补变异取证」 |

> 说明：所有日志样本（`package/`、`sdk/test/log/`、`build*/app/log/`）均为本机 untracked 运行产物；本快照只引用其计数与行格式，不将其当作真机慢盘数据。本文件是唯一新增 tracked 文件，研究过程中未运行构建、未修改任何生产代码 / 测试 / 规格 / CI / 仓库设置。
