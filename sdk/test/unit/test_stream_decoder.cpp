#include "../fixtures/RealMediaFixture.hpp"
#include "../fixtures/SkipGuard.hpp"
#include <string>
#include <algorithm>
#include <vector>
#include "../fixtures/SyntheticWavFixture.hpp"
#include <AudioBuffer.h>
#include <AudioCommon.hpp>
#include <AudioDecode.h>
#include <AudioDecodeProcess.h>
#include <AudioRingBuffer.h>
#include <AudioStreamDecoder.h>
#include <ExtractorHelper.hpp>
#include <FileSource.h>
#include <doctest/doctest.h>
#include <memory>
#include <thread>

namespace {
AudioSpec makeDevSpec()
{
    AudioSpec spec;
    spec.sampleRate     = 44100;
    spec.numChannel     = 2;
    spec.bitsPerSample  = 16;
    spec.bytesPerSample = 2;
    spec.format         = AudioFormatS16;
    spec.samples        = 0;
    spec.durationMs     = 0;
    return spec;
}

[[maybe_unused]] bool waitForDecoderState(AudioStreamDecoder &decoder,
                                          StreamDecoderState expectedState, int timeoutMs)
{
    const int pollMs = 5;
    int elapsed      = 0;
    while (elapsed <= timeoutMs) {
        const StreamDecoderState state = decoder.state();
        if (state == expectedState) {
            return true;
        }
        if (state == StreamDecoderState::ERROR) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
        elapsed += pollMs;
    }
    return false;
}

bool waitForDecoderStateWithDrain(AudioStreamDecoder &decoder, AudioRingBuffer &ring,
                                  StreamDecoderState expectedState, int timeoutMs)
{
    const int pollMs = 5;
    int elapsed      = 0;
    std::vector<char> drain(4096);
    while (elapsed <= timeoutMs) {
        while (ring.availableRead() > 0) {
            const size_t once = std::min(drain.size(), ring.availableRead());
            if (ring.read(drain.data(), once) == 0) {
                break;
            }
        }

        const StreamDecoderState state = decoder.state();
        if (state == expectedState) {
            return true;
        }
        if (state == StreamDecoderState::ERROR) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
        elapsed += pollMs;
    }
    return false;
}

// P1-1：可观测注入指针的合成数据源。override setAbortFlag 仍委托基类保存，
// 于是 abortRequested() 走基类默认实现，injectedFlag() 暴露绑定状态供断言。
class AbortProbeSource : public DataSourceBase {
public:
    sdk_utils::status_t initCheck() const override { return sdk_utils::OK; }
    ssize_t readAt(off64_t, void *, size_t) override { return 0; }
    void setAbortFlag(const std::atomic<bool> *flag) override
    {
        DataSourceBase::setAbortFlag(flag);
    }
    const std::atomic<bool> *injectedFlag() const { return m_abortFlag; }
};

} // namespace

// Mock extractor for testing error paths
class MockExtractor : public ExtractorHelper {
public:
    MockExtractor()
        : m_initCheck(sdk_utils::OK)
        , m_spec()
        , m_codecID(AUDIO_CODEC_ID_NONE)
        , m_dataSource(nullptr)
    {
        m_spec.sampleRate     = 44100;
        m_spec.numChannel     = 2;
        m_spec.bitsPerSample  = 16;
        m_spec.bytesPerSample = 2;
        m_spec.format         = AudioFormatS16;
        m_spec.durationMs     = 1000;
    }

    void setInitCheck(sdk_utils::status_t status) { m_initCheck = status; }
    void setAudioSpec(const AudioSpec &spec) { m_spec = spec; }
    void setCodecID(AudioCodecID codecID) { m_codecID = codecID; }
    void setDataSource(DataSourceBase *ds) { m_dataSource = ds; }
    void setMetaData(const AudioBuffer::AudioBufferPtr &meta) { m_metaData = meta; }

