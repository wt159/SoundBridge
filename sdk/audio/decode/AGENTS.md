# AUDIO DECODE KNOWLEDGE BASE

## OVERVIEW
`sdk/audio/decode/` 负责把 extractor 暴露的 codec/spec/数据源变成可消费 PCM，有两条路径：**整段量测仪器**（`AudioDecodeProcess`，同步解成完整 AudioBuffer，测试专用）与**流式播放链**（`AudioStreamDecoder`，起线程边解边写 ring + 管理状态机）。两条路径共用**码流适配器**（`CodecAdapter`）这一解码接缝：`createCodecAdapter()` 按 codec 与供给形态分派 FLAC / Vorbis / PCM / FFmpeg 四种适配器。

## STRUCTURE
```text
sdk/audio/decode/
├── AudioDecode.*          # FFmpeg codec 封装 + parser/packet/frame 生命周期
├── AudioDecodeProcess.*   # 同步整段量测仪器：经 CodecAdapter 拉完再合并 AudioBuffer
├── AudioStreamDecoder.*   # 流式解码器公开壳（interface 不变），内部转交泵/输出阶段
├── PlaybackTaskPump.*     # 播放任务泵：状态机、seek/stop、供给节拍、EOS/重连与错误分类
├── PcmOutputStage.*       # PCM 输出阶段：重采样、planar 交错、写 ring、段位置与计量
├── CodecAdapter.*         # 码流适配器：四格式统一成 nextChunk 的 pull 接缝、适配器协议与 codec 能力策略表
├── FLACDecode.*           # FLAC 专用路径
└── VorbisDecode.*         # Vorbis 专用路径
```

## WHERE TO LOOK
| 任务 | 位置 | 备注 |
|------|------|------|
| FFmpeg codec 初始化失败 | `AudioDecode.cpp` | `avcodec_find_decoder` / `avcodec_open2` / parser fallback |
| codec 参数来自哪里 | `CodecAdapter.cpp` | `FfmpegCodecAdapter::createDecoder` 从 sourceSpec 与 extractor 读取 sampleRate/channels/blockAlign/extraData |
| 流式 seek / stop / EOS | `PlaybackTaskPump.cpp` | 状态迁移、`m_seekRequestMs`、`m_abortDecode`、EOS 诊断与 LIVE 重连 |
| 重采样 / 写入 ring / 段位置 | `PcmOutputStage.cpp` | 首帧规格覆盖、懒重采样器、seek 丢弃、位置与已解帧计量 |
| 四格式包/帧拉取差异 | `CodecAdapter.cpp` | FLAC/Vorbis/PCM/FFmpeg 各自的 `nextChunk` 与 seek/flush 语义 |
| codec 能力策略（适配器种类 / 格式信任 / 写入空间下限） | `CodecAdapter.h/.cpp` 的 `codecPolicyFor()` | 唯一策略表：`PlaybackTaskPump::start()` 存入 `m_policy`，`PcmOutputStage::beginTask()` 与 `createCodecAdapter()` 只消费结果 |
| 同步整段解码入口 | `AudioDecodeProcess.cpp` | 经 `createCodecAdapter()` 拉取到 EOS（需要时 flush），planar 交错 / interleaved 拼接并重算时长 |
| FLAC/Vorbis 特化路径 | `FLACDecode.*`, `VorbisDecode.*` | 由对应适配器持有；FLAC 支持包工厂与 DataSource，Vorbis 走 DataSource |
| 回归入口 | `../../test/unit/test_decode.cpp`, `../../test/TestSdkSuite.cpp` | doctest 覆盖最全，旧回归覆盖基础 decode |

