# EXTRACTOR KNOWLEDGE BASE

## OVERVIEW
`sdk/extractor/` 是格式提取器族：工厂按扩展名与 magic sniff 选择具体实现，输出统一的音频元数据/流入口。

## STRUCTURE
```text
sdk/extractor/
├── ExtractorFactory.*        # 注册表、扩展名规范化、按扩展名/magic/sniffer 选择
├── FormatMagic.*             # 扩展名 ↔ 魔数的唯一规则表（sniffExtensionByMagic / matchesMagic / id3PrefixSize）
├── DataSource.hpp            # 数据源抽象（含取消信号接缝 setAbortFlag/abortRequested）
├── FileSource.*              # 本地文件数据源
├── HttpSource.*              # 网络静态点播数据源（自写 BSD socket HTTP/1.1 Range）
├── UrlSource.*               # URL 直通数据源（FFmpeg 原生 URL 层；HLS VOD / LIVE / ICY 共用）
├── ProbeSource.*             # http(s) 数据源分派单点（FileSource / HttpSource / UrlSource + 清单内容判定）
├── SourceUrlRules.hpp        # 网络源纯规则（URL 路径 / 扩展名 / 清单前缀与扩展名判定，无 I/O）
├── SocketSend.hpp            # TCP send 统一 MSG_NOSIGNAL（socket_send::sendNoSigPipe，防断开后写抛 SIGPIPE）
├── AbortInterrupt.hpp        # 取消信号 → AVERROR_EXIT 的 interrupt_callback
├── AvformatPacketReader.*    # ape/asf/m4a/mkv 共用的 FFmpeg demux 读取面（AVIO / open / seek / 逐包读取）
├── AvformatInitProbe.*       # 上述四格式共用的 init 只读扫描（流事实→spec / 时长归属 / 可选钩子 / init 收尾）
├── SequentialPacketSource.hpp # 九个顺序包提取器共用的包序列外壳（懒建 Reader / 游标守卫 / 段起点 / seek 策略）
├── FileSearch.*              # 文件搜集
├── asf/                      # ASF/WMA 共享实现；看 asf/AGENTS.md
├── hls/                      # HLS 清单直通（VOD / LIVE / EVENT / ICY，原生 URL 层，不传自定义 pb）
└── {aac,aiff,ape,flac,m4a,mkv,mp3,ogg,wav}/
                           # 每种格式一组 extractor 实现
```

## AGENTS HIERARCHY
- `asf/AGENTS.md`：ASF/WMA 两扩展共享实现，纯 FFmpeg demux 单一路径。

## WHERE TO LOOK
| 任务 | 位置 | 备注 |
|------|------|------|
| 新增格式支持 | `ExtractorFactory.cpp` + 新格式子目录 | 先注册，再补 sniff/creator |
| 统一数据源语义 | `DataSource.hpp`, `FileSource.*` | `readAt/getSize/getUri` 约束与取消接缝都在这里 |
| 网络源 / URL 接入 | `HttpSource.*`, `UrlSource.*`, `ProbeSource.*`, `SourceUrlRules.hpp`, `hls/` | 分派单点在 `ProbeSource::resolve()`（`MusicPlayList::probeMusicFile` 调用）；URL 路径 / 扩展名 / 清单前缀规则只在 `SourceUrlRules.hpp`；契约见 `doc/network-audio-source-spec.md` |
| 扩展名或 magic 识别 | `ExtractorFactory.cpp`、`FormatMagic.{h,cpp}` | `normalizeExtractorExtension()`；魔数规则只在 `FormatMagic.cpp` 的表里（工厂回退与各提取器 `sniff()` 共用） |
| FFmpeg demux 读取面 | `AvformatPacketReader.{h,cpp}`；`ape/`、`asf/`、`m4a/`、`mkv/` 的 `*PacketReader.*` | 64 KB AVIO、自定义 read/seek、`open_input`/`streamInfo`/`seekTo`/逐包读取只在基类；子类只留读取器钩子 |
| FFmpeg demux 格式初始化 | `AvformatInitProbe.{h,cpp}`；`ape/`、`asf/`、`m4a/`、`mkv/` 的 `initWithFFmpegDemux` | 只读扫描、时长归属与 spec 映射只在探测模块；格式例外写 `AvformatInitHooks` 钩子；收尾统一 `initAvformatExtractor<Reader>` → `AvformatInitState` |
| 顺序包序列（包工厂读取面） | `SequentialPacketSource.hpp` | 九个顺序包提取器共用：懒建 Reader 的构造器 / 重开动作 / 后处理三个闭包由提取器传入，`setStart` / `setSeek` 在 init 末尾配置 |
| 内嵌文本歌词收集与收尾 | `ExtractorHelper.hpp`（`lyricsCollector()` / `finishLyrics()`），`LyricsTag.*` | 各格式 init 只投候选；最终文本、默认 `getLyrics()` 与拒绝日志统一收口 |
| extractor 回归 | `../test/unit/test_extractor.cpp`, `../test/TestSdkSuite.cpp` | 单测 + 媒体冒烟 |