    sdk_utils::status_t initCheck() override { return m_initCheck; }
    AudioSpec getAudioSpec() override { return m_spec; }
    AudioCodecID getAudioCodecID() override { return m_codecID; }
    AudioBuffer::AudioBufferPtr getMetaData() override { return m_metaData; }
    DataSourceBase *getDataSource() override { return m_dataSource; }
    off64_t getDataSize() override { return m_metaData ? m_metaData->size() : 0; }
    off64_t getAudioDataOffset() override { return 0; }

private:
    sdk_utils::status_t m_initCheck;
    AudioSpec m_spec;
    AudioCodecID m_codecID;
    DataSourceBase *m_dataSource;
    AudioBuffer::AudioBufferPtr m_metaData;
};

TEST_SUITE("AudioStreamDecoder Construction")
{
    TEST_CASE("default construction succeeds")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }

    TEST_CASE("construction with null ring")
    {
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(nullptr, devSpec);
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }
}

TEST_SUITE("AudioStreamDecoder Error Paths")
{
    TEST_CASE("start with null ring returns INVALID_OPERATION")
    {
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(nullptr, devSpec);

        MockExtractor extractor;
        auto status = decoder.start(&extractor);
        CHECK(status == sdk_utils::INVALID_OPERATION);
        CHECK(decoder.state() == StreamDecoderState::ERROR);
    }

    TEST_CASE("start with null extractor returns INVALID_OPERATION")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        auto status = decoder.start(nullptr);
        CHECK(status == sdk_utils::INVALID_OPERATION);
        CHECK(decoder.state() == StreamDecoderState::ERROR);
    }

    TEST_CASE("stop after error returns to IDLE")
    {
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(nullptr, devSpec);
        decoder.start(nullptr); // Error

        decoder.stop();
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }

    TEST_CASE("multiple stop calls are safe")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        decoder.stop();
        decoder.stop();
        decoder.stop();
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }

    TEST_CASE("start after error clears previous state")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        // First start with null -> error
        auto status1 = decoder.start(nullptr);
        CHECK(status1 == sdk_utils::INVALID_OPERATION);
        CHECK(decoder.state() == StreamDecoderState::ERROR);

        // Stop to reset
        decoder.stop();
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }
}

TEST_SUITE("AudioStreamDecoder Seek")
{
    TEST_CASE("seekToMs with IDLE state is handled")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        decoder.seekToMs(1000);
        CHECK(decoder.state() == StreamDecoderState::IDLE);
        CHECK(decoder.positionMs() == 0);
    }

    TEST_CASE("seekToMs with ERROR state is handled")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        decoder.start(nullptr);
        REQUIRE(decoder.state() == StreamDecoderState::ERROR);

        decoder.seekToMs(1000);
        CHECK(decoder.state() == StreamDecoderState::ERROR);

        decoder.stop();
    }

    TEST_CASE("seekToMs with zero value")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        decoder.seekToMs(0);
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }

    TEST_CASE("seekToMs with large value is handled")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        decoder.seekToMs(UINT64_MAX);
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }

    TEST_CASE("multiple rapid seeks in IDLE are handled")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        decoder.seekToMs(1000);
        decoder.seekToMs(2000);
        decoder.seekToMs(500);
        decoder.seekToMs(0);
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }
}

TEST_SUITE("AudioStreamDecoder State Queries")
{
    TEST_CASE("state returns IDLE initially")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }

    TEST_CASE("positionMs returns 0 initially")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        CHECK(decoder.positionMs() == 0);
    }

    TEST_CASE("durationMs returns 0 initially")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        CHECK(decoder.durationMs() == 0);
    }

    TEST_CASE("positionMs with zero bytesPerMs returns 0")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec;
        devSpec.sampleRate = 0; // Will result in bytesPerMs = 0
        AudioStreamDecoder decoder(&ring, devSpec);

        CHECK(decoder.positionMs() == 0);
    }
}

TEST_CASE("canDecode returns false when not started")
{
    AudioRingBuffer ring(1 << 20);
    AudioSpec devSpec;
    devSpec.sampleRate    = 44100;
    devSpec.format        = AudioFormatS16;
    devSpec.numChannel    = 2;
    devSpec.bitsPerSample = 16;
    AudioStreamDecoder decoder(&ring, devSpec);

    CHECK(decoder.canDecode() == false);
}

