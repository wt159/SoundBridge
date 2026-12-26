# SoundBridge

C++11 + Qt5 的本地音乐播放器。`sdk/` 负责解码、重采样、设备输出与元数据提取，`app/` 是桌面界面。
本文件只收录这个项目自己的行话；通用编程概念不进来。

## 时长

**时长**：
一段音频真正有多长，语义只有一个。它有两个具体来源：**标称时长**与**解码时长**，两者可以不同源，但不能不同义。

**标称时长**：
提取器上报的 `durationMs`，播放前就能拿到，UI 与 seek 依赖它。按可精确度分档取值（精确换算 > 时间轴推导 > 码率估算 > 容器时间戳），所以它的准确度随格式变化。
_Avoid_: 「容器时长」——那只是它最差的一档，不是它本身

**容器声明时长**：
容器或文件头里写着的时长字段。可能来自码率估算，也可能是脏数据（仓库里的 `music-mkv.mkv` 把采样数当毫秒写）。只在没有更好来源时才成为标称时长。
_Avoid_: 「真实时长」「实际时长」

**解码时长**：
把 PCM 全解出来后按采样率折算出的长度，是时长的权威测量，只给断言用。
_Avoid_: 「解码后时长」（容易被读成「解码这一步花的时间」）

## 格式与素材

**受支持格式**：
能解出与标称时长一致的 PCM，且被覆盖度断言锁定的格式。注册表里注册了、枚举里写了，都不等于受支持。
_Avoid_: 「已实现格式」「支持列表」

**覆盖度**：
解码出的 PCM 折算成的时长与标称时长的吻合程度。判据是双向的：短了是截断，长了是重复解码。
_Avoid_: 「解码成功率」「完成度」

## 解码链路

**包**：
解复用器给出的一个帧边界及其负载，是音频负载的唯一表示；整块视图只是按需拼合的产物。
_Avoid_: 「数据块」「buffer」

**提取器**：
按格式拆分的负载与元数据来源，负责给出 spec、标称时长和包边界。
_Avoid_: 「解析器」——parser 是 ffmpeg 里码流层的切帧器，和提取器不是一回事

**边解边播**：
一种数据供给契约：解码与消费并行推进，播放期间为当前曲目持有的音频数据量不随素材时长增长。它不是一种可切换的播放模式，也不表达音频来源是否来自网络。
_Avoid_: 「流式」「流式播放」「流式解码」「网络流」

## 内嵌歌词

**歌词收集口**：
提取器公共层为一次探测（构造提取器即 `init`）持有的那一份 `lyrics_tag::Collector`：各格式只把自己的容器适配（ID3 `USLT`、`ID3 ` chunk、VorbisComment、`©lyr`/avformat 字典、Matroska/OpusTags）读出的候选投进来，自己不另存歌词文本，也不各自写拒绝日志。
_Avoid_: 「歌词缓存」「歌词解析器」——缓存暗示可旧可新，解析是 `LyricsTag` 归一与容器读取的职责

**歌词收尾**：
探测结束时的唯一收口（`ExtractorHelper::finishLyrics()`）：把歌词收集口里的结果落成最终内嵌歌词原文，供基类默认 `getLyrics()` 只读返回；最终为空且曾拒绝时在这里按统一格式发至多一条 `LOGW`（`path=` / `reason=` / `bytes=`，不打印正文）。无标签 / 仅空白 / 成功静默。
_Avoid_: 「歌词解析」「歌词汇总」——前者是读取与归一，后者暗示合并多来源

## 提取器内部

四种走 FFmpeg demux 的格式（`.ape`、`.asf`/`.wma`、`.m4a`，以及共享 `MKVExtractor` 的其余扩展名）的读取面共用同一个深模块，各格式只留自己的钩子。

**avformat 包读取器**：
`AvformatPacketReader`：上述四种格式共用的解复用读取面。它独占 64 KB AVIO 缓冲与防溢出的自定义 read/seek、`avformat_open_input` + `interrupt_callback` + `find_stream_info`、音频流定长事实（`AvformatStreamInfo`）、关掉重开的 `seekTo`、`position`、容器声明时长、逐包拉取与包边界 `boundaryMicros` 记账。`APEPacketReader` / `ASFPacketReader` / `M4APacketReader` / `MKVPacketReader` 只是它的薄子类。
_Avoid_: 「解复用器」——那指 FFmpeg 自己的 demuxer 对象；也不同于**提取器**：读取器只交出包与流事实，时长归属与包序列接口仍归提取器

