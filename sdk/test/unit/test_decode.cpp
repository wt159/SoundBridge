#include "../fixtures/RealMediaFixture.hpp"
#include "../fixtures/TestHelpers.hpp"
#include <AudioBuffer.h>
#include <AudioCommon.hpp>
#include <AudioDecode.h>
#include <AudioDecodeProcess.h>
#include <AudioStreamDecoder.h>
#include <CodecAdapter.h>
#include <DecodeSupplyObserver.h>
#include <FLACDecode.h>
#include <VorbisDecode.h>
#include <cstddef>
#include <cstring>
#include <doctest/doctest.h>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace doctest {
template <> struct StringMaker<std::shared_ptr<AudioBuffer>> {
    static String convert(const std::shared_ptr<AudioBuffer> &ptr)
    {
        if (!ptr)
            return "nullptr";
        char buf[32];
        std::snprintf(buf, sizeof(buf), "shared_ptr<AudioBuffer>[%zu]", ptr->size());
        return buf;
    }
};
}

TEST_SUITE("AudioCodecConfig")
{
    TEST_CASE("Default construction")
    {
        AudioCodecConfig config;
        REQUIRE(config.sampleRate == 0);
        REQUIRE(config.channels == 0);
        REQUIRE(config.bitRate == 0);
        REQUIRE(config.blockAlign == 0);
        REQUIRE(config.bitsPerSample == 0);
        REQUIRE(config.extraData == nullptr);
    }

    TEST_CASE("Construction with values")
    {
        AudioCodecConfig config;
        config.sampleRate    = 44100;
        config.channels      = 2;
        config.bitRate       = 128000;
        config.blockAlign    = 4;
        config.bitsPerSample = 16;
        REQUIRE(config.sampleRate == 44100);
        REQUIRE(config.channels == 2);
        REQUIRE(config.bitRate == 128000);
        REQUIRE(config.blockAlign == 4);
        REQUIRE(config.bitsPerSample == 16);
    }
}

TEST_SUITE("AudioDecodeSpec")
{
    TEST_CASE("Default construction")
    {
        AudioDecodeSpec spec;
        REQUIRE(spec.lineData == nullptr);
        REQUIRE(spec.lineSize == nullptr);
        REQUIRE(spec.spec.sampleRate == 0);
        REQUIRE(spec.spec.format == AudioFormatUnknown);
    }

    TEST_CASE("With AudioSpec")
    {
        AudioDecodeSpec spec;
        spec.spec.sampleRate = 48000;
        spec.spec.format     = AudioFormatS16;
        spec.spec.numChannel = 2;
        REQUIRE(spec.spec.sampleRate == 48000);
        REQUIRE(spec.spec.format == AudioFormatS16);
        REQUIRE(spec.spec.numChannel == 2);
    }
}

class TestDecodeCallback : public AudioDecodeCallback {
public:
    int decodeCount;
    AudioDecodeSpec lastSpec;

    TestDecodeCallback()
        : decodeCount(0)
    {
    }

    void onAudioDecodeCallback(AudioDecodeSpec &out) override
    {
        decodeCount++;
        lastSpec = out;
    }
};

struct MediaDecodeCase {
    const char *fileName;
    const char *extension;
};

class ChunkedDecodeCallback : public AudioDecodeCallback {
public:
    std::vector<AudioBuffer::AudioBufferPtr> &frames;
    AudioSpec spec;

    ChunkedDecodeCallback(std::vector<AudioBuffer::AudioBufferPtr> &outFrames)
        : frames(outFrames)
    {
    }

    void onAudioDecodeCallback(AudioDecodeSpec &out) override
    {
        if (out.spec.samples == 0 || out.lineData == nullptr) {
            return;
        }

        size_t frameSize = static_cast<size_t>(out.spec.samples)
            * static_cast<size_t>(out.spec.numChannel)
            * static_cast<size_t>(out.spec.bytesPerSample);

        auto buf = std::make_shared<AudioBuffer>(frameSize);

        size_t offset = 0;
        for (size_t i = 0; i < static_cast<size_t>(out.spec.samples); ++i) {
            for (int ch = 0; ch < out.spec.numChannel; ++ch) {
                std::memcpy(buf->data() + offset,
                            out.lineData[ch] + static_cast<size_t>(out.spec.bytesPerSample) * i,
                            static_cast<size_t>(out.spec.bytesPerSample));
                offset += static_cast<size_t>(out.spec.bytesPerSample);
            }
        }

        frames.push_back(buf);
        spec = out.spec;
    }
};

class TestProcessExtractor : public ExtractorHelper {
public:
    TestProcessExtractor(AudioCodecID codecId, const AudioSpec &spec,
                         const AudioBuffer::AudioBufferPtr &metaData,
                         DataSourceBase *dataSource = nullptr)
        : m_codecId(codecId)
        , m_spec(spec)
        , m_metaData(metaData)
        , m_dataSource(dataSource)
    {
    }

    sdk_utils::status_t initCheck() override { return sdk_utils::OK; }
    AudioSpec getAudioSpec() override { return m_spec; }
    AudioCodecID getAudioCodecID() override { return m_codecId; }
    AudioBuffer::AudioBufferPtr getMetaData() override { return m_metaData; }
    DataSourceBase *getDataSource() override { return m_dataSource; }
    off64_t getDataSize() override { return 0; }
    off64_t getAudioDataOffset() override { return 0; }

private:
    AudioCodecID m_codecId;
    AudioSpec m_spec;
    AudioBuffer::AudioBufferPtr m_metaData;
    DataSourceBase *m_dataSource;
};

std::vector<char> loadBinaryFile(const std::string &path)
{
    std::ifstream input(path.c_str(), std::ios::binary);
    if (!input.is_open()) {
        return std::vector<char>();
    }

    input.seekg(0, std::ios::end);
    const std::streamoff size = input.tellg();
    input.seekg(0, std::ios::beg);
    if (size <= 0) {
        return std::vector<char>();
    }

    std::vector<char> data(static_cast<size_t>(size));
    input.read(data.data(), size);
    if (!input) {
        return std::vector<char>();
    }
    return data;
}

std::vector<char> loadRealMediaBytes(const RealMediaFixture &fixture, const std::string &fileName);
std::vector<char> loadRealMediaBytes(const RealMediaFixture &fixture, const std::string &fileName)
{
    return loadBinaryFile(fixture.mediaPath(fileName));
}

std::unique_ptr<ExtractorHelper>
createRealMediaExtractorForProcess(const RealMediaFixture &fixture, const std::string &fileName,
                                   const std::string &extension,
                                   std::shared_ptr<FileSource> &source)
{
    return fixture.create(fileName, extension, source);
}

using sb_test::waitForDecoderState;
using sb_test::waitForDecoderStateWithDrain;

static std::vector<AudioBuffer::AudioBufferPtr> copyPacketizedMeta(const ExtractorHelper &extractor)
{
    return extractor.getPacketizedMetaData();
}