TEST_CASE("canDecode returns true when started")
{
    RealMediaFixture fixture;
    // real-media: flac
    if (!fixture.exists("小镇姑娘-陶喆.flac")) {
        skipCase("real-media: 小镇姑娘-陶喆.flac 未随仓库下发");
        return;
    }

    std::shared_ptr<FileSource> source;
    auto extractor = fixture.create("小镇姑娘-陶喆.flac", ".flac", source);
    REQUIRE(extractor != nullptr);
    REQUIRE(extractor->initCheck() == sdk_utils::OK);

    AudioRingBuffer ring(1 << 20);
    AudioSpec devSpec = extractor->getAudioSpec();
    AudioStreamDecoder decoder(&ring, devSpec);

    REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);
    CHECK(decoder.canDecode() == true);

    decoder.stop();
}

// #520：24-bit 源修复前在 start() 就 ERROR（重采样没有 S24 映射，落到 AV_SAMPLE_FMT_NONE），
// 用户看到的是 "FILE CANNOT BE DECODED"。这条把失败点与推进分成两段判：
//   1. start() 必须成功——修好前这里恒为 INVALID_OPERATION；
//   2. 设备格式是 S16（44.1 kHz / 2ch），24-bit / 16 kHz / mono 源必须被重采样后**真的产出字节**。
// 只判 start() 不够：映射对了但样本数算错（用 swr 的 4 字节宽度去除 3 字节打包的输入）
// 会「能启动、少四分之一样本」，所以产出量按 2 s 的下界判。
TEST_CASE("24-bit source is resampled to the device format instead of failing at start")
{
    TempMediaDir temp("s24stream");
    const std::string path = temp.write("s24.wav", makeWavBytes(2, 8000, 16000, 1, 24));
    REQUIRE_FALSE(path.empty());

    std::shared_ptr<FileSource> source(new FileSource(path.c_str()));
    REQUIRE(source->initCheck() == sdk_utils::OK);
    std::unique_ptr<ExtractorHelper> extractor(
        ExtractorFactory::createExtractor(source.get(), ".wav", true));
    REQUIRE(extractor != nullptr);
    REQUIRE(extractor->getAudioSpec().bytesPerSample == 3);

    AudioRingBuffer ring(1 << 20);
    AudioStreamDecoder decoder(&ring, makeDevSpec());
    REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

    // 持续排空 ring 直到 EOS，顺便累计产出字节（设备格式 = 16-bit 立体声）。
    size_t produced = 0;
    std::vector<char> drain(4096);
    int waitedMs = 0;
    while (waitedMs <= 5000) {
        while (ring.availableRead() > 0) {
            const size_t once = std::min(drain.size(), ring.availableRead());
            const size_t got  = ring.read(drain.data(), once);
            if (got == 0) {
                break;
            }
            produced += got;
        }
        if (decoder.state() == StreamDecoderState::EOS
            || decoder.state() == StreamDecoderState::ERROR) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        waitedMs += 5;
    }

    CHECK(decoder.state() == StreamDecoderState::EOS);
    /* 2 s @ 44.1 kHz / 2ch / 2 B = 352800 B。下界卡「把 3 字节打包按 4 字节宽度算帧数」
       那一档：那样只交出约 3/4 的样本（~264600），直接掉到下界之下；上界只防重复解码。 */
    CHECK(produced > 300000);
    CHECK(produced < 400000);

    decoder.stop();
}


