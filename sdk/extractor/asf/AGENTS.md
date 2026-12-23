# ASF EXTRACTOR KNOWLEDGE BASE

## OVERVIEW
`sdk/extractor/asf/` 不只是 `.asf` 解析器；它同时承接 `.wma` 的共享实现（同一容器、另一个扩展名），并在 FFmpeg demux 失败时回退到自定义 ASF object/data packet 解析。

**`.amr` 不在本目录的职责范围内**（2026-12-13 审计 [#529](https://github.com/wt159/SoundBridge/issues/529) 更正）：`grep -n -i amr` 在本目录的 `.cpp` / `.hpp` 里**零命中**——本目录从未有过 AMR 分支，历史上「`.amr` 归 ASF」只是注册表里的一句映射（对真实 AMR-NB/WB 只会静默解错）。`#527` 起 `.amr` 注册到 `MKVExtractor`，验收证据见 `doc/format-support.md` 的 `.amr` 行。

## WHERE TO LOOK
| 任务 | 位置 | 备注 |
|------|------|------|
| 扩展名入口 | `../ExtractorFactory.cpp` | `.asf` 走 sniff 注册，`.wma` 直接映射到 `ASFExtractor`；`.amr` 自 `#527` 起映射 `MKVExtractor`，**不经过本目录** |
| 优先路径 | `ASFExtractor::initWithFFmpegDemux()` | 自定义 `AVIOContext` + `avformat_open_input/find_stream_info` |
| 回退路径 | `ASFExtractor::init()` | demux 失败后扫描 GUID/object header |
| 头对象解析 | `parseHeaderObject()` | 提取 audio stream、`WAVEFormatEx`、`m_audioStreamNumber` |
| 数据包解析 | `parseDataObject()`, `parsePayloadData()` | 手写回退只做 spec 与快速终止判定，不产出常驻 payload（播放期包边界由 `ASFPacketReader` 现场切片） |
| 回归入口 | `../../test/unit/test_extractor.cpp`, `../../test/TestSdkSuite.cpp` | `ASF` / `WMA` 在这里验证；`.amr` 的样本（`music-amr.amr`）走 `MKVExtractor`，不在本目录 |

## CONVENTIONS
- 调试 `ASFExtractor` 时先看 `initWithFFmpegDemux()` 是否已经成功；只有 demux 失败或拿不到可用音频流时，才继续看手写 parser 路径。
- `ASFExtractor` 的局部职责不只是 metadata；它还要产出 `m_initState.codecExtraData`、`m_initState.bitRate`、`m_initState.blockAlign`（`AvformatInitState`，见 `../AvformatInitProbe.h`），供上游 decode 使用。
- `formatTag2AudioCodecID()` 与 `WAVEFormatEx2AudioSpec()` 一起决定 `AudioCodecID` 和 `AudioSpec`；碰到 WMA 行为异常时先核这层转换。**这张表里没有 AMR 的 WAVE tag**（只有 `0x161`/`0x162`/`0x163` 三个 WMA 与 `0x7A21`/`0x7A22` 两个 GSM），`0x0057` / `0x0058`（AMR-NB / AMR-WB）一律落到 `AUDIO_CODEC_ID_NONE`——ASF 容器里装 AMR 是未支持组合，不要按「本目录承接 `.amr`」去找缺失分支。
- `m_audioStreamNumber` 是 packet 过滤关键字段；data object 里看到 payload 但没有音频输出时，优先核 stream number 是否对上。

## ANTI-PATTERNS
- 不要只修 `.asf` 案例却忘了 `.wma` 也走这个目录；这里是**两**扩展共享实现。`.amr` 已在 `#527` 转给通用 avformat 读取器，改本目录时不要为它留兼容分支。
- 不要在 `avformat_close_input()` 之后再访问 `fmt->duration`、`streams` 或 `codecpar`；需要的字段必须先拷出来。
- 不要把 FFmpeg demux 路径和手写 packet 解析路径混着改；先确定问题发生在哪条分支，再改对应逻辑。
- 不要假设所有 packet 都属于音频流；`parsePayloadData()` 依赖 `m_audioStreamNumber` 过滤。

## LOCAL CHECKS
```bash
cmake --build build --target TestSdkSuite
cmake --build build --target UnitTests
ctest --test-dir build -R sdk_extractor_spec_tests --output-on-failure
ctest --test-dir build -R sdk_media_smoke --output-on-failure
ctest --test-dir build -R sdk_decode_tests --output-on-failure
```

## NOTES
- 手写回退解析**不解析索引类对象**（#585 裁决）：`guidSimpleIndex`（Simple Index Object）、Opaque Data、Index Object 均不消费，原 `parseOpaqueData` / `parseIndexObject` 空壳及声明已删除；播放期 seek 由 ffmpeg demux 的 `avformat_seek_file(..., AVSEEK_FLAG_BYTE)` 承担（`../AvformatPacketReader.cpp`），不要为了「补全」再加回空壳。
- `test_extractor.cpp` 明确覆盖 `.asf`、`.wma` 两条路径；改这个目录至少要回看这两组样本，而不是只盯 `.asf`。
- 这个子目录虽然只有 2 个文件，但实现体量超过 1.2k 行，而且包含完整 GUID/object/data packet 解析；它和普通“单 extractor 目录”不是一个复杂度级别。
- 其他 FFmpeg-backed 目录（`m4a/`、`ape/`、`mkv/`）暂时仍由父级 `sdk/extractor/AGENTS.md` 承接，因为它们没有像这里这样同时承担多扩展入口 + 双路径解析架构。