## CONVENTIONS
- `AudioDecode` 是 FFmpeg 通用解码层；只有 FLAC/Vorbis 这类已有专用实现时，才走 `FLACDecode` / `VorbisDecode` 分支——分派都在 `createCodecAdapter()`，调用方不直接实例化这三种格式对象。
- `AudioDecodeProcess` 与 `AudioStreamDecoder` 共用同一组**码流适配器**；前者只负责“整段解完再合并 buffer”（不写 ring、不重采样、不 seek），后者负责“边解边写 ring + 管理状态机”，两者不要混用职责。
- 量测仪器的 FFmpeg 路径与播放链相同：逐包 `decodePacket()` + EOS 经适配器协议补一次冲刷，不再把包拼成整段交给 `decodePackets()` / parser。
- `AudioStreamDecoder` 的 seek 不是同步完成语义；调用 `seekToMs()` 后要通过状态轮询和 ring drain 观察是否回到 `DECODING`/`EOS`。
- codec 问题排查要先确认 extractor 给出的 `AudioCodecID`、`AudioSpec`、`extraData`、`blockAlign` 是否合理，再看 FFmpeg 报错。
- 新格式的格式时序（定位 / EOS 冲刷与读诊断 / 背压）进 `CodecAdapter` 的协议方法（`seek` / `canPull` / `endOfStream`，参数经 `CodecAdapterHost` 回调调用方的原子动作）；不要再在接口上增加布尔策略位。
- codec 能力事实（适配器种类、是否信任提取器声明的 PCM 格式、ring 写入空间下限）只在 `CodecAdapter.cpp` 的 `codecPolicyFor(AudioCodecID, packetCount)` 算一次并产出 `CodecPolicy`：`PlaybackTaskPump::start()` 存进 `m_policy` 并传给 `PcmOutputStage::beginTask()`，`createCodecAdapter()` 按 `policy.adapterKind` 分派。泵、输出阶段与量测仪器只查询 `CodecPolicy`，不要加 `if (codecId == ...)` 或新的策略分支。
- 内部枚举值不要与 `sdk::ErrorCode` 枚举名同名（如 `ResampleFailed` / `ResampleInitFailed`）；`audit_invariants.py` 的「有码但不承诺上报」白名单按词边界全仓扫描 `sdk/`，同名会被当成新增上报点（改用 `ResamplerFailed` / `ResamplerInitFailed`）。

## ANTI-PATTERNS
- 不要再给 `AudioStreamDecoder` 加同步的单步解码入口（曾经的 `decodeNext()`，见 #18）。它天生要对三类 codec 维护三套语义，而 FLAC/Vorbis 的实例化开销使“每轮新建 + 只解一帧”成为最自然的写法，实测每轮产出的 FNV 指纹完全相同却返回「有进度」——`while (ret != EOS)` 永不终止。需要同步拿 PCM 就用 `AudioDecodeProcess`。
- 不要在 `AudioDecodeProcess` 里恢复按 `codecId` 的 FLAC/Vorbis/FFmpeg 三段分支或直接构造 `FLACDecode` / `VorbisDecode` / `AudioDecode`；仪器与播放链必须停在同一个码流适配器接缝上。
- 旧整块视图（getMetaData() / getPacketizedMetaData()）与整块 runDecode() 已在 #66 contract 退场；生产链零调用，接口按票面仅保留测试专用。
- 不要忽略 `av_parser_init()` 失败后的 fallback 路径；当前实现允许 parser 不可用时直接 packet decode。
- **不要给 Opus 建 parser**（#527）：ffmpeg 4.4 的 `opus` parser 对**已经完整**的 Opus 包一包都不吐出——把整段 41 包 / 9338 B 一次性喂进 `av_parser_parse2`，它全部消耗但输出 0 包，解码端因此拿到 0 帧（现场只有一行 `Error parsing Opus packet header`，`mergeDecodeBuffer size: 0`）。`AudioDecode::Impl` 因此按 codec 跳过 `av_parser_init`：Opus 的包边界由解复用器给出，「parser 找边界」这个前提对它不成立。
- 不要把 `AudioDecodeProcess` 用在超大流媒体场景里假装它是流式解码器；它会累计 `m_decBufVec` 再 merge。
- 不要直接假设 `start()` 后很快到 `EOS`；现有测试都用 `waitForDecoderState()` / `waitForDecoderStateWithDrain()` 轮询。
- 不要把 `AUDIO_CODEC_ID_NONE` 当成错误；对 WAV/AIFF 之类无压缩数据，码流适配器直接交出 interleaved PCM 块（`PcmCodecAdapter`），仪器原样拼接。

## LOCAL CHECKS
```bash
cmake --build build --target TestSdkSuite
cmake --build build --target UnitTests
ctest --test-dir build -R sdk_decode_tests --output-on-failure
ctest --test-dir build -R sdk_unit_tests --output-on-failure
ctest --test-dir build -R sdk_player_tests --output-on-failure
```

## NOTES
- `test_decode.cpp` 既测构造与错误路径，也测真实媒体（AAC / FLAC / OGG / WAV）通过 `AudioDecodeProcess` 与 `AudioStreamDecoder` 的行为；改这里优先跑它。
- `AudioStreamDecoder` 依赖 `AudioRingBuffer` 容量与 drain 行为；如果测试卡在非 EOS，先看 ring 是否被及时读空。
- `AudioDecodeProcess` 与播放链同构：都经 `createCodecAdapter()` 分派 FLAC/Vorbis/PCM/FFmpeg 适配器；排查“某格式独坏”先看对应适配器与 extractor，而不是仪器内部的 codec 分支（已无）。
