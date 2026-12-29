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

void putLe16(std::vector<uint8_t> &b, size_t off, uint16_t v)
{
    b[off]     = static_cast<uint8_t>(v & 0xffu);
    b[off + 1] = static_cast<uint8_t>((v >> 8) & 0xffu);
}

void putLe32(std::vector<uint8_t> &b, size_t off, uint32_t v)
{
    for (int i = 0; i < 4; ++i) {
        b[off + static_cast<size_t>(i)] = static_cast<uint8_t>((v >> (8 * i)) & 0xffu);
    }
}

uint32_t getLe32(const std::vector<uint8_t> &b, size_t off)
{
    return static_cast<uint32_t>(b[off]) | (static_cast<uint32_t>(b[off + 1]) << 8)
        | (static_cast<uint32_t>(b[off + 2]) << 16) | (static_cast<uint32_t>(b[off + 3]) << 24);
}

// 真实 APE 素材的 Header Block bitsPerSample 清零后：ffmpeg 4.4.4 仍照常打开并读出 6 包，
// spec.bitsPerSample==0 触发 repairSpec；ch=0 或 sr=0 会在 find_stream_info 被拒，走不到
// repairSpec。
bool loadBpsZeroApeBytes(std::vector<uint8_t> &out)
{
    FileSource *raw = nullptr;
    std::unique_ptr<FileSource> holder;
    if (!openFixture("music-ape.ape", raw, holder)) {
        return false;
    }
    off64_t size = 0;
    if (raw->getSize(&size) != sdk_utils::OK || size <= 76) {
        return false;
    }
    out.assign(static_cast<size_t>(size), 0);
    if (raw->readAt(0, out.data(), out.size()) != static_cast<ssize_t>(out.size())) {
        return false;
    }
    const size_t descBytes = getLe32(out, 8);
    if (descBytes < 52 || descBytes + 24 > out.size()) {
        return false;
    }
    putLe16(out, descBytes + 16, 0);
    return true;
}

std::vector<uint8_t> makeScriptDesc(uint16_t version, uint32_t descBytes, uint32_t headerBytes)
{
    std::vector<uint8_t> d(52, 0);
    std::memcpy(&d[0], "MAC ", 4);
    putLe16(d, 4, version);
    putLe32(d, 8, descBytes);
    putLe32(d, 12, headerBytes);
    return d;
}

std::vector<uint8_t> makeScriptHeader(uint16_t bits, uint16_t ch, uint32_t sr)
{
    std::vector<uint8_t> h(24, 0);
    putLe16(h, 16, bits);
    putLe16(h, 18, ch);
    putLe32(h, 20, sr);
    return h;
}

// 无状态数据源测试替身：只由请求参数 (off, n) 决定返回哪份字节，不记调用次数、与先后顺序无关。
// parseApeHeader 只发 (0, 52) 与 (descriptorBytes, headerBytes) 两种小读；ffmpeg AVIO 为 64KB
// 缓冲， 单次 readAt 均不小于 64KB，不命中这两个窗口，故 AVIO 始终看到 bps=0 的真实字节。
class ApeHookProbeSrc : public DataSourceBase {
public:
    ApeHookProbeSrc(const std::vector<uint8_t> &avioBytes, off64_t hdrOff, size_t hdrSize,
                    const std::vector<uint8_t> &desc, const std::vector<uint8_t> &hdr)
        : m_avio(avioBytes)
        , m_hdrOff(hdrOff)
        , m_hdrSize(hdrSize)
        , m_desc(desc)
        , m_hdr(hdr)
    {
    }
    sdk_utils::status_t initCheck() const override { return sdk_utils::OK; }
    ssize_t readAt(off64_t off, void *dst, size_t n) override
    {
        if (off == 0 && n == 52) {
            return copyScript(m_desc, dst, n);
        }
        if (off == m_hdrOff && n == m_hdrSize) {
            return copyScript(m_hdr, dst, n);
        }
        if (off < 0 || static_cast<size_t>(off) >= m_avio.size()) {
            return 0;
        }
        const size_t avail = m_avio.size() - static_cast<size_t>(off);
        const size_t k     = n < avail ? n : avail;
        std::memcpy(dst, m_avio.data() + static_cast<size_t>(off), k);
        return static_cast<ssize_t>(k);
    }
    sdk_utils::status_t getSize(off64_t *s) override
    {
        *s = static_cast<off64_t>(m_avio.size());
        return sdk_utils::OK;
    }

private:
    static ssize_t copyScript(const std::vector<uint8_t> &buf, void *dst, size_t n)
    {
        const size_t k = n < buf.size() ? n : buf.size();
        if (k > 0) {
            std::memcpy(dst, buf.data(), k);
        }
        return static_cast<ssize_t>(k);
    }