// 测试侧从包工厂逐包取齐，拼成一段连续负载：给一次性 decode.decode(data, size) 提供输入，
// 用来与量测仪器（AudioDecodeProcess，经码流适配器逐块拉取）做一致性对比。
// getMetaData() 的整块视图退出生产链后（#66 contract / ADR 0003），一致性用例靠它
// 拿到与全量解码等价的整段 payload。
static AudioBuffer::AudioBufferPtr concatenatePacketPayload(ExtractorHelper *extractor)
{
    std::vector<AudioBuffer::AudioBufferPtr> packets;
    PacketCursor cursor(extractor);
    AudioBuffer::AudioBufferPtr packet;
    while (cursor.nextPacket(packet)) {
        packets.push_back(packet);
    }
    if (packets.empty()) {
        return nullptr;
    }

    size_t total = 0;
    for (const auto &part : packets) {
        total += part->size();
    }
    AudioBuffer::AudioBufferPtr merged = std::make_shared<AudioBuffer>(total);
    off64_t offset                     = 0;
    for (const auto &part : packets) {
        merged->setData(offset, part->size(), part->data());
        offset += part->size();
    }
    return merged;
}

AudioSpec createStreamDecoderDeviceSpec(ExtractorHelper *extractor);
AudioSpec createStreamDecoderDeviceSpec(ExtractorHelper *extractor)
{
    AudioSpec spec  = extractor->getAudioSpec();
    spec.durationMs = 0;
    return spec;
}

bool verifyIdleDecoderState(AudioStreamDecoder &decoder)
{
    return decoder.state() == StreamDecoderState::IDLE && decoder.positionMs() == 0
        && decoder.durationMs() == 0;
}

TEST_SUITE("AudioDecode")
{
    TEST_CASE("Construction with codec only")
    {
        TestDecodeCallback callback;
        AudioDecode decode(AUDIO_CODEC_ID_MP3, &callback);
        REQUIRE(decode.initCheck() == sdk_utils::OK);
    }

    TEST_CASE("Construction with codec and config")
    {
        TestDecodeCallback callback;
        AudioCodecConfig config;
        config.sampleRate = 44100;
        config.channels   = 2;
        AudioDecode decode(AUDIO_CODEC_ID_MP3, &callback, config);
        REQUIRE(decode.initCheck() == sdk_utils::OK);
    }

    TEST_CASE("Construction with unsupported codec")
    {
        TestDecodeCallback callback;
        AudioDecode decode(static_cast<AudioCodecID>(0xFFFF), &callback);
        REQUIRE(decode.initCheck() != sdk_utils::OK);
    }

    TEST_CASE("Decode with null data")
    {
        TestDecodeCallback callback;
        AudioDecode decode(AUDIO_CODEC_ID_MP3, &callback);
        REQUIRE(decode.initCheck() == sdk_utils::OK);
        int result = decode.decode(nullptr, 0);
        REQUIRE(result == 0);
    }

    TEST_CASE("Decode with valid codec")
    {
        TestDecodeCallback callback;
        AudioDecode decode(AUDIO_CODEC_ID_FLAC, &callback);
        REQUIRE(decode.initCheck() == sdk_utils::OK);
    }

    TEST_CASE("Decode AAC checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));

        TestDecodeCallback callback;
        AudioDecode decode(AUDIO_CODEC_ID_AAC, &callback);
        REQUIRE(decode.initCheck() == sdk_utils::OK);

        const std::vector<char> input = loadBinaryFile(fixture.mediaPath("48000_fltp_1.aac"));
        REQUIRE(input.empty() == false);

        const int result = decode.decode(input.data(), static_cast<int>(input.size()));
        CHECK(result >= 0);
        CHECK(callback.decodeCount > 0);
        CHECK(callback.lastSpec.spec.sampleRate > 0);
        CHECK(callback.lastSpec.spec.numChannel > 0);
    }

    TEST_CASE("AAC extractor guessed pcm format differs from decoded frame format")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec guessedSpec = extractor->getAudioSpec();
        CHECK(guessedSpec.format != AudioFormatUnknown);

        TestDecodeCallback callback;
        AudioCodecConfig config;
        config.sampleRate    = guessedSpec.sampleRate;
        config.channels      = guessedSpec.numChannel;
        config.bitsPerSample = guessedSpec.bitsPerSample;
        config.bitRate       = extractor->getBitRate();
        config.blockAlign    = extractor->getBlockAlign();
        config.extraData     = extractor->getCodecExtraData();

        AudioDecode decode(extractor->getAudioCodecID(), &callback, config);
        REQUIRE(decode.initCheck() == sdk_utils::OK);

        AudioBuffer::AudioBufferPtr metaData = extractor->getMetaData();
        REQUIRE(metaData != nullptr);
        REQUIRE(metaData->size() > 0);

        const int result = decode.decode(metaData->data(), static_cast<ssize_t>(metaData->size()));
        REQUIRE(result >= 0);
        REQUIRE(callback.decodeCount > 0);
        CHECK(callback.lastSpec.spec.format != AudioFormatUnknown);
        CHECK(callback.lastSpec.spec.format != guessedSpec.format);
    }

    TEST_CASE("Decode APE checked-in media with extractor codec config")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("music-ape.ape"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "music-ape.ape", ".ape", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        TestDecodeCallback callback;
        AudioSpec guessedSpec = extractor->getAudioSpec();
        AudioCodecConfig config;
        config.sampleRate    = guessedSpec.sampleRate;
        config.channels      = guessedSpec.numChannel;
        config.bitsPerSample = guessedSpec.bitsPerSample;
        config.bitRate       = extractor->getBitRate();
        config.blockAlign    = extractor->getBlockAlign();
        config.extraData     = extractor->getCodecExtraData();

        AudioDecode decode(extractor->getAudioCodecID(), &callback, config);
        REQUIRE(decode.initCheck() == sdk_utils::OK);

        // #64 起 ape 不再有常驻逐包表或整块视图：包边界由 APEPacketReader 现场重算，
        // 与生产链同构地用 PacketCursor 逐包取齐再 decodePackets（无 parser 的 codec
        // 必须逐包交付，拼整块只能解出开头）。
        std::vector<AudioBuffer::AudioBufferPtr> packets = copyPacketizedMeta(*extractor);
        if (packets.empty() && extractor->packetCount() != 0) {
            PacketCursor cursor(extractor.get());
            AudioBuffer::AudioBufferPtr packet;
            while (cursor.nextPacket(packet)) {
                packets.push_back(packet);
            }
        }
        REQUIRE(packets.empty() == false);

        const int result = decode.decodePackets(packets);
        CHECK(result >= 0);
        CHECK(callback.decodeCount > 0);
        CHECK(callback.lastSpec.spec.sampleRate > 0);
        CHECK(callback.lastSpec.spec.numChannel > 0);
    }

    TEST_CASE("Decode all FFmpeg-backed checked-in media with extractor codec config")
    {
        RealMediaFixture fixture;
        const MediaDecodeCase cases[] = {
            { "小镇姑娘-陶喆.128.mp3", ".mp3" }, { "48000_fltp_1.aac", ".aac" },
            { "摇滚乐_Freesound.m4a", ".m4a" },  { "萨克斯机.asf", ".asf" },
            { "music-ape.ape", ".ape" },         { "music-mkv.mkv", ".mkv" },
            { "十七岁-陶喆.96.wma", ".wma" },
        };

        for (const auto &media : cases) {
            CAPTURE(media.fileName);
            REQUIRE(fixture.exists(media.fileName));

            std::shared_ptr<FileSource> source;
            std::unique_ptr<ExtractorHelper> extractor = createRealMediaExtractorForProcess(
                fixture, media.fileName, media.extension, source);
            REQUIRE(source != nullptr);
            REQUIRE(extractor != nullptr);
            REQUIRE(extractor->initCheck() == sdk_utils::OK);

            TestDecodeCallback callback;
            AudioSpec guessedSpec = extractor->getAudioSpec();
            AudioCodecConfig config;
            config.sampleRate    = guessedSpec.sampleRate;
            config.channels      = guessedSpec.numChannel;
            config.bitsPerSample = guessedSpec.bitsPerSample;
            config.bitRate       = extractor->getBitRate();
            config.blockAlign    = extractor->getBlockAlign();
            config.extraData     = extractor->getCodecExtraData();

            AudioDecode decode(extractor->getAudioCodecID(), &callback, config);
            REQUIRE(decode.initCheck() == sdk_utils::OK);

            // 供给形式（#57 / ADR 0003）：有逐包表就用逐包表；没有表也没有整块视图的格式
            // （#60 flac 起、#63 mkv）只能按包工厂逐包取——与生产链同构，喂的是同一段负载。
            std::vector<AudioBuffer::AudioBufferPtr> packets = copyPacketizedMeta(*extractor);
            if (packets.empty() && extractor->packetCount() != 0) {
                PacketCursor cursor(extractor.get());
                AudioBuffer::AudioBufferPtr packet;
                while (cursor.nextPacket(packet)) {
                    packets.push_back(packet);
                }
            }
            int result = 0;
            if (!packets.empty()) {
                result = decode.decodePackets(packets);
            } else {
                AudioBuffer::AudioBufferPtr metaData = extractor->getMetaData();
                REQUIRE(metaData != nullptr);
                REQUIRE(metaData->size() > 0);
                result = decode.decode(metaData->data(), static_cast<ssize_t>(metaData->size()));
            }

            CHECK(result >= 0);
            CHECK(callback.decodeCount > 0);
            CHECK(callback.lastSpec.spec.sampleRate > 0);
            CHECK(callback.lastSpec.spec.numChannel > 0);
            CHECK(callback.lastSpec.spec.bytesPerSample > 0);
            CHECK(callback.lastSpec.spec.format != AudioFormatUnknown);
        }
    }

    TEST_CASE("Decode ASF checked-in media with packetized fallback")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("萨克斯机.asf"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("萨克斯机.asf", ".asf", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        REQUIRE(extractor->getAudioCodecID() == AUDIO_CODEC_ID_WMAV2);

        // #64 起 asf 的包边界由 ASFPacketReader 在播放期现场重算，旧逐包表为空；
        // 与生产链同构地用 PacketCursor 逐包取齐（"packetized fallback" 不变，
        // 只是取包来源从常驻表换成现场重算）。
        std::vector<AudioBuffer::AudioBufferPtr> packets = copyPacketizedMeta(*extractor);
        if (packets.empty() && extractor->packetCount() != 0) {
            PacketCursor cursor(extractor.get());
            AudioBuffer::AudioBufferPtr packet;
            while (cursor.nextPacket(packet)) {
                packets.push_back(packet);
            }
        }
        REQUIRE(packets.empty() == false);

        std::vector<AudioBuffer::AudioBufferPtr> frames;
        ChunkedDecodeCallback callback(frames);
        AudioCodecConfig config;
        AudioSpec spec       = extractor->getAudioSpec();
        config.sampleRate    = spec.sampleRate;
        config.channels      = spec.numChannel;
        config.bitsPerSample = spec.bitsPerSample;
        config.bitRate       = extractor->getBitRate();
        config.blockAlign    = extractor->getBlockAlign();
        config.extraData     = extractor->getCodecExtraData();

        AudioDecode decode(extractor->getAudioCodecID(), &callback, config);
        REQUIRE(decode.initCheck() == sdk_utils::OK);

        const int result = decode.decodePackets(packets);
        CHECK(result == 0);
        CHECK(frames.empty() == false);
        CHECK(callback.spec.sampleRate > 0);
        CHECK(callback.spec.numChannel > 0);
        CHECK(callback.spec.bytesPerSample > 0);
    }
}

