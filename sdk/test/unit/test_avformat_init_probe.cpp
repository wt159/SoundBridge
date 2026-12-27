#include "../fixtures/RealMediaFixture.hpp"
#include <AvformatInitProbe.h>
#include <FileSource.h>
#include <LyricsTag.hpp>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <extractor/ape/APEExtractor.h>
#include <memory>
#include <string>
#include <vector>

namespace {

class MemSrc : public DataSourceBase {
public:
    explicit MemSrc(const std::vector<uint8_t> &b, off64_t forceSize = -1, bool hasForce = false)
        : m_b(b)
        , m_forceSize(forceSize)
        , m_hasForce(hasForce)
    {
    }
    sdk_utils::status_t initCheck() const override { return sdk_utils::OK; }
    ssize_t readAt(off64_t off, void *dst, size_t n) override
    {
        if (off < 0 || static_cast<size_t>(off) >= m_b.size()) {
            return 0;
        }
        size_t avail = m_b.size() - static_cast<size_t>(off);
        size_t k     = n < avail ? n : avail;
        std::memcpy(dst, m_b.data() + static_cast<size_t>(off), k);
        return static_cast<ssize_t>(k);
    }
    sdk_utils::status_t getSize(off64_t *s) override
    {
        *s = m_hasForce ? m_forceSize : static_cast<off64_t>(m_b.size());
        return sdk_utils::OK;
    }

private:
    std::vector<uint8_t> m_b;
    off64_t m_forceSize;
    bool m_hasForce;
};

class TestReader : public AvformatPacketReader {
public:
    TestReader(DataSourceBase *source, int64_t fileSize)
        : AvformatPacketReader(source, fileSize)
    {
    }
    void collectLyrics(lyrics_tag::Collector &collector) const override
    {
        (void)collector;
        ++s_lyricsCalls;
    }
    static int s_lyricsCalls;
};
int TestReader::s_lyricsCalls = 0;

struct SpyHooks : AvformatInitHooks {
    int repairMode          = 0;
    bool repairRetVal       = false;
    int alignSentinel       = 0;
    int brSentinel          = 0;
    mutable int repairCalls = 0;
    mutable int alignCalls  = 0;
    mutable int brCalls     = 0;
    mutable int durCalls    = 0;

    bool repairSpec(DataSourceBase *, AudioSpec &spec) const override
    {
        ++repairCalls;
        if (repairMode == 1) {
            spec.sampleRate    = 48000;
            spec.numChannel    = 2;
            spec.bitsPerSample = 24;
        }
        return repairRetVal;
    }
    int fallbackBlockAlign(const AudioSpec &) const override
    {
        ++alignCalls;
        return alignSentinel;
    }
    int fallbackBitRate(int64_t, int64_t) const override
    {
        ++brCalls;
        return brSentinel;
    }
    void onDurationResolved(const AudioSpec &, uint64_t, int64_t) const override { ++durCalls; }
};

bool openFixture(const char *name, FileSource *&rawOut, std::unique_ptr<FileSource> &holder)
{
    RealMediaFixture fixture;
    if (!fixture.exists(name)) {
        return false;
    }
    holder.reset(new FileSource(fixture.mediaPath(name).c_str()));
    rawOut = holder.get();
    return rawOut->initCheck() == sdk_utils::OK;
}

void runP4Group(int a, int b)
{
    TestReader::s_lyricsCalls = 0;
    FileSource *src           = nullptr;
    std::unique_ptr<FileSource> h;
    CHECK(openFixture("music-ape.ape", src, h));
    SpyHooks hooks;
    hooks.alignSentinel = a;
    hooks.brSentinel    = b;
    lyrics_tag::Collector col;
    AvformatInitResult res;
    sdk_utils::status_t st = avformat_init::probe<TestReader>(src, &hooks, &col, res);
    CHECK(st == sdk_utils::OK);
    CHECK(res.blockAlign == 0);
    CHECK(res.bitRate == 0);
    CHECK(hooks.alignCalls == 1);
    CHECK(hooks.brCalls == 1);
}

void runP5File(const char *name)
{
    FileSource *src = nullptr;
    std::unique_ptr<FileSource> h;
    CHECK(openFixture(name, src, h));
    {
        SpyHooks hooks;
        hooks.repairMode   = 1;
        hooks.repairRetVal = true;
        lyrics_tag::Collector col;
        AvformatInitResult res;
        sdk_utils::status_t st = avformat_init::probe<TestReader>(src, &hooks, &col, res);
        CHECK(st == sdk_utils::OK);
        CHECK(hooks.repairCalls == 1);
        CHECK(res.spec.bitsPerSample == 24);
        CHECK(res.spec.bytesPerSample == 3);
        CHECK(res.spec.format == AudioFormatS24);
    }
    {
        SpyHooks hooks;
        hooks.repairMode   = 1;
        hooks.repairRetVal = false;
        lyrics_tag::Collector col;
        AvformatInitResult res;
        sdk_utils::status_t st = avformat_init::probe<TestReader>(src, &hooks, &col, res);
        CHECK(st == sdk_utils::OK);
        CHECK(hooks.repairCalls == 1);
        CHECK(res.spec.bitsPerSample == 24);
        CHECK(res.spec.bytesPerSample == 3);
        CHECK(res.spec.format == AudioFormatS24);
    }
    {
        SpyHooks hooks;
        hooks.repairMode   = 0;
        hooks.repairRetVal = true;
        lyrics_tag::Collector col;
        AvformatInitResult res;
        sdk_utils::status_t st = avformat_init::probe<TestReader>(src, &hooks, &col, res);
        CHECK(st == sdk_utils::OK);
        CHECK(hooks.repairCalls == 1);
        CHECK(res.spec.bytesPerSample == 0);
    }
}

} // namespace