## CONVENTIONS
- 新 extractor 必须保持工厂入口一致：构造函数接 `DataSourceBase *`，并暴露 `initCheck()`；能 sniff 的格式优先补 sniff。
- 魔数字节 / 偏移 / 掩码只在 `FormatMagic.cpp` 的规则表定义一处：提取器的静态 `sniff()` 委托 `format_magic::matchesMagic(source, ".ext")`，工厂的魔数回退委托 `format_magic::sniffExtensionByMagic(source)`；新增/修改魔数不要在各提取器里再手写判定。
- `ExtractorFactory` 先看扩展名，再按 magic，再遍历 sniffer；改顺序会影响兼容性与日志判断。
- 复杂容器优先在本目录消化格式差异，不要把 FFmpeg 细节泄漏到上层 player/app。
- 非 AVIO 主路径（`hls/` 与 aac/aiff/mp3/wav 的原生 demux）必须 override `getDataSource()`；否则取消信号注不进去，`nextPacket()==false` 会被误当 EOS。
- 本目录内部继续用 `sdk_utils::status_t`，并按既有 `LOGI/LOGW/LOGE` 路径记录失败原因。
- 走 FFmpeg demux 的格式读取器继承 `AvformatPacketReader`，只覆写读取器钩子（`collectLyrics`；M4A 另有 `onOpened` / `deliverCurrentPacket` 做 ADTS 包装）；不要复制 AVIO / open / seek / 逐包扫描骨架，新增流字段只改 `AvformatStreamInfo`。
- 四种 avformat 格式的 init 只读扫描统一走 `avformat_init::probe<Reader>`（`AvformatInitProbe.{h,cpp}`）：时长归属、关 demux、0 包判错、歌词候选投递与 spec/extradata 映射只在探测模块；格式例外只写 `AvformatInitHooks` 钩子（APE 补 spec / 块对齐 / 码率，ASF 时长告警），不要在提取器重写扫描循环。流事实→spec 的换算（`applyStreamFields` / `copyExtradata`）与 `hls/` 共用。
- 四格式的 init 收尾统一走 `ExtractorHelper::initAvformatExtractor<Reader>`（定义在 `AvformatInitProbe.h`）：probe 成功才写 `AvformatInitState`（fileSize / spec / codec / bitRate / blockAlign / extradata，O(1) 摘要），再 `finishLyrics` + `normalizeAudioSpec`；提取器不要再存 7 个散成员或手写收尾。
- 顺序包序列（`packetAt` / `seekPacketByte` / `packetBytePosition` + 懒建 Reader 的状态机）只在 `SequentialPacketSource<Reader>` 写一份：新顺序包格式提取器把「构造 Reader 的闭包（含懒建条件）、重开动作闭包、可选后处理」传给 `m_sequence`，在 init 末尾 `setStart` / `setSeek`，不要再复制 `m_nextPacketIndex` / `m_sequenceOffset` 或自己写游标守卫。
- 网络源的 URL 路径 / 扩展名 / 清单前缀（BOM + 空白后 `#EXTM3U` / `<?xml`）规则只在 `SourceUrlRules.hpp` 定义：`HttpSource` / `UrlSource` / `ProbeSource` 共用，不要在适配器里再复制路径剥离或前缀判定。协议专属判定（`HttpSource` 的 Content-Type 与 host/port/Location 解析、`UrlSource` 的 VOD/LIVE 特征扫描与 master variant 复查）仍留各自 .cpp；http(s) 数据源分派（含 `.mpd` / https / ICY / 伪清单拒绝）只在 `ProbeSource::resolve()`，不要在 `MusicPlayList` 重写分支。
- 自写 BSD socket 的 TCP send（`HttpSource` 请求、测试 `MockHttpServer` 响应与 ICY 推流）统一走 `SocketSend.hpp` 的 `socket_send::sendNoSigPipe`（`MSG_NOSIGNAL`）：对端 FIN 断开后 Linux 第 1 次 `send` 可能仍成功、下一次才返回 `EPIPE` 并抛 `SIGPIPE` 杀进程，`select` 可写探测也挡不住；不要改回 `flags=0`，也不要用全局 `signal(SIGPIPE, SIG_IGN)` 掩盖（会改变宿主程序信号语义）。
- 内嵌文本歌词统一收尾：格式提取器只在 init 末尾调 `finishLyrics(m_dataSource)`，收集阶段把候选投进基类 `lyricsCollector()`；不要在派生类再放 `m_lyrics` / override `getLyrics()`，也不要自己打 `lyrics rejected` 日志（该日志只在 `ExtractorHelper.cpp`）。