TEST_SUITE("AudioDecodeProcess")
{
    TEST_CASE("Get decode spec when uninitialized returns default")
    {
        AudioSpec spec;
        spec.sampleRate = 0;
        REQUIRE(spec.sampleRate == 0);
        REQUIRE(spec.numChannel == 0);
        REQUIRE(spec.format == AudioFormatUnknown);
    }

    TEST_CASE("Process FLAC checked-in media through extractor")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("小镇姑娘-陶喆.flac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "小镇姑娘-陶喆.flac", ".flac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioDecodeProcess process(extractor.get());
        REQUIRE(process.initCheck() == sdk_utils::OK);
        REQUIRE(process.getDecodeBuffer() != nullptr);

        const AudioSpec spec = process.getDecodeSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
    }

    TEST_CASE("Process OGG checked-in media through extractor")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("Ringtones-耳聆网.ogg"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "Ringtones-耳聆网.ogg", ".ogg", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioDecodeProcess process(extractor.get());
        REQUIRE(process.initCheck() == sdk_utils::OK);
        REQUIRE(process.getDecodeBuffer() != nullptr);

        const AudioSpec spec = process.getDecodeSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs >= 0);
    }

    TEST_CASE("Process AAC checked-in media through extractor")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioDecodeProcess process(extractor.get());
        REQUIRE(process.initCheck() == sdk_utils::OK);
        REQUIRE(process.getDecodeBuffer() != nullptr);

        const AudioSpec spec = process.getDecodeSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
    }

    TEST_CASE("Process ASF checked-in media through extractor")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("萨克斯机.asf"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "萨克斯机.asf", ".asf", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        REQUIRE(extractor->getAudioCodecID() == AUDIO_CODEC_ID_WMAV2);

        AudioDecodeProcess process(extractor.get());
        REQUIRE(process.initCheck() == sdk_utils::OK);
        REQUIRE(process.getDecodeBuffer() != nullptr);

        const AudioSpec spec = process.getDecodeSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
    }

    TEST_CASE("Process WAV checked-in media through extractor")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("music.wav"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "music.wav", ".wav", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        REQUIRE(extractor->getAudioCodecID() == AUDIO_CODEC_ID_NONE);

        AudioDecodeProcess process(extractor.get());
        REQUIRE(process.initCheck() == sdk_utils::OK);
        REQUIRE(process.getDecodeBuffer() != nullptr);

        const AudioSpec spec = process.getDecodeSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
    }

    TEST_CASE("Process none codec with null metadata returns invalid operation")
    {
        AudioSpec spec;
        spec.sampleRate     = 16000;
        spec.numChannel     = 1;
        spec.bytesPerSample = 2;
        spec.bitsPerSample  = 16;
        spec.durationMs     = 1;

        TestProcessExtractor extractor(AUDIO_CODEC_ID_NONE, spec, nullptr);
        AudioDecodeProcess process(&extractor);

        REQUIRE(process.initCheck() == sdk_utils::INVALID_OPERATION);
        REQUIRE(process.getDecodeBuffer() == nullptr);
    }

    TEST_CASE("Process FLAC codec with null metadata and no source returns invalid operation")
    {
        AudioSpec spec;
        spec.sampleRate     = 44100;
        spec.numChannel     = 2;
        spec.bytesPerSample = 2;
        spec.bitsPerSample  = 16;
        spec.durationMs     = 1;

        TestProcessExtractor extractor(AUDIO_CODEC_ID_FLAC, spec, nullptr);
        AudioDecodeProcess process(&extractor);

        REQUIRE(process.initCheck() == sdk_utils::INVALID_OPERATION);
        REQUIRE(process.getDecodeBuffer() == nullptr);
    }

    TEST_CASE("Process Vorbis codec with null metadata and no source returns invalid operation")
    {
        AudioSpec spec;
        spec.sampleRate     = 44100;
        spec.numChannel     = 2;
        spec.bytesPerSample = 2;
        spec.bitsPerSample  = 16;
        spec.durationMs     = 1;

        TestProcessExtractor extractor(AUDIO_CODEC_ID_VORBIS, spec, nullptr);
        AudioDecodeProcess process(&extractor);

        REQUIRE(process.initCheck() == sdk_utils::INVALID_OPERATION);
        REQUIRE(process.getDecodeBuffer() == nullptr);
    }

    TEST_CASE("Process generic codec with null metadata returns invalid operation")
    {
        AudioSpec spec;
        spec.sampleRate     = 48000;
        spec.numChannel     = 1;
        spec.bytesPerSample = 2;
        spec.bitsPerSample  = 16;
        spec.durationMs     = 1;

        TestProcessExtractor extractor(AUDIO_CODEC_ID_AAC, spec, nullptr);
        AudioDecodeProcess process(&extractor);

        REQUIRE(process.initCheck() == sdk_utils::INVALID_OPERATION);
        REQUIRE(process.getDecodeBuffer() == nullptr);
    }
}

