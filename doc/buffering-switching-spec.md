# 缓冲与会话切换策略

- 状态：定稿（2026-11-16）
- 来源：[地图：播放链路缓冲与会话切换策略](https://github.com/wt159/SoundBridge/issues/173)；决策票 [#176](https://github.com/wt159/SoundBridge/issues/176) / [#177](https://github.com/wt159/SoundBridge/issues/177) / [#178](https://github.com/wt159/SoundBridge/issues/178) / [#179](https://github.com/wt159/SoundBridge/issues/179) / [#180](https://github.com/wt159/SoundBridge/issues/180) / [#181](https://github.com/wt159/SoundBridge/issues/181)；事实票 [#174](https://github.com/wt159/SoundBridge/issues/174) / [#175](https://github.com/wt159/SoundBridge/issues/175)
- 事实基线：`master @ be5d85365`，取证记录见 `research/prefill-evidence` 与 `research/metrics-and-injection` 两个 throwaway 分支
- 关系：本规格只回答「播放会话的缓冲与会话切换」四件事；增量供给契约、`positionMs` 口径、三态与错误码仍以 `doc/streaming-playback-spec.md`、`doc/player-state-contract.md` 为准。**既有规格的既有行一字不动**，接缝只加时点注记（§9）

## 1. 问题与现状

| 症状 | 现状证据（`be5d85365`） | 后果 |
|---|---|---|
| 起播空窗 | `_play()` 顺序为「建任务 → 设备 open → 设备 start → 起消费定时器」，全程无预填充（`sdk/MusicPlayer.cpp:315-337`）；规格承诺的「首播阈值 4096 B」未实现 | 设备 start 时队列为空，首帧前的输出由 SDL / 驱动兜底 |
| 切歌卡顿 | `replacePlaybackTask()` 先 `stopCurrentTask()`（`stop()` + `join()`）再建新任务（`sdk/MusicPlayList.cpp:456-490`）；join 与 10 ms 消费定时任务同处一条 WorkQueue 线程 | 切歌时消费节拍被 join 顶住；网络源最坏可到 `rw_timeout=3 s` |
| seek 残留 | `_setPosition()` 只写 seek 单槽，不 `clearQueue`（`sdk/MusicPlayer.cpp:388-418`） | 设备队列最多 256 KB 旧 PCM（≈1.49 s @44.1k/2ch/S16）先播完才听到新位置 |
| 欠流不可见 | 消费端取不到数据时静默跳过本轮，不填静音、不计数（`sdk/MusicPlayer.cpp:547-570`）；`noteSilenceFill()` 实际只覆盖 SEEKING（`sdk/audio/decode/AudioStreamDecoder.cpp:318-321`） | 「稳态静音填充为零」判据抓不到真实欠流 |

**三个不变**（本规格的前提，不重开）：10 ms 定时 push + 每拍最多 4096 B；ring 无 mutex、单生产者单消费者；`positionMs = (segmentBaseBytes + readPos) / bytesPerMs`。

## 2. 首播门槛

### 2.1 定义与度量

**首播门槛**：冷启动播放时，设备 `start()` 之前要求 ring 里已攒够的一段 PCM。它不是判据阈值，而是**起播前的准入条件**。

| 参数 | 取值 | 说明 |
|---|---|---|
| `prefillMs` | 150 ms | 依据 #174：11 种格式攒够 150 ms 的中位 0.44–4.44 ms、最慢 9.05 ms（m4a-AAC），余量 16× |
| 字节换算 | `max(4096, rate × channels × bitsPerSample/8 ÷ 1000 × 150)` | 按设备 spec；生产链 44100/2/S16 ⇒ 26 460 B |
| 下限 | 4096 B | 设备 spec 无 PCM 格式时退回源 spec 同式换算；两者都不可用时用 4096 B |
| 等待上限 | 300 ms | 门槛的 2 倍迟滞；本机与 CI 正常路径都不会触发（最慢 9.05 ms / 1.54 ms） |
| 检查粒度 | 1 ms | 与解码线程写 ring 的背压 `sleep_for(1ms)` 同款 |

**不分档**：不按采样率 / 声道 / 格式建表；统一毫秒数，字节换算天然适配。

### 2.2 等待者与顺序

`MusicPlayer::Impl::_play()` 的控制线程，顺序固定：

1. `startCurrentTask()`：建 ring + decoder，解码线程开跑
2. `m_audioDev->open()`（若未打开）
3. **等待 `ring->availableRead() >= prefillBytes`，上限 300 ms**
4. `m_audioDev->start()`
5. `startConsumerThread()`

等待期间设备已 open 但未 start，SDL 不消耗队列；消费者尚未启动，不存在「等待消费侧产出」的自锁。

**等待条件只能是 ring 累计写入量**，不能是「设备首次 write」：后者由消费者产出，而消费者在 `_play()` 返回后才启动（#175 取证结论）。

### 2.3 超时与失败

- 超时：**照常 `start()`**，不清队列、不报错；解码器仪表 `prefillTimeouts` 加一（per-decoder，随 `start()` 清零）。同一任务内不再等第二次，不临时降低门槛。
- 等待期解码线程进入 `ERROR` / `IDLE`：立即退出等待；`ERROR` 走既有 `handleDecodeError`（设备不必 `start`），`IDLE` 不设失败分支——放行起播，由既有 EOS 汇总与切换分支接管（极短素材 / 空源会走到这里）。总等待仍 ≤ 300 ms。
- 网络源：`fetchHead()` 嗅探在提取器构造期完成，不在等待窗口；首包可能受 `rw_timeout=3 s` 支配，300 ms 到点放行（§2.5）。

### 2.4 豁免

- **pause → resume 不重复等待**：复用同一任务，ring 里的 PCM 还在，只需设备 `start`。
- **LIVE 重连不等待**：重连在解码线程内完成，不经过 `_play()`（§2.5）。
- **seek 不等待**：SEEKING 静默窗口负责空档，不延长既有的 12 ms 窗口。

### 2.5 与 LIVE / 网络源的接缝

- 首播门槛只在**播放会话冷启动**生效；LIVE 首次 open 走同一路径，重连重开不重复。
- 网络源首帧由网络支配，300 ms 上限会例行打满 ⇒ 到点放行是**设计行为**，不是降级缺陷。
- 不为网络源单独放宽上限或跳过等待：放宽会让本地文件重新背上长等待，跳过会让本地起播空洞回到现状。

## 3. 设备队列净空

### 3.1 范围

| 事件 | 净空设备队列 | 切歌会话 / 去重落点 |
|---|---|---|
| `next` / `previous` / `setCurrentIndex`（用户发起） | **是** | 进 `SwitchSession` 会话（`User` origin）→ commit 成功 → `decideCommit` 给 `clearQueue=true`（pending commit 另受 `deviceOpen` 门）→ `clearQueue()`（仅在切换真的发生时；旧 `m_switching` 门闩已删） |
| `seek` | **是** | 不进 `SwitchSession` 会话；pending 期由 `switchPending()` 丢弃；SEEKING 窗口已存在 |
| EOS 自动跳轨 | **否** | 队列内 `m_autoAdvancePosted` + `switchPending()` 去重（替代已删的 `m_switching.exchange(true)` 门闩）；`decideCommit` 默认 `clearQueue=false`（尾音自然播完） |

**EOS 例外的论证**：EOS 时 ring 已空，但设备队列仍可能有最多 256 KB 未播完的尾音。SDL 不暴露已播位置，`SDL_GetQueuedAudioSize` 不含在飞块（#174 实测少算约 20 ms），因此在此处净空只能**截断尾音**，违反 B4「上报位置必须是用户实际听到的位置」与「已解出 PCM 先播完再上报」。故 EOS 让尾音自然播完，新曲 PCM 按 FIFO 排在队尾。

### 3.2 出口与顺序

- `MusicPlayer::Impl` 原「`beginSegmentSwitch()` / `endSegmentSwitch(bool)` 配对」已随候选 04 PR-B 收敛：`beginSegmentSwitch(reason)` 保留同名（审计锚点）但函数体仅 `bumpTraceId(reason)`，不再置任何布尔门闩；`endSegmentSwitch` **已删除**，其「切换成功才 `clearQueue()`」职责并入唯一提交 / 终态执行器 `applySwitchOutcome`（真值表 `SwitchSession::decideCommit` 给出 `clearQueue`）。`_next` / `_previous` / `_setCurrentIndex` 统一走 `performSegmentSwitch(reason, switchAction)` → 列表层 `nextCall()` / `previousCall()` / `setCurrentIndexCall(index)` → 非 pending 结果交 `applySwitchOutcome(..., hadPending=false)`（pending 结果返回，由 `onPendingSwitchSettled` → `applySwitchOutcome(..., true)` 收尾）。净空放在切换真的发生之后：无下一首 / 索引越界 / 切歌失败时不白白清掉正在播的 PCM。切换与控制事件同处一条 WorkQueue 线程，两者之间插不进写入，故与「切换前净空」对设备队列等价。
- `_setCurrentIndex` 的既有缺陷（当前漏调 `clearQueue`）随本规格修复。
- `seek` 在参数校验全部通过后、`seekToMs()` 之前调 `clearQueue()`；不建立 `SwitchSession` 会话（旧 `m_switching` 已删）。
- 切歌失败分支由 `applySwitchOutcome` 经 `decideTerminal` 收口，无门闩标志需要复位，不改变既有回滚语义。

### 3.3 位置语义

净空只**缩小**「上报位置 vs 实际听到」的领先量，不扩大。`positionMs` 公式、单调性、seek 立即上报一次的口径全部不动。

### 3.4 竞争与合并

- 连续 seek：后一次覆盖前一次（现状）。
- pending 等待期 seek：显式丢弃（`_setPosition` 开头检查 `switchPending()` 直接返回，零副作用：不清队列、不改旧任务位置、不上报位置。无任务 / 跨曲检查在其后保留作兜底；同步切歌窗口由 WorkQueue 串行保证外部 seek 排在切歌之后执行）。
- EOS 跳轨与用户切歌竞争：消费拍投递 EOS 前进 lambda 时以 `!m_autoAdvancePosted && !m_musicList->switchPending()` 去重，lambda 在 WorkQueue 执行时先清 `m_autoAdvancePosted` 再校验 `guardUid` 仍是当前曲目（`isCurrentTrack(guardUid)`）后调 `advanceCall()`（替代旧 `m_switching.exchange(true)`：投递与执行都在同一控制队列串行，无跨线程原子 exchange）。

## 4. 欠流与设备写失败的可观测

### 4.1 定义

| 计数器 | 定义 | 落点 |
|---|---|---|
| `underrunTicks` | `decoder->state() == DECODING` 且 `!shouldFillSilence()` 且 `ring->availableRead() == 0` 的 10 ms 消费拍数 | `StreamMetrics`；解码器 `noteUnderrun()` |
| `deviceWriteFailures` | `m_audioDev->write()` 返回 `< 0` 的次数 | `StreamMetrics`；解码器 `noteDeviceWriteFailure()` |
| `prefillTimeouts` | §2.3 的等待超时次数 | `StreamMetrics` |

只有 0 字节算欠流；`availableRead() > 0` 但不足 4096 B 时取到多少送多少，仍有声音，不计。

### 4.2 豁免清单

`SEEKING` / `isShuttingDown()` / 无当前任务或任务不属于当前曲（`!ownsTask(task)`，uid 判据）/ `EOS` / `ERROR` / `IDLE` / 首播门槛等待期。前三类由 `shouldFillSilence()` 给静默窗口；`EOS` / `ERROR` / `IDLE` 不是欠流；等待期消费者尚未启动。

> 落点消歧（2026-12-26，含候选 04 PR-B 重审结论）：`m_switching` 先已**从 `shouldFillSilence()` 移除**（此前 pending 期间它恒 true 导致整段灌静音，与 ADR 0020 决策 2「旧曲继续出声」矛盾），随后在候选 04 PR-B（Q9）**整体删除**——`MusicPlayer` 内不再有任何切歌门闩布尔。原 `m_switching` 仅余的「EOS 投递去重」作用改由控制队列内普通 `bool m_autoAdvancePosted` + `switchPending()` 承担，「是否在 pending 等待期」唯一读 `SwitchSession::isPending()`（经 `switchPending()` 暴露）；这二者**都不是静音 / 欠流豁免条件**，`shouldFillSilence()` 不含任何切歌会话或 EOS 去重标志。`silenceFills` 实际计数口径本来就不含 `m_switching`（见 §4.4 与 §7.1.1），删除它不改变 `silenceFills` / `noteSilenceFill()` 的任何计数行为。pending 期间旧曲若真实供不上 PCM（`DECODING` 且 `ring` 空且 `shouldFillSilence()==false`）按定义记 `underrunTicks`。**按 §4.5 的「豁免窗口变化须重审稳态欠流判据」约定重审（PR-B 复核结论）**：稳态无在途 pending 时（`switchPending()==false`、`m_autoAdvancePosted==false`、`SwitchSession` 处 `Idle` 相），`shouldFillSilence()` 的输入条件与返回值逐拍不变，欠流豁免窗口**零变化**；因此 `sdk_interaction_tests`（`UnitTests` 的 `MusicPlayer Interactive Paths` 套件，**不是 `sdk_unit_tests`**）的 `steady-state underrun is counted` 判据（`underrunTicks` 计数及物理上限）不受影响（本地全量 `ctest` 15/15 已实测通过）。

### 4.3 线程、内存序与生命周期

- 消费端（WorkQueue 定时任务）调用；`std::atomic<size_t>` + `fetch_add(relaxed)`，与 `m_silenceFills` 同款。
- 调用方持有 `PlaybackTaskPtr`（shared_ptr），退役期间仍保活；退役任务不被轮询，计数停在退役时刻。
- 清零随 `AudioStreamDecoder::start()`；暂停/恢复复用同一 decoder 不清零（与既有仪表口径一致）。

### 4.4 与 `silenceFills` 的关系

`silenceFills` 的语义、窗口判据与 `silenceFills == 0` 稳态判据**完全不动**。`underrunTicks` 必须由消费端在调用点判窗口，不能复用 `noteSilenceFill()` 的内部判据——解码器看不到播放器的切歌会话状态 / `shuttingDown`（#175；旧 `m_switching` 已删，解码器本就从未持有它）。

### 4.5 契约

按 `doc/observability-contract.md` §3.2 与 #104：**只记录、不设任何数值阈值、不作为门禁**。§3.4 触发清单新增第 4 条：`underrunTicks` / `deviceWriteFailures` 的计数语义或豁免窗口变化时，回来重审稳态欠流判据。

`deviceWriteFailures` 只计数；失败后继续写（现状），不重开设备、不上报错误。恢复策略另立 effort。

## 5. 切歌软取消与切换窗口峰值豁免

### 5.1 所有权与生命周期

- 退役槽 `MusicPlayList::m_retiredTask`，与 `m_currentTask` 同受 `m_taskMutex` 保护。
- `replacePlaybackTask()`：`retireCurrentTask()`（移槽 + `requestStop()`）→ 建新 ring / decoder 并 `start()` → 发布新 current。
- 若退役槽已有旧任务：先 `joinRetiredTask()` 再移入新退役任务（单槽，最多一个待回收）。
- 非阻塞回收：消费拍每拍调 `reapRetiredTaskIfFinished()`，**只在 `decoder->isThreadFinished()` 为真时**才 join。旧线程已退出 ⇒ join 立即返回；旧线程还在跑（含卡在网络读）⇒ 这一拍什么都不做，绝不在消费拍上等。
- `stopCurrentTask()`：先 join retired，再 join current；`stop` 是终态，不走退役槽。
- 析构：`~MusicPlayList` join 两槽；`~MusicPlayer::Impl` 仍先 `m_workQueue.shutdown()` 再走 `_releaseAudio()`。

**注（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）**：本节的所有权与生命周期**不变**，但**任务身份的判据**改了——`PlaybackTask::trackIndex` 换成 `trackUid`（ADR [0018](../docs/adr/0018-playlist-edit-contract.md)）。原因是播放列表编辑让位置会变：仍用 index 判「任务与当前曲目是否同一首」时，删掉当前曲目上方一条就会让 `shouldFillSilence`（`MusicPlayer.cpp:703`）判为不匹配 → **整拍只写静音**，而状态仍是 Playing；`handleDecodeError`（`:837`）同样会静默返回，自动跳轨失效。改 uid 后任务身份与位置解耦，删除路径**不需要**重写任何任务的标识。

另有一条时序约束（同图）：所有「延迟前进」的排队 lambda（EOS 的 `advanceToNextTrack`、auto-skip 的 `skipToNextPlayable`）必须在执行前校验发起时的 `cur->uid` 仍等于当前曲目的 uid，不成立则**放弃本次前进**。理由：`removeTrack` 可能排在那个 lambda **之前**执行，此时补位已经发生过，再前进一次会连带跳过一首正常曲目，且没有任何错误可看。

**句柄关闭窗口（2026-11-22，地图 [#273](https://github.com/wt159/SoundBridge/issues/273) / [#277](https://github.com/wt159/SoundBridge/issues/277)）**

§5.1 的所有权表不变，但**关闭动作不再由收尾点显式执行**：`PlaybackTask` 持 `SourceLease`，`release()` 落在任务析构。可判定的次序如下（[`streaming-playback-spec.md`](streaming-playback-spec.md) §4.5）：

1. **成员序**：`owner` → `lease` → `ring` → `decoder`。析构逆序 ⇒ `trackUid` → `decoder` → `ring` → `lease` → `owner`。`decoder` 的析构函数 `stop()` 内含 `join`，因此**租约释放必然晚于 join 返回**。
2. **三个收尾点**（`stopCurrentTask` / `joinRetiredTask` / `reapRetiredTaskIfFinished`）先显式 `decoder->stop()`，再 `decoder.reset()` / `ring.reset()`；局部 `PlaybackTaskPtr` 在函数返回时析构，`release()` 发生在最后一个引用消失时。**不需要**「owner 指针不同才关」这类守卫。
3. **重播同一曲的完整序列**：`replacePlaybackTask` → `acquire()`（旧任务仍持租约，计数 1→2）→ `retireCurrentTask`（只 `requestStop`，**不** release）→ `joinRetiredTask` 回收的是**上一个**退役任务 → 下次收尾 `release()`（2→1）。只要这一序列成立，「误关正在解码的 fd」不可能发生。
4. **`reapRetiredTaskIfFinished` 的消费拍**只在线程已退出时 join，仍然不阻塞；它释放的是退役任务的租约，与当前任务的租约互不影响。

**播放期重开失败时的窗口**：`acquire()` 失败**不进入**切换窗口——旧任务未被退役、新任务未建立，`m_currentTask` 不变，设备队列不清空。语义见 [`player-state-contract.md`](player-state-contract.md) §4.1 的「播放期重开失败」条。

**切歌的两阶段与净空时点（2026-11-23，地图 [#285](https://github.com/wt159/SoundBridge/issues/285) / [#287](https://github.com/wt159/SoundBridge/issues/287)）**

ADR [0020](../docs/adr/0020-switch-open-bounded-wait.md) 把一次切歌拆成 `begin`（提交重开请求 + 有界等待 50 ms）与 `commit`（退役旧任务、建 ring / decoder、发布选中项、清设备队列）。§5.1 的所有权表与 §5.2 的解码次序**一字不动**，本节只补充等待期的边界：

1. **等待期**：`SwitchSession` 处于 `Phase::Pending`（`m_everPending == true`、唯一原子 `m_pendingFlag == true`，`isPending()` / `switchPending()` 为 true；旧 `m_switching` 已删），旧任务继续出声（消费拍继续读旧 ring 送 PCM，`shouldFillSilence()` 不含任何切歌会话标志；`Stopped` 起点无旧任务时按契约静默属预期）；新 ring / decoder 尚未建立（超窗时旧 `m_currentTask` 未退役），句柄预算仍为「当前 + 退役保活」。
2. **净空时点**：`clearQueue()` 延后到 commit（统一由 `applySwitchOutcome` 按 `SwitchSession::decideCommit` 的 `clearQueue` 执行：`SwitchSession` 在返回 `PublishSelection` 前已 `transitionTo(Idle)` 清 pending 标志，泵先 `publishSelection` 发 TC，再按 `thenEmitSettlement` 发 `onPendingSwitchSettled(Committed, SwitchSettlementInfo)` 补齐 pending 侧收尾）。等待期旧曲仍在播，提前净空会截断它；commit 与消费拍同处一条控制线程，「切换后净空」与「切换前净空」仍等价（§3.2）。
3. **返回语义**：`nextSync()` / `previousSync()` / `setCurrentIndexSync()` / `skipToNextPlayable()` / `advanceToNextTrack()` 的 `bool` 薄包装返回富结果 `SwitchCallResult.accepted`（Pending 也返回 true），内部富结果入口 `*Call` 返回 `SwitchCallResult`（含 `accepted` / `pending` / `origin` / `playOverride` / `failureTerminal` / `editOutcome` 等），播放器据 `result.pending` 决定是否当场收尾、不再事后轮询 `switchPending()`；外部仍可用 `switchPending()` 判断是否处于等待期。`switchPending()` 直接返回 `SwitchSession::isPending()`（读唯一原子 `m_pendingFlag`，不再是独立于 `m_pendingSwitch` 的第二份镜像，`m_pendingSwitch` 已删）：仅在 `Phase::Pending`（超窗 `TimedOut`）为 true，`Opening` / `Settling` / `Idle` 相均为 false——commit（`step` 内先 `transitionTo(Idle)` 再发 TC）/ 失败 / 作废 / 新意图进入 `Opening` 时即为 false（新意图再次超窗转 `Pending` 时重新置 true）。公开面不变。
4. **自动跳轨与 pending 会话唯一终态**：候选循环在 Pending 失败后从下一个候选继续；一次用户命令只产生一个最终结果（切到某曲，或候选耗尽失败），中间候选不产生可见的切换事件（不补 TC）。**一旦进入过 pending（`SwitchSession::m_everPending == true`），该会话最终必须恰有一次 `onPendingSwitchSettled(const SwitchSettlementInfo &)` 回调**（被新意图顶替除外：顶替静默丢弃、不发 `Cancelled`，由新意图自身收尾；`cancelPendingSwitch` 作废则发一次 `Cancelled` 收口，`notify=false` 用于析构静默）：续做再次转 pending 由新 pending 结算；**续做在后续泵循环内同步 commit 时也必须补发一次 `Committed` settlement**——由 `SwitchSession` 按 `m_everPending` 在 `PublishSelection` 决策内置 `thenEmitSettlement = true` 原生保证（`publishSelection` 发 TC 在前、settlement 在后），无需旧 `settlePendingFailure` 式事后补丁，否则 AutoSkip 的设备重开 / `_play()` 与 play 意图兑现会丢失。
5. **§5.6 的适用范围**：§5.6「不新增后台线程、不 detach」只约束**解码任务 join** 的策略，不约束 ADR 0020 的 IO 执行器。执行器只做 `acquire()`，不 join 任何解码线程；退场限时 200 ms 后 detach 的是执行器自身（ADR 0020 决策 5）。
6. **失败与过期**：晚到回投先由泵入口「`isPending() && m_activeJobSlot == slot`」外层门过滤非 pending 回投，再进 `SwitchSession` 由 `isStaleFeedback` 校验 `m_phase != Idle` 且 `event.opId == m_activeOpId`（`m_opSeq` 单调递增，旧 `opId` 一律返回 `Done` 且不碰外层在途资源；`m_generation` 在 `Request` / `Cancel` 递增）；commit 前泵另校验 `findTrackByUid(targetSnapshot->uid) == targetSnapshot` 指针一致（ADR 0020 决策 3 的 uid / 归属守卫在 PR-B 由 `opId` 会话守卫 + commit 时 uid 指针双校验承担）；失败语义仍按 [`player-state-contract.md`](player-state-contract.md) §4.1。
7. **不预取（2026-11-23，[#288](https://github.com/wt159/SoundBridge/issues/288)）**：等待期句柄预算维持「当前 + 退役保活」≤ 2，**不引入预取槽**（裁决与反悔条件见 ADR [0020](../docs/adr/0020-switch-open-bounded-wait.md) 决策 6）；出声延迟的可感知代价由 UI 层 `SWITCHING` 文案兜底（[`doc/app-ui-spec.md`](app-ui-spec.md) §2.7），不是静默。
8. **双预算（2026-11-23，[#288](https://github.com/wt159/SoundBridge/issues/288) / [#290](https://github.com/wt159/SoundBridge/issues/290)，预算不是门禁）**：控制面响应 **≤ 100 ms**——`stop` / `pause` / `seek` 在 in-flight open 期间最坏 50 ms（等待窗口）+ 控制队列既有延迟内生效，是硬保证，由线程模型（ADR 0020）结构性成立；切歌到出声 **≤ 300 ms**——允许超窗（慢介质上等待 open 不可取消，#286），但超窗必须可见（`SWITCHING`，150 ms 迟滞），且旧曲继续出声不是静默。两者**不是同一常量的复用**，也**不与 §2 的首播门槛 300 ms（`prefillMs` 等待上限）共用语义**——首播是 `start()` 到设备首写，切歌出声含重开与收尾。数值可断言性见 [`doc/observability-contract.md`](observability-contract.md) §5.2；真机慢盘的出声预算属待验证条目。

### 5.2 时序

1. 旧 decoder：`requestStop()` 只置 `m_stopRequest` / `m_abortDecode`，**不 join**；
2. 旧 task 移入退役槽（ring / decoder 保活）；
3. 新 decoder `start()`；
4. 旧线程最坏再跑一次 1 ms 背压睡眠 + 当前读阻塞，之后退出；不再写任何被消费的 ring。

新任务用新 ring，旧 ring 由退役 task 独占 ⇒ 旧 PCM 不可能流进新曲。

### 5.3 切换窗口与峰值豁免

- **窗口**：新任务 `start()` 起 → 旧任务 join 完成止。
- **额度**：窗口内允许 `2 × 262144(ring) + 2 × P + 2 × 64KB(AVIO) + O(1)`；窗口外回落到 `262144 + P + 64KB + O(1)`。
- `peakHeldBytes` 不含 ring 且 per-decoder（#175），判据拆两半：
  - 解码器口径：两个 decoder 并存时各自 `peakHeldBytes ≤ P`；
  - ring 口径：窗口内同时存在两个 `PlaybackTask`（`weak_ptr` 观察），每个 ring 固定 262144 B，按公式手算。
- `streaming-playback-spec.md` §5 常驻上界判据既有行一字不动；本条是**过渡态豁免**，不改变稳态上界。

### 5.4 失败路径

- 退役任务的 `ERROR` / `EOS` 不上报：消费端只轮询 current；`handleDecodeError` 只对 current 生效；退役任务不得触发 `onError` / 自动跳轨 / 写 `curPositionMs`。
- 新 decoder `start()` 失败：退役槽里的旧任务保留，下一次 replace / stop 回收；错误路径与现状一致。

### 5.5 不预解下一首（E4 的部分解冻）

只解冻「旧任务延迟退出」这一半；`prev/next` 预缓冲仍只留曲目元数据，**不建下一首的 decoder / ring**。自动跳轨既有的「join 可延后」例外与本次合并为同一条规则：旧任务只 abort 不 join，join 交给下一次控制事件。

### 5.6 已知代价

若旧任务卡在网络读，下一次切歌 / stop 会承担最多 `rw_timeout=3 s` 的 join；不新增后台线程、不 detach。这是用「一次性延迟后移」换「每次切歌都不被 join 顶住」。

## 6. 线程与所有权清单

| 对象 / 接口 | 允许线程 | 说明 |
|---|---|---|
| `ring->write()` / `nextPacket()` / demux | 解码线程 | 唯一生产者；不变 |
| `ring->read()` / 10 ms `consumeAudioData()` / 静音填充 / `noteUnderrun()` | WorkQueue 消费线程 | 唯一消费者；不变 |
| `ring->reset()` | 仅解码线程 | SEEKING / switching 静默窗口内；不变 |
| `requestStop()` | WorkQueue 线程 | 只置位，不 join |
| `stop()`（join） | WorkQueue 线程 | 新任务启动前 / 下一次控制事件 / 退役线程退出后的消费拍 / 析构 |
| 退役槽读写 | WorkQueue 线程 | 与 current 同锁 |
| 设备 `open` / `start` / `stop` / `close` / `clearQueue` | WorkQueue 线程 | 不变 |
| 首播门槛等待 | WorkQueue 控制线程 | 设备 open 后、start 前；≤300 ms |

## 7. 判据

| 判据 | 量测 / 注入 | 失败条件 | 落点 |
|---|---|---|---|
| 首播门槛生效 | `PrefillGate` 单测：写线程延迟 20 ms 写入 ≥ target | 返回 `true` 时 `availableRead() < target` | `sdk_unit_tests`（新 suite） |
| 门槛超时降级 | 写线程不写；断言 300 ms ±100 ms 返回 `false` | 挂死、或未 `start`、或 `prefillTimeouts != 1` | `sdk_playback_lifecycle_tests` |
| 欠流计数 | 慢提取器 + 快消费 | `underrunTicks == 0`（应 >0） | `sdk_streaming_budget_tests` |
| 静默窗口不计数 | SEEKING 窗口内 | `underrunTicks` 增加 | `sdk_streaming_budget_tests` |
| 切换窗口峰值 | `weak_ptr` 观察两 task 并存 | 窗口外旧 task 未过期 / 峰值未回落 | `sdk_playback_lifecycle_tests` |
| EOS 不净空 | 真实素材播到 EOS | `getQueuedBytes()` 瞬间归零 | `sdk_player_integration` |

**预算**：不新增 ctest 目标（保持 14 个），不放宽任何 `TIMEOUT`，BadInput 55 例 / 398 断言基线不动；新增用例 ≤6 条，等待类断言一律「事件 + 上限」。

### 7.1 覆盖状态（`2b4a26c82` 落地后核对）

| 判据 | 自动化落点 | 状态 |
|---|---|---|
| 首播门槛生效 | `PrefillGate`「reaches the target once the writer fills the ring」 | 已覆盖 |
| 门槛超时降级 | `PrefillGate`「times out when the writer never fills the ring」（短预算、断言返回 `false` 与实耗区间）；`DecoderInstrumentation`「underrun, write-failure and prefill counters are independent and reset on start」覆盖 `prefillTimeouts` 的记账与随 `start()` 清零 | 记账侧已覆盖；「`_play()` 在 `TimedOut` 时调 `notePrefillTimeout()`」这条接线无自动化入口 |
| 欠流计数 / 静默窗口不计数 | — | **未自动化**：`underrunTicks` 只由 `MusicPlayer::Impl::consumeAudioData()` 写，而 sdk 公开头没有 per-decoder 仪表读数（#175），`StreamingBudget` 的 decoder 级夹具够不到消费拍 |
| 切换窗口峰值 | `PlaybackLifecycle`「switching tracks retires the previous task and reaps it once its thread exits」 | 已覆盖「退役后保活 → 线程退出后消费拍回收」两端；窗口内外的字节峰值仍按 §5.3 公式手算 |
| EOS 不净空 | — | **未自动化**：需要真实素材播到 EOS 且能读到设备队列，`MusicPlayer` 级夹具未暴露 `getQueuedBytes()` |

两条未覆盖项的缺口不止「读数」一项：

- **读数**：`MusicPlayer` 没有对外暴露 per-decoder 仪表与设备队列读数。仓库里已有 `AudioDevice::setForceOpenFailureForTest()` 这类测试接缝先例，补读数不算破例，但仍是公开头新增接口。
- **场景注入**（真正的卡点）：`DecoderInstrumentation` 只能直接调 `noteXxx()`，等于自证；要造「300 ms 门槛超时」需要慢供给替身，要造「EOS 时设备队列仍有尾音」需要能控住队列的设备替身。#175 已确认 `DecodeSupplyObserver` 没有注入口，慢供给只能靠 `packetAt()` 替换，两者都是新接缝。

因此本轮**只登记不实现**：`underrunTicks` / `deviceWriteFailures` 的记账侧由 `DecoderInstrumentation` 覆盖，窗口判据在 `consumeAudioData()` 里由 `shouldFillSilence()` 的既有分支保护，落在代码评审可见范围。要闭这两条判据，得先立一个「可控供给替身 / 设备队列替身」的 effort，不在本规格的目的地内。

### 7.1.1 时点注记（2026-11-17，只新增、不改上表任何单元格）

上表的「未自动化」记录的是 `2b4a26c82` 时点的事实，已过期但不修改：改格会切断「哪一版规格对应哪一版代码」的线索。以下按时间顺序追加。

三条判据已可自动化，接缝与判别式的决策记录在 [ADR 0010](../docs/adr/0010-test-injection-seams-and-criteria.md)，来源是[地图：三条待验证播放行为判据的可测试化](https://github.com/wt159/SoundBridge/issues/184)。落点名（套件 / 用例 / 文件，不写行号）：

| 判据 | 套件 | 用例 | 文件 |
|---|---|---|---|
| 欠流计数 / 静默窗口不计数 | `MusicPlayer Interactive Paths` | `steady-state underrun is counted` | `sdk/test/unit/test_player_integration.cpp` |
| EOS 不净空 | `MusicPlayer Interactive Paths` | `EOS keeps the device queue` | 同上 |
| 切换失败不净空 | `MusicPlayer Interactive Paths` | `switch failure keeps the device queue` | 同上 |
| 切换成功净空（对照） | `MusicPlayer Interactive Paths` | `successful switch clears the device queue` | 同上 |

四条用例经 `SB_TEST_INTERACTION_SUITES` 进 `sdk_interaction_tests`，不新增 ctest 目标、不动任何 `TIMEOUT`。代码经 PR [#193](https://github.com/wt159/SoundBridge/pull/193) 合并（`6614444fb`）；该 PR 合并前，下表所列用例只存在于其分支，master 上没有同名用例。

两处口径更正，原句保留、仅在此记明实际语义：

- `silenceFills` 只覆盖 SEEKING 窗口。上文第 209 行提到的「三类窗口」是记账侧的意图描述，不是计数器的实际覆盖范围——解码器看不到播放器的切歌会话状态 / `shuttingDown`（`sdk/audio/decode/AudioStreamDecoder.cpp:346`；旧 `m_switching` 已删，解码器从未持有它）。
- 队列 256 KB 上限来自应用侧 `kQueueThreshold`（`sdk/MusicPlayer.cpp:648`），SDL 侧不设限。

一条范围声明：以上判据在 CI 的 dummy 驱动下成立（两个工作流都设 `SDL_AUDIODRIVER=dummy`），**真实设备行为仍只由人工冒烟覆盖**——§11 的「可测不等于已自动化」原句继续有效。

### 7.1.2 时点注记（2026-11-20，只新增、不改上表任何单元格）

上表把「门槛超时降级」记为「接线无自动化入口」、把「切换窗口峰值」记为「按 §5.3 公式手算」，记录的是 `2b4a26c82` 时点的事实。这两条的自动化在[地图：首播超时降级与切换窗口峰值的判据落地](https://github.com/wt159/SoundBridge/issues/194)内完成，落点如下（套件 / 用例 / 文件，不写行号）：

| 判据 | 套件 | 用例 | 文件 |
|---|---|---|---|
| 门槛超时降级 | `MusicPlayer Interactive Paths` | `prefill timeout degrades to playback instead of failing` | `sdk/test/unit/test_player_integration.cpp` |
| 切换窗口峰值（per-decoder 一半） | `PlaybackLifecycle` | `both decoders stay inside the held-bytes cap across a switch` | `sdk/test/unit/test_playback_lifecycle.cpp` |

两条用例都不新增接缝、不改生产代码：门槛侧复用 `FileSource::setReadDelayForTest()` 与既有 `metricsForTest()`，峰值侧复用 `AudioStreamDecoder::metrics()` 与强引用观察，判别式与证明力边界见 [ADR 0010](../docs/adr/0010-test-injection-seams-and-criteria.md) 的「补充（2026-11-20）」。两条分别经 `SB_TEST_INTERACTION_SUITES` 与默认过滤进 `sdk_interaction_tests` / `sdk_unit_tests`，不新增 ctest 目标、不动任何 `TIMEOUT`、BadInput 基线不动。

两处既有事实只登记、不在本时点修：

- `AudioDeviceStartFailed` 分支（`MusicPlayer.cpp` 的 `_play()` 内 `m_audioDev->start() != 0`）不可达：`AudioDevice::start()` 恒返回 0，只有将来让它返回真实结果时才可能触发。
- §7 表格的「门槛超时降级」与「切换窗口峰值」两行，落点列写的 `sdk_playback_lifecycle_tests` 这个 ctest 目标都不存在；`PlaybackLifecycle` 实际跑在 `sdk_unit_tests` 里（分组真源 `sdk/test/CMakeLists.txt`），而「门槛超时降级」的落点已由本表改到 `MusicPlayer Interactive Paths`。
- 同一张 §7 判据表的其余三行也指向不存在的目标：欠流计数 / 静默窗口不计数写 `sdk_streaming_budget_tests`、EOS 不净空写 `sdk_player_integration`，实际分别跑在 `sdk_streaming_tests` 与 `sdk_interaction_tests`（分组真源同上）；逐行清单见 [#173](https://github.com/wt159/SoundBridge/issues/173) 的落点核对 comment。既有行同样不改。

切换窗口判据只覆盖「两个 decoder 各自的分配峰值」这一半；「窗口内两个 `PlaybackTask` 并存、每个 ring 固定 262144 B」与「窗口外回落到单任务口径」两半仍按 §5.3 公式手算，不在本时点内。

口径差异只登记、不改 §5.3 既有行：§5.3 的「解码器口径：两个 decoder 并存时各自 `peakHeldBytes ≤ P`」写的是单包上界，实测量不到——解码器在稳态下会同时持有约 4 包（本机实测 `peakHeldBytes = 266240 B`，`P = 65536 B`）。本轮判据按 #194 的锁定约束取 `kDefaultCapacity + 2 × P + 64 KB`（与 `StreamingBudget` 套件（`sdk_streaming_tests`）的稳态上界同式），它比 §5.3 的字面口径宽；两者都以「断言峰值有界、并能被整片常驻的回归打红」为目的，§5.3 的字面数值留给后续复核。

### 7.2 设备替身与注入面（2026-11-21 新增）

本节只登记决策与落点，不修改 §7 表格与 §7.1.x 的任何既有行。来源：[地图：设备替身与设备层判据的可判定化](https://github.com/wt159/SoundBridge/issues/200)；架构决策见 [ADR 0011](../docs/adr/0011-device-double-and-injection-surface.md)，一手事实见 [`docs/research/device-double-evidence.md`](../docs/research/device-double-evidence.md)。

**接缝形状**：抽 `IAudioDevice` 纯虚接口，覆盖 `AudioDevice` 的 11 个公开实例方法（`getDeviceList` / `getDeviceSpec` / `selectDevice` / `open` / `close` / `isOpen` / `start` / `stop` / `write` / `getQueuedBytes` / `clearQueue`）；静态测试钩子不进接口。`AudioDevice` 直接实现，生产路径**不加转发层**，每拍只多一次虚派发。

**注入点**：遗留类 `MusicPlayer` 的实例级 `setAudioDeviceForTest(std::shared_ptr<IAudioDevice>)`，`play()` 前调用；设备已 open 时拒绝并记日志、保持原指针。`soundbridge::Player` 面零变更。

**替身**：测试代码里的装饰器，内持 `shared_ptr<IAudioDevice>`（通常就是真实设备），默认全直通；脚本命中的调用返回 −1，`close()` 时清零。脚本只存在于测试代码，生产路径没有任何钩子读——虚派发不是钩子读，因此不新增 ADR 0010 意义上的消费拍例外。

**`getDeviceSpec()` 是死值**：`m_devSpec` 在 `MusicPlayer::Impl` 构造时取一次并传给 `MusicPlayList`，注入发生在其后；替身的返回值不进入重采样判定、`deviceSpecSupportsResample()` 或位置换算。不得把它做成可配置项。

**三条判据的落点与能红形态**（套件 / 用例 / 文件，不写行号）：

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| 写失败（正常分支） | `MusicPlayer Interactive Paths` | `a failed device write is counted once` | `deviceWriteFailures == 1`，注入后队列继续增长 | 删正常分支记账 / 改成每拍 +1 |
| 写失败（静音分支） | 同上 | `a silence fill write failure is counted` | `deviceWriteFailures == 1` 且 `silenceFills >= 1` | 删静音分支记账 |
| start 失败 | 同上 | `a device start failure is reported and playback does not start` | 上报 `AudioDeviceStartFailed`；`state() == StoppedState` | 去掉替身的 `start()` 脚本 |
| ring 口径峰值 | `PlaybackLifecycle` | `retired slot is reclaimed after a switch` | 切歌后 500 ms 内 `retiredTaskForTest()` 过期，`currentTask()` 仍有效 | 删消费拍的 `reapRetiredTaskIfFinished()` |

**静音分支的分支归属**：脚本条件收窄为「仅全零负载的 `write()` 失败」，素材用非零样本的 tone wav；静音填充块恒 4096 B 全零，因此失败只可能落在静音分支。`silenceFills >= 1` 只作旁证。

**更正（2026-11-21，变异实测）**：上表 ring 口径行的能红变异点写成「删消费拍的 `reapRetiredTaskIfFinished()`」，实测不成立——该用例在 `MusicPlayList` 层自行调用 reap 模拟消费拍，删掉 `MusicPlayer` 消费拍里的那一行不会让它变红（`PlaybackLifecycle` 整组 6 例仍全绿）。实测成立的是「把 `reapRetiredTaskIfFinished()` 改成空实现 ⇒ 用例红」。消费拍调用点本身仍无自动化覆盖，登记为遗留。

**`start()` 失败的边界**：判据只断言「错误码上报 + 未进 `PlayingState`」，不断言清理；失败后设备仍 open、解码任务仍 start，清理语义不在本规格范围内。

**更正（2026-11-21，实跑核对）**：上段「失败后设备仍 open」不成立——`onMusicPlayListError()` 在上报前已经 `stop()` 并 `close()` 设备（`sdk/MusicPlayer.cpp` 的 `onMusicPlayListError`）；仍成立的是「解码任务未回收」。判据口径不变：只断言错误码与未进 `PlayingState`，不断言清理。

**静态 open 钩子的退役**：`AudioDevice::setForceOpenFailureForTest(bool)`（票 #110）在替身落地后删除，「open 失败 → `AudioDeviceOpenFailed` → 状态」判据改用替身脚本重写；删除与重写必须在同一个 PR 内完成。

**不变项**：不新增 ctest 目标（14 个）、不动任何 `TIMEOUT`、BadInput 55 例 / 398 断言基线不动、公开 `soundbridge::Player` 面零变更。以上判据只在 CI 的 dummy 驱动下成立，真实设备行为仍只由人工冒烟覆盖。

**实现状态（2026-11-21）**：本节登记的 `IAudioDevice` 接口、`MusicPlayer::setAudioDeviceForTest()`、`MusicPlayList::retiredTaskForTest()` 与表内四条用例**均未实现**；代码落地见 §10 末段。

**状态更新（2026-11-21，落地后）**：上段「均未实现」已过期——接口与注入点由 [#209](https://github.com/wt159/SoundBridge/issues/209)（merge `8398da9ad`）、四条用例由 [#210](https://github.com/wt159/SoundBridge/issues/210)（merge `0f2e0ed89`）落地。仍无自动化覆盖的是 `MusicPlayer` 消费拍里调用 `reapRetiredTaskIfFinished()` 的那一行，见本节「更正（2026-11-21，变异实测）」。

**覆盖补记（2026-11-21）**：上段与本节「更正」里的「消费拍调用点仍无自动化覆盖」同日关闭——新增只读出口 `MusicPlayer::retiredTaskExpiredForTest()` 与用例 `the consumer tick reclaims the retired task after a switch`（`MusicPlayer Interactive Paths`，[#214](https://github.com/wt159/SoundBridge/issues/214)）：切歌后不再发任何控制事件、不调 reap，500 ms 内退役槽必须过期；删 `consumeAudioData()` 首段的 `reapRetiredTaskIfFinished()` 即红（实测）。表内判据数值与既有 C4 不动——C4 仍覆盖软取消与单槽语义，本条只补消费拍调用点。

## 8. 不可推翻前提核对

| 前提（来源） | 本规格处置 |
|---|---|
| 10 ms 定时 push + 每拍 4096 B（#42 / 规格 §3） | **一字不动**；门槛只在其前面加一次准入 |
| ring 无 mutex、SPSC（规格 §4.4） | **一字不动**；不加锁、不加条件变量 |
| `positionMs` 口径（#55 / 规格 §3） | **一字不动**；净空只缩小领先量 |
| 三态、错误不进状态面、七个控制入口 `void`（#75 / ADR 0004） | **一字不动** |
| 不新增错误码 / 公开能力位 / 回调（#75 / #104） | **一字不动**；新增只有内部仪表 |
| `silenceFills` 稳态判据（#48 / #104） | **一字不动**；新增独立计数 |
| 常驻上界（#48 §5） | 稳态**一字不动**；新增切换窗口过渡态豁免 |
| E4「prev/next 只留元数据」（规格 §4.3） | **部分解冻**：只允许旧任务延迟退出，不预解下一首 |
| 自动跳轨「join 可延后」（规格 §4.2） | 与软取消合并为同一条规则 |
| 14 个 `sdk_*` / `TIMEOUT` / BadInput 基线 | **一字不动** |

## 9. 文档接缝与更正

| 位置 | 处置 |
|---|---|
| `doc/streaming-playback-spec.md` §3（首播阈值 4096 B 行） | 表下纯新增时点注记：阈值改为时间口径 150 ms + 4096 B 下限，指向本规格 §2 |
| `doc/streaming-playback-spec.md` §4.3（E4 行） | 表后纯新增时点注记：E4 部分解冻，只允许退役不预解，指向本规格 §5 |
| `doc/streaming-playback-spec.md` §5（欠流判据） | 表后纯新增时点注记：新增 `underrunTicks` 观测，`silenceFills` 判据不动，指向本规格 §4 |
| `doc/live-source-spec.md` 末尾 | 纯新增时点注记：门槛只作用于冷启动，重连不重复等待 |
| `doc/observability-contract.md` §3.4 | 触发清单新增第 4 条 |
| `GLOSSARY.md` | 新增「首播门槛」「欠流」两条，不含实现细节 |
| `StreamMetrics.h:20-23` | 既有误述只登记不修（#175），不属本规格既有行 |

## 10. 分阶段落地与图外执行票链

本图只产规格与决策，代码执行交图外 effort。建议两阶段：

| 阶段 | 内容 | 风险 |
|---|---|---|
| P1 | 首播门槛、净空出口、欠流与写失败计数、`PrefillGate` 与三组判据 | 低：不改任务所有权 |
| P2 | 切歌软取消、退役槽、切换窗口峰值豁免 | 中：改任务生命周期与线程时序，须整轮 `ctest -R sdk_ -j4` + 双端 CI |

P2 落地前必须完成 P1 的可观测性，否则无法判断软取消是否把欠流推高。

**§7.2 的代码落地另计（2026-11-21）**：§7.2 的接口抽取、装饰器替身、注入点与四条判据不属上表 P1 / P2，按地图 [#200](https://github.com/wt159/SoundBridge/issues/200) 的界外约定另开执行票（E1 接口与替身、E2 判据落地），两票尚未创建。

**状态更新（2026-11-21，落地后）**：上段「两票尚未创建」已过期——E1 = [#209](https://github.com/wt159/SoundBridge/issues/209)（merge `8398da9ad`）、E2 = [#210](https://github.com/wt159/SoundBridge/issues/210)（merge `0f2e0ed89`），两票均已关闭。

## 11. 验收矩阵

| 契约 | 判据 | 落点 |
|---|---|---|
| 首播门槛可判定 | 门槛生效 + 超时降级两条用例可红可绿 | §7 前两行 |
| 净空可判定 | seek / 切歌后 `getQueuedBytes()==0`，EOS 单调下降 | §3 / §7 |
| 欠流可观测 | `underrunTicks` 可读、可复现、静默窗口不计数 | §4 / §7 |
| 软取消可判定 | 旧 task 延迟存活、下一次控制事件回收、失败不上报 | §5 / §7 |
| 峰值可判定 | 窗口内 ≤2×ring、窗口外回落 | §5.3 / §7 |
| 边界守恒 | 10 ms push、`positionMs`、三态、公开面、14 目标、BadInput 基线 | §8 |

**落点口径**：本表的「判据」是可测的契约表述，不等于都已有自动化用例。截至 `300a1d5c5`，有自动化落点的只有首播门槛两条（`PrefillGate` + `DecoderInstrumentation` 记账侧）与退役槽两端（`PlaybackLifecycle`）；欠流计数 / 静默窗口、EOS 不净空、窗口内外字节峰值、切换失败不净空四项仍需读设备队列或可控供给替身，状态与缺口见 §7.1。

**落点口径时点更新（2026-11-20）**：上段的清单记录的是 `300a1d5c5` 时点。此后「欠流计数 / 静默窗口」「EOS 不净空」「切换失败不净空」三条由 §7.1.1 的用例接管，「门槛超时降级」与「切换窗口内 per-decoder 峰值」两条由 §7.1.2 的用例接管。上段列举的「窗口内外字节峰值」一项只落了一半：**per-decoder 的分配峰值有自动化用例，ring 口径的窗口内 2×ring 与窗口外回落仍按 §5.3 公式手算**；`deviceWriteFailures` 在 dummy 驱动下不可构造，属永久口径。

**落点口径时点更新（2026-11-21）**：上段记录的是 2026-11-20 时点，其「`deviceWriteFailures` 在 dummy 驱动下不可构造，属永久口径」与「ring 口径仍按 §5.3 公式手算」两句已过期。§7.2 把两者与原本不可达的 `AudioDeviceStartFailed` 一并定为可判定：写失败与 start 失败经设备替身脚本注入，ring 口径经退役槽 `weak_ptr` 出口观察；判据落点、能红形态与边界见 §7.2，接缝决策见 [ADR 0011](../docs/adr/0011-device-double-and-injection-surface.md)。上段原句保留不动。

## 12. 明确否决的替代方案

- **事件 / 水位驱动消费**：省 5 ms 量级延迟，但要重开 `silenceFills` 判据与观测契约触发清单，收益不抵成本。
- **EOS 净空**：会截断最多 1.49 s 尾音，违反 B4。
- **prev/next 预解下一首**：把跨曲目预缓冲整块拉回来，内存与所有权复杂度不抵收益。
- **`positionMs` 听感补偿**：改公开契约与全部位置判据。
- **为欠流设数值门禁**：CI 的消费者不按实时墙钟节流，真实欠流不稳定；按 #104 只记录。

## 时点注记（2026-12-13，收口后审计 [#533](https://github.com/wt159/SoundBridge/issues/533)）

1. **坏输入断言数 398 → 400**：`71a1bf037`（2026-11-22，播放列表编辑契约）在 `BadInput Rejection` 的
   `auto skip skips tracks that already failed in this session` 新增 `REQUIRE(uid0 != 0)` /
   `REQUIRE(uid2 != 0)` 两条断言（同一提交把 `isTrackFailed` 改成按 uid 查）。四段实跑
   **203+36+57+104 = 400**，用例数仍 55、`ctest` 仍拆四个目标（2026-12-13 复测）。
2. **`sdk_*` ctest 目标 14 → 15**：第 15 个是 `sdk_app_ui_tests`（#257 的一次性显式例外，见
   `sdk/test/AGENTS.md`）；`ctest -N` 现列 15 个，全部以 `sdk_` 开头。

以上均为时点计数口径的接续，**判据数值、阈值、`TIMEOUT`、快 / 全量集划分、用例数与全部结论一字不动**；
原行保留不改。逐处落点见 #533 resolution。

## 时点注记（2026-12-18，地图 #622 / 裁决 #625 / 落地 #626）

本文既有行一字不动。本注记只登记 §7.2「`start()` 失败的边界」中「清理语义不在本规格范围内」已闭环：设备半边见既有更正（`onMusicPlayListError()` 在上报前已 `stop()` + `close()` 设备）；任务半边由裁决 #625 落地——`MusicPlayer::Impl::_play()` 的 `m_audioDev->start() != 0` 分支先 `m_musicList->stopCurrentTask()` 回收解码任务，再走既有 `onMusicPlayListError`（错误回调、`StoppedState`、不跳轨），失败后 `metricsForTest()` 零值；判据见 `test_player_integration.cpp` 的 C3 扩展与 `a start failure leaves no task behind and a retry plays`（不新增 ctest 目标）。既有四条断言语义不变，C3 按 #625 扩展 4 条仪表零值断言，ADR 0011 末尾补记同步。

## 时点注记（2026-12-26，候选 04 PR-B 切歌会话结构收敛）

1. **切歌状态与门闩收敛**：`SwitchSession`（`sdk/SwitchSession.h/.cpp`）唯一持有切歌会话状态（`m_phase` 4 相、`m_everPending`、`m_origin`、候选 `m_candidateUids` + `m_cursor`、`m_playOverride`、`m_failureTerminal` 等），`MusicPlayList` 删 `m_pendingSwitch` / `m_switchPending` / `m_switchGeneration`，同步路径与 pending 续做共用同一泵 `MusicPlayList::runSwitchPump`（单循环消费 `SwitchSession::step` 返回的 7 种 `Decision`）。`MusicPlayer` 删 `m_switching` / `m_pendingPlayOverride` / `m_pendingSkipTerminal` 与 `endSegmentSwitch`，同步与 pending 的 commit / 失败终态统一由 `applySwitchOutcome(const SwitchSettlementInfo &, bool hadPending)` 执行（内部只 `switch (TerminalAction)`，真值表为 `SwitchSession::decideCommit` / `decideTerminal`）。
2. **Q4 compaction 候选缺陷闭环核对**：PR-A 已将候选序改为 `candidateUids` 并在泵的 `ResolveCandidate` 分支以 `findTrackByUid(d.uid)` 实时解析（已删项返回 `nullptr` 即 `CandidateSkipped` 跳过），PR-B 保留该结构并收进 `SwitchSession::m_candidateUids` + `m_cursor`。已 grep 核对本规格与 `doc/player-state-contract.md`：两份现行规格中均无「compaction 后可能跳错一首」的未闭环旧注记残留（既有行中的 `m_switching` 等旧名仅作为已删除的历史消歧说明出现）。
3. **不变边界**：`SOUNDBRIDGE_ABI_VERSION` 仍为 2，`PlayerCallbacks` 与公开 `sdk/include/soundbridge/` 头一字不动，`MusicPlayListCallback` 回调总数仍为 5 个（仅内部 `onPendingSwitchSettled` 载荷改为 `const SwitchSettlementInfo &`）；欠流 / 静音窗口判据零变化（重审见 §4.2 落点消歧注记），ctest 15 目标与 `TIMEOUT` 不变。

## SwitchSession 状态机判据三载体补齐时点注记（T-03，2026-12-28）

本注记仅追加新节，不改本文件任何历史行。`sdk/test/unit/test_switch_session.cpp` 保持零测试逻辑改动（13 个 `TEST_CASE` 语句与断言原样不动、相对基线 0 删除行、纯新增 13 行标准单行 `// 能红变异` 注释紧贴各 `TEST_CASE`），并用 **11 个独立变异**（PR #694 的 `M1`–`M10` 加补判据 09 盲区的 `M-09`）逐一在 `UnitTests` 中以 `-tc=<精确用例名>` 独立进程实测覆盖全部 13 例。套件为 `SwitchSession`（归 ctest 目标 `sdk_unit_tests`）。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| 01（step 空候选走 exhaustedFailure） | `SwitchSession` | `01 sync commit publishes without settlement` | 30 | `M10`：`step` 空候选分支返回裸 `Done` 不走 `exhaustedFailure` |
| 02（pending 失败续做 settlement 标记） | `SwitchSession` | `02 pending commit clears isPending before PublishSelection` | 18 | `M2`：pending 失败续做 `d.thenEmitSettlement = everPending` 改 `false` |
| 03（非反馈事件与迟到 BoundedOpenFinished 去重） | `SwitchSession` | `03 late and duplicate feedback is ignored` | 52 | `M3`：`isStaleFeedback` 的 `!isFeedback` 额外放行 `BoundedOpenFinished` |
| 04（进入 Settling 后 isPending 清零） | `SwitchSession` | `04 pending failure resumes and can go pending again` | 19 | `M1`：`transitionTo` 的 `m_pendingFlag` 判等宽化含 `Settling` |
| 05（pending 续做提交发布 settlement 标记） | `SwitchSession` | `05 pending failure then sync commit still settles once` | 17 | `M2`：pending 失败续做 `d.thenEmitSettlement = everPending` 改 `false` |
| 06（Settling 非 pending 原子旗标同步） | `SwitchSession` | `06 exhaustion emits Failed at most once and honors clearSeatSelection` | 69 | `M1`：`transitionTo` 的 `m_pendingFlag` 判等宽化含 `Settling` |
| 07（PlayOverrideEvent 不置 pending 位） | `SwitchSession` | `07 playOverride three states and decideCommit full table` | 209 | `M8`：`PlayOverrideEvent` 分支末尾补写 `d.pending = true` |
| 08（Request 继承 playOverride 而非 None） | `SwitchSession` | `08 playOverride inherits on supersede and clears on terminal or cancel` | 22 | `M4`：`Request` 的 `inherited` 三元两臂对调 `None` 与 `m_playOverride` |
| 09（CandidateSkipped 后游标推进取下一候选 uid） | `SwitchSession` | `09 uid cursor skips removed candidates without backtracking` | 13 | `M-09`：`nextCandidateOrExhausted` 的 `++m_cursor` 改为 `m_cursor += 0` |
| 10（随机取牌后禁止同袋重洗标记） | `SwitchSession` | `10 random draw and allowReshuffle burst discipline` | 27 | `M6`：随机取牌后 `m_randomAllowReshuffle = false` 改 `true` |
| 11（Cancel settlement 上报清零后 playOverride） | `SwitchSession` | `11 cancel semantics and idempotence` | 22 | `M9`：`Cancel` settlement 的 override 实参改传清零前的 `beforeClear` |
| 12（decideTerminal 的 Pause 不自动起播） | `SwitchSession` | `12 decideTerminal full table and Pause precedence` | 236 | `M5`：`decideTerminal` 去掉 `Pause` 分支落入 `else` 默认 |
| 13（旧 opId 迟到失败反馈按 stale 丢弃） | `SwitchSession` | `13 stale FailureReported after superseding Request cannot perturb new session` | 15 | `M7`：`isStaleFeedback` 的 `opId` 不等守卫加 `false &&` 屏蔽 |

基线与红集口径：13 例 clean 实测合计 **749 断言**、`skipped=0`；`M-09` 精确改法为 `++m_cursor;` → `m_cursor += 0;`（实测红集 `{03,04,05,06,08,09,13}`，补齐了 `M1`–`M10` 红集并集遗漏的判据 `09`）。各用例主映射变异均保证该例在 `-tc=` 单跑下变红，变异连带触发的其余红例如实记录于 PR `res` 完整红矩阵，不作「只红一例」的虚假声明。

### 11 个变异的精确唯一锚点（应用前均核 `count(old) == 1`，位于 `sdk/SwitchSession.cpp`）

`M1`：

```text
old:
    m_phase = next;
    m_pendingFlag.store(next == Phase::Pending, std::memory_order_release);
new:
    m_pendingFlag.store(next == Phase::Pending || next == Phase::Settling
                            || (next == Phase::Idle && m_phase == Phase::Settling),
                        std::memory_order_release);
    m_phase = next;
```

`M2`：

```text
old:
            d.thenEmitSettlement = everPending;
new:
            d.thenEmitSettlement = false;
```

`M3`：

```text
old:
    if (!isFeedback) {
new:
    if (!isFeedback || event.kind == Event::Kind::BoundedOpenFinished) {
```

`M4`：

```text
old:
        const PlayOverride inherited = wasPending ? m_playOverride : PlayOverride::None;
new:
        const PlayOverride inherited = wasPending ? PlayOverride::None : m_playOverride;
```

`M5`：

```text
old:
    if (playOverride == PlayOverride::Play) {
        directive.autoPlay = true;
    } else if (playOverride == PlayOverride::Pause) {
        directive.autoPlay = false;
    } else {
new:
    if (playOverride == PlayOverride::Play) {
        directive.autoPlay = true;
    } else {
```

`M6`：

```text
old:
        m_randomAllowReshuffle = false;
new:
        m_randomAllowReshuffle = true;
```

`M7`：

```text
old:
    if (event.opId != m_activeOpId) {
new:
    if (false && event.opId != m_activeOpId) {
```

`M8`：

```text
old:
            // switch_open_pending_total，override 覆盖不是转 pending）。
            m_playOverride = event.playOverride;
            d.handled      = true;
new:
            // switch_open_pending_total，override 覆盖不是转 pending）。
            m_playOverride = event.playOverride;
            d.handled      = true;
            d.pending      = true;
```

`M9`：

```text
old:
        ++m_generation;
        m_playOverride    = PlayOverride::None;
        m_failureTerminal = SwitchFailureTerminal::NotApplicable;
        m_everPending     = false;
        m_candidateUids.clear();
        m_cursor               = 0;
        m_randomAllowReshuffle = true;
        transitionTo(Phase::Idle);

        if (event.notify) {
            Decision d(Decision::Kind::EmitSettlement);
            d.info = SwitchSettlementInfo(SwitchSettlement::Cancelled, origin, PlayOverride::None,
                                          terminal);
    
new:
        ++m_generation;
        const PlayOverride beforeClear = m_playOverride;
        m_playOverride    = PlayOverride::None;
        m_failureTerminal = SwitchFailureTerminal::NotApplicable;
        m_everPending     = false;
        m_candidateUids.clear();
        m_cursor               = 0;
        m_randomAllowReshuffle = true;
        transitionTo(Phase::Idle);

        if (event.notify) {
            Decision d(Decision::Kind::EmitSettlement);
            d.info = SwitchSettlementInfo(SwitchSettlement::Cancelled, origin, beforeClear,
                                          terminal);
    
```

`M10`：

```text
old:
        if (m_candidateUids.empty() && !m_randomBag) {
            // 空候选非 Random 与「同步候选耗尽」同义：统一走 exhaustedFailure 清全部会话字段
            // （everPending 刚置 false，故返回 Done 且零 settlement）。
            return exhaustedFailure();
        }
new:
        if (m_candidateUids.empty() && !m_randomBag) {
            Decision d(Decision::Kind::Done);
            return d;
        }
```

`M-09`：

```text
old:
    ++m_cursor;
    if (m_cursor < m_candidateUids.size()) {
new:
    m_cursor += 0;
    if (m_cursor < m_candidateUids.size()) {
```

## MusicPlayList pending 切换三判据串行模型对齐与 D-1 判据表时点注记（T-05，2026-12-28）

本注记只追加新节，不改本文件历史行及前文 T-03 小节文字。`sdk/test/unit/test_switch_pending.cpp` 的以下 3 个 `MusicPlayList Pending Switch` 用例完成测试驱动模型对齐：消除主线程直调 `*Sync` 与工作线程泵并发读写 `ActiveAttempt` 等状态的未定义行为（原 TSan 基线 8 条 data race warning 全部根除），用测试局部门控数据源 `OpenGateDataSource`（经公开 `trackRefForTest` 替换目标轨道 `processProperties.source`）的 cv 门闩与 `release()` 回执替代固定盲睡，所有 `*Sync` 调用经 `workQueue.syncRunTask` 在工作队列线程执行，所有断言统一在主线程执行且**期望值字面、断言宏数量与冻结边界（Q13、§3.3、`:385`）一律不变**。生产代码零改动。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| pending 被同步 commit 取代后 `switchPending` 立即保持 false 且不被迟到回投改写 | `MusicPlayList Pending Switch`（目标 `sdk_unit_tests`） | `superseding pending with synchronous commit keeps switchPending false` | 18（18 → 18，断言零增删、期望值字面不变） | `T5-M1`：`SwitchSession` `CommitFinished` 成功分支的 `transitionTo(Phase::Idle)` 改为 `transitionTo(Phase::Pending)`（实测红本例与用例 3） |
| pending 被同步失败取代后 `switchPending` 保持 false 且恰好回调一次 openFailure | `MusicPlayList Pending Switch`（目标 `sdk_unit_tests`） | `superseding pending with synchronous failure keeps switchPending false` | 18（18 → 18，断言零增删、期望值字面不变） | `T5-M2`：`MusicPlayList::reportPlaybackOpenFailure` 的 `if (m_callback != nullptr)` 改为 `if (false)`（实测红本例与用例 3，用例 1 绿） |
| pending 失败续做在 compaction 后按 uid 解析候选而不取错位诱饵项 | `MusicPlayList Pending Switch`（目标 `sdk_unit_tests`） | `pending failure continuation resolves candidates by uid across compaction` | 29（29 → 29，断言零增删、期望值字面不变） | `T5-M3`：`SwitchSession::nextCandidateOrExhausted` 的 `++m_cursor;` 改为 `m_cursor += 2;`（实测只红本例） |

两套件（`MusicPlayList Pending Switch` 与 `MusicPlayer Pending Switch`）合并口径保持 **27 例 / 456 断言 / `skipped=0`**。本地 TSan（`TSAN_OPTIONS=halt_on_error=1`、无任何 tsan suppression、`-O1`）下两套件连跑 5 次全部 `rc=0` 且 0 条 TSan warning。以上变异均为测试判据锚定变异而非生产缺陷修复，按 D-3 逐变异在工作区实测变红后 `git checkout --` 还原生产文件并复跑绿，完整四字段 `res` 与重放脚本见对应 PR。

### 三个变异的精确唯一锚点（应用前均核 `count(old) == 1`）

`T5-M1`（文件 `sdk/SwitchSession.cpp`）：

```text
old:
            m_randomAllowReshuffle = true;
            transitionTo(Phase::Idle);

            Decision d(Decision::Kind::PublishSelection);
new:
            m_randomAllowReshuffle = true;
            transitionTo(Phase::Pending);

            Decision d(Decision::Kind::PublishSelection);
```

`T5-M2`（文件 `sdk/MusicPlayList.cpp`）：

```text
old:
    if (m_callback != nullptr) {
        m_callback->onPlaybackOpenFailed(
new:
    if (false) {
        m_callback->onPlaybackOpenFailed(
```

`T5-M3`（文件 `sdk/SwitchSession.cpp`）：

```text
old:
    ++m_cursor;
    if (m_cursor < m_candidateUids.size()) {
new:
    m_cursor += 2;
    if (m_cursor < m_candidateUids.size()) {
```

## pending 取消路径门控化替换判据表时点注记（T-06，2026-12-28）

本注记仅追加新节，不改本文件历史行与前文 T-03、T-05 小节文字。本节覆盖 T-06 在 `sdk/test/unit/test_switch_pending.cpp` 的 `MusicPlayList Pending Switch` 中完成固定盲睡消除的 3 个既有判据（与 T-05 改造的 3 个用例互不重叠）：复用 T-05 已合入的 `OpenGateDataSource` / `attachOpenGate` / `drainPostedCallbacks`（零重复定义），取消或移除目标前先 `gate->awaitEntered()` 确保 IO 线程已卡在门控 `acquire()` 内，取消后按 `gate->openGate()` → `gate->awaitReleased()` → `drainPostedCallbacks(workQueue)` 确定性等待迟到回投入队并被工作线程消费丢弃，替代原 `500ms` / `350ms` / `300ms` 固定盲睡与 `ScopedOpenDelay` 注入。三个用例全部原断言期望值、断言计数与冻结边界（Q13、§3.3、`:385` 的 `== tcBaseline + 1`）零改动。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| `stopCurrentTask` 取消 pending 后迟到 open 结果被丢弃且仅产生 1 次取消 settlement | `MusicPlayList Pending Switch`（目标 `sdk_unit_tests`） | `stop cancels a pending switch and the late result is dropped` | 14（14 → 14） | `T6-M1`：`MusicPlayList::cancelPendingSwitch` 的 `Event::Kind::Cancel` 改为 `Event::Kind::PlayOverrideEvent` |
| `removeTrackSync` 移除 pending 目标等效取消且迟到回投不恢复任务 | `MusicPlayList Pending Switch`（目标 `sdk_unit_tests`） | `removing the pending target cancels the switch` | 14（14 → 14） | `T6-M1`：`MusicPlayList::cancelPendingSwitch` 的 `Event::Kind::Cancel` 改为 `Event::Kind::PlayOverrideEvent`（与上行共用同一变异，各自 `-tc=` 单跑实测变红） |
| 公开 `cancelPendingSwitch` 幂等且 `notify=false` 时不发取消 settlement | `MusicPlayList Pending Switch`（目标 `sdk_unit_tests`） | `cancelPendingSwitch is public, idempotent and honors notify flag` | 20（20 → 20） | `T6-M1`：`MusicPlayList::cancelPendingSwitch` 的 `Event::Kind::Cancel` 改为 `Event::Kind::PlayOverrideEvent`（与上两行共用同一变异，含逗号用例以无逗号通配 `-tc=cancelPendingSwitch is public*` 单跑实测变红） |

`T6-M1` 精确改法（位于 `sdk/MusicPlayList.cpp` `cancelPendingSwitch`，已核全文 `count(old) == 1`）：

```text
old:
    SwitchSession::Event event(SwitchSession::Event::Kind::Cancel);
new:
    SwitchSession::Event event(SwitchSession::Event::Kind::PlayOverrideEvent);
```
