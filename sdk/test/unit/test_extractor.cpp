#include "../fixtures/RealMediaFixture.hpp"
#include "../fixtures/TestProcess.hpp"
#include <AudioCommon.hpp>
#include <AudioRingBuffer.h>
#include <AudioStreamDecoder.h>
#include <DataSource.hpp>
#include <ExtractorFactory.h>
#include <ExtractorHelper.hpp>
#include <FileSource.h>
#include <Utf8Path.h>
#include <extractor/mp3/ID3.h>
// Utf8Path.h 在 Windows 上会带上 <windows.h>，那里把 ERROR 定义成 0，
// 会撞上本文件后面的 StreamDecoderState::ERROR，就地撤掉这个宏。
#ifdef ERROR
#undef ERROR
#endif
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <doctest/doctest.h>
#include <fstream>
#include <initializer_list>
#include <memory>
#include <string>
#include <thread>
#include <vector>

TEST_SUITE("DataSourceBase interface")
{
    class MockDataSource : public DataSource {
    public:
        MockDataSource()
            : m_initStatus(sdk_utils::OK)
            , m_size(1024)
        {
        }

        void setInitStatus(sdk_utils::status_t status) { m_initStatus = status; }
        void setSize(off64_t size) { m_size = size; }

        sdk_utils::status_t initCheck() const override { return m_initStatus; }

        ssize_t readAt(off64_t offset, void *data, size_t size) override
        {
            if (offset >= m_size) {
                return -1;
            }
            size_t remain = m_size - offset;
            size_t toRead = (size < remain) ? size : remain;
            if (data) {
                std::memset(data, 0, toRead);
            }
            return toRead;
        }

        sdk_utils::status_t getSize(off64_t *size) override
        {
            if (size) {
                *size = m_size;
            }
            return sdk_utils::OK;
        }

        uint32_t flags() override { return 0; }

        void close() override { }

        sdk_utils::status_t getAvailableSize(off64_t offset, off64_t *size) override
        {
            if (size) {
                *size = m_size - offset;
            }
            return sdk_utils::OK;
        }

        std::string toString() override { return "MockDataSource"; }

        sdk_utils::status_t reconnectAtOffset(off64_t offset) override
        {
            (void)offset;
            return sdk_utils::OK;
        }

        using DataSource::getUri;
        std::string getUri() override { return "mock://test"; }

    private:
        sdk_utils::status_t m_initStatus;
        off64_t m_size;
    };

    TEST_CASE("MockDataSource initialization")
    {
        MockDataSource source;
        REQUIRE(source.initCheck() == sdk_utils::OK);
    }

    TEST_CASE("MockDataSource with error status")
    {
        MockDataSource source;
        source.setInitStatus(sdk_utils::NO_INIT);
        REQUIRE(source.initCheck() == sdk_utils::NO_INIT);
    }

    TEST_CASE("MockDataSource getSize")
    {
        MockDataSource source;
        source.setSize(2048);

        off64_t size               = 0;
        sdk_utils::status_t result = source.getSize(&size);
        REQUIRE(result == sdk_utils::OK);
        REQUIRE(size == 2048);
    }

    TEST_CASE("MockDataSource readAt valid range")
    {
        MockDataSource source;
        source.setSize(1024);

        char buffer[256];
        ssize_t bytesRead = source.readAt(0, buffer, sizeof(buffer));
        REQUIRE(bytesRead == 256);
    }

    TEST_CASE("MockDataSource readAt beyond size")
    {
        MockDataSource source;
        source.setSize(1024);

        char buffer[256];
        ssize_t bytesRead = source.readAt(2000, buffer, sizeof(buffer));
        REQUIRE(bytesRead == -1);
    }

    TEST_CASE("MockDataSource readAt partial read")
    {
        MockDataSource source;
        source.setSize(100);

        char buffer[256];
        ssize_t bytesRead = source.readAt(0, buffer, sizeof(buffer));
        REQUIRE(bytesRead == 100);
    }

    TEST_CASE("MockDataSource flags")
    {
        MockDataSource source;
        REQUIRE(source.flags() == 0);
    }

    TEST_CASE("MockDataSource toString")
    {
        MockDataSource source;
        REQUIRE(source.toString() == "MockDataSource");
    }

    TEST_CASE("MockDataSource getAvailableSize")
    {
        MockDataSource source;
        source.setSize(1024);

        off64_t available          = 0;
        sdk_utils::status_t result = source.getAvailableSize(100, &available);
        REQUIRE(result == sdk_utils::OK);
        REQUIRE(available == 924);
    }

    TEST_CASE("MockDataSource getUri buffer")
    {
        MockDataSource source;
        char buffer[64];
        bool result = source.getUri(buffer, sizeof(buffer));
        REQUIRE(result == true);
        REQUIRE(std::string(buffer) == "mock://test");
    }
}

