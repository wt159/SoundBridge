#include "../fixtures/RealMediaFixture.hpp"
#include "../fixtures/SkipGuard.hpp"
#include "../fixtures/SyntheticAiff.hpp"
#include <cstring>
#include "../fixtures/TempMediaDir.hpp"
#include <cstdint>
#include <string>
#include <vector>
#include "../fixtures/SyntheticWavFixture.hpp"
#include <AudioCommon.hpp>
#include <ExtractorFactory.h>
#include <FileSource.h>
#include <doctest/doctest.h>

namespace {
// #585：合成 WAV 字节（IEEE float 等任意 formatTag）。extensible 时写 40 字节 fmt chunk，
// SubFormat GUID 尾 14 字节与 WAVExtractor 的 WAVEEXT_SUBFORMAT 一致，前 2 字节为 formatTag。
std::vector<char> makeFloatWavBytes(uint16_t formatTag, uint16_t bitsPerSample, bool extensible)
{
    const uint16_t channels    = 1;
    const uint32_t sampleRate  = 8000;
    const uint16_t bytesEach   = static_cast<uint16_t>(bitsPerSample / 8);
    const uint16_t blockAlign  = static_cast<uint16_t>(channels * bytesEach);
    const uint32_t dataSize    = static_cast<uint32_t>(blockAlign) * 2;
    const uint32_t fmtSize     = extensible ? 40u : 16u;

    auto putU16 = [](std::vector<char> &b, size_t off, uint16_t v) {
        b[off]     = static_cast<char>(v & 0xFF);
        b[off + 1] = static_cast<char>((v >> 8) & 0xFF);
    };
    auto putU32 = [](std::vector<char> &b, size_t off, uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            b[off + i] = static_cast<char>((v >> (8 * i)) & 0xFF);
        }
    };

    std::vector<char> bytes(12 + 8 + fmtSize + 8 + dataSize, 0);
    std::memcpy(&bytes[0], "RIFF", 4);
    putU32(bytes, 4, static_cast<uint32_t>(bytes.size() - 8));
    std::memcpy(&bytes[8], "WAVE", 4);

    size_t off = 12;
    std::memcpy(&bytes[off], "fmt ", 4);
    putU32(bytes, off + 4, fmtSize);
    off += 8;
    putU16(bytes, off, extensible ? 0xFFFE : formatTag);
    putU16(bytes, off + 2, channels);
    putU32(bytes, off + 4, sampleRate);
    putU32(bytes, off + 8, sampleRate * blockAlign);
    putU16(bytes, off + 12, blockAlign);
    putU16(bytes, off + 14, bitsPerSample);
    if (extensible) {
        putU16(bytes, off + 16, 22);            // cbSize
        putU16(bytes, off + 18, bitsPerSample); // validBitsPerSample
        putU32(bytes, off + 20, channels);      // channelMask
        putU16(bytes, off + 24, formatTag);
        static const unsigned char kSubFormatTail[14] = {
            0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80,
            0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
        };
        std::memcpy(&bytes[off + 26], kSubFormatTail, sizeof(kSubFormatTail));
    }
    off += fmtSize;
    std::memcpy(&bytes[off], "data", 4);
    putU32(bytes, off + 4, dataSize);
    return bytes;
}
} // namespace