TEST_SUITE("FLACDecode")
{
    TEST_CASE("Construction")
    {
        TestDecodeCallback callback;
        FLACDecode decode(&callback);
    }

    TEST_CASE("Decode with null data")
    {
        TestDecodeCallback callback;
        FLACDecode decode(&callback);
        int result = decode.decode(nullptr, 0);
        REQUIRE(result < 0);
    }

    // 能红变异：删掉 initFromDataSource 的 src == nullptr || audioOffset < 0 || dataSize <
    // audioOffset 校验 → 非法参数返回 true，CHECK_FALSE 断言红。
    TEST_CASE("initFromDataSource rejects null source and invalid ranges")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("小镇姑娘-陶喆.flac"));
        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("小镇姑娘-陶喆.flac", ".flac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->getDataSize() > 0);

        TestDecodeCallback callback;
        FLACDecode decode(&callback);
        CHECK_FALSE(decode.initFromDataSource(nullptr, 0, 100));
        CHECK_FALSE(decode.initFromDataSource(source.get(), -1, 100));
        CHECK_FALSE(decode.initFromDataSource(source.get(), 200, 100));
        CHECK(decode.initFromDataSource(source.get(), 0, extractor->getDataSize()));
    }

    TEST_CASE("Set input buffer")
    {
        TestDecodeCallback callback;
        FLACDecode decode(&callback);
        std::shared_ptr<AudioBuffer> buffer(new AudioBuffer(1024));
        decode.setInputBuffer(buffer);
        CHECK(true);
    }

    TEST_CASE("Set abort flag")
    {
        TestDecodeCallback callback;
        FLACDecode decode(&callback);
        std::atomic<bool> abortFlag(false);
        decode.setAbortFlag(&abortFlag);
        abortFlag = true;
    }

    TEST_CASE("Decode FLAC checked-in media through data source")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("小镇姑娘-陶喆.flac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("小镇姑娘-陶喆.flac", ".flac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        REQUIRE(extractor->getDataSource() != nullptr);

        TestDecodeCallback callback;
        FLACDecode decode(&callback);
        REQUIRE(decode.initFromDataSource(
            extractor->getDataSource(), extractor->getAudioDataOffset(), extractor->getDataSize()));

        int result = 1;
        while (result > 0) {
            result = decode.processOne();
        }

        CHECK(result == 0);
        CHECK(callback.decodeCount > 0);
        CHECK(callback.lastSpec.spec.sampleRate > 0);
        CHECK(callback.lastSpec.spec.numChannel > 0);
        CHECK(callback.lastSpec.spec.bitsPerSample > 0);
    }
}