**读取器钩子**：
格式子类在**avformat 包读取器**上覆写的差异点，只有两类：从打开后的 demux 句柄收集内嵌歌词候选（APE 字典单键、ASF 键族按小写键排序、M4A 直读 `moov/udta/meta/ilst/©lyr` 并回退字典、MKV 的 Matroska / Ogg-Opus 容器门控），以及 M4A 的 ADTS 头还原（打开后按 extradata 判定，交付包时在 AAC 帧前补 7 字节头）。打开 / 关闭 / seek / 逐包读取不在子类里重写。
_Avoid_: 「策略」「插件」——它们只是受保护的虚函数覆盖点，不注册、不配置、不按格式枚举分派

**avformat 初始化探测**：
`AvformatInitProbe`：四种走 FFmpeg demux 的格式在 init 期共用的只读扫描：校验文件大小、打开该格式的**avformat 包读取器**、把流事实落成 `AudioSpec` / 码率 / 块对齐 / extradata、把内嵌歌词候选投进歌词收集口、逐包累加标称时长（包时间轴优先，容器声明只兜底）、关闭 demux、无包判错，结果收成自包含的 `AvformatInitResult`。格式差异只经可选钩子注入（APE 的 spec 补齐 / 块对齐 / 码率兜底、ASF 的时长偏差告警）；流事实→spec 的映射也与 HLS 共用。它不持有读取器，也不做歌词收尾（仍归提取器调 `finishLyrics`）。
_Avoid_: 「解复用初始化」——它不只是打开 demux，还包括只读扫描与时长归属；也不同于**avformat 包读取器**（读取器只交包与流事实）

**魔数规则表**：
`sdk/extractor/FormatMagic.{h,cpp}` 里扩展名与头部魔数的唯一对应表（`format_magic::`，一行一个规范扩展名 + 判定）。工厂的魔数回退（`sniffExtensionByMagic()`，按表序返回首个命中的规范扩展名）与各提取器的 `sniff()`（`matchesMagic()`，只回答本扩展名是否命中）都查这一张表，魔数字节、偏移与掩码不再在提取器里各写一份；AAC 的 ID3v2 前缀偏移也由 `format_magic::id3PrefixSize()` 提供。MP3 与 AAC 的帧同步判定按 layer 位互斥（MPEG 音频 layer 非 00，ADTS layer 固定 00）。
_Avoid_: 「魔数嗅探器」「扩展名映射表」——前者指提取器可自定义注册的 `sniff()` 钩子（如测试替身），后者容易与注册表（扩展名 → 提取器）混淆

## 解码器内部

`AudioStreamDecoder` 内部收成三个私有单元：播放任务泵、PCM 输出阶段，以及两者与 codec 之间的码流适配器接缝。它们都不是公开 interface。

**码流适配器**：
播放任务泵或解码量测仪器与某一种 codec 之间的窄 pull 式接口（`CodecAdapter` 接缝）：`open` / `nextChunk` / `releaseChunk` / `seek` / `canPull` / `endOfStream` / `onReconnected`，产出只有源格式 PCM 块或 `Continue` / `HoleSkipped` / `EndOfStream` / `Error`。FLAC、Vorbis、PCM、FFmpeg 四种 codec 各自实现；适配器自己持有格式对象，从调用方给的拉取里取数，格式时序经**适配器协议**驱动调用方的原子动作。
_Avoid_: 「解码器」（那指 FFmpeg/SDL 的 codec 对象）、「解码回调」——旧的 `AudioDecodeCallback` 风格正是被替换的对象

**适配器协议**：
码流适配器在 `seek` / `canPull` / `endOfStream` 三个协议方法里自己完成的格式时序：定位时是否在 LIVE 直通短路、输出阶段是否重放、取消位何时清、状态何时切、越界是否交 EOS 汇总；EOS 是否先冲刷、是否走读诊断旁路；拉取前是否有 ring 背压门。调用方只通过 `CodecAdapterHost` 提供原子动作与事实查询，按统一循环驱动适配器，不再读取布尔策略位。
_Avoid_: 「策略位」「格式开关」——把格式差异摊成泵里的 `if` 分叉，正是被协议方法替换的对象