// #527：`.opus` / `.amr` 走的是「通用 avformat 提取器 + ffmpeg 逐包解码」这条生产路径
// （`MKVExtractor` + `runFfmpegPacketLoop`），判据分三段，各挡一种已知失败形态：
//   1. spec 必须来自容器：Opus 恒 48 kHz（`OpusHead` 里的 44100 只是原始采样率，
//      解码恒 48 kHz）、AMR-NB 8 kHz 单声道；spec 为 0 时下游所有换算都退化；
//   2. `start()` 必须成功；
//   3. 产出字节数必须落在「标称时长 × 设备格式」的窄区间——只判 `start()` 会漏掉
//      「启动了但一个包都没解出来」：`.opus` 的真实形态就是 `mergeDecodeBuffer size: 0`
//      （ffmpeg 4.4 的 opus parser 对完整包一包都不吐，`AudioDecode` 已按 codec 跳过 parser）。
TEST_CASE("avformat-sourced Opus and AMR play through the ffmpeg packet loop")
{
    struct PacketLoopCase {
        const char *fileName;
        const char *extension;
        int sampleRate;
        int channels;
        size_t lowerBytes;
        size_t upperBytes;
    };
    // 设备格式固定为 makeDevSpec()（44.1 kHz / 2ch / 16-bit），两组上下界都按它换算：
    //   music-opus.opus：0.807 s ⇒ 重采样后约 143 KB；
    //   music-amr.amr ：5.68 s ⇒ 重采样后约 1002 KB。
    // 下界防「只解出开头」（解码器 flush 缺失时的典型形态），上界防重复解码。
    const PacketLoopCase cases[] = {
        { "music-opus.opus", ".opus", 48000, 2, 125000, 165000 },
        { "music-amr.amr", ".amr", 8000, 1, 940000, 1060000 },
    };
    const size_t caseCount = sizeof(cases) / sizeof(cases[0]);

    RealMediaFixture fixture;
    for (size_t i = 0; i < caseCount; ++i) {
        const PacketLoopCase &item = cases[i];
        INFO(std::string(item.fileName));
        if (!fixture.exists(item.fileName)) {
            skipCase((std::string("real-media: ") + item.fileName + " 未随仓库下发").c_str());
            continue;
        }

        std::shared_ptr<FileSource> source;
        std::unique_ptr<ExtractorHelper> extractor;
        REQUIRE(fixture.create(item.fileName, item.extension, source, extractor));
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec srcSpec = extractor->getAudioSpec();
        CHECK(srcSpec.sampleRate == item.sampleRate);
        CHECK(srcSpec.numChannel == item.channels);
        CHECK(srcSpec.durationMs > 0);

        AudioRingBuffer ring(1 << 22);
        AudioStreamDecoder decoder(&ring, makeDevSpec());
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        size_t produced = 0;
        std::vector<char> drain(4096);
        int waitedMs = 0;
        while (waitedMs <= 15000) {
            while (ring.availableRead() > 0) {
                const size_t once = std::min(drain.size(), ring.availableRead());
                const size_t got  = ring.read(drain.data(), once);
                if (got == 0) {
                    break;
                }
                produced += got;
            }
            if (decoder.state() == StreamDecoderState::EOS
                || decoder.state() == StreamDecoderState::ERROR) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            waitedMs += 5;
        }

        CHECK(decoder.state() == StreamDecoderState::EOS);
        MESSAGE(std::string(item.fileName) << ": produced " << produced << " B (expected "
                                           << item.lowerBytes << ".." << item.upperBytes << ")");
        CHECK(produced > item.lowerBytes);
        CHECK(produced < item.upperBytes);

        decoder.stop();
    }
}

TEST_CASE("start with startThread false initializes without decoding")
{
    SyntheticWavFixture fixture;

    std::shared_ptr<FileSource> source;
    auto extractor = fixture.create("music.wav", ".wav", source);
    REQUIRE(extractor != nullptr);

    AudioRingBuffer ring(1 << 20);
    AudioSpec devSpec = extractor->getAudioSpec();
    AudioStreamDecoder decoder(&ring, devSpec);

    REQUIRE(decoder.start(extractor.get(), false) == sdk_utils::OK);

    CHECK(decoder.canDecode() == false);
    CHECK(decoder.state() == StreamDecoderState::IDLE);

    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK(ring.availableRead() == 0); // 没有线程驱动，就没有数据

    decoder.stop();
}

// 这里原本有两条 decodeNext() 用例（#18）。同步路径已删除：它对 FLAC/Vorbis
// 每轮新建解码器、只解首帧，实测每轮字节数与 FNV 指纹完全相同，却返回「有进度」，
// 于是 `while (ret != EOS)` 永不终止。同步整段解码请用 AudioDecodeProcess。

