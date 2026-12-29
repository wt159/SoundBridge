# 本地文件边解边播规格

> 来源：wayfinder 地图 [#42「本地文件真·边解边播的规格与架构决策」](https://github.com/wt159/SoundBridge/issues/42)，
> 由 #43–#54 十二张票的决策折叠而成。2026-11-05 收口。
>
> **本文件是规格，不是实现。** 用例、断言与代码改动走图外执行票；实现清单见第 9 节。
> 术语以 [`GLOSSARY.md`](../GLOSSARY.md) 为准；难逆转的架构决策见
> [`docs/adr/0003`](../docs/adr/0003-incremental-supply-contract.md)。

## 1. 目的地与范围

让本地音频文件的播放满足**边解边播**这一数据供给契约：解码与消费并行推进，播放期间为当前曲目持有的音频数据量不随素材时长增长。

- **只含本地文件**。网络流 / URL / HTTP 数据源 / 边下边播 / 断线重连不在范围内。**2026-11-11 补充**：网络音频源（URL）接入已由 [地图：网络音频源（URL）接入规格与全谱系架构决策](https://github.com/wt159/SoundBridge/issues/118) 单独收口，规格见 [`doc/network-audio-source-spec.md`](network-audio-source-spec.md)；本文件范围、判据与表格一字不动。
- 播放器状态机与 app UI（`PlayerState` 三态、`durationMs == 0` 的显示与 seek 禁用、事件回调语义）不在本图范围内；**该独立地图 [#75](https://github.com/wt159/SoundBridge/issues/75) 已于 2026-11-07 收口**，结论见 [`doc/player-state-contract.md`](player-state-contract.md) 与 [ADR 0004](../docs/adr/0004-player-state-three-values.md)。
- 设备抽象 `IAudioSink`、听感与重采样质量、格式扩展与提取器插件化不在范围内。
- 用例与断言的实现不在本图内；本文件只给判据与决策。
- ~~**#8「support stream programme」保持 OPEN** 作目的地锚点。~~ 其正文 *Streaming decoding and playback scheme for local music players* 讲的是本地文件边解边播，旧文档里的「网络流」是措辞偏差。**2026-11-08 补充**：该功能已由 E 链 #55–#69（PR #69，2026-11-06 合并）完整落地，当时保持 OPEN 只是锚点约定，**不代表功能未完成**；网络流 / URL 数据源属本规格界外，若要做得另开新票重新裁决，不要挂到 #8 上。**2026-11-08 终态**：经用户拍板，[#8](https://github.com/wt159/SoundBridge/issues/8) 已 **CLOSED**，「保持 OPEN 作目的地锚点」的约定随之终止，依据见该票 [resolution comment](https://github.com/wt159/SoundBridge/issues/8#issuecomment-6720428994) 与 [#42](https://github.com/wt159/SoundBridge/issues/42) 的约定终止 comment；上方删除线保留 #42 收口时的历史措辞。关票不代表功能回退或本规格范围变化，此后仓库 OPEN 票为 0。

### 1.1 现状基线（2026-11-04 实测）

生产链 `MusicPlayList::startStreaming()` 直接 `AudioStreamDecoder::start(extractor)`（`MusicPlayList.cpp:346-378`），逐帧 PCM 写 256 KB ring，**不经过 `AudioDecodeProcess`**；全量 PCM 只存在于测试 / 探针用的 `AudioDecodeProcess`。真正随音频长度增长的是**整首压缩 payload 全量常驻**：extractor init 逐包存入 `m_packetizedMetaBuf`，`getMetaData()` 再拼一份等长缓存。所以本次改造要取消的是「整首压缩 payload 常驻」，不是「全量 PCM 解码」。

## 2. 术语

canonical 术语是 **「边解边播」**：一种数据供给契约，解码与消费并行推进，播放期间为当前曲目持有的音频数据量不随素材时长增长。它不是可切换的播放模式，也不表达音频来源是否来自网络。

`_Avoid_`：流式、流式播放、流式解码、网络流。代码符号（`startStreaming` / `AudioStreamDecoder`）保留历史命名，属于已知代价，不回改。

其余词（包、提取器、标称时长、解码时长、坏数据降级）沿用 `GLOSSARY.md`，本文件不另造术语。判据口径（峰值内存、首播延迟、稳态窗口、切换开销）含实现细节，**不进词表**。

**验收口径**（#46）：播放期间 SDK 为当前曲目持有的音频数据（压缩 payload 与 PCM）峰值字节数与素材时长无关，只由固定容量 ring、单个包和解码器内部缓冲决定；且解码在消费端取走 PCM 的同时继续推进。两个反例：① 素材时长翻倍而峰值内存随之增长 → 不满足；② 解码必须整体结束才有 PCM 可消费 → 不满足。

关键区分：**读过 ≠ 常驻**。允许启动前扫全文取标称时长，不允许整首压缩数据留在内存；#47 Q9 进一步收紧为「任何随包数增长的索引 / 时间轴结构都不允许常驻」。

## 3. 层间契约（#47）

| 层 | 持有状态 | 谁推进 / 传递单元 | 失败如何传播 |
|---|---|---|---|
| 提取器 / 包工厂 | 格式能力、声明 spec、标称时长、`DataSource` 句柄；init 期只读扫描**只留 O(1) 定长摘要** | 被解码线程 pull `nextPacket()`，不主动推；单元 = **单个压缩包**（边界仍是音频负载唯一表示） | 上抛为解码错误，不新增错误码 |
| 解码器 | demux 句柄（`fmt` / `avioCtx` / `AvioData`）、首帧实测权威 spec、惰性重采样器 | 解码线程独占、播放期存活；`availableWrite < minWriteSpace` 时暂停 demux；逐帧 PCM 写 ring | 单一汇总 `RunDecodeResult` → `setError` → `handleDecodeError`；EOS = 包耗尽 + ring 排空 |
| ring + 消费端 | 单调 `m_readPos`（本段内计数）、`segmentBaseBytes`、设备 spec | 10 ms 定时 push 读 4096 B（驱动模型不变）；首播阈值 = ring 可读量 ≥ 4096 B | 只消费不判错 |

- **包为唯一层间单元**，demux 句柄从 init 期栈上局部移到解码侧、播放期存活；`nextPacket()` 单包迭代取代全量 vector；`getPacketizedMetaData()` 的全量 vector 语义废止。
- `getMetaData()` 退出生产链（仅测试量测仪器可用）；`getPacketizedMetaData()` 保留测试专用；`AudioDecodeProcess` 保留为量测仪器，改为遍历包工厂拼整段；**不新增同步 `decodeNext` / `pullPacket` 入口**（#18 继续成立）。
- `positionMs = (segmentBaseBytes + m_readPos) / bytesPerMs`：`segmentBaseBytes` 是消费端 O(1) 段基准、seek / 切歌时更新，**不是 ring 成员**（否则 `reset()` 归零 `m_readPos` 会让位置回 0）。`durationMs` 由提取器 init 期给出、播放期间不变、允许 `0` 表示未知。
- 背压只停在解码线程（写 ring 处等待，连带暂停 demux）；首播阈值 4096 B；**不改消费端 10 ms 定时 push**；高 / 低水位具体数值属实现参数。
- 首帧实测 spec 无条件覆盖声明 spec、惰性重采样器留解码器；失败与 EOS 由解码侧**单一汇总**。
- 五种「不可增量」格式（m4a / asf / wma / ape / mkv）统一契约、init 期可只读扫描，但**索引与逐包时间轴产物必须 O(1)**，播放期按 offset 现场重算包边界。

> **首播门槛时点注记（2026-11-16，地图 #173）**：本节「首播阈值 = ring 可读量 ≥ 4096 B」是定稿时点的字节口径；现行裁定改为**时间口径**——冷启动在设备 `start()` 前攒 150 ms（按设备 spec 换算，下限 4096 B），等待上限 300 ms，超时照常起播。判据与落点见 [`doc/buffering-switching-spec.md`](buffering-switching-spec.md) §2 / [`docs/adr/0008-prefill-threshold-and-underrun-observability.md`](../docs/adr/0008-prefill-threshold-and-underrun-observability.md)。**本节既有行一字不动**。

## 4. 生命周期、所有权与线程约束（#51）

### 4.1 状态迁移表

| 事件 | 前置 → 后置 / 动作 | 拒绝与合并规则 |
|---|---|---|
| `play` | IDLE / STOPPED → PLAYING：设备 `open` → `start` → `startConsumer`；创建当前任务 ring + decoder，`start()` 先 stop+join 旧线程 | shuttingDown 全拒；stop 期间排队到 stop 完成后执行 |
| `stop` | PLAYING / PAUSED / SEEKING → STOPPED：`stopConsumer` → `clearQueue` → 设备 `stop` / `close`；清 ring、**不 drain** | 幂等；旧 PCM 全丢弃 |
| `pause` / 恢复 | PLAYING → PAUSED：`stopConsumer` → 设备 `stop`，**设备保持 open、播放任务与 ring 保持存活**；PAUSED → PLAYING：**复用已打开设备**（不得再 `open`）→ `start` → `startConsumer` | 与 `play` 同一入口（按当前状态分支）；STOPPED / IDLE 下 `pause` 无操作 |
| 切歌（含自动跳轨） | PLAYING / ERROR → SWITCHING → PLAYING：`clearQueue` → 更新 `segmentBaseBytes` → **新任务 `start()` 之前销毁旧 ring**；新曲首帧后重新起算稳态窗口 | switching 期间 seek 显式丢弃；EOS / 自动跳轨沿用一次门闩，按 `ErrorAction::SkipTrack` 触发（**不看 recoverable**） |
| `seek` | PLAYING → SEEKING → PLAYING：控制线程置 `m_abortDecode` / `m_seekRequestMs`，解码线程在 consumer 静默窗口内 `reset()` ring 并更新 `segmentBaseBytes`，同线程轮询重放、**不 join** | 连续 seek 后一次覆盖前一次；`durationMs==0` → 显式 `INVALID_OPERATION`；IDLE / ERROR 早退 |
| EOS 汇总 | 解码侧单一汇总，包耗尽 + ring 排空后发一次 | 不新增错误码 / 时机；已消费 PCM 算数、不回滚不重播 |

基准 = `MusicPlayerState`；`PlayerState` 与 `StreamDecoderState` 只作投影 / 诊断，**不新增状态机**。

> **2026-11-07 术语回填（地图 #75）**：本表中的 `IDLE / ERROR / SWITCHING / SEEKING` 是**播放任务状态**（单次任务的解码 / 切换诊断），不是对外播放状态；对外只有 `Playing / Paused / Stopped` 三态，切歌前后均为 Playing、不闪 Stopped，错误由 `onError` 表达。术语见 `GLOSSARY.md`，契约见 [`doc/player-state-contract.md`](player-state-contract.md) §2；**本迁移表一字不动**。

### 4.2 生命周期硬约束

控制事件经 WorkQueue 单线程串行、每次 `start()` 新建解码线程且先 stop/join、seek 同线程轮询不 join，是唯一形态。`m_abortDecode` 是**唯一取消信号**（`RunDecodeResult::Abort` 只是结果），只由控制事件所在 WorkQueue 线程置位；**join 必须由发起新任务的同一线程在新任务启动前完成，禁止 detach / 后台 join**。自动跳轨不新增并发机制：旧解码线程 join 允许延后到下一次切歌或析构，但旧任务必须在 EOS 汇总后停止写 ring、且不得持有新曲 ring。

**析构的时序（issue #70）**：「析构例外」只表示关闭动作不必再排队，**不表示可以绕过串行**。`m_workQueue` 是 `Impl` 的成员，其自身析构里的 `stop()` + `join()` 发生在 `~Impl` 函数体**之后**；若函数体直接关设备，就会与队列线程中尚未执行完的 `_stop` 并发进入 `SDL_CloseAudioDevice`，同一个 `m_deviceID` 被释放两次（堆损坏 `c0000374`）。因此析构必须在函数体内先 `m_workQueue.shutdown()` 让控制队列静止（join 掉在跑的 `_stop` / `_play`），再调 `_releaseAudio()`。设备关闭只保留 `_releaseAudio()` 这一个出口，`_stop` 与析构共用它；析构之后再无任何线程会碰设备。

### 4.3 所有权清单

| 对象 | 创建者 | 拥有者 | 销毁 / 清理时机 | 跨曲目延续 |
|---|---|---|---|---|
| `AudioRingBuffer`（262144 B） | 消费端 | **当前播放任务独占** | 新任务 `start()` 之前引用计数归零；stop / 切歌 / seek 时 `reset()` 清数据 | **否**，不得复用实例 |
| `AudioStreamDecoder` | `MusicPlayList` | 当前任务 | 随任务；join 由发起新任务的线程在启动前完成 | 否 |
| demux 句柄 | 解码侧、播放期创建 | 解码器 | 解码任务退出时释放 | 否 |
| `MusicProperties` / prev+next 预缓冲 | `MusicPlayList` | `m_musicListProperties` + `m_curMusicProperties` | 引用计数归零 | **只留曲目元数据**（路径 / spec / 标称时长），不留 ring / decoder 实例 |
| 设备队列 / `AudioDevice` | `MusicPlayer` | 播放器 | `clearQueue` + `close` | 否 |
| `segmentBaseBytes` | 消费端 | 消费端 O(1) 段基准、**非 ring 成员** | 随任务 | 否；seek / 切歌时更新 |

旧任务软取消后已写进 ring 的 PCM **一律丢弃、不播完**（seek / 切歌 / stop 都清 ring 与设备队列）。切歌窗口不进首播判据，单独记「切换开销」、不设阈值（与 init 扫描耗时同构），稳态窗口从新曲首帧交付后重新起算。

> **E4 部分解冻时点注记（2026-11-16，地图 #173）**：E4「prev/next 预缓冲只留元数据」的稳态部分不变；新增的解冻只允许**旧任务延迟退出**（abort 不 join、单槽退役、消费拍在旧线程退出后回收），**不预解下一首**。所有权与峰值豁免见 [`doc/buffering-switching-spec.md`](buffering-switching-spec.md) §5 / [`docs/adr/0009-switch-soft-cancel-and-peak-exemption.md`](../docs/adr/0009-switch-soft-cancel-and-peak-exemption.md)。**本节既有行一字不动**。

> **旧任务退役时点注记（2026-11-16，地图 #173）**：§4.1 `play` 行的「`start()` 先 stop+join 旧线程」与切歌行的「新任务 `start()` 之前销毁旧 ring」、§4.2 的「join 必须由发起新任务的同一线程在新任务启动前完成」、§4.3 表中 `AudioRingBuffer`「新任务 `start()` 之前引用计数归零」与 `AudioStreamDecoder`「join 由发起新任务的线程在启动前完成」、§4.4 的「join 在新任务启动前」，都是**定稿时点的同步 join 口径**。现行裁定改为软取消：旧任务只置取消位并移入单槽退役，**旧 ring 保活**；join 由退役线程退出后的消费拍（`isThreadFinished()` 为真才 join，消费拍上绝不等）、下一次切歌、`stop()` 或析构完成。不变的部分：旧任务在 EOS 汇总后停止写 ring、不持有新曲 ring、不预解下一首；状态迁移、判据数值、10 ms push 与「不给 ring 加 mutex」一字不动。口径见 [`doc/buffering-switching-spec.md`](buffering-switching-spec.md) §5.1 / [ADR 0009](../docs/adr/0009-switch-soft-cancel-and-peak-exemption.md)。

### 4.4 线程约束清单

| 接口 / 状态 | 允许线程 |
|---|---|
| ring `write()` / `nextPacket()` / demux 推进 | **解码线程**（唯一生产者） |
| ring `read()` / 10 ms `consumeAudioData` / 静音填充 | **WorkQueue 消费线程**（唯一消费者） |
| ring `reset()` | **仅解码线程**，且 consumer 处于 SEEKING / switching 静默窗口、不读 ring；与 `segmentBaseBytes` 更新同窗口完成 |
| 控制事件 `play` / `stop` / 切歌 / `seek` / 自动跳轨 | **WorkQueue 线程**（串行）；UI 线程只投递 |
| `AudioDevice` `open` / `start` / `stop` / `close` / `clearQueue` | **WorkQueue 线程**；析构例外须先 `m_workQueue.shutdown()` 静止队列，再走唯一出口 `_releaseAudio()`（见 4.2） |
| `m_abortDecode` 置位 / `join()` | 控制事件所在 WorkQueue 线程；join 在新任务启动前 |
| `MusicProperties` / signal 字段 / decoder state / `errorDetail` | `m_curMusicMutex`、atomic 字段、`m_errorMutex`；ring 本身无 mutex（SPSC） |

不改 10 ms push 驱动模型、不给 ring 加 mutex。`AudioRingBuffer.h:7-9` 的「reset 仅两线程静止」注释与现状不符，须由图外执行票更新。

### 4.5 数据源开合与持有（2026-11-22，地图 [#273](https://github.com/wt159/SoundBridge/issues/273)）

本地数据源（`FileSource`）是**可关闭、可重开、按引用计数存活**的资源。列表条目持有数据源对象与 extractor，但**不常驻打开的文件句柄**；常驻句柄数恒为 O(1)。本节只约束本地文件源，网络源界外（见本节末）。

**状态与计数**

| 量 | 语义 |
|---|---|
| `m_openRefs`（`FileSource` 私有，原子） | `0` = 句柄已关闭；`>0` = 句柄打开，值等于持有租约数 |
| `initCheck()` | 只表达「此刻可否读」：打开时 `OK`，关闭时 `NO_INIT`。**不区分**「未打开」与「不可用」——可重开性由计数与 `acquire()` 表达，不由 `initCheck()` 表达 |
| `acquire()` | 原子自增；从 `0` 变 `1` 时执行 `_wfopen` / `ifstream::open` 并重新求 `m_length`；打开失败则回退到 `0` 并返回 `NO_INIT`（找不到 / 不可用）/ `PERMISSION_DENIED` / `NO_MEMORY`（句柄或内存耗尽）/ `UNKNOWN_ERROR`。已打开时只自增，不重复打开 |
| `release()` | 原子自减；归零时 `fclose` / `close` 并置 `m_length = -1`；不归零不关 |

`acquire()` / `release()` 只出现在内部头（`sdk/extractor/DataSource.hpp`、`FileSource.h` 均不在 `sdk/include/`），**不触及公开 ABI**，`SOUNDBRIDGE_ABI_VERSION` 保持 2。失败不新增对外错误码，由调用点映射为既有 `FileOpenFailed`（语义见 `doc/player-state-contract.md` §4.1 的补充条文）。

**租约（`SourceLease`）**

- `PlaybackTask` 持有一个 `SourceLease`：构造调用 `acquire()`，析构调用 `release()`。
- 成员声明顺序固定为 `owner`（最前）、`lease`、`ring`、`decoder`（最后）。析构逆序 ⇒ **decoder 先析构**（其析构函数 `stop()` 内 join 解码线程），**随后才释放租约**。「关闭晚于 join」由声明顺序结构性保证，不依赖各收尾点自觉。
- 同一 `MusicProperties` 可被先后两个任务持有（重播同一曲、自动补位回到原曲）：两个租约使计数为 2；旧任务 join 后的 `release()` 只降到 1，**不会关掉新任务正在读的句柄**。
- 收尾路径（`stopCurrentTask` / `joinRetiredTask` / `reapRetiredTaskIfFinished`）**不需要**显式 `close()`，也不允许写「owner 指针不同才关」这类守卫——同一性判断已由计数取代。

**探测后关闭**

- `addMusicInternal` 的次序不变：打开 → `initCheck` → 建 extractor → 取 `AudioSpec` / `durationMs` → 入列。`addTrack` 的失败契约、`durationMs` 与 `AudioSpec` 的来源都不变。
- `getAudioSpec()` 之后立即 `release()` 探测租约。WorkQueue 串行，因此**扫描期峰值句柄数 = 1**；条目只保留数据源对象、extractor 与已解析元数据。
- **构造租约**（实现补记，2026-11-22）：`FileSource` 构造成功即持有 1 个租约，以保持既有「构造即可读」的直连用法（测试 fixture、诊断工具）不变；探测结束对同一次持有调用 `release()` 即归零关闭。`acquire()` 仍只在 `0 → 1` 时真正打开。
- 播放前 `acquire()` 由 `SourceLease` 构造触发，发生在 `replacePlaybackTask` 内、`decoder->start()` **与 `retireCurrentTask()` 之前**（后者是 #276 的硬要求：失败时旧任务不得被退役）；任务建成后接管该租约。本节只规定「失败时不得 `start()`，任务不入 `m_currentTask`」，失败的上报与状态语义见 [`player-state-contract.md`](player-state-contract.md) §4.1。

> **重开执行线程（2026-11-23，地图 [#285](https://github.com/wt159/SoundBridge/issues/285) / [#287](https://github.com/wt159/SoundBridge/issues/287)）**：ADR [0020](../docs/adr/0020-switch-open-bounded-wait.md) 起，`acquire()` 可能在专用 IO 执行器线程执行（控制线程有界等待 50 ms，超时转 pending）；`release()` 仍在任务析构 / 控制线程。`FileSource` 的 `m_openRefs` 与 `m_lock` 已覆盖这对跨线程调用，**零读窗口**与**关闭晚于 join** 两条不变量不变。上文「发生在 `replacePlaybackTask` 内、`decoder->start()` 与 `retireCurrentTask()` 之前」的次序不变：`begin` 阶段在 IO 执行器完成 `acquire()`，`commit` 阶段才退役旧任务并 `start()` 新解码器；失败仍不 `start()`、不入 `m_currentTask`。

> **不预取（2026-11-23，地图 [#285](https://github.com/wt159/SoundBridge/issues/285) / [#288](https://github.com/wt159/SoundBridge/issues/288)）**：本节租约模型的持有者维持两个（当前任务 + 退役保活任务），**不引入预取槽**——句柄预算推理、`datasource_open_peak` 判据（`<= 2`）与本节的计数语义全部不变。预取裁决与反悔条件见 ADR [0020](../docs/adr/0020-switch-open-bounded-wait.md) 决策 6。测试缝：`FileSource::setOpenDelayForTest(ms)` 注入慢 open（`acquire()` 入口、拿锁之前、原子读默认 0 的静态值，生产开销严格为 0；见 `doc/observability-contract.md` §5.2）。

**不变量**

1. **零读窗口**：关闭期间不得出现 `readAt`。m4a / asf / ape / mkv 的 FFmpeg AVIO 缓存 `ctx->size` 快照与 `eof_reached`（取证见 [`docs/research/datasource-reopen-facts.md`](../docs/research/datasource-reopen-facts.md)），关闭后继续读会得到旧长度或假 EOF，且**不报错**——是静默截断，不是崩溃。
2. **长度快照**：`m_length` 在每次 `acquire()` 时求值一次。文件在探测后变长会读不到追加部分，变短会短读或 `FAILED_TRANSACTION`；本图**不改**此语义，只在契约里写明。
3. **并发**：`FileSource::readAt` 的 `isOpen()` 检查在锁外，关闭的正确性由租约计数与 join 次序保证，不依赖 `FileSource` 内部互斥。
4. **次序**：禁止在 `decoder->stop()` 返回之前 `release()`（解码线程是 `readAt` 的唯一生产调用方）；禁止对正在被其他任务使用的条目做无条件 `close()`。

> **更正注记（2026-11-22，收口后审计）**：不变量 3 的后半句「正确性由租约计数与 join 次序保证」仍然成立，前半句「`readAt` 的 `isOpen()` 检查在锁外」已不描述实现。双轴 code-review 发现锁外读 `m_fp` / `m_file` 与 `acquire()` / `release()` 的写入构成数据竞争，`isOpen()` 检查已移入 `m_lock` 临界区（`FileSource::readAt` 开头，注释标注 `code-review 2026-11-22`）。这处改动**只消除竞争**，不改次序保证：互斥量不阻止在零读窗口内调用 `readAt`，那仍由租约与 join 次序结构性排除。

- **2026-11-25 扫描线程化（[地图：扫描不阻塞控制面](https://github.com/wt159/SoundBridge/issues/313) 收口，ADR [0021](../docs/adr/0021-scan-thread-model-and-handle-budget.md)）**：本节上文「WorkQueue 串行，因此**扫描期峰值句柄数 = 1**」的**理由已失效**——逐文件探测不再进入控制用 `WorkQueue`，改由一条专用扫描线程串行执行。数值在「扫描期无并发单条添加」情形下**仍为 1**（扫描线程同时只探测一个文件）；当扫描线程与控制线程各处理一条（扫描期用户单条 `addMusic` / `addTrack`）时，扫描窗口峰值上界为 **2**（扫描线程 1 + 控制线程 1）。「常驻句柄 O(1)」与「`getAudioSpec()` 之后立即 `release()`」两条结论不变。实现见 ADR 0021 决策 1–3，判据见 `observability-contract.md` §5.1。

**界外**：网络源（`HttpSource` / `UrlSource` / `HlsExtractor`）的连接生命周期与重连语义、设备重开、重采样链路。

## 5. 判据（#48）

| 判据 | 量测对象 | 表达式 / 失败条件 |
|---|---|---|
| 常驻上界 | 分配记账峰值：音频数据 + **一切随包数增长的结构**（索引 / 页表 / seek 表） | `peak ≤ 262144(ring) + P + 64KB(AVIO) + O(1) 摘要`；且 15 行任意长短素材对 `\|peak_long − peak_short\| ≤ P`。`P` = 15 行实测最大包字节数 ×2。超式或差值 > P 即红 |
| 并行 | 首帧 PCM 交付时刻的解码状态 | 交付首帧时解码未整体结束即绿；必须先解完才有 PCM 即红 |
| 首播延迟 | `AudioStreamDecoder::start()` → 设备首次 `write()` | 长短素材对该延迟差 `≤ 150ms`（复用既有绝对项；1% 相对项因延迟无标称基准不适用，**不另立容差**）。init 只读扫描耗时单独记「启动开销」，不进判据、不设阈值 |
| 欠流 | 稳态窗口（首帧后 → EOS 前，排除启动 / seek / 切歌）静音填充次数 | `== 0` 即绿；窗口外显式豁免 |

- 量测靠**新增分配记账**，不用进程 RSS；素材只用现有 15 行长短配对（3.7 s ogg ↔ 259 s wma，约 70 倍），不合成长音频。
- 判据落独立 suite（如 `StreamingBudget`，预计 ≤3 用例），由 `ctest -R sdk_` 覆盖，与 `MediaCoverage`（好文件 1%）/`BadInput`（坏文件 5pp）**三分**，不缠既有基线。
- 规格要求新增四个观测点：分配记账峰值、稳态静音填充计数器、start→首帧时间戳、init 扫描耗时；实现交图外执行票。
- **观测点覆盖边界（已知代价）**：`shouldFillSilence()` 不含「ring 空」条件，`got==0` 时静默跳过本轮、不填静音。因此静音计数器只覆盖 shuttingDown / switching / SEEKING 三类窗口，欠流判据实际判的是「稳态窗口内静音填充为零」，**不是「无欠流」**。不推翻 #48 定案，但规格必须写明，避免实现者误以为计数器抓得到欠流。
- 高 / 低水位具体数值属实现参数；m4a / mkv 现场重算包边界的 CPU 成本上界不在本规格设阈值，只记为独立指标；端到端 drift 仍未判，留作后续 effort 输入。

> **欠流观测时点注记（2026-11-16，地图 #173）**：新增独立计数器 `underrunTicks`（10 ms 拍中 ring 为空）与 `deviceWriteFailures`，只观测、不设阈值、不进门禁；`silenceFills` 的语义与 `== 0` 稳态判据**一字不动**。口径见 [`doc/buffering-switching-spec.md`](buffering-switching-spec.md) §4。**本节既有行与判据数值一字不动**。

## 6. seek 策略（#49）

| 档 | 格式 | 入口 | 精度 | 重解整首 | 内存约束 |
|---|---|---|---|---|---|
| native RA | FLAC / ogg-FLAC / Vorbis | `seekToSample` / `ov_time_seek`，播放期解码器实例原地定位 | 样本级 / 秒级 | 否 | demux 播放期存活、索引 O(1) |
| 顺序重放 | 其余 9 种 | 重启解码任务，`nextPacket()` 从起点按包迭代到目标、丢弃目标前 PCM | 受下述判据约束 | 是（不重建整首 payload 缓存） | 峰值不随目标位置增长（常驻上界） |

- 对外只保留按时间 `seekToMs`，目标 = 期望的已消费 PCM 时间（与 `positionMs` 同源）；不引入按包 / 按采样的第二套 API，也不引入相对定位。
- `durationMs == 0` → 内部按现有 `INVALID_OPERATION` 降级（`pos == 0` 例外）；目标超出可解内容 → EOS 汇总 `DataTruncated`。**降级只有这两类，不写「不支持 seek」**，seek 不新增错误码。
  - **2026-11-07 公开契约回填（地图 #75）**：`INVALID_OPERATION` 实为 `sdk_utils::status_t = -ENOSYS`，是内部降级码、**不对外暴露**；`soundbridge::Player::seek()` 保持 `void`，该场景对调用方表现为「空操作」：位置不回退、不发新回调、不改状态、不发 `onError`。调用方以 `duration() == 0` 判断不可 seek，不引入能力位。见 [`doc/player-state-contract.md`](player-state-contract.md) §7。
- 精度：① `|实际首帧时间 − target| ≤ max(target×1%, 150ms)`（复用 `RealMediaFixture::coverageToleranceMs()` 形式、不新造数值）；② `|seek 后交付 PCM 字节数 − 整段解码从目标点起的期望字节数| ≤ 同一容差折算字节数`。**不逐位一致**（现有零容差差分比的是累计标量，PCM 在 `drainUntilSettled()` 丢弃；逐位需新增能力且有损格式会假红）。
- SEEKING 静音沿用 #48 豁免；ring reset 时序、join、`Abort` 传播归第 4 节；EOS 用 `m_seekBaseMs + 解出时长` 与标称时长比，`durationMs == 0` 时 `haveNominal=false` 不报 `DataTruncated`。

## 7. 对坏输入规格的影响（#50）

[`doc/bad-input-spec.md`](bad-input-spec.md) 在增量路径下**整体成立、四条基石零改写**（B1 按解出多少帧不按格式分叉 / B3 错误码只表达原因 / B2 拒绝唯一出口 `createExtractor()==nullptr` / B4 量测走播放路径）。B4 反被加强：#47 后生产链与量测仪器同构。

- **唯一硬约束**：#47 新增的 init 期只读扫描**不得把可解性当判据** —— 坏包跳过继续扫、标称时长允许 `0`、扫描失败不返回 `nullptr`；工厂仍只按 `initCheck()` + 两个硬不变量拒绝。否则会给 B2 开第二个拒绝出口。
- 原 init 期判死的 m4a `moov` 断 / ogg 页链断，改判「播放期包耗尽 + ring 累计 0 字节 + EOS 汇总」，属 B1 兜底不是第二出口。
- EOS 原样成立、不新增时机，已消费 PCM 算数、不回滚不重播；零容差差分原样成立、不增能力（不扩展到 PCM 逐位）；「不可检测」清单零增删；**#48 的新观测点禁用作坏输入旁证**。
- §2.1 覆盖对照表不增行、不增用例，只补两处注（结构性不覆盖段的增量接缝说明；「上报链路与交互」行断言列补 `m_seekBaseMs + 解出时长`）。55 用例 **53 条原样、2 条只移断言位置**，零条换量测仪器、零条新增。

## 8. 回归基线迁移（#52）

| 原判据 / 基线 | 是否仍成立 | 替代 / 保持 | 用例改动 |
|---|---|---|---|
| 15 行 declared/measured 双向容差 `max(1%,150ms)` 且 ≤25% | 成立 | 仪器保留 `AudioDecodeProcess`，改为遍历包工厂拼整段；`measuredMs` 仍由 `getDecodeSpec()` 换算 | 0 |
| `good` 本次运行内实测 / `r × good ± max(5%×good,150ms)` / 5pp / 零容差差分 | 成立 | 数值全部原样 | 0 |
| P2 组 `ogg truncation` / `m4a moov` 的「工厂拒绝」断言 | 不成立 | 播放期包耗尽 + ring 0 字节 + EOS 汇总 | **2 条只移断言位置** |
| 其余 53 条 BadInput | 成立 | 不动 | 0 |
| #48 四条判据 / #49 seek 精度 | 新增 | 落独立 suite + 四个观测点 | 新增 ≤3 条 |

- **迁移顺序 = 线性四步，不并行双跑**：① 加四个观测点 → ② 切增量实现 → ③ 迁移 2 条断言 → ④ 全量回归。仓库无 feature flag / 双跑机制，新增机制成本高于收益。
- **CI 不拆快集 / 全量集**（沿用「决定不削用例」）；`TIMEOUT 180` 只挂在 `sdk_unit_tests`，保持不动；不新增耗时 gate；`Report coverage matrix numbers` 不改。
  **2026-11-06 更正**：全量 `UnitTests` 涨到 184 s 后该约定失效（`sdk_unit_tests` 实测 180.03 s 超时），
  已按套件耗时拆成 `sdk_unit_tests`（快集）/ 坏输入四段 / `sdk_streaming_tests` /
  `sdk_interaction_tests`，各自设超时；`coverage` 经由 `ctest -R sdk_` 仍全跑，覆盖面不变。
  **2026-11-07 追加**：坏输入 55 例按实测耗时切成四段（`sdk_badinput_{rejection,frames,duration,tags}_tests`，
  各 `TIMEOUT 120`），只为让 `ctest -j4` 的关键路径不再钉在单进程 94 s 上；用例数不变。
- **事实更正**：`sdk-coverage.yml` 实际跑的是 `cmake --build build --target coverage` + `UnitTests -ts=MediaCoverage -s`，**没有** `ctest -R sdk_` 命令；`ctest -R sdk_` 在 `scripts/coverage/run_linux.sh:29` 里由 `coverage` target 间接执行。14 个 `sdk_*`（7 组 `TestSdkSuite` + 7 组 `UnitTests` 分组）是本地 CTest 注册。
- 新增 suite 只需在 `UNIT_TEST_SOURCES` 加一个 .cpp（doctest 自动注册）。若新 suite 单独跑超过约 60 s，
  应挂进 `SB_TEST_*_SUITES` 分组并给它自己的 `add_test`，而不是抬高全局 `TIMEOUT`。

## 9. 实现清单（按优先级分级并编号）

> 本表是**唯一的编号表**，由 #53 统一给出；#54 只提供顺序依据，不另造编号。每条交图外执行票，不在本图内落地。

| 编号 | 优先级 | 条目 | 主要依据 | 阻塞于 |
|---|---|---|---|---|
| E1 | P0 | 包工厂与 `nextPacket()` 单包迭代；全量 vector 语义废止、`getMetaData()` 退生产（测试专用保留） | #47 | — |
| E2 | P0 | demux 句柄移解码侧播放期存活；init 期只读扫描容错 + 只留 O(1) 摘要 | #47 / #50 | E1 |
| E3 | P0 | `positionMs` 单轨 + `segmentBaseBytes` 落地（消费端 O(1) 段基准） | #47 / #49 / #51 | E1 |
| E4 | P0 | ring 任务独占 + prev/next 预缓冲退化为只留元数据 + 静默窗口 `reset()` + 状态门槛与 join 约束 | #51 | E1 |
| E5 | P0 | 四个观测点（分配记账峰值 / 稳态静音计数器 / start→首帧时间戳 / init 扫描耗时） | #48 | E1 |
| E6 | P0 | 独立 suite `StreamingBudget`（≤3 用例）与 #49 seek 精度用例 | #48 / #52 | E5 |
| E7 | P1 | `.flac` 增量落地（首张 MVP，验 #46 两反例 + 常驻上界与并行） | #54 | E1–E6 |
| E8 | P1 | `.wav` / `.aiff` | #54 | E7 |
| E9 | P1 | `.mp3` / `.aac` / `.ogg` | #54 | E7 |
| E10 | P1 | `.mkv` | #54 | E7 |
| E11 | P1 | `.m4a` / `.ape` / `.asf` + `.wma`（现场重算包边界 + 扫描容错） | #54 | E10 |
| E12 | P2 | 2 条 BadInput 断言位置迁移（`ogg truncation` / `m4a moov`） | #50 / #52 | E2 |
| E13 | P2 | 按格式 seek 策略落地（native RA / 顺序重放两档） | #49 | E7 |
| E14 | P2 | `AudioRingBuffer.h:7-9` 注释更新、`doc/流式方案介绍.md` 偏差清理 | #51 / #53 | — |
| E15 | P2 | CI 观测与端到端 drift 测量（不设阈值，后续 effort 输入） | #48 / #52 / #54 | E6 |

`nextPacket()` 全面替换 vector、`m_readPos` 语义变更属于**宽重构**：按 expand–contract 分批（先并存、再逐目录迁移、最后删除旧形式），不要硬塞进单个垂直切片。

## 10. 从决策到实现：后续路线

本图是**规划图**（wayfinder 的 Plan 默认），规格是决策折叠的终点，不是构建票。要把上面的清单变成代码，按以下三段接上主流程：

### 10.1 `/to-spec` —— 先把 linked decisions 折叠成可建设计划

以本文件与地图 #42 的 Decisions so far 为输入，产出一份面向实现的 spec（Problem Statement / Solution / User Stories / Implementation Decisions / Testing Decisions / Out of Scope / Further Notes），发布到 tracker 并打 `ready-for-agent` 标签。用 `GLOSSARY.md` 的词汇，遵守 `docs/adr/` 里的 ADR。**已发布为 [#55](https://github.com/wt159/SoundBridge/issues/55)**；测试接缝定为「单一播放路径接缝」（`AudioStreamDecoder::start()` → 消费端 PCM 交付），四个观测点只作同一接缝上的仪表。

**不要把 wayfinder 地图直接 loop 进 `/implement`**：地图里十一张票的 linked detail（为什么索引必须 O(1)、为什么 init 扫描不能判可解性、为什么 `segmentBaseBytes` 不是 ring 成员）会在直接跳进实现时丢掉。`/to-spec` 的作用正是把这些约束压进一份可独立阅读的计划。

### 10.2 `/to-tickets` —— 拆成带阻塞边的 tracer-bullet 票

把 spec 拆成**垂直切片**（每条自成一个可验证的行为，穿过接口与测试），而不是按层横切（不是「先改所有 extractor，再改所有测试」）。每条票声明 **Blocked by**，用 GitHub 原生 blocking / sub-issue 关系，并打 `ready-for-agent`。可以把第 9 节的 E1–E15 当作骨架，但需按垂直切片重新分组：例如「FLAC 一首曲目从 play 到首帧 PCM，峰值内存满足上界」是一条 tracer bullet，而「实现 `nextPacket()`」不是。宽重构按 9 节的 expand–contract 顺序单独排。

发布前与人类确认三件事：粒度是否合适、阻塞边是否只保留真正门禁的边、是否有票需要合并或再拆。

### 10.3 `/implement-spec` —— 一次并行跑完实现

读 spec 与 ticket **task graph**，在 ready frontier 上**并行**派 implementer 子 agent：

1. 建 integration branch；每个 implementer 在自己的 worktree / 分支上工作，确认基于 integration branch tip；
2. 每个 implementer 调 `/tdd` 逐红绿切片实现，报告前把 integration tip 合进自己的分支；
3. 子 agent 完成后由 merger 子 agent 合入 integration branch；frontier 变化就继续派发新子 agent；
4. 全部完成后在 integration branch 上跑**一次** `/code-review`（Standards + Spec 两轴），把问题交给单个 implementer 子 agent 一次修完；
5. 打开 / 标记 PR、按 tracker 的方式关票、报告 integration branch，最后清理所有 worktree。

### 10.4 前置条件与边界

- 地图 #42 已关闭、第 9 节编号已落地、`GLOSSARY.md` 的「边解边播」词条已提交。
- 跨平台改动（条件编译 / POSIX 头 / 文件路径 API）必须等 Linux `sdk-coverage` 编译过；本地 Windows 全绿不算完成（根 `AGENTS.md` 约定）。
- CI 仍按 #52 定案：不拆快集、`TIMEOUT 180` 不动、不新增耗时 gate。
- 实现属**图外新 effort**：本图 Notes 明确把用例与断言实现、播放器状态机、网络流划到界外；这些不要混进 `/to-tickets` 的票里。其中「播放器状态机与公开 API 契约」已由独立地图 [#75](https://github.com/wt159/SoundBridge/issues/75) 于 2026-11-07 收口，规格与实现清单见 [`doc/player-state-contract.md`](player-state-contract.md) §10。
- 仓库约定：CRLF、`git add` + `commit` + `push`、提交信息前缀 `feat:`/`fix:`/`build:`/`docs:`/`chore:`；Grep 必须限定 `path`（`sdk/3rdparty` 有 8 万+ 已追踪文件）。

## 11. 已知代价与事实更正

- 「边解边播」是规范术语，但代码符号仍是 `startStreaming` / `AudioStreamDecoder`；不回改，记为已知代价。
- ~~`segmentBaseBytes` 全仓业务代码**未落地**（现状走 `m_consumedBytes` / `curDataOffset`）；它不是现状 bug，而是按 #47 契约改造后的缺口，归 E3。~~
  → **已过时 / 已落地（2026-11-08 更正）**：E 链的 E3（[#55](https://github.com/wt159/SoundBridge/issues/55) §9 实现清单 / [#58](https://github.com/wt159/SoundBridge/issues/58) T03）已把它落为 `AudioStreamDecoder::m_segmentBaseBytes`（[`sdk/audio/decode/AudioStreamDecoder.h`](../sdk/audio/decode/AudioStreamDecoder.h):154），`positionMs = (segmentBaseBytes + 段内已读字节) / bytesPerMs` 在同目录 `.cpp:440`；`m_consumedBytes` / `curDataOffset` 在 `sdk/` 已无匹配。[#55](https://github.com/wt159/SoundBridge/issues/55)–[#68](https://github.com/wt159/SoundBridge/issues/68) 十四张票全 CLOSED，PR [#69](https://github.com/wt159/SoundBridge/pull/69) 于 2026-11-06 合并。原文是 E 链开工前（#42 图）的历史快照，保留仅为溯源，「归 E3」不再是待办；本规格 §3 / §5 / §10 的契约描述与现行代码一致。
- `shouldFillSilence()` 不含「ring 空」条件、`got==0` 静默跳过；`m_seekDiscardBytes` 仅通用解码分支设值（FLAC / Vorbis 分支清零）；`AudioRingBuffer.h:7-9` 注释与现状不符。
- 首播判据不含 init 扫描与切歌窗口，端到端体验仍有随文件大小增长的**启动开销**与**切换开销**；两个指标只记录、不设阈值，drift 测量留作后续 effort 输入。**2026-11-08 更新**：该输入已由地图 [#94](https://github.com/wt159/SoundBridge/issues/94) 与票 [#104](https://github.com/wt159/SoundBridge/issues/104) 裁决完毕 —— 维持只记录、不设任何数值阈值，`doc/observability-contract.md` §3.2 第 5 步永久生效；drift 取数点 O1（[#105](https://github.com/wt159/SoundBridge/issues/105)）裁为不落地、两个生产链指标的 CI 可见性 O2（[#106](https://github.com/wt159/SoundBridge/issues/106)）裁为不实现，依据见该规格 §3.5 / §4.4 / §8.3。
- 稳态欠流判据假定测试环境消费端不按实时墙钟节流；若将来改水位驱动或出现真实解码慢于消费的用例，须回来重开此判据。
- 两处文档偏差已回填：`doc/bad-input-spec.md` 的「1 ms 轮询」→ 5 ms、`#8` 的「网络流 / 边下边播」措辞更正。

## 12. CI 观测与后续 effort 输入（#68 / E15）

本票是边解边播 effort 的最后一张票：只把数值留进 CI 日志、把口径写进规格，**不新增判据、不改第 5 节任何数值 / 容差、不为 drift 拍板**。

### 12.1 四个仪表在 CI 的可见性（纯观测，非门禁）

- 四个观测点（分配记账峰值 `peakHeldBytes`、稳态静音填充次数 `silenceFills`、start→首帧 `startToFirstPcmUs`、init 只读扫描 `initScanUs`）由 `StreamingBudget` suite 的 `MESSAGE(...)` 输出；doctest 默认只在断言失败时进日志，通过时数值不可见。`packetBoundaryMicros` 在该输出里打印为 `boundaryMicros`，包数打印为 `packets` / `packetsPulled`。
- CI `sdk-coverage.yml` 既有链只跑 `coverage` target + `UnitTests -ts=MediaCoverage -s`，不带该 suite，数值不进日志。本票在 `Report coverage matrix numbers` **之后新增一个独立 step**（`UnitTests -ts=StreamingBudget -s` + grep 把上述字段打进日志）。
- 该 step `continue-on-error: true` 且命令以 `|| true` 收尾：观测命令失败、素材未下发、断言红都**不让 CI 失败**；不设阈值、不注册 `add_test` 分组、不动 `TIMEOUT 180`、不拆快集 / 全量集、不改覆盖度矩阵报告步骤。它是纯观测、不是门禁（不新增耗时 gate）；代价是**新增一次 StreamingBudget 测试运行**，CI 墙钟时间相应增加（本机等价命令实测见提交报告）。

### 12.2 三个独立指标（只记录、不设阈值）

三者都**不是第 5 节判据**，本 effort 不给数值判据、不改判据、不拍板，只作为后续 effort 的输入：

| 独立指标 | 记录口径 | 落点 |
|---|---|---|
| 启动开销 | 提取器 init 期只读扫描耗时；测试仪表 `StreamMetrics::initScanUs`（微秒），生产链另有 `open_file_ms`（毫秒，`Metrics::RecordTiming`）。随素材大小增长，不进首播判据 | `sdk/audio/decode/StreamMetrics.h`；`sdk/MusicPlayList.cpp:288` |
| 切换开销 | 新任务 `start()` 之前销毁旧任务（stop+join 旧线程、旧 ring 引用计数归零、建新 ring / decoder）的耗时；`track_switch_ms`（毫秒）经 `Metrics::RecordTiming` 输出为日志行 `metric=track_switch_ms type=timing value=<ms> unit=ms`。切歌窗口不进首播判据，与启动开销同构 | `sdk/MusicPlayList.cpp:402-433`；`sdk/Metrics.cpp` |
| 端到端 drift | 播放时钟与源时钟在长时播放下的累积偏差。**仍未判**：本票只登记口径，不给数值判据、不设阈值、不改判据 | 本规格只登记口径；判定与阈值属后续 effort（见 #55 Out of Scope / Further Notes） |

- 与四个仪表的关系：启动开销对应 `initScanUs`；切换开销来自生产链日志、不来自 `StreamMetrics`；drift 在 `StreamMetrics` 里**没有**现成仪表，本票不新增仪表 / 观测点。

> **切换开销口径时点注记（2026-11-16，地图 #173）**：上表「切换开销」行写的是「新任务 `start()` 之前销毁旧任务（stop+join 旧线程、旧 ring 引用计数归零、建新 ring / decoder）」的耗时。软取消落地后切歌路径不再 join，实测窗口改为「旧任务退役（只置取消位）→ 新 ring / decoder 建好 → 新任务 `start()` 返回」；指标名、单位、`Metrics::RecordTiming` 落点与「只记录、不进首播判据、不设阈值」全部不变。**本表既有行一字不动**。

### 12.3 稳态欠流判据的假定（本票再次写明）

稳态欠流判据（第 5 节「静音填充次数 == 0」）**假定测试环境消费端不按实时墙钟节流**：`StreamingBudget` 消费端以固定轮询排空 ring，不按 10 ms / 4096 B 的生产节奏推进。若将来改成水位驱动，或出现真实解码慢于消费的用例，`silenceFills` 会计到真实欠流，**须回来重开该判据**。此假定已登记于第 11 节，本票不改判据数值。

### 12.4 后续 effort 输入说明

> 2026-11-08 地图「观测指标、drift 判定与契约漂移守护」（[#94](https://github.com/wt159/SoundBridge/issues/94)）已逐条裁决并产出 `doc/observability-contract.md`。以下保留原五条并附裁决状态；**冲突处以实测与新规格为准**，事实基线见 [`docs/research/observability-facts.md`](../docs/research/observability-facts.md)（原 `research/observability-facts` 分支，2026-11-08 已归档进 `master`）。

1. 三个独立指标（12.2）只有数值与口径、没有阈值；后续 effort 要立判据，须先用本票留下的 CI 日志数值定标，再决定阈值，别在缺基线时拍板。
   → **部分过时**：实测四个观测仪表在 CI 有数值，但 `open_file_ms` / `track_switch_ms` 两个生产链指标在 CI **完全不可见**（`metric=` 及两指标名 0 匹配，CI 只跑测试二进制 / ctest，不跑播放器生产链）。定标已写成五步流程（新规格 §3.2），两指标口径见新规格 §5。
2. 端到端 drift 仍未判：先定义「播放时钟 / 源时钟」的取数点与量纲，再谈判定与阈值（参见 `doc/开发方向建议.md` 的「长时播放 drift 检测」）。
   → **已裁决（定义层）**：取数点、量纲与判定式 `ρ ≤ R` 见新规格 §4；`R` 仍不拍（[#104](https://github.com/wt159/SoundBridge/issues/104) 已裁「不设任何数值阈值」，§3.2 第 5 步永久生效）。最小取数点原归图外 O1，[#105](https://github.com/wt159/SoundBridge/issues/105) 已裁**不落地生产代码**（`ctest -j4` 对照实验见新规格 §4.4）；将来真要定标须另开新票重走 §3.2 五步。
3. ~~跨素材峰值差判据（`|peak_long − peak_short| ≤ P`）因素材矩阵缺口（ogg / wma 各仅 1 首、无同格式长短配对）不可验，#67 已如实标注；补素材后再验。~~
   → **已更正（原文与实测冲突，见新规格 §6）**：本规格 §5 要求的是「15 行**任意**长短素材对」，从不要求同格式；#67 票面验收项明写「长短配对（3.7 s ogg ↔ 259 s wma）峰值差 ≤ P」，resolution 明写「StreamingBudget 四条判据全绿」，两个成功 CI run 也都有 `peakHeldBytes` 数值。故判据状态是**已通过**（L0），`P` / 15 行 / 表达式一字不动、不降级为只记录；「无同格式长短配对」只是格式内交叉校验未做，登记为 L3 待验、归图外 O3，不补素材。
4. ~~本地 `ctest` 的 `sdk_unit_tests` 在修好 SIGSEGV 后全量约 191 s、命中 `TIMEOUT 180`，本地 ctest 7/8 … 是否调整交用户决策。~~
   → **已过时 / 已裁决**：该目标现已拆分，CI 实测 14 个 `sdk_*` 目标全绿、总测试时间 67–97 s，`TIMEOUT` 未命中。裁定 `TIMEOUT` 与快集 / 全量集划分维持不动（新规格 §3.3）。
5. ~~**本票 CI 观测是否真的在 GitHub Actions 显示数值，本机无法运行，未在真实 CI 验证**。~~
   → **已闭合**：两个成功 run（`42442116861` attempt 2、`42442016087`）的 job 日志里四个仪表**全部可见且带数值**（各 24 / 7 / 12 / 11 行），`boundaryMicros` / `packets` / `packetsPulled` 也在。Linux `sdk-coverage` 2026-11-08 实测 14/14 全绿。

### 12.5 CI 事实补记（与票面 / 第 8 节措辞的出入）

`sdk-coverage.yml` 文本里确实没有 `ctest -R sdk_` 命令；但 `coverage` target 经 `scripts/coverage/run_linux.sh:29` **间接**执行 `ctest -R sdk_` 以生成 `.gcda`。因此「CI 只跑 coverage target + MediaCoverage」是 workflow 文本层面的陈述：完整执行链里 CTest 分组在 CI 也会跑，只是不带 `-s`、`--output-on-failure` 只在失败时输出，12.1 的观测 step 仍必要。此出入如实登记，本票不改 coverage 脚本。

**2026-11-08 事实更正（[#94](https://github.com/wt159/SoundBridge/issues/94) 的事实基线，见 `doc/observability-contract.md` §9.2）**：本段的「8 组 CTest」已过时，现在是 **14 个 `sdk_*` 目标**，`TIMEOUT` 挂 7 组（快集 / streaming / interaction 180，坏输入四段 120）；`StreamingBudget` 有独立目标 `sdk_streaming_tests`（`sdk/test/CMakeLists.txt:223`，TIMEOUT 180），且被 `sdk_unit_tests` 的 `-tse` 排除。「四个仪表数值仍不可见」**仅对 coverage 主链成立**：12.1 的独立观测 step 实测确实把四个仪表数值打进了 CI 日志。另更正 12.1 的一处落点笔误：`MESSAGE(...)` 实际在 `sdk/test/unit/test_streaming_budget.cpp` 与 `test_media_coverage.cpp`，不在 `sdk/test/TestSdkSuite.cpp`。

### 12.6 2026-11-09 seek 竞态「强制重审」的只读取证结论（**未落地**）

> 承接 `doc/player-state-contract.md` §10.4 的破例记录。本节只登记对 E 链时序的复核结论，**没有任何生产代码改动落地**：PR [#114](https://github.com/wt159/SoundBridge/pull/114) 因稳定性闸门未过已撤回关闭、`master` 不含 `AudioStreamDecoder::stop()` 的清槽改动；以下「不改」是主动裁决，不是「已修改」。

- **H2（seek 分支 `AudioStreamDecoder.cpp:546` 的 `m_abortDecode.store(false)` 会清掉 `stop()` 刚发布的取消位）判定：不改。** 该 store 属 E 链 #59 / #60 / #65 已裁决的已知时序（seek 期间刻意不置 `m_abortDecode`，靠 `m_stopRequest + m_abortDecode` 中断读回调）；11-09 用「seek 后立刻 stop」临时 harness 三组各 80 轮共 240 次窗口命中，**未见 join 异常、0 崩溃、0 断言失败**，没有证据支持推翻既有裁决。
- **反悔条件（写死）**：只有拿到 Linux 侧 core dump / ASan 报告指向该 store 与 `stop()` 的取消位竞态，或出现可稳定复现的 join 异常，才另开新票重审；**不得**以「顺手加固」「看起来更稳」为由改这一行，也不得把它挂回 E 链既有票。
- **状态契约违反仍在**：`stop()` join 之后不清 `m_seekRequestMs`，而 `cancelRequested()` 把「槽内有值」当取消 → `stop()` 返回后该谓词仍为真。这是 11-09 取证确认的确定性问题，但**未证明**与 `42488656322` 的 SIGSEGV 有因果；本轮以稳定性闸门未过撤回，不为它单独留无门禁的改动。
- **已排除项不变**：`m_seekBaseMs` / `m_seekDiscardBytes` 只在解码线程读写，`positionMs()` 不读它们，不构成数据竞争；`sdk/cosmos/WorkQueue.hpp` 为 SDK 内部单线程串行队列，析构期 UAF 假设无支持。
- SIGSEGV 根因仍未定位（Linux CI / 无栈 / 无 ASan；本机 Windows 侧 H1 已证伪，不可外推）。「反复出现」三条门槛见 `AGENTS.md` NOTES，本次「强制重审」是一次性破例，不构成后续自动启动 effort 的先例。
- **更正（2026-11-12，[#141](https://github.com/wt159/SoundBridge/issues/141) → [#142](https://github.com/wt159/SoundBridge/issues/142)）**：上条「SIGSEGV 根因仍未定位」已过时——根因当日定位到 `WorkQueue` 控制队列并已修复（提交 `bc0fb24f4`：`wait_for` 超时后复核队顶 + id 单调计数器 + 非空判据用队列自身 + `stop()` 清算 promise；Linux core 复核 16 轮零 core）。本节其余裁决**不受影响**：H2「不改」及其反悔条件维持（本轮没有任何证据指向 `:546` 那个 store 与取消位的竞态，修复的是另一处缺陷）；`m_seekRequestMs` 状态契约违反的登记维持，仍未处理。另纠正本节「已排除项」一处表述：`WorkQueue` 当时被定性为「SDK 内部单线程串行队列」不准确——其工作线程与生产者**存在并发**（这正是 #142 map/queue 分叉的土壤）；当时「析构期 UAF 假设无支持」的结论本身仍然成立，但机制是容器记账分叉而非析构竞态。
- **更正（2026-11-12，[#141](https://github.com/wt159/SoundBridge/issues/141) → [#142](https://github.com/wt159/SoundBridge/issues/142)）**：上条「SIGSEGV 根因仍未定位」已过时——根因当日定位到 `WorkQueue` 控制队列并已修复（提交 `bc0fb24f4`：`wait_for` 超时后复核队顶 + id 单调计数器 + 非空判据用队列自身 + stop 清算 promise；Linux core 复核 16 轮零 core）。本节其余裁决**不受影响**：H2「不改」及其反悔条件维持（本轮没有任何证据指向 :546 那个 store 与取消位的竞态，修复的是另一处缺陷）；`m_seekRequestMs` 状态契约违反的登记维持，仍未处理。另纠正本节「已排除项」一处表述：`WorkQueue` 当时被定性为「SDK 内部单线程串行队列」不准确——其工作线程与生产者**存在并发**（这正是 #142 map/queue 分叉的土壤）；当时「析构期 UAF 假设无支持」的结论本身仍然成立，但机制是容器记账分叉而非析构竞态。
- **更正（2026-11-24，地图 [#295](https://github.com/wt159/SoundBridge/issues/295) 收口）**：本节标题的「（**未落地**）」与正文「状态契约违反仍在」「登记维持，仍未处理」三处表述已过时 —— `AudioStreamDecoder::stop()` 已在 `join()` 之后、置 `IDLE` 之前清空 seek 槽（[#304](https://github.com/wt159/SoundBridge/issues/304)，PR [#307](https://github.com/wt159/SoundBridge/pull/307)，merge `3cc66a2a6`），判据为 `AudioStreamDecoder seek slot contract`（不启解码线程，写槽 → `stop()` → 槽回 `-1`；删掉清槽即精确红）。重做路径的闸门证据：20 轮基线 [#296](https://github.com/wt159/SoundBridge/issues/296)、240 轮 seek→stop harness [#297](https://github.com/wt159/SoundBridge/issues/297)、ASan 通道 [#298](https://github.com/wt159/SoundBridge/issues/298)、对照协议 [#302](https://github.com/wt159/SoundBridge/issues/302)。**H2「不改」裁决与本节反悔条件不受影响、继续有效**。另记一处既有缺陷：本节末两条 2026-11-12 更正内容重复（仅 `stop()` 与 `stop` 一处措辞差），按「既有行一字不动」的纪律保留原样，以本条为准。

## 时点注记（2026-12-19，地图 [#635](https://github.com/wt159/SoundBridge/issues/635) / 裁决 [#638](https://github.com/wt159/SoundBridge/issues/638) / 落地 [#640](https://github.com/wt159/SoundBridge/issues/640)）

既有行一字不动，按「文末单一时点注记」登记正文的时点陈述（不逐处插针）：

1. **目标数 14 → 15**：`:208-209,320,322,328` 的「14 个 `sdk_*` / 7 组 `TestSdkSuite` + 7 组 `UnitTests` 分组 / 14/14 全绿」是 2026-11-07/08 时点记录（含 `:328` 的 2026-11-08 更正注记），原文保留；现行 15 个 `sdk_*` 目标（注册 `sdk/test/CMakeLists.txt:80-146`、`:236-286` 与 `app/CMakeLists.txt:124-128`）。
2. **TIMEOUT 现值**：`:208,328` 的「坏输入四段 120、快集 / streaming / interaction 180」为当时值；现值为 60/60/180/120（legacy 7 目标 60；坏输入四段 60，`sdk/test/CMakeLists.txt:248-251,262`；`sdk_unit_tests` / `sdk_streaming_tests` / `sdk_interaction_tests` 180；`sdk_app_ui_tests` 120，`app/CMakeLists.txt:127`）。
3. **行号漂移**：`:328` 引用的 `sdk/test/CMakeLists.txt:223` 锚点已漂移（`sdk_streaming_tests` 现注册于 `:265-274`）；按 #611 D3 只登记不回填。

## 播放器析构串行与状态去重判据（D-1）

落点：`sdk/test/unit/test_player_teardown.cpp` 的 `TEST_SUITE("MusicPlayer Teardown Serial")`（不在 4 个 BadInput suite、`StreamingBudget` 与 2 个交互 suite 内，自动由既有 `sdk_unit_tests` 收编；15 个 ctest 目标、`TIMEOUT 180` 与 CTest `ENVIRONMENT` 均不动，本票不改 `test-integrity-spec.md`）。固定 50 轮、纯内存 `FakeDev` + `SyntheticWav`（`TempMediaDir` 在循环外写一次 `one.wav`），无新增生产接缝、无 `skipCase`、无环境变量开关、无析构后静默 sleep、无 `std::async`；`// 能红变异` 就近注释写在测试文件对应作用域 / 断言旁。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| 析构返回后音频设备已关闭（`close()` 未被弱化为 `stop()`） | `sdk_unit_tests`（doctest `UnitTests` 内 suite `MusicPlayer Teardown Serial`） | `destruction after pause/play bursts closes device and avoids adjacent state repeats` | 设置守卫 `REQUIRE_FALSE(wavPath.empty())`、`REQUIRE(player.setAudioDeviceForTest(dev))`、扫到 `>= 1` 首与 `sawPlaying` 达成的 `REQUIRE`；50 轮每轮 `CHECK_FALSE(dev->isOpen())` | M2：`MusicPlayer::Impl::_releaseAudio` 内 `m_audioDev->stop();` 之后的 `m_audioDev->close();` 改为 `m_audioDev->stop();`（前两行 `clearQueue()` / `stop()` 不动）→ 普通构建 `CHECK_FALSE(dev->isOpen())` 每轮判红、确定性满轮恰红 50 条断言（`sawPlaying` `REQUIRE` 已保证 `FakeDev::start()` 在 `m_open=true` 时执行）、进程 exit 1 |
| 对外状态通知序列无相邻重复（`updatePlayState` 去重契约） | 同上（`sdk_unit_tests`） | 同上（同一 `TEST_CASE`） | 50 轮每轮读取 `listener.states()` 逐对比较相邻元素得 `noAdjacentDup`，`CHECK(noAdjacentDup)` 非致命断言让 50 轮跑满 | M3：`MusicPlayer::Impl::updatePlayState` 内 `if (m_stateNotified && m_lastReportedState == state)` 的 `==` 改为 `!=` → 普通构建 `CHECK(noAdjacentDup)` 判红、进程 exit 1（前置 `REQUIRE` 全过、50 轮共 251 条断言全执行、全部失败行均为 `CHECK(noAdjacentDup)` 且 `CHECK_FALSE` 零误伤；未红轮次的成因：`sawPlaying` 达成后 `m_lastReportedState` 已为 `PlayingState`，`!=` 变异下仅 `state == m_lastReportedState` 才发回调且不改变该键，故 `m_lastReportedState` 恒为 `PlayingState`、整轮发出的回调必为 `k` 个 `PlayingState`（`k>=1`）；当主线程在队列只发出首播 1 条状态前就置 `m_shuttingDown=true` 时 `k=1`（其余 burst 被 `isShuttingDown()` 早退或 `WorkQueue::stop()` 丢弃未发回调），序列长度为 1 无相邻对可比而 vacuous 通过，单轮次失败断言数非固定 50 条，实跑条数与多次重放分布记录于票面 res） |
| 析构串行顺序为 `m_shuttingDown.store(true)` → `m_workQueue.shutdown()` → `stopConsumerThread()` → `_releaseAudio()`（队列 join 后才停 consumer 定时器，不并发读写 `m_consumerTaskID`） | 同上（普通 CI 验证前置与两条契约全绿；M1 在本地 TSan 构建跑同一用例，不新增 CI TSan job） | 同上（同一 `TEST_CASE`） | 普通构建 50 轮全部 `REQUIRE` 与 `CHECK` 通过（契约层面 50/50）；同步析构由既有 CTest `TIMEOUT 180` 硬兜底，不靠 sleep 采样断言「无迟到回调」 | M1：`MusicPlayer::Impl::~Impl` 把 `stopConsumerThread();` 移回 `m_workQueue.shutdown();` 之前 → TSan 构建 5 进程重放（`TSAN_OPTIONS=halt_on_error=0`、`SDL_AUDIODRIVER=dummy`）必报 `ThreadSanitizer: data race`（`SUMMARY` 全部指向 `stopConsumerThread()`，均为 `m_consumerTaskID` 8 字节读写竞争；栈对一侧固定为主线程 `~Impl` 内 `stopConsumerThread()` 的读或写，另一侧为队列 `_pause` 内 `stopConsumerThread()` 的读/写或 `_play` 内 `startConsumerThread()` 的写，实测三类栈对分布记录于票面 res）且退出码非 0；修复序 5 进程 0 warning、全 exit 0；普通构建不以 sleep 采样断言其必红（实跑计数记录于票面 res） |

## 扫描代际取代判据门控化时点注记（T-06，2026-12-28）

本注记仅追加新节，不改本文件任何历史行。`sdk/test/unit/test_scan_thread.cpp` 的 `Scan Thread Model` 用例 `a second scan supersedes the first and drops its late results`（对应 ADR 0021 决策 6「第二次扫描目录后者胜、旧扫描迟到结果必须丢弃」；ADR 只作引用，不往 ADR 贴判据表）只把主线程 120ms 固定盲睡替换为对回调已进入本次发布阻塞的有界条件等待（新增原子计数 `blockPublishEntered`，在 `updateMusicList` 的 `blockMs > 0` 分支内、`sleep_for(blockMs)` 之前 `fetch_add(1, std::memory_order_release)`，主线程以既有 `waitFor` 等 `>= 1` 到位后立即发起第二次 `scanDirectory`）。回调内的 `sleep_for(blockMs)` 占队列装置与后续 400ms 迟到结果负向稳定窗**原样保留**，判据期望值与全部断言零改动。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| 第二次扫描取代第一次后旧扫描迟到结果不进入列表 | `Scan Thread Model`（目标 `sdk_unit_tests`） | `a second scan supersedes the first and drops its late results` | 11（11 → 11） | `T6-M2`：`MusicPlayList::maybeFinishScan` 中 `reportScanSummaryFor(request);` 后的 `_updateList();` 改为 `(void)0;`（只跳过汇总发布，实测只红本例） |

`T6-M2` 精确改法（位于 `sdk/MusicPlayList.cpp` `maybeFinishScan`，已核全文 `count(old) == 1`）：

```text
old:
    reportScanSummaryFor(request);
    _updateList();
new:
    reportScanSummaryFor(request);
    (void)0;
```

## 扫描期播放不被后续插入打断判据门控化时点注记

本注记仅追加新节，不改本文件任何历史行。`sdk/test/unit/test_scan_thread.cpp` 的 `Scan Thread Model` 用例 `play during a scan starts an inserted track and later inserts do not interrupt it`（对应 ADR 0021 决策 1/2 + #319 裁决「扫描期 `play()` 作用于此刻已入列的列表，后续插入不打断播放」；ADR 只作引用，不往 ADR 贴判据表）治理 CI 实测偶发假红（PR #704 `windows` job `162465579371` attempt 1：`atEnd.index == atPlay.index` 得 `1 == 0`、`atEnd.count == atPlay.count` 得 `2 == 1`）。

- **假红根因（本地原参数 stdout 事件序列实证，取证后零残留）**：`MockMusicPlayerListener::IndexSnapshot.count` 是 `index_change_count`（TC 回调累计次数）而非列表条数。本用例原素材全是 1s WAV（`176,400 B` PCM），`FakeAudioDevice` 队列深度恒 0 使消费端不受 `256 KB` 阈值限流，每 10ms 拍固定抽走 `4096 B`，第 1 首约 0.43–0.45s 即抽空触发自然 EOS，经 `advanceCall()` 自动切到 `index=1` 并发出第 2 次 TC；而第 1 首入列起播后到第 8 首入列（7 首 × 60ms 探测 + 解析/队列开销）同样约需 0.44s。本地原 60ms 参数实测：24 次绿跑的 `AT_END` 全部落在 `t=502~505ms`，1 次假红在第 2 次 TC（`t=506ms index=1`）之后 1ms 读到 `atEnd`（`idx=1, tc=2`）；原 30 次连跑自然假红 1 次，把探测延迟放大到 90ms / 150ms 后旧代码假红率变为 10/10 / 5/5（即「`play()` 越快在扫描早期生效，第 1 首越早开始被全速消耗，反而越容易在扫描完成前自然播完」）。
- **改法（零生产改动、零测试专用生产钩子、断言与门控原样保留）**：文件内 helper `makeToneFiles` 增默认参数 `int seconds = 1`（其余 6 处调用点行为逐字不变），仅本用例改传 `makeToneFiles(temp, 8, 30)`。判据期望值、`waitFor` 门控谓词与 `10s` 超时阈值、`CHECK`/`REQUIRE` 全部一字未改，断言数 `12 → 12`。
- **结构性闭窗依据（不是降低概率，而是使自然 EOS 不可能落进窗口）**：30s 44.1kHz 双声道 16-bit PCM 为 `5,292,000 B`；`consumeAudioData` 每拍最多从 ring 读 `4096 B`，`WorkQueue` 定时器按 `runTimePointUs += intervalTimeUs`（10ms）排程使第 N 拍执行时刻不早于首拍排定时刻 + `(N-1)×10ms`（追拍不提前未来拍次），故抽空第 1 首至少需 `1292` 拍、墙钟 `≥12.91s`；而 `atEnd` 之前的 `REQUIRE_MESSAGE(waitFor(getMusicCount() == 8, 10000))` 门控要求扫描在 `10s` 内完成。因此凡通过该门控到达 `atEnd` 的执行，第 1 首在结构上绝不可能已自然播完并发 EOS 换曲 TC。用例耗时不变（扫描完立即断言并 `stop()`，实测平均约 `0.54s`）。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| 扫描期起播生效后，后续扫描插入不改变当前曲目、不增发索引回调且不产生错误（主映射 `SG-M1`；`SG-M2` / `SG-M3` 副变异同锁 `count_at_playing` 与 `error_count` 面） | `Scan Thread Model`（目标 `sdk_unit_tests`） | `play during a scan starts an inserted track and later inserts do not interrupt it` | 12（12 → 12） | `SG-M1`：`MusicPlayList::insertProbedTrack` 首曲登记条件 `if (!userInitiated && m_selectMusicProperties == nullptr)` 改为 `if (!userInitiated)`（后续插入抢占当前曲目并重发 TC；实测红集精确 `{TARGET}`，只红本例 `:461`/`:462` 对应两条 `CHECK`） |

三个变异精确改法（均位于 `sdk/MusicPlayList.cpp`，重放前均核全文 `count(old) == 1`）：

```text
[SG-M1 old]
    if (!userInitiated && m_selectMusicProperties == nullptr) {
[SG-M1 new]
    if (!userInitiated) {

[SG-M2 old]
    m_scanExecutor->submit([weakSelf, request]() { runScanRequest(weakSelf, request); });
[SG-M2 new]
    runScanRequest(weakSelf, request);

[SG-M3 old]
    m_count.store(m_musicListProperties.size());
    if (!userInitiated && m_selectMusicProperties == nullptr) {
[SG-M3 new]
    m_count.store(m_musicListProperties.size());
    reportError(outcome.code, outcome.detail, musicProperties, userInitiated);
    if (!userInitiated && m_selectMusicProperties == nullptr) {
```

实测完整红集与还原（`target` 即目标用例；套件 7 例逐例 `-tc=` 独立运行并硬断言 `executed == 1`，注意 `clearPlaylist ...` 用例名含逗号须转义 `\,` 防 doctest 拆成多过滤器）：`SG-M1` 红集精确 `{target}`（目标例恰红 `atEnd.index == atPlay.index`（`7 == 0`）与 `atEnd.count == atPlay.count`（`8 == 1`）2 条）；`SG-M2` 红集 `{C3, C4, C6, target}`（目标例红 `count_at_playing < 8`（`8 < 8`））；`SG-M3` 红集 `{C1, C3, C4, C6, target}`（目标例红 `error_count == 0`（`1 == 0`））。三次注入编译均 `rc=0`、0 `warning:`，每次测后 `git checkout -- sdk/MusicPlayList.cpp` 还原、核 `git diff` 为空、重编后 7 例全部复绿且断言数恢复基线（`29/6/8/11/6/8/12`）。完整四字段 `res` 与窗口放大对照、连跑稳定性记录于本票 PR 正文。