**源格式 PCM 块**：
码流适配器一次拉取交出的单元：planar 帧（FLAC / Vorbis / FFmpeg）或 interleaved 字节（PCM），保持解码产物的原始布局与采样率，尚未重采样，也没有 ring 口径。它不是压缩的「包」，也不是写入 ring 的块。
_Avoid_: 「PCM 帧」「输出块」

**播放任务泵**：
`AudioStreamDecoder` 内唯一推动**播放任务状态**迁移的单元：持有 seek 槽与定位窗口、stop/cancel、码流适配器生命周期与重连预算；按 ring 空间决定的供给节拍向适配器拉取下一块，并通过 `CodecAdapterHost` 为**适配器协议**提供原子动作与事实查询；包记账与 EOS 汇总、错误分类也在它这里收口。它不写 ring，不开口径，不做格式判断。
_Avoid_: 「解码循环」「播放控制器」——四条 decode 循环收拢成它之后不再有「每个格式一套循环」

**PCM 输出阶段**：
`AudioStreamDecoder` 内把**源格式 PCM 块**变成写入 ring 的 PCM 的唯一阶段：源/设备格式对与首帧覆盖、重采样器生命周期与缓冲、planar→interleaved 与 24-bit 口径、seek 丢弃、写 ring、段位置时钟（`segmentBaseBytes` + `ring->readPos()`）与已解帧计量。它不决定何时拉下一块（供给节拍归泵），也不读写播放任务状态。
_Avoid_: 「输出设备层」「resample 阶段」——它不止重采样，还包括格式对齐、写入与位置口径

**解码量测仪器**：
`AudioDecodeProcess`，测试专用的同步整段解码入口：构造即解完，交出合并后的 interleaved PCM、最后一帧覆盖后的解码 spec 与拉包计数。它不自己按 codec 分支，而是和播放任务泵一样经 `createCodecAdapter()` 选**码流适配器**，逐块拉**源格式 PCM 块**直到 EOS（需要冲刷的适配器在 EOS 协议里补一次冲刷），再把 planar 帧交错累积、把 interleaved 块原样拼接。它不写 ring、不重采样、不处理 seek/停止/取消，也不走旧的整块 metadata 回退路径。
_Avoid_: 「离线解码器」「整段播放器」——它只服务覆盖度、包供给与媒体冒烟的量测，生产播放链不经过它

## 播放状态

**播放状态**：
播放器对外呈现的三种状态之一：正在播放、已暂停、已停止。它只回答「此刻是否在消费音频」，不回答解码进度、错误原因或音频来源。
_Avoid_: 「播放任务状态」「播放模式」「流式状态」

**播放任务状态**：
一次播放任务内部的进度状态（空闲 / 解码中 / 定位中 / 已到末尾 / 出错），只供 SDK 内部判断静默窗口、取消时机与 EOS 汇总，不对外呈现。
_Avoid_: 「播放状态」「解码状态」

**切歌会话（SwitchSession）**：
`sdk/SwitchSession.h` / `SwitchSession.cpp` 的 `SwitchSession`：一次切歌事务状态的唯一持有者，收编 `m_generation`、4 相 `m_phase`（`Idle / Opening / Pending / Settling`）、`m_everPending`、`m_origin`、`m_candidateUids` + 游标 `m_cursor`、`m_randomBag`（布尔：本请求是否走洗牌袋，注意与列表层的洗牌袋对象同名区分）/ `m_randomAllowReshuffle`、`m_playOverride`、`m_failureTerminal`、`m_opSeq` / `m_activeOpId`，以及唯一原子 `m_pendingFlag`（只在私有 `transitionTo` 内与 `m_phase` 成对改写，`isPending()` 读它，`MusicPlayList::switchPending()` 直接读 `isPending()`）。它是纯内存状态机：`step(Event) → Decision`（8 种 `Event` / 7 种 `Decision`，全为枚举、标量、`std::vector<uint64_t>` 与值结构字段），不碰 `MusicProperties`、租约、解码器、设备或回调；洗牌袋本体与取牌（`m_randomBag.pickNext`）、建任务、错误上报、`publishSelection` 都在外层泵 `MusicPlayList::runSwitchPump` 执行。提交与失败终态真值表由静态函数 `decideCommit` / `decideTerminal` 给出，播放器侧唯一执行器是 `MusicPlayer::Impl::applySwitchOutcome`（在控制队列读本地事实 `playingNow` / `deviceOpen` 后执行）。重入安全模型 = 状态先落定再返回决策 + `opId` 守卫 5 种回喂事件 + `PublishSelection` / `EmitSettlement` 自携带快照、执行完外部回调后不回喂。
_Avoid_: 「切歌门闩布尔」「pending 镜像」——旧 `m_switching` 与 `m_switchPending` 原子镜像均已删除；`switchPending()` 不是第二份镜像，EOS 前进投递去重由队列内普通 `bool m_autoAdvancePosted` 加 `switchPending()` 承担