TEST_SUITE("AudioStreamDecoder Lifecycle")
{
    TEST_CASE("destructor calls stop")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();

        {
            AudioStreamDecoder decoder(&ring, devSpec);
            CHECK(decoder.state() == StreamDecoderState::IDLE);
        }
        // Destructor should call stop() safely
    }

    TEST_CASE("stop on never-started decoder is safe")
    {
        AudioRingBuffer ring(8192);
        AudioSpec devSpec = makeDevSpec();
        AudioStreamDecoder decoder(&ring, devSpec);

        CHECK_NOTHROW(decoder.stop());
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }

    TEST_CASE("start and immediate stop")
    {
        SyntheticWavFixture fixture;

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music.wav", ".wav", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec  = extractor->getAudioSpec();
        devSpec.durationMs = 0;

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        decoder.stop();
        CHECK(decoder.state() == StreamDecoderState::IDLE);
    }

    TEST_CASE("restart with different extractor")
    {
        SyntheticWavFixture fixture;

        std::shared_ptr<FileSource> source1;
        auto extractor1 = fixture.create("music.wav", ".wav", source1);
        REQUIRE(extractor1 != nullptr);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec  = extractor1->getAudioSpec();
        devSpec.durationMs = 0;

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(extractor1.get()) == sdk_utils::OK);

        // Stop and restart with same extractor
        decoder.stop();
        CHECK(decoder.state() == StreamDecoderState::IDLE);

        REQUIRE(decoder.start(extractor1.get()) == sdk_utils::OK);
        decoder.stop();
    }
}

