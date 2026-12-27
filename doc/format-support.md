# 格式支持清单

本文件是「受支持格式」的**人读版本**；机器可读的唯一真源是 `sdk/extractor/ExtractorHelper.hpp` 里的
`defaultExtractorMap` 与 `ExtractorFactory::registeredExtensions()`。两者由
`sdk/test/unit/test_extractor.cpp` 的「受支持格式清单与注册表一致」用例锁定——改清单必须同时改这两处，
否则测试会红。

**本文件只讲好文件。** 文件坏了该退化到什么程度、用什么判据、报什么码，全部在
[`doc/bad-input-spec.md`](bad-input-spec.md) 里，两份文档不共用容差也不互相引用判据：
本文件的容差回答「这份素材的标称时长可不可信」，那份的容差回答「这个坏文件应该解出多少」。

判定标准（来源：[#20](https://github.com/wt159/SoundBridge/issues/20)）：

> **受支持 = 能解出与标称时长一致的 PCM，且被覆盖度断言覆盖。**
> 注册表里注册了不等于支持，枚举里有更不等于支持。

## 受支持

| 扩展名 | 提取器 | 解码路径 | spec 完整性 | 覆盖度断言 | 备注 |
|---|---|---|---|---|---|
| `.wav` | `WAVExtractor` | 项目自实现，PCM 直通 | 完整 | **有** | 兼容 `.w64` 之前先按不支持处理（2026-12-12 起 `.w64` 已作为独立扩展名支持，见 `.w64` 行；本条只描述 `.wav` 在 `WAVExtractor` 上的口径） |
| `.aiff` | `AIFFExtractor` | 项目自实现 | 完整 | **有** | |
| `.aif` | `AIFFExtractor` | 同上（同一容器，别名扩展名） | 完整 | **有** | 2026-12-12 起注册（[#518](https://github.com/wt159/SoundBridge/issues/518)）：此前扫描白名单里没有它，真实 `.aif` 在播放列表里不可见。素材 `music-aif.aif` 自带一个奇数长度 `FLLR` 未知块，兼作「跳过未知 chunk + 奇偶 padding」的回归样本 |
| `.mp3` | `MP3Extractor` | ffmpeg + mp3 parser | **部分未知**：`format`/`bytesPerSample`=0 | **有** | 解码输出为 fltp（4 B/采样），真实格式由首帧回填 |
| `.aac` | `AACExtractor` | ffmpeg + adts parser | 完整 | **有** | |
| `.flac` | `FLACExtractor` | libFLAC 直解（不经 ffmpeg parser） | 完整 | **有** | 帧边界与 EOS 由 libFLAC 给出，不受分包策略影响 |
| `.ogg` | `OGGExtractor` | libvorbis 直解 | **部分未知**：`format`/`bytesPerSample`=0 | **有** | `durationMs` 由末页 granule 推导（#15） |
| `.m4a` | `M4AExtractor` | ffmpeg demux + 分包 | 完整 | **有** | 两份素材：AAC 与 ALAC。ALAC 无 parser，边界只能由提取器给，已实测（`music-alac.m4a`） |
| `.asf` | `ASFExtractor` | ffmpeg demux + 分包 | 完整 | **有** | 另有自研解析兜底路径，同样按数据包切片 |
| `.wma` | `ASFExtractor` | 同上（无嗅探注册） | 完整 | **有** | |
| `.ape` | `APEExtractor` | ffmpeg demux + 分包 | 完整 | **有**（含流式路径） | 2026-11 修复只解首帧的问题（`50b538f0c`） |
| `.mkv` | `MKVExtractor` | ffmpeg demux + 分包 | 完整 | **有** | 仓库内 `music-mkv.mkv` 的容器时长字段是错的（把采样数当毫秒），**故意保留**作为「不轻信容器声明」的回归样本 |
| `.mka` | `MKVExtractor` | ffmpeg demux + 分包 | 完整 | **有** | 2026-12-12 起注册（[#523](https://github.com/wt159/SoundBridge/issues/523)）：与 `.mkv` 同一个 demuxer（`matroska,webm` 的 extensions 含 `mka`），零新读取代码 |
| `.au` | `MKVExtractor` | 同上 | 完整 | **有** | 2026-12-12 起注册（[#523](https://github.com/wt159/SoundBridge/issues/523)）：Sun/NeXT `.au`，ffmpeg `au` demuxer，PCM（仓库素材为 `pcm_s16be` / 16 kHz / 单声道 / 24.87 s） |
| `.w64` | `MKVExtractor` | 同上 | 完整 | **有** | 2026-12-12 起注册（[#523](https://github.com/wt159/SoundBridge/issues/523)）：Wave64 / Sony Wave64。**注意它与 RIFF 的两条差异**——chunk size 字段**含 24 字节头**、且必须是 8 的倍数（靠补零，不靠 1 字节 padding）；仓库原素材两条都违反，已重包且保留原 PCM 负载。**判死点已二分定位**：只有 `fmt ` size=44 是致命的——ffmpeg 的 w64 解析读 18 字节 `ff_wave_format` 后按 `size − 40` 跳过余量（即它假定 payload ≥ 24），44 只留 20 字节，跳过 4 字节后正好落在 `data` GUID 的中间，GUID 不匹配 ⇒ 无音频流 ⇒ `End of file`；riff size 与 data size 的违规**不触发**该错误（单独修任一处仍失败），但仍违反规范，故一并修正 |
| `.nsp` | `MKVExtractor` | 同上 | 完整 | **有** | 2026-12-12 起注册（[#523](https://github.com/wt159/SoundBridge/issues/523)）：CSL NSP（`FORM` + `DS16`）。ffmpeg 4.4.4 **有** `nsp` demuxer；此前「无 demuxer」的记载是错的 |
| `.amr` | `MKVExtractor` | ffmpeg demux + 分包 | **部分未知**：`format`/`bytesPerSample`=0 | **有** | 2026-12-13 起注册（[#527](https://github.com/wt159/SoundBridge/issues/527)）：AMR-NB **裸流**（`#!AMR\n` 魔数、无容器头），ffmpeg `amr` demuxer + 原生 `amrnb` 解码器。素材 `music-amr.amr`（8 kHz / 单声道 / 12.2 kbps / 5.68 s，来自 fate-suite `amrnb/12.2k.amr`），`declared 5680ms / measured 5680ms`。**注意库内另有一份 `小镇姑娘-陶喆.96.amr`，它是 ASF/WMA 改名**（头 `3026b275…`），现在由 avformat 按**内容**解复用成 WMA 播放——扩展名在这类文件上只是文件名的一部分，不是格式承诺。**AMR-WB 未纳入**：fate-suite `amrwb/*.awb` 实测是 3GP 容器（`ftyp3gp4`）而非裸 `.awb`，扩展名与内容不符，等真实样本再说 |
| `.opus` | `MKVExtractor` | ffmpeg demux + 分包（**不用 ffmpeg 的 opus parser**） | **部分未知**：`format`/`bytesPerSample`=0 | **有** | 2026-12-13 起注册（[#527](https://github.com/wt159/SoundBridge/issues/527)）：Ogg 容器里的 Opus，解复用给出 48 kHz / 2ch。素材 `music-opus.opus`（0.807 s，来自 fate-suite `ogg/intro-partial.opus`），`declared 807ms / measured 812ms`。**特意不走 `OGGExtractor`**：那条路只服务 libvorbisfile / libFLAC 两条原生解码分支，且 OGG 提取器没有包工厂（`packetCount()` 落到基类默认 0），Opus 会在解码线程末尾落到 `decode failed`。**ffmpeg 的 opus parser 对完整包一包都不吐**（实测 41 包 / 9338 B 整块喂入，`av_parser_parse2` 全部消耗、输出 0 包 ⇒ 解出 0 帧），`AudioDecode` 已按 codec 跳过 parser |

最后四行的「提取器」列写 `MKVExtractor` 是**复用的类名**，不表示容器是 Matroska：
（2026-12-13 起为**六行**：`.amr` / `.opus` 同样复用这个类，理由相同——`#!AMR\n` 裸流与 Ogg 都由
demuxer 按内容判定。）
`MKVPacketReader` 用 `avformat_open_input(..., nullptr, ...)` 做内容探测、用
`av_find_best_stream(AVMEDIA_TYPE_AUDIO)` 选流，所以这个类事实上是**通用 avformat 音频读取器**，
容器只是 demuxer 的选择结果。`MKVExtractor::sniff` 是另一件事：它只认 EBML 头
（`1A 45 DF A3`），因此只在 `.mkv` 的注册项上挂 sniffer；扩展名命中注册表时不校验 sniff。

### 位深：24-bit 的承载约定（2026-12-12，[#520](https://github.com/wt159/SoundBridge/issues/520)）

上表的「受支持」按**容器**登记，位深是另一个维度。24-bit（PCM24）是受支持的，但它在链路上的形态值得写死，否则下一次审计会把它当成缺口：

- **提取器层是 3 字节紧凑打包**：`bitsPerSample = 24` / `bytesPerSample = 3` / `format = AudioFormatS24`（`getAudioFormatByBitPreSample(24)`）。包层的字节账、时长换算、seek 的字节↔毫秒对应全部按 3 字节算，**不要**为了「方便」改成 4 字节。
- **大端容器逐包换序**：AIFF 的 `AudioBuffer2HostEndian` 有 `== 2 / 3 / 4 / 8` 四个分支，24-bit 走 `== 3`（逐样本首末字节互换）。修好前没有这个分支，大端样本原样交出。
- **重采样输入侧按 S32 承载**：swr 没有 24 位输入格式，`AudioSpec2AudioResampleSpec` 把 `AudioFormatS24` 映射到 `AV_SAMPLE_FMT_S32`，`AudioResample::Impl` 在把调用方的 3 字节打包拷进自己的 S32 缓冲时**左移 8 位**（等值扩宽，不是量化/抖动）。样本数必须按调用方的帧宽（3×声道）算，用 swr 的 4 字节宽度做除数会只交出四分之三的样本。
- **设备侧不用动**：设备规格固定 `AUDIO_S16SYS`，`applyGainRamp` 作用于**设备格式**的 ring 输出（`MusicPlayer.cpp:912` 传的是 `m_devSpec.format`），24-bit 永远到不了增益环节——#520 普查里「增益也缺 S24」那一条只对「设备本身就是 24-bit」成立，而设备不是。
- **两种素材路径不可互相替代**：覆盖度矩阵（`AudioDecodeProcess`）只证明「24-bit 提取 + 时长推导」；「24-bit 能播」由 `sdk/test/unit/test_stream_decoder.cpp` 的 `24-bit source is resampled to the device format instead of failing at start` 锁（`start()` 必须成功 + 产出字节量在下界之上）。`MediaSmoke` 走的是 `AudioDecodeProcess`，**不碰 `AudioResample` 与设备，绿了也不算可播**。

> **2026-12-17 #585 注记**：WAV 的 `WAVE_FORMAT_IEEE_FLOAT` 仅支持 32-bit；64-bit double **明确不支持并拒绝**（非扩展格式与 `WAVE_FORMAT_EXTENSIBLE` 子格式走同一份位深白名单，两个入口都返回 `ERROR_UNSUPPORTED`；用例 `test_extractor_isolated.cpp`「WAV 64-bit IEEE float is rejected (plain and WAVE_FORMAT_EXTENSIBLE)」）。

### chunk 对齐：已知块也要补 padding（2026-12-12，[#521](https://github.com/wt159/SoundBridge/issues/521)）

AIFF/AIFC 的 chunk 一律在**偶字节边界**上对齐：`chunkSize` 为奇数时，其后还有 1 字节 padding，而 padding **不计入** `chunkSize`。这条与 chunk 是否被识别无关，但曾经的实现只在**未知块**分支里补，于是「尾部带 padding 的已知块」把解析器带偏：

- **判死机制**：`SSND` 的 `chunkSize = 8 + 数据字节`，24-bit 单声道配奇数帧即为奇数。少补这 1 字节时 `offset` 停在最后一个 padding 字节上，下一轮把它当 chunk 头读、`readAt` 不足 8 字节 ⇒ `m_validFormat = false` ⇒ `createExtractor` 返回空。上层只能报「文件损坏」——文件其实是好的。
- **现场来源**：TagLib `tests/data/noise.aif`（1ch / 24-bit / 44.1 kHz / 101 帧；`FLLR` 4034 偶 + `SSND` 311 奇，文件 4400 B）。它同时是「`FLLR` 与 24-bit 与奇数长度共存」的唯一真实样本，**未入库**（许可与体积，见 #521 收口评论）；库里等价形状由 `music-aif-24bit.aif` 承担。
- **FORM 是唯一例外**：它的 payload 就是后续所有 chunk，按 `chunkSize` 奇偶补字节会直接把头读歪。上游有的写入器把 `formSize` 写成「body − 1」（TagLib 那份 4391 vs 4392，没算尾部 padding），解析器不读 `formSize`，所以两种写法都吃得下。
- **判据落点**：`test_extractor_isolated.cpp` 的 `AIFF odd-sized SSND consumes its trailing pad byte`（合成素材复刻 4400 B 布局并断言长度）+ 覆盖度矩阵的 `music-aif-24bit.aif` 一行；变异「删掉统一 padding 规则」与「去掉 FORM 例外」各自红一次。

## 覆盖度基线（来源 [#16](https://github.com/wt159/SoundBridge/issues/16)）

用例在 `sdk/test/unit/test_media_coverage.cpp` 的 `MediaCoverage` 套件里：20 份素材覆盖上表 16 个
扩展名，随 `ctest -R sdk_unit_tests` 运行，净耗时约 2.5 秒。

> **矩阵在 2026-12-12 又加过四行**（[#523](https://github.com/wt159/SoundBridge/issues/523)）：`.mka` /
> `.au` / `.w64` / `.nsp`，各配一份素材（`music-mka.mka` 由 `music-mkv.mkv` 另存；`music-w64.w64`
> 重写了三处尺寸字段、PCM 负载未动）。所以后文「15 份 / 11 个扩展名」「16 份 / 12 个」以及
> `15 行 declared / measured` 这类实测记录全是**更早时点值**，原样保留、不回改；复核时按 20 行重跑。
>
> **矩阵在 2026-12-12 加过一行**（[#518](https://github.com/wt159/SoundBridge/issues/518)）：`.aif` 与
> `music-aif.aif`（2 s / 16 kHz / 单声道，由 `music.wav` 截 2 s 转大端 PCM 并插入 `FLLR` 4033 B 生成）。
> 下表与后文里「15 份 / 11 个扩展名」的实测记录都是 **#518 之前**的时点值，原样保留、不回改；
> 需要复核容差与偏差时，按 16 行重跑 `-ts=MediaCoverage -s`，新增那一行的读数单独看。
>
> **矩阵在 2026-12-12 再加过一行**（[#520](https://github.com/wt159/SoundBridge/issues/520)）：
> `music-s24.wav`（2 s / 16 kHz / 单声道 / **24-bit**，3 B/采样，方波由合成器写出）。它不新增扩展名，
> 只加 **1 行**——现为 **21 行 / 16 个扩展名**。上一段的「20 行」以及后文所有「15 行 / 16 行」都是
> 更早时点值，原样保留；复核按 21 行重跑。这一行证明的是「24-bit 提取 + 时长推导」
> （`declared 2000ms / measured 2000ms`），**不证明可播**——见上文「位深」一节的最后一条。
>
> **矩阵在 2026-12-12 再加过一行**（[#521](https://github.com/wt159/SoundBridge/issues/521)）：
> `music-aif-24bit.aif`（1 s / 44.1 kHz / 单声道 / **24-bit**，44101 帧 ⇒ `SSND` 132311 为奇数、
> 尾部带 1 字节 padding；形状照 TagLib `noise.aif` 实测布局复刻，含 `FLLR` 4034）。它不新增扩展名，
> 只加 **1 行**——现为 **22 行 / 16 个扩展名**。这一行的价值不在位深（那由 `music-s24.wav` 盖住），
> 而在文件级地压住「已知块也要按奇偶补 padding」：修之前尾部带 padding 的 `SSND` 会让整份文件判
> NO_INIT。复核按 22 行重跑 `-ts=MediaCoverage -s`，更早的「20 行 / 21 行」都是时点值、原样保留。
>
> **矩阵在 2026-12-13 加过两行**（[#527](https://github.com/wt159/SoundBridge/issues/527)）：`.amr` 与
> `.opus`，各配一份真实素材（`music-amr.amr` 8 kHz 单声道 5.68 s；`music-opus.opus` 48 kHz 立体声
> 0.807 s，两份都取自 ffmpeg fate-suite，出处见上表）。它新增 **2 个扩展名**——现为
> **24 行 / 18 个扩展名**。两行的 `declared / measured` 是 **5680 / 5680ms** 与 **807 / 812ms**；
> `.opus` 那 5ms 差异来自容器 granule 与 `OpusHead` preskip（356 采样 ≈ 7.4ms）的口径差，
> 本项目的解码链没有应用 `skip_samples` 侧数据（首 7ms 是解码器预热），远在 150ms 绝对容差之内。
> 上一段的「22 行 / 16 个扩展名」是时点值，原样保留；复核按 24 行重跑。

**增量路径下的分工（2026-11-05，地图 #42 / #52）**：本节的 1% 双向容差只判「完好素材的标称时长可不可信」，
量测仪器仍是 `AudioDecodeProcess`（按 #47 改为遍历包工厂拼整段），15 行 `declared` / `measured` 数值
一字不动 —— 尤其 `.wma` 只剩 113ms 余量，再动时长推导会假红。边解边播的「内存不随音频长度增长」
「首播 / 欠流」判据用**另一套口径**（分配记账峰值 + 固定上界、稳态静音计数），落独立 suite，
与本节的 1% 容差及 `doc/bad-input-spec.md` 的 5pp 判据**三分不混用**。
完整规格见 [边解边播规格](streaming-playback-spec.md) 第 5、8 节。

**判据是双向的**——只有下界会漏报「重复解码」（#13 普查里 FLAC 重复 35× 仍判 PASS）：

```text
measuredMs = 解码 PCM 字节数 / (声道数 × 每采样字节) × 1000 / 采样率
tolerance  = max(declaredMs × 1%, 150ms)，且不超过 declaredMs × 25%
下界：防截断（APE 只解首帧 = 18%）
上界：防重复（35× 这类）
```

- 1% 是相对量；150ms 是绝对下限，覆盖帧/页量化误差（ogg 一页最多约 93ms、AAC 一帧 21ms）；
  25% 上限防止极短素材上的断言退化成「怎么都过」。
- **这套容差只对完好素材成立。** 矩阵里的 15 份都是完好文件，所以「短于标称」在这里是失败信号；
  换成一个**被截断的文件**，「短」就是正确行为，判据换成
  `expect = 截断字节比例 × 完好文件实测时长`、带宽 `±5pp`（见 `doc/bad-input-spec.md` 第 3 节）。
  两套数值不能互换：实测「字节比例 → 时长比例」最大偏 2.07 个百分点，沿用这里的 1% 会直接假红。
- 实测最大偏差是 `.wma` 的 +0.96%（259164 → 261642ms，+2478ms / 容差 2591ms，余量仅 113ms），
  其次是 `.asf` 的 −0.39%（34874 → 34737ms，−137ms / 容差 348ms）；其余 13 份为 0.00%。
  这是 2026-11-04 的基线：#22 把 `durationMs` 来源单点前移后，asf / wma 的 declared 分别
  +208ms / −2478ms，而 15 份的 measured 都没变。**1% 容差在 wma 上已用掉 95.6%**，
  别再按旧记录里的「5× 余量」估计；再动时长推导要盯这一行。
- **两侧数值一致**（2026-11-04 复核：CI run `41763075682` vs Windows 本地
  `UnitTests -ts=MediaCoverage -s`）：15 行 `declared/measured` 逐项相同、15/15 全绿，
  两项非零偏差如上。CI 的 `Report coverage matrix numbers` 步骤每次都用
  `-ts=MediaCoverage -s` 把这张表打进日志——换 runner、升 ffmpeg 后直接比日志，不必本地复现。
- **ALAC 分支已实测**（2026-11-03，`music-alac.m4a`，44.1kHz 立体声 12s）：`declared 12000ms /
  measured 12000ms`，零偏差。这条路径是 #17 决策里唯一没被素材打到的分支——ALAC 在 ffmpeg 里
  没有 parser，切包只能靠解复用边界；只解首包的话会得到约 93ms（ALAC 一帧 4096 采样），
  实测 12000ms 说明边界确实按包给全了。素材由 `小镇姑娘-陶喆.flac` 截 12s 无损转码而来。

**实测侧必须取「解码后的 spec」**（`AudioDecodeProcess::getDecodeSpec()`），不能取提取器 spec：
mp3/ogg 的提取器 `bytesPerSample` 是 0（会除零），而 aac/asf/mp3/wma 的解码输出是 fltp
（4 B/采样），按 2 B 换算会得到虚假的 2 倍——#19 的「mp3 2.03 倍」正是这么来的。

采样格式**取决于 codec，不取决于扩展名**：`.m4a` 下 AAC 解出 fltp（4 B/采样），ALAC 解出 s16
（2 B/采样）。所以任何按扩展名套字节数的换算都是错的，只能读解码后的 spec。

**没有白名单**。`durationMs == 0` 在受支持格式上是硬失败而不是跳过（#15 已让 11 个扩展名都能推导
时长）；缺素材同样计入失败，并在输出里打 `[SKIP]` 便于定位。新增格式时，
`every supported extension has a real-media coverage case` 会强制要求同时补一行素材——
「受支持」的定义就是「有覆盖度断言」，不接受登记了却没人测。

**测量路径**：矩阵走 `AudioDecodeProcess`（同步整段，唯一能给出解码后 spec 的路径）；生产流式路径
（`start()` → `threadFunc()`）由 `APE decode covers advertised duration` 用同一套容差守一条端到端。

## 不支持（明确摘除，别再注册回去）

| 扩展名 | 现状 | 原因 |
|---|---|---|
| `.amr` | 已从注册表与 `defaultExtractorMap` 摘除 | 此前被指向 `ASFExtractor`，对真实 AMR-NB/WB 只会静默解错。内容恰为 ASF/WMA 的文件仍可被魔法字节嗅探识别，那是内容嗅探而非扩展名支持 |
| `.opus` | 已从 `standardExtractors` 枚举与映射中删除 | 从未有过 `OpusExtractor`，也没有 Opus 解码器；`VorbisDecode` 不能顶替 |
| `.au` / `.nsp` / `.w64` / `.wsig` | 从未注册 | 素材或许可解，但补支持属于「扩格式面」，不在正确性基线范围内 |

> **2026-12-12 更正（同日的 [#523](https://github.com/wt159/SoundBridge/issues/523) 漏改）**：上面那一行如今只剩 `.wsig` 有效——`.au` / `.nsp` / `.w64` 在当天已注册并移入上方的「受支持」表（素材本就随仓库下发，这正是原文「素材或许可解」的由来；`.wsig` 则由 `test_extractor_isolated.cpp` 的确定性拒绝用例锁住）。这不是规格变更，而是同一提交内的**表格同步缺陷**（本文件「维护规则」第 1、2 条要求新增/摘除格式必须同步本表）。原文保留不回改，判定按本条；下一轮审计看到这一行请按「只剩 `.wsig`」读。

> **2026-12-13 更正（[#527](https://github.com/wt159/SoundBridge/issues/527)）**：上表**头两行已作废**——`.amr` 与 `.opus` 都在当天注册并移入「受支持」表。两行原文的**理由**也随实测改写：`.amr` 不再指向 `ASFExtractor`（改走通用 avformat 读取器），`.opus` 之所以长期不可用，不是「没有 Opus 解码器」（`avcodec` 有 `opus`），而是**没有包供给路径**——`OGGExtractor` 只有 libvorbisfile / libFLAC 两条原生分支、且无包工厂，`packetCount()` 落到基类默认 0 ⇒ 解码线程末尾 `decode failed`；ffmpeg 的 opus parser 又对完整包一包都不吐（见上表 `.opus` 行）。原文保留不回改，判定按本条。

> **2026-12-17 #585 注记**：`.wsig` 维持拒绝（`#519` 裁定、`#523` 落地用例；ffmpeg 4.4.4 无 `wsig` demuxer）。它是唯一未注册的扩展名：工厂注册表 19 / `defaultExtractorMap` 18 都不含它，素材 `music/music-wwsig.wsig` 已 tracked，确定性拒绝用例在 `sdk/test/unit/test_extractor_isolated.cpp`「wsig stays unsupported even with sniffing enabled」（素材缺失时 `skipCase`，当前实跑 1 例 5 断言全过）。上面 `.au / .nsp / .w64 / .wsig` 行与 2026-12-12 更正注原文保留不回改。

## spec 完整性约定（来源 [#21](https://github.com/wt159/SoundBridge/issues/21)）

`sampleRate` / `numChannel` 必须有效——契约是 `ExtractorFactory::createExtractor` 在出口校验，不合格直接返回 `nullptr`。
`format` / `bytesPerSample` 允许为 `Unknown` / 0：mp3、ogg 的容器不声明 PCM 采样格式，真实值由解码首帧回填。
**因此任何按 spec 算字节数或时长的代码都必须先处理这两个字段为 0 的情况**——不能直接拿来做除法或乘算。

**现状与这条契约有差**：`ExtractorFactory.cpp:143-149` 遇到不合格 spec 只打 `LOGW` 就放行，所以 aac 的
全零头能带着 `sr=96000 ch=0` 一路走到播放列表。这条差已在
[`doc/bad-input-spec.md`](bad-input-spec.md) 第 10 节列为实现项（#14，含给测试替身的 `allowEmptySpec` 逃生口）；
在那条修好之前，**不要**把「`createExtractor()` 非空」当成「文件可播」的证据。

## 维护规则

1. 新增格式 = 新提取器 + 注册 + 本表加行 + 更新一致性用例里的期望列表 + 覆盖度矩阵加一行素材，五件事一起做。
2. 摘除格式 = 删注册 + 删映射/枚举 + 本表移到「不支持」+ 同步用例。
3. `FileSearch` 以 `defaultExtractorMap` 作为扫描白名单，所以本表的增删会直接改变播放列表能看到什么。
4. **2026-11-11 补充**：URL 入口不改变「受支持格式」定义；清单类 URL（`.m3u8` / `.mpd`）不是受支持格式，也不注册提取器，见 [`doc/network-audio-source-spec.md`](network-audio-source-spec.md) §4。

## 真实容器提取器规格判据（D-1）

落点：`sdk/test/TestSdkSuite.cpp` 与 `sdk/test/fixtures/RealMediaFixture.hpp`（维持 #568 双轨：legacy `TestSdkSuite` 不接入 `SkipGuard`，素材/提取器未就绪直接经 `check` 判失败、进程返回非零；`RealMediaFixture::openOrSkip` 浅 helper 已删除）。本节仅记录 D-1 判据，既有覆盖矩阵与维护规则不变。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| 12 格式真实容器源与提取器必须实际打开，素材缺失不得假绿 | `TestSdkSuite`（目标 `sdk_extractor_spec_tests`，组 `extractor`） | `test_extractor_spec`（WAV/AIFF/FLAC/MP3/OGG/AAC/M4A/ASF/APE/MKV/WMA/AMR 12 块） | 每块 `check(opened && ext != nullptr, "ExtractorSpec <fmt> source/extractor opened")` 与 `check(ext && ext->initCheck() == sdk_utils::OK, ... initCheck)`（`initCheck` check 在条件块外，不恒真） | `RealMediaFixture::create` 4 参版函数体首行插入 `.flac` 分支 `source.reset(); extractor.reset(); return false;`（M1a）；或将 `SB_MEDIA_DIR` 指向空目录跑 `extractor` 组（M1b） |
| 12 格式 `initCheck` 与差异化字段判据全量保留、不削弱为统一三元组 | `TestSdkSuite`（目标 `sdk_extractor_spec_tests`，组 `extractor`） | `test_extractor_spec`（12 条 `initCheck` + 46 条字段 check 原样保留，含 `#568` 独有面③ lossless `bitsPerSample > 0`、AAC `bitsPerSample == 16`、AMR `8000/1`、MP3/OGG 不查 bit depth） | 正常素材下 58 条 `ExtractorSpec` check 全 PASS、0 裸方括号 SKIP 输出；任一格式字段读数偏离即打 `[FAIL]` 并非零退出 | AAC 块 `AudioSpec s = ext->getAudioSpec();` 后临时插入 `s.bitsPerSample = 8;`（M1c：AAC `bitsPerSample == 16` 断言变红） |
| `test_extractor_isolated` 经 `test_extractor_single` 对 12 格式校验打开、`initCheck` 与通用三元组（`sampleRate/numChannel/durationMs > 0`） | `TestSdkSuite`（目标 `sdk_extractor_iso_tests`，组 `extractor_iso`） | `test_extractor_isolated` → `test_extractor_single`（12 组 `(ext, filename)`） | 源/`extHelper` 未就绪时 `check(false, "<ext> source/extractor open")` 返回 false；`initCheck` 经 `check(extHelper->initCheck() == sdk_utils::OK, "<ext> initCheck")` 判红并累计 `ok`（`if (ok)` 门控保留）；`initCheck` 通过时再执行 `sampleRate > 0`、`numChannel > 0`、`durationMs > 0` 三条 `check`；正常素材整组 49 条 `[PASS]`（1 条 `LogWrapper init` + 12 条 `initCheck` + 36 条三元组） | M3a：`test_extractor_isolated` 的 `.wav` 调用文件名改为不存在的 `missing_t01_fixture.wav`；M3b-1/2/3：`test_extractor_single` 读数 `s` 后分别插入 `s.sampleRate = 0;` / `s.numChannel = 0;` / `s.durationMs = 0;`；M3c：`test_extractor_single` 的 `initCheck` `check` 条件临时改为 `(std::strcmp(ext, ".flac") != 0 && extHelper->initCheck() == sdk_utils::OK)`（仅 `.flac initCheck` 1 条 `[FAIL]` 且 `rc=1`，其余 11 格式 check 全 PASS） |

## ID3 内存标签解析契约判据（D-1）

落点：`sdk/test/unit/test_extractor.cpp` 既有 `TEST_SUITE("ID3 MemorySource")` 内新增 **8 个独立 `TEST_CASE`（S1–S8）**（该 suite 不在 4 个 BadInput suite、`StreamingBudget` 与 2 个交互 suite 内，自动由既有 `sdk_unit_tests` 收编；`UNIT_TEST_SOURCES`、15 个 ctest 目标、`TIMEOUT 180` 与 CTest `ENVIRONMENT` 均不动，本票生产 `ID3` 实现最终 0 改动、`test-integrity-spec.md` 不改）。

- 数据源与夹具：块内局部 `class Id3BufferSource : public DataSourceBase`（覆写 `initCheck` / `readAt` / `getSize`，S7 走 `ID3 tag(&src, false, 0)` 三参构造；其余用例走内存字节缓冲构造）与 `static` 构造 helpers（统一 `id3` 前缀，内部链接，无全局 `Bytes` 别名）。字节全部测试内自造，零外部素材、零 `skipCase`、零环境变量开关。
- 断言纪律：探针 `check(cond, label)` 逐一映射为 `CHECK_MESSAGE(cond, label)`（label 字符串原样保留在消息中），**全 8 例不使用 `REQUIRE`**，完整保留探针 `if (fnd)` / `if (!tag.isValid()) return;` / `if (p && len == 4)` 守卫，保证多红变异不被提前截断；doctest 宏内不写 `&&`/`||` 复合表达式（先存局部 `bool` 再断言）。`ID3::Iterator` 直接初始化（拷贝构造私有），版本枚举全限定 `ID3::ID3_V2_4` 等，期望串含 `0xff` 处写 `static_cast<char>(0xff)`。
- `getAlbumArt` 的 `mime` 形参全函数体仅 `(void)mime;` 未解引用，正例与 3 组负例均传 `tag.getAlbumArt(&len, nullptr)`，负例先置 `len = 999` 再分别断言 `p == nullptr` 与 `len == 0`。
- 基线断言数：新增 8 例单例断言数依次为 **6 / 9 / 5 / 6 / 11 / 3 / 7 / 10**，合计 **57**；连同本 suite 原有用例（2 条断言）整组 `-ts=ID3 MemorySource` 为 **9 例、59 条断言全过**。D-3 变异统一在改动后的 `UnitTests` 二进制上以 `-ts="ID3 MemorySource"` 套件过滤运行，逐次重编并用 `git checkout --` 还原生产文件，实跑红数、执行断言总数与消息原文记录于票面 res。

| 判据 | 套件 | 用例 | 断言 | 能红变异点 |
|---|---|---|---|---|
| v2.4 syncsafe 扩展头最小长度下界为 6（S1，含 10 字节扩展头正例与声明长度 5 的负例） | `sdk_unit_tests`（doctest `UnitTests` 内 suite `ID3 MemorySource`） | `ID3v2.4 extended header parses title and rejects short ext size` | 正例 `S1_pos_valid` / `S1_pos_ver`（`ID3_V2_4`）/ `S1_pos_rawsize` / `S1_pos_found` / `S1_pos_str`（`Title`）共 5 条；负例 `CHECK_MESSAGE(!neg.isValid(), "S1_neg_invalid")` | M1：`ID3.cpp` `ID3::applyV2ExtendedHeader` 内 `if (ext_size < 6 \|\| ext_size > mSize)` 的 `< 6` 改为 `< 5` → `S1_neg_invalid` 判红 **1 条**（声明 5 字节扩展头被错误放行，其余 6 例 56 条不受影响） |
| v2.3 扩展头字节数按 BE32+4 对齐帧起点，帧缺失与扩展头尾字节污染均可识别（S2） | `sdk_unit_tests`（同上 `ID3 MemorySource`） | `ID3v2.3 extended header alignment rejects inconsistent frame offsets` | 三组标签共 9 条：`S2_a_valid`/`S2_a_ver`/`S2_a_found`/`S2_a_str`、`S2_b_valid`/`S2_b_found`/`S2_b_str`/`S2_b_done_after_frame`、`S2_c_invalid`；全部非致命 `CHECK_MESSAGE` + `if (tagN.isValid())`、`if (fnd)` 守卫 | M8：`ID3.cpp` `ID3::applyV2ExtendedHeader` 内 `extendedHeaderSize += 4;` 改为 `extendedHeaderSize += 3;` → 同一用例内连续判红 **3 条**：`S2_a_found`、`S2_b_found`、`S2_c_invalid`（`S2_a_str` 与 `S2_b_str`/`S2_b_done_after_frame` 因 `if (fnd)` 守卫未执行，总执行断言数相应减少） |
| v2.4 去同步化按 4 字节 `FF 00` 序列删除并同步 `dataSize`，含编码串内嵌 `0xff` 字节（S3） | `sdk_unit_tests`（同上 `ID3 MemorySource`） | `ID3v2.4 unsynchronization removal preserves encoded payload` | `S3_valid` 通过后 `if (!tag.isValid()) return;` 守卫；`S3_tit2_found`/`S3_tit2_str`（3 字节 `{A,0xff,B}` 精确串）/`S3_tpe1_found`/`S3_tpe1_str` | M2：`ID3.cpp` `ID3::removeUnsynchronizationV2_4` 内 `dataSize -= 4;` 改为 `dataSize -= 3;` → `tag.isValid()` 为假，`S3_valid` 单红 **1 条** 后守卫 `return` 跳过其后 4 条字符串断言 |
| v2.4 帧长度按 syncsafe 解析大帧（32778 字节），非 syncsafe 大尺寸拒绝（S4） | `sdk_unit_tests`（同上 `ID3 MemorySource`） | `ID3v2.4 syncsafe large frame length parses data and rejects non-syncsafe size` | `S4_pos_valid`/`S4_pos_found`/`S4_pos_ptr`/`S4_pos_len`（32778）/`S4_pos_bytes`（局部 `bool` 判首尾字节，`if (p && len == 32778)` 守卫）与 `S4_neg_invalid` | M3：`ID3.cpp` `ID3::parseV2` 内回退分支 `success = removeUnsynchronizationV2_4(true /* iTunesHack */);` 改为 `success = false;` → `S4_pos_valid` 单红 **1 条**，`if (tag.isValid())` 守卫跳过内部 4 条，负例 `S4_neg_invalid` 仍执行并通过 |
| v2.4 压缩标志帧跳过且后续正常帧可取、仅剩压缩帧时 `done()`（M4a） | `sdk_unit_tests`（同上 `ID3 MemorySource`） | `ID3 frame flags skip unsupported frames and walk v2.2 frames` | `tagA` 分支 `S5_v24_skip_found`/`S5_v24_skip_str`（`Good`）；`tagB` 分支 `S5_v24_done`（`if (tagA.isValid())` / `if (tagB.isValid())` / `if (fa)` 守卫） | M4a：`ID3Iterator.cpp` `ID3::Iterator::findV23Frame` 内 `(mParent.mVersion == ID3_V2_4 && (flags & 0x004c))` 的 `0x004c` 改为 `0x0000` → 同例判红 **2 条**：`S5_v24_skip_str`、`S5_v24_done`（压缩坏帧未被跳过） |
| v2.3 未支持压缩/标志帧跳过判 `done()`（M4b） | `sdk_unit_tests`（同上 `ID3 MemorySource`） | `ID3 frame flags skip unsupported frames and walk v2.2 frames`（同上） | `tagC` 分支 `CHECK_MESSAGE(itC.done(), "S5_v23_done")`（`if (tagC.isValid())` 守卫） | M4b：`ID3Iterator.cpp` `ID3::Iterator::findV23Frame` 内 `(mParent.mVersion == ID3_V2_3 && (flags & 0x00e0))` 的 `0x00e0` 改为 `0x0000` → `S5_v23_done` 单红 **1 条**（同例其余 v2.4 / v2.2 断言全过） |
| v2.2 三字符 ID + 24 位帧长帧头按 6 字节推进遍历多帧（M9） | `sdk_unit_tests`（同上 `ID3 MemorySource`） | `ID3 frame flags skip unsupported frames and walk v2.2 frames`（同上） | `tag22` 分支 `S5_v22_valid`/`S5_v22_ver`（`ID3_V2_2`）/`S5_v22_tt2_found`/`S5_v22_tt2_str`/`S5_v22_tt2_id`/`S5_v22_tp1_found`/`S5_v22_tp1_str` | M9：`ID3Iterator.cpp` `ID3::Iterator::findV22Frame` 内 `mFrameSize += 6; // add tag id and size field` 的 `+= 6` 改为 `+= 5` → 判红 **2 条**：`S5_v22_tt2_str`、`S5_v22_tp1_found`（`tp1_found` 失败后 `if (fd2)` 跳过 `S5_v22_tp1_str`） |
| COMM 帧 `otherdata` 字符串跳过编码与语言头并扫描描述串分隔 `\0`（S6） | `sdk_unit_tests`（同上 `ID3 MemorySource`） | `ID3v2.3 COMM second string skips language and descriptor` | `S6_valid` 与 `S6_comm_found` 各配早退守卫，`it.getString(&first, &second)` 后 `CHECK_MESSAGE(second == "Hi", "S6_comm_comment")`（只断言第二段文本） | M5：`ID3Iterator.cpp` `ID3::Iterator::getstring` 的 `otherdata` 分支 `frameData += 4;` 改为 `frameData += 1;` → `S6_comm_comment` 单红 **1 条** |
| ID3v1.1 经 `DataSourceBase` 读取时 `TRK` 音轨号偏移按数值格式化、`TT2` 原样读取（S7） | `sdk_unit_tests`（同上 `ID3 MemorySource`） | `ID3v1.1 DataSourceBase track number and title decode` | `S7_valid`/`S7_ver`（`ID3_V1_1`）；`TRK`：`S7_trk_found`/`S7_trk_str`（`"7"`）/`S7_getid_trk`（`"TRK"`）；`TT2`：`S7_tt2_found`/`S7_tt2_str`（30 个 `'A'`） | M6：`ID3Iterator.cpp` `ID3::Iterator::getstring` 的 v1 分支 `if (mOffset == 126 \|\| mOffset == 127)` 改为 `if (mOffset == 125)` → `S7_trk_str` 单红 **1 条**（偏移 126 不再走数值分支） |
| v2.3 `APIC` 封面返回精确字节数与字节内容，三类异常帧返回空指针且 `length` 归零（S8，含 M7 的 D-4 替代变异 M7'） | `sdk_unit_tests`（同上 `ID3 MemorySource`） | `ID3v2.3 APIC album art length bytes and negative cases` | 正例 `S8_art_ptr`/`S8_art_len`（4）/`S8_art_bytes`（`89 50 4E 47`，局部 `bool` 断言，`if (p && len == 4)` 守卫）；A/B/C 三组负例均先 `len = 999`，各断言 `p == nullptr` 与 `len == 0` 共 6 条 | M7'（D-4 替代原不红 M7）：`ID3.cpp` `StringSize` 内 `return strnlen((const char *)start, limit) + 1;` 去掉末尾 `+ 1` → `S8_art_len` 单红 **1 条**（`len` 由 4 变 5，`if (p && len == 4)` 跳过 `S8_art_bytes`，三组负例仍全过） |

> **D-4 原 M7 不红换因记录**：原候选变异将 `ID3::getAlbumArt` 的 `consumed++;`（跳过 `picType` 字节）改为 `consumed += 0;`，探针实测 **0 失败（等价不红）**——本夹具空描述下 `picType` 字节恰为 `0x03`、其后紧跟描述终止 `\0`，从错位 1 字节处调用 `StringSize` 读出 `strnlen=1` 再 `+1` 得 `descLen=2`，`consumed` 落点 `11 + 0 + 2 = 13` 与正常路径 `11 + 1 + 1 = 13` 恰好重合，正例 `len` 与返回字节指针全部不变。按 §6.4 D-4 第 1 条换变异对象（改 `StringSize` 读数 `strnlen` 的 `+ 1`）得到上方 M7' 并实测单红 `S8_art_len`，断言保留不删。