**当前播放会话**：
`MusicPlayer.cpp` 内 Impl 私有的 `CurrentPlayback`：唯一持有当前曲目（加锁）并回答三个问题——当前曲目是谁、这个播放任务是否属于它、某 uid 是否仍是当前曲目；另配编辑命令后的当前下标补发收尾（`notifyCurrentIndexIfShifted`）。发布点写当前曲目（列表回调 `putMusicPlayListCurBuf` 内 `publish`）、清空列表清它；任务归属只比 uid（index 会被压缩重排就地改掉）。切歌动作不挂在它名下：切歌由 `MusicPlayer::Impl::performSegmentSwitch` 调列表层富结果入口 `nextCall` / `previousCall` / `setCurrentIndexCall` 等进入 `SwitchSession` 会话，提交 / 终态统一交 `applySwitchOutcome` 执行。各调用点不再各自加锁拷贝或手写 uid 比较。
_Avoid_: 「当前曲目字段」「播放指针」——前者暗示裸成员而非唯一读口，后者容易与播放位置混淆

**位置会话**：
`sdk/PositionSession.h` 的 `PositionSession`：位置上报不变量（归属 uid、单调基准、会话代际）的唯一持有者，纯状态、不依赖 `MusicPlayer`。接口只有三件事——`begin()` 开新会话（递增代际、归零基准；换曲 / seek / 从停机重播）、`epoch()` 取当前代际、`commit()` 提交一次位置（代际不符的迟到样本、归属不符或同会话内回退的乱序样本返回 false、不上报）。消费拍只采样位置并交给它，不自己写校验；`m_positionSession` 取代三个原子成员与 `bumpPositionSession`。
_Avoid_: 「位置缓存」「进度锁」——前者暗示可旧可新，后者暗示互斥而非原子状态

## 错误恢复

**自动跳过恢复**：
一条错误已上报（`onError` 已发出）、设备已按该错误入口清理之后，决定「是否自动跳到下一条可播曲目」并推进它的共用流程（`MusicPlayer::Impl::recoverFromError`）：不可跳时直接 `updatePlayState` 落终态（解码错误 `PausedState`、播放列表错误 `StoppedState`）；可跳时（仅播放列表入口递增跳过失败预算 `m_skipFailures`）把**恢复终态**编码为 `SwitchFailureTerminal`（解码 `Paused`、播放列表 / 设备 `Stopped`）捕获进异步 lambda，投递到控制队列先校验 `guardUid` 仍是当前曲目，再调 `m_musicList->skipCall(failureTerminal)`（`skipToNextPlayable()` 是传 `Paused` 的薄包装）。`failureTerminal` 经 `SwitchRequest.failureTerminal` 交给 `SwitchSession` 会话持有，同步失败与 pending 失败共用：非 pending 当场交 `applySwitchOutcome` 调 `decideCommit`（成功 `autoPlay=true` 则 `_play()`）或 `decideTerminal`（失败落 `RestorePaused` / `RestoreStopped`），pending 则由 `onPendingSwitchSettled` 回调同一执行器收口。错误日志、`markTrackFailed` 与设备清理都在各自的错误入口，不属于恢复流程；跳过失败预算按入口类型在恢复流程内处理（旧解码入口切歌门闩已删）。
_Avoid_: 「重试」「错误处理」——同一曲不会重试，错误码、文案与日志格式也不归它描述

**恢复终态**：
自动跳过失败（不可跳、无落点或重开失败）时播放器落到的对外状态，只有两种：解码错误落**已暂停**（停在坏处、保留位置），播放列表错误落**已停止**。取值是既有 `MusicPlayerState` 值（`PausedState` / `StoppedState`）；随切歌会话携带的编码是 `SwitchFailureTerminal {NotApplicable, Paused, Stopped}`（`NotApplicable` 在 AutoSkip 下按 `Paused` 处理），经 `SwitchRequest.failureTerminal` 存进 `SwitchSession::m_failureTerminal`（旧 `m_pendingSkipTerminal` 寄存位已删），终态时由 `SwitchSession::decideTerminal` 输出 `RestorePaused` / `RestoreStopped`，再由 `applySwitchOutcome` 调 `updatePlayState` 落地；若用户在 pending 期已 `pause()`（`playOverride == Pause`）则豁免落 `Keep`、严格零状态写入。
_Avoid_: 「错误状态」——`MusicPlayerState` 没有错误态，错误只由 `onError` 上报

