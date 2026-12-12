#include "../fixtures/RealMediaFixture.hpp"
#include "../fixtures/SkipGuard.hpp"
#include "../fixtures/SyntheticAiff.hpp"
#include <cstring>
#include "../fixtures/TempMediaDir.hpp"
#include <string>
#include "../fixtures/SyntheticWavFixture.hpp"
#include <AudioCommon.hpp>
#include <ExtractorFactory.h>
#include <FileSource.h>
#include <doctest/doctest.h>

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
        if (!fixture.exists("小镇姑娘-陶喆.96.amr")) {
            skipCase("real-media: 小镇姑娘-陶喆.96.amr 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("小镇姑娘-陶喆.96.amr", ".amr", source);

        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    /* #518：未知 chunk 必须按「chunkSize + 奇偶 padding」跳过。
       真实 AIFF/AIFC 常带 `FLLR`（填充）、`CHAN`（通道布局）这类块；旧实现只累加计数、
       不推进 offset，于是 payload 被当成下一个 chunk 头继续读，累计超限后整份文件判 NO_INIT——
    `.aif` / `.aiff` 都中招。两条合成块一起覆盖判据的两半：
       4033 = TagLib `noise.aif` 里 `FLLR` 的声明长度（奇数 ⇒ 文件里另有 1 字节 padding），
       12   = mutagen 素材里 `CHAN` 的长度（偶数 ⇒ 无 padding）。
       能红变异：把 AIFFExtractor 的 `if ((skip & 1) != 0) skip += 1;` 删掉 ⇒ 本条红。 */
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
}
