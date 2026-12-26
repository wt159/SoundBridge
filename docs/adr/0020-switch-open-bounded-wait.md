# 0020 切歌重开：有界等待 + 后台续做，控制面不阻塞在 open 上

- 状态：已接受
- 日期：2026-11-23
- 来源：[地图：切歌路径的阻塞 IO 与控制面响应预算](https://github.com/wt159/SoundBridge/issues/285)、[线程模型契约票](https://github.com/wt159/SoundBridge/issues/287)、[阻塞上限与可取消性研究](https://github.com/wt159/SoundBridge/issues/286)。规格落点 [`doc/player-state-contract.md`](../../doc/player-state-contract.md) §4.1、[`doc/buffering-switching-spec.md`](../../doc/buffering-switching-spec.md) §5、[`doc/streaming-playback-spec.md`](../../doc/streaming-playback-spec.md) §4.5。

## 背景

探针后关闭（ADR [0019](0019-datasource-open-close-lease.md)）把本地文件的 `open()` 从入列推迟到每次切歌前。`replacePlaybackTask()` 在控制线程（`WorkQueue` 串行线程）上同步调用 `FileSource::acquire()`，后者执行 `_wfopen` + `_fseeki64(SEEK_END)`（`sdk/extractor/FileSource.cpp:84-94`），**没有任何超时参数**。

研究（[#286](https://github.com/wt159/SoundBridge/issues/286)，证据 [`docs/research/switch-open-blocking-facts.md`](../../docs/research/switch-open-blocking-facts.md)，归档自 `research/switch-open-blocking-facts` `17ee918ba`）给出三条硬事实：

1. **不存在「单次 open 超时」**：`CreateFileW` / `open(2)` 都没有超时参数；阻塞上限只由挂载 / 注册表层决定，且可能是无上限（NFS `hard` 无限重试）。
2. **不能可靠取消**：Windows `CancelSynchronousIo` 可对「尚未返回句柄的 `CreateFileW`」发取消请求，但只是标记取消、异步生效、依赖驱动；POSIX 上普通信号 / `EINTR` / `pthread_cancel` 均无效，只有 `SIGKILL`（杀进程）。
3. **能放弃的只有等待者**：把 open 放在独立线程、不再 join，线程滞留到系统调用返回；Windows 期间不占文件句柄、保留 1 MB 栈、几乎不耗 CPU。

后果是结构性的：控制线程被阻塞多久，`stop` / `pause` / `seek` 就排多久。网络盘上 `stop` 可能等 60 s（`SessTimeout`），NFS `hard` 上可能永不返回——UI 表现为「按停止没反应」，且没有任何错误可看。

`stop` 的响应性与切歌的出声延迟是两个不同的预算：前者是硬保证，后者允许超窗但必须可见。本 ADR 只解决前者；出声预算、预取与可见性由同图其余票裁决。

## 决策

**五条，必须同时成立。**

### 1. 所有切歌重开一律经专用 IO 执行器，控制线程有界等待 50 ms

`acquire()` 不再在控制线程直接执行，而是作为一次「重开请求」提交给一条专用的 IO 执行器线程。控制线程在请求上最多等 `kSwitchOpenWaitMs = 50`：

- 50 ms 内完成 ⇒ 走同步提交路径，后续切换步骤当场做完。本地 SSD 上 open 是亚毫秒级，**行为与今天完全一致**。
- 超时 ⇒ 返回 `Pending`，控制线程立即交还；IO 执行器继续等系统调用返回，完成后把结果投回控制队列。

50 ms 而不是 100 ms：100 ms 是控制命令的硬预算，必须给「退役旧任务 + 建 decoder + 清设备队列」留余量；stop 恰好在等待开始时到达时，最坏 50 ms 后就能执行。

### 2. 切歌拆成 begin / commit 两阶段，净空只在 commit

`replacePlaybackTask()` 拆为：

- **begin**：校验条目与 extractor、提交重开请求、有界等待；失败则按 #276 的语义上报并返回，旧任务不动。
- **commit**：退役旧任务（只置取消位）、建新 ring / decoder、`decoder->start()`、发布选中项、清设备队列。

Pending 时 `m_switching` 保持 true（seek 仍按既有行为丢弃），旧任务**继续出声**——这是 #276「失败时旧任务不得被退役」的自然延伸：等待期用户听到的仍是上一首，而不是静默。设备队列的净空（`endSegmentSwitch` 的 `clearQueue`）延后到 commit：提前清空会截断正在播放的旧曲。

`nextSync()` / `previousSync()` / `setCurrentIndexSync()` / `skipToNextPlayable()` 的 `bool` 返回值语义改为「**是否接受了切换意图**」（Pending 也算 true），另加 `switchPending()` 供调用方判断是否已 commit。公开面不变。

### 3. 代际 + uid 双守卫，过期结果静默丢弃

每次切换意图递增 `m_switchGeneration`。IO 结果回投时校验两件事：代际仍是当前值、目标 `uid` 仍在列表中且仍是目标。任一不成立即丢弃，`release()` 租约，**不产生任何回调**。

由此得到命令语义：

| 等待期收到的命令 | 处置 |
|---|---|
| `stop` / `clearPlaylist` | 递增代际，立即执行既有停止路径；晚到的结果丢弃 |
| `removeTrack`（目标那条） | 递增代际；commit 前校验 uid 已不在列表则丢弃 |
| 再次 `next` / `previous` / `setCurrentTrack` | 递增代际，只保留最新目标；IO 线程上的在途请求无法取消，其返回后若已过期则直接丢弃并开始服务最新目标 |
| `play` | 只记「就绪后起播」意图，不取消切换；commit 时若有意图则走 `_play()` 既有路径 |
| `seek` | 维持既有 `m_switching` 丢弃语义，不新增分支 |

`play` 的意图在重开失败时**丢弃并只报一次错**，不偷偷回退去播旧曲——否则「点了下一首、又点了播放」会变成继续播上一首，属于静默违背用户意图。

### 4. 失败语义逐字沿用 #276

Pending 重开失败：一次 `onError(FileOpenFailed, index≥0, path)`、`markTrackFailed`、不重试、**播放状态不变**、旧任务继续播、设备队列不清空；只是额外清掉 pending 标记与 play 意图。自动跳轨的候选循环在 Pending 失败后从下一个候选继续，一次用户命令最多产生一个最终结果（切到某曲，或候选耗尽失败）。

### 5. 退场：标记失效，限时 200 ms，未返回则 detach

`MusicPlayList` 析构时先把执行器标记为停止，最多等 200 ms；仍未返回就 detach。执行器只持有请求值（`MusicPropertiesPtr`）与自有的共享状态，**不引用** `MusicPlayer::Impl` / `MusicPlayList` 的裸指针；结果经弱引用投递，目标已析构则丢弃。进程退出时由操作系统回收滞留线程。

这是对「open 不可取消」的显式让步，必须写进规格而不是留作实现细节：**不允许**为了「无线程泄漏」而无限 join，否则退出会被 SMB 60 s / NFS 无限重试顶住。此条**只**适用于 IO 执行器；解码线程的 join 策略（`buffering-switching-spec.md` §5.6「不新增后台线程、不 detach」）一字不动。

### 6. 预取：不做（2026-11-23，[预取裁决票](https://github.com/wt159/SoundBridge/issues/288)）

切歌到出声的 300 ms 预算不做预取优化。理由：

1. **收益在本机不可证**：本图四裁之一是「不在本机实测」（两块 NVMe、无网络盘）。SSD 上 open 亚毫秒级，pending 路径常态不发生，预取带来的收益没有可测的证据面。
2. **代价是常驻的**：一个预取槽意味着第三个租约持有者（`doc/streaming-playback-spec.md` §4.5 的预算推理从「当前 + 退役保活 ≤ 2」变成 ≤ 3，`datasource_open_peak` 的既有判据 `<= 2` 要改写）、一套失效规则（删除 / 重排 / 清空 / stop / 当前曲变化）、一条失败静默与否的裁决。全部是永久复杂度。
3. **等待期可见性已兜底**：慢介质的代价已被 ADR 0020 从「静音/假死」降为「旧曲继续出声 + UI 显示 `SWITCHING`」（`doc/app-ui-spec.md` §2.7，迟滞 150 ms）——用户可感知、可等待，不是坏状态。
4. **票面给的「条件式」判据全部依赖介质现场数据**（入列期 `open_file_ms` 分类、首次切歌实测），与「不实测」矛盾；运行时自适应分类是纯记录维度，撑不起「要不要做」的拍板（见 `doc/observability-contract.md` §5.2「介质分类不做」）。

**反悔条件**（出现其一即重开新票，不在本 ADR 上打补丁）：

- `switch_open_pending_total` 在真实用户环境**常态化**出现（不设数值比例阈值——沿用 #104「不设数值阈值」的永久口径），且伴随用户可感知的换歌延迟反馈；
- 真机慢盘上实测「切歌到出声 > 300 ms」且不可接受（验证环境 = 真机网盘 / 机械盘，见 `doc/observability-contract.md` §5.2 的待验证条目）。

届时需一并重新裁决：槽位形态（单槽 / 双向双槽）、槽内容物（`SourceLease` + uid）、触发点、失效规则、失败是否静默、`datasource_open_peak` 判据的「稳态 / 切歌窗口」拆分。**不预裁**——时机未到的预裁会成为无人验证的规格。

## 考虑过的替代方案

**(a) 纯异步零等待：控制线程永不等待，每次切歌都两阶段。** 否决：`nextSync()` 与 `skipToNextPlayable()` 的同步发布（`putMusicPlayListCurBuf`、`lastCurrentIndex` 立即更新）是既有内部契约与大量判据的前提（`test_playlist.cpp` / `test_playlist_advance.cpp`）；纯异步会把「是否已切」变成时序问题，测试与调用方全部要改写，而收益只是省掉 SSD 上 50 ms 以内的等待。

**(b) 同步切歌 + 仅预取下一条。** 否决：首次切到慢介质、跳播、列表变更都会未命中预取槽，控制线程照样阻塞。100 ms 的 stop 预算无法由「命中率」保证——预取是延迟优化，不是可响应性保证。预取本身仍可在本图后续票里作为独立优化裁决。

**(c) 无限等待：控制线程一直等到 open 返回。** 否决：等于现状，NFS `hard` 上永不返回。

**(d) 只把 `stop` 做成插队命令（优先级队列）。** 否决：单线程无法打断正在执行的系统调用；把 `stop` 提到队首仍然要等当前调用返回。不换线程就没有解。

## 后果

**正向**

- 控制命令的响应性与介质无关：最坏 50 ms 交还控制线程（`stop` 恰逢等待起点）。
- 本地 SSD 上零行为变化：open 在 50 ms 内完成，commit 同步发生，`nextSync()` 的返回值与回调时序与今天一致，既有判据不需要改写。
- 失败语义、状态机、设备净空时点都复用 #276 / #173 的既有裁决，不新增错误码、不改 ABI（全部改动在 `sdk/` 内部头与 .cpp）。
- 「等待期旧曲继续播」把慢盘的代价从「静音/假死」降为「晚几秒换歌」，且用户能看到「切换中」（UI 票）。

**负向 / 已知代价**

- 切歌路径分成同步 commit 与 pending commit 两条出口，必须共用同一个 commit 函数，否则两条路径会漂移；这是实现期最需要变异验证的地方。
- 每次切歌多一次线程投递（微秒级）；Pending 路径多一次控制队列回投。
- IO 执行器串行：在途 open 无法取消，最新目标要等在途请求返回才能开始。这是单线程的取舍——用「最多等一个系统调用超时」换「同时至多一个重开、句柄预算推理简单」。若将来证明连续跳播在慢盘上不可接受，再评估小型并行池。
- 退出时可能 detach 一条仍在 `open()` 里的线程；它只碰 shared_ptr 状态，进程退出由 OS 回收。

**反悔条件**

- 若真机实测显示 50 ms 等待在主流 SSD 上频繁超时（例如杀软实时扫描常态 >50 ms），应重新评估阈值，而不是放宽控制预算。
- 若连续跳播在慢介质上的等待被证明不可接受，另开 ADR 评估并行 IO 池与请求取消语义（后者仍受「open 不可取消」约束）。
- 若将来 `addMusicDir` 的扫描并行化落地（ADR 0019 反悔条件 ③），IO 执行器是否复用给探测路径，需另裁。

**归档注记（2026-11-23）**：取证快照已 `cherry-pick -x` 进 master（`docs/research/switch-open-blocking-facts.md`），仍是时点材料。其中「SYN 重传默认次数（21 s 为推算）」「离线映射盘是否与 UNC 同链」「`pthread_cancel` 对 `TASK_KILLABLE` 的实际行为」三项**未验证**；本 ADR 的决策只依赖「没有单次 open 超时」与「无法可靠取消」两条已核实事实，不依赖这三项成立。
- **注记（2026-11-25，地图 [扫描不阻塞控制面](https://github.com/wt159/SoundBridge/issues/313) 收口）**：决策 5 的 detach 让步，其适用范围已由 [ADR 0021](0021-scan-thread-model-and-handle-budget.md) 决策 7 **扩展为「两类 IO 线程」（切歌执行器、扫描执行器）**，理由同源（`open` 不可取消 + 线程只碰自有状态）。本 ADR 的六条决策、五条命令语义表、反悔条件与决策 6「不做预取」的结论**全部不变**；决策 6 反悔条件②的「切歌到出声 > 300 ms」仍为真机待验证项，未因 0021 闭环。

- **注记（2026-12-18，地图 [#595](https://github.com/wt159/SoundBridge/issues/595) 收口；研究 [#597](https://github.com/wt159/SoundBridge/issues/597) / 取证 [#598](https://github.com/wt159/SoundBridge/issues/598) / 裁决 [#599](https://github.com/wt159/SoundBridge/issues/599) / 落地 [#600](https://github.com/wt159/SoundBridge/issues/600)）**：决策 6「不做预取」的反悔条件已取得**可采信的 SMB 协议共享介质**实测，两条**均未命中**，结论维持「不做预取」，决策 1–6、命令语义表与反悔条件正文**一字不动**。环境：本机 WSL2（Ubuntu 24.04）Samba 4.19.5 共享（SMB2/3，Windows 映射 `Z:`；同机 Hyper-V 虚拟网络、底层 ext4 VHDX 在本机 D: NVMe，非跨机远端网盘、非机械盘；用户 2026-12-18 明确采信为可采信 SMB 介质），`SoundBridge.exe` 0.1.2 Debug 便携包（`master @ 9621403e6`），1000 曲 / 11 格式 / 2,214,376,735 B，`SDL_AUDIODRIVER=dummy`、锁屏程序驱动（无人工秒表）。读数：35 次用户切歌动作（play 1 / next 20 / previous 10 / 列表点选 5）`switch_open_ms` 0–27 ms（中位 17，p95 22，全部 < 50 ms 窗）、用户动作 `switch_open_pending_total = 0`；全量 43 条切歌 trace 仅 1 条 pending（`Z:/track_0950.aif`，51 ms，trace `1797523935405-72`，为前曲 `track_0700.aac` 播完后的曲终自动推进，非用户切歌；`trace start` 在 `00:12:15.406555` 至 pending 记录 `00:12:25.570606`）；`track_switch_ms` 0–1 ms、同 trace `trace start → putMusicPlayListCurBuf` 近似 1–30 ms、句柄 gauge `datasource_open_peak <= 2`。补充边界：同曲库 WSL2 9P UNC 共享（`open+close` 中位 9.26 ms，慢于同机 SMB 的 0.35 ms）两轮、每轮 35 次用户切歌 8–47 ms、pending 0。对照：本机 D: NVMe 35 次用户切歌 `switch_open_ms` 全 0 ms。反悔条件①（`switch_open_pending_total` 在真实用户环境常态化出现且伴随可感知换歌延迟）：用户动作 0 次超窗，未命中；反悔条件②（切歌到出声 > 300 ms 且不可接受）：无 > 300 ms 读数痕迹（dummy 驱动下无声学秒表，以 open/track_switch/trace 近似为据），未命中。**重开条件**（原文口径不设数值阈值）：真机**远端**网盘（跨机 SMB / NFS）或机械盘上用户切歌 `switch_open_pending_total` 常态化出现且伴随可感知换歌延迟，或切歌到出声 > 300 ms 且不可接受 ⇒ 按决策 6 原文一并重裁预取槽位、槽内容物、触发点、失效规则、失败语义与 `datasource_open_peak` 判据拆分。观测回填见 [`doc/observability-contract.md`](../../doc/observability-contract.md) §5.2 的 2026-12-18 注记（§4 指标表零新增行、仍不进 CI）。

- **注记（2026-12-26，候选 04 评审前落点核对 / 第 0 步止血）**：决策 1–6 正文、命令语义表与反悔条件**一字不动**；本注记只校准实现与决策 2/3/4 原文不一致的四处落点，并消歧两条字面表述：
  1. **已建立 pending 的会话恰有一次 `onPendingSwitchSettled`（决策 2/4）**：`settlePendingFailure` 续做候选时，若续做同步 commit（在 50 ms 窗口内直接 `publishSelection`、不经过 `onSwitchOpenCompleted`），必须在当次 settle 内补发一次 `Committed` settlement（先 TC 后 settlement），origin 沿用本轮 `origin`；续做再次转 pending 则由新 pending 的回投结算；候选耗尽仍发一次 `Failed`。据此明确「同步路径不产生 settlement」的**适用边界**：仅指**从未建立 pending、调用方当场拿到 `bool` 返回值**的切换；`settlePendingFailure` 面对的会话已经建立过 pending，其终结必须有 settlement，否则 AutoSkip 的设备重开与 `_play()`、play 意图兑现全部悬空（实测曾出现 TC 已指向新曲、`state()==Playing` 但设备 `close`、消费线程停止的永久无声）。
  2. **`switchPending()` 镜像不变量（决策 2/3）**：`m_switchPending` 是 `m_pendingSwitch != nullptr` 的跨线程原子镜像。`beginSwitch` 顶替旧 pending 时（原实现只 `m_pendingSwitch.reset()` 未清镜像），若新意图同步 commit 或同步失败，旧 pending 的回投会被代际守卫丢弃、也不会发 settlement，导致镜像永久卡 `true`（`play()` 永久只记 `m_pendingPlayIntent` 不执行）。现已同步复位，恢复「`switchPending()` 当且仅当存在在途 `m_pendingSwitch`」。
  3. **`m_switching` 不是静音窗口，`switchPending()` 才是等待期判据（决策 2 与命令表 seek 行）**：决策 2 写「Pending 时 `m_switching` 保持 true，旧任务继续出声」、命令表写 seek「维持既有 `m_switching` 丢弃语义」。落点核对发现：① `shouldFillSilence()` 把 `m_switching` 当静音条件，导致 `_next` 等路径的 pending 期实际在每 10 ms 写 4096 B 静音（旧曲不出声、绕过 256 KB 背压）；② `m_switching` 在补位 pending（`_removeTrack`）与 Playlist 错误 `recoverFromError` 路径并未被置 true，而 `_setPosition` 根本不查它。修正为：`shouldFillSilence()` 移除 `m_switching`（旧任务未退役、`ownsTask` 成立则继续读旧 ring，真正出声；`Stopped` 起点无任务仍按契约静默）；`_setPosition` 显式检查 `switchPending()` 丢弃 seek（零副作用，commit 后立即恢复）。两处 ADR 字面均以本条落点口径执行，契约与缓冲规格已同步消歧。
  4. **留待后续裁决的空白（本次不偷改）**：pending 期间用户按 `pause()` / `stop()` 后，已记录的 `m_pendingPlayIntent`（含补位 Playing 自动记的 playIntent）与 AutoSkip 的 `needPlay` 在 commit 时是否仍应触发 `_play()`，ADR 0020 原文未裁决（例如「play 意图后用户又 pause，commit 是否起播」），留待候选 04（切换会话状态收敛）或独立票裁决；本注记只保证续做同步 commit 与正常 pending commit 走同一个 `onPendingSwitchSettled` 出口、行为完全一致。

- **注记（2026-12-26，候选 04 PR-A 行为裁决，分支 `fix/switch-intent-contract`）**：决策 1–6 正文、命令语义表、反悔条件与既往注记**一字不动**。本注记落地候选 04 评审（grilling Q1–Q16）对 PR-A 锁定的四条**行为裁决**，正式**关闭上一张注记第 4 条留下的「pending 期 pause/stop 与 play 意图」空白**，并关闭候选序下标漂移缺口；对外公开面（`PlayerCallbacks`、`sdk/include/soundbridge/`、`SOUNDBRIDGE_ABI_VERSION = 2`、错误码集合）零变化：
  1. **Q2 三态 `PlayOverride` 取代布尔 `m_pendingPlayIntent`（含 Q14-1/Q14-2/Q14-3 细化）**：删除布尔 `m_pendingPlayIntent`（改为仅在工作队列线程读写的普通枚举 `m_pendingPlayOverride`，初值 `None`），并删除 `_removeTrack` 在补位 pending 时预写 play 意图的逻辑。`play()` 在 pending 期只登记 `PlayOverride::Play`（**不在登记时清失败集**），`pause()` 在 pending 期登记 `PlayOverride::Pause` 并照常 `_pause()`；会话内最后一次用户 play/pause 胜。`onPendingSwitchSettled` 在任何终态开头快照并清零 override（保证只消费一次）：
     - `Committed`：`needPlay` 为 `override == Play` 或（`override == None` 且按 origin 默认：`AutoSkip` 起播、`SeatReplacement` 看 commit 时 `m_state == PlayingState`、`User`/`EndOfStream` 不额外 `_play`）。`override == Play` 兑现起播时**先 `clearFailedTracks()` 再 `_play()`**（Q14-1，使 pending 期用户显式 play 能重试此前已记账失败的曲目；AutoSkip/补位自动起播绝不清失败集）。`override == Pause` 保持暂停不 `_play()`（设备队列清空口径仍按 `User`/`SeatReplacement`/`Play` 且 `isOpen()`，不变）。
     - `Failed`：`SeatReplacement` 候选耗尽**无条件** `_stopAfterPlaylistEmptied()`（Q14-3：列表层 `m_selectMusicProperties` 已置空，必须同步清播放器当前指针并落 `Stopped`，不被 `Pause` 豁免）；其余 origin 在 `override == Pause` 时严格 `Keep`（零 `updatePlayState`、零 `_stop()`，豁免 AutoSkip 写 `m_pendingSkipTerminal` 与 EOS `_stop()`；Q14-2 覆盖 `_pause()` 因 `cur == nullptr` 早退未改状态的情形）；非 `Pause` 时 `AutoSkip` 落 `m_pendingSkipTerminal`、`EndOfStream` `_stop()`、`User` 不动。`Cancelled` 仍零设备动作、只清门闩。
     - 跨新切歌意图顶替旧 pending 时**仅当新会话仍处 pending** 才保留 override（被顶替旧 pending 仍按上一张注记静默无 settlement）；终态/取消 settlement 在回调开头消费清零，此外所有「无 settlement 的同步非 pending 收尾」出口（`performSegmentSwitch` 非 pending 收尾、`_removeTrack` 同步补位完成、`_stopAfterPlaylistEmptied`、EOS 同步前进收尾、`recoverFromError` 同步收尾与 `_stop()`）在 `!switchPending()` 时一并清零——维持不变量 **`switchPending() == false` ⇒ `m_pendingPlayOverride == None`**，杜绝旧会话覆盖跨非 pending 区间泄漏到后续不相干的 pending 会话（复核补判据 `sync-commit replacement of pending does not leak pause override to next auto-skip` 锁定）。
  2. **Q3 `play()` 无条件入队、在队列内判 `switchPending()`**：消除 UI 线程直读 `m_switchPending` 镜像与队列内 `_stop` 取消 pending 之间的时序竞态，保证「pending 期先 `stop()` 后 `play()`」严格按入队顺序执行（stop 取消并停止后，play 任务看到非 pending 正常清失败集并 `_play()`）。
  3. **Q4 非 Random 候选序改为 `candidateUids`（`vector<uint64_t>`）**：`PendingSwitch::order`（`vector<size_t>` 冻结下标）替换为 `candidateUids`；`tryCandidates` / `selectFirstPlayable` / `seatingOrder` 同步改为 uid 序，`tryCandidates` 内以 `findTrackByUid(uid)` 解析并跳过「已不在列表（返回 `nullptr`）或 `isTrackFailed(uid)`」的候选，`nextCandidate` 仍是该 uid 序里的游标。由此 `settlePendingFailure` 的续做彻底不受等待期 `removeTrack` compaction 下标重编号影响（修复旧注记自陈的「最坏跳错一首」缺陷；同时消除被删 uid 引发 `at()` 越界异常的可能）。Random 路径保持 ADR 0022 决策 3「失败再取 1 张牌」不变（`tryRandomCandidates` 以单元素 uid 序列复用 `tryCandidates`）。
  4. **Q5 `_stop()` 首行幂等取消 pending + `cancelPendingSwitch` 移 `public`**：`MusicPlayList::cancelPendingSwitch(bool notify = true)` 仅从 `private` 移到 `public`（签名与幂等语义不变：非 pending 立即返回、不增代际、不发 settlement；`notify=false` 仅供析构）。`MusicPlayer::Impl::_stop()` 在 `cur == nullptr` 早退判断**之前**调用 `m_musicList->cancelPendingSwitch()`，后续 `stopCurrentTask()` 内的调用幂等空转、不重复发 `Cancelled`。该防御分支覆盖「播放器当前曲目指针已空而列表层仍在 pending」的边角窗口，常规公开路径的 `stop` 幂等与晚到结果丢弃由既有路径与新增护栏用例共同锁定。
  5. **PR-A 边界与 PR-B 预告**：本 PR **只做行为裁决**，不引入 `SwitchSession` 结构，不删 `m_switching` / `m_pendingSwitch` / `m_pendingSkipTerminal` / `endSegmentSwitch`，`onPendingSwitchSettled(SwitchSettlement, SwitchOrigin)` 签名保持不变，既有测试断言零改动。`SwitchSession` 状态机 + 单泵、发布序与结构成员收敛、富结果调用入口与 `onPendingSwitchSettled(const SwitchSettlementInfo&)` 签名替换将在 PR-B 落地，届时另附结构落点注记。`doc/player-state-contract.md` §4.1 等待期表已按本注记同步。

- **注记（2026-12-26，候选 04 PR-B 结构收敛，分支 `refactor/switch-session`）**：决策 1–6 正文、命令语义表、反悔条件与既往全部注记**一字不动**。本注记登记 PR-A 行为裁决之后的**纯结构收敛落点**（不引入新行为裁决，行为真值表与 PR-A 逐条等价；对外公开面 `PlayerCallbacks`、`sdk/include/soundbridge/`、`SOUNDBRIDGE_ABI_VERSION = 2`、错误码集合零变化，`MusicPlayListCallback` 回调总数仍为 5 个）：
  1. **`SwitchSession` 唯一持有切歌会话状态（Q6–Q8）**：新增纯内存状态机 `sdk/SwitchSession.h` / `SwitchSession.cpp`（零 `MusicProperties` / 租约 / `windows.h` 依赖），收编 `m_generation`、4 相 `Phase {Idle, Opening, Pending, Settling}`、唯一原子 `m_pendingFlag`（只在私有 `transitionTo` 内与 `m_phase` 成对改写）、`m_everPending`、`m_origin`、`m_candidateUids` + `m_cursor`、`m_randomBag`（布尔开关）/ `m_randomAllowReshuffle`、`m_playOverride`、`m_failureTerminal`、`m_opSeq` / `m_activeOpId`。`MusicPlayList` 删除 `m_pendingSwitch` / `m_switchPending` / `m_switchGeneration` 三成员；`switchPending()` 直接返回 `m_switchSession.isPending()`（读 `m_pendingFlag`），不再是独立维护的镜像。`m_playOverride` 与 `m_failureTerminal` 分别在 `SwitchSession` 内替代了列表 / 播放器两侧的覆盖与终态寄存位（播放器侧 `m_pendingPlayOverride` / `m_pendingSkipTerminal` 一并删除）。
  2. **`step(Event) → Decision` + 单泵 `runSwitchPump`（Q6/Q7/Q11）**：`SwitchSession::step` 只接收 8 种纯值 `Event`（`Request` / `CandidateSkipped` / `BoundedOpenFinished` / `CommitFinished` / `FailureReported` / `CandidateDrawn` / `PlayOverrideEvent` / `Cancel`），返回 7 种纯值 `Decision`（`Done` / `ResolveCandidate` / `DrawRandomCandidate` / `CommitTask` / `ReportOpenFailure` / `PublishSelection` / `EmitSettlement`）。`MusicPlayList` 内唯一泵 `runSwitchPump`（`MusicPlayList.cpp`）以单循环驱动同步窗口与 pending 回投：同步路径与 pending 续做走同一循环，不再分两套候选推进 / settle 代码；副作用（`findTrackByUid`、`m_randomBag.pickNext`、`runBounded` 有界 open、`installSwitchTask` commit、`reportPlaybackOpenFailure` 上报、`publishSelection` 发 TC）全在泵内按决策执行。洗牌袋本体仍留在列表层（`m_randomBag` 对象与 `pickNext`），`SwitchSession` 只决定何时取牌与 `allowReshuffle`（burst 语义：同 burst 内抽过一张后不再重洗，跨 pending 续做开启新 burst 允许重洗）。
  3. **富结果入口、`SwitchCallResult` 与 `onPendingSwitchSettled` 载荷升级（Q10/Q11）**：`MusicPlayList` 新增 public 富结果入口 `nextCall()` / `previousCall()` / `setCurrentIndexCall(int)` / `advanceCall()` / `skipCall(SwitchFailureTerminal)` / `removeTrackCall(int)` 返回 `SwitchCallResult`（`accepted` / `pending` / `origin` / `playOverride` / `failureTerminal` / `clearedSelection` / `handled` / `editOutcome`），另加 `setSwitchPlayOverride(PlayOverride)`；旧 `nextSync` / `previousSync` / `setCurrentIndexSync` / `advanceToNextTrack` / `skipToNextPlayable` / `removeTrackSync` 保留原签名，改为薄包装委托对应 `*Call`（`skipToNextPlayable()` 传 `SwitchFailureTerminal::Paused`）。内部回调 `onPendingSwitchSettled(SwitchSettlement, SwitchOrigin)` 升级为 `onPendingSwitchSettled(const SwitchSettlementInfo &info)`（`info` 携带 `settlement` / `origin` / `playOverride` / `failureTerminal` 纯值快照）。`cancelPendingSwitch(bool notify = true)` 保持 `public`、签名与幂等语义不变（非 pending 早退不增代际、不发 settlement）。
  4. **`m_everPending` / `thenEmitSettlement` 原生保证恰一次结算**：会话内 `m_everPending` 记录本会话是否曾进入 `Phase::Pending`。已建立 pending 的会话若在后续泵循环内同步 commit，`CommitFinished` 分支置 `PublishSelection.thenEmitSettlement = everPending` 并把 `d.info` 快照填好；泵在 `PublishSelection` 分支先把状态落定后的栈上 `SwitchCallResult` 拼好、清外层已移交资源引用，再 `publishSelection`（TC 先发），随后 `if (d.thenEmitSettlement)` 调 `onPendingSwitchSettled(d.info)`，执行完**不回喂 `step`、不读写成员**直接返回。由此删去旧 `settlePendingFailure` 事后补发 `Committed` 的特判补丁，续做再次转 pending、候选耗尽（`exhaustedFailure` 发 `EmitSettlement` 或同步 `Done` 带 `clearSeatSelection`）与 `Cancel` 各自归位。
  5. **Q15 重入安全模型（状态先落定 + `opId` 守卫 + 终态决策不回喂）**：① 所有终态（`CommitFinished` ok、`exhaustedFailure`、`Cancel`）都在 `step` 内先把 `m_playOverride` / `m_failureTerminal` 等清零、经 `transitionTo(Phase::Idle)` 把 `m_pendingFlag` 清 false，再返回自携带快照（`info` / `thenEmitSettlement` / `clearSeatSelection`）的决策；② 5 种回喂事件（`CandidateSkipped`、`BoundedOpenFinished`、`CommitFinished`、`FailureReported`、`CandidateDrawn`）由 `step` 首行 `isStaleFeedback` 守卫：`m_phase == Phase::Idle` 或 `event.opId != m_activeOpId` 一律拒收返回默认 `Done`（`BoundedOpenFinished` 额外要求 `m_phase` 为 `Opening` 或 `Pending`），且泵的 `Done` 分支**绝不清** `m_activeAttempt` / `m_activeJobSlot`（防止迟到回喂误删新会话在途资源）；需要回喂的决策经 `makeFeedbackDecision` 分配单调 `++m_opSeq` 并更新 `m_activeOpId`（`TimedOut` 转 pending 不改 `m_activeOpId`，使异步回投仍用当次 `ResolveCandidate` 的 `opId` 回投）；③ `PublishSelection` 与 `EmitSettlement` 在泵内执行完外部回调（TC、DC/PC 链、`onPendingSwitchSettled`）后不回喂 `step`、不碰成员，直接返回栈上预拼结果——即使 TC 或 settlement 回调里同步重入新切歌意图，旧会话也不会覆盖新会话状态或多发结算。外层队列回投 lambda（`postSwitchOpenCompleted`）另加 `isPending() && m_activeJobSlot == slot` 门，精确对应旧 `m_pendingSwitch == state` 早退，防止非队列调用线程跑同步 `runBounded` 时队列线程在 `Opening` 窗口抢跑第二个泵。
  6. **删除 `m_switching` 与唯一执行器 `applySwitchOutcome`（Q9/Q11）**：`MusicPlayer` 内 `m_switching` 全部读写与成员删除，EOS 前进投递去重改为控制队列内普通 `bool m_autoAdvancePosted` + `switchPending()`（外加 lambda 执行时 `isCurrentTrack(guardUid)` 校验），欠流 / `shouldFillSilence()` 判据不含任何切歌标志（重审结论见 `doc/buffering-switching-spec.md` §4.2）。`beginSegmentSwitch(const char *reason)` 保留同名与签名（`scripts/audit_invariants.py` 审计锚点）但函数体仅 `bumpTraceId(reason)`；`endSegmentSwitch` 删除。commit 与失败终态唯一真值表为静态函数 `SwitchSession::decideCommit` / `decideTerminal`（输入含 `origin`、`playOverride`、`hadPending`、`playingNow`、`deviceOpen` 或 `settlement`、`failureTerminal`），唯一执行器为 `MusicPlayer::Impl::applySwitchOutcome(const SwitchSettlementInfo &, bool hadPending)`——内部只 `switch (action)`（`TerminalAction`），无 `switch(origin)` 分支；同步 `performSegmentSwitch` / `_removeTrack` / EOS / `recoverFromError` 在 `!result.pending` 时以 `hadPending=false` 调它，pending 由 `onPendingSwitchSettled` 以 `hadPending=true` 调它。`playOverride` 对外不变量与 `decideTerminal` 的 `Pause` 豁免边界（`SeatReplacement` 不豁免、`Cancelled` 一律 `None`）见 `doc/player-state-contract.md` §4.1 等待期表。
  7. **正式关闭前注记「pause/stop 与 play 意图」留白与指标口径**：2026-12-26 第 0 步注记第 4 条留下的「pending 期 pause/stop 与 play 意图交互」空白，其**行为裁决**已在 PR-A 注记第 1–2 条关闭（Q2/Q3/Q5/Q14：三态 `PlayOverride` 最后表态胜、`play()` 无条件入队判 `switchPending()`、`pause()` 登记 `Pause` 并 `_pause()`、`_stop()` 首行幂等 `cancelPendingSwitch()`、`SeatReplacement` 耗尽不被 `Pause` 豁免）；PR-B 只是把承载这些裁决的成员与分支迁进 `SwitchSession` 与 `decideCommit` / `decideTerminal` 真值表，**不新增行为变化**。观测指标表零新增指标名：`switch_open_pending_total` 改在泵 `Done && d.pending` 处统一记录一次（每次转 pending 恰记一次，与 PR-A 口径一致），`switch_open_ms`、`track_switch_ms` 等既有指标与 `beginSegmentSwitch` trace 锚点均保持，`SOUNDBRIDGE_ABI_VERSION` 保持 2。