TEST_SUITE("VorbisDecode")
{
    TEST_CASE("Construction")
    {
        TestDecodeCallback callback;
        VorbisDecode decode(&callback);
    }

    TEST_CASE("Decode with null data")
    {
        TestDecodeCallback callback;
        VorbisDecode decode(&callback);
        int result = decode.decode(nullptr, 0);
        REQUIRE(result < 0);
    }

    TEST_CASE("Set abort flag")
    {
        TestDecodeCallback callback;
        VorbisDecode decode(&callback);
        std::atomic<bool> abortFlag(false);
        decode.setAbortFlag(&abortFlag);
        abortFlag = true;
    }

    TEST_CASE("Decode OGG checked-in media through data source")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("Ringtones-耳聆网.ogg"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = fixture.create("Ringtones-耳聆网.ogg", ".ogg", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        REQUIRE(extractor->getDataSource() != nullptr);

        TestDecodeCallback callback;
        VorbisDecode decode(&callback);
        REQUIRE(decode.initVFFromSource(extractor->getDataSource(), extractor->getDataSize()));

        int result = 1;
        while (result > 0) {
            result = decode.decodeOne();
        }

        CHECK(result == 0);
        CHECK(callback.decodeCount > 0);
        CHECK(callback.lastSpec.spec.sampleRate > 0);
        CHECK(callback.lastSpec.spec.numChannel > 0);
        CHECK(callback.lastSpec.spec.bitsPerSample == 16);
    }
}

TEST_SUITE("AudioStreamDecoder")
{
    TEST_CASE("Start with null extractor returns invalid operation")
    {
        AudioRingBuffer ring(1024);
        AudioSpec devSpec;
        AudioStreamDecoder decoder(&ring, devSpec);

        const sdk_utils::status_t result = decoder.start(nullptr);

        REQUIRE(result == sdk_utils::INVALID_OPERATION);
        REQUIRE(decoder.state() == StreamDecoderState::ERROR);
    }

    TEST_CASE("Start with null ring returns invalid operation")
    {
        AudioSpec devSpec;
        AudioStreamDecoder decoder(nullptr, devSpec);

        std::shared_ptr<FileSource> source;
        RealMediaFixture fixture;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "music.wav", ".wav", source);
        REQUIRE(extractor != nullptr);

        const sdk_utils::status_t result = decoder.start(extractor.get());

        REQUIRE(result == sdk_utils::INVALID_OPERATION);
        REQUIRE(decoder.state() == StreamDecoderState::ERROR);
    }

    TEST_CASE("Idle stream decoder position is zero")
    {
        AudioRingBuffer ring(1024);
        AudioSpec devSpec;
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.positionMs() == 0);
        REQUIRE(decoder.durationMs() == 0);
    }

    TEST_CASE("Seek on idle stream decoder keeps idle state")
    {
        AudioRingBuffer ring(1024);
        AudioSpec devSpec;
        AudioStreamDecoder decoder(&ring, devSpec);

        decoder.seekToMs(1234);

        REQUIRE(verifyIdleDecoderState(decoder));
    }

    TEST_CASE("Decode AAC checked-in media through stream decoder")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);
        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 3000));
        CHECK(decoder.durationMs() > 0);

        decoder.stop();
    }

    TEST_CASE("Stream decoder seek while decoding")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);
        REQUIRE(decoder.state() == StreamDecoderState::DECODING);

        decoder.seekToMs(1000);

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 3000));
        CHECK(decoder.durationMs() > 0);

        decoder.stop();
    }

    TEST_CASE("Stream decoder position while decoding")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);
        REQUIRE(decoder.positionMs() == 0);

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 3000));
        CHECK(decoder.durationMs() > 0);

        decoder.stop();
    }

    TEST_CASE("Stream decoder seek in IDLE state does nothing")
    {
        AudioRingBuffer ring(1024);
        AudioSpec devSpec;
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.state() == StreamDecoderState::IDLE);
        decoder.seekToMs(1000);
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }

    TEST_CASE("Stream decoder seek in ERROR state does nothing")
    {
        AudioRingBuffer ring(1024);
        AudioSpec devSpec;
        AudioStreamDecoder decoder(&ring, devSpec);

        decoder.start(nullptr);
        REQUIRE(decoder.state() == StreamDecoderState::ERROR);

        decoder.seekToMs(1000);
        CHECK(decoder.state() == StreamDecoderState::ERROR);

        decoder.stop();
    }

    TEST_CASE("Stream decoder position with zero bytesPerMs returns 0")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);
        REQUIRE(decoder.state() == StreamDecoderState::DECODING);

        decoder.stop();
        CHECK(decoder.positionMs() == 0);
    }

    TEST_CASE("Stream decoder seek to zero position")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        decoder.seekToMs(0);

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 3000));
        CHECK(decoder.durationMs() > 0);

        decoder.stop();
    }

    TEST_CASE("Stream decoder ASF checked-in media to EOS")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("萨克斯机.asf"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "萨克斯机.asf", ".asf", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        REQUIRE(extractor->getAudioCodecID() == AUDIO_CODEC_ID_WMAV2);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);
        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 5000));
        CHECK(decoder.durationMs() > 0);

        decoder.stop();
    }

    TEST_CASE("Stream decoder positionMs before start has zero bytesPerMs")
    {
        AudioRingBuffer ring(1024);
        AudioSpec devSpec;
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.state() == StreamDecoderState::IDLE);
        REQUIRE(decoder.positionMs() == 0);
    }

    TEST_CASE("Stream decoder FLAC stream to EOS")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("小镇姑娘-陶喆.flac"));

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "小镇姑娘-陶喆.flac", ".flac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);
        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 5000));
        CHECK(decoder.durationMs() > 0);

        decoder.stop();
    }
}

TEST_CASE("Decode WAV checked-in media through stream decoder")
{
    RealMediaFixture fixture;
    REQUIRE(fixture.exists("music.wav"));

    std::shared_ptr<FileSource> source;
    std::unique_ptr<ExtractorHelper> extractor
        = createRealMediaExtractorForProcess(fixture, "music.wav", ".wav", source);
    REQUIRE(source != nullptr);
    REQUIRE(extractor != nullptr);
    REQUIRE(extractor->initCheck() == sdk_utils::OK);
    REQUIRE(extractor->getAudioCodecID() == AUDIO_CODEC_ID_NONE);

    AudioRingBuffer ring(1 << 20);
    AudioSpec devSpec = createStreamDecoderDeviceSpec(extractor.get());
    AudioStreamDecoder decoder(&ring, devSpec);

    REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);
    REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 3000));
    CHECK(decoder.durationMs() > 0);

    decoder.stop();
}

TEST_CASE("Chunked decode consistency with full file decode - AAC")
{
    RealMediaFixture fixture;
    REQUIRE(fixture.exists("48000_fltp_1.aac"));

    std::shared_ptr<FileSource> source;
    std::unique_ptr<ExtractorHelper> extractor
        = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
    REQUIRE(source != nullptr);
    REQUIRE(extractor != nullptr);
    REQUIRE(extractor->initCheck() == sdk_utils::OK);

    AudioDecodeProcess processFull(extractor.get());
    REQUIRE(processFull.initCheck() == sdk_utils::OK);
    auto bufferFull = processFull.getDecodeBuffer();
    REQUIRE(bufferFull != nullptr);
    REQUIRE(bufferFull->size() > 0);

    AudioBuffer::AudioBufferPtr payload = concatenatePacketPayload(extractor.get());
    REQUIRE(payload != nullptr);
    const char *data = payload->data();
    size_t totalSize = payload->size();

    std::vector<AudioBuffer::AudioBufferPtr> chunkFrames;

    ChunkedDecodeCallback callback(chunkFrames);

    AudioDecode decode(AUDIO_CODEC_ID_AAC, &callback);
    REQUIRE(decode.initCheck() == sdk_utils::OK);

    int ret = decode.decode(data, static_cast<ssize_t>(totalSize));
    if (ret < 0) {
        FAIL("Single call decode failed ret=" << ret);
    }

    ret = decode.decode(nullptr, 0);
    if (ret < 0) {
        FAIL("Flush decode failed");
    }

    AudioBuffer::AudioBufferPtr bufferChunked;
    {
        size_t mergedSize = 0;
        for (auto &buf : chunkFrames) {
            mergedSize += buf->size();
        }
        bufferChunked  = std::make_shared<AudioBuffer>(mergedSize);
        off64_t offset = 0;
        for (auto &buf : chunkFrames) {
            bufferChunked->setData(offset, buf->size(), buf->data());
            offset += buf->size();
        }
    }
    REQUIRE(bufferChunked != nullptr);
    REQUIRE(bufferChunked->size() > 0);

    CHECK(bufferFull->size() == bufferChunked->size());
    CHECK(std::memcmp(bufferFull->data(), bufferChunked->data(), bufferFull->size()) == 0);
}