TEST_SUITE("AvformatInitProbe")
{
    // 能红变异：resolveFileSize 的 size <= 0 → size < 0
    TEST_CASE("resolveFileSize rejects non-positive and accepts real APE size")
    {
        int64_t fs = -1;
        CHECK(avformat_init::resolveFileSize(nullptr, fs) == false);
        MemSrc zero(std::vector<uint8_t>(), 0, true);
        MemSrc neg(std::vector<uint8_t>(), -1, true);
        fs = -1;
        CHECK(avformat_init::resolveFileSize(&zero, fs) == false);
        fs = -1;
        CHECK(avformat_init::resolveFileSize(&neg, fs) == false);
        FileSource *src = nullptr;
        std::unique_ptr<FileSource> h;
        REQUIRE(openFixture("music-ape.ape", src, h));
        fs = -1;
        CHECK(avformat_init::resolveFileSize(src, fs) == true);
        CHECK(fs == 542044);
    }

    // 能红变异：applyStreamFields 三元两臂 → coded 与 raw 位宽对调
    TEST_CASE("applyStreamFields and copyExtradata boundaries")
    {
        AudioSpec s;
        avformat_init::applyStreamFields(44100, 2, 16, 24, s);
        CHECK(s.bitsPerSample == 16);
        CHECK(s.bytesPerSample == 2);
        CHECK(s.format == AudioFormatS16);
        avformat_init::applyStreamFields(44100, 2, 0, 20, s);
        CHECK(s.bitsPerSample == 20);
        CHECK(s.bytesPerSample == 3);
        CHECK(s.format == AudioFormatUnknown);
        CHECK(avformat_init::copyExtradata(nullptr, 0) == nullptr);
        const uint8_t four[4] = { 1, 2, 3, 4 };
        CHECK(avformat_init::copyExtradata(four, 0) == nullptr);
        AudioBuffer::AudioBufferPtr cp = avformat_init::copyExtradata(four, 4);
        CHECK(cp != nullptr);
        CHECK(cp->size() == 4);
        CHECK(std::memcmp(cp->data(), four, 4) == 0);
        uint8_t src2[4]                 = { 5, 6, 7, 8 };
        AudioBuffer::AudioBufferPtr cp2 = avformat_init::copyExtradata(src2, 4);
        src2[0]                         = 99;
        CHECK(static_cast<uint8_t>(cp2->data()[0]) == 5);
    }

    // 能红变异：blockAlign fallback 赋值 → result.blockAlign = 0
    TEST_CASE("APE SpyHooks positive sentinels and callback counts")
    {
        TestReader::s_lyricsCalls = 0;
        FileSource *src           = nullptr;
        std::unique_ptr<FileSource> h;
        REQUIRE(openFixture("music-ape.ape", src, h));
        SpyHooks hooks;
        hooks.alignSentinel = 77;
        hooks.brSentinel    = 54321;
        lyrics_tag::Collector col;
        AvformatInitResult res;
        sdk_utils::status_t st = avformat_init::probe<TestReader>(src, &hooks, &col, res);
        CHECK(st == sdk_utils::OK);
        CHECK(res.fileSize == 542044);
        CHECK(res.spec.sampleRate == 16000);
        CHECK(res.spec.numChannel == 1);
        CHECK(res.spec.bitsPerSample == 16);
        CHECK(res.spec.bytesPerSample == 2);
        CHECK(res.spec.format == AudioFormatS16);
        CHECK(hooks.repairCalls == 0);
        CHECK(hooks.alignCalls == 1);
        CHECK(hooks.brCalls == 1);
        CHECK(hooks.durCalls == 1);
        CHECK(res.blockAlign == 77);
        CHECK(res.bitRate == 54321);
    }

    // 能红变异：fallbackBitRate 返回值 → return 0
    TEST_CASE("production APEExtractor live fallbacks match exact values")
    {
        FileSource *src = nullptr;
        std::unique_ptr<FileSource> h;
        REQUIRE(openFixture("music-ape.ape", src, h));
        APEExtractor ext(src);
        CHECK(ext.initCheck() == sdk_utils::OK);
        CHECK(ext.getBlockAlign() == 2);
        CHECK(ext.getBitRate() == 174363);
        AudioSpec spec = ext.getAudioSpec();
        CHECK(spec.sampleRate == 16000);
        CHECK(spec.numChannel == 1);
        CHECK(spec.bitsPerSample == 16);
        CHECK(spec.bytesPerSample == 2);
        CHECK(spec.format == AudioFormatS16);
    }

    // 能红变异：bitRate 兜底 if (fallback > 0) 块 → result.bitRate = fallback
    TEST_CASE("non-positive hook fallbacks do not overwrite zero fields")
    {
        runP4Group(0, 0);
        runP4Group(-5, -7);
    }

    // 能红变异：deriveSampleFields(result.spec) → (void)result.spec
    TEST_CASE("repairSpec triggers field recompute regardless of bool return")
    {
        runP5File("将进酒-李白.mp3");
        runP5File("48000_fltp_1.aac");
    }

    // 能红变异：bitRate 兜底条件 → 只留 hooks != nullptr 判空
    TEST_CASE("non-zero container bitRate skips fallbackBitRate hook")
    {
        TestReader::s_lyricsCalls = 0;
        FileSource *src           = nullptr;
        std::unique_ptr<FileSource> h;
        REQUIRE(openFixture("将进酒-李白.mp3", src, h));
        SpyHooks hooks;
        hooks.alignSentinel = 77;
        hooks.brSentinel    = 999;
        lyrics_tag::Collector col;
        AvformatInitResult res;
        sdk_utils::status_t st = avformat_init::probe<TestReader>(src, &hooks, &col, res);
        CHECK(st == sdk_utils::OK);
        CHECK(hooks.brCalls == 0);
        CHECK(res.bitRate == 128000);
        CHECK(hooks.alignCalls == 1);
        CHECK(res.blockAlign == 77);
    }

    // 能红变异：if (collector != nullptr) → if (false)
    TEST_CASE("null collector and null hooks guards skip optional hooks safely")
    {
        FileSource *src = nullptr;
        std::unique_ptr<FileSource> h;
        REQUIRE(openFixture("music-ape.ape", src, h));
        {
            TestReader::s_lyricsCalls = 0;
            SpyHooks hooks;
            hooks.alignSentinel = 77;
            hooks.brSentinel    = 54321;
            AvformatInitResult res;
            sdk_utils::status_t st = avformat_init::probe<TestReader>(src, &hooks, nullptr, res);
            CHECK(st == sdk_utils::OK);
            CHECK(TestReader::s_lyricsCalls == 0);
        }
        {
            TestReader::s_lyricsCalls = 0;
            SpyHooks hooks;
            hooks.alignSentinel = 77;
            hooks.brSentinel    = 54321;
            lyrics_tag::Collector col;
            AvformatInitResult res;
            sdk_utils::status_t st = avformat_init::probe<TestReader>(src, &hooks, &col, res);
            CHECK(st == sdk_utils::OK);
            CHECK(TestReader::s_lyricsCalls == 1);
        }
        {
            TestReader::s_lyricsCalls = 0;
            lyrics_tag::Collector col;
            AvformatInitResult res;
            sdk_utils::status_t st = avformat_init::probe<TestReader>(src, nullptr, &col, res);
            CHECK(st == sdk_utils::OK);
            CHECK(TestReader::s_lyricsCalls == 1);
            CHECK(res.blockAlign == 0);
            CHECK(res.bitRate == 0);
        }
    }

    // 能红变异：packetCount == 0 判错 → if (false)
    TEST_CASE("zero-packet WAV returns NO_INIT after closing reader")
    {
        TestReader::s_lyricsCalls = 0;
        std::vector<uint8_t> wav(44, 0);
        const auto u32 = [&wav](size_t o, uint32_t v) {
            for (int i = 0; i < 4; ++i) {
                wav[o + i] = static_cast<uint8_t>((v >> (8 * i)) & 0xff);
            }
        };
        const auto u16 = [&wav](size_t o, uint16_t v) {
            wav[o]     = static_cast<uint8_t>(v & 0xff);
            wav[o + 1] = static_cast<uint8_t>((v >> 8) & 0xff);
        };
        std::memcpy(&wav[0], "RIFF", 4);
        u32(4, 36);
        std::memcpy(&wav[8], "WAVEfmt ", 8);
        u32(16, 16);
        u16(20, 1);
        u16(22, 2);
        u32(24, 44100);
        u32(28, 176400);
        u16(32, 4);
        u16(34, 16);
        std::memcpy(&wav[36], "data", 4);
        u32(40, 0);
        MemSrc src(wav);
        TestReader r(&src, 44);
        SpyHooks hooks;
        hooks.alignSentinel = 77;
        hooks.brSentinel    = 54321;
        lyrics_tag::Collector col;
        AvformatInitResult res;
        sdk_utils::status_t st = avformat_init::probeOpened(r, &src, &hooks, &col, res);
        CHECK(st == sdk_utils::NO_INIT);
        CHECK(res.packetCount == 0);
        CHECK(r.isOpen() == false);
        CHECK(hooks.durCalls == 1);
        CHECK(TestReader::s_lyricsCalls == 1);
    }
}