## 曲目列表快照

**发布点**：
SDK 串行线程同步发出列表事件（`onPlaylistChanged` / `onTrackChanged`）的那一刻；此时列表结构稳定、探测期字段已是终值。快照只在这里整批替换，两次发布之间查询始终只读同一份，不轮询、不回读条目。
_Avoid_: 「刷新时机」「同步点」——前者暗示定时拉取，后者是线程同步原语

**曲目列表快照**：
发布点一次性整批写入的唯一有序条目结构（每条含 index / name / id / durationMs / directory / lyrics）。`trackDuration` / `trackDirectory` / `trackLyrics`、`currentTrackName` 与 `onPlaylistChanged` 的 `TrackInfo` 列表都从这一份派生；它不按查询重建，也不是按字段拆开的四张 index 映射表。
_Avoid_: 「列表缓存」「索引表」——缓存暗示可旧可新，索引表暗示多张表拼装

**曲目记录**：
发布点快照里一条曲目的只读全字段拷贝（`soundbridge::TrackRecord`：index / name / id / durationMs / directory / lyrics）。`Player::trackRecord(index)` 与 `Player::trackRecords()` 从同一份快照一次取齐；旧的 `trackDuration` / `trackDirectory` / `trackLyrics` / `currentTrackName` 保留为同一条快照上的薄委托。app 的列表帧只读一次 `trackRecords()` 组装视图，不逐首回查单字段。
_Avoid_: 「TrackInfo」——回调载荷只含 index / name / id，不是全记录；「列表副本」——它是发布点快照的拷贝，不是第二真相源

## IO 执行器

两类后台 IO 线程（切歌重开 `SwitchOpenExecutor`、目录扫描 `ScanExecutor`）共用起停与退场外壳，队列与作业语义仍各自持有（ADR 0021 决策 4：不复用同一实例）。

**执行器外壳**：
`sdk/` 内两类 IO 执行器共用的线程生命周期（`ExecutorShell`）：启动一条专用线程、停止时持锁丢弃尚未执行的作业、唤醒线程并至多等 `graceMs`（200 ms），超时即 `detach`（ADR 0020 决策 5 / ADR 0021 决策 7）。它不定义队列形态、提交方式与有界等待；`SwitchOpenExecutor` 的有界等待队列与 `ScanExecutor` 的深度 1 替换槽都不在外壳里。
_Avoid_: 「线程池」「通用执行器」——前者不是池（各一条专用线程、不复用），后者暗示可替换队列语义

## 坏输入

四类坏法 + 一条结论。完整规格在 `doc/bad-input-spec.md`。

**截断**：
文件在尾部被截短，声明的长度大于实际可读字节数。处置是「能解出多少就播多少」，拒绝只是兜底。
_Avoid_: 「文件不完整」——那是给用户看的提示文案，不是现象的名字

**坏帧**：
流内某个帧坏了，但它**之后还有完好的数据**。处置是跳过这段继续播，最后汇总一条 `DataCorrupted`。
判别原则只有一句：坏帧之后还有数据，截断之后没有。
_Avoid_: 「损坏」「坏文件」——把四类坏法混成一个词，处置就没法分

**头坏**：
头部或必需结构**自身不自洽**：读不出结构、读出的值违反格式硬不变量（`sampleRate` / `numChannel` 必须 > 0）、
或解析不终止。不需要看音频数据就能判死，处置是拒绝。
_Avoid_: 「格式不支持」——那是扩展名与魔数都认不出的情况（`ExtractorUnsupported`）

**容器声明撒谎**：
头部**自洽**，但字段值与实际数据不符（时长写大、采样率写错）。必须解码才能发现，
而且只有「有独立时长字段」的格式才判得出。判据是差分不是阈值：改掉那个字段，标称时长与解出时长必须逐位不变。
_Avoid_: 「元数据错误」——这里的 meta 指容器字段，与音频标签无关，本项目根本没有标签 API

