# ASF EXTRACTOR KNOWLEDGE BASE

## OVERVIEW
`sdk/extractor/asf/` 不只是 `.asf` 解析器；它同时承接 `.wma` 的共享实现（同一容器、另一个扩展名），只走 FFmpeg demux 一条路径：init 期一次只读探测，播放期由 `ASFPacketReader` 现场重算包边界。此前的手写 ASF object / data packet 回退解析已删除；坏输入（`asf/wma object with zero size terminates instead of spinning`）由 avformat 探测失败本身秒级拒绝。

**`.amr` 不在本目录的职责范围内**（2026-12-13 审计 [#529](https://github.com/wt159/SoundBridge/issues/529) 更正）：`grep -n -i amr` 在本目录的 `.cpp` / `.hpp` 里**零命中**——本目录从未有过 AMR 分支，历史上「`.amr` 归 ASF」只是注册表里的一句映射（对真实 AMR-NB/WB 只会静默解错）。`#527` 起 `.amr` 注册到 `MKVExtractor`，验收证据见 `doc/format-support.md` 的 `.amr` 行。

## WHERE TO LOOK
| 任务 | 位置 | 备注 |
|------|------|------|
| 扩展名入口 | `../ExtractorFactory.cpp` | `.asf` 走 sniff 注册，`.wma` 直接映射到 `ASFExtractor`；`.amr` 自 `#527` 起映射 `MKVExtractor`，**不经过本目录** |
| 探测路径 | `ASFExtractor::initWithFFmpegDemux()` | 自定义 `AVIOContext` + `avformat_open_input/find_stream_info`，收尾走 `ExtractorHelper::initAvformatExtractor<Reader>` |
| 时长告警钩子 | `AsfProbeHooks::onDurationResolved()` | 容器声明时长与包时间轴偏差超过 1% 时告警（仍用包时间轴） |
| 播放期读取面 | `ASFPacketReader` | 继承 `AvformatPacketReader`，只覆写 `collectLyrics()`（`WM/Lyrics` + `lyrics*` 键族） |
| 回归入口 | `../../test/unit/test_extractor.cpp`, `../../test/TestSdkSuite.cpp`, `../../test/unit/test_bad_input.cpp` | `ASF` / `WMA` 在这里验证；`.amr` 的样本（`music-amr.amr`）走 `MKVExtractor`，不在本目录 |

## CONVENTIONS
- `ASFExtractor` 只有 avformat 一条路径：探测失败即 `initCheck() != OK`（`NO_INIT`），不做第二套容器解析兜底。
- `ASFExtractor` 的局部职责不只是 metadata；它还要产出 `m_initState.codecExtraData`、`m_initState.bitRate`、`m_initState.blockAlign`（`AvformatInitState`，见 `../AvformatInitProbe.h`），供上游 decode 使用。
- `codecId` / `spec` / 包供给都由 FFmpeg demux 的流事实产生（`AvformatPacketReader::streamInfo` + `applyStreamFields`）；WMA 行为异常时先核 `AvformatPacketReader` 与 `AvformatInitProbe` 的映射。ASF 容器里装 AMR 仍是未支持组合，不要按「本目录承接 `.amr`」去找分支。
- 播放期的包边界由 `ASFPacketReader` 现场重算；`.asf` / `.wma` 共用同一个 reader。

## ANTI-PATTERNS
- 不要只修 `.asf` 案例却忘了 `.wma` 也走这个目录；这里是**两**扩展共享实现。`.amr` 已在 `#527` 转给通用 avformat 读取器，改本目录时不要为它留兼容分支。
- 不要在 `avformat_close_input()` 之后再访问 `fmt->duration`、`streams` 或 `codecpar`；需要的字段必须先拷出来。
- 不要把 FFmpeg demux 路径重新分叉成「失败再走手写 parser」；坏输入的终止判据已由 avformat 探测保证，第二套解析只会形成双源判定。

## LOCAL CHECKS
```bash
cmake --build build --target TestSdkSuite
cmake --build build --target UnitTests
ctest --test-dir build -R sdk_extractor_spec_tests --output-on-failure
ctest --test-dir build -R sdk_media_smoke --output-on-failure
ctest --test-dir build -R sdk_decode_tests --output-on-failure
```

## NOTES
- 播放期 seek 由 ffmpeg demux 的 `avformat_seek_file(..., AVSEEK_FLAG_BYTE)` 承担（`../AvformatPacketReader.cpp`），不要为了「补全」再加自建索引 / seek 表。
- `test_extractor.cpp` 明确覆盖 `.asf`、`.wma` 两条路径；改这个目录至少要回看这两组样本，而不是只盯 `.asf`。
- 坏输入判据「asf/wma object with zero size terminates instead of spinning」（`test_bad_input.cpp`）：删除手写回退后由 avformat 探测在约 0.03 s 内 `NO_INIT` 拒绝、日志 2 行；改动本目录时务必保持这两条用例通过。
- 其他 FFmpeg-backed 目录（`m4a/`、`ape/`、`mkv/`）由父级 `sdk/extractor/AGENTS.md` 承接。
