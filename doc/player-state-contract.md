# 播放器状态与公开 API 契约规格

> 来源：wayfinder 地图 [#75「地图：播放器状态与公开 API 契约」](https://github.com/wt159/SoundBridge/issues/75)，
> 由 #76–#84 九张票（一张事实票 + 七张契约票 + 一张汇总票）的决策折叠而成。2026-11-07 收口。
>
> **本文件是规格，不是实现。** 代码、头文件注释与用例改动走图外执行票；实现清单见第 10 章。
> 术语以 [`GLOSSARY.md`](../GLOSSARY.md) 为准；难逆转的架构决策见
> [`docs/adr/0004`](../docs/adr/0004-player-state-three-values.md)。
> 事实基线见 [#76](https://github.com/wt159/SoundBridge/issues/76) 与 [`docs/research/public-api-contract-facts.md`](../docs/research/public-api-contract-facts.md)（2026-11-08 由研究分支归档进 `master`，来源提交 `8d1e8adfa`；行号基于 2026-11-07 基线，C1–C6 落地后的现行契约以本规格为准）。

## 1. 目的地与范围

把 `soundbridge::Player` / `PlayerCallbacks` 的对外承诺钉成可判定的契约：状态取值、回调线程与顺序、控制命令的可见语义、查询与事件的真相源、错误与状态的先后、标称时长为 0 时 seek 的表达。走到这里，实现用例的人不需要再做任何决定。

- **只含 sdk 公开契约**。`app/` 只作事实来源与验收场景；不重设计 UI、不重构 `PlayerViewState`。
- **app 层界面契约另有规格**：[`doc/app-ui-spec.md`](app-ui-spec.md)（2026-11-21 定稿）。本行是纯新增指针，不改变上一条裁定；两份规格的边界见该文件 §1。
- 错误码体系沿用 [ADR 0001](../docs/adr/0001-error-code-expresses-cause.md)；本规格只裁上报范围与先后，**不新增错误码、不改 `onError` 签名**。
- API 文档 / 时序图 / CLI 接入示例、代码与用例实现都不在图内。
- 沿用 [本地文件边解边播规格](streaming-playback-spec.md) §4.1 / §4.4 / §6 的**不可推翻前提**：状态基准是 `MusicPlayerState`、`PlayerState` 与 `StreamDecoderState` 只作投影 / 诊断、不新增状态机；控制事件在 WorkQueue 单线程串行；`m_abortDecode` 是唯一取消信号；错误码只表达原因。
- [#8 support stream programme](https://github.com/wt159/SoundBridge/issues/8) **起图时**保持 OPEN，是上一张图的锚点，与本图无关（**2026-11-08 终态：已由用户拍板 CLOSED，锚点约定终止**，依据见该票 [resolution comment](https://github.com/wt159/SoundBridge/issues/8#issuecomment-6720428994)）。

### 1.1 一次性批量授权

2026-11-07 用户授权「一次性完成这些工单，需要我拍板的问题都选择你的推荐」，覆盖 #75 Notes 的「一个会话最多解决一张票」约定。八张契约票各自的 resolution comment 保留完整决策与依据，本文件只做折叠，不代替票里的依据。

## 2. 术语与状态取值（对应「播放状态集合与术语边界」）

### 2.1 术语

- **播放状态**：播放器对外呈现的三种状态之一：正在播放、已暂停、已停止。它只回答「此刻是否在消费音频」，不回答解码进度、错误原因或音频来源。`_Avoid_`：播放任务状态、播放模式、流式状态。
- **播放任务状态**：一次播放任务内部的进度状态（空闲 / 解码中 / 定位中 / 已到末尾 / 出错），只供 SDK 内部判断静默窗口、取消时机与 EOS 汇总，不对外呈现。`_Avoid_`：播放状态、解码状态。

两条已就地写入 `GLOSSARY.md`。「边解边播」是数据供给契约、不是播放模式，不进播放状态（既有词条不变）。

### 2.2 状态取值表

对外**保持三态** `Playing / Paused / Stopped`（`sdk/include/soundbridge/player.h:11`），**不扩到六态**。

| 对外播放状态 | 触发场景 | 内部投影来源 |
|---|---|---|
| Playing | `play()` 成功、从暂停恢复、自动跳轨落到可播曲目 | `MusicPlayerState::PlayingState` |
| Paused | `pause()`、autoSkip 关闭时解码错误停在坏处 | `MusicPlayerState::PausedState` |
| Stopped | 初值、`stop()`、播放列表错误 `index>=0` 且未跳过、停机 | `MusicPlayerState::StoppedState` |

边界场景一律按上表投影，**不新增状态值**：

- 无曲目 / 扫描中 / 准备中 / 停机 → Stopped；「没有曲目」由 `trackCount()==0` 与 `onError(PlayerNoCurrent)` 表达。
- seek 的 SEEKING 静默窗口、EOS 自动跳轨的两曲之间、切歌会话在途（`SwitchSession` 会话窗口；旧 `m_switching` 门闩已删）、坏文件被自动跳过 → 属于**播放任务状态**，对外状态不变（切歌前后都是 Playing，不闪 Stopped）。
- 错误不进状态面：`onError` 表达原因，播放状态表达处置结果；autoSkip 跳轨成功时可能完全没有 `onStateChanged`。

**为何不采用六态**（`doc/开发方向建议.md:126` 的 Idle/Preparing/Playing/Paused/Stopped/Error）：Idle 与 Stopped 同义；Preparing 是 init 期只读扫描（ADR 0003 已允许，且不改变「是否在消费音频」）；Error 与 `onError` 重复表达。扩到六态要么新增第二套状态机，要么把 `MusicPlayerState` 升格为对外基准，两者都违反「不新增状态机」。完整权衡见 [ADR 0004](../docs/adr/0004-player-state-three-values.md) —— 本图唯一开的一条 ADR。

## 3. 事件回调契约（对应「事件回调契约：线程、顺序、重入与生命周期」）

现状：公开头 `player.h:25-36` 对线程 / 顺序 / 重入零注释；六个回调全在 SDK 内**同一条 WorkQueue 线程同步发出**（#76 实测），「10 ms 消费循环」其实是同队列 `startTimerTask` 定时任务、不是独立线程；`PlayerCallbacksAdapter` 不做 marshal；app 靠 Qt QueuedConnection 按值拷贝跨到 UI 线程。

### 3.1 承诺表

| 维度 | 契约 |
|---|---|
| 线程 | 六个回调都在 SDK 内部**单一串行线程**上同步发出；不在调用者线程、不并发、不重叠。调用方自行 marshal；Qt AutoConnection 属 app 责任，不写进 SDK 契约。 |
| 顺序（曲目切换） | `onTrackChanged → onDurationChanged → onPositionChanged` 固定三连，每曲一次。 |
| 顺序（错误） | **原因先于结果**：`onError → onStateChanged`（仅当状态真的改变）；autoSkip 跳轨成功时可以不发 `onStateChanged`。 |
| 顺序（其他） | `onPlaylistChanged` 先于由该次扫描引发的 `onTrackChanged`；`onStateChanged` 在内部权威状态写入之后立即发。 |
| 频率 | 不承诺固定频率。`onPositionChanged` 的 10 ms / seek 后一次是实现细节；承诺「同一曲目会话内单调不回退、新曲归零」。`onDurationChanged` 每曲恰好一次且与 `duration()` 一致。 |
| 状态事件 | `onStateChanged` 无相邻重复（既有断言升格为契约）。 |
| 重入 | **回调内不得调用任何控制命令，也不得析构 `Player`**；同步转发在单线程上会自锁 / 乱序。回调只记录后返回。 |
| 异常 | 回调不得抛异常；异常跨越 SDK 边界的行为未定义。 |
| 所有权 | `PlayerCallbacks*` 由调用方持有，必须活过 `Player` 析构；停机期（`isShuttingDown`）一律不发回调。 |
| 构造期 | 构造到首次命令之间不主动发回调；查询返回各自初值（Stopped / 0 / 空）。 |

**注（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）**：上表「顺序（其他）」行的「`onPlaylistChanged` 先于由该次扫描引发的 `onTrackChanged`」**与实测相反**——首条成功曲目在 `MusicPlayList.cpp:525-529` 就发 `onTrackChanged`，`onPlaylistChanged` 要等 `m_pendingAdd` 归零（`MusicPlayer.cpp:223`）才发。本图不改扫描路径，因此**不把这句通例改写成「playlist 一律先于 track」**（改写会变成新的谎言），而是按**触发源分列**：扫描路径保留时点原文并以此注记登记其实测顺序；列表编辑命令的顺序由 §4.1 规定。上表原文一字未动。

**为何错误顺序选 error→state 而不是 state→error**：autoSkip 开启时状态可能根本不变（解码错误路径是 `error→(async)skip→play`），先发 state 会撒谎；`onError` 是原因、`onStateChanged` 是处置结果，因果顺序也要求原因在先。代价是播放列表错误路径要改现有 `state→error` 顺序，属图外实现项。

### 3.2 落点分工

- `sdk/include/soundbridge/player.h` 注释：线程、重入、异常、所有权、停机期（**建议文本见 §10.2，交图外实现票落地；本图不改代码**）。
- 本文件 §3.1：顺序、频率、状态事件、构造期。
- 不开 ADR：除线程契约外的条目改文档即可反悔；线程契约是现状写实，不是新的架构选择。

### 3.3 与现状的 gap（交实现票，本图不改）

- 两条错误路径顺序不一致（`MusicPlayer.cpp:700,702` vs `:590,601`）→ 统一为 error→state；skip 失败不得静默停在 Stopped 而不给任何通知（保持无相邻重复即可）。
- `position` 二次 `asyncRunTask`（`:534-538`）回投 `priority_queue`、同刻不保证 FIFO → 实现须保证「同曲目会话内单调不回退」，不能让旧值排到新值之后。
- `onStateChanged` 在 `updatePlayState()` 里发且停机期已静默（`:722-724`），符合契约，不用改。

## 4. 控制命令语义（对应「控制命令的可见语义与幂等性」）

| 项 | 决策 |
|---|---|
| 返回值 | **七个控制入口全部保持 `void`**。命令是 `asyncRunTask` 排队，返回时结果尚未生效；加返回值会制造一个假的同步点，还会触发「公开 API 兼容 / 演进策略」这个 fog（**起图时尚未毕业；因本表裁定「不改签名」，该 fog 已闭合，见 §10.3**。保留当时措辞作为决策依据）。结果经回调与查询可见。 |
| 幂等性 | 重复 `play()` / `pause()` / `stop()` 无副作用、**不重复发 `onStateChanged`**；Stopped 下 `pause()` / `stop()` 幂等（既有断言升格为契约）。 |
| 命令门槛 | 不新增「已接受 / 被丢弃 / 排队中」的可见通道（WorkQueue 串行是不可推翻前提）。规定**被丢弃的命令不产生任何回调、不改变任何查询值**；「排队中」对外不可见。 |
| 四类门槛 | 连续 seek 后者覆盖前者；stop / 切歌窗口 seek 丢弃；stop 期间 `play()` 排队到 stop 完成；停机期一切命令静默丢弃。沿用 `streaming-playback-spec.md` §4.1 的状态迁移表，一字不改。 |
| 无效输入 | `setCurrentTrack()` 非法索引、`seek()` 超界、空目录扫描 → 空操作或既有扫描汇总，不新增错误码；`play()` 无曲目沿用 `onError(PlayerNoCurrent)`。 |
| 播放模式 | 五种 `PlaybackMode` 语义沿用现状映射（`player_impl.cpp:185-221` 的 `SingleOnce → CurrentItemOnce`、`SingleLoop → CurrentItemInLoop`）；`setCurrentTrack` 与自动跳轨冲突时以显式命令为准；播放列表变更后索引以 `onTrackChanged` 为准。只裁契约，不重设计列表逻辑。 |

**fog 收敛**：因不改任何签名，「公开 API 的兼容 / 演进策略」在本 effort 内无需决定，从 Not yet specified 删除；若将来要加返回值或改 `PlayerCallbacks`，须重开一张新 effort 的票，不许在本规格上打补丁。

### 4.1 列表编辑命令（2026-11-22，地图 [#260](https://github.com/wt159/SoundBridge/issues/260)）

公开面新增三条命令（`sdk/include/soundbridge/player.h`），裁决记录见 ADR [0018](../docs/adr/0018-playlist-edit-contract.md)：

```cpp
void addTrack(const std::string &path);   // 单个文件；目录请用 addMusicDirectory
void removeTrack(int index);              // 下标按「执行时刻」解释
void clearPlaylist();
```

**为什么是 `void`，而不是 `bool`**：这不是风格选择，而是 `bool` **无法正确实现**。要同步判「下标是否合法」必须读 `m_musicListProperties.size()`，而该 vector 无锁、只在 WorkQueue 线程读写（所有权清单见 `doc/buffering-switching-spec.md` §5.1）；调用者线程同步读即数据竞争（UB），且该快照在任何排队命令之后立即失效。可行的替代只有「加锁」或「加第二真相源」，分别违反 §5 单一真相源与 §4「不新增可见通道」。结论：**新增命令沿用 `void` + 纯入队**，结果经回调与查询可见。

**语义**

| 维度 | `addTrack(path)` | `removeTrack(index)` | `clearPlaylist()` |
|---|---|---|---|
| 入参 | 单文件路径（UTF-8） | 列表位置（`int`） | — |
| 传目录 | 丢弃（Warning 日志） | — | — |
| 越界 / 负数 | — | 丢弃 | — |
| 重复路径 | **允许**（两条同 `id` 记录） | — | — |
| 空列表 | 正常入列 | 丢弃 | **丢弃（幂等）** |
| 当前曲目 | 仅当原本无当前曲目时设为该条 | 删的是当前曲目 ⇒ **补位**（ADR 0018） | 变为「无当前曲目」 |
| 播放状态 | **不自动播放** | Playing 保持 Playing；结果为空 ⇒ Stopped | 结果为空 ⇒ Stopped |
| 调用者线程开销 | **零文件系统访问**（纯入队） | 零 | 零 |

索引参数用 `int` 而不是 `size_t`：与 `setCurrentTrack(int)` / `onTrackChanged(int)` / `TrackInfo::index` / `trackCount()` 同型，且负数天然表达非法（`size_t` 下传 `-1` 会回绕成巨大值）。

**失败表达：三类分治**

| 类别 | 判定 | 表达 |
|---|---|---|
| **被丢弃的命令** | 非法下标、空列表上 `clearPlaylist`、把目录传给 `addTrack`、停机期 | **零回调、零查询值变化**、Warning 日志（沿用 §4「被丢弃的命令不产生任何回调、不改变任何查询值」） |
| **命令执行失败** | `addTrack` 的文件打不开 / 格式不支持 / 提取器拒绝 | **一次 `onError(既有码, detail, -1, path)`**；不新增错误码、不改 `onError` 签名 |
| **扫描降噪（不适用）** | `addMusicDirectory` 批次中的逐文件失败 | 沿用现状 |

`addTrack` 的失败必须**绕过 `reportError` 的降噪门槛**（`MusicPlayList.cpp:750-754` 的 `shouldNotify`：已有当前曲目时不报逐文件错误）。那道门槛服务的是批量扫描的降噪；对用户显式发起的单条命令，它会让失败**完全不可见**。规则：**用户显式命令的失败必须可见**。同时 `addTrack` 必须在命令结束前排空自己产生的扫描拒绝累计（`reportScanSummary` 会 `swap` 取走），否则会以「N files cannot be played」并入下一次 `addMusicDirectory` 的批次汇总。

**回调时序**

`PL` = `onPlaylistChanged`，`TC` = `onTrackChanged`，`DC` = `onDurationChanged`，`PC` = `onPositionChanged`，`SC` = `onStateChanged`，`ER` = `onError`。

| 命令 / 结果 | 回调序列 |
|---|---|
| `addTrack`，列表原非空 | `PL(n+1)` |
| `addTrack`，列表原为空 | `PL(1)` → `TC(0)` → `DC` → `PC` |
| `addTrack` 失败 | `ER`（**不发 `PL`**，列表未变） |
| `removeTrack(i)`，`i` 非当前 | `PL(n-1)`（当前下标若因此变化，按 R2 补 `TC`） |
| `removeTrack(i)`，`i` 是当前，结果非空 | `PL(n-1)` → `TC(j)` → `DC` → `PC` |
| `removeTrack(i)`，`i` 是当前，结果为空 | `PL(0)` → `SC(Stopped)` |
| `removeTrack` 非法下标 | 无 |
| `clearPlaylist`，原非空 | `PL(0)` → `SC(Stopped)`（原状态已是 Stopped 时按 §3.1「无相邻重复」不重发） |
| `clearPlaylist`，原为空 | 无（幂等） |

三条规则：

- **R1：`PL` 先于由同一命令引发的 `TC`。** `TC` 只携带 `int`，该下标只能对着新载荷解释；反过来会让客户端拿旧列表定位新下标。
- **R2：当前曲目的下标变了就必须补发 `TC(新下标)`，即使音频没变。** 删掉当前曲目上方的任一条，当前曲目仍是同一首但其 `index` 变了；`TC` 是公开面唯一的「当前是谁」载体。反之当前曲目与其下标都不变时**不得**发 `TC`。
- **R3：不发 `TC(-1)`。** 空列表由 `PL(0)` 与 `trackCount()==0` 表达；`-1` 在 `TC` 上属新增语义（今天只用于 `onError` 的批量汇总）。

**`TrackInfo.index` 的时点语义**

1. 载荷内：`index` = 该条目在**载荷生成时刻**的列表位置，`0..n-1` 连续；仅在该次 `PL` 内有效，任何后续 `PL` 都会重编号。
2. 命令参数：`removeTrack` / `setCurrentTrack` 的 `index` 按**执行时刻**解释，不按调用时刻。连续排队两条删除时，第二条的下标指「第一条生效后的列表」——调用方自己折算，SDK 不提供快照语义。
3. 身份：`TrackInfo.id` 跨命令稳定但**不唯一**（`player.h:18-22`），因此**不提供 `removeTrack(id)`**；以 id 为键只能定义「删除全部匹配项」，属另一功能。

**空列表的可观测性**：`MusicPlayList::updateList()` 的空列表守卫（`MusicPlayList.cpp:564-569`）**不放开**——「空目录扫描不发载荷」与既有用例 `updateList with empty playlist does not call callback` 是既有契约。列表编辑命令走**独立的无条件发布路径**：`addMusicDirectory` 扫到 0 个文件仍是 0 次 `PL`，`removeTrack` / `clearPlaylist` 清到 0 条**必须**发 1 次 `PL(0)`。

**注（2026-12-12，收口后审计 [#515](https://github.com/wt159/SoundBridge/issues/515)）**：上一段的**承诺原文一字不动**，只更正它的括注引用——`MusicPlayList.cpp:564-569` 现已落在 `MusicPlayList::seatingOrder()`（补位序的 `count == 0` 早退）之内，**不是发布守卫**。守卫的实证位置是 `_updateList()`（`sdk/MusicPlayList.cpp:1328-1333`）；调用点两处：`updateList()` 经 `asyncRunTask` 投递（`:439-442`），以及 `maybeFinishScan` 尾部（`:1168`）。被取消或被换代（`isCurrentScan` 为假）的请求在 `:1153-1158` 提前返回，「空目录扫描不发载荷」因此只在**正常完成**路径上成立。命名用例位置：`sdk/test/unit/test_playlist.cpp:515`。

**ABI**：`SOUNDBRIDGE_ABI_VERSION` **保持 2**。`Player` 无虚成员、析构非虚、只有 `std::unique_ptr<Impl>` 一个数据成员 ⇒ 新增非虚成员函数不改对象布局、不改 vtable、不改任何既有符号的修饰名；`PlayerCallbacks` 与 `TrackInfo` 一字未动。ADR 0014 的 1 → 2 由 `TrackInfo` 加字段（布局变化）驱动，同批加入的四个音量方法并未单独成为升版理由。

**播放期重开失败（2026-11-22，地图 [#273](https://github.com/wt159/SoundBridge/issues/273) / [#276](https://github.com/wt159/SoundBridge/issues/276)）**

探针后关闭（[`streaming-playback-spec.md`](streaming-playback-spec.md) §4.5）把「打开」推迟到播放前，因此新增了一个失败面：入列成功、播放前重开失败。裁决如下，**既有「失败三类」一字不动**，本节只补充第四类。

| 维度 | 裁定 |
|---|---|
| 成因 | 文件被删 / 改名、权限或独占变化、句柄耗尽（探测阶段已释放，正常不应再现） |
| 错误码 | 只用既有 `FileOpenFailed`（`0x010001`）；**不新增错误码、不改 `onError` 签名** |
| `index` | 用**该条目在列表中的下标**（≥ 0），不是 `-1`——与 `addTrack` 的「条目从未入列」不同 |
| `path` | 该条目入列时的 `fullPath` |
| 通知 | **一次** `onError`，**绕过** `reportError` 的批量扫描降噪门槛（用户正在等这一次切歌，静默失败等于「点了没反应」） |
| 重试 | **不重试**：一次失败即上报，并把该 `uid` 记入本会话失败集合（`markTrackFailed`），补位序与 `skipToNextPlayable` 自然跳过它 |
| 状态落点 | **不改播放状态**。`acquire()` 必须在 `retireCurrentTask()` **之前**：失败时旧任务未被退役，当前曲目继续播放、设备队列不清空。禁止「先退役再试重开」——那会留下「解码器已停、状态仍是 Playing」的静音窗口，属于 §4 明令禁止的缺陷类 |
| 扫描汇总 | **不进** `m_scanRejects`：`reportScanSummary` 只谈入列期，播放期失败已有逐条 `onError` |
| 无当前任务时 | 与列表入口返回未接受（`accepted == false`）等价：无当前曲目 / 守卫未过时 `performSegmentSwitch` 或 `*Call` 早退、不触碰在途会话与设备队列；已执行但同步失败（`User` origin `!accepted`）时 `applySwitchOutcome` 经 `SwitchSession::decideTerminal` 落 `Keep`——保留设备队列、播放状态不变（`endSegmentSwitch` 已删） |

**等待期（pending switch）的对外语义（2026-11-23，地图 [#285](https://github.com/wt159/SoundBridge/issues/285) / [#287](https://github.com/wt159/SoundBridge/issues/287)）**

重开可能超过控制线程的等待窗口（ADR [0020](../docs/adr/0020-switch-open-bounded-wait.md)：50 ms）。超窗后切歌进入 **pending**，上表各条不变，本节只补充等待期的对外可见行为。

| 维度 | 裁定 |
|---|---|
| 状态 | 等待期**不新增状态值**，也不发中间状态事件：`Playing` 仍 `Playing`、`Paused` 仍 `Paused`、`Stopped` 仍 `Stopped` |
| `Stopped` 起点 | `next()` / `previous()` / `setCurrentTrack()` 从 `Stopped` 同样接受切换意图并可转 pending（源码核对 2026-11-23 起保持：`_next` 等三处经 `performSegmentSwitch` 调 `nextCall` / `previousCall` / `setCurrentIndexCall` 进 `SwitchSession` 的 `Request`，不因无旧任务或 `Stopped` 而走旁路；`beginSwitch` 已删）。等待期保持 `Stopped`——无旧曲可继续出声，静默属预期而非缺陷；既有「`Stopped` 起点必须显式 `play()` 才出声」语义不变，pending 只把 `play()` 的生效时刻推迟到 commit |
| 当前曲目 | 仍是旧曲：`onTrackChanged` / `onDurationChanged` **只在 commit 时**按既有次序发出；等待期不发任何「目标曲」事件，因此失败时无需撤回 |
| 音频 | 旧任务继续出声（`acquire()` 在退役之前，与上表同源）；设备队列的净空延后到 commit，见 [`buffering-switching-spec.md`](buffering-switching-spec.md) §5.1 的注记 |
| `play()` / `pause()` | 等待期 `play()` **无条件投递到控制队列**，在队列内判 `switchPending()`：若仍 pending 则登记 `Play` 覆盖（**不取消**切换、不作用于旧任务、不改当前状态、此时不清失败集），否则走正常 `clearFailedTracks()` + `_play()`。等待期 `pause()` 若仍在 pending 则登记 `Pause` 覆盖并照常 `_pause()`。会话内**最后一次用户 play/pause 胜**（`PlayOverride {None, Play, Pause}`）。commit 时按三态兑现：`Play` 先 `clearFailedTracks()` 再 `_play()`；`Pause` 保持暂停不起播；`None`（未表态）严格沿用 origin 默认（AutoSkip 起播、`SeatReplacement` 看 commit 时是否 `Playing`、`User`/`EndOfStream` 不额外 `_play`）。重开失败或作废则清零丢弃覆盖，**不回退**去播旧曲（2026-12-26 候选 04 PR-A，Q2/Q3/Q14-1，关闭 ADR 0020 前注记第 4 条空白）。落点（2026-12-26 PR-B）：`playOverride` 唯一存于 `SwitchSession::m_playOverride`（播放器 `play()` / `pause()` 调 `m_musicList->setSwitchPlayOverride(...)` 喂 `PlayOverrideEvent`，仅 `Phase::Pending` 写入）；commit 三态指令由静态真值表 `SwitchSession::decideCommit` 给出，统一由 `MusicPlayer::Impl::applySwitchOutcome` 执行（仅 `Play` 兑现起播时先 `clearFailedTracks()` 再 `_play()`） |
| `stop` / `clearPlaylist` | 立即执行既有停止路径，不等重开；`_stop()` 首行（`cur == nullptr` 早退之前）无条件调用幂等的 `cancelPendingSwitch()` 作废在途 pending（`cancelPendingSwitch` 已移 `public`），随后走既有 `stopCurrentTask()` 停止与关设备路径；晚到的 open 结果按代际守卫丢弃（2026-12-26 候选 04 PR-A，Q5） |
| `seek` | pending 等待期显式丢弃（`_setPosition` 开头检查 `switchPending()` 返回，不清队列、不改位置、不发位置回调）；同步切歌窗口由 WorkQueue 串行保证外部 `seek` 排在切歌完成后执行。丢弃后 `switchPending()` 不被 seek 改变，commit 后 `seek` 立即恢复（2026-12-26 落点消歧：原表述「维持 `m_switching` 丢弃」在补位 / Playlist recover 等待期 `m_switching` 未必置位，统一以 `switchPending()` 为准；候选 04 PR-B 起 `m_switching` 已整体删除） |
| 失败 | 一次 `onError(FileOpenFailed, index≥0, path)`、`markTrackFailed`、不重试（同步路径状态落点与上表一致）。已建立 pending 的会话（含失败后续做候选）恰有一次内部 settlement 收口：续做再次转 pending 则顺延到新 pending 结算，续做同步 commit 由 `PublishSelection.thenEmitSettlement` 原生补发 `Committed` settlement（TC 在先，PR-B 起由会话内 `m_everPending` 驱动，不再靠事后补丁），候选耗尽发 `Failed`（`EmitSettlement`）；被新意图顶替静默无 settlement。`Failed` 终态（候选 04 PR-A Q2/Q14-2/Q14-3；PR-B 起真值表唯一落点 `SwitchSession::decideTerminal`、执行落点 `MusicPlayer::Impl::applySwitchOutcome`）：`SeatReplacement` 候选耗尽**一律** `ClearAndStopPlayback` → `_stopAfterPlaylistEmptied()`（列表 `m_selectMusicProperties` 已空，必须清播放器旧指针，**不被 `Pause` 豁免**）；其余 origin 若 `playOverride == Pause` 则严格 `Keep`（零状态写入、零 `_stop()`，豁免 AutoSkip 的恢复终态与 EOS 的 `_stop()`）；否则 `AutoSkip` 落 `SwitchFailureTerminal` 对应的 `RestorePaused` / `RestoreStopped`（`SwitchSession::m_failureTerminal` 由 `SwitchRequest.failureTerminal` 携带，替代已删的 `m_pendingSkipTerminal` 寄存位：`Paused` / `NotApplicable` → `PausedState`、`Stopped` → `StoppedState`）、`EndOfStream` 落 `StopPlayback` 调 `_stop()`、`User` 落 `Keep` 不改状态。`Cancelled` 一律 `TerminalAction::None`（零设备动作）。跨新意图顶替**仅当旧会话处于 `Phase::Pending`** 时把 `playOverride` 继承进新会话 `SwitchSession::m_playOverride`（内部字段在顶替后的 `Opening` 窗口可短暂持有该继承值）；终态（commit / 耗尽失败）与 pending 期 `Cancel` 在 `step` 内立即清零。精确不变量（2026-12-26 PR-B 落点消歧，对外回调面不变）：① `m_playOverride` **仅在 `Phase::Pending`** 被 `PlayOverrideEvent` 写入（`Opening` / `Settling` / `Idle` 相写入不消费、不改值）；② `switchPending() == false`（即 `SwitchSession::isPending() == false`、非 `Phase::Pending`）时**不会再有新 `PlayOverrideEvent` 覆盖写入**，且所有同步路径对外快照 `playOverride` **恒为 `PlayOverride::None`**——所有 `Done` 决策的 `info.playOverride` 均为 `None`（`SwitchCallResult.playOverride` 恒为 `None`），`PublishSelection` 与失败快照亦按 `everPending == false` 强制取 `None`，故同步路径 `applySwitchOutcome(info, hadPending=false)` 绝不消费继承来的 override |
| 公开面 | `PlayerCallbacks` 一字不动、无新回调、`SOUNDBRIDGE_ABI_VERSION` 保持 2；pending 只是内部时序 |
- **2026-11-25 扫描期控制命令语义（[地图：扫描不阻塞控制面](https://github.com/wt159/SoundBridge/issues/313) 收口，ADR [0021](../docs/adr/0021-scan-thread-model-and-handle-budget.md)）**：扫描改为在专用线程进行、结果增量插入后，列表在扫描期是**逐步变长**的，本节各命令按此口径读：①`play()` 作用于**此刻已入列**的列表，后续插入**不打断播放、不改选中**；②首曲仍由「第一个插入成功者」登记（既有 `m_selectMusicProperties == nullptr` 守卫），一旦非空不再自动改选；③`next()` / `previous()` 的目标集合是**当前列表**，末条 clamp 语义不变（「末条」在扫描期是移动目标）；④`seek` / 音量 / 播放模式 / `stop` / `pause` 与平时**完全一致**，扫描不再使其延迟；⑤**不新增 `SCANNING` 状态**，`PlayerState` 三态取值集合与 `SOUNDBRIDGE_ABI_VERSION` 均不变，可见性由列表增长本身承担。扫描插入是 **append-only**，不改变既有条目的 index / uid，故 ADR 0020 pending 切换的 uid 校验不受影响。

### 4.2 播放模式与前进候选来源（2026-11-28，地图 [#325](https://github.com/wt159/SoundBridge/issues/325)）

本节补 §4「播放模式」行、§4.1 补位与失败两处的**候选来源**。只裁「下一条从哪里来」：ADR 0018 的 `index == 位置`、§4.1 的回调时序与 `void` 签名、公开面与 `SOUNDBRIDGE_ABI_VERSION` 全部不动。裁决正文见 ADR [0022](../docs/adr/0022-random-shuffle-bag.md)。

**四条入口与模式的关系（逐条可判定）**

| 入口 | 读模式 | `Random` 下的候选来源 | 非 `Random` 下的候选来源 |
|---|---|---|---|
| 段末自动前进 `advanceToNextTrack()` | 是 | 洗牌袋（下条 1–13） | 沿用 §4「播放模式」行既有语义：`Sequential` 尾部即止、`Loop` 环形全序、单曲两态各自 |
| 显式导航 `next()` / `previous()` | 否 | `(index + 1) % count` / `(index + count - 1) % count` | 同左（模式无关） |
| 自动跳过 `skipToNextPlayable()` | 是 | 洗牌袋 | 从当前条目起的顺序环 `(start + 1 … start + count - 1) % count` |
| 删除当前曲目补位 `seatingOrder()` | 是 | 洗牌袋 | 从删除点起的环形序 `[p … n-1] [0 … p-1]` |

显式导航的边界落点沿用既有判据：末条 `next()` 落到 `0`、首条 `previous()` 落到 `count - 1`（`sdk/test/unit/test_player_integration.cpp:786` 的 `next at last track and previous at first track clamp` 断言了这两个数值），一字不动。

**洗牌袋的十三条语义**

1. **建立时机（懒建）**：袋在 `Random` 模式下**首次发生段末前进**时建立，以当时的列表与当前曲目为准。进入 `Random` 模式本身不建立袋；`next()` / `previous()` / 点选也不建立袋。
2. **建袋内容（uid 全集减当前，不存历史）**：袋的元素是条目的 `uid`，集合为建立（或重洗）时刻列表的**全部条目减去当前曲目**。袋不保存「本轮已抽出」的历史——袋即全部状态。失败条目**不预先排除**，可播性过滤仍只在候选循环一处。测试观测面为三态：**未建 / 剩余 k 条（保序）/ 已空**。
3. **消耗粒度（一次一条）**：每次段末前进从袋中取出 1 条作为首选候选；该候选 open 或 commit 失败时**继续取出 1 条**，直到取到可播条目或袋空。`Random` 下不重放冻结的候选序（非 Random 的候选 uid 序自 2026-12-26 候选 04 PR-A 起改按 uid 记录，PR-B 起落点为 `SwitchSession::m_candidateUids` + 游标 `m_cursor`（`m_pendingSwitch` 已删），泵执行 `ResolveCandidate` 时按 `findTrackByUid(uid)` 解析并跳过已删除项；原字段 `order` 已更名，见 ADR [0022](../docs/adr/0022-random-shuffle-bag.md) 归档注记）。
4. **重洗时机（取牌时内联）**：取牌时若袋为空，在**同一次前进内**立即重洗并取出 1 条。重洗集合 = 重洗时刻列表全集减去当前曲目。若列表只有 1 条，取出当前曲目。空袋不作为可观测状态停留到下一次前进；失败链走到袋空即终止，不中途重洗。
5. **退出与重入（丢弃，不冻结）**：当前模式不是 `Random` 时，袋立即失效（等价于丢弃），观测面回到「未建」。切回 `Random` 视为新的一轮，按第 1 条重新懒建。`CurrentItemOnce` / `CurrentItemInLoop` 不做冻结。
6. **手动点选（幂等移除）**：`Random` 模式下，任何 `publishSelection` 都把该 `uid` 从袋中移除（幂等，不存在则无操作）。即袋 = 本轮「既未被取为候选、也未成为当前」的 `uid`。
7. **更新时点（取牌是唯一权威变更点）**：袋的全部读写只发生在唯一工作线程（建立、取牌、重洗、移除）。`setPlaybackMode` 在队列之外，故袋在建立时记录模式快照，每次袋操作先校验快照与当前模式一致，不一致即按第 5 条视为失效。`SwitchSession` 的 `Request` 事件本身不是袋的变更点（`step` 纯内存不动袋，`beginSwitch` 已删）：泵执行 `DrawRandomCandidate` 决策调用 `m_randomBag.pickNext`（取牌 / 袋空按 `allowReshuffle` 重洗 / 取出消耗）是前进候选的唯一取牌点；`publishSelection` 只执行第 6 条的幂等移除。
8. **新增条目（快照制）**：袋在**建立与重洗时对列表取快照**；本轮内新增的条目不进入当前袋，参与下一轮。重洗集合始终是「重洗时刻的全集减当前」。可观测结果：本轮内新 `uid` 不在 `randomBagForTest()` 的返回值里，重洗之后在其中。
9. **删除条目（按 uid 剔除）**：删除按 `uid` 从袋中剔除该条目；其余元素的相对顺序与「下一条待取」不变。`Random` 下若删除的是当前曲目，**补位从袋中取**；袋空则重洗，重洗集合 = 全集（当前已不存在）。若袋已空且重洗后仍取不到可播条目，补位失败、当前置空（`CurrentCleared`）——**「列表非空必有当前」是硬约束，本轮不重复是软约束**。
10. **失败条目（跳过并消耗）**：袋中的失败条目被取到时跳过并消耗（袋减 1），同一轮内不再出现；下一轮重洗时重新纳入，并再被跳过一次。
11. **自动跳过（统一走袋）**：`Random` 模式下，**段末前进、自动跳过、删除补位三个入口统一从袋取候选**；非 `Random` 模式维持各自既有顺序。一次取牌请求至多重洗一次。
12. **清空（清袋）**：`clearPlaylistSync()` 清袋，与 `m_failedUids` 同一处。幂等空清空保持零回调、零状态变化。
13. **单条列表（显式退化）**：列表仅 1 条时，`Random` 的段末前进重播该条并返回 `true`。这与 `CurrentItemInLoop` 的区别是**意图**而非行为：`Random` 下这是「无其他选择」，列表增至 2 条后下一次前进即恢复随机；`CurrentItemInLoop` 下无论列表多长都重播当前。

**判定接缝（不属公开面）**：袋的三态由两个只读方法给出——`randomBagBuiltForTest()`（未建 = `false`）与 `randomBagForTest()`（剩余条目，保序；未建时为空），组合为 `(false, 空)` 未建 / `(true, 非空)` 剩余 k 条 / `(true, 空)` 已抽空。接缝默认关闭、只在测试设、测完归零（与 `FileSource::setOpenDelayForTest` 同款纪律）。以上 13 条与 ADR 0022 的决策 1–13 一一对应，判据与变异点由本图外执行票承接。

### 4.3 按条时长查询（2026-12-10，地图 [#442](https://github.com/wt159/SoundBridge/issues/442) / 执行票 [#445](https://github.com/wt159/SoundBridge/issues/445)）

本节新增一个**查询**，不新增命令、不改任何既有命令语义。

- **方法**：`uint64_t Player::trackDuration(int index) const`，**非虚成员函数**，pimpl 转发。语义是「列表里第 `index` 条的**标称时长**」（毫秒）。
- **ABI**：`SOUNDBRIDGE_ABI_VERSION` **保持 2**。`Player` 无虚成员、析构非虚、只有 `std::unique_ptr<Impl>` 一个数据成员 ⇒ 新增非虚成员函数不改对象布局、不改 vtable、不改任何既有符号的修饰名；`TrackInfo` / `PlayerCallbacks` **一字未动**（同批先例见 `doc/app-ui-spec.md` 关于 ADR [0018](../docs/adr/0018-playlist-edit-contract.md) 的注记：加三个列表编辑方法仍保持 2）。
- **取值来源是发布点快照，不是活读条目**：快照在 `onPlaylistChanged` 发布时一次性构建——该回调在 SDK 单一串行线程上同步发出，此刻列表结构稳定、时长已是探测期终值。**禁止**实现成「按 `index` 去 `m_musicListProperties` 活读」：该向量无锁、扫描期会 realloc，且 `durationMs` 是裸 `uint64_t`，跨线程活读是数据竞争（`trackUidForTest` / `trackRefForTest` 的同型无锁裸读**仅供测试**，纪律见 ADR [0011](../docs/adr/0011-device-double-and-injection-surface.md)，不可作生产先例）。
- **可从回调内调用**：本方法不入队、不碰 `WorkQueue`、不持锁等待队列线程，属纯读取；§3.1「回调内禁止调用控制命令」约束的是控制命令，查询不在内。调用方仍不得在回调内调用任何**控制**命令。
- **越界与未知**：`index < 0` 或 `index >= trackCount()` 返回 `0`；标称时长未知同样返回 `0`。`0` 的语义沿用 §7（SDK 不区分「未知时长」与「零长度素材」，UI 侧一律按「未知」呈现）。调用方必须以 `onPlaylistChanged` 为准判断快照是否过期——列表变化后旧下标无意义。

**注（2026-12-10，地图 [#448](https://github.com/wt159/SoundBridge/issues/448)，裁决 [#450](https://github.com/wt159/SoundBridge/issues/450)：不存在后到值）**：本节上列各条不变，本条只**登记机制事实与未来前置**：

1. **时长只有探测期一个写点**：`signalProperties.durationMs = signalProperties.spec.durationMs`（`sdk/MusicPlayList.cpp:1011`），全仓生产侧仅此一处；解码器内部的 `m_spec.durationMs`（`sdk/audio/decode/AudioDecodeProcess.cpp`）是解码期重算的 spec，**不回写**列表条目。
2. **通知与快照同源同值**：`onMusicPlayerDurationChanged(property->signalProperties.durationMs)`（`sdk/MusicPlayer.cpp:1100`）与发布点快照 `index.durationMs`（`:1121`）读同一字段 ⇒ **播放期不存在「后到值」**，「列表时长回填」在现架构下不成立；列表快照在 `onPlaylistChanged` 发布后冻结，播放期不重取（app 侧由 `UI-S12` 判定）。
3. **未来若要引入后到值，三条前置须齐备**（缺一不得开图）：① 修订 §3.1「`onDurationChanged` 每曲恰好一次」与 §5「一个曲目会话内 `duration()` 不变」；② 提供**不重建列表**的窄通知通道——若走 `PlayerCallbacks` 加虚函数，属**真 ABI 变更**（vtable；[#442](https://github.com/wt159/SoundBridge/issues/442) 确立的「加非虚成员不破 ABI」不适用），须定向声明；③ 迁移清单至少含 `test_playback_position.cpp:216-226` 与 §5 对应断言。
4. **三条替代路径已被否决**（勿重复提议）：重发 `onPlaylistChanged`（app 侧是全量重建，播放期闪动并丢滚动/选中）；`PlayerCallbacks` 加虚函数（ABI 代价，收益仅覆盖「渐进流 + 用户停留在已播完条目」）；SDK 静默回写 + 下次列表带出（时点不可知，UI 只能轮询，撞 `UI-S12`）。

### 4.4 按条目录查询（2026-12-10，地图 [#453](https://github.com/wt159/SoundBridge/issues/453) / 执行票 [#456](https://github.com/wt159/SoundBridge/issues/456)，裁决 [#455](https://github.com/wt159/SoundBridge/issues/455)）

本节新增一个**查询**，不新增命令、不改任何既有命令语义，与 §4.3 同一模式。

- **方法**：`std::string Player::trackDirectory(int index) const`，**非虚成员函数**。语义是「列表里第 `index` 条所在目录」。
- **返回形态**：SDK 归一化的**绝对目录**——分隔符统一 `/`、**含末尾 `/`**（与内部 `FileProperties::fileDir` 同形）。绝对性取决于入列路径：曲库根扫描与 `QFileDialog` / 拖放的瞬态加入都传绝对路径，故实际为绝对。**SDK 不返回相对路径**：它不保存扫描根（`scanDirectory(rootPath)` 以参数接收，`sdk/MusicPlayList.h:234`），且根的语义（可换、可空、多来源）属呈现层。
- **空串边界**（三态合并为同一信号，与 §7 对 `0` 的处理同风格）：
  1. `index < 0` 或 `index >= trackCount()`；
  2. **URL 来源**——`http(s)://` 条目的 `fileDir` 是 URL 前缀（如 `http://host/a/`）而**不是**文件系统目录，据此显示目录会误导，故一律返回空串。判定留在 SDK 的既有分类点（`FileProperties::parseFileName()` 已做同一前缀判定），UI 不解析路径；
  3. **无路径来源**（`id` 可为空的将来形态）。
- **ABI**：`SOUNDBRIDGE_ABI_VERSION` **保持 2**。同 §4.3 的论证：`Player` 无虚成员、只有 `std::unique_ptr<Impl>` 一个数据成员 ⇒ 新增非虚成员函数不改对象布局、不改 vtable、不改既有符号修饰名；`TrackInfo` / `PlayerCallbacks` **一字未动**。**不新建 ADR**（沿用 ADR [0018](../docs/adr/0018-playlist-edit-contract.md) 先例）。
- **取值来源是发布点快照，不是活读条目**：快照在 `onPlaylistChanged` 发布时一次性构建，与 §4.3 的时长快照**同批、同一把锁**（`PlayerCallbacksAdapter` 内 `m_trackNames` / `m_durations` / `m_directories` 一起写）。**禁止**实现成按 `index` 去 `m_musicListProperties` 活读：该向量无锁、扫描期会 realloc（同 §4.3 的禁忌与 ADR [0011](../docs/adr/0011-device-double-and-injection-surface.md) 纪律）。
- **可从回调内调用**：同 §4.3——纯读取、不入队、不碰 `WorkQueue`。
- **快照时效**：调用方必须以 `onPlaylistChanged` 为准判断快照是否过期，列表变化后旧下标无意义。
- **相对化归调用方**：把绝对目录剥成「相对曲库根」是**呈现层**职责（基准只有它有）。剥根失败（根外瞬态条目）时呈现层回落绝对目录，属可见降级；本契约不规定该策略。

> **注（2026-12-21，内部重构，无对外行为变化）**：发布点快照的载体由 `PlayerCallbacksAdapter` 内四张按 index 的镜像表（`m_trackNames` / `m_durations` / `m_directories` / `m_lyrics`）收拢为一份有序条目表（`MusicIndex` 快照，见 `GLOSSARY.md`「曲目列表快照」）；本条与 §4.3 / §4.6 的按条查询、`currentTrackName` 及 `onPlaylistChanged` 的 `TrackInfo` 列表均由这一份派生，发布点、同批写入、越界默认值与回调内可调用口径一字不变；上文所写四张表名是当时实现，已不存在。

### 4.5 列表重排与整序命令（2026-12-13，地图 [#535](https://github.com/wt159/SoundBridge/issues/535) / 裁决 [#538](https://github.com/wt159/SoundBridge/issues/538) / [#539](https://github.com/wt159/SoundBridge/issues/539)）

本节新增**两条命令**（`sdk/include/soundbridge/player.h`），同属 §4.1 的列表编辑命令族；ADR [0018](../docs/adr/0018-playlist-edit-contract.md) 原文不动，文末追加注记。

```cpp
void moveTrack(int from, int to);                     // to = 移动完成后的最终下标
void setPlaylistOrder(const std::vector<int> &order); // 必须是「现有下标的排列」
```

**`moveTrack`：单条移动**

| 维度 | 裁定 |
|---|---|
| 入参语义 | `from` / `to` 按**执行时刻**解释（与 `removeTrack` 同口径）。`to` 以「**移除该条之后**的序列」解释：`[A,B,C]` 上 `moveTrack(0, 2)` ⇒ `[B,C,A]`；`moveTrack(2, 0)` ⇒ `[C,A,B]` |
| 静默丢弃（零回调） | 空列表、`from` / `to` 越界（`< 0` 或 `>= trackCount()`）、`from == to`、`trackCount() == 1` |
| 失败分支 | **无**（零文件系统访问）⇒ 不发 `onError`、不新增错误码 |
| 回调序 | 成功 ⇒ 恰一次 `PL(新序全量)`；当前曲目下标因此变化（含移动的正是当前曲目）⇒ 再补 `TC(新下标)`，**`PL` 在前**（R1 / R2） |
| 播放 | **不中断、不重开解码**、位置不回零（移动当前曲目仍保持 `Playing`，对齐「删除当前曲目」的口径）；移动其他条目对解码链零影响 |
| 批量形态 | **不提供**（`moveTracks(vector<int>, int)` 要额外定「`fromIndices` 是否保相对序、是否允许重叠、是否去重」三条新歧义，而它省的只是 N 次入队） |

**`setPlaylistOrder`：整序一次**

| 维度 | 裁定 |
|---|---|
| 合法性 | `order.size() == trackCount()`，每个元素在 `[0, n)` 内且**恰出现一次**；否则 ⇒ **静默丢弃、零回调**（与 `moveTrack` 同口径） |
| 能力边界 | 只能改**顺序**：不能改「有哪些曲目」、不能改任何条目内容；`TrackInfo` 一字不进 |
| 回调序 | 成功 ⇒ 恰一次 `PL(新序全量)`；当前曲目下标因此变化 ⇒ 再补 `TC(新下标)`（R1 / R2）；下标未变时**不补发** |
| 播放 | 不中断、不重开解码；位置不回零 |
| `Random` | 洗牌袋以 `uid` 记账，整序**不改变袋内成员**；「重洗集合 = 重洗时刻列表全集减当前」按 ADR [0022](../docs/adr/0022-random-shuffle-bag.md) 决策 4 / 8 执行，**不新增分支** |
| 用途约束 | UI 侧只用于「整序」（§8.16 的按名排序）。**禁止**当作「app 持有列表」的通用替换口——SDK 仍是唯一顺序真源，入参收窄正是为守住这一点 |

**为什么不新开 ADR**（ADR 编号不推进）：两条命令是 ADR 0018 同一契约族的第四条与第五条，**没有新的取舍面**——`void` + 纯入队（§4 首行）、执行时刻下标（§4.1 第 2 条）、静默丢弃零回调（§4 命令门槛）、`PL` 先于 `TC`（R1）、非虚成员不改 ABI 全部沿用既有成文条款。唯一的新决策是 `setPlaylistOrder` 的**入参收窄**（先否决、后收窄），它以「推翻记账 + 边界声明」的形式落在裁决 [#539](https://github.com/wt159/SoundBridge/issues/539)、本文本节与 `doc/app-ui-spec.md` §10 的定向解除注记里，属**可逆**的接口边界而非难逆转的架构选择。ADR 三条件（难逆转 / 无上下文会惊讶 / 有真实取舍）因此不满足。

**ABI**：`SOUNDBRIDGE_ABI_VERSION` **保持 2**。`Player` 无虚成员、析构非虚、只有 `std::unique_ptr<Impl>` 一个数据成员 ⇒ 新增非虚成员函数不改对象布局、不改 vtable、不改任何既有符号的修饰名；`PlayerCallbacks` 与 `TrackInfo` **一字未动**（同批先例见 §4.3）。app 侧接缝 `PlayerCommandPort` **20 → 22**（两条命令各一个纯虚方法）。

**不做**：不加 `moveTrack` 的返回值（§4 首行的 `bool` 论证同源）、不加批量移动、不加 `sortTracks(SortKey, bool)`（姓名比较规则是呈现层的事，不下沉 SDK）、不加「回到扫描序」命令（扫描序在会话内已不存在，留副本即双序）。

### 4.6 按条内嵌歌词查询（2026-12-20，地图 [#652](https://github.com/wt159/SoundBridge/issues/652) / 裁决 [#655](https://github.com/wt159/SoundBridge/issues/655) / [#656](https://github.com/wt159/SoundBridge/issues/656) / [#657](https://github.com/wt159/SoundBridge/issues/657) / [#658](https://github.com/wt159/SoundBridge/issues/658) / 执行票 [#659](https://github.com/wt159/SoundBridge/issues/659)）

本节新增**一条查询**（`sdk/include/soundbridge/player.h`），属只读成员，不入队、不触发回调：

```cpp
std::string trackLyrics(int index) const;   // 列表第 index 条的内嵌文本歌词原文
```

| 维度 | 裁定 |
|---|---|
| 签名与 ABI | **非虚** `const` 成员，与 `trackName` / `trackDuration` / `trackDirectory` 同型；`SOUNDBRIDGE_ABI_VERSION` **保持 2**（`Player` 仍无虚成员、析构非虚、仅 `std::unique_ptr<Impl>` 一个数据成员）；`TrackInfo` / `PlayerCallbacks` **一字未动**，`PlayerCommandPort`（22）与 `AppUiPorts`（四字段）不动 |
| 返回值 | **原文**：探测期（`MusicPlayList::probeMusicFile` 构造提取器时）从容器文本歌词标签解析、经 `LyricsTag` 统一归一后的合法 UTF-8——无前导 BOM、无 NUL、≤ 64 KiB、≤ 2048 行，内部非法 UTF-8 已按最大子部替换为 `U+FFFD`；**不解析 LRC**（时间标签与行切分归 app）、不转义、不 trim。SDK 不合并任何来源：容器内选帧（如 `LYRICS` 先于 `UNSYNCEDLYRICS`）归探测期，`.lrc` 文件与内嵌歌词的取舍归调用方（见 `doc/app-ui-spec.md` §8.12 注记） |
| 空串边界 | index 越界（`< 0` 或 `>= trackCount()`）、未知下标、无该标签、标签仅 ASCII 空白、标签被拒（`malformed` / `encoding` / `oversize`）、该格式不在 P1 五格式内（或落在 ASF 手写回退路径）⇒ **空串**；不抛异常、不发回调。被拒时 SDK 在探测期对每文件至多发一条 `WARN`（带 path / reason / bytes，不打印歌词正文），不影响探测与入列 |
| 发布点快照 | 与 `trackName` / `trackDuration` / `trackDirectory` **同一批**：`PlayerCallbacksAdapter` 在 `onPlaylistChanged` 回调锁内与 `m_trackNames` / `m_durations` / `m_directories` 同批更新 `m_lyrics`，列表扫描 / 重扫 / 增删 / 重排 / 整序 / 清空的发布时刻即更新；查询只读该快照 |
| 禁止按 index 活读 | 实现**不得**按 index 回读 `m_musicListProperties` 等内部条目：探测结束即释放数据源租约（`streaming-playback-spec.md` §4.5）、条目元数据可能在播放期被替换，活读会与刚发布的列表不一致 |
| 可从回调内调用 | 纯读取，只取适配器锁与成员映射：不入队、不碰 `WorkQueue`、不等播放线程，**可从任意回调（含 `onPlaylistChanged`）内直接调用**，与既有 getter 同一口径（§5：回调滞后时以最新查询为准） |
| 旧下标失效 | 列表任何变化（扫描结果替换、删除、`moveTrack` / `setPlaylistOrder` 重排、清空）后旧下标立即指向新位置的条目；调用方须在 `onPlaylistChanged` 后重取。空列表（`index == -1`）调用返回空串 |
| 不做 | 不加「是否有歌词」布尔查询（空串即无）、不加按来源区分的返回值（来源标记不属 SDK，见 §5 与 `app/playerport.h`）、不加 LRC 解析 / 时间轴查询、不加按 index 触发的懒解析（解析在探测期一次完成）、不新增回调与错误码 |

**为什么不新开 ADR**：与 §4.3 的 `trackDirectory` 同型——非虚只读成员 + 发布点快照 + 零新取舍面（「读原文还是解析后」「谁选来源」已在 #655–#658 裁决并登记于 `doc/app-ui-spec.md` §8.12 与 §10），不满足 ADR 三条件。

**ABI**：`SOUNDBRIDGE_ABI_VERSION` **保持 2**；`sdk/version.cpp` 的公开成员签名断言新增 `trackLyrics`（`PlayerStringIntConst`），断言条数 28 → 29。

> **注（2026-12-20，执行票 [#660](https://github.com/wt159/SoundBridge/issues/660)，内嵌文本歌词 P2）**：上表「空串边界」里的「P1 五格式」按 P2 扩为 P1 五格式 + ogg / mkv / mka / opus / aiff / aif / wav 的读出（键表、回退、忽略规则与拒绝口径见 `doc/app-ui-spec.md` §8.12 P2 注记）；共享 `MKVExtractor` 的 `.w64` / `.au` / `.nsp` / `.amr` 与网络源仍为空串。P2 不新增查询、不加字段、不改发布点（仍在 `onPlaylistChanged` 与 `m_trackNames` 同批刷新 `m_lyrics`）；签名、`SOUNDBRIDGE_ABI_VERSION`（2）与其余边界一字不变。

> **注（2026-12-21，同 §4.4 重构注）**：`m_trackNames` / `m_durations` / `m_directories` / `m_lyrics` 四张镜像表已收拢为单一 `MusicIndex` 快照，`m_lyrics` 不再单独存在；歌词仍与其它字段同批发布、只读快照，签名、边界与 §4.6 契约不变。

### 4.7 整条曲目记录读取（2026-12-22，读取面收拢）

本节新增**两条查询**（`sdk/include/soundbridge/player.h`），与 §4.3 / §4.4 / §4.6 同属只读快照读取面，不新增命令、不改回调载荷：

```cpp
struct TrackRecord {
    int index;
    std::string name;
    std::string id;
    uint64_t durationMs;
    std::string directory;
    std::string lyrics;
};
TrackRecord Player::trackRecord(int index) const;
std::vector<TrackRecord> Player::trackRecords() const;
```

| 维度 | 裁定 |
|---|---|
| 签名与 ABI | 两条均为**非虚** `const` 成员，与 `trackDuration` / `trackDirectory` / `trackLyrics` 同型；`SOUNDBRIDGE_ABI_VERSION` **保持 2**（`Player` 无虚成员、析构非虚、仅 `std::unique_ptr<Impl>` 一个数据成员）；`TrackInfo` / `PlayerCallbacks` **一字未动**，`PlayerCommandPort`（22）与 `AppUiPorts`（四字段）不动。**不新建 ADR**（沿用 §4.3 / §4.4 / §4.6 与 ADR 0018 先例：纯增量只读读取面，无新取舍面） |
| 来源 | 只读 `onPlaylistChanged` 发布点建的同一份 `MusicIndex` 快照（见 `GLOSSARY.md`「曲目列表快照」「曲目记录」）；**禁止**按 index 活读 `m_musicListProperties` |
| 字段口径 | `index` / `name` / `id` 同 `TrackInfo`；`durationMs` 同 §4.3；`directory` 同 §4.4（URL / 无路径为空串）；`lyrics` 同 §4.6（原文，越界 / 未知 / 无标签 / 被拒为空串） |
| 越界与空表 | `trackRecord(index)` 越界返回默认记录（`index == -1`、空串、`durationMs == 0`）；`trackRecords()` 返回按列表顺序（index 升序）的全部记录，尚未发布或列表为空返回空表 |
| 既有单字段查询 | `trackDuration` / `trackDirectory` / `trackLyrics` / `currentTrackName` 保留原签名与原边界，仍是同一快照上的薄委托，不从公开面移除 |
| 回调内可调用 | 同 §4.3：纯读取、不入队、不碰 `WorkQueue`，可从任意回调（含 `onPlaylistChanged`）内调用 |
| 旧下标失效 | 列表变化后旧下标立即指向新位置；调用方以 `onPlaylistChanged` 为准重取 |
| 调用方消费 | `PlayerController::onPlaylistChanged` 改为一次 `trackRecords()` 遍历构建视图（名称 / 身份键 / 时长 / 目录 / 当前曲内嵌歌词），不再逐首回查单字段，也不依赖 `onTrackChanged` 先于 `onPlaylistChanged` 的时序 |

## 5. 查询与事件的真相源（对应「单一真相源：查询与事件的一致性」）

- **唯一权威**是内部 `MusicPlayerState`（状态）与消费端累计值 `segmentBaseBytes + m_readPos`（位置），标称时长由提取器 init 期给出。对外 `state()` / `duration()` / `position()` 是它们的实时投影；`onStateChanged` 等事件是**变更通知**，允许滞后于查询但不得丢失（停机期除外）。
- `PlayerCallbacksAdapter` 自缓存的 duration / position / trackName / index（`player_impl.cpp:124-128`）只是 getter 的快照，**不是第二真相源**；`app/PlayerViewState` 是 UI 缓存（app 界外）。SDK 侧契约要求：回调按值发出、不共享内部缓存指针，让调用方不必猜。
- 调用方**以查询做决策、以回调刷新视图**；回调滞后时以最新查询为准。
- 一致性窗口：一个曲目会话内，`duration()` 不变（既有 `test_playback_position.cpp:216-226` 断言）、`position()` 单调不回退、新曲归零；切歌瞬间允许「旧曲 position 与新曲 duration 交错」，但 `onTrackChanged` 之后的第一个 `onPositionChanged` 必须属于新曲。
- 既有判据**升格为契约、数值一字不动**：position getter 与回调差 ≤50 ms（`TestSdkSuite.cpp:531-532`）、`onDurationChanged` 每曲一次（`:527`）、getter 与回调一致（`:529-530`）、状态序列无相邻重复（`:540-588`）。不新造容差。
- 事实基线更正：`m_viewState` 在回调线程写、UI 线程读，但 Qt QueuedConnection 按值拷贝 emit，实际竞争只在直接读 getter 的那条路径；属 app 实现细节，SDK 契约不为此增加锁。

## 6. 错误与状态（对应「错误与状态的先后及上报范围」）

### 6.1 先后

统一 **error → state**（理由见 §3.1）。autoSkip 开启且跳轨成功时状态可能不变，此时只有 `onError`；skip 失败时补一次状态事件（遵守无相邻重复）。与 §3.1 的顺序表是同一条契约，不另立规则。

### 6.2 必须上报清单

| 类别 | 错误码 | 说明 |
|---|---|---|
| 无曲目 / 设备 | `PlayerNoCurrent`、`AudioDeviceOpenFailed`、`AudioDeviceStartFailed` | 沿用 `MusicPlayer.cpp:287-309` |
| 解码汇总 | `DecodeInitFailed`、`DataTruncated`、`DataCorrupted`、`Resample*` 等 | 播放期 EOS 汇总（`:576-591`） |
| 扫描 | `FileOpenFailed`、`ExtractorUnsupported`、`ExtractorInitFailed` 及 `index=-1` 批量汇总 | `MusicPlayList.cpp:242,260-283` |

> **行号注记（2026-11-22，收口后审计）**：上表三处 `文件:行号` 是 2026-11-08 基线写下的指针，行号已随后续落地漂移（`MusicPlayer.cpp:287-309` 现为 `setPosition`，`MusicPlayList.cpp:242,260-283` 现为构造与对外转发），**不得当作导航**，以函数名为准。现行落点：`PlayerNoCurrent` / `AudioDeviceOpenFailed` / `AudioDeviceStartFailed` 在 `MusicPlayer::Impl::play()`（`MusicPlayer.cpp:474` / `:495` / `:510`）；播放期解码汇总在 `MusicPlayer::Impl::handleDecodeError`（`MusicPlayer.cpp:964`，调用点 `:506`、`:932`）；扫描上报在 `MusicPlayList::addMusicInternal`（`MusicPlayList.cpp:606-686`），播放期重开失败在 `MusicPlayList::reportPlaybackOpenFailure`（`:1030-1050`）；`traceId` 刷新在 `MusicPlayer::Impl::bumpTraceId`（`MusicPlayer.cpp:1244-1249`）。本节既有行一字未改。

**有码但不承诺上报**：`PlaylistEmpty`、`ResampleInitFailed`、`ResampleFailed` 在 `sdk/ErrorCode.cpp` 有查表项，#76 实测生产链**零上报点**（resample 初始化失败实际报 `DecodeInitFailed`，`AudioStreamDecoder.cpp:163,792`）。本规格把它们明确标为「内部查表项，调用方不得等待其回调」，**不新增上报点、不删码**（错误码体系界外）。

> **注记（2026-12-14，地图 [#549](https://github.com/wt159/SoundBridge/issues/549) / 裁决 [#552](https://github.com/wt159/SoundBridge/issues/552)）——「有码但不承诺上报」的定义与再开条件。** 上段既有行一字未改，本注只补定义、更正指针、登记再开条件。
>
> 1. **定义**：「**有码但不承诺上报**」= 在 `sdk/ErrorCode.cpp` 有查表项、值集合冻结期内保留、生产链**零上报点**的码。它不是两种东西：① **不是「将来会报」的能力承诺**（无时间表，唯一通道是本注第 3 点）；② **不是「仅供诊断输出」的码**（今天连诊断输出也没有，`detail` 只在 `DecodeInitFailed` 的 detail 里留痕）。`doc/observability-contract.md` §3 写作「有码不承诺上报」指同一事，不另立术语、不视为第二真源。
> 2. **行号更正**：上段所记 `AudioStreamDecoder.cpp:163,792` 是时点笔误；两处重采样初始化失败实际在 **`:184`** 与 **`:911`**（`setError(DecodeInitFailed, "resample init failed")`）。`163` 是 `shouldTrustExtractorPcmFormat` 段、`792` 是 live reconnect 段。**上段原文一字不动，判定以本注为准**——与本节 2026-11-22 行号注记同一手法。
> 3. **再开条件（把测试注释升为条文）**：给清单内任一号新增上报点属**契约变更**，必须同批：① 重审其 `action`（`ResampleInitFailed` / `ResampleFailed` 现为 `SkipTrack`，一旦上报即自动跳轨；`PlaylistEmpty` 为 `None`）；② 补判据；③ 在本段追加更正。不得以「`test_error.cpp` 注释里早写了」为由直接加调用点。
> 4. **上表 `Resample*` 的读法（同节内的表面冲突）**：§6.2 表「解码汇总」行的错误码列写有 `Resample*`，与下文「这两个 Resample 码零上报」表面矛盾。正确读法：该行指**重采样失败会被汇总上报为 `DecodeInitFailed`**（`AudioStreamDecoder.cpp:184` / `:911`，detail `"resample init failed"`），**不是**指 `ResampleInitFailed` / `ResampleFailed` 两个枚举值。**表行原文一字不动**，按本注读。
> 5. **机械守卫**：`scripts/audit_invariants.py` 的 `audit_unreported_codes()`——从本段「**有码但不承诺上报**：」解析清单（脚本不写字面表）；断言每码在 `sdk/` 非 `test/`、非 `ErrorCode.{hpp,cpp}` 中只允许出现在 `sdk/include/soundbridge/error.h` 枚举行与 `sdk/error_impl.cpp` 的 `static_assert` 行（编译期对齐，不是上报点）；新增引用 ⇒ 红。


`traceId`：一次播放会话一个 id，`play`（Stopped 时）/ `next` / `previous` / `setCurrentTrack` 刷新（`MusicPlayer.cpp:745-761`）；随 `onError` 透传。`detail` 与 `path` 在批量汇总时可为空；`trackIndex` 在批量汇总时为 `-1`，单曲错误时为具体索引。

> **注记（2026-12-14，地图 [#549](https://github.com/wt159/SoundBridge/issues/549) / 裁决 [#553](https://github.com/wt159/SoundBridge/issues/553)）——`traceId` 口径补全。** 上段既有行一字未改，本注记只补定义、更正指针、记录代价。
>
> 1. **术语**：上段「一次播放会话」指**两个刷新点之间的一段播放**，不是「一次连续收听」。`stop` 不刷新（停止后 trace 仍是上一段的）；下一次 `play`（Stopped 起步）才开启新段。
> 2. **刷新点仍是四个**：`play`（Stopped 时）、`next`、`previous`、`setCurrentTrack`。**切歌被拒绝时同样刷新**（`beginSegmentSwitch` 先于导航结果执行，`MusicPlayer.cpp:806-810`）——即「trace 变了」只说明「发出了切歌命令」，不说明「确实换了曲目」。
> 3. **代价**：一次连续收听跨多个 traceId，不能按整次听歌聚合；聚合单位是段。
> 4. **指标标签归属分两类**：`switch_open_ms` / `switch_open_pending_total` / `track_switch_ms` 携带**本次切歌开启的新 trace**；`open_file_ms` / `datasource_open_*` 携带**记录时刻的环境 trace**，与该曲是否被播放无关（`MusicPlayList.cpp:1044-1046`、`:1573-1575`、`:1633-1634`、`:1668-1669`、`:829`/`:846`）。两类不得混作同一会话聚合。
> 5. **公开面承诺**：`onError` 的 `traceId` 非空、与其日志行一致、同段内不变（`player.h:44-47`；app 侧 `Trace:` 行见 `app-ui-spec.md:561`）。**不承诺**格式、跨进程/跨机器唯一；不是请求 ID；不新增 getter。
> 6. **行号更正**（以上段指针为准，不当作导航）：`traceId` 刷新 `bumpTraceId` 现行 `MusicPlayer.cpp:1404-1409`（上段写 `:745-761`，`:331` 注记写 `:1244-1249`，均已漂移）；构造兜底 `:218-219`；三码上报现行 `:498`/`:519`/`:534`（`:331` 注记写 `:474`/`:495`/`:510`）。机械守卫：`scripts/audit_invariants.py` 的 `audit_trace_guard()`（`beginSegmentSwitch` 体内有 `bumpTraceId(`、`bumpTraceId` 体内有 `setTraceId(`、`Impl` 构造体内有 `m_traceId = newTraceId()`）+ `sdk_interaction_tests` 的空列表两次 `play()` 行为用例。


### 6.3 自动跳轨口径

契约以 `streaming-playback-spec.md` §4.1 的 **`ErrorAction::SkipTrack`（不看 recoverable）+ `shouldAutoSkipOnError()`** 为准。事实基线更正：`count<=1` / `failures<count` 门槛是 `shouldAutoSkipOnError()` **两处共用**（`:729-743`），并非播放列表错误路径独有；唯一差别是 `handleDecodeError` 额外要求 `action == SkipTrack`。是否把 `action` 检查补到播放列表路径属实现细节，**登记为图外实现项**，本图不改列表逻辑（`doc/bad-input-spec.md` §12 界外）、不改 `m_autoSkipOnError`。

## 7. 标称时长为 0 的场景（对应「标称时长为 0 时的公开契约」）

三处口径互斥（规格 §6 要求显式 `INVALID_OPERATION` / `Player::seek()` 返回 `void` 且静默丢弃 / app 靠 `setRange(0,0)` 隐式退化）裁定如下：

- **保持 `void` 签名，不新增错误码、不改 `onError` 签名**。`INVALID_OPERATION` 实为 `sdk_utils::status_t = -ENOSYS`（#76 实测），是**内部降级码，不对外暴露**；`streaming-playback-spec.md` §6 的措辞按此回填。
- `durationMs == 0 && pos > 0` 时 `seek()` 为**空操作**：不回退 `position()`、不发 `onPositionChanged`、不改状态、不发 `onError`；`pos == 0` 例外保留（归零）。`pos > durationMs` 的静默丢弃与之一致，统一按空操作处理。
- 标称时长为 0 时，`position()` / `onPositionChanged` 仍按已消费 PCM 时间照常推进（ADR 0003）；`duration()` 返回 0 表示**标称时长未知**，SDK 不区分「未知时长」与「零长度素材」。
- UI 从 `duration() == 0` 这一个信号得知不可 seek；**不引入能力位 / `isSeekable()`**。app 作为验收场景，只验证该信号可用，不写 UI 规范。**2026-11-11 补充**：[网络音频源接入规格](network-audio-source-spec.md) 沿用本条，能力模型只放数据源层内部、公开面不变，见该规格 §5.4 / §8.2。
- **fog 收敛**：「能力查询是否独立成 API」裁定为不需要，从 Not yet specified 删除；「显式拒绝」的判定落在可红可绿的空操作判据上（§8），不是对调用方的返回码。

## 8. 验收判据与回归基线（对应「契约的验收判据与回归基线」）

| 契约 | 判据 | 落点 |
|---|---|---|
| 三态取值与边界场景 | 状态序列、切歌不闪 Stopped、错误不进状态面 | `sdk_player_tests` / `sdk_interaction_tests` |
| 回调三连、error→state、无相邻重复 | 回调顺序记录 + 计数 | `sdk_player_tests`（`PlayerMocks.hpp`） |
| 幂等、无效输入、门槛丢弃 | 不重复发状态、被丢弃命令不改变查询值 | `sdk_unit_tests` / `sdk_interaction_tests` |
| position 单调 / 新曲归零 / getter 与回调 ≤50ms / duration 每曲一次 | 既有断言，**数值一字不动** | `sdk_player_tests` / `test_playback_position.cpp` |
| 必须上报清单、三码不承诺上报 | 错误码 × 回调计数 | `sdk_unit_tests`（`test_error.cpp`） |
| `durationMs==0` 的 seek 空操作 | 位置不回退、无新回调、无状态变化 | `sdk_interaction_tests` |
| 列表编辑命令的语义、时序与失败表达（§4.1） | 载荷 `index` 连续、R2 的「补发 / 不补发」两态、清空到 0 条必发 `PL(0)`、`addTrack` 失败必发 `onError`、删除后播放不静音 | `sdk_unit_tests` / `sdk_interaction_tests` |

- **判据不新造**：沿用 `max(1%,150ms)`、`r × good`、5pp、零容差差分与上述既有数值；坏输入 55 例 / 覆盖度 15 行是不可动基线。
- 线程契约用 `promise/future` 或轮询验证状态迁移（`sdk/test/unit/AGENTS.md:34`），不裸 sleep；重入 / 所有权 / ABI 类只写头文件注释 + 本规格，**不做最小可测替身**（回调内发命令会自锁，测不出有效结论）。
- **2026-11-08 条款重审（[#109](https://github.com/wt159/SoundBridge/issues/109)）**：上面「判据不新造 / 不做最小可测替身」禁止的是**为验证而造第二套可测替身或另立判据数值**；C1 / C5 的缺口属于「契约已有、但无法注入错误」的另一类问题。[#109](https://github.com/wt159/SoundBridge/issues/109) 单开 effort 重审后批准**一个**默认关闭的注入点（`AudioDevice::setForceOpenFailureForTest()`，落点见 §10.4），不新增判据数值、不改既有判据、不新增 `add_test` 分组。这是**一次限定例外**，不构成可推广的新接缝惯例；将来若要再新增注入点须另开票重审。
- 落点分工：头文件注释 = 线程 / 重入 / 异常 / 所有权；本规格 = 全部契约表；ADR 0004 = 仅「三态」这一条。
- **CI 不动**：14 个 `sdk_*` 目标、TIMEOUT、快集 / 全量集划分、耗时 gate 全部沿用 #52 决策；StreamingBudget 仍是「只记录不设门槛」的先例。新增用例若写文件必须带 pid（`#76` 与 `sdk-windows.yml -j4` 的教训）。

## 9. 与既有文档的接缝

| 文档 | 处置 |
|---|---|
| `doc/streaming-playback-spec.md` §1 / §10.4 | 界外声明「留给独立地图」改为指向本规格 |
| 同文件 §4.1 | `ERROR` / `SWITCHING` 措辞改为「播放任务状态」，不新增状态机 |
| 同文件 §6 | `INVALID_OPERATION` 改为「内部降级码，不对外暴露」，见本规格 §7 |
| `GLOSSARY.md` | 增收「播放状态」「播放任务状态」两条（已就地写入） |
| `doc/开发方向建议.md` 方向六 | 加注：六态设想已裁定为保持三态，见 ADR 0004 |
| `doc/SoundBridge_Complete_Analysis.md` | 「双线程」描述按 #76 实测更正为单 WorkQueue 线程 |
| `doc/bad-input-spec.md` §2.1 / §12、覆盖度矩阵 15 行 | **一字不动** |

## 10. 从决策到实现

### 10.1 实现清单（已由图外执行票落地）

| 编号 | 内容 |
|---|---|
| C1 | 两条错误路径统一为 error→state；skip 失败补一次状态事件 |
| C2 | `position` 二次 `asyncRunTask` 保证同曲目会话内单调不回退 |
| C3 | `player.h` 加注释：线程 / 重入 / 异常 / 所有权 / 停机期（建议文本见 §10.2） |
| C4 | `durationMs==0` 的 seek 空操作与「无新回调」判据用例 |
| C5 | 播放列表错误路径是否补 `ErrorAction::SkipTrack` 检查（§6.3 登记项） |
| C6 | 回调顺序 / 幂等 / 必须上报清单的补强用例（不改既有数值） |

实现路线沿用 #53 第 10 章：`/to-spec` 折叠 linked decisions → `/to-tickets` 拆执行票 + 原生阻塞边 → `/implement-spec` 在 integration branch 上实现、一次 `/code-review`。**该链已于 2026-11-08 跑完**：Spec [#85](https://github.com/wt159/SoundBridge/issues/85)、执行票 [#86](https://github.com/wt159/SoundBridge/issues/86)–[#92](https://github.com/wt159/SoundBridge/issues/92)、集成分支 `implement/player-state-contract`；C1–C6 全部落地，逐项落点见 §10.4。

### 10.2 `player.h` 建议注释文本（已由 [T01 / #86](https://github.com/wt159/SoundBridge/issues/86) 落地）

```
// 回调在 SDK 内部单一串行线程上同步发出，不在调用者线程、不并发。
// 调用方自行 marshal 到自己的线程。回调内禁止调用 Player 的任何控制命令，
// 禁止析构 Player，禁止抛异常。callbacks 由调用方持有，须活过 Player 析构；
// 停机期间不保证也不发送任何回调。
```

### 10.3 fog 清理与已知代价

- fog「公开 API 的兼容 / 演进策略」→ 因不改签名而闭合，删除（§4）。
- fog「能力查询是否独立成 API」→ 裁定不需要，删除（§7）。
- fog「契约漂移的长期观测口径」→ **2026-11-08 已由地图「观测指标、drift 判定与契约漂移守护」（[#94](https://github.com/wt159/SoundBridge/issues/94)）收口**，见 `doc/observability-contract.md` §7：观测对象限定为公开契约面，长期观测 = 规格 / ADR 版本化记录 + 既有可红可绿判据，不新增 CI step / 日志摘要 / 第二个真相源；「不作为失败门禁」的标准措辞见其 §3.1，并明确「观测记录非门禁」与「契约本身仍由既有判据门禁覆盖」二者不互替。本图不新开 ADR。
- **已知代价**：三态无法区分「准备中」与「停止」，调用方只能靠 `trackCount()` / 回调组合判断；error→state 的顺序调整会让播放列表错误路径的 UI 提示相对状态晚一步，属可接受代价（避免 autoSkip 场景下先发一个不存在的状态）。
- 端到端 drift / 切换开销 / 观测指标判据仍是 #42 残留 fog 与 #68 交棒的另一 effort，与本图无关。**2026-11-08 更新**：该 effort 已由 [#94](https://github.com/wt159/SoundBridge/issues/94) 裁决完毕，见 `doc/observability-contract.md` §4–§6；数值阈值仍按定标流程留待后续 effort，本图不改。
- §10.4 的 **C1 / C5 端到端判据缺口**曾长期保持登记状态：#94 的「只观测不注入」覆盖不到带状态变化的错误路径，界外已排除「新增可注入错误接缝」，见 `doc/observability-contract.md` §7.4；O 链收口时本项曾是「唯一仍保留的判据缺口」，属已登记 / 已解释 / 已给未来条件的已知代价，不是待裁决 fog。**2026-11-08 已收口**：用户拍板单开 effort，[#109](https://github.com/wt159/SoundBridge/issues/109) 重审 §8「不新造接缝」并批准一个默认关闭的注入点，[#110](https://github.com/wt159/SoundBridge/issues/110) 落地判据；PR [#111](https://github.com/wt159/SoundBridge/pull/111) 合并为 `8b364301a`，Linux `sdk-coverage` `42487403007` 与 Windows `sdk-windows` `42487403112` **PR 阶段双绿（均 attempt=1）**，票 #110 已 CLOSED 并留 resolution。**缺口已补齐**，落点、变异验证与 `ctest -j4` 对照证据见 §10.4；撤掉注入点须走该节的反悔通道。此前「要补判据须由人拍板 / 在此之前维持现状」是收口前的历史表述，保留作决策留痕。

### 10.4 实现落地记录（2026-11-08）

| 编号 | 落点 |
|---|---|
| C1 | `sdk/MusicPlayer.cpp::onMusicPlayListError` 先 `onError`、仅在「不跳轨 / 跳轨失败」时发状态；`updatePlayState` 以「最近真正发出去的状态」去重 |
| C2 | `reportPosition` 统一 seek / 消费循环 / 切歌三个位置出口，用 `m_positionFloor` + `m_positionTrackIndex` + `m_positionEpoch` 保证同曲单调、换曲归零、旧会话在途任务失效 |
| C3 | `sdk/include/soundbridge/player.h` 按 §10.2 落地五条注释 |
| C4 | `sdk/test/unit/test_player_integration.cpp` 两条空操作判据（无曲目 `duration()==0` / 起播后超界 seek） |
| C5 | 播放列表错误路径补 `ErrorAction::SkipTrack` 检查；`sdk/test/unit/test_error.cpp` 的 action 表锁住口径输入值 |
| C6 | 曲目三连、重复命令幂等、状态序列无相邻重复的补强用例 |

- **回归与审查**：本地 `ctest -j4` 14/14 绿（含坏输入四段与覆盖度）；一次 `code-review` 提出的 4 条 Major（会话代际漏钳制、状态去重键错误、用例与目标路径错配、裸 sleep / 无声卡 flaky）与 4 条 Minor 已在一个修复提交里全部处理，细节见各票 resolution comment。既有容差数值、坏输入 55 例、14 个 `sdk_*` 目标与 TIMEOUT 全部未动。
- **务实取舍**：C1–C6 都改同一批文件，且本机 Qt/ffmpeg 依赖与 `build/` 缓存绑定主工作区，多 worktree 独立编译不可行；故 implementer 按拓扑序在同一 integration branch 上逐票提交，task graph、原生阻塞边与一次 `code-review` 均保留。
- **C1 / C5 端到端判据已补齐（2026-11-08，[#109](https://github.com/wt159/SoundBridge/issues/109) / [#110](https://github.com/wt159/SoundBridge/issues/110) / PR [#111](https://github.com/wt159/SoundBridge/pull/111)；PR 阶段 CI 双绿已验证，合并后 push run 复核见本节收口证据）**：原缺口「现有接缝无法稳定注入带状态变化的错误」由 `AudioDevice::setForceOpenFailureForTest()` 解决 —— 只在 `AudioDevice::open()` 包装层短路返回失败，播放链走生产里**真实存在**的设备失败分支（`MusicPlayer.cpp:326-330` → `onMusicPlayListError:707`），`MusicPlayer.cpp` 播放逻辑零改动。新增用例 `test_player_integration.cpp` 的 `audio device error reports error before state and does not skip track` 用一条 `AudioDeviceOpenFailed` 序列同时验证 C1（`onError` 早于 `onStateChanged(Stopped)`、发且仅发一次、错误码正确）与 C5（默认 autoSkip 开启也不跳到第二首、不触发第二次播放尝试）。
  - **可红可绿证据（变异验证）**：去掉 `ErrorAction::SkipTrack` 检查 → 6 条断言红（含 C5 的「索引不变」「只报一次 error」）；把 `onError` 挪到状态事件之后 → `errAt < stAt` 精确红；还原后 12/12 断言绿。
  - **稳定性证据（O1 闸门，逐轮耗时 s）**：分支 `59.05, 59.17, 58.87, 56.65, 57.26, 57.60, 58.00, 57.60, 57.43, 58.04` → **10 / 10 轮全绿 14/14**；master `58.81, 59.91, 59.69, 58.61, 57.77, 58.23, 57.24, 59.42, 59.61, 57.94` → **9 / 10 轮全绿**（第 9 轮 `sdk_interaction_tests` 一次既有低概率 flake，与本用例无关）。分支假红率不高于基线，注入开关只在控制线程读一次，未重现 O1 那种约 30% 假红放大。
  - 用例归属 **`sdk_unit_tests`**（`-tse` 排除集不含 `MusicPlayer Error Handling` suite），**不在** `sdk_interaction_tests`；票 #110 正文的目标名有误，已在其 comment 更正。
  - 不新增 `add_test` 分组、不改 14 个目标 / TIMEOUT / CI 配置 / 任何既有判据数值。**反悔**：若将来要撤掉注入点，须另开新票并同时处理这两条判据的归属，不得只删判据留下「契约无门禁」；该反悔条款同时适用于 `doc/observability-contract.md` §1 / §7.4 的界外例外。
  - **收口证据（本地全绿不算完成，AGENTS.md）**：PR [#111](https://github.com/wt159/SoundBridge/pull/111) 合并为 `8b364301a`；`pull_request` 阶段 Linux `sdk-coverage` `42487403007`（14m15s）与 Windows `sdk-windows` `42487403112`（4m34s）**均 `success`、attempt=1**；合并后 master 的 `push` run 另作同代码复核：Windows `42488656337` `success`（attempt=1）；Linux `42488656322` **attempt=1 `failure`** —— `sdk_interaction_tests` 的既有 `seek to middle moves position forward`（`test_player_integration.cpp:726`）偶发 `SIGSEGV`，14 条断言全过、6.27s 进程崩溃；`gh run rerun 42488656322 --failed` 后 **attempt=2 `success`**（`100% tests passed, 0 tests failed out of 14`，同目标 12.24s）。判偶发 flake 的依据：merge commit `8b364301a` 与 PR 分支头 `361fc8bf8` 的 tree 同为 `1caeeae0…`（`git diff` 为空），逐字节同代码在 PR run 与 rerun 两次全绿；失败用例属 `MusicPlayer Interactive Paths` suite，与本 effort 新增用例（归 `sdk_unit_tests`）零交集；`AudioDevice::open()` 包装层默认 false 时行为等价，无新增崩溃路径。**「失败目标不在改动文件」这一条本例不成立**（`test_player_integration.cpp` 在改动清单内），已以上述替代证据补齐。全程未改判据 / TIMEOUT / 坏输入基线。这是**已知低概率 flake 的观测记录，不是待办**；「反复出现」的可判定门槛与真触发时的最小重审范围见 `AGENTS.md` NOTES（2026-11-08 取证：全历史 50 个 `sdk-coverage` run 中同形态 SIGSEGV 仅此 1 次，单次偶发 + rerun 全绿维持观测；2026-11-09 本机再取证：10 轮 `ctest -j4` 与 100 次单用例定向压力均 0 复现，三条门槛仍未命中，详见 `AGENTS.md` NOTES），满足门槛才另开票重审。票 [#110](https://github.com/wt159/SoundBridge/issues/110) 已 CLOSED 并留完整 resolution。
- **2026-11-09「强制重审」破例与撤回（[#112](https://github.com/wt159/SoundBridge/issues/112) / [#113](https://github.com/wt159/SoundBridge/issues/113) / PR [#114](https://github.com/wt159/SoundBridge/pull/114)）**：用户明确打破 `AGENTS.md` 的「反复出现」门槛，允许不等第二次 SIGSEGV 即启动 seek 竞态重审。边界事前写死：无复现、无崩溃栈、CI 在 Linux / 本机在 Windows；交付是「消除静态可辨状态契约违反 + 判据 + 稳定性对照」，**不是修复 `42488656322` 的 SIGSEGV**。取证要点：① 上一轮 100 次单用例压力跑的是 `test_player_integration.cpp:726` 既有用例，seek 后先轮询到位再多等 800ms 才 `stop()`，seek 槽早已被消费，**根本不经过候选窗口**，0/100 对 H1 无证伪力；② 本轮改用「seek 后立刻 stop」临时 harness + 控制线程侧探针（零解码线程写），三组各 80 轮、`windowHits=160/240` 确定性命中，**0 崩溃 / 0 断言失败** → H1 作为根因在 Windows 侧证伪；③ `AudioStreamDecoder::stop()` join 后确实不清 `m_seekRequestMs`，而 `cancelRequested()` 把「槽内有值」当取消，构成**确定的状态契约违反**，但与崩溃的因果未证。实现为 `stop()` 清槽一行 + 两个默认生产路径零调用的测试专用方法（release/acquire、只在控制线程）+ 一条 `sdk_unit_tests` 确定性判据；判据自检 `1 case / 2 assertions / 515 skipped`、变异验证（去清槽精确红 → 字节一致还原 → 绿）、两轴 `code-review` 两条意见修复、PR 阶段 Linux `42544814467` 与 Windows `42544814456` 均 `success` attempt=1 —— 全部通过。**但稳定性闸门一票否决**：分支两组 `ctest -j4` 各 9/10（两次同形态 `test_player_integration.cpp:1408` `CHECK(afterMonotonic)`、0 SIGSEGV），真实 master 同机同 build 目录同样 `-j4` **10/10 全绿**；按 #112 决议 4 写死的「分支假红率高于基线即撤回全部 `sdk/` 改动」，**PR #114 已 CLOSED、三文件 +47 行全部不进 master**，不放宽判据 / TIMEOUT / 坏输入 55 例基线 / 14 个 `sdk_*` 目标 / CI 配置。统计上 20 轮对 10 轮且失败用例与改动零交集，不能证明因果，故结论是「按事先约定规则撤回」而非「已证实放大假红」。分支 `ca3543fef` 仅作取证留痕，不得合并 / cherry-pick；日后重做须**另开新票**，先解决基线假红放大或取得 Linux 侧复现 / ASan 证据，再重走全套闸门。反悔通道因整体撤回天然满足（钩子、生产一行、判据都不在 master），无「无门禁的改动」遗留。`AGENTS.md` 门槛条不删，只补破例留痕；H2（`AudioStreamDecoder.cpp:546` 的 `m_abortDecode.store(false)`，属 E 链 #59/#60/#65 已裁决时序）未改，理由与反悔条件见 `doc/streaming-playback-spec.md` §12.6；H3（`m_extractor` 裸指针悬空）/ H4（析构期重复 `_releaseAudio()`）未验，需 Linux core dump 或 ASan。
- **2026-11-09 基线假红 effort 放行（[#115](https://github.com/wt159/SoundBridge/issues/115) / [#116](https://github.com/wt159/SoundBridge/issues/116) / PR [#117](https://github.com/wt159/SoundBridge/pull/117)）**：目标是把 PR #114 撤回时暴露的 `sdk_interaction_tests` 既有低概率假红从根上修掉，让 `-j4` 同轮数对照有干净基线。决议按既有一次性批量授权采用 AI 推荐；唯一落地代码文件 `sdk/test/unit/test_player_integration.cpp`（`rewindAt` 按序列内容定位实际回退点），不改生产代码 / 不删断言 / 不改数值与 TIMEOUT / 不新增钩子。
  - **实证（阶段 1）**：临时诊断只写 stdout、失败时打印，全套 `-j4` 第 7 轮抓到 `beforeCount=24 / before=535 / v[24]=558 / v[25]=100 / v[26]=123` → H_A 成立（旧会话在 `first` 快照后追加 k=1，合法回退落到 `beforeCount+1` 被误判），H_B 排除（无二次回退 / 回退后递增，无 `resetFloor` 二次上报）。诊断零残留。
  - **变异验证（阶段 2）**：注入新会话内真回退 `after.push_back(50)` → `CHECK(afterMonotonic)` 精确红（rc=1）；`git checkout HEAD --` 还原后 diff 为空，单用例 6/6 绿、全套 `-j4` 14/14 绿 59.38s。证明按 `rewindAt` 切分**不是放宽判据**。
  - **稳定性闸门（阶段 3）**：同机 / 同 build 目录 / 同样 `-j4`，每轮全套 14 目标。分支 **10/10 全绿、0 假红**（60,59,58,60,59,56,58,59,60,58 s）；master `915c2bc40` **9/10**，第 5 轮 `sdk_interaction_tests` 13.73s 失败、`:1408 CHECK(afterMonotonic)`、111 断言 110 通过，与 #114 两次失败及阶段 1 复现完全同形态 → 分支 0/10 ≤ 基线 1/10，放行。10 对 10 样本小、不宣称统计显著，放行依据是确定性失败序列 + 红绿变异 + 同轮数 master 自然复现这组方向性证据。
  - **两轴 `code-review` / CI**：Standards 无硬性违规（1 处 Duplicated Code 判断项被「就地判据、不新增 helper」约束抑制）；Spec 无范围蔓延、代码与票定伪码逐字一致，一条非硬缺陷提示（`rewindAt` 取首个 `< before` 依赖 H_A 实证前提，方向为更严假红而非漏判）留痕不改码。PR 阶段 Linux `42603640630` / Windows `42603640466` 均 `completed/success` attempt=1，headSha `2097825`；merge commit `b482b900e`。
  - **边界**：本 effort 只解决基线假红；`42488656322` 的 SIGSEGV 根因仍未定位（H1 已在 Windows 侧证伪、H2 未改、H3/H4 未验）。不重做 #113、不合并 `ca3543fef`；门槛条不删不放宽。反悔须另开新票**同时**恢复判据与文档。
- **合并后 push run 的 flake 取证（2026-11-09，不改写放行结论）**：PR #117 合并 commit `b482b900e` 触发的 `sdk-coverage` push run `42607915236` attempt 1 为 `failure`（`86% tests passed, 2 tests failed out of 14`）：`sdk_unit_tests` / `test_player_integration.cpp:256` `CHECK(listener.error_count > 0)` 断言失败（19.90s，新形态），以及 `sdk_interaction_tests` / `:726 seek to middle moves position forward` **SIGSEGV**（14 断言全过、6.26s，与历史 `42488656322` 同形态，不同 `headSha` 的第 2 次）。`gh run rerun 42607915236 --failed` → attempt 2 `completed/success`；Windows push run `42607915147` attempt 1 即 `success`。
  - **判 flake 四证据**：① 同一代码 PR run `42603640630` 已绿，且 `git diff --stat 209782555 b482b900e` 为空（tree 逐字节相同）；② 「失败目标不在改动文件」不成立，改用替代取证（doctest suite 过滤器确认失败用例属 `MusicPlayer Error Handling` / `MusicPlayer Interactive Paths`，与改动用例 `PublicPlayer Interactive Paths` 零交集，改动仅局部变量与只读循环）；③ 同 workflow 成功 run 常态 `sdk_unit_tests 16.01s` / `sdk_interaction_tests 12.26s`，失败 run 6.26s 是 SIGSEGV 早退非超时；④ 一次 rerun 全绿，未放宽任何超时 / 基线 / CI 配置。
  - **门槛状态**：「反复出现」条件 ① 要求「≥2 次**且** rerun 不能稳定消解」，本次与首次都被 rerun 消解 → 三条门槛**仍未命中**，维持观测、不另开票、不改生产代码。SIGSEGV 根因仍未定位（CI=Linux coverage 构建 / 本机=Windows，不可外推）。本 effort 的交付与放行判定不变，但**如实保留**合并后 attempt 1 的 `failure`，不粉饰为「全程双绿」。
- **fog**（起图时的历史记录）：契约漂移的长期观测口径本 effort 未裁决，交后续 effort；若只记录不设门槛，须写明「不作为失败门禁」。**2026-11-08 状态**：该 fog 已由地图 [#94](https://github.com/wt159/SoundBridge/issues/94) 裁决完毕，见 `doc/observability-contract.md` §7；此行保留作当时留痕。
- **SIGSEGV 根因定位到 `WorkQueue`（2026-11-12，[#141](https://github.com/wt159/SoundBridge/issues/141) 取证 → [#142](https://github.com/wt159/SoundBridge/issues/142) 根因票）**：前面几轮反复写「SIGSEGV 根因仍未定位 / 无栈」，到此结束。整轮 `ctest -R sdk_ -j4` + core dump 拿到的栈落在 `WorkQueue::threadLoopFunc`（`sdk/cosmos/WorkQueue.hpp:168` 的 `m_taskQueue.pop()`），崩溃线程是 `MusicPlayer` 控制队列的工作线程而非解码线程：`_M_release(this=0x55)`、`task` 的 use count 为负 = 队列元素是被销毁过的 `shared_ptr`。core 实测 `m_running=true`、`m_taskMap.size()=1`、`m_taskQueue.c.size()=-1` → 队列 vector 的 `_M_finish` 已被减到 `_M_start` 之下，即**在空队列上做过 `top()`/`pop()`**；同 run 的 `sdk_unit_tests (Timeout)` 180s 挂死是同一条记账不一致的另一面。**这不推翻 §2.2 三态、§3.1 回调承诺、§4 幂等、§7 `durationMs==0` 任何条款**：状态面契约仍然成立，崩溃是控制队列自身的容器记账缺陷（`WorkQueue.hpp:160` 用 `m_taskMap.size()` 当 `m_taskQueue` 非空判据、`task->id` 用对象地址、`m_running` 未初始化且线程先起后置位、重复任务在堆内改 key）。归因排除：`git log 19a0307c3..HEAD -- sdk/cosmos/` 为空，且 4 次历史事件里前两次早于 P0/P1；与 #140 的守卫取值也无关。**取证方法论**：单跑交互套件 4 并发 × 25 轮 = 100 次 0 崩溃（需要整轮 `-j4` 的负载）；ASan 全量套件 15 轮全红但零 ASan 报告（时序断言被插桩拖坏，信噪比为负）→ 两条都别再走。修复需另开票授权，**本规格与判据不动**；门槛条与复现配方见 `AGENTS.md` NOTES，分支 `probe/sigsegv-attribution` 仅作取证留痕、不并入 master。
- **更正（2026-11-12 同日收口）**：上条「修复需另开票授权」已闭环——用户授权后 [#142](https://github.com/wt159/SoundBridge/issues/142) 当日完成修复并 ff 进 master（提交 `bc0fb24f4`）：`wait_for` 超时后复核 `task == m_taskQueue.top()`、`task->id` 改原子单调计数器、非空判据改用 `m_taskQueue.empty()`，并顺带修 `m_running` UB / 插入判定移进锁内 / repeat 先 pop 再改 key / `stop()` join 后清算 promise 四点；Linux core 复核 probe 16 轮零 core（修复前同配方第 2/4 轮即崩）、本机 40 轮 39/40 = 基线、变异 M1/M2 可红可绿。「本规格与判据不动」依然成立——判据数值 / `TIMEOUT` / §2.2 / §3.1 / §4 / §7 零改动。本节历史条目中「根因仍未定位」「三条门槛仍未命中」均为**时点快照**，现状以本条与 `AGENTS.md` NOTES 的 #142 落地条为准；`sdk/cosmos/WorkQueue.hpp` 从此的三条结构不变量（id 单调 / 队列自身为非空真源 / `stop()` 后队列必清空）见 `AGENTS.md` NOTES。
- **2026-11-24 三假设复核（地图 [#295](https://github.com/wt159/SoundBridge/issues/295) 收口）**：H1（`42488656322` 的 SIGSEGV）**闭合** —— 根因已由 [#142](https://github.com/wt159/SoundBridge/issues/142) 定位到 `WorkQueue` 容器记账并修复（`bc0fb24f4`）；本轮在修复后的 master 上重建「seek 后立刻 stop」临时 harness 复跑 240 轮 / 474 次窗口命中、0 崩溃（[#297](https://github.com/wt159/SoundBridge/issues/297)），ASan 下 `sdk_` 全组 15/15、0 条报错（[#298](https://github.com/wt159/SoundBridge/issues/298)，通道见 `docs/research/asan-core-channel.md`）。H3（`m_extractor` 裸指针悬空）/ H4（析构期重复 `_releaseAudio()`）**结构性消除** —— `PlaybackTask` 成员序 `owner`→`lease`→`ring`→`decoder` 保证 decoder 逆序析构时先 `stop()`→`join()`，extractor 由 `owner->processProperties.extractor` 强引用保活且全仓唯一生产构造点；H4 由「设备调用全在单条 `WorkQueue` + 析构先 `shutdown()` join」与 `close`/`stop`/`clearQueue` 的 `m_isOpen`/`m_isStart` 守卫双重封死（逐行证据见 [#299](https://github.com/wt159/SoundBridge/issues/299)）。锚点：H3 `the retired task keeps the removed entry alive`；H4 `destructing right after stop does not close the device twice`。H2 未改，仍归 E 链 #59/#60/#65（`doc/streaming-playback-spec.md` §12.6）。`m_seekRequestMs` 的契约违反（`stop()` 不清槽，而 `cancelRequested()` 把「槽内有值」当取消）**确认存在、尚未修复**，出口为图外执行票 [#304](https://github.com/wt159/SoundBridge/issues/304)；在 #304 合并前，本条不得被读成「已修」。**统一反悔条件**：成员序被改动、出现第二个 decoder 生产构造点、新增第二条线程调设备、`WorkQueue::shutdown()` 不再 join、或 CI 再现同形态 SIGSEGV —— 任一出现即按 #142 判据另开新图。
- **2026-11-24 更正（接上一条）**：`m_seekRequestMs` 的契约违反**已修复** —— `AudioStreamDecoder::stop()` 在 `join()` 之后、置 `IDLE` 之前清空 seek 槽（[#304](https://github.com/wt159/SoundBridge/issues/304)，PR [#307](https://github.com/wt159/SoundBridge/pull/307)，merge `3cc66a2a6`）；判据是 `AudioStreamDecoder seek slot contract` 用例（不启解码线程，写槽 → `stop()` → 槽回 `-1`；删掉清槽即精确红）。上一条末尾「在 #304 合并前，本条不得被读成『已修』」的限定自此失效，本条为生效记录。

## 时点注记（2026-12-13，收口后审计 [#533](https://github.com/wt159/SoundBridge/issues/533)）

1. **覆盖度矩阵 15 行 → 24 行 / 18 扩展名**：2026-11-08 时点确为 15 行 / 11 扩展名（`429a616a9`）；
   其后 #518 16 行 → #523 20 行 → #520 21 行 → #521 22 行 → #527 24 行。行数与扩展名真源见
   `doc/format-support.md` 的覆盖度基线注记。

本条只登记计数口径，**判据、契约条款与全部结论一字不动**；原行保留不改。逐处落点见 #533 resolution。

另：上一节里「更正（2026-11-12 同日收口）」曾有两条相邻重复，后一条是反引号未闭合的坏副本（`stop()` 写成
`stop`），已删除，保留前一条。两条正文除该处标记外逐字相同，删除不改变任何事实与结论。

## 时点注记（2026-12-19，地图 [#635](https://github.com/wt159/SoundBridge/issues/635) / 裁决 [#638](https://github.com/wt159/SoundBridge/issues/638) / 落地 [#640](https://github.com/wt159/SoundBridge/issues/640)）

接着上一节 #533 时点注记往下记（既有行与 #533 块均不动）：

1. **14 个 `sdk_*` 目标 → 15**：`:386,444,448,450,452,455,456` 的「14 个 `sdk_*` 目标 / 14/14 轮次」为 2026-11-08..24 时点记录，原文保留；现行 15 个 `sdk_*` 目标（第 15 个 `sdk_app_ui_tests` 注册在 `app/CMakeLists.txt:124-128`，其余见 `sdk/test/CMakeLists.txt:80-146,236-286`）。
2. **TIMEOUT 现值**：legacy 7 目标 60（`sdk/test/CMakeLists.txt:77-79`）、坏输入四段 60（`:248-251,262`）、`sdk_unit_tests` / `sdk_streaming_tests` / `sdk_interaction_tests` 180（`:245,274,286`）、`sdk_app_ui_tests` 120（`app/CMakeLists.txt:127`）。

## 公开 `Player` 门面契约判据 K1–K6（D-1）与状态去重口径时点注记（T-07，2026-12-28）

本注记只追加新节，不改本文件历史行（含 `:151` 括注原文一字不动）。T-07 在 `sdk/test/unit/test_player.cpp` 的既有 `TEST_SUITE("PublicPlayer")` 末尾新增 K1–K5 共 5 个快集用例（归 `sdk_unit_tests`），在 `sdk/test/unit/test_player_integration.cpp` 的既有 `TEST_SUITE("PublicPlayer Interactive Paths")` 末尾新增 K6 共 1 个用例（归 `sdk_interaction_tests`），全部只经 `soundbridge::Player` 公开方法与 `MockPlayerCallbacks` 公开成员进出，零生产改动、不加测试专用生产方法、不碰 `TestSdkSuite`、不改任何冻结断言。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| K1 配置与运行期 `autoSkipOnError` 门面一致 | `PublicPlayer`（目标 `sdk_unit_tests`） | autoSkipOnError config and runtime setter match facade | 4 | `M1b`：`Player::setAutoSkipOnError` 转发实参 `enabled` 改 `!enabled` |
| K2 音量上下界钳制与静音正交门面（引用 ADR 0013 软件音量增益） | `PublicPlayer`（目标 `sdk_unit_tests`） | volume and mute clamp and stay orthogonal on facade | 7 | `M2b`：`MusicPlayer::Impl::setVolume` 下界 `percent = 0` 改 `percent = 100` |
| K3 三曲 `next`/`previous` 环绕与 `SingleLoop` 下显式 `next` 导航 | `PublicPlayer`（目标 `sdk_unit_tests`） | next previous and SingleLoop navigation on three tracks | 17 | `M3a`：`Player::next` 转发 `m_impl->next()` 改 `m_impl->previous()` |
| K4 空列表 `clearPlaylist` 幂等零回调只发空表错误 | `PublicPlayer`（目标 `sdk_unit_tests`） | clearPlaylist on empty list is idempotent without callbacks | 8 | `M4`：`MusicPlayList::clearPlaylistSync` 空表判等 `m_musicListProperties.empty()` 改 `false` |
| K5 非空 Stopped 列表 `clearPlaylist` 恰发一次 PL 与 SC 且无 TC | `PublicPlayer`（目标 `sdk_unit_tests`） | clearPlaylist on non-empty stopped list publishes PL then SC once | 14 | `M5a`：`clearPlaylistSync` 尾部的 `publishPlaylist()` 改 `m_count.store(0)` |
| K6 Playing 中 `clearPlaylist` 先发 PL 再发 SC 且无 TC/position 混入 | `PublicPlayer Interactive Paths`（目标 `sdk_interaction_tests`） | Playing clearPlaylist emits PL then SC once without TC or position | 8 | `M6`：`MusicPlayer::Impl::_clearPlaylist` 对调为先 `_stopAfterPlaylistEmptied()` 再 `clearPlaylistSync()` |

**K2 补充引用**：K2 的音量软件增益与上下界钳制语义引用 ADR `docs/adr/0013-software-volume-gain.md`（此处仅引用，不往 ADR 文件贴判据表）。

**K5 `m_stateNotified` 口径注记（与 `:151` 括注的精确关系）**：`:151` 括注「原状态已是 Stopped 时不重发」约束的是**已对外发出的状态事件序列无相邻重复**（与 §3.1 一致），其去重依据是 `MusicPlayer` 的 `m_stateNotified` 与 `m_lastReportedState`（`updatePlayState` 以最近已上报状态去重）。新建 `Player` 实例的 `m_stateNotified` 初值为 `false`（初值 Stopped 从未对外上报过），且 Stopped 下 `stop()` 因无当前播放任务早退、不开声卡也无法预置「已上报 Stopped」状态；因此非空列表在未播放（Stopped）时调用 `clearPlaylist`，会先按 R1 发一次 `PL(0)`、再**首发一次** `SC(Stopped)` 完成 `_stopAfterPlaylistEmptied` 后的停播通知，随后空列表屏障 `play()` 发一次 `ER(PlayerNoCurrent)`，新事件后缀精确为 `{"playlist", "state", "error"}`（K4 初始空列表本就无曲目可清，后缀为 `{"error"}`）。这不是对 `:151` 的违反，而是 `:151` 所依赖的「已上报」前提在 fresh 实例上尚未成立。

**K3 与 K4/K6 防堆序说明**：`WorkQueue` 按微秒时间戳排序且不比较自增 id，背靠背任务同微秒可能重排；K3 分步等 `playlist_change_count` / `track_change_count` 门控增量到位后再发下一命令，K4 在 `clearPlaylist()` 与屏障 `play()` 之间插自旋微秒间隔 `tickGapUs()`（无 `sleep_for`）并以空列表错误事件作队列屏障，K5 先等 `state_change_count` 增量到位（此时清表与停播收尾已完成）再投屏障 `play()`，K6 对 `eventsBefore` 切片先过滤 Playing 期定时投递的 `"position"` 再精确比对 `{"playlist", "state"}`。

### 本票 K1–K6 对应的 12 个实测变异与完整红集（在 6 例 `-tc=` 独立单跑下；以 PR `res` 重放数据为准）

- `M1`（`sdk/player_impl.cpp`）：实测完整红集 `{K1}`
- `M1b`（`sdk/player_impl.cpp`）：实测完整红集 `{K1}`
- `M2a`（`sdk/player_impl.cpp`）：实测完整红集 `{K2}`
- `M2b`（`sdk/MusicPlayer.cpp`）：实测完整红集 `{K2}`
- `M2c`（`sdk/player_impl.cpp`）：实测完整红集 `{K2}`
- `M3a`（`sdk/player_impl.cpp`）：实测完整红集 `{K3}`
- `M3b`（`sdk/player_impl.cpp`）：实测完整红集 `{K3}`
- `M3c`（`sdk/player_impl.cpp`）：实测完整红集 `{K3}`
- `M4`（`sdk/MusicPlayList.cpp`）：实测完整红集 `{K4}`
- `M5a`（`sdk/MusicPlayList.cpp`）：实测完整红集 `{K5,K6}`
- `M5b`（`sdk/MusicPlayer.cpp`）：实测完整红集 `{K5,K6}`
- `M6`（`sdk/MusicPlayer.cpp`）：实测完整红集 `{K4,K5,K6}`

各变异精确 `old/new` 锚点如下（应用前均核 `count(old) == 1`，并在 `-std=gnu++11 -Wall -Wextra -Werror` 下零告警编译）：

`M1`（`sdk/player_impl.cpp`）：

```text
old:
        m_player->setAutoSkipOnError(config.autoSkipOnError);
new:
        m_player->setAutoSkipOnError(true);
```

`M1b`（`sdk/player_impl.cpp`）：

```text
old:
void Player::setAutoSkipOnError(bool enabled)
{
    m_impl->setAutoSkipOnError(enabled);
}
new:
void Player::setAutoSkipOnError(bool enabled)
{
    m_impl->setAutoSkipOnError(!enabled);
}
```

`M2a`（`sdk/player_impl.cpp`）：

```text
old:
void Player::setVolume(int percent)
{
    m_impl->setVolume(percent);
}
new:
void Player::setVolume(int percent)
{
    m_impl->setVolume(percent / 2);
}
```

`M2b`（`sdk/MusicPlayer.cpp`）：

```text
old:
    if (percent < 0) {
        percent = 0;
    }
new:
    if (percent < 0) {
        percent = 100;
    }
```

`M2c`（`sdk/player_impl.cpp`）：

```text
old:
void Player::setMuted(bool muted)
{
    m_impl->setMuted(muted);
}
new:
void Player::setMuted(bool muted)
{
    m_impl->setMuted(muted);
    m_impl->setVolume(0);
}
```

`M3a`（`sdk/player_impl.cpp`）：

```text
old:
void Player::next()
{
    m_impl->next();
}
new:
void Player::next()
{
    m_impl->previous();
}
```

`M3b`（`sdk/player_impl.cpp`）：

```text
old:
void Player::next()
{
    m_impl->next();
}
new:
void Player::next()
{
    if (playbackMode() == PlaybackMode::SingleLoop) {
        return;
    }
    m_impl->next();
}
```

`M3c`（`sdk/player_impl.cpp`）：

```text
old:
void Player::previous()
{
    m_impl->previous();
}
new:
void Player::previous()
{
    m_impl->next();
}
```

`M4`（`sdk/MusicPlayList.cpp`）：

```text
old:
    if (m_musicListProperties.empty()) {
        // 幂等：零回调、零查询值变化（契约 §4.1）。
        return false;
    }
new:
    if (false) {
        // 幂等：零回调、零查询值变化（契约 §4.1）。
        return false;
    }
```

`M5a`（`sdk/MusicPlayList.cpp`）：

```text
old:
    m_randomBag.clear();
    publishPlaylist();
    return true;
new:
    m_randomBag.clear();
    m_count.store(0);
    return true;
```

`M5b`（`sdk/MusicPlayer.cpp`）：

```text
old:
void MusicPlayer::Impl::clearPlaylist()
{
    LOG_INFO(LOG_TAG, "clearPlaylist");
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([this]() { _clearPlaylist(); });
}
new:
void MusicPlayer::Impl::clearPlaylist()
{
    LOG_INFO(LOG_TAG, "clearPlaylist");
    if (isShuttingDown()) {
        return;
    }
    m_workQueue.asyncRunTask([] {});
}
```

`M6`（`sdk/MusicPlayer.cpp`）：

```text
old:
void MusicPlayer::Impl::_clearPlaylist()
{
    if (!m_musicList->clearPlaylistSync()) {
        return; // 空列表上幂等：零回调、零查询值变化
    }
    _stopAfterPlaylistEmptied();
}
new:
void MusicPlayer::Impl::_clearPlaylist()
{
    _stopAfterPlaylistEmptied();
    (void)m_musicList->clearPlaylistSync();
}
```

## 公开 `Player` 重排/整序契约判据 RM1–RM9（D-1）时点注记（2026-01-01，[#711](https://github.com/wt159/SoundBridge/issues/711)）

本注记只追加新节，不改本文件历史行（含 §4.5 正文与 K1–K6 注记）。#711 在 `sdk/test/unit/test_player.cpp` 的既有 `TEST_SUITE("PublicPlayer")` 末尾新增 RM1–RM6、RM9 共 7 个快集用例（归 `sdk_unit_tests`），在 `sdk/test/unit/test_player_integration.cpp` 的既有 `TEST_SUITE("PublicPlayer Interactive Paths")` 末尾新增 RM7 共 1 个用例（归 `sdk_interaction_tests`），在 `sdk/test/unit/test_random_bag.cpp` 的既有 `TEST_SUITE("randomShuffleBag")` 末尾新增 RM8 共 1 个用例（归 `sdk_unit_tests`）；全部只经 `soundbridge::Player` 公开方法、`MockPlayerCallbacks` 公开成员与既有只读测试接缝 `randomBagForTest()` 进出。**零生产代码改动、不新增生产或测试专用接缝、零 `skipCase`（RM7 沿用 ENV-7 既有设备守卫）、不碰 `TestSdkSuite`、不改既有断言/`TIMEOUT`/ctest 目标（仍 15）**。

计数（2026-01-01 实测，[#713](https://github.com/wt159/SoundBridge/issues/713) 复核修正）：`PublicPlayer` 14 例 / 128 断言 → **21 例 / 264 断言**（128 + 新增 7 例之和 136；9 个新用例逐例断言之和 168）；`PublicPlayer Interactive Paths` 15 例 / 149 断言 → **16 例 / 172 断言**；`randomShuffleBag` 12 例 / 132 断言 → **13 例 / 141 断言**；`sdk_unit_tests` 快集 716 例 / 57127 断言 → **724 例 / 57271–57273 断言**（总断言数非定值：存量 `test_extractor.cpp:1597` 的轮询 `REQUIRE` 随到达 EOS 轮数波动；新增 8 个快集用例断言数恒定、合计 145）；9 个新用例逐例断言 `23/15/13/27/34/21/23/9/3`，实测 `skipped=0`。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| RM1 `moveTrack` 的 `to` 以「移除该条之后」的序列解释：`[A,B,C]` `moveTrack(0,2)` ⇒ `[B,C,A]`、`moveTrack(2,0)` ⇒ `[A,B,C]`，`trackRecords()` 顺序与 `index` 连续、成员 `id` 不变 | `PublicPlayer`（目标 `sdk_unit_tests`） | moveTrack semantics publish the post-removal target order | 23 | `M1`：`MusicPlayList::moveTrackSync` 的 `m_musicListProperties.insert(m_musicListProperties.begin() + dst, moved);` 改为 `begin() + src` |
| RM2 成功 `moveTrack` 恰发一次 `PL` 且先于一次 `TC(新下标)`、无 `onError`；移动当前曲目时 `TC` 携带新下标 | `PublicPlayer`（目标 `sdk_unit_tests`） | moveTrack moves current track and emits PL before one TC | 15 | `M2`：`MusicPlayer::Impl::_moveTrack` 把 `notifyCurrentIndexIfShifted(cur, indexBefore);` 移到 `m_musicList->moveTrackSync(from, to)` 之前（TC 不再发） |
| RM3 当前下标未变时不补发 `TC`（`moveTrack` 与 `setPlaylistOrder` 各一） | `PublicPlayer`（目标 `sdk_unit_tests`） | moveTrack keeps current index and emits no TC when index does not shift | 13 | `M3`：`MusicPlayer::Impl::notifyCurrentIndexIfShifted` 条件 `cur != nullptr && static_cast<int>(cur->index) != indexBefore` 改为 `cur != nullptr && static_cast<int>(cur->index) != indexBefore - 1`（下标未变也发 TC） |
| RM4 `moveTrack` 非法请求静默丢弃零回调（空表 / `from`/`to` 越界 / `from == to` / 单曲），列表与当前曲目不动 | `PublicPlayer`（目标 `sdk_unit_tests`） | moveTrack drops illegal requests with zero callbacks | 27 | `M4`：`MusicPlayList::moveTrackSync` 守卫去掉 `|| from == to`（单曲与同下标被接受发 `PL`） |
| RM5 `setPlaylistOrder` 合法排列整序生效、记录内容（`name`/`id`/`durationMs`/`directory`/`lyrics`）不变仅换位置；当前下标变则补一次 `TC(新下标)`（`PL` 在前） | `PublicPlayer`（目标 `sdk_unit_tests`） | setPlaylistOrder applies a permutation and remaps current index | 34 | `M5`：`MusicPlayList::setPlaylistOrderSync` 的 `m_musicListProperties.swap(reordered);` 改 `(void)reordered;`（顺序不变） |
| RM6 `setPlaylistOrder` 非排列静默丢弃零回调（空表 / 长度不符 / 重复 / 越界 / 负值），列表不动 | `PublicPlayer`（目标 `sdk_unit_tests`） | setPlaylistOrder drops non-permutations with zero callbacks | 21 | `M6`：`MusicPlayList::setPlaylistOrderSync` 重复检测条件去掉 `|| seen[static_cast<size_t>(value)]`（重复排列被接受发 `PL`） |
| RM7 Playing 中 `moveTrack` / `setPlaylistOrder` 不中断播放、不重开解码、位置不回零（`state` 保持 `Playing`、无 `SC`/`ER`、重排后位置继续增长） | `PublicPlayer Interactive Paths`（目标 `sdk_interaction_tests`） | Playing reorder keeps playback running and position moving | 23 | `M7a` / `M7b`：`MusicPlayer::Impl::_moveTrack` / `_setPlaylistOrder` 在 `notifyCurrentIndexIfShifted(...)` 前插入 `if (m_state == MusicPlayerState::PlayingState) { _stop(); }` |
| RM8 `Random` 洗牌袋成员不因 `setPlaylistOrder` 整序改变（袋快照保序不变） | `randomShuffleBag`（目标 `sdk_unit_tests`） | setPlaylistOrder keeps random bag members unchanged | 9 | `M8`：`MusicPlayList::setPlaylistOrderSync` 在 `publishPlaylist();` 前插入 `m_randomBag.clear();`（袋被清空） |
| RM9 显式 `setPlaybackMode(Sequential)` 在其它模式之后仍正确映射（补 `player_impl.cpp` `case PlaybackMode::Sequential` 未覆盖分支） | `PublicPlayer`（目标 `sdk_unit_tests`） | explicit Sequential mode maps back after other modes | 3 | `M9`：`sdk/player_impl.cpp` 的 `case PlaybackMode::Sequential` 转发目标 `Sequential` 改 `Loop` |

**防堆序说明**：`WorkQueue` 按微秒时间戳排序且不比较自增 id，背靠背任务同微秒可能重排；RM3 两条命令间、RM4 / RM6 的非法命令与合法屏障各条之间均插 `tickGapUs()`（自旋等微秒时钟变化，无 `sleep_for`），并等合法屏障的 `PL` 增量到达后才做「零回调 / 恰一次」断言；RM2 / RM5 / RM7 用 `waitFor` 等 `PL`+`TC` 双计数到位，RM1 / RM3 / RM4 / RM6 等 `PL` 计数到位。全套新增用例无固定盲睡。

### 本票 RM1–RM9 对应的 10 个实测变异与完整红集（在 9 例 `-tc=` 独立单跑下；以 PR `res` 重放数据为准）

- `M1`（`sdk/MusicPlayList.cpp`）：实测完整红集 `{RM1, RM2, RM4, RM7}`；主判据 RM1 首红 `CHECK( recordNames() == std::vector<std::string>({ "b.wav", "c.wav", "a.wav" }) )`（2 条断言红）。
- `M2`（`sdk/MusicPlayer.cpp`）：实测完整红集 `{RM2, RM7}`；主判据 RM2 首红 `REQUIRE( waitFor(...) )`（`PL`+`TC` 门控超时，1 条断言红）。
- `M3`（`sdk/MusicPlayer.cpp`）：实测完整红集 `{RM3, RM4, RM6}`；主判据 RM3 首红 `CHECK( sliceEvents(callback.eventSequence(), evBase) == {"playlist","playlist"} )` 与 `CHECK( callback.track_change_count.load() == tcBase )`（`3 == 1`，2 条断言红）。
- `M4`（`sdk/MusicPlayList.cpp`）：实测完整红集 `{RM4}`；主判据 RM4 首红 `CHECK( player.trackRecords()[1].name == "c.wav" )`（`b.wav == c.wav`）与 `CHECK( callback.playlist_change_count.load() == plBase + 1 )`（`3 == 2`，3 条断言红）。
- `M5`（`sdk/MusicPlayList.cpp`）：实测完整红集 `{RM5, RM7}`；主判据 RM5 首红 `REQUIRE( waitFor(...) )`（`PL`+`TC` 门控超时，1 条断言红）。
- `M6`（`sdk/MusicPlayList.cpp`）：实测完整红集 `{RM6}`；主判据 RM6 首红 `CHECK( callback.playlist_change_count.load() == plBase + 1 )`（`5 == 4`，5 条断言红）。
- `M7a`（`sdk/MusicPlayer.cpp`）：实测完整红集 `{RM7}`；主判据 RM7 首红 `CHECK( player.state() == soundbridge::PlayerState::Playing )`（`2 == 0`）与 `CHECK( callbacks.state_change_count.load() == stateBase )`（`2 == 1`，6 条断言红）。
- `M7b`（`sdk/MusicPlayer.cpp`）：实测完整红集 `{RM7}`；主判据 RM7 首红同 `M7a`（`2 == 0` / `2 == 1`，3 条断言红）。
- `M8`（`sdk/MusicPlayList.cpp`）：实测完整红集 `{RM8}`；主判据 RM8 首红 `CHECK( playlist->randomBagBuiltForTest() == true )`（`false == true`）与 `CHECK( playlist->randomBagForTest() == bagBefore )`（2 条断言红）。
- `M9`（`sdk/player_impl.cpp`）：实测完整红集 `{RM9}`；主判据 RM9 首红 `CHECK( player.playbackMode() == soundbridge::PlaybackMode::Sequential )`（`1 == 0`，1 条断言红）。

### 变异块（old → new）

`M1`（`sdk/MusicPlayList.cpp`）：

```text
old:
    m_musicListProperties.insert(m_musicListProperties.begin() + dst, moved);
new:
    m_musicListProperties.insert(m_musicListProperties.begin() + src, moved);
```

`M2`（`sdk/MusicPlayer.cpp`）：

```text
old:
    if (!m_musicList->moveTrackSync(from, to)) {
        return; // 丢弃：零回调
    }
    // R1/R2：PL 已由列表层先发；当前下标因此变化（含移动的正是当前曲目）才补 TC。
    // 不调 _play()、不清设备队列 ⇒ 播放不中断、不重开解码、位置不回零（契约 §4.5）。
    notifyCurrentIndexIfShifted(cur, indexBefore);
new:
    notifyCurrentIndexIfShifted(cur, indexBefore);
    if (!m_musicList->moveTrackSync(from, to)) {
        return; // 丢弃：零回调
    }
```

`M3`（`sdk/MusicPlayer.cpp`）：

```text
old:
    if (cur != nullptr && static_cast<int>(cur->index) != indexBefore) {
new:
    if (cur != nullptr && static_cast<int>(cur->index) != indexBefore - 1) {
```

`M4`（`sdk/MusicPlayList.cpp`）：

```text
old:
    if (count == 0 || from < 0 || to < 0 || static_cast<size_t>(from) >= count
        || static_cast<size_t>(to) >= count || from == to) {
new:
    if (count == 0 || from < 0 || to < 0 || static_cast<size_t>(from) >= count
        || static_cast<size_t>(to) >= count) {
```

`M5`（`sdk/MusicPlayList.cpp`）：

```text
old:
    m_musicListProperties.swap(reordered);
new:
    (void)reordered;
```

`M6`（`sdk/MusicPlayList.cpp`）：

```text
old:
        if (value < 0 || static_cast<size_t>(value) >= count || seen[static_cast<size_t>(value)]) {
new:
        if (value < 0 || static_cast<size_t>(value) >= count) {
```

`M7a`（`sdk/MusicPlayer.cpp`，`_moveTrack`）：

```text
old:
    // R1/R2：PL 已由列表层先发；当前下标因此变化（含移动的正是当前曲目）才补 TC。
    // 不调 _play()、不清设备队列 ⇒ 播放不中断、不重开解码、位置不回零（契约 §4.5）。
    notifyCurrentIndexIfShifted(cur, indexBefore);
new:
    // R1/R2：PL 已由列表层先发；当前下标因此变化（含移动的正是当前曲目）才补 TC。
    // 不调 _play()、不清设备队列 ⇒ 播放不中断、不重开解码、位置不回零（契约 §4.5）。
    if (m_state == MusicPlayerState::PlayingState) {
        _stop();
    }
    notifyCurrentIndexIfShifted(cur, indexBefore);
```

`M7b`（`sdk/MusicPlayer.cpp`，`_setPlaylistOrder`）：

```text
old:
    if (!m_musicList->setPlaylistOrderSync(order)) {
        return;
    }
    notifyCurrentIndexIfShifted(cur, indexBefore);
new:
    if (!m_musicList->setPlaylistOrderSync(order)) {
        return;
    }
    if (m_state == MusicPlayerState::PlayingState) {
        _stop();
    }
    notifyCurrentIndexIfShifted(cur, indexBefore);
```

`M8`（`sdk/MusicPlayList.cpp`）：

```text
old:
    for (size_t k = 0; k < count; ++k) {
        m_musicListProperties[k]->index = k;
    }
    publishPlaylist();
new:
    for (size_t k = 0; k < count; ++k) {
        m_musicListProperties[k]->index = k;
    }
    m_randomBag.clear();
    publishPlaylist();
```

`M9`（`sdk/player_impl.cpp`）：

```text
old:
        case PlaybackMode::Sequential:
            m_player->setPlaybackMode(sdk::MusicPlaybackMode::Sequential);
            break;
new:
        case PlaybackMode::Sequential:
            m_player->setPlaybackMode(sdk::MusicPlaybackMode::Loop);
            break;
```