**不可检测**：
该格式的数据里没有第二个独立来源可供比对，这类坏法在字节层面不可判。
它是结论不是待办：写进规格、锁在反向用例里，不许用时长旁证伪造检测。
_Avoid_: 「暂不支持检测」——听起来像排期，实际是数据格式的极限
## 观测与判定

**观测仪表**：
测试进程内由 `StreamingBudget` 套件经 `MESSAGE(...)` 输出的字段，如分配记账峰值、稳态静音填充次数、start→首帧耗时、init 扫描耗时。只描述一次测试运行内部的量，不参与判定。
_Avoid_: 「指标」「判据」——前者指生产链的量，后者是可红可绿的断言

**独立指标**：
生产链日志记录的一次性耗时或状态量（如打开耗时、切歌耗时），以及口径已定义但**取数点按裁决不落地**的量（如端到端 drift，见 `doc/observability-contract.md` §4.4 / §8.3）。与观测仪表分属两条取数路径，禁止跨源相减或比较。
_Avoid_: 「观测仪表」「判据」「尚未落地」——后者听起来像排期，实际是已裁决不落地（#105）且永久不设数值阈值（#104）

**契约漂移**：
公开 API 的签名、取值集合或事件序列相对其规格的可观察偏离，跨版本或跨运行。不指内部状态写入时机、缓冲水位等实现细节，也不指单次偶发测试失败。
_Avoid_: 「回归缺陷」「文档措辞差异」

**播放时钟与源时钟**：
源时钟是当前已交付 PCM 对应的源时间轴位置；播放时钟是消费端累计 PCM 换算的播放进度。两者都不等于墙钟，也不等于「已听到的声音」——取的是已消费。恒定差额是偏置，只有随播放推进的变化量才叫 drift。
_Avoid_: 「墙钟」「端到端延迟」

完整口径见 `doc/observability-contract.md`。

## 网络音频源

**网络音频源**：
以 URL 标识、经网络协议读取的音频数据源，是数据源的一种；它不改变「边解边播」的数据供给契约，也不改变「播放状态」。
_Avoid_: 网络流、流式播放、在线流

**静态点播源**：
长度已知且支持 `Range/206` 的网络音频源，可复用按绝对字节偏移随机读的既有契约。
_Avoid_: 在线文件、HTTP 文件

**清单类源**：
以播放清单（HLS playlist / DASH MPD）描述分片集合的网络音频源；它的单体 URL 不是音频负载。
_Avoid_: 播放列表（专指曲目列表）、m3u8 文件

**无限流源**：
长度未知、不承诺可 seek、没有自然终点的网络音频源。
_Avoid_: 直播文件、无限文件

## 播放链路

**首播门槛**：
冷启动播放时，设备开始输出之前要求 ring 里已攒够的一段音频；它是起播前的准入条件，不是判据阈值。
_Avoid_: 预缓冲时长、起播延迟

**欠流**：
播放状态下，消费端在应当有数据的窗口里没有从 ring 取到任何 PCM 的那一拍；它不等于静音填充，也不覆盖 seek / 切歌 / 启停窗口。
_Avoid_: 卡顿、爆音、缓冲不足

## 界面与控件

**收藏**：
用户对**某一条曲目**的标注，键是曲目的稳定身份（`TrackInfo::id`），不是序号也不是显示名。它是本地偏好，不是播放器事实：不进 `PlayerViewState`，不随播放状态变化，也不由 SDK 回调驱动。
_Avoid_: 喜欢、星标、书签

**列表投影**：
`app/playlistview.{h,cpp}` 的 `PlaylistView`：曲目列表从 SDK 快照到可见行的纯投影，不依赖 QWidget/QObject。它持有上次渲染的全量快照（名称 / 时长 / 目录）、过滤后的可见行 ↔ 全局下标两张映射表、当前曲目下标、两类一次性编辑锚点（主列表删除落点按可见行与条数守卫，面板落点按全局下标）与排序态；主列表与面板都从它取 `PlaylistRow` 行数据，界面只负责绘制。过滤、删除落点、排序复位可直接对模型断言。
_Avoid_: 「列表视图」「视图模型」——它不是控件、不发信号、不承担命令下发