TEST_SUITE("FileSource")
{
    // 临时目录要落在进程真能写的地方。Windows 原生进程把 "/tmp" 解释成
    // "<当前盘>:\tmp"，该目录默认不存在，用例会因建文件失败而红。
    // 取值顺序：显式覆盖(SB_TEST_TMP) → POSIX(TMPDIR) → Windows(TEMP/TMP) → 当前目录。
    std::string unitTempDir()
    {
        static const char *const envNames[] = { "SB_TEST_TMP", "TMPDIR", "TEMP", "TMP" };
        for (size_t i = 0; i < sizeof(envNames) / sizeof(envNames[0]); ++i) {
            const char *value = std::getenv(envNames[i]);
            if (value == nullptr || value[0] == '\0') {
                continue;
            }

            std::string dir(value);
            while (dir.size() > 1 && (dir[dir.size() - 1] == '/' || dir[dir.size() - 1] == '\\')) {
                dir.erase(dir.size() - 1);
            }
            return dir;
        }

        return std::string(".");
    }

    std::string createUnitFilePath(const std::string &name)
    {
        return unitTempDir() + "/" + name;
    }

    std::string createUnitNoExtensionPath(const std::string &name)
    {
        return unitTempDir() + "/" + name;
    }

    TEST_CASE("Missing file returns no init")
    {
        FileSource source(createUnitFilePath("soundbridge_missing_file_source_case.bin").c_str());
        REQUIRE(source.initCheck() == sdk_utils::NO_INIT);
    }

    TEST_CASE("Missing file readAt returns no init")
    {
        FileSource source(createUnitFilePath("soundbridge_missing_file_source_case.bin").c_str());
        char buffer[8];
        REQUIRE(source.readAt(0, buffer, sizeof(buffer)) == sdk_utils::NO_INIT);
    }

    TEST_CASE("Missing file getSize returns no init")
    {
        FileSource source(createUnitFilePath("soundbridge_missing_file_source_case.bin").c_str());
        off64_t size = 0;
        REQUIRE(source.getSize(&size) == sdk_utils::NO_INIT);
    }

    TEST_CASE("Negative offset read fails with unknown error")
    {
        const std::string path = createUnitFilePath("file_source_negative_offset.bin");
        {
            std::ofstream output(path.c_str(), std::ios::binary);
            output.write("12345678", 8);
        }

        FileSource source(path.c_str());
        REQUIRE(source.initCheck() == sdk_utils::OK);

        char buffer[4];
        REQUIRE(source.readAt(-1, buffer, sizeof(buffer)) == sdk_utils::UNKNOWN_ERROR);

        std::remove(path.c_str());
    }

    TEST_CASE("Null filename returns no init")
    {
        FileSource source(nullptr);
        REQUIRE(source.initCheck() == sdk_utils::NO_INIT);
    }

    // 2026-11-07：文件名必须按宽字符路径打开。旧实现是 UTF-8 → ANSI(CP_ACP) → std::ifstream，
    // 这一步有损：CP_ACP 表示不了的字符会被换成 '?'，文件直接打不开。中文名在 en-US 系统上、
    // emoji 在任何代码页下都会中招（Windows CI 首轮就是这么红的）。
    // 这里故意用 emoji 命名，使这条用例在中文和英文 Windows 上都能复现旧实现的失败。
    TEST_CASE("Non-ANSI filename opens through the wide path")
    {
        const std::string name = "file_source_\xF0\x9F\x98\x80.bin"; // U+1F600
        const std::string path = createUnitFilePath(name);

#ifdef _WIN32
        // 建文件同理：窄路径写不出来，必须用宽字符。
        const std::wstring widePath = sdk_utils::toWideString(path.c_str());
        std::FILE *raw              = _wfopen(widePath.c_str(), L"wb");
        REQUIRE(raw != nullptr);
        REQUIRE(std::fwrite("ABCD", 1, 4, raw) == 4);
        std::fclose(raw);
#else
        {
            std::ofstream output(path.c_str(), std::ios::binary);
            REQUIRE(output.good());
            output.write("ABCD", 4);
        }
#endif

        {
            FileSource source(path.c_str());
            CHECK(source.initCheck() == sdk_utils::OK);

            off64_t size = 0;
            CHECK(source.getSize(&size) == sdk_utils::OK);
            CHECK(size == 4);

            char buffer[5] = { 0 };
            CHECK(source.readAt(0, buffer, 4) == 4);
            CHECK(std::string(buffer) == "ABCD");
        }

#ifdef _WIN32
        _wremove(sdk_utils::toWideString(path.c_str()).c_str());
#else
        std::remove(path.c_str());
#endif
    }

    // 能红变异：把 POSIX 分支改回 if (!m_file.good()) return FAILED_TRANSACTION
    // → Linux 上截断短读返回负错误码（而非 4），REQUIRE(tail == 4) 红。
    TEST_CASE("Truncated file returns short read for tail and then zero")
    {
        const std::string name = "file_source_truncated_tail_"
            + std::to_string(sb_test::processId()) + ".bin";
        const std::string path = createUnitFilePath(name);
        {
            std::ofstream output(path.c_str(), std::ios::binary | std::ios::trunc);
            REQUIRE(output.good());
            output.write("ABCDEFGH", 8);
        }

        std::unique_ptr<FileSource> source(new FileSource(path.c_str()));
        REQUIRE(source->initCheck() == sdk_utils::OK);
        off64_t size = 0;
        REQUIRE(source->getSize(&size) == sdk_utils::OK);
        REQUIRE(size == 8);

        // 播放中文件被截断到 4 字节（尾包被截掉）；m_length 仍是打开时的 8，readAt 不钳制 size。
        {
            std::ofstream trunc(path.c_str(), std::ios::binary | std::ios::trunc);
            REQUIRE(trunc.good());
            trunc.write("ABCD", 4);
        }

        char buffer[8] = { 0 };
        const ssize_t tail = source->readAt(0, buffer, sizeof(buffer));
        REQUIRE(tail == 4);
        CHECK(std::string(buffer, static_cast<size_t>(tail)) == "ABCD");
        CHECK(source->readAt(4, buffer, sizeof(buffer)) == 0);

        std::remove(path.c_str());
    }

    TEST_CASE("Path without extension returns no init")
    {
        const std::string path = createUnitNoExtensionPath("file_source_no_extension_case");
        std::remove(path.c_str());

        FileSource source(path.c_str());
        REQUIRE(source.initCheck() == sdk_utils::NO_INIT);
    }
}