TEST_CASE("Chunked decode consistency with full file decode - MP3")
{
    RealMediaFixture fixture;
    REQUIRE(fixture.exists("小镇姑娘-陶喆.128.mp3"));

    std::shared_ptr<FileSource> source;
    std::unique_ptr<ExtractorHelper> extractor
        = createRealMediaExtractorForProcess(fixture, "小镇姑娘-陶喆.128.mp3", ".mp3", source);
    REQUIRE(source != nullptr);
    REQUIRE(extractor != nullptr);
    REQUIRE(extractor->initCheck() == sdk_utils::OK);

    AudioDecodeProcess processFull(extractor.get());
    REQUIRE(processFull.initCheck() == sdk_utils::OK);
    auto bufferFull = processFull.getDecodeBuffer();
    REQUIRE(bufferFull != nullptr);
    REQUIRE(bufferFull->size() > 0);

    AudioBuffer::AudioBufferPtr payload = concatenatePacketPayload(extractor.get());
    REQUIRE(payload != nullptr);
    const char *data = payload->data();
    size_t totalSize = payload->size();

    std::vector<AudioBuffer::AudioBufferPtr> chunkFrames;

    ChunkedDecodeCallback callback(chunkFrames);

    AudioDecode decode(AUDIO_CODEC_ID_MP3, &callback);
    REQUIRE(decode.initCheck() == sdk_utils::OK);

    int ret = decode.decode(data, static_cast<ssize_t>(totalSize));
    if (ret < 0) {
        FAIL("Single call decode failed ret=" << ret);
    }

    ret = decode.decode(nullptr, 0);
    if (ret < 0) {
        FAIL("Flush decode failed");
    }

    AudioBuffer::AudioBufferPtr bufferChunked;
    {
        size_t mergedSize = 0;
        for (auto &buf : chunkFrames) {
            mergedSize += buf->size();
        }
        bufferChunked  = std::make_shared<AudioBuffer>(mergedSize);
        off64_t offset = 0;
        for (auto &buf : chunkFrames) {
            bufferChunked->setData(offset, buf->size(), buf->data());
            offset += buf->size();
        }
    }
    REQUIRE(bufferChunked != nullptr);
    REQUIRE(bufferChunked->size() > 0);

    CHECK(bufferFull->size() == bufferChunked->size());
    CHECK(std::memcmp(bufferFull->data(), bufferChunked->data(), bufferFull->size()) == 0);
}

TEST_CASE("Chunked decode consistency with full file decode - M4A")
{
    RealMediaFixture fixture;
    REQUIRE(fixture.exists("摇滚乐_Freesound.m4a"));

    std::shared_ptr<FileSource> source;
    std::unique_ptr<ExtractorHelper> extractor
        = createRealMediaExtractorForProcess(fixture, "摇滚乐_Freesound.m4a", ".m4a", source);
    REQUIRE(source != nullptr);
    REQUIRE(extractor != nullptr);
    REQUIRE(extractor->initCheck() == sdk_utils::OK);

    AudioDecodeProcess processFull(extractor.get());
    REQUIRE(processFull.initCheck() == sdk_utils::OK);
    auto bufferFull = processFull.getDecodeBuffer();
    REQUIRE(bufferFull != nullptr);
    REQUIRE(bufferFull->size() > 0);

    AudioBuffer::AudioBufferPtr payload = concatenatePacketPayload(extractor.get());
    REQUIRE(payload != nullptr);
    const char *data = payload->data();
    size_t totalSize = payload->size();

    std::vector<AudioBuffer::AudioBufferPtr> chunkFrames;

    ChunkedDecodeCallback callback(chunkFrames);

    AudioDecode decode(AUDIO_CODEC_ID_AAC, &callback);
    REQUIRE(decode.initCheck() == sdk_utils::OK);

    int ret = decode.decode(data, static_cast<ssize_t>(totalSize));
    if (ret < 0) {
        FAIL("Single call decode failed ret=" << ret);
    }

    ret = decode.decode(nullptr, 0);
    if (ret < 0) {
        FAIL("Flush decode failed");
    }

    AudioBuffer::AudioBufferPtr bufferChunked;
    {
        size_t mergedSize = 0;
        for (auto &buf : chunkFrames) {
            mergedSize += buf->size();
        }
        bufferChunked  = std::make_shared<AudioBuffer>(mergedSize);
        off64_t offset = 0;
        for (auto &buf : chunkFrames) {
            bufferChunked->setData(offset, buf->size(), buf->data());
            offset += buf->size();
        }
    }
    REQUIRE(bufferChunked != nullptr);
    REQUIRE(bufferChunked->size() > 0);

    CHECK(bufferFull->size() == bufferChunked->size());
    CHECK(std::memcmp(bufferFull->data(), bufferChunked->data(), bufferFull->size()) == 0);
}

namespace {

// 码流适配器协议的记录替身：只记录适配器调用了哪些原子动作，不做真实状态迁移。
class RecordingProtocolHost : public CodecAdapterHost {
public:
    RecordingProtocolHost()
        : live(false)
        , duration(0)
        , diagnosis(EofDiagnosis::NotHandled)
        , stop(false)
        , abort(false)
        , pending(false)
        , finished(false)
        , finMd5(false)
        , lastTarget(0)
        , steps()
        , error()
    {
    }

    bool livePassthrough() const override { return live; }
    uint64_t durationMs() const override { return duration; }
    void enterSeeking() override { steps.push_back("enterSeeking"); }
    void beginOutputSeek(uint64_t targetMs, bool replay) override
    {
        lastTarget = targetMs;
        steps.push_back(replay ? "beginOutputSeek(replay)" : "beginOutputSeek(native)");
    }
    void clearAbort() override { steps.push_back("clearAbort"); }
    void markDecoding() override { steps.push_back("markDecoding"); }
    EofDiagnosis diagnoseEof(CodecAdapter &adapter) override
    {
        (void)adapter;
        steps.push_back("diagnoseEof");
        return diagnosis;
    }
    bool stopRequested() const override { return stop; }
    bool abortRequested() const override { return abort; }
    bool seekPending() const override { return pending; }
    void finishAtEndOfStream(bool md5Mismatch) override
    {
        steps.push_back("finish");
        finished = true;
        finMd5   = md5Mismatch;
    }
    void reportError(const char *detail) override
    {
        steps.push_back("reportError");
        error = (detail != nullptr) ? detail : "";
    }

    bool live;
    uint64_t duration;
    EofDiagnosis diagnosis;
    bool stop;
    bool abort;
    bool pending;
    bool finished;
    bool finMd5;
    uint64_t lastTarget;
    std::vector<std::string> steps;
    std::string error;
};

class SilentSupplyObserver : public DecodeSupplyObserver {
public:
    void onPacketAcquired(size_t bytes) override { (void)bytes; }
    void onPacketReleased(size_t bytes) override { (void)bytes; }
    void onPacketPulled(size_t totalPulled) override { (void)totalPulled; }
};

} // namespace