    std::vector<uint8_t> m_avio;
    off64_t m_hdrOff;
    size_t m_hdrSize;
    std::vector<uint8_t> m_desc;
    std::vector<uint8_t> m_hdr;
};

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

    // 能红变异：repairSpec 的 spec.bitsPerSample = parsedBitsPerSample → spec.bitsPerSample = 0
    TEST_CASE("APE repairSpec repairs zero bitsPerSample from header block")
    {
        std::vector<uint8_t> avio;
        REQUIRE(loadBpsZeroApeBytes(avio));
        const std::vector<uint8_t> desc = makeScriptDesc(3980, 96, 24);
        const std::vector<uint8_t> hdr  = makeScriptHeader(24, 2, 44100);
        ApeHookProbeSrc src(avio, 96, 24, desc, hdr);
        APEExtractor ext(&src);
        REQUIRE(ext.initCheck() == sdk_utils::OK);
        AudioSpec s = ext.getAudioSpec();
        CHECK(s.sampleRate == 44100);
        CHECK(s.numChannel == 2);
        CHECK(s.bitsPerSample == 24);
        CHECK(s.bytesPerSample == 3);
        CHECK(s.format == AudioFormatS24);
        CHECK(ext.getBlockAlign() == 6);
    }

    // 能红变异：parseApeHeader 的 memcmp(desc, "MAC ", 4) != 0 守卫 → if (false)
    TEST_CASE("APE repairSpec keeps demux spec on bad magic or old version")
    {
        const auto expectUnrepaired = [](const std::vector<uint8_t> &desc) {
            std::vector<uint8_t> avio;
            REQUIRE(loadBpsZeroApeBytes(avio));
            const std::vector<uint8_t> hdr = makeScriptHeader(24, 2, 44100);
            ApeHookProbeSrc src(avio, 96, 24, desc, hdr);
            APEExtractor ext(&src);
            CHECK(ext.initCheck() == sdk_utils::OK);
            AudioSpec s = ext.getAudioSpec();
            CHECK(s.sampleRate == 16000);
            CHECK(s.numChannel == 1);
            CHECK(s.bitsPerSample == 0);
            CHECK(s.bytesPerSample == 0);
        };
        std::vector<uint8_t> badMagic = makeScriptDesc(3980, 96, 24);
        std::memcpy(&badMagic[0], "NOPE", 4);
        expectUnrepaired(badMagic);
        expectUnrepaired(makeScriptDesc(3970, 96, 24));
    }

    // 能红变异：parseApeHeader 的 header 短读判断 < static_cast<ssize_t>(headerBytes) → < 0
    TEST_CASE("APE repairSpec keeps demux spec on short reads or invalid sizes")
    {
        {
            const std::vector<uint8_t> fullDesc = makeScriptDesc(3980, 96, 24);
            const std::vector<uint8_t> shortDesc(fullDesc.begin(), fullDesc.begin() + 16);
            std::vector<uint8_t> avio;
            REQUIRE(loadBpsZeroApeBytes(avio));
            const std::vector<uint8_t> hdr = makeScriptHeader(24, 2, 44100);
            ApeHookProbeSrc src(avio, 96, 24, shortDesc, hdr);
            APEExtractor ext(&src);
            CHECK(ext.initCheck() == sdk_utils::OK);
            AudioSpec s = ext.getAudioSpec();
            CHECK(s.sampleRate == 16000);
            CHECK(s.numChannel == 1);
            CHECK(s.bitsPerSample == 0);
        }
        {
            const std::vector<uint8_t> desc    = makeScriptDesc(3980, 96, 24);
            const std::vector<uint8_t> fullHdr = makeScriptHeader(24, 2, 44100);
            const std::vector<uint8_t> shortHdr(fullHdr.begin(), fullHdr.begin() + 23);
            std::vector<uint8_t> avio;
            REQUIRE(loadBpsZeroApeBytes(avio));
            ApeHookProbeSrc src(avio, 96, 24, desc, shortHdr);
            APEExtractor ext(&src);
            CHECK(ext.initCheck() == sdk_utils::OK);
            AudioSpec s = ext.getAudioSpec();
            CHECK(s.sampleRate == 16000);
            CHECK(s.numChannel == 1);
            CHECK(s.bitsPerSample == 0);
        }
        {
            std::vector<uint8_t> avio;
            REQUIRE(loadBpsZeroApeBytes(avio));
            const size_t offsets[3] = { 8, 12, 12 };
            const uint32_t vals[3]  = { 40, 16, 2048 };
            for (int i = 0; i < 3; ++i) {
                std::vector<uint8_t> patched = avio;
                putLe32(patched, offsets[i], vals[i]);
                MemSrc src(patched);
                APEExtractor ext(&src);
                CHECK(ext.initCheck() == sdk_utils::OK);
                AudioSpec s = ext.getAudioSpec();
                CHECK(s.sampleRate == 16000);
                CHECK(s.numChannel == 1);
                CHECK(s.bitsPerSample == 0);
            }
        }
    }
}