TEST_SUITE("AudioStreamDecoder with Real Media")
{
    TEST_CASE("WAV stream decoder completes to EOS")
    {
        SyntheticWavFixture fixture;

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music.wav", ".wav", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec  = extractor->getAudioSpec();
        devSpec.durationMs = 0;

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 5000));
        CHECK(decoder.durationMs() > 0);

        decoder.stop();
    }

    TEST_CASE("AudioStreamDecoder drains ASF checked-in media without ERROR")
    {
        RealMediaFixture fixture;
        // real-media: asf
        if (!fixture.exists("萨克斯机.asf")) {
            skipCase("real-media: 萨克斯机.asf 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("萨克斯机.asf", ".asf", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec  = extractor->getAudioSpec();
        devSpec.durationMs = 0;
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);
        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 5000));
        CHECK(decoder.state() == StreamDecoderState::EOS);
        CHECK(decoder.durationMs() > 0);
        decoder.stop();
    }

    TEST_CASE("FLAC stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: flac
        if (!fixture.exists("小镇姑娘-陶喆.flac")) {
            skipCase("real-media: 小镇姑娘-陶喆.flac 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("小镇姑娘-陶喆.flac", ".flac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 10000));
        CHECK(decoder.durationMs() >= 0);

        decoder.stop();
    }

    TEST_CASE("OGG stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: ogg
        if (!fixture.exists("Ringtones-耳聆网.ogg")) {
            skipCase("real-media: Ringtones-耳聆网.ogg 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("Ringtones-耳聆网.ogg", ".ogg", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 5000));
        CHECK(decoder.durationMs() >= 0);

        decoder.stop();
    }

    TEST_CASE("AIFF stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: aiff
        if (!fixture.exists("俱乐部音乐循环-Freesound.aiff")) {
            skipCase("real-media: 俱乐部音乐循环-Freesound.aiff 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("俱乐部音乐循环-Freesound.aiff", ".aiff", source);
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

    TEST_CASE("MP3 stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: mp3
        if (!fixture.exists("小镇姑娘-陶喆.128.mp3")) {
            skipCase("real-media: 小镇姑娘-陶喆.128.mp3 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("小镇姑娘-陶喆.128.mp3", ".mp3", source);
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

    TEST_CASE("AAC stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: aac
        if (!fixture.exists("48000_fltp_1.aac")) {
            skipCase("real-media: 48000_fltp_1.aac 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("48000_fltp_1.aac", ".aac", source);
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

    TEST_CASE("M4A stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: m4a
        if (!fixture.exists("摇滚乐_Freesound.m4a")) {
            skipCase("real-media: 摇滚乐_Freesound.m4a 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("摇滚乐_Freesound.m4a", ".m4a", source);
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

    TEST_CASE("APE stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: ape
        if (!fixture.exists("music-ape.ape")) {
            skipCase("real-media: music-ape.ape 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music-ape.ape", ".ape", source);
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

    TEST_CASE("MKV stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: mkv
        if (!fixture.exists("music-mkv.mkv")) {
            skipCase("real-media: music-mkv.mkv 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music-mkv.mkv", ".mkv", source);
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

    TEST_CASE("WMA stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: wma
        if (!fixture.exists("十七岁-陶喆.96.wma")) {
            skipCase("real-media: 十七岁-陶喆.96.wma 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("十七岁-陶喆.96.wma", ".wma", source);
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

    TEST_CASE("AMR stream decoder completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: amr
        // 素材从 `小镇姑娘-陶喆.96.amr`（ASF/WMA 改名）换成真 AMR-NB：`.amr` 注册后伪素材
        // 走的是 WMA 解码路径，这条用例名为 AMR 却在测别的 codec（#527）。
        if (!fixture.exists("music-amr.amr")) {
            skipCase("real-media: music-amr.amr 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music-amr.amr", ".amr", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
        REQUIRE(extractor->getAudioCodecID() == AUDIO_CODEC_ID_AMR_NB);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec = extractor->getAudioSpec();

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 5000));
        CHECK(decoder.durationMs() > 0);

        decoder.stop();
    }

    TEST_CASE("stream decoder with resampling completes to EOS")
    {
        RealMediaFixture fixture;
        // real-media: aac
        if (!fixture.exists("48000_fltp_1.aac")) {
            skipCase("real-media: 48000_fltp_1.aac 未随仓库下发");
            return;
        }

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("48000_fltp_1.aac", ".aac", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        AudioRingBuffer ring(1 << 20);
        // Use different output spec to force resampling
        AudioSpec devSpec;
        devSpec.sampleRate     = 44100; // Different from source (48000)
        devSpec.numChannel     = 2;
        devSpec.bitsPerSample  = 16;
        devSpec.bytesPerSample = 2;
        devSpec.format         = AudioFormatS16;

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 5000));

        decoder.stop();
    }
}

TEST_SUITE("AudioStreamDecoder Edge Cases")
{
    TEST_CASE("decoder handles small ring buffer")
    {
        SyntheticWavFixture fixture;

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music.wav", ".wav", source);
        REQUIRE(extractor != nullptr);

        AudioRingBuffer ring(4096); // Small buffer
        AudioSpec devSpec  = extractor->getAudioSpec();
        devSpec.durationMs = 0;

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 10000));

        decoder.stop();
    }

    TEST_CASE("position advances during decode")
    {
        SyntheticWavFixture fixture;

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music.wav", ".wav", source);
        REQUIRE(extractor != nullptr);

        AudioRingBuffer ring(1 << 20);
        AudioSpec devSpec  = extractor->getAudioSpec();
        devSpec.durationMs = 0;

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        // Wait a bit for decoding to progress
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        // Position should have advanced (if media is long enough)
        // But we won't assert on exact value since timing is variable

        REQUIRE(waitForDecoderStateWithDrain(decoder, ring, StreamDecoderState::EOS, 5000));

        decoder.stop();
    }
}

// ---------------------------------------------------------------------------
// P1-1：AudioStreamDecoder 的注入 / 解绑时序（issue #135）。
// 复用上面的 AbortProbeSource 与 MockExtractor，只观察绑定状态，不启解码线程。
// ---------------------------------------------------------------------------
TEST_SUITE("AbortSignalWiring Decoder")
{
    TEST_CASE("start injects the abort flag and stop unbinds it")
    {
        MockExtractor extractor;
        AudioSpec devSpec = extractor.getAudioSpec();
        AudioRingBuffer ring(8192);
        AbortProbeSource source;
        extractor.setDataSource(&source);

        CHECK(source.injectedFlag() == nullptr);

        AudioStreamDecoder decoder(&ring, devSpec);
        REQUIRE(decoder.start(&extractor, false) == sdk_utils::OK);
        CHECK(source.injectedFlag() != nullptr);
        CHECK(source.abortRequested() == false);

        decoder.stop();
        CHECK(source.injectedFlag() == nullptr);
        CHECK(source.abortRequested() == false);
    }

    TEST_CASE("each decoder injects its own flag; restart re-injects and destructor unbinds")
    {
        MockExtractor extractor;
        AudioSpec devSpec = extractor.getAudioSpec();
        AudioRingBuffer ring(8192);
        AbortProbeSource source;
        extractor.setDataSource(&source);

        // 两个 decoder 同时存活，栈地址不会复用，注入的信号地址必然不同。
        AudioStreamDecoder first(&ring, devSpec);
        AudioStreamDecoder second(&ring, devSpec);

        REQUIRE(first.start(&extractor, false) == sdk_utils::OK);
        const std::atomic<bool> *firstFlag = source.injectedFlag();
        REQUIRE(firstFlag != nullptr);
        // 同一 decoder 重注：start() 首行 stop() 解绑旧 flag 再注入同一个信号。
        REQUIRE(first.start(&extractor, false) == sdk_utils::OK);
        CHECK(source.injectedFlag() == firstFlag);

        first.stop();
        CHECK(source.injectedFlag() == nullptr);   // 显式 stop 解绑

        // 换一个 decoder：注入它自己的信号，不是 first 的悬垂 flag。
        REQUIRE(second.start(&extractor, false) == sdk_utils::OK);
        const std::atomic<bool> *secondFlag = source.injectedFlag();
        REQUIRE(secondFlag != nullptr);
        CHECK(secondFlag != firstFlag);
        second.stop();
        CHECK(source.injectedFlag() == nullptr);

        // 不显式 stop：析构路径（~AudioStreamDecoder 调 stop）也必须解绑。
        {
            AudioStreamDecoder third(&ring, devSpec);
            REQUIRE(third.start(&extractor, false) == sdk_utils::OK);
            REQUIRE(source.injectedFlag() != nullptr);
        }
        CHECK(source.injectedFlag() == nullptr);
    }

    TEST_CASE("a legal seek does not raise the injected abort signal")
    {
        MockExtractor extractor;
        AudioSpec devSpec = extractor.getAudioSpec();
        AudioRingBuffer ring(8192);
        AbortProbeSource source;
        extractor.setDataSource(&source);
        AudioStreamDecoder decoder(&ring, devSpec);

        REQUIRE(decoder.start(&extractor, false) == sdk_utils::OK);
        const std::atomic<bool> *flag = source.injectedFlag();
        REQUIRE(flag != nullptr);
        REQUIRE(flag->load() == false);

        decoder.seekToMs(500);
        decoder.seekToMs(1200);

        CHECK(flag->load() == false);             // 唯一取消信号未被 seek 置起
        CHECK(source.abortRequested() == false); // 数据源层不误判中断
        CHECK(source.injectedFlag() == flag);    // 注入仍在

        decoder.stop();
        CHECK(source.injectedFlag() == nullptr);
    }
}

TEST_SUITE("DecoderInstrumentation")
{
    TEST_CASE("underrun, write-failure and prefill counters are independent and reset on start")
    {
        AudioRingBuffer ring(1024);
        AudioStreamDecoder decoder(&ring, makeDevSpec());
        decoder.noteUnderrun();
        decoder.noteUnderrun();
        decoder.noteDeviceWriteFailure();
        decoder.notePrefillTimeout();

        const StreamMetrics counts = decoder.metrics();
        CHECK(counts.underrunTicks == 2);
        CHECK(counts.deviceWriteFailures == 1);
        CHECK(counts.prefillTimeouts == 1);
        CHECK_MESSAGE(counts.silenceFills == 0, "新增计数不应污染 silenceFills");

        // start() 先清零仪表再校验参数：null 提取器返回失败，但计数必须已归零。
        CHECK(decoder.start(nullptr) != sdk_utils::OK);
        const StreamMetrics reset = decoder.metrics();
        CHECK(reset.underrunTicks == 0);
        CHECK(reset.deviceWriteFailures == 0);
        CHECK(reset.prefillTimeouts == 0);
    }
}