**歌词加载会话**：
`app/lyricssession.{h,cpp}` 的 `LyricsSession`：同目录 `.lrc` 优先、内嵌文本歌词兜底、不合并的唯一加载逻辑。它持有已加载身份键与内嵌原文，只有两者任一变化才重载（位置帧不触碰）；经可注入的文件读取 seam 读 `.lrc`，在会话里剥 UTF-8 BOM 并定优先级与重载判定，输出 `Empty` / `NoLyrics` / `Lines` 三态结果（带定位路径、生效来源路径与读取失败标记）。窗口只把结果交给 `LyricsView` 并记日志。
_Avoid_: 「歌词缓存」——缓存暗示可旧可新；「歌词解析器」——解析仍是 `parseLrc()` 的职责

**视图状态派生**：
`app/viewstate.{h,cpp}` 的 `deriveViewState(PlayerViewState&)`：`title` / `formattedDuration` / `formattedPosition` 三个派生字段的唯一算式（标题取 `playlist[currentTrackIndex]`、越界落「—」，两个时间串走 `listrow::formatTime`）。生产 `PlayerController::publishViewState()` 与测试注入 `inject()` 都调用它，测试只操纵下标 / 时长 / 位置等原始事实，不再手填派生串。
_Avoid_: 「格式化副本」「标题缓存」——它们只是同一函数按当前原始事实算出的结果

**音量（软件增益）**：
对已格式化 PCM 逐样本施加的缩放系数，取值 0–100，100 等于原样输出。它不是设备音量、不是系统音量，也不是「响度」——它只改数字，不改任何硬件状态。
_Avoid_: 设备音量、系统音量、响度

**静音**：
一个与音量取值正交的布尔状态：静音期间输出全零，但音量值原样保留，取消静音后回到该值。它不等于「音量设为 0」。
_Avoid_: 音量为零、关掉声音

**播放列表面板**：
从 `btn_menu` 弹出的**只读**曲目列表视图，是主列表的第二个视图：同一份曲目数据、同一点击语义，不支持增删或重排。名字里的「播放列表」指曲目集合，与「清单类源」的 `_Avoid_` 项是两回事——后者说的是 HLS/DASH 那种描述分片集合的文件。
_Avoid_: 播放列表（不带「面板」时专指曲目集合）、播放队列、歌单

**浮层**：
锚定在触发按钮旁、点外部或按 Esc 即消失的临时容器，本仓库统一用 `Qt::Popup` 自绘，不产生独立的窗口装饰与任务栏条目。它不是对话框，也不是菜单。
_Avoid_: 弹窗、对话框、菜单

**浮层定位**：
`app/popuppanel.{h,cpp}` 的纯算式 `placeNearAnchor(anchorRect, area, size, gap)`（高度适配同见 `fitPopupHeight`）：输入锚点全局矩形、屏幕可用区域、浮层尺寸与间隙，输出左上角与是否翻转到下方；不碰 `QWidget` / `QScreen`。`PopupPanel::popup()` 只解析一次屏幕与锚点，按它算尺寸与位置。
_Avoid_: 「弹窗位置」「坐标缓存」——它是一次性纯计算，不是状态

**初始焦点钩子**：
`PopupPanel::initialFocusWidget()`：子类只回答打开后哪个控件拿焦点（音量给滑杆、面板给列表、添加菜单给首项、URL 浮层给输入框），底座在 `show()` 之后统一设置；缺省返回空即浮层自身。子类不再重写 `popup()`，也不在 `showEvent` 里写焦点。
_Avoid_: 「自动聚焦」——焦点只由底座写一次，不是控件各自抢

**subtitle 状态**：
`app/subtitlestate.{h,cpp}` 的纯状态 `SubtitleState`：把切歌等待守卫（150 ms 迟滞的等待 / 已上屏两态）、常驻提示与状态 / 错误文案收成一份状态机；输入事件（开始切歌 / 超窗 / 切换落地 / 渲染帧 / 错误 / 常驻提示 / 清除），输出此刻唯一应显示的文案，优先级 `SWITCHING` > 常驻提示 > 状态 / 错误文案。150 ms 计时器留在窗口，模型无时钟，超窗作为事件喂入。
_Avoid_: 状态栏、字幕——界面只有 `mNowPlayingSubtitle` 这一行文案，本模型不持有控件也不计时

**占位控件**：
已出现在界面上、但功能尚未实现的控件。判定是三条同时成立：`enabled == false`、`toolTip == "Not implemented"`、不可 `checkable`。转正时先改规格的锚点表与登记表，再改代码。
_Avoid_: 禁用按钮、空壳按钮、假按钮