TEST_SUITE("ExtractorIsolated")
{
    TEST_CASE("WAV extractor initialization and lifecycle")
    {
        SyntheticWavFixture fixture;

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor = fixture.create("music.wav", ".wav", source);

        REQUIRE(source != nullptr);
        REQUIRE(source->initCheck() == sdk_utils::OK);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
    }

    TEST_CASE("AIFF extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: aiff
        if (!fixture.exists("俱乐部音乐循环-Freesound.aiff")) {
            skipCase("real-media: 俱乐部音乐循环-Freesound.aiff 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("俱乐部音乐循环-Freesound.aiff", ".aiff", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("FLAC extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: flac
        if (!fixture.exists("小镇姑娘-陶喆.flac")) {
            skipCase("real-media: 小镇姑娘-陶喆.flac 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("小镇姑娘-陶喆.flac", ".flac", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("MP3 extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: mp3
        if (!fixture.exists("小镇姑娘-陶喆.128.mp3")) {
            skipCase("real-media: 小镇姑娘-陶喆.128.mp3 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("小镇姑娘-陶喆.128.mp3", ".mp3", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("OGG extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: ogg
        if (!fixture.exists("Ringtones-耳聆网.ogg")) {
            skipCase("real-media: Ringtones-耳聆网.ogg 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("Ringtones-耳聆网.ogg", ".ogg", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("AAC extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: aac
        if (!fixture.exists("48000_fltp_1.aac")) {
            skipCase("real-media: 48000_fltp_1.aac 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("48000_fltp_1.aac", ".aac", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("M4A extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: m4a
        if (!fixture.exists("摇滚乐_Freesound.m4a")) {
            skipCase("real-media: 摇滚乐_Freesound.m4a 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("摇滚乐_Freesound.m4a", ".m4a", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("ASF extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: asf
        if (!fixture.exists("萨克斯机.asf")) {
            skipCase("real-media: 萨克斯机.asf 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor = fixture.create("萨克斯机.asf", ".asf", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("APE extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: ape
        if (!fixture.exists("music-ape.ape")) {
            skipCase("real-media: music-ape.ape 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("music-ape.ape", ".ape", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("MKV extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: mkv
        if (!fixture.exists("music-mkv.mkv")) {
            skipCase("real-media: music-mkv.mkv 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("music-mkv.mkv", ".mkv", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("WMA extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: wma
        if (!fixture.exists("十七岁-陶喆.96.wma")) {
            skipCase("real-media: 十七岁-陶喆.96.wma 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("十七岁-陶喆.96.wma", ".wma", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("AMR extractor initialization and lifecycle")
    {
        RealMediaFixture fixture;
        // real-media: amr
        // #527 起指向**真 AMR-NB**：此前这条用的是 `小镇姑娘-陶喆.96.amr`，而那份素材的头是
        // ASF GUID（`3026b275…`）、实际内容是 WMA，能过全靠「扩展名未注册 ⇒ 内容嗅探走 ASFExtractor」。
        // 现在 `.amr` 已注册到通用 avformat 读取器，伪素材会按内容解复用成 WMA、把这类的故意
        // 验证变成「测了别的格式」——真 AMR 的 spec 与 codec 在下面直接断言。
        if (!fixture.exists("music-amr.amr")) {
            skipCase("real-media: music-amr.amr 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("music-amr.amr", ".amr", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate == 8000);
        CHECK(spec.numChannel == 1);
        CHECK(extractor->getAudioCodecID() == AUDIO_CODEC_ID_AMR_NB);
        CHECK(spec.durationMs > 0);
    }

    /* #518：未知 chunk 必须按「chunkSize + 奇偶 padding」跳过。
       真实 AIFF/AIFC 常带 `FLLR`（填充）、`CHAN`（通道布局）这类块；旧实现只累加计数、
       不推进 offset，于是 payload 被当成下一个 chunk 头继续读，累计超限后整份文件判 NO_INIT——
    `.aif` / `.aiff` 都中招。两条合成块一起覆盖判据的两半：
       4033 = 奇数长度未知块（文件里另有 1 字节 padding），
       12   = mutagen `8k-4ch-1s-silence.aif` 里 `CHAN` 的长度（偶数 ⇒ 无 padding）。
       能红变异：把 AIFFExtractor 循环尾部的 `offset += 1;` 删掉 ⇒ 本条红。 */
    TEST_CASE("AIFF unknown chunks are skipped with even padding")
    {
        synthetic_aiff::AiffLayout layout;
        layout.seconds    = 1;
        layout.sampleRate = 16000;
        layout.channels   = 1;
        layout.unknownChunkSizes.push_back(4033);
        layout.unknownChunkSizes.push_back(12);

        TempMediaDir temp("aifChunks");
        const std::string path = temp.write("chunks.aif", synthetic_aiff::makeAiffBytes(layout));
        REQUIRE_FALSE(path.empty());

        std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
        REQUIRE(source->initCheck() == sdk_utils::OK);
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(source.get(), ".aif", true));
        REQUIRE_MESSAGE(extractor != nullptr, "`.aif` 没有取出提取器");

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate == 16000);
        CHECK(spec.numChannel == 1);
        CHECK(spec.bytesPerSample == 2);
        CHECK(spec.durationMs == 1000);

        /* 一包的头部必须是大端 PCM 换成主机序后的方波首样本（+8000）。padding 漏跳会让
           SSND 的头读歪，这条就拿不到样本——比只断言 initCheck 更能定位错位点。
           用 memcpy 取 int16 而不是按固定字节序拼：转换的**结果**就是主机序，
           大小端两种主机上这段代码都对（`ByteUtils` 的 `U16_AT` 是「按大端读」，不能用在这里）。 */
        AudioBuffer::AudioBufferPtr packet = extractor->packetAt(0);
        REQUIRE(packet != nullptr);
        REQUIRE(packet->size() >= 2);
        int16_t firstSample = 0;
        std::memcpy(&firstSample, packet->data(), sizeof(firstSample));
        CHECK(firstSample == 8000);
    }

    /* #520：24-bit PCM 是 3 字节紧凑打包，AIFF 又是大端容器。`AudioBuffer2HostEndian` 在
       修好前只分支 2/4/8 字节，24-bit 落空、大端样本原样交出（= 三字节顺序错）。这条同时锁
       两件事：spec 如实声明 24-bit（bytesPerSample 3、format S24），以及单包首样本已被
       倒序成主机序（小端打包）。三字节按顺序逐个断言——只有首末两字节互换才算过，
       「整段没动」与「按 4 字节换」都会红。 */
    TEST_CASE("AIFF 24-bit PCM packets are converted to little-endian")
    {
        synthetic_aiff::AiffLayout layout;
        layout.seconds       = 1;
        layout.sampleRate    = 16000;
        layout.channels      = 1;
        layout.amplitude     = 8000;
        layout.bitsPerSample = 24;

        TempMediaDir temp("aif24");
        const std::string path = temp.write("s24.aif", synthetic_aiff::makeAiffBytes(layout));
        REQUIRE_FALSE(path.empty());

        std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
        REQUIRE(source->initCheck() == sdk_utils::OK);
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(source.get(), ".aif", true));
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.bitsPerSample == 24);
        CHECK(spec.bytesPerSample == 3);
        CHECK(spec.format == AudioFormatS24);
        CHECK(spec.durationMs == 1000);

        AudioBuffer::AudioBufferPtr packet = extractor->packetAt(0);
        REQUIRE(packet != nullptr);
        REQUIRE(packet->size() >= 3);
        /* 首样本 = 8000 << 8 = 0x1F4000。大端三字节是 1F 40 00，倒序后 00 40 1F；
           按小端 int24 读回来仍是 0x1F4000。 */
        const uint8_t *first = reinterpret_cast<const uint8_t *>(packet->data());
        CHECK(static_cast<int>(first[0]) == 0x00);
        CHECK(static_cast<int>(first[1]) == 0x40);
        CHECK(static_cast<int>(first[2]) == 0x1F);

        /* 换向处的第二个样本必须是 0x1F4000 的相反数（0xE0C000 → 小端 00 C0 E0），
           用来证明倒序是逐样本做的，不是「把整包字节反转」——后者会连样本顺序一起打乱。 */
        REQUIRE(packet->size() >= 33u * 3u);
        const uint8_t *second = first + 32 * 3; // 方波第 33 个样本（下标 32）换向为负
        CHECK(static_cast<int>(second[0]) == 0x00);
        CHECK(static_cast<int>(second[1]) == 0xC0);
        CHECK(static_cast<int>(second[2]) == 0xE0);
    }

    /* #521：`SSND` 的 chunkSize 为奇数时，数据之后还有 1 字节 padding（不计入 chunkSize）。
       TagLib `tests/data/noise.aif` 的实测布局正是这一种：COMM 18（1ch / 101 帧 / 24-bit /
       44.1kHz）+ `FLLR` 4034（偶）+ `SSND` 311（8 B 头 + 101 × 3 B，奇）⇒ 数据止于 4399、
       文件 4400。旧实现只在**未知块**上补 padding，于是 offset 停在最后那一字节，下一轮把它
       当 chunk 头读、`readAt` 不足 8 字节 ⇒ `m_validFormat = false` ⇒ `createExtractor` 返回
       空，整个 `.aif` 打不开（现场就是「文件是好的，界面说坏了」）。
       合成素材的数据段恒为偶数，这一格此前一直是空的——两个真实上游文件才把它逼出来。
       能红变异：删掉 AIFFExtractor 循环尾部的 `offset += 1;` ⇒ 本条在 `REQUIRE` 处红。
       顺带锁两件真实世界的事实：FLLR 是 4034（偶数、无 padding，与合成素材的 4033 互补）；
       FORM size 比「文件长 − 8」少 1（4391 vs 4392）——解析器不读 formSize，所以不该受影响。 */
    TEST_CASE("AIFF odd-sized SSND consumes its trailing pad byte")
    {
        synthetic_aiff::AiffLayout layout;
        layout.sampleRate        = 44100;
        layout.channels          = 1;
        layout.bitsPerSample     = 24;
        layout.framesOverride    = 101; // 101 × 3 B = 303 ⇒ SSND chunkSize 311（奇数）
        layout.formSizeShortByOne = true; // TagLib 那份的 formSize = 4391（文件 4400）
        layout.unknownChunkSizes.push_back(4034);

        const std::vector<char> bytes = synthetic_aiff::makeAiffBytes(layout);
        // 与上游那份逐字节同长：布局若漂移（多加/少加 padding），这里先红。
        CHECK(bytes.size() == 4400u);
        // formSize 字段也被复刻成 4391（body − 1，奇数）：解析器若按 chunkSize 奇偶给 FORM
        // 补字节，头部就错位——「FORM 例外」这条规则由此可判（变异 M2）。
        CHECK(static_cast<int>(static_cast<unsigned char>(bytes[7])) == (4391 & 0xFF));

        TempMediaDir temp("aifOddSsnd");
        const std::string path = temp.write("odd.aif", bytes);
        REQUIRE_FALSE(path.empty());

        std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
        REQUIRE(source->initCheck() == sdk_utils::OK);
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(source.get(), ".aif", true));
        REQUIRE_MESSAGE(extractor != nullptr, "尾部 padding 没被跳过：工厂在 init 失败时返回空");
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate == 44100);
        CHECK(spec.numChannel == 1);
        CHECK(spec.bitsPerSample == 24);
        CHECK(spec.bytesPerSample == 3);
        CHECK(spec.samples == 101); // 标称帧数取自 COMM，不被尾部 padding 影响

        AudioBuffer::AudioBufferPtr packet = extractor->packetAt(0);
        REQUIRE(packet != nullptr);
        REQUIRE(packet->size() >= 3);
        const uint8_t *first = reinterpret_cast<const uint8_t *>(packet->data());
        CHECK(static_cast<int>(first[0]) == 0x00);
        CHECK(static_cast<int>(first[1]) == 0x40);
        CHECK(static_cast<int>(first[2]) == 0x1F);
    }

    /* mutagen `8k-4ch-1s-silence.aif` 的形状：`CHAN` 12 B **在 COMM 之前** + COMM
       （4ch / 8000 帧 / 16-bit / 8 kHz）+ `SSND` 64008（8 + 8000 × 8）。4 声道是本仓库
       此前零素材的一档，压的是 `PcmPacketReader` 的 `frameBytes = channels × bytesPerSample`
       = 8：按 2 或 4 算都会让包边界错位、产出量与 durationMs 对不上。
       上游那份是全网零样本，这里写成方波，好让首样本断言与 16-bit 档共用同一条口径。
       能红变异：把 `frameBytes` 里的 `numChannel` 换成常数 1 ⇒ 包大小不再是 8 的倍数。 */
    TEST_CASE("AIFF 4-channel 8 kHz keeps 8 bytes per frame")
    {
        synthetic_aiff::AiffLayout layout;
        layout.sampleRate             = 8000;
        layout.channels               = 4;
        layout.seconds                = 1;
        layout.unknownChunksBeforeComm = 1;
        layout.unknownChunkSizes.push_back(12); // CHAN：4 × 2 字节标签 + 4 字节位深表

        const std::vector<char> bytes = synthetic_aiff::makeAiffBytes(layout);
        // 与上游那份同长：64074 = 8 + 4 + (8+12) + (8+18) + (8+64000)
        CHECK(bytes.size() == 64074u);

        TempMediaDir temp("aif4ch");
        const std::string path = temp.write("four.aif", bytes);
        REQUIRE_FALSE(path.empty());

        std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
        REQUIRE(source->initCheck() == sdk_utils::OK);
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(source.get(), ".aif", true));
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate == 8000);
        CHECK(spec.numChannel == 4);
        CHECK(spec.bytesPerSample == 2);
        CHECK(spec.durationMs == 1000);

        AudioBuffer::AudioBufferPtr packet = extractor->packetAt(0);
        REQUIRE(packet != nullptr);
        CHECK(packet->size() % 8 == 0); // 帧对齐：4ch × 2 B
        int16_t firstSample = 0;
        std::memcpy(&firstSample, packet->data(), sizeof(firstSample));
        CHECK(firstSample == 8000);
    }

    /* chunkSize == 0 的未知块：8 字节头本身仍被消耗，offset 一定前进。
       这条锁住「修复不是把死循环换成原地打转」——原地打转同样会被上限兜住并判红。 */
    TEST_CASE("AIFF zero-size unknown chunks still advance")
    {
        synthetic_aiff::AiffLayout layout;
        layout.sampleRate = 8000;
        layout.channels   = 2;
        layout.unknownChunkSizes.assign(3, 0);

        TempMediaDir temp("aifZeroChunk");
        const std::string path = temp.write("zero.aif", synthetic_aiff::makeAiffBytes(layout));
        REQUIRE_FALSE(path.empty());

        std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
        REQUIRE(source->initCheck() == sdk_utils::OK);
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(source.get(), ".aif", true));
        REQUIRE(extractor != nullptr);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate == 8000);
        CHECK(spec.numChannel == 2);
        CHECK(spec.durationMs == 1000);
    }

    /* 上限保留：连续 20 个 0 长未知块仍判死。修复跳过逻辑不等于拆掉病态输入的最后一道防线
       （`invalidChunkCount > 15`），否则「合法的 16 个以上未知块」与「垃圾数据」就没有分界了。 */
    TEST_CASE("AIFF unknown chunk guard still rejects pathological input")
    {
        synthetic_aiff::AiffLayout layout;
        layout.unknownChunkSizes.assign(20, 0);

        TempMediaDir temp("aifChunkGuard");
        const std::string path = temp.write("many.aif", synthetic_aiff::makeAiffBytes(layout));
        REQUIRE_FALSE(path.empty());

        std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
        REQUIRE(source->initCheck() == sdk_utils::OK);
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(source.get(), ".aif", true));
        CHECK(extractor == nullptr); // 工厂在 init 失败时释放对象并返回空
    }

    // 能红变异：删掉 COMM 分支的 sampleRate == 0 / 位深白名单 / chunkSize >= 18 任一校验
    // → 对应非法素材不再返回 nullptr（零采样率还会在 durationMs 除法触发除零），本条红。
    TEST_CASE("AIFF COMM rejects zero sample rate, sub-byte sample size and short chunk")
    {
        synthetic_aiff::AiffLayout layout;
        layout.sampleRate = 16000;
        layout.channels   = 1;
        layout.seconds    = 1;
        const std::vector<char> good = synthetic_aiff::makeAiffBytes(layout);
        REQUIRE(good.size() > 40);

        // COMM 位于 offset 12：头 8 字节（12..19），payload 自 20 起：
        // channels@20, frames@22, sampleSize@26, sampleRate(80-bit)@28..37。
        {
            std::vector<char> bytes = good;
            for (size_t i = 0; i < 10; ++i) {
                bytes[28 + i] = 0; // sampleRate = 0（原实现 durationMs 除零）
            }
            TempMediaDir temp("aifBadRate");
            const std::string path = temp.write("badrate.aif", bytes);
            REQUIRE_FALSE(path.empty());
            std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
            REQUIRE(source->initCheck() == sdk_utils::OK);
            std::unique_ptr<ExtractorHelper> extractor(
                ExtractorFactory::createExtractor(source.get(), ".aif", true));
            CHECK(extractor == nullptr);
        }
        {
            std::vector<char> bytes = good;
            bytes[26]              = 0; // sampleSize = 4（bytesPerSample 0 死循环）
            bytes[27]              = 4;
            TempMediaDir temp("aifBadBits");
            const std::string path = temp.write("badbits.aif", bytes);
            REQUIRE_FALSE(path.empty());
            std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
            REQUIRE(source->initCheck() == sdk_utils::OK);
            std::unique_ptr<ExtractorHelper> extractor(
                ExtractorFactory::createExtractor(source.get(), ".aif", true));
            CHECK(extractor == nullptr);
        }
        {
            std::vector<char> bytes = good;
            bytes[16] = bytes[17] = bytes[18] = bytes[19] = 0; // COMM chunkSize = 0（偏移下溢）
            TempMediaDir temp("aifShortComm");
            const std::string path = temp.write("shortcomm.aif", bytes);
            REQUIRE_FALSE(path.empty());
            std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
            REQUIRE(source->initCheck() == sdk_utils::OK);
            std::unique_ptr<ExtractorHelper> extractor(
                ExtractorFactory::createExtractor(source.get(), ".aif", true));
            CHECK(extractor == nullptr);
        }
    }

    /* #519 / #523：`.wsig` 明确不扩支持——ffmpeg 4.4.4 无 `wsig` demuxer（探针报 `Invalid data`）。
       两份判据分开锁：
         1. 查询口 `isSupportedExtension` 说不支持（大小写两种写法，走同一归一化口径）；
         2. 即便把 sniff 打开，工厂也拿不到提取器——这份素材的头是 `RIFF` + `WSIG`，
            **不是** `WAVE`，所以 WAVExtractor 的 sniff 不命中，兜底循环全表拒绝。
       命门在「内容像 RIFF 也不放行」：把 `.wsig` 注册进工厂注册表或 `defaultExtractorMap`
       任一处，本条立刻红——这也是本票的变异证据之一。 */
    TEST_CASE("wsig stays unsupported even with sniffing enabled")
    {
        RealMediaFixture fixture;
        // real-media: wsig
        if (!fixture.exists("music-wwsig.wsig")) {
            skipCase("real-media: music-wwsig.wsig 未随仓库下发");
            return;
        }

        CHECK_FALSE(ExtractorFactory::isSupportedExtension(".wsig"));
        CHECK_FALSE(ExtractorFactory::isSupportedExtension("WSIG"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("music-wwsig.wsig", ".wsig", source);
        REQUIRE(source != nullptr);
        REQUIRE(source->initCheck() == sdk_utils::OK);
        CHECK(extractor == nullptr);
    }

    /* #585：WAV 的 IEEE float 只支持 32-bit——64-bit double 明确拒绝。非扩展
       WAVE_FORMAT_IEEE_FLOAT 与 WAVE_FORMAT_EXTENSIBLE 子格式两个入口口径一致：
       此前只有非扩展分支校验位深，EXTENSIBLE 分支解析出子格式后不校验。 */
    TEST_CASE("WAV 64-bit IEEE float is rejected (plain and WAVE_FORMAT_EXTENSIBLE)")
    {
        const uint16_t kWaveFormatIeeeFloat = 3;

        TempMediaDir temp("wavFloat64");
        const std::string plainPath
            = temp.write("float64.wav", makeFloatWavBytes(kWaveFormatIeeeFloat, 64, false));
        const std::string extPath = temp.write("float64-ext.wav",
                                               makeFloatWavBytes(kWaveFormatIeeeFloat, 64, true));
        REQUIRE_FALSE(plainPath.empty());
        REQUIRE_FALSE(extPath.empty());

        std::shared_ptr<FileSource> plainSource(new FileSource(plainPath.c_str()));
        REQUIRE(plainSource->initCheck() == sdk_utils::OK);
        std::unique_ptr<ExtractorHelper> plainExtractor(
            ExtractorFactory::createExtractor(plainSource.get(), ".wav", true));
        CHECK(plainExtractor == nullptr);

        std::shared_ptr<FileSource> extSource(new FileSource(extPath.c_str()));
        REQUIRE(extSource->initCheck() == sdk_utils::OK);
        std::unique_ptr<ExtractorHelper> extExtractor(
            ExtractorFactory::createExtractor(extSource.get(), ".wav", true));
        CHECK(extExtractor == nullptr);
    }
}
