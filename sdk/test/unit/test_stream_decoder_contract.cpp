#define private public
#include <AudioStreamDecoder.h>
#undef private

#include <AudioBuffer.h>
#include <AudioCommon.hpp>
#include <AudioRingBuffer.h>
#include <ExtractorHelper.hpp>
#include <doctest/doctest.h>

namespace {

AudioSpec makeDeviceSpec()
{
    AudioSpec spec;
    spec.sampleRate     = 44100;
    spec.numChannel     = 2;
    spec.bitsPerSample  = 16;
    spec.bytesPerSample = 2;
    spec.format         = AudioFormatS16;
    return spec;
}

class ContractExtractor : public ExtractorHelper {
public:
    ContractExtractor(AudioCodecID codecId, const AudioSpec &spec)
        : m_codecId(codecId)
        , m_spec(spec)
        , m_metaData(std::make_shared<AudioBuffer>(16))
    {
    }

    // 没有真实数据源/包工厂：这些用例只验证格式信任策略与首帧覆盖，
    // 走 start(extractor, false) 不进入解码线程。
    sdk_utils::status_t initCheck() override { return sdk_utils::OK; }
    AudioSpec getAudioSpec() override { return m_spec; }
    AudioCodecID getAudioCodecID() override { return m_codecId; }
    AudioBuffer::AudioBufferPtr getMetaData() override { return m_metaData; }
    DataSourceBase *getDataSource() override { return nullptr; }
    off64_t getDataSize() override
    {
        return m_metaData ? static_cast<off64_t>(m_metaData->size()) : 0;
    }
    off64_t getAudioDataOffset() override { return 0; }

private:
    AudioCodecID m_codecId;
    AudioSpec m_spec;
    AudioBuffer::AudioBufferPtr m_metaData;
};

class NoCancelProbe : public DecodeCancelProbe {
public:
    bool cancelRequested() const override { return false; }
};

} // namespace

TEST_SUITE("AudioStreamDecoder format trust policy")
{
    TEST_CASE("generic ffmpeg codec defers guessed pcm format but keeps bits per sample")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDeviceSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        AudioSpec guessed = devSpec;
        ContractExtractor extractor(AUDIO_CODEC_ID_AAC, guessed);

        REQUIRE(decoder.start(&extractor, false) == sdk_utils::OK);
        const AudioSpec &src = decoder.m_output.sourceSpec();
        CHECK(src.sampleRate == guessed.sampleRate);
        CHECK(src.numChannel == guessed.numChannel);
        CHECK(src.format == AudioFormatUnknown);
        CHECK(src.bytesPerSample == 0);
        CHECK(src.bitsPerSample == guessed.bitsPerSample);
        REQUIRE(decoder.m_output.resamplerArmed());
        CHECK(decoder.m_output.resamplerCreated() == false);
    }

    TEST_CASE("trusted pcm extractor keeps extractor audio format")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDeviceSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        AudioSpec guessed = devSpec;
        ContractExtractor extractor(AUDIO_CODEC_ID_NONE, guessed);

        REQUIRE(decoder.start(&extractor, false) == sdk_utils::OK);
        const AudioSpec &src = decoder.m_output.sourceSpec();
        CHECK(src.format == guessed.format);
        CHECK(src.bytesPerSample == guessed.bytesPerSample);
        CHECK(src.bitsPerSample == guessed.bitsPerSample);
        // 规格 6.2 S3：工厂**无条件**建（#39 之前这里是 `isInit() == false`）。
        // 声明值恰好等于设备规格时也要建，否则首帧实测值永远覆盖不上去；
        // 只是不提前 Value()——规格相同就用不到重采样器。
        CHECK(decoder.m_output.resamplerArmed() == true);
        CHECK(decoder.m_output.resamplerCreated() == false);
    }

    TEST_CASE("first decode callback promotes actual pcm format for generic ffmpeg codec")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDeviceSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        AudioSpec guessed = devSpec;
        ContractExtractor extractor(AUDIO_CODEC_ID_AAC, guessed);
        REQUIRE(decoder.start(&extractor, false) == sdk_utils::OK);

        float sample        = 0.0f;
        uint8_t *lineData[] = { reinterpret_cast<uint8_t *>(&sample) };
        int lineSizes[]     = { static_cast<int>(sizeof(sample)) };

        AudioDecodeSpec out;
        out.spec.sampleRate     = 48000;
        out.spec.numChannel     = 1;
        out.spec.bitsPerSample  = 32;
        out.spec.bytesPerSample = 4;
        out.spec.format         = AudioFormatFLT32;
        out.spec.samples        = 1;
        out.lineData            = lineData;
        out.lineSize            = lineSizes;

        SourcePcmChunk chunk;
        chunk.layout   = SourcePcmChunk::Layout::Planar;
        chunk.spec     = out.spec;
        chunk.lineData = out.lineData;
        NoCancelProbe probe;
        decoder.m_output.writeChunk(chunk, probe);

        const AudioSpec &src = decoder.m_output.sourceSpec();
        CHECK(src.sampleRate == 48000);
        CHECK(src.numChannel == 1);
        CHECK(src.format == AudioFormatFLT32);
        CHECK(src.bytesPerSample == 4);
        CHECK(src.bitsPerSample == 32);
    }
}

// 票 #304：stop() 必须在 join 之后清空**未被消费**的 seek 槽。槽里残留目标时
// cancelRequested() 会一直为真（#59 单槽语义：槽内有值即取消信号），IDLE 任务会被
// 报成仍在取消中。判据刻意不启解码线程、不依赖真实素材：写槽 → stop() → 槽回到 -1。
TEST_SUITE("AudioStreamDecoder seek slot contract")
{
    TEST_CASE("stop clears an unconsumed seek slot")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDeviceSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        decoder.setPendingSeekForTest(4200);
        // 前置断言：槽确实被写进去了。钩子或内存序失效时这条先红，
        // 不会让后面的「已清空」变成空判。
        CHECK(decoder.pendingSeekMsForTest() == 4200);

        decoder.stop();

        CHECK(decoder.pendingSeekMsForTest() == -1);
    }
}