TEST_SUITE("ID3 MemorySource")
{
    // 能红变异：把 MemorySource::readAt 改回旧式 available = mSize - offset 后直接
    // memcpy(data, mData + offset, copy) → 空/极短输入越界崩溃或 isValid 为真，CHECK_FALSE 红。
    TEST_CASE("MemorySource bounds reject null and empty input safely")
    {
        ID3 empty(static_cast<const uint8_t *>(nullptr), 0);
        CHECK_FALSE(empty.isValid());

        const uint8_t tiny[1] = { 0 };
        ID3 tinyTag(tiny, sizeof(tiny));
        CHECK_FALSE(tinyTag.isValid());
    }
}

TEST_SUITE("ExtractorFactory")
{
    class TestFactoryDataSource : public DataSource {
    public:
        explicit TestFactoryDataSource(const std::vector<uint8_t> &bytes)
            : m_bytes(bytes)
        {
        }

        sdk_utils::status_t initCheck() const override { return sdk_utils::OK; }
        ssize_t readAt(off64_t offset, void *data, size_t size) override
        {
            if (offset < 0 || static_cast<size_t>(offset) >= m_bytes.size()) {
                return -1;
            }
            const size_t remain = m_bytes.size() - static_cast<size_t>(offset);
            const size_t toRead = std::min(remain, size);
            if (data != nullptr && toRead > 0) {
                std::memcpy(data, m_bytes.data() + offset, toRead);
            }
            return static_cast<ssize_t>(toRead);
        }
        sdk_utils::status_t getSize(off64_t *size) override
        {
            if (size != nullptr) {
                *size = static_cast<off64_t>(m_bytes.size());
            }
            return sdk_utils::OK;
        }
        uint32_t flags() override { return 0; }
        void close() override { }
        sdk_utils::status_t getAvailableSize(off64_t offset, off64_t *size) override
        {
            if (size != nullptr) {
                *size = static_cast<off64_t>(m_bytes.size()) - offset;
            }
            return sdk_utils::OK;
        }
        std::string toString() override { return "TestFactoryDataSource"; }
        sdk_utils::status_t reconnectAtOffset(off64_t) override { return sdk_utils::OK; }
        std::string getUri() override { return "test://factory"; }

    private:
        std::vector<uint8_t> m_bytes;
    };

    class TestOnlyExtractor : public ExtractorHelper {
    public:
        explicit TestOnlyExtractor(DataSourceBase *source)
            : m_source(source)
        {
        }

        sdk_utils::status_t initCheck() override { return sdk_utils::OK; }
        AudioSpec getAudioSpec() override { return AudioSpec(); }
        AudioCodecID getAudioCodecID() override { return AUDIO_CODEC_ID_NONE; }
        AudioBuffer::AudioBufferPtr getMetaData() override { return nullptr; }
        DataSourceBase *getDataSource() override { return m_source; }

    private:
        DataSourceBase *m_source;
    };

    bool sniffUnitMagic(DataSourceBase * source)
    {
        if (source == nullptr) {
            return false;
        }

        char header[4] = { 0 };
        return source->readAt(0, header, sizeof(header)) == static_cast<ssize_t>(sizeof(header))
            && std::memcmp(header, "UNIT", sizeof(header)) == 0;
    }

    std::vector<uint8_t> makeMagicHeader(const std::string &kind)
    {
        std::vector<uint8_t> bytes(16, 0);
        if (kind == "wav") {
            bytes[0]  = 'R';
            bytes[1]  = 'I';
            bytes[2]  = 'F';
            bytes[3]  = 'F';
            bytes[8]  = 'W';
            bytes[9]  = 'A';
            bytes[10] = 'V';
            bytes[11] = 'E';
        } else if (kind == "flac") {
            bytes[0] = 'f';
            bytes[1] = 'L';
            bytes[2] = 'a';
            bytes[3] = 'C';
        } else if (kind == "unit") {
            bytes[0] = 'U';
            bytes[1] = 'N';
            bytes[2] = 'I';
            bytes[3] = 'T';
        }
        return bytes;
    }

    std::vector<uint8_t> makeBytes(std::initializer_list<uint8_t> values)
    {
        return std::vector<uint8_t>(values);
    }

    bool registerNullCreatorWithResult(const std::string &extension)
    {
        return ExtractorFactory::registerExtractor(extension, ExtractorFactory::ExtractorCreator());
    }

    TEST_CASE("Factory create with invalid extension returns null")
    {
        class MinimalDataSource : public DataSource {
        public:
            sdk_utils::status_t initCheck() const override { return sdk_utils::OK; }
            ssize_t readAt(off64_t, void *, size_t) override { return 0; }
            sdk_utils::status_t getSize(off64_t *) override { return sdk_utils::OK; }
            uint32_t flags() override { return 0; }
            void close() override { }
            sdk_utils::status_t getAvailableSize(off64_t, off64_t *) override
            {
                return sdk_utils::OK;
            }
            std::string toString() override { return "Minimal"; }
            sdk_utils::status_t reconnectAtOffset(off64_t) override { return sdk_utils::OK; }
            std::string getUri() override { return "test://minimal"; }
        };

        MinimalDataSource source;
        auto extractor
            = ExtractorFactory::createExtractor(&source, ".invalid_extension_xyz", false);
        REQUIRE(extractor == nullptr);
    }

    TEST_CASE("Factory create with empty extension returns null")
    {
        class MinimalDataSource : public DataSource {
        public:
            sdk_utils::status_t initCheck() const override { return sdk_utils::OK; }
            ssize_t readAt(off64_t, void *, size_t) override { return 0; }
            sdk_utils::status_t getSize(off64_t *) override { return sdk_utils::OK; }
            uint32_t flags() override { return 0; }
            void close() override { }
            sdk_utils::status_t getAvailableSize(off64_t, off64_t *) override
            {
                return sdk_utils::OK;
            }
            std::string toString() override { return "Minimal"; }
            sdk_utils::status_t reconnectAtOffset(off64_t) override { return sdk_utils::OK; }
            std::string getUri() override { return "test://minimal"; }
        };

        MinimalDataSource source;
        auto extractor = ExtractorFactory::createExtractor(&source, "", false);
        REQUIRE(extractor == nullptr);
    }

    // 以下三个用例注册的是只验证「扩展名归一化 / 魔数探测」的替身，它没有真实 spec
    // （sampleRate/numChannel 恒 0）。#38 把工厂出口收紧成 spec 契约的唯一校验点后，
    // 这类替身必须显式 opt-in allowEmptySpec，否则会被出口当成坏头拒绝。
    TEST_CASE("Factory create normalizes uppercase extension")
    {
        const std::string ext = ".factory_upper_unit_case";
        const bool registered = ExtractorFactory::registerExtractor(
            ext,
            [](DataSourceBase *source) -> ExtractorHelper * {
                return new TestOnlyExtractor(source);
            },
            nullptr, true);
        REQUIRE(registered == true);

        TestFactoryDataSource source(makeMagicHeader("unit"));
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(&source, ".FACTORY_UPPER_UNIT_CASE", false));
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
    }

    TEST_CASE("Factory create adds missing dot to extension")
    {
        const std::string ext = ".factory_missing_dot_unit_case";
        const bool registered = ExtractorFactory::registerExtractor(
            ext,
            [](DataSourceBase *source) -> ExtractorHelper * {
                return new TestOnlyExtractor(source);
            },
            nullptr, true);
        REQUIRE(registered == true);

        TestFactoryDataSource source(makeMagicHeader("unit"));
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(&source, "factory_missing_dot_unit_case", false));
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
    }

    TEST_CASE("Factory create can sniff magic when extension unsupported")
    {
        const std::string ext = ".factory_sniff_unit_case";
        const bool registered = ExtractorFactory::registerExtractor(
            ext,
            [](DataSourceBase *source) -> ExtractorHelper * {
                return new TestOnlyExtractor(source);
            },
            sniffUnitMagic, true);
        REQUIRE(registered == true);

        TestFactoryDataSource source(makeMagicHeader("unit"));
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(&source, ".unknown", true));
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);
    }

    TEST_CASE("Factory create with sniff enabled returns null on short header")
    {
        TestFactoryDataSource source(makeBytes({ 0x12, 0x34, 0x56 }));
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(&source, ".unknown", true));
        REQUIRE(extractor == nullptr);
    }

    TEST_CASE("Factory create with sniff enabled returns null on null source")
    {
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(nullptr, ".unknown", true));
        REQUIRE(extractor == nullptr);
    }

    TEST_CASE("Factory create with sniff enabled returns null when no sniffer matches")
    {
        TestFactoryDataSource source(makeBytes({ 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                                 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F }));
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(&source, ".unknown", true));
        REQUIRE(extractor == nullptr);
    }

    TEST_CASE("Factory register duplicate extractor returns false")
    {
        const std::string ext = ".dup_unit_test_ext";
        const bool first      = ExtractorFactory::registerExtractor(
            ext, [](DataSourceBase *) -> ExtractorHelper      *{ return nullptr; });
        const bool second = ExtractorFactory::registerExtractor(
            ext, [](DataSourceBase *) -> ExtractorHelper * { return nullptr; });

        REQUIRE(first == true);
        REQUIRE(second == false);
    }

    TEST_CASE("Factory register extractor rejects empty extension")
    {
        const bool result = registerNullCreatorWithResult("");
        REQUIRE(result == false);
    }

    TEST_CASE("Factory register extractor rejects null creator")
    {
        const bool result = ExtractorFactory::registerExtractor(
            ".null_creator_unit_case", ExtractorFactory::ExtractorCreator());
        REQUIRE(result == false);
    }

    TEST_CASE("Factory two argument create delegates to non sniff path")
    {
        TestFactoryDataSource source(makeBytes({ 0x12, 0x34, 0x56, 0x78 }));
        std::unique_ptr<ExtractorHelper> extractor(
            ExtractorFactory::createExtractor(&source, ".two_arg_missing_unit_case"));
        REQUIRE(extractor == nullptr);
    }

    // #64：asf 已迁到增量供给，不再有常驻逐包表。旧的两个整块视图都为空，
    // 包边界由 PacketCursor 在播放期现场重算（ADR 0003「读过 ≠ 常驻」）。
    TEST_CASE("asf exposes packet boundaries through the cursor without a resident table")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("萨克斯机.asf"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("萨克斯机.asf", ".asf", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        CHECK(extractor->getPacketizedMetaData().empty());
        CHECK(extractor->getMetaData() == nullptr);
        CHECK(extractor->packetCount() == ExtractorHelper::kUnknownPacketCount);
        CHECK(extractor->heldPayloadBytes() == 0);

        PacketCursor cursor(extractor.get());
        AudioBuffer::AudioBufferPtr packet;
        size_t count = 0;
        size_t total = 0;
        while (cursor.nextPacket(packet)) {
            REQUIRE(packet != nullptr);
            CHECK(packet->size() > 0);
            total += packet->size();
            ++count;
        }
        CHECK(count > 1);
        CHECK(total > 0);
    }

    // #64 之后，m4a / ape / asf / wma 连同此前的 flac / mkv 都走增量供给，
    // 没有任何格式再持有常驻逐包表；「packetized payload is the only representation」
    // 用例锁的旧形式已无对象可测，随 PayloadCase 表一并退场。各格式的包形状由
    // PacketFactory / StreamingBudget 套件从包工厂面锁定，旧形式的统一清理归 #66。
}