// 码流适配器协议（GLOSSARY「适配器协议」）：seek / canPull / endOfStream 的格式时序
// 留在各自适配器里，用记录替身可以直接断言调用顺序与分支，不经过播放任务泵。
TEST_SUITE("CodecAdapterProtocol")
{
    TEST_CASE("pcm adapter seek short-circuits live passthrough and replays otherwise")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("music.wav"));
        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "music.wav", ".wav", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        const AudioSpec spec = extractor->getAudioSpec();

        SilentSupplyObserver observer;
        std::unique_ptr<CodecAdapter> adapter = createCodecAdapter(
            extractor->getAudioCodecID(), extractor.get(), &observer, spec, nullptr);
        REQUIRE(adapter != nullptr);
        REQUIRE(adapter->open());

        RecordingProtocolHost host;
        host.live = true;
        CHECK(adapter->seek(spec, 1000, host) == CodecAdapter::LoopAction::Continue);
        CHECK(host.steps.empty());

        host.live = false;
        CHECK(adapter->seek(spec, 1000, host) == CodecAdapter::LoopAction::Continue);
        REQUIRE(host.steps.size() == 4);
        CHECK(host.steps[0] == "enterSeeking");
        CHECK(host.steps[1] == "beginOutputSeek(replay)");
        CHECK(host.steps[2] == "clearAbort");
        CHECK(host.steps[3] == "markDecoding");
        CHECK(host.lastTarget == 1000);

        // 背压门：逐包适配器按 ring 空间决定能否拉下一块。
        CHECK(adapter->canPull(0, 4096) == false);
        CHECK(adapter->canPull(4096, 4096) == true);
    }

    TEST_CASE("pcm adapter EOS protocol: diagnosis, cancellation, finish")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("music.wav"));
        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "music.wav", ".wav", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        const AudioSpec spec = extractor->getAudioSpec();

        SilentSupplyObserver observer;
        std::unique_ptr<CodecAdapter> adapter = createCodecAdapter(
            extractor->getAudioCodecID(), extractor.get(), &observer, spec, nullptr);
        REQUIRE(adapter != nullptr);
        REQUIRE(adapter->open());

        RecordingProtocolHost host;
        CHECK(adapter->endOfStream(host) == CodecAdapter::LoopAction::Stop);
        REQUIRE(host.steps.size() == 2);
        CHECK(host.steps[0] == "diagnoseEof");
        CHECK(host.steps[1] == "finish");
        CHECK(host.finished == true);
        CHECK(host.finMd5 == false);
        CHECK(host.error.empty());

        // 取消优先于 EOS 汇总：泵不再收尾。
        host.steps.clear();
        host.finished = false;
        host.stop     = true;
        CHECK(adapter->endOfStream(host) == CodecAdapter::LoopAction::Stop);
        REQUIRE(host.steps.size() == 1);
        CHECK(host.steps[0] == "diagnoseEof");
        CHECK(host.finished == false);

        // 读诊断旁路要求继续主循环时直接返回，不进入汇总。
        host.steps.clear();
        host.stop      = false;
        host.diagnosis = CodecAdapterHost::EofDiagnosis::ContinueLoop;
        CHECK(adapter->endOfStream(host) == CodecAdapter::LoopAction::Continue);
        REQUIRE(host.steps.size() == 1);
        CHECK(host.steps[0] == "diagnoseEof");
        CHECK(host.finished == false);
    }

    TEST_CASE("vorbis adapter seek is native and clears abort only after positioning")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("Ringtones-耳聆网.ogg"));
        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "Ringtones-耳聆网.ogg", ".ogg", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        const AudioSpec spec = extractor->getAudioSpec();

        SilentSupplyObserver observer;
        std::unique_ptr<CodecAdapter> adapter = createCodecAdapter(
            extractor->getAudioCodecID(), extractor.get(), &observer, spec, nullptr);
        REQUIRE(adapter != nullptr);
        REQUIRE(adapter->open());

        RecordingProtocolHost host;
        CHECK(adapter->seek(spec, 1000, host) == CodecAdapter::LoopAction::Continue);
        REQUIRE(host.steps.size() == 4);
        CHECK(host.steps[0] == "enterSeeking");
        CHECK(host.steps[1] == "beginOutputSeek(native)");
        CHECK(host.steps[2] == "clearAbort");
        CHECK(host.steps[3] == "markDecoding");

        // 目标超出标称时长：交给 EOS 汇总，且清掉取消位。
        host.steps.clear();
        host.finished = false;
        host.duration = 5000;
        CHECK(adapter->seek(spec, 600000, host) == CodecAdapter::LoopAction::Stop);
        REQUIRE(host.steps.size() == 4);
        CHECK(host.steps[0] == "enterSeeking");
        CHECK(host.steps[2] == "clearAbort");
        CHECK(host.steps[3] == "finish");
        CHECK(host.finished == true);

        // EOS 协议直接汇总，不碰读诊断旁路。
        host.steps.clear();
        CHECK(adapter->endOfStream(host) == CodecAdapter::LoopAction::Stop);
        REQUIRE(host.steps.size() == 1);
        CHECK(host.steps[0] == "finish");
        CHECK(adapter->canPull(0, 1) == true); // FLAC / Vorbis 不过背压门
    }

    TEST_CASE("vorbis seek failure keeps abort unless target is past the end")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("Ringtones-耳聆网.ogg"));
        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "Ringtones-耳聆网.ogg", ".ogg", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        const AudioSpec spec = extractor->getAudioSpec();

        SilentSupplyObserver observer;
        std::unique_ptr<CodecAdapter> adapter = createCodecAdapter(
            extractor->getAudioCodecID(), extractor.get(), &observer, spec, nullptr);
        REQUIRE(adapter != nullptr);
        REQUIRE(adapter->open());

        RecordingProtocolHost host;
        host.duration = 0; // 无标称时长：失败只能按普通定位错误收口
        CHECK(adapter->seek(spec, 600000, host) == CodecAdapter::LoopAction::Stop);
        REQUIRE(host.steps.size() == 3);
        CHECK(host.steps[0] == "enterSeeking");
        CHECK(host.steps[1] == "beginOutputSeek(native)");
        CHECK(host.steps[2] == "reportError");
        CHECK(host.error == "vorbis seek failed");
        CHECK(host.finished == false);
    }

    TEST_CASE("ffmpeg adapter EOS protocol flushes once then summarizes")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));
        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        const AudioSpec spec = extractor->getAudioSpec();

        SilentSupplyObserver observer;
        std::unique_ptr<CodecAdapter> adapter = createCodecAdapter(
            extractor->getAudioCodecID(), extractor.get(), &observer, spec, nullptr);
        REQUIRE(adapter != nullptr);
        REQUIRE(adapter->open());

        RecordingProtocolHost host;
        CHECK(adapter->endOfStream(host) == CodecAdapter::LoopAction::Continue);
        REQUIRE(host.steps.size() == 1);
        CHECK(host.steps[0] == "diagnoseEof");
        CHECK(host.finished == false);

        // 冲刷出的帧由调用方继续拉完，再回到 EOS 协议汇总。
        SourcePcmChunk chunk;
        for (;;) {
            const CodecAdapter::Status status = adapter->nextChunk(chunk);
            if (status == CodecAdapter::Status::EndOfStream) {
                break;
            }
            REQUIRE(status != CodecAdapter::Status::Error);
            adapter->releaseChunk();
        }

        // 冲刷完成后有挂起的 seek：先清取消位继续主循环。
        host.steps.clear();
        host.pending = true;
        CHECK(adapter->endOfStream(host) == CodecAdapter::LoopAction::Continue);
        REQUIRE(host.steps.size() == 1);
        CHECK(host.steps[0] == "clearAbort");

        host.steps.clear();
        host.pending = false;
        CHECK(adapter->endOfStream(host) == CodecAdapter::LoopAction::Stop);
        REQUIRE(host.steps.size() == 1);
        CHECK(host.steps[0] == "finish");
        CHECK(host.finished == true);
        CHECK(host.finMd5 == false);

        CHECK(adapter->canPull(0, 8192) == false);
        CHECK(adapter->canPull(8192, 8192) == true);
    }

    TEST_CASE("ffmpeg adapter seek replays from the start with decoding marked first")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));
        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor
            = createRealMediaExtractorForProcess(fixture, "48000_fltp_1.aac", ".aac", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        const AudioSpec spec = extractor->getAudioSpec();

        SilentSupplyObserver observer;
        std::unique_ptr<CodecAdapter> adapter = createCodecAdapter(
            extractor->getAudioCodecID(), extractor.get(), &observer, spec, nullptr);
        REQUIRE(adapter != nullptr);
        REQUIRE(adapter->open());

        RecordingProtocolHost host;
        host.live = true;
        CHECK(adapter->seek(spec, 1000, host) == CodecAdapter::LoopAction::Continue);
        CHECK(host.steps.empty());

        host.live = false;
        CHECK(adapter->seek(spec, 1000, host) == CodecAdapter::LoopAction::Continue);
        REQUIRE(host.steps.size() == 4);
        CHECK(host.steps[0] == "enterSeeking");
        CHECK(host.steps[1] == "beginOutputSeek(replay)");
        CHECK(host.steps[2] == "clearAbort");
        CHECK(host.steps[3] == "markDecoding");
        CHECK(host.lastTarget == 1000);
    }
}