## ANTI-PATTERNS
- 不要在 `avformat_close_input()` 之后再读 `fmt->duration` 等字段。
- 不要新增 extractor 但漏掉 `ExtractorFactory.cpp` 注册；那样测试只会返回 unsupported extension。
- 不要把路径编码转换散落到各 extractor；跨平台路径处理应收敛到 `FileSource`/utils 边界。

## LOCAL CHECKS
```bash
cmake --build build --target TestSdkSuite
cmake --build build --target UnitTests
ctest --test-dir build -R sdk_extractor_spec_tests --output-on-failure
ctest --test-dir build -R sdk_media_smoke --output-on-failure
ctest --test-dir build -R sdk_decode_tests --output-on-failure
```

## NOTES
- **chunk 型容器（AIFF/AIFC、RIFF）的 padding 与块的种类无关**：奇数 `chunkSize` 之后一律跟 1 字节 padding，且 padding **不计入** `chunkSize`。AIFF 曾只在「未知块」分支里补，于是尾部带 padding 的 `SSND`（24-bit 单声道 + 奇数帧 = `8 + 3n` 为奇）让 offset 停在 padding 上、下一轮当 chunk 头读 ⇒ 整份文件判 NO_INIT（#521，TagLib `noise.aif` 实测）。规则写在 `AIFFExtractor::init` 的循环尾部，`FORM` 是唯一例外（它的 payload 就是后续所有 chunk）。Wave64 是反例：它的 size 字段**含** 24 字节头且必须 8 的倍数，用补零而非 1 字节 padding。
- `sdk/extractor/CMakeLists.txt` 通过 `file(GLOB_RECURSE "*.cpp")` 收源；新 `.cpp` 文件通常无需手动登记，但新增头/目录仍要确认构建与注册链都通。
- 支持扩展名并不总是「一目录一实现」：`ExtractorFactory.cpp` 里 `.wma` 复用 `ASFExtractor`；`.mka` / `.au` / `.w64` / `.nsp` / `.amr` / `.opus` 六项复用 `MKVExtractor`（它事实上是通用 avformat 读取器，容器由 demuxer 按内容判定）。
- **`.opus` 不要挂到 `OGGExtractor`**（#527）：Ogg 容器的事实容易误导——`OGGExtractor` 只有 libvorbisfile / libFLAC 两条**原生解码分支**，且没有包工厂（`packetCount()` 落到基类默认 0），Opus 会一路走到解码线程末尾的 `decode failed`。走通用 avformat 读取器才能拿到 Opus 包（`avcodec` 有 `opus` 解码器）。
- **AMR 是裸流**：AMR-NB 以 `#!AMR\n` 开头、没有容器头（fate-suite 里的 `amrwb/*.awb` 实测反而是 3GP 容器，扩展名不可信）。判断这类格式能不能被 avformat 吃下，用内容探测而不是扩展名。
- `mp3/ID3.*` 与 `FileSearch.*` 也在这个模块边界内，不要误判成 `sdk/utils/` 职责。