TEST_SUITE("AudioSpec comparison")
{
    TEST_CASE("Equal specs")
    {
        AudioSpec spec1;
        spec1.sampleRate = 44100;
        spec1.format     = AudioFormatS16;
        spec1.numChannel = 2;

        AudioSpec spec2;
        spec2.sampleRate = 44100;
        spec2.format     = AudioFormatS16;
        spec2.numChannel = 2;

        REQUIRE(spec1 == spec2);
    }

    TEST_CASE("Different sample rate")
    {
        AudioSpec spec1;
        spec1.sampleRate = 44100;
        spec1.format     = AudioFormatS16;
        spec1.numChannel = 2;

        AudioSpec spec2;
        spec2.sampleRate = 48000;
        spec2.format     = AudioFormatS16;
        spec2.numChannel = 2;

        REQUIRE_FALSE(spec1 == spec2);
    }

    TEST_CASE("Different format")
    {
        AudioSpec spec1;
        spec1.sampleRate = 44100;
        spec1.format     = AudioFormatS16;
        spec1.numChannel = 2;

        AudioSpec spec2;
        spec2.sampleRate = 44100;
        spec2.format     = AudioFormatS32;
        spec2.numChannel = 2;

        REQUIRE_FALSE(spec1 == spec2);
    }

    TEST_CASE("Different channel count")
    {
        AudioSpec spec1;
        spec1.sampleRate = 44100;
        spec1.format     = AudioFormatS16;
        spec1.numChannel = 2;

        AudioSpec spec2;
        spec2.sampleRate = 44100;
        spec2.format     = AudioFormatS16;
        spec2.numChannel = 1;

        REQUIRE_FALSE(spec1 == spec2);
    }
}

