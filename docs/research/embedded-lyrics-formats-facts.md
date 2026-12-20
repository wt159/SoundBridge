# 各容器内嵌歌词的结构与现有提取器读取面（#653 取证）

> 研究票 [#653](https://github.com/wt159/SoundBridge/issues/653)，地图 [#652](https://github.com/wt159/SoundBridge/issues/652)。
> 基线 `origin/master` = `f59a85563`（2026-12-20 勘察）。分支 `research/embedded-lyrics-formats`（throwaway，不合并）。
> 取证方式：只读源码 + 本仓 vendored 三方库源（FFmpeg 4.4.4、libFLAC 1.4.3、libvorbis 1.3.7）+ ID3v2.4 规范正文 + 对 `music/` 与本地未入库 `music/samples/` 做只读字节探测。
> 未改生产代码 / 用例 / 规格。行号为时点值，引用以**路径 + 符号**为准。
> 标注：**[F]** 事实（源码 / 规范 / 实测可复核）；**[I]** 推断（含惯例、工程量级、未实测项）。下文 `ff/` = `sdk/3rdparty/ffmpeg-4.4.4/`。

## 结论（先看这里）

1. **零读取面仍成立**：`music/` 27 个受控文件逐一探测，**无一含任何内嵌歌词 tag**；本地未入库的 `music/samples/`（含各 `-tags` 变体）同样没有 [F]（§5）。
2. **四条 avformat 提取器路径已在 init 打开 demux**（m4a / ape / asf / mkv 族，后者兼管 `.mka`/`.opus`/`.w64`/`.au`/`.nsp`/`.amr`），而 vendored FFmpeg 4.4.4 已把 `©lyr`→`lyrics`、`WM/Lyrics`、APEv2 `Lyrics`、Matroska Tags、Vorbis comment 全部解析进 `AVFormatContext.metadata` 或 `AVStream.metadata`；缺的只是 `av_dict_get` 一次取值与出口 [F]（§1.3–1.6、§2）。
3. **mp3 自带 ID3 迭代器可复用**：`ID3::Iterator` 能按任意 4 字符帧 ID（v2.2 为 3 字符）定位并用 `getData()` 取原始 payload，但它的文本解码**只支持 encoding 0x00 / 0x03**，UTF-16（0x01/0x02）会被丢弃 [F]（§1.1、§2）。
4. **flac / ogg 需自写 Vorbis comment 解析**：FLAC 的块循环已走到 `VORBIS_COMMENT` 块头但只打日志；OGG 只读首包签名。两者 payload 是同一格式（vendor + `KEY=value` 列表），可共用一份解析 [F]（§1.2）。
5. **`SYLT` 只存在于 ID3v2**（mp3，及带 ID3 chunk 的 aiff/wav）：逐 sync 单元是「音节或编码器选定的块」，时间基有「MPEG 帧」与「毫秒」两种，另有 9 种 content type、language、descriptor。映射到 `LyricLine{timeMs,text}` 会丢粒度、时基、content type、语言/描述 [F+规范]（§3）。vendored FFmpeg 4.4.4 **完全不解析 SYLT**，仓库也没有 TagLib/mutagen [F]。
6. **夹具**：仓库内没有 ffmpeg/ffprobe 可执行（`ff/config.h` `CONFIG_FFMPEG 0`/`CONFIG_FFPROBE 0`）、python 无 mutagen [F]；已有的「代码造字节」先例（`makeId3Header`/`wrapWithId3`、`ID3(const uint8_t*, size_t)`、`SyntheticWav.hpp`/`SyntheticAiff.hpp`、`TempMediaDir`）足以造 mp3/flac/wav/aiff 样本 [F+I]。`sdk_media_smoke` 递归解码 `music/` 下**每个**文件，直接放 `.lrc` 或畸形容器会让它红 [F]（§5）。
7. 票面「`music/` 21 个素材」是 2026-12-11 的时点快照；`f59a85563` 实测 `git ls-files music` = **27** 个 [F]。

---

## 1. 逐格式标签事实

### 1.1 MP3：ID3v2.2 / 2.3 / 2.4

**容器位置**：文件头 `ID3` + 版本 2 字节 + flags 1 字节 + 4 字节 syncsafe 长度；v2.4 可带 footer（flag 0x10）[F：ID3v2.4 结构规范；仓库 `ID3::parseID3V2Header` 只接受 major 2/3/4 并对 2.2/2.3/2.4 的未定义 flag 位拒绝]。

| 项 | ID3v2.2 | ID3v2.3 | ID3v2.4 |
|---|---|---|---|
| 帧头 | 3 字符 ID + 3 字节大端长度（无 flags） | 4 字符 ID + 4 字节大端长度 + 2 字节 flags | 4 字符 ID + 4 字节 **syncsafe** 长度 + 2 字节 flags |
| 不带时间轴的歌词帧 | `ULT` | `USLT` | `USLT` |
| 带时间轴的歌词帧 | `SLT` | `SYLT` | `SYLT` |
| 文本编码字节 | 0x00/0x01（v2.2 规范） | 0x00 ISO-8859-1 / 0x01 UTF-16 带 BOM | 0x00 / 0x01 / 0x02 UTF-16BE 无 BOM / 0x03 UTF-8 |

- `ULT`/`SLT` 为 v2.2 帧名：本仓代码同构使用 v2.2 3 字符帧名（`ID3::getAlbumArt` 对 v2.2 取 `PIC`，对 v2.3/2.4 取 `APIC`）[F：`sdk/extractor/mp3/ID3.cpp` `ID3::getAlbumArt`]；多份三方映射表（Go `samcarswell/tag`、Rust `audex` `ID3V22_UPGRADE_MAP`）均列 `ULT→USLT`、`SLT→SYLT`。**v2.2 `ULT`/`SLT` 的逐字段布局本次未从 v2.2 规范正文逐字核对** [F/I]。
- **USLT 布局**（v2.4 规范原文顺序）：`Text encoding $xx` → `Language $xx xx xx`（3 字节 ASCII）→ `Content descriptor <按编码的终止串>` → `Lyrics/text <全文>`。规范允许换行；「可有多个 USLT 帧，但同一 language + content descriptor 只能有一个」[F：ID3v2.4.0-frames]。含义：「多语言 / 多描述」由多帧承载，区分键 = (language, descriptor)，**不是**单帧内的多值。
- **终止符**随编码：0x00/0x03 用 `$00`，0x01/0x02 用 `$00 00`；空描述就是单个（或双字节）终止符 [F：ID3v2.4 结构规范]。
- SYLT 布局见 §3。
- ID3v1（128 字节尾标）无歌词字段（只有 title/artist/album/year/comment/genre，`ID3::parseV1` 只给出 `TT2/TP1/TAL/TYE/COM/TRK/TCO` 映射）[F]。

**仓库自带读取器行为（决定复用边界）** [F，`sdk/extractor/mp3/ID3.cpp` 与 `sdk/extractor/mp3/ID3Iterator.cpp`]：
- `ID3::Iterator(parent, id)` 只匹配单一帧 ID；`id == nullptr` 时 `findV23Frame`/`findV22Frame` 返回命中任意帧（可作全帧遍历）。
- `Iterator::getData(&len)` 返回**帧 payload 原始字节**（不含帧头）——USLT/SYLT 的字段切分可完全在它之上写，不必碰 `Iterator` 内部。
- `Iterator::getString()` 是 **COMM 形状**：跳过 encoding 字节后整段返回（`getstring(..., otherdata=true)` 才跳过 4 字节 encoding+language 后按 `\0` 定位描述之后的文本）。对 USLT 直接调 `getString()` 会把 3 字节语言与描述混进文本 [F：`getstring` + `appendID3String`]。
- `appendID3String` 只处理 `encoding == 0x00`（原样字节）与 `0x03`（UTF-8）；`0x01`/`0x02` 只 `LOGW("... UCS-2 encoding are not supported")` 后**不产出任何字符** → 现存代码读 UTF-16 USLT/SYLT 会得到空串 [F]。
- `findV23Frame` 跳过带 compression/encryption 标志的帧；v2.4 的逐帧 unsync 与 Data Length Indicator 由 `removeUnsynchronizationV2_4` 在 `parseV2` 阶段先剥掉（v2.4 一律调用，不要求 tag 头 unsync 位），但 **grouping（flag 0x40）的 1 字节组标识不剥离**、compression/encryption 帧直接跳过 → 这些帧经 `getData()` 拿不到干净 payload [F：`ID3::removeUnsynchronizationV2_4`、`Iterator::findV23Frame`]。
- tag 体上限 `kMaxMetadataSize = 3 * 1024 * 1024`；超限整份 tag 被拒（`parseID3V2Header` 返回 false）[F]。
- `ID3::getAlbumArt` 有定义，但**全仓零调用者**（`grep -rn getAlbumArt app sdk` 只命中定义/声明）→ #429 快照的「mp3 只读 APIC」在当前 master 已不准确；生产路径实际只读 `COM`/`COMM` 的 `iTunSMPB`（`parseItunesGaplessInfo`，结果仅 `LOGI`）[F]。
- `ID3(const uint8_t *data, size_t size, bool ignoreV1)` 内存构造 + 内部 `MemorySource` 已存在 → aiff/wav 的 ID3 chunk、单测内存字节都可不落盘直接喂给它 [F：`ID3.h`]。

### 1.2 FLAC / Ogg Vorbis / Opus：Vorbis comment 族

**同一份 payload 结构**（FLAC `VORBIS_COMMENT` 块与 Ogg `\x03vorbis` / `OpusTags` 注释头内都是它）[F：libFLAC `flac-1.4.3/include/FLAC/format.h` `FLAC__StreamMetadata_VorbisComment`/`..._Entry`；`ff/libavformat/oggparsevorbis.c` `ff_vorbis_comment`；对本地 `flac_samplelib_15s-tags.flac`、`ogg_samplelib_15s-tags.ogg` 实测解析]：

```
u32le vendor_length; vendor_string(UTF-8);
u32le count;
重复 count 次: u32le length; "FIELD=value"(UTF-8)
```

- **FLAC 容器位置**：`fLaC` 魔数之后的元数据块链；每块 4 字节头 = 1 字节（bit7 `isLast` + 7 位 type）+ 3 字节**大端**长度；type 4 = `VORBIS_COMMENT` [F：`FLACExtractor::init` 的块头解码 + `sdk/3rdparty/flac-1.4.3/include/FLAC/format.h` `FLAC__METADATA_TYPE_VORBIS_COMMENT = 4`]。
- **Ogg 容器位置**：Vorbis 流的第 2 个 packet（`\x03vorbis` 起，前 7 字节是签名）；Opus 的第 2 个 packet（`OpusTags` 起 8 字节）；可能跨页（Ogg lacing 255 续包）[F：`ff/libavformat/oggparsevorbis.c` `vorbis_update_metadata`（`os->pstart + 7`）、`oggparseopus.c`（`packet + 8`、`ff_vorbis_stream_comment`）]。
- **键名**：自由 ASCII，解析器**保留原大小写**（`ff_vorbis_comment` 不折叠；转换表 `ff_vorbiscomment_metadata_conv` 只映射 `ALBUMARTIST/TRACKNUMBER/DISCNUMBER/DESCRIPTION` 4 项）[F：`ff/libavformat/vorbiscomment.c`]。歌词惯例用 `LYRICS`（亦有 `UNSYNCEDLYRICS`）[I：惯例；规范里没有指定歌词字段名，也没有任何时间轴字段——VorbisComment 只有 `NAME=value` 列表]。
- **多值**：同名键重复出现时 ffmpeg 用 `;` 连接（先 `av_dict_set(..., ";", AV_DICT_APPEND)` 再追加值；键比较大小写不敏感）[F：`ff/libavformat/oggparsevorbis.c` `ff_vorbis_comment`]；**空值被丢弃**（`if (tl && vl)`）[F]。
- **大小写**：`av_dict_get(..., 0)` 默认大小写不敏感（仅 `AV_DICT_MATCH_CASE` 时精确）[F：`ff/libavutil/dict.c` `av_dict_get`]，但 `av_dict_set` 同样按大小写不敏感判重 → 同名的 `LYRICS` 与 `lyrics` 在字典里会合并成一条。

### 1.3 M4A / MP4：`ilst` 的 `©lyr`

- 位置：`moov/udta/meta/ilst` 下的 item atom，类型字节 `0xA9 'l' 'y' 'r'`；值在其 `data` 子 atom 里 [F：`ff/libavformat/mov.c` `mov_read_udta_string` 的 `case MKTAG(0xa9,'l','y','r'): key = "lyrics"`；`mov_read_ilst` 把子 atom 交给 `mov_read_udta_string`；`mov_read_default` 对 `udta`/`ilst` 下未登记的 atom 回退到 `mov_read_udta_string`]。
- FFmpeg 落库形状：`av_dict_set(&fc->metadata, "lyrics", str, 0)`；legacy `udta`（非 `ilst`）文本 atom 若带非 `und` 语言码，另存一份 `lyrics-<lang>`；**重复出现覆盖**（flags=0，后写胜出）[F：`ff/libavformat/mov.c` `mov_read_udta_string`]。
- 值编码按 `data` atom 的 `data_type` 分支（`mov_read_udta_string`）：type 1（UTF-8）原样读出；type 0/3 走 `mov_read_mac_string`（MAC 编码）；type 21–23 数字转十进制串；**没有 UTF-16 转码分支**——type 2 落到原始字节直存（`ffio_read_size`），即若 `©lyr` 用 UTF-16 存，字典里是未转码字节 [F：`ff/libavformat/mov.c` `mov_read_udta_string`，按代码阅读未实跑]。
- 语言维度：`©lyr` item 自身没有语言字段；语言来自 `data` atom 的 locale 字段（`itunes_metadata` 分支不读 `langcode`，故 ilst 下不会产生 `lyrics-<lang>`；只有非 ilst 的 `udta` 文本 atom 走 `ff_mov_lang_to_iso639`）[F：`ff/libavformat/mov.c` `mov_read_udta_string`，按代码阅读未实跑]。
- 归档中未见 `©lyr` 的任何多变体/子 atom 约定 [I]。

### 1.4 ASF / WMA：`WM/Lyrics`

- 位置：ASF Header Object 内的扩展内容描述对象 / Metadata（Library）对象里的一条描述记录；值为 **UTF-16LE** 字符串 [F：`ff/libavformat/asfdec_f.c` `get_tag`（`ASF_UNICODE: avio_get_str16le`）]。
- FFmpeg 落库形状：key **原样**为 `WM/Lyrics`（`ff_asf_metadata_conv` 的 `WM/*` 映射表里没有它，不重命名），值为转好的 UTF-8；同名多次写入时后者覆盖 [F：`ff/libavformat/asf.c` `ff_asf_metadata_conv`、`asfdec_f.c` `get_tag`]。
- 附加路径：ASF 属性 `ID3`（byte array）会被 `get_id3_tag` 当完整 ID3v2 读，USLT 因此可以以 `lyrics-<lang>` 键出现在 ASF 的 metadata 里 [F：`ff/libavformat/asfdec_f.c` `get_tag` 的 `ID3` 分支]。
- 语言化变体（若某写入方额外写 `WM/Lyrics-<lang>` 之类属性）在 vendored 代码里没有专门处理；`asfdec_f.c` 对 byte array 属性只特判 `WM/Picture` 与 `ID3`，其余按普通属性原样入字典 [F：`ff/libavformat/asfdec_f.c` `get_tag`]。

### 1.5 APE：APEv2 的 `Lyrics`

- 位置：APEv2 tag 在文件尾部（32 字节 `APETAGEX` footer；可选头部）；item 布局 = `u32le 值长` + `u32le flags` + `ASCII key\0` + `value` [F：`ff/libavformat/apetag.c` `ff_ape_parse_tag`/`ape_tag_read_field`；对本地样本的探测]。
- FFmpeg 落库形状：**文本 item** 直接 `av_dict_set(&s->metadata, key, value, ...)`，key 原样（惯例 `Lyrics`）；**二进制 item** 不进 metadata，而是变成 attached_pic / 附件流 [F：`apetag.c` `ape_tag_read_field`]。`ff/libavformat/ape.c` 在 `ape_read_header` 里调用 `ff_ape_parse_tag(s)` [F]。
- 实测：`music/music-ape.ape` 末尾无 `APETAGEX`（尾 64 字节是 MAC 数据），即该素材根本没有 APEv2 tag [F]。

### 1.6 Matroska / MKA（以及共享 `MKVExtractor` 的扩展）

- 位置：Segment → `Tags` → `Tag` → `SimpleTag{TagName, TagString(UTF-8), TagLanguage, TagDefault}`；可嵌套（`matroska_convert_tag` 递归，子键以 `父/子` 拼接）[F：`ff/libavformat/matroskadec.c` `matroska_convert_tag`]。
- FFmpeg 落库形状 [F：`ff/libavformat/matroskadec.c` `matroska_convert_tag`、`matroska_convert_tags`]：
  - key = `TagName` **原样**（不转小写）；`ff_mkv_metadata_conv` 只映射 `LEAD_PERFORMER`、`PART_NUMBER` 两项；
  - 有 `TagLanguage` 时额外写一份 `<key>-<lang>` 键（原键是否写取决于 `TagDefault`）；
  - **目标路由**：`Targets/TrackUID` 命中的 tag 进 `AVStream.metadata`（该音频流的）；`AttachmentUID`/`ChapterUID` 进附件/章；其余（含 Segment 级、无目标）进 `AVFormatContext.metadata`；
  - 重复键后者覆盖（`av_dict_set(..., 0)`）。
- Matroska 标签规范没有官方歌词元素名，用 `LYRICS` 属作者惯例 [I]；`music-mkv.mkv` / `music-mka.mka` 无 `Tags` 元素（探测 `\x12\x54\xc3\x67`/`LYRICS` 均阴性）[F]。
- 同一读取器（`MKVExtractor` → avformat 内容探测）还承接 `.opus`/`.au`/`.w64`/`.nsp`/`.amr` [F：`sdk/extractor/ExtractorHelper.hpp` `defaultExtractorMap`]：
  - `.opus`：Ogg 注释落 **`AVStream.metadata`**（`oggparseopus.c` → `ff_vorbis_stream_comment`），不是 `AVFormatContext.metadata` [F]；
  - `.w64`：`w64_read_header` 只认 `fmt`/`fact`/`data`/`summarylist`（RIFF INFO），**没有** ID3 chunk 分支 [F：`ff/libavformat/wavdec.c` `w64_read_header`]；
  - `.au`：只把 annotation 解析成若干键 [F：`ff/libavformat/au.c`]；`.nsp` 只有 `Comment` [F：`nspdec.c`]；`.amr` 裸流无标签。

### 1.7 AIFF / WAV：ID3 chunk

- **AIFF**：`ID3 `（4 字符含尾空格）chunk，payload 是一整份 ID3v2 tag [F：`ff/libavformat/aiffdec.c` `MKTAG('I','D','3',' ')` 分支调用 `ff_id3v2_read`]。FFmpeg 把它读进 **`AVFormatContext.metadata`**（`ff_id3v2_read` 直接写 `&s->metadata`），USLT 落成 `lyrics-<lang>`（有描述时 `lyrics-<描述>-<lang>`）[F：`ff/libavformat/id3v2.c` `read_uslt`/`ff_id3v2_read`]。
- **WAV**：`id3 ` 或 `ID3 ` chunk（惯例放在 `data` 之后）[F：`ff/libavformat/wavdec.c` `wav_read_header` 的 `MKTAG('I','D','3',' ')`/`MKTAG('i','d','3',' ')` 分支]。FFmpeg 先读进 `s->internal->id3v2_meta`，`avformat_open_input` 在 demuxer `read_header` 之后**仅当 `s->metadata` 仍为空**才把它提升为 `s->metadata`，否则 `Discarding ID3 tags because more suitable tags were found` [F：`ff/libavformat/utils.c` `avformat_open_input`——按代码阅读，未实跑]。即：带 `LIST/INFO` 的 WAV 可能整份丢弃 `id3 ` chunk 的 USLT。
- **FFmpeg 的 ID3v2 解析边界**：只识别 4 字符 `USLT`（v2.2 的 3 字符 `ULT` 不匹配 `memcmp(tag,"USLT",4)`，也不在任何 v2.2 转换表中）；`decode_str` 支持 0x00–0x03 编码；**没有 SYLT**（`grep -n SYLT ff/libavformat/id3v2.c` 零命中）[F]。
- **仓库原生读取器**：`AIFFExtractor::init` 的 chunk 循环遍历所有 chunk、未知 chunk 以 `offset += chunkSize` 跳过并对奇数长度补 1 字节 padding（`#521` 已修）→ 加 `ID3 ` 分支的落点现成 [F：`sdk/extractor/aiff/AIFFExtractor.cpp` `AIFFExtractor::init`]。`WAVExtractor::init` 的循环遇到 `data` 就 `return parseDataChunk(...)`，**其后的 chunk 永远看不到**，且未处理奇数 chunk 的 padding [F：`sdk/extractor/wav/WAVExtractor.cpp` `WAVExtractor::init`]。

### 1.8 汇总

| 容器 | 标签 / 键 | 编码 | 多语言 / 多值 | 带时间轴 | 在 FFmpeg 4.4.4 的落点 |
|---|---|---|---|---|---|
| mp3 | ID3v2 `USLT`/`SYLT`（v2.2 `ULT`/`SLT`） | 0x00–0x03（v2.3 仅 0x00/0x01） | 多帧，键 =(lang, 描述) | **有**（仅 SYLT/SLT） | 本仓不走 ffmpeg；ffmpeg 本身只支持 `USLT` 不支持 `SYLT` |
| flac | `VORBIS_COMMENT` 的 `LYRICS`（惯例） | UTF-8 | 重复键 `;` 连接 | 无 | 本仓不走 ffmpeg；ffmpeg flacdec 亦用 `ff_vorbis_comment` |
| ogg (vorbis) | `\x03vorbis` 内 `LYRICS`（惯例） | UTF-8 | 同上 | 无 | 本仓不走 ffmpeg |
| opus | `OpusTags` 内 `LYRICS`（惯例） | UTF-8 | 同上 | 无 | `AVStream.metadata` |
| m4a/mp4 | `ilst` `©lyr` | UTF-8（type 1）原样；type 2 UTF-16 未转码 | ilst 无语言（legacy `udta` 才有 `lyrics-<lang>`）；重复覆盖 | 无 | `AVFormatContext.metadata["lyrics"]` |
| asf/wma | `WM/Lyrics`（+ `ID3` 属性内 USLT） | UTF-16LE → UTF-8 | 无专门多语言机制；重复覆盖 | 无 | `AVFormatContext.metadata["WM/Lyrics"]` |
| ape | APEv2 `Lyrics` | 文本 item（约定 UTF-8） | 重复键覆盖 | 无 | `AVFormatContext.metadata[<原键>]` |
| mkv/mka | Tags `SimpleTag`（`LYRICS` 惯例） | UTF-8 | `-<lang>` 后缀 | 无 | `AVFormatContext.metadata` 或 `AVStream.metadata`（按 target） |
| aiff/aif | `ID3 ` chunk 内 ID3v2 | 同 ID3v2 | 同 USLT | 可（同 ID3v2） | `AVFormatContext.metadata["lyrics-…"]` |
| wav | `id3 `/`ID3 ` chunk 内 ID3v2 | 同 ID3v2 | 同 USLT | 可 | `internal->id3v2_meta`（可能被丢弃） |

---

## 2. 现有读取入口与三方库可复用面

`ExtractorHelper`（`sdk/extractor/ExtractorHelper.hpp`）没有元数据出口——只有 `getAudioSpec()`/`getAudioCodecID()`/`getCodecExtraData()`/`getBitRate()`；探测在 `MusicPlayList::probeMusicFile`（`sdk/MusicPlayList.cpp`）构造提取器后只把 `spec`（含 `durationMs`）带走 [F]。

| 格式 | 现用提取器入口（路径 + 符号） | 现状是否读元数据 | 可复用面（路径 + 符号） |
|---|---|---|---|
| `.mp3` | 原生 `MP3Extractor` 构造 → `parseItunesGaplessInfo`：`ID3 id3(source, true)` + `ID3::Iterator(id3,"COM"/"COMM")` | 只读 COMM 的 `iTunSMPB`（仅日志）；`getAlbumArt` 零调用 | 自带 `ID3::Iterator(…, id)` + `getData()` 可取任意 USLT/SYLT/ULT/SLT 原始 payload；解码需补 UTF-16 |
| `.flac` | 原生 `FLACExtractor::init` 块循环（已算出 `VORBIS_COMMENT` 块的 offset/size，只 `LOGD`） | 仅 `STREAMINFO` | 在块循环内按 payload 起始读一块即可；播放期 `FLACDecode::metadata_callback`（`sdk/audio/decode/FLACDecode.cpp`）由 libFLAC 喂所有元数据块、现只认 `STREAMINFO`；libFLAC 结构体 `FLAC__StreamMetadata_VorbisComment` |
| `.ogg` | 原生 `OGGExtractor::init` 逐页只取首包签名与末页 granule | 无 | 播放期 `VorbisDecode`（`sdk/audio/decode/VorbisDecode.cpp`）`ov_open_callbacks` 后可 `ov_comment()`（`sdk/3rdparty/vorbis-1.3.7/include/vorbis/vorbisfile.h`）；扫描期需自取第 2 个 packet 并按 lacing 跨页拼 |
| `.m4a` | avformat：`M4AExtractor::initWithFFmpegDemux` → `M4APacketReader scanner` → `M4APacketReader::open`（`sdk/extractor/m4a/M4APacketReader.cpp`，`m_fmt` 即 `AVFormatContext`） | 无（只用 `streamInfo`） | `open()` 成功且 `find_stream_info` 之后 `av_dict_get(m_fmt->metadata, "lyrics", nullptr, 0)` |
| `.asf`/`.wma` | 主路径 `ASFExtractor::initWithFFmpegDemux` → `ASFPacketReader scanner`（`sdk/extractor/asf/ASFExtractor.cpp`）；回退 `ASFExtractor::init` + `parseHeaderObject`（手写） | 无 | 主路径 `av_dict_get(m_fmt->metadata, "WM/Lyrics", nullptr, 0)`；回退路径手写解析**不读内容描述对象**，要支持得另加 |
| `.ape` | avformat：`APEExtractor::initWithFFmpegDemux` → `APEPacketReader scanner`（`sdk/extractor/ape/APEExtractor.cpp`） | 无 | 同 m4a，`av_dict_get` 大小写不敏感，一次查 `Lyrics` 即可 |
| `.mkv`/`.mka`（及 `.opus`/`.au`/`.w64`/`.nsp`/`.amr`） | avformat：`MKVExtractor::initWithFFmpegDemux` → `MKVPacketReader scanner`（`sdk/extractor/mkv/MKVExtractor.cpp`） | 无 | 需同时查 `m_fmt->metadata` 与 `m_fmt->streams[m_audioIndex]->metadata`（Matroska 目标路由、Opus 注释都在 stream 侧）；键名不定，需遍历（`av_dict_get(d, "", t, AV_DICT_IGNORE_SUFFIX)`） |
| `.aiff`/`.aif` | 原生 `AIFFExtractor::init` chunk 循环 | 仅 `FORM`/`COMM`/`SSND` | 循环结构现成（含奇偶 padding），加 `ID3 ` 分支后把 chunk 读入内存交 `ID3(const uint8_t*, size_t)` |
| `.wav` | 原生 `WAVExtractor::init` chunk 循环 | 仅 `fmt `/`data` | 需先改「遇 `data` 即 return」才能看到尾部 `id3 ` chunk；同样可交内存 `ID3` |

- `open()` 里 `avformat_open_input` 用自定义 `AVIOContext`（`avio_alloc_context` + `AVFMT_FLAG_CUSTOM_IO`）并装取消回调；上述四处 packet reader 结构一致 [F]。
- 无 TagLib、无 mutagen、无 ffmpeg/ffprobe 可执行；python 3.13 可用但 `import mutagen` 失败 [F]。

---

## 3. `SYLT` 细节与到 `LyricLine` 的映射

**规范原文要点**（ID3v2.4.0-frames，经 id3.org 正文镜像核对）[F]：
- 头：`Text encoding` → `Language`(3) → `Time stamp format` → `Content type` → `Content descriptor`（终止串）。
- `Time stamp format`：`$01` = 以 **MPEG 帧**为单位的 32 位绝对时间；`$02` = 以**毫秒**为单位的 32 位绝对时间。
- `Content type`：`$00` other、`$01` lyrics、`$02` text transcription、`$03` movement/part 名、`$04` events、`$05` chord、`$06` trivia/弹幕类信息、`$07` URL、`$08` 图片 URL。
- 帧体 = 重复的 `[终止文本串][$00 终止符][时间戳]`。规范原文：「Each syllable (or whatever size of text is considered to be convenient by the encoder) is a null terminated string followed by a time stamp」——**粒度是音节或编码器自定的块，不保证是整行**。
- 时间戳为 0 或整条省略表示位于文件开头；时间戳「应」按时间升序；文本编码字节同时管描述符与每个条目串。
- 多个 SYLT 帧可共存，同一 (language, descriptor) 只能一个。
- 与 USLT 的关系：规范称 SYLT「是另一种把歌词放进文件的方式……这一次与音频同步」；**两者独立**，没有要求 SYLT 必须配一份 USLT，也没有要求条目拼起来等于 USLT 文本 [F：规范原文；I：两者的文本不必逐字节一致]。

**映射到 `LyricLine{ qint64 timeMs; QString text; }`（`app/lyrics.h`；`timeMs < 0` 表示无时间标签）会丢的信息**：
1. **粒度**：`LyricLine` 只有整行，没有音节/块的时间戳；要么把同句音节并成一行（丢内部 sync 点），要么一音节一行（违背单行呈现）[F+I]。
2. **时基**：`$01` 帧计数要换算毫秒，依赖 MP3 帧头（本仓已有 `mp3::parseFrameHeader` 的 `FrameInfo.samplesPerFrame`/`sampleRate`，`sdk/extractor/mp3/MP3FrameReader.h`/`.cpp`）；`$02` 直接是毫秒 [F]。
3. **content type**：`LyricLine` 无法表达「这是和弦/事件/URL」→ 非 `$01`/`$02` 的 SYLT 不筛掉就会被当歌词显示 [F+I]。
4. **language / descriptor**：不进 `LyricLine`；多语言 SYLT 必须选一帧，选择口径无处表达 [F]。
5. **编码**：同 USLT；本仓自带解码只覆盖 0x00/0x03 [F]。
6. **文本内换行**：content type `$03`–`$04` 规范要求每条目后跟换行；`$01` 未要求，条目串内可含 `\n`，合并成行时要处理 [F：规范原文]。

---

## 4. 常见嵌入内容形态

- [F] 规范允许 USLT 是任意文本并可含换行；原文明确它承载「歌词，或对其他发声的文本转写」→ 存在**非歌词**内容。SYLT 的 content type 0x00/0x03–0x08 同样可以不是歌词。
- [F] Vorbis comment 的值为任意 UTF-8；FFmpeg 路径下空值条目被直接丢弃，重复键以 `;` 连接（见 §1.2）。
- [I] 业界工具常把**整份 LRC 文本**（带 `[mm:ss.xx]`）或纯文本写进 `USLT` / `LYRICS` / `©lyr` / `WM/Lyrics` / `Lyrics`；「LRC 还是纯文本」取决于写入软件（foobar2000、各种歌词插件、在线音乐客户端），**无本仓一手样本可证**。
- [I] 若内嵌文本本身是 LRC：现有 `parseLrc`（`app/lyrics.cpp`，规格 §8.12 口径）可直接吃——`[mm:ss.xx]` 成时间行；`[ti:]`/`[ar:]` 等非时间方括号组整行忽略；全无时间标签则按纯文本逐行（`timed == false`）。若内嵌是纯文本，亦自然落 `timed == false`。
- [I] 空串、仅空白、仅换行、只有 `[ti:]` 等元数据行的值都可能出现；读取侧需把空/仅空白当「无歌词」，不得当成 `Lines` 档。

---

## 5. 基线样本约束与低成本夹具

**基线现状** [F，`f59a85563`，对 `git ls-files music` 逐文件字节探测]：
- `music/` 受控文件 **27** 个（票面的 21 是 2026-12-11 时点数；27 个中 26 个的扩展名已注册，仅 `music-wwsig.wsig` 未注册）。
- **无一含歌词 tag**：`mp3` 3 首仅 ID3v2.4 `TSSE`/填充（无 `USLT`/`SYLT`/`ULT`/`SLT` 字节）；`小镇姑娘-陶喆.flac` 的 `VORBIS_COMMENT` 只有 `encoder`；`music-alac.m4a` `ilst` 只有 `©too`，`摇滚乐_Freesound.m4a` 只有 `----`(iTunSMPB)；`十七岁-陶喆.96.wma` 有 `WM/` 属性但无 `WM/Lyrics`；`Ringtones-耳聆网.ogg` 只有 `TITLE`；`music-opus.opus` 只有 `ENCODER`/`ENCODER_OPTIONS`；`music-mkv.mkv`/`music-mka.mka` 无 `Tags`；`music-ape.ape` 无 `APETAGEX`；`aiff`/`wav` 无 ID3 chunk。
- 本地未入库的 `music/samples/`（由未受控的 `scripts/fetch_samples.py` 下载、只被 main 工作树未提交的 `.gitignore` 改动忽略）含 `flac/ogg/m4a_samplelib_15s-tags.*`、`mp3_samplelib_15s-id3v1/id3v2.mp3`、`mkv_fixtures_no-tags.mkv` 等，**同样无歌词 tag**。

**约束** [F]：
- `sdk_media_smoke`（`sdk/test/TestSdkSuite.cpp` `test_media_smoke`）默认递归 `../../music`，对**每个**文件要求：可开、`createExtractor` 非空、`initCheck()==OK`、可解码且字节数 > 0。⇒ 放入 `music/` 的任何夹具必须是**可完整解码的合法音频**；直接放 `.lrc` 或畸形容器会让它红。文件数不设上限（该测试无计数断言）。
- 不新增 ctest 目标（ADR 0017；现 15 个）。断言需挂在既有目标：`sdk_extractor_spec_tests`、`sdk_extractor_iso_tests`、`sdk_unit_tests`、`sdk_media_smoke`、`sdk_app_ui_tests` 等。
- `RealMediaFixture`（`sdk/test/fixtures/RealMediaFixture.hpp`）按 `SB_MEDIA_DIR` 或相对路径找 `music/`。

**造样本的现成积木** [F]：
- 内存字节：`ID3(const uint8_t*, size_t)`（`ID3.h`）；`test_bad_input.cpp` 的 `makeId3Header(bodySize)`、`wrapWithId3(audio, header, bodyBytes)`、`TempFileSet`；`sdk/test/fixtures/SyntheticWav.hpp` `makeWavBytes`、`SyntheticAiff.hpp` `synthetic_aiff`（逐字节自造 WAV/AIFF）；`TempMediaDir` 写临时文件。
- **mp3**：在任一合法 mp3 音频前拼自造 ID3v2（含 USLT 或 SYLT 帧），`ID3` 的 syncsafe 长度按体长写 → 改动只在文件头 [I]。
- **flac**：需重写元数据块链（插/改 `VORBIS_COMMENT` 块并调 `STREAMINFO` 的 isLast 位）；可行但要在测试里按块重排 [I]。
- **wav/aiff**：`SyntheticWav`/`SyntheticAiff` 已能造合法容器，加 ID3 chunk 并更新 RIFF/FORM 总长即可 [I]。
- **m4a/mkv/asf/ape**：需改容器结构（moov 各层 size 链、EBML 元素、ASF 头对象计数与文件大小、APEv2 footer），无现成生成器；m4a 的 `ilst` 追加相对可控 [I]。
- 系统侧：python 3.13 可手写上述字节（无 mutagen）；**无** ffmpeg/ffprobe CLI（vendored 只编库，`CONFIG_FFMPEG/FFPROBE 0`）[F]。

---

## 6. 未确证 / 未实测

- 真实曲库里 USLT/LYRICS/©lyr 值是 LRC 还是纯文本、空值出现率——需语料统计，本次零网络、无样本。
- 未找到任何带 `SYLT` 的真实样本；§3 的判定全部来自规范原文，未实跑解析。
- ID3v2.2 `ULT`/`SLT` 的字段布局未从 v2.2 规范正文逐字核对（只确认帧名）。
- `avformat_open_input` 对「WAV 同时有 LIST/INFO 与 `id3 ` chunk」时丢弃 ID3 的行为是读 `ff/libavformat/utils.c` 代码所得，未实跑。
- libFLAC 在本仓 `FLACDecode` 配置下把 `VORBIS_COMMENT` 送入 `metadata_callback` 的具体时机（解码开始后）未实跑观测。
- Matroska 标签在 `TagDefault=0` 且无语言时的具体落键（代码显示只在 `def || !lang` 时写裸键）。

---

## 7. 每格式工程量级与风险排行（事实 + 估算，不裁定）

> 估算前提：读取点放在 `probeMusicFile` 的提取器 init 期（与 `durationMs` 同批），不改容器解码路径；「量级」只指**读取与解析**代码量（S ≈ 几十行、M ≈ 百行级、L ≈ 另需独立解析器或跨层改动）。事实列给依据，量级/风险是 [I]。

| 排名 | 格式 / 能力 | 事实依据（§1–2） | 量级 [I] | 风险 [I] |
|---|---|---|---|---|
| 1 | `.flac` 读 `LYRICS` | 块循环已到 `VORBIS_COMMENT` 且已知块长；payload 是唯一确定的 `KEY=value` 列表；可顺带与 ogg 共用解析器 | S–M | 低：键名惯例、无时间轴；重复键需定连接/取首口径 |
| 2 | `.m4a` 读 `lyrics` | avformat 扫描器已开；ffmpeg 已把 `©lyr` 映射成 `lyrics` | S | 低–中：重复 `©lyr` 后写覆盖；legacy `udta` 才出现 `lyrics-<lang>`；依赖 ffmpeg 解析 |
| 3 | `.ape` 读 `Lyrics` | avformat 扫描器已开；APEv2 文本项入 dict | S | 中：素材稀少（`music-ape.ape` 无 tag）；键大小写靠 `av_dict_get` 不敏感兜底 |
| 4 | `.asf`/`.wma` 读 `WM/Lyrics` | 主路径 avformat 可取；`WM/Lyrics` 不在重命名表 | S–M | 中：手写回退路径 `ASFExtractor::init` 读不到（要么另写、要么回退时无歌词）；UTF-16LE 由 ffmpeg 转换 |
| 5 | `.mkv`/`.mka`/`.opus` 读 Tags/注释 | avformat 可取；但键名无标准、落点分 `AVFormatContext`/`AVStream` 两处、可带 `-<lang>` | S–M | 中–高：命中率取决于写入方键名；需遍历 + 键名集合约定；命中哪些「扩展共用 `MKVExtractor`」面也要一并定 |
| 6 | `.ogg`(vorbis) 读 LYRICS | 原生 `OGGExtractor` 只取首包；注释包在第 2 packet 且可能跨页 | M | 中：需按 lacing 重组 packet；与 `.opus`（走 avformat）成为同容器两套实现 |
| 7 | `.mp3` 读 `USLT`/`ULT`（纯文本/LRC） | `ID3::Iterator` 可定位并给 payload；但 UTF-16 解码缺、v2.2 帧名不同、多帧按 (lang, 描述) 区分 | M | 中：编码覆盖（0x01/0x02 常见）、v2.2、多帧取舍；3 MiB tag 上限 |
| 8 | `.aiff`/`.wav` 读 `ID3 ` chunk | AIFF 循环现成；WAV 遇 `data` 即返回需改；可复用 `ID3` 内存构造 | M–L | 中：WAV 循环改动触及既有解析路径；chunk 长度上限与 padding |
| 9 | `.mp3`（及 aiff/wav ID3 chunk）读 `SYLT` | 无任何三方解析器（vendored ffmpeg 4.4.4 无 SYLT、无 TagLib）；规范含两种时基、音节粒度、9 种 content type、编码/终止符规则 | L | 高：帧数→毫秒需 MP3 帧头；粒度合并规则无先例；`LyricLine` 表达不了 content type/语言/粒度；无真实样本 |

- 跨格式共性成本（不随格式变）[I]：SDK 侧 `ExtractorHelper` 无元数据接口、公开面只有 `TrackInfo{index,name,id}`（`sdk/include/soundbridge/player.h`）——「读到」之后如何送达 app 是另一个面（本图 #652 的交付票涵盖），不在上表量级内。
- 可共用件 [F+I]：一份 VorbisComment payload 解析可同时服务 flac 与 ogg；一份 USLT/SYLT(ID3v2) 解析可同时服务 mp3 与 aiff/wav 的 ID3 chunk；avformat 四路径（m4a/ape/asf/mkv）的取值逻辑同构，差别只在键名与 metadata/stream metadata 的落点。