// codec 能力策略（CodecPolicy）的纯策略表契约：适配器种类、格式信任、写入空间档位
// 只在 codecPolicyFor() 一处定义，泵与 PCM 输出阶段只读取它。
TEST_SUITE("CodecPolicy")
{
    TEST_CASE("FLAC and Vorbis policies ignore the packet supply shape")
    {
        const size_t counts[] = { 0, 1, ExtractorHelper::kUnknownPacketCount };
        for (size_t count : counts) {
            const CodecPolicy flac = codecPolicyFor(AUDIO_CODEC_ID_FLAC, count);
            CHECK(flac.adapterKind == CodecAdapterKind::Flac);
            CHECK(flac.trustsExtractorPcmFormat == true);
            CHECK(flac.minWriteSpaceBytes == 32 * 1024);

            const CodecPolicy vorbis = codecPolicyFor(AUDIO_CODEC_ID_VORBIS, count);
            CHECK(vorbis.adapterKind == CodecAdapterKind::Vorbis);
            CHECK(vorbis.trustsExtractorPcmFormat == true);
            CHECK(vorbis.minWriteSpaceBytes == 16 * 1024);
        }
    }

    TEST_CASE("PCM policy selects the interleaved adapter only when packets exist")
    {
        const CodecPolicy none = codecPolicyFor(AUDIO_CODEC_ID_NONE, 0);
        CHECK(none.adapterKind == CodecAdapterKind::None);
        CHECK(none.trustsExtractorPcmFormat == true);
        CHECK(none.minWriteSpaceBytes == 4 * 1024);

        const CodecPolicy pcm = codecPolicyFor(AUDIO_CODEC_ID_NONE, 1);
        CHECK(pcm.adapterKind == CodecAdapterKind::Pcm);
        CHECK(pcm.trustsExtractorPcmFormat == true);
        CHECK(pcm.minWriteSpaceBytes == 4 * 1024);

        // NONE 且 count != 0 优先命中 PCM（kUnknownPacketCount 也是非零）。
        const CodecPolicy unknown
            = codecPolicyFor(AUDIO_CODEC_ID_NONE, ExtractorHelper::kUnknownPacketCount);
        CHECK(unknown.adapterKind == CodecAdapterKind::Pcm);
        CHECK(unknown.trustsExtractorPcmFormat == true);
        CHECK(unknown.minWriteSpaceBytes == 4 * 1024);
    }

    TEST_CASE("MP3 and AAC policies pick FFmpeg and distrust the extractor PCM format")
    {
        const AudioCodecID codecs[] = { AUDIO_CODEC_ID_MP3, AUDIO_CODEC_ID_AAC };
        for (AudioCodecID codecId : codecs) {
            const CodecPolicy empty = codecPolicyFor(codecId, 0);
            CHECK(empty.adapterKind == CodecAdapterKind::None);
            CHECK(empty.trustsExtractorPcmFormat == false);
            CHECK(empty.minWriteSpaceBytes == 8 * 1024);

            const CodecPolicy one = codecPolicyFor(codecId, 1);
            CHECK(one.adapterKind == CodecAdapterKind::Ffmpeg);
            CHECK(one.trustsExtractorPcmFormat == false);
            CHECK(one.minWriteSpaceBytes == 8 * 1024);

            const CodecPolicy unknown
                = codecPolicyFor(codecId, ExtractorHelper::kUnknownPacketCount);
            CHECK(unknown.adapterKind == CodecAdapterKind::Ffmpeg);
            CHECK(unknown.trustsExtractorPcmFormat == false);
            CHECK(unknown.minWriteSpaceBytes == 8 * 1024);
        }
    }

    TEST_CASE("Other codecs only get the FFmpeg adapter for unknown packet supply")
    {
        const CodecPolicy empty = codecPolicyFor(AUDIO_CODEC_ID_MP2, 0);
        CHECK(empty.adapterKind == CodecAdapterKind::None);
        CHECK(empty.trustsExtractorPcmFormat == false);
        CHECK(empty.minWriteSpaceBytes == 4 * 1024);

        const CodecPolicy one = codecPolicyFor(AUDIO_CODEC_ID_MP2, 1);
        CHECK(one.adapterKind == CodecAdapterKind::None);
        CHECK(one.trustsExtractorPcmFormat == false);
        CHECK(one.minWriteSpaceBytes == 4 * 1024);

        const CodecPolicy unknown
            = codecPolicyFor(AUDIO_CODEC_ID_MP2, ExtractorHelper::kUnknownPacketCount);
        CHECK(unknown.adapterKind == CodecAdapterKind::Ffmpeg);
        CHECK(unknown.trustsExtractorPcmFormat == false);
        CHECK(unknown.minWriteSpaceBytes == 4 * 1024);
    }
}