TEST_SUITE("ExtractorRealMedia")
{
    TEST_CASE("WAV audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("music.wav"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music.wav", ".wav", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate == 16000);
        CHECK(spec.numChannel == 1);
        CHECK(spec.durationMs > 0);
        CHECK(spec.format != AudioFormatUnknown);
    }

    TEST_CASE("AAC audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("48000_fltp_1.aac"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("48000_fltp_1.aac", ".aac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
        CHECK(spec.format != AudioFormatUnknown);
    }

    TEST_CASE("FLAC audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("小镇姑娘-陶喆.flac"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("小镇姑娘-陶喆.flac", ".flac", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
        CHECK(spec.format != AudioFormatUnknown);
    }

    TEST_CASE("OGG audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("Ringtones-耳聆网.ogg"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("Ringtones-耳聆网.ogg", ".ogg", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("MP3 audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("小镇姑娘-陶喆.128.mp3"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("小镇姑娘-陶喆.128.mp3", ".mp3", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
    }

    TEST_CASE("M4A audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("摇滚乐_Freesound.m4a"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("摇滚乐_Freesound.m4a", ".m4a", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
        CHECK(spec.format != AudioFormatUnknown);
    }

    TEST_CASE("AIFF audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("俱乐部音乐循环-Freesound.aiff"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("俱乐部音乐循环-Freesound.aiff", ".aiff", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
        CHECK(spec.format != AudioFormatUnknown);
    }

    TEST_CASE("ASF audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("萨克斯机.asf"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("萨克斯机.asf", ".asf", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
        CHECK(spec.durationMs > 0);
        CHECK(spec.format != AudioFormatUnknown);
    }

    TEST_CASE("WMA audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("十七岁-陶喆.96.wma"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("十七岁-陶喆.96.wma", ".wma", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    // #21：AudioSpec 契约——sampleRate / numChannel 必须有效，format / bytesPerSample 允许未知。
    // #14：素材一律经 FileSource 打开（它按 UTF-8 转宽字符），中文名与 ASCII 名同等对待；
    //      跳过分支只为「素材没随仓库下发」留口子，末尾用全量计数把它变成可审计失败。
    TEST_CASE("real media extractors report a usable audio spec")
    {
        struct SpecCase {
            const char *fileName;
            const char *extension;
        };
        const SpecCase cases[] = {
            { "music.wav", ".wav" },
            { "ring.wav", ".wav" },
            { "48000_fltp_1.aac", ".aac" },
            { "WavinFlag.aac", ".aac" },
            { "music-ape.ape", ".ape" },
            { "music-mkv.mkv", ".mkv" },
            { "小镇姑娘-陶喆.flac", ".flac" },
            { "摇滚乐_Freesound.m4a", ".m4a" },
            { "萨克斯机.asf", ".asf" },
            { "十七岁-陶喆.96.wma", ".wma" },
        };

        RealMediaFixture fixture;
        const size_t caseCount = sizeof(cases) / sizeof(cases[0]);
        size_t checked         = 0;
        for (const auto &item : cases) {
            std::shared_ptr<FileSource> source(
                new FileSource(fixture.mediaPath(item.fileName).c_str()));
            if (!source || source->initCheck() != sdk_utils::OK) {
                MESSAGE("skip (cannot open): " << item.fileName);
                continue;
            }

            INFO(item.fileName);
            std::unique_ptr<ExtractorHelper> extractor(
                ExtractorFactory::createExtractor(source.get(), item.extension, true));
            REQUIRE(extractor != nullptr); // 工厂出口校验通过才算合法提取器

            const AudioSpec spec = extractor->getAudioSpec();
            CHECK(spec.sampleRate > 0);
            CHECK(spec.numChannel > 0);
            ++checked;
        }
        MESSAGE("spec-check covered " << checked << "/" << caseCount << " file(s)");
        CHECK(checked == caseCount);
    }

    // 决策来源：#15「durationMs 的权威来源」——以包/页时间轴为准，容器声明值只作兜底。
    // 两处已知偏差都在这里守：MKV 的 Segment/Duration 被写成采样数（393216 当毫秒），
    // 实际 393216 采样 = 24576ms；OGG 原先根本不设时长（恒 0），
    // 现由末页 granulePosition（163584 采样 @44100 = 3709ms）换算。
    // 期望值来自 ffmpeg 交叉测量，系统化的双向覆盖度矩阵见 #16。
    TEST_CASE("dirty container duration does not leak into AudioSpec")
    {
        struct DurationCase {
            const char *fileName;
            const char *extension;
            uint64_t expectedMs;
        };
        const DurationCase cases[] = {
            { "music-mkv.mkv", ".mkv", 24576 },
            { "Ringtones-耳聆网.ogg", ".ogg", 3709 },
        };

        RealMediaFixture fixture;
        for (const auto &item : cases) {
            INFO(item.fileName);
            std::shared_ptr<FileSource> source;
            std::unique_ptr<ExtractorHelper> extractor;
            REQUIRE(fixture.create(item.fileName, item.extension, source, extractor));
            REQUIRE(extractor->initCheck() == sdk_utils::OK);

            const AudioSpec spec = extractor->getAudioSpec();
            REQUIRE(spec.durationMs > 0);

            // ±2%：容纳「末页 granule 不含尾部 padding」这类换算级差异，
            // 但 16 倍、恒 0 这类语义级错误一律挡在外面。
            const uint64_t tolerance = item.expectedMs / 50;
            CHECK(spec.durationMs >= item.expectedMs - tolerance);
            CHECK(spec.durationMs <= item.expectedMs + tolerance);
        }
    }

    // 决策来源：#20「受支持格式」的边界与清单。
    // 静态表 defaultExtractorMap 是人读清单的精确副本；注册表是进程级全局状态，
    // 别的用例会往里塞测试替身（`.dup_unit_test_ext` 之类），所以只断言「覆盖」不比对全等。
    TEST_CASE("supported extensions match the registry")
    {
        const std::vector<std::string> expected = { ".aac", ".aif", ".aiff", ".amr", ".ape",
                                                    ".asf", ".au",  ".flac", ".m4a", ".mka",
                                                    ".mkv", ".mp3", ".nsp",  ".ogg", ".opus",
                                                    ".w64", ".wav", ".wma" };

        std::vector<std::string> documented;
        documented.reserve(defaultExtractorMap.size());
        for (const auto &entry : defaultExtractorMap) {
            documented.push_back(entry.first);
        }
        std::sort(documented.begin(), documented.end());
        CHECK(documented == expected);

        const std::vector<std::string> registered = ExtractorFactory::registeredExtensions();
        for (const auto &ext : expected) {
            CHECK(std::find(registered.begin(), registered.end(), ext) != registered.end());
        }

        // `.amr` / `.opus` 历史上是**虚报支持**的两例：前者曾注册到 `ASFExtractor`（解不出），
        // 后者只存在于枚举里（无素材、无解码路径）。#527 起两者都有实测过的解码路径
        // （通用 avformat 读取器 + 包工厂 + ffmpeg 解码器；`#!AMR\n` 裸流与 Ogg Opus 各一份
        // 真实素材，`MediaSmoke` + 覆盖度矩阵各一行锁住），因此断言从「不得注册」翻成
        // 「必须注册」。原先那条反向断言挡的是「注册了却解不出来」，现在由覆盖度矩阵承担同一职责
        // ——只注册、不补素材的话，`every supported extension has a real-media coverage case`
        // 与 `decoded PCM matches advertised duration` 会先红。
        CHECK(std::find(registered.begin(), registered.end(), ".amr") != registered.end());
        CHECK(std::find(registered.begin(), registered.end(), ".opus") != registered.end());
    }

    // 通用 avformat 读取器把解复用器给的 codec id **直接 static_cast** 成本项目枚举
    // （`MKVExtractor::initWithFFmpegDemux`：`m_audioCodecID = static_cast<AudioCodecID>(info.codecId)`），
    // 所以 `AUDIO_CODEC_ID_*` 的值不是自由选择，而是与 ffmpeg 的 `AVCodecID` 逐位对齐的跨项目契约。
    // 写错锚点不会编译失败、也不会改变任何运行期行为（没有任何代码拿常量名做比较，
    // 值只经由 cast 来回传递），只会让后来读代码的人对着 0x12100 之类的值做错误推理——
    // 因此这条用**字面值**钉住（测试目标不引 ffmpeg 头，值取自 ffmpeg 4.4.4 的 AVCodecID）。
    TEST_CASE("avformat-passthrough codec ids match ffmpeg AVCodecID")
    {
        CHECK(static_cast<int>(AUDIO_CODEC_ID_AMR_NB) == 0x12000);
        CHECK(static_cast<int>(AUDIO_CODEC_ID_AMR_WB) == 0x12001);
        CHECK(static_cast<int>(AUDIO_CODEC_ID_OPUS) == 0x1503c);
        // 两个显式锚点本来就是这套枚举的对齐基准，一起锁住，改动时先红在锚点上。
        CHECK(static_cast<int>(AUDIO_CODEC_ID_MP2) == 0x15000);
        CHECK(static_cast<int>(AUDIO_CODEC_ID_FFWAVESYNTH) == 0x15800);
    }

    TEST_CASE("APE audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("music-ape.ape"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music-ape.ape", ".ape", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    TEST_CASE("MKV audio spec from checked-in media")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("music-mkv.mkv"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music-mkv.mkv", ".mkv", source);
        REQUIRE(source != nullptr);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        const AudioSpec spec = extractor->getAudioSpec();
        CHECK(spec.sampleRate > 0);
        CHECK(spec.numChannel > 0);
    }

    // 回归：APE 在 ffmpeg 里没有 parser，AudioDecode 遇到无 parser 的 codec 时会把
    // 「一整块输入」当成单个 packet 送进解码器，只解出第一帧（73728 采样 = 4608ms），
    // 之后 flush 收尾，表现为播到 4.6s 就切歌。#64 起边界由 APEPacketReader 在播放期
    // 现场重算、逐包交给生产链（不再有常驻 getPacketizedMetaData 表），覆盖标称时长。
    TEST_CASE("APE decode covers advertised duration")
    {
        RealMediaFixture fixture;
        REQUIRE(fixture.exists("music-ape.ape"));

        std::shared_ptr<FileSource> source;
        auto extractor = fixture.create("music-ape.ape", ".ape", source);
        REQUIRE(extractor != nullptr);
        REQUIRE(extractor->initCheck() == sdk_utils::OK);

        CHECK(extractor->getPacketizedMetaData().empty());
        CHECK(extractor->packetCount() == ExtractorHelper::kUnknownPacketCount);
        CHECK(extractor->heldPayloadBytes() == 0);

        const AudioSpec spec = extractor->getAudioSpec();
        REQUIRE(spec.durationMs > 0);
        REQUIRE(spec.sampleRate > 0);
        REQUIRE(spec.numChannel > 0);
        REQUIRE(spec.bytesPerSample > 0);

        // 走生产路径（start() → threadFunc）而不是已删除的同步 decodeNext()（#18），
        // 这样测到的就是播放器实际会产出的字节数，而不是另一条解码驱动的行为。
        const size_t frameBytes = static_cast<size_t>(spec.numChannel * spec.bytesPerSample);
        AudioRingBuffer ring(1 << 20);
        AudioStreamDecoder decoder(&ring, spec);
        REQUIRE(decoder.start(extractor.get()) == sdk_utils::OK);

        std::vector<char> sink(64 * 1024);
        unsigned long long decodedBytes = 0;
        const auto drainRing = [&ring, &sink, &decodedBytes]() {
            while (ring.availableRead() > 0) {
                const size_t once = std::min(sink.size(), ring.availableRead());
                const size_t got  = ring.read(sink.data(), once);
                if (got == 0) {
                    break;
                }
                decodedBytes += got;
            }
        };

        bool reachedEos = false;
        for (int i = 0; i < 15000 && !reachedEos; ++i) { // 15000 × 2ms = 30s 上限
            drainRing();
            const StreamDecoderState state = decoder.state();
            if (state == StreamDecoderState::EOS) {
                reachedEos = true;
            } else {
                REQUIRE(state != StreamDecoderState::ERROR);
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
        }
        drainRing(); // EOS 可能落在「刚读完 ring」与「读状态」之间，补收尾
        decoder.stop();
        REQUIRE(reachedEos);

        const unsigned long long decodedMs
            = decodedBytes / frameBytes * 1000ULL
              / static_cast<unsigned long long>(spec.sampleRate);

        // 双向判据（#16）：这个格式的解码输出就是 s16，直接用提取器 spec 换算才成立；
        // 全格式矩阵统一改取「解码后 spec」，见 test_media_coverage.cpp。
        const uint64_t tolerance = RealMediaFixture::coverageToleranceMs(spec.durationMs);
        const uint64_t lower = spec.durationMs > tolerance ? spec.durationMs - tolerance : 0;
        CHECK(decodedMs >= lower);
        CHECK(decodedMs <= spec.durationMs + tolerance);
    }
}
