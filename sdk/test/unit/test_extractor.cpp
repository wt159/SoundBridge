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
        const std::string name
            = "file_source_truncated_tail_" + std::to_string(sb_test::processId()) + ".bin";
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

        char buffer[8]     = { 0 };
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

    class Id3BufferSource : public DataSourceBase {
    public:
        explicit Id3BufferSource(const std::vector<uint8_t> &b)
            : m_b(b)
        {
        }

        sdk_utils::status_t initCheck() const override { return sdk_utils::OK; }

        ssize_t readAt(off64_t offset, void *data, size_t size) override
        {
            if (offset < 0 || static_cast<size_t>(offset) >= m_b.size()) {
                return 0;
            }
            size_t remain = m_b.size() - static_cast<size_t>(offset);
            size_t n      = size < remain ? size : remain;
            if (data && n > 0) {
                std::memcpy(data, m_b.data() + offset, n);
            }
            return static_cast<ssize_t>(n);
        }

        sdk_utils::status_t getSize(off64_t *size) override
        {
            if (size) {
                *size = static_cast<off64_t>(m_b.size());
            }
            return sdk_utils::OK;
        }

    private:
        const std::vector<uint8_t> &m_b;
    };

    static std::vector<uint8_t> id3Syncsafe4(uint32_t val)
    {
        std::vector<uint8_t> b(4, 0);
        b[0] = static_cast<uint8_t>((val >> 21) & 0x7f);
        b[1] = static_cast<uint8_t>((val >> 14) & 0x7f);
        b[2] = static_cast<uint8_t>((val >> 7) & 0x7f);
        b[3] = static_cast<uint8_t>(val & 0x7f);
        return b;
    }

    static std::vector<uint8_t> id3U32be4(uint32_t val)
    {
        return { static_cast<uint8_t>((val >> 24) & 0xff), static_cast<uint8_t>((val >> 16) & 0xff),
                 static_cast<uint8_t>((val >> 8) & 0xff), static_cast<uint8_t>(val & 0xff) };
    }

    static std::vector<uint8_t> id3Header(int ver, uint8_t flags, uint32_t bodyLen)
    {
        std::vector<uint8_t> h = { 'I', 'D', '3', static_cast<uint8_t>(ver), 0, flags, 0, 0, 0, 0 };
        std::vector<uint8_t> ss = id3Syncsafe4(bodyLen);
        for (int i = 0; i < 4; ++i) {
            h[6 + i] = ss[i];
        }
        return h;
    }

    static void id3Append(std::vector<uint8_t> & dst, const std::vector<uint8_t> &src)
    {
        dst.insert(dst.end(), src.begin(), src.end());
    }

    static std::vector<uint8_t> id3FrameV23(const char *id4, uint16_t flags,
                                            const std::vector<uint8_t> &payload,
                                            bool syncsafeSize = false)
    {
        std::vector<uint8_t> f;
        for (int i = 0; i < 4; ++i) {
            f.push_back(static_cast<uint8_t>(id4[i]));
        }
        std::vector<uint8_t> sz = syncsafeSize ? id3Syncsafe4(static_cast<uint32_t>(payload.size()))
                                               : id3U32be4(static_cast<uint32_t>(payload.size()));
        id3Append(f, sz);
        f.push_back(static_cast<uint8_t>((flags >> 8) & 0xff));
        f.push_back(static_cast<uint8_t>(flags & 0xff));
        id3Append(f, payload);
        return f;
    }

    static std::vector<uint8_t> id3FrameV22(const char *id3, const std::vector<uint8_t> &payload)
    {
        std::vector<uint8_t> f;
        for (int i = 0; i < 3; ++i) {
            f.push_back(static_cast<uint8_t>(id3[i]));
        }
        f.push_back(static_cast<uint8_t>((payload.size() >> 16) & 0xff));
        f.push_back(static_cast<uint8_t>((payload.size() >> 8) & 0xff));
        f.push_back(static_cast<uint8_t>(payload.size() & 0xff));
        id3Append(f, payload);
        return f;
    }

    static std::vector<uint8_t> id3StrBytes(const char *s, uint8_t enc = 0x00)
    {
        std::vector<uint8_t> b = { enc };
        while (*s) {
            b.push_back(static_cast<uint8_t>(*s++));
        }
        return b;
    }

    static std::vector<uint8_t> id3Pad4()
    {
        return std::vector<uint8_t>(4, 0);
    }

    // 能红变异：ID3::applyV2ExtendedHeader ext_size < 6 → ext_size < 5（M1）
    TEST_CASE("ID3v2.4 extended header parses title and rejects short ext size")
    {
        std::vector<uint8_t> tit2 = id3FrameV23("TIT2", 0, id3StrBytes("Title"), true);
        std::vector<uint8_t> body = { 0, 0, 0, 10, 0, 0, 0, 0, 0, 0 };
        id3Append(body, tit2);
        id3Append(body, id3Pad4());
        std::vector<uint8_t> full = id3Header(4, 0x40, static_cast<uint32_t>(body.size()));
        id3Append(full, body);
        ID3 tag(full.data(), full.size(), true);
        CHECK_MESSAGE(tag.isValid(), "S1_pos_valid");
        if (!tag.isValid()) {
            return;
        }
        CHECK_MESSAGE(tag.version() == ID3::ID3_V2_4, "S1_pos_ver");
        CHECK_MESSAGE(tag.rawSize() == full.size(), "S1_pos_rawsize");
        {
            ID3::Iterator it(tag, "TIT2");
            bool found = !it.done();
            CHECK_MESSAGE(found, "S1_pos_found");
            if (found) {
                std::string s;
                it.getString(&s);
                CHECK_MESSAGE(s == "Title", "S1_pos_str");
            }
        }

        std::vector<uint8_t> negBody(30, 0);
        std::vector<uint8_t> ss5 = id3Syncsafe4(5);
        for (int i = 0; i < 4; ++i) {
            negBody[i] = ss5[i];
        }
        std::vector<uint8_t> negFull = id3Header(4, 0x40, static_cast<uint32_t>(negBody.size()));
        id3Append(negFull, negBody);
        ID3 neg(negFull.data(), negFull.size(), true);
        CHECK_MESSAGE(!neg.isValid(), "S1_neg_invalid");
    }

    // 能红变异：ID3::applyV2ExtendedHeader extendedHeaderSize += 4 → += 3（M8）
    TEST_CASE("ID3v2.3 extended header alignment rejects inconsistent frame offsets")
    {
        std::vector<uint8_t> tit2 = id3FrameV23("TIT2", 0, id3StrBytes("Title"), false);
        std::vector<uint8_t> b1   = { 0, 0, 0, 2, 0, 0 };
        id3Append(b1, tit2);
        std::vector<uint8_t> f1 = id3Header(3, 0x40, static_cast<uint32_t>(b1.size()));
        id3Append(f1, b1);
        ID3 tag1(f1.data(), f1.size(), true);
        CHECK_MESSAGE(tag1.isValid(), "S2_a_valid");
        if (tag1.isValid()) {
            CHECK_MESSAGE(tag1.version() == ID3::ID3_V2_3, "S2_a_ver");
            ID3::Iterator it(tag1, "TIT2");
            bool fnd1 = !it.done();
            CHECK_MESSAGE(fnd1, "S2_a_found");
            if (fnd1) {
                std::string s1;
                it.getString(&s1);
                CHECK_MESSAGE(s1 == "Title", "S2_a_str");
            }
        }

        std::vector<uint8_t> b2 = { 0, 0, 0, 6, 0, 0, 0, 0, 0, 20 };
        id3Append(b2, tit2);
        b2.insert(b2.end(), 20, 0);
        std::vector<uint8_t> f2 = id3Header(3, 0x40, static_cast<uint32_t>(b2.size()));
        id3Append(f2, b2);
        ID3 tag2(f2.data(), f2.size(), true);
        CHECK_MESSAGE(tag2.isValid(), "S2_b_valid");
        if (tag2.isValid()) {
            ID3::Iterator it(tag2, "TIT2");
            bool fnd = !it.done();
            CHECK_MESSAGE(fnd, "S2_b_found");
            if (fnd) {
                std::string s;
                it.getString(&s);
                CHECK_MESSAGE(s == "Title", "S2_b_str");
                it.next();
                CHECK_MESSAGE(it.done(), "S2_b_done_after_frame");
            }
        }

        std::vector<uint8_t> b3 = { 0, 0, 0, 6, 0, 0, 0, 0, 0, 37 };
        id3Append(b3, tit2);
        b3.insert(b3.end(), 20, 0);
        std::vector<uint8_t> f3 = id3Header(3, 0x40, static_cast<uint32_t>(b3.size()));
        id3Append(f3, b3);
        ID3 tag3(f3.data(), f3.size(), true);
        CHECK_MESSAGE(!tag3.isValid(), "S2_c_invalid");
    }

    // 能红变异：ID3::removeUnsynchronizationV2_4 dataSize -= 4 → dataSize -= 3（M2）
    TEST_CASE("ID3v2.4 unsynchronization removal preserves encoded payload")
    {
        std::vector<uint8_t> body = { 'T', 'I', 'T', '2' };
        id3Append(body, id3Syncsafe4(9));
        body.push_back(0x00);
        body.push_back(0x03);
        id3Append(body, id3Syncsafe4(4));
        const uint8_t enc5[5] = { 0x00, 'A', 0xff, 0x00, 'B' };
        body.insert(body.end(), enc5, enc5 + 5);
        id3Append(body, id3FrameV23("TPE1", 0, id3StrBytes("Next"), true));
        id3Append(body, id3Pad4());
        std::vector<uint8_t> full = id3Header(4, 0x00, static_cast<uint32_t>(body.size()));
        id3Append(full, body);
        ID3 tag(full.data(), full.size(), true);
        CHECK_MESSAGE(tag.isValid(), "S3_valid");
        if (!tag.isValid()) {
            return;
        }
        {
            ID3::Iterator it(tag, "TIT2");
            bool f1 = !it.done();
            CHECK_MESSAGE(f1, "S3_tit2_found");
            if (f1) {
                std::string s1;
                it.getString(&s1);
                const char expected1[3] = { 'A', static_cast<char>(0xff), 'B' };
                CHECK_MESSAGE(s1 == std::string(expected1, 3), "S3_tit2_str");
            }
        }
        {
            ID3::Iterator it(tag, "TPE1");
            bool f2 = !it.done();
            CHECK_MESSAGE(f2, "S3_tpe1_found");
            if (f2) {
                std::string s2;
                it.getString(&s2);
                CHECK_MESSAGE(s2 == "Next", "S3_tpe1_str");
            }
        }
    }

    // 能红变异：ID3::parseV2 removeUnsynchronizationV2_4 iTunes fallback → success = false（M3）
    TEST_CASE("ID3v2.4 syncsafe large frame length parses data and rejects non-syncsafe size")
    {
        std::vector<uint8_t> body(10 + 32778, 'x');
        body[0]                   = 'T';
        body[1]                   = 'I';
        body[2]                   = 'T';
        body[3]                   = '2';
        body[4]                   = 0x00;
        body[5]                   = 0x00;
        body[6]                   = 0x80;
        body[7]                   = 0x0A;
        body[8]                   = 0x00;
        body[9]                   = 0x00;
        body[10]                  = 0x00;
        std::vector<uint8_t> full = id3Header(4, 0x00, static_cast<uint32_t>(body.size()));
        id3Append(full, body);
        ID3 tag(full.data(), full.size(), true);
        CHECK_MESSAGE(tag.isValid(), "S4_pos_valid");
        if (tag.isValid()) {
            ID3::Iterator it(tag, "TIT2");
            bool fnd = !it.done();
            CHECK_MESSAGE(fnd, "S4_pos_found");
            if (fnd) {
                size_t len       = 0;
                const uint8_t *p = it.getData(&len);
                CHECK_MESSAGE(p != nullptr, "S4_pos_ptr");
                CHECK_MESSAGE(len == 32778, "S4_pos_len");
                if (p && len == 32778) {
                    const bool edgeBytesOk = (p[0] == 0x00 && p[len - 1] == 'x');
                    CHECK_MESSAGE(edgeBytesOk, "S4_pos_bytes");
                }
            }
        }

        std::vector<uint8_t> nbody(1024, 'x');
        for (int i = 0; i < 4; ++i) {
            nbody[4 + i] = 0x7f;
        }
        nbody[0]                   = 'T';
        nbody[1]                   = 'I';
        nbody[2]                   = 'T';
        nbody[3]                   = '2';
        std::vector<uint8_t> nfull = id3Header(4, 0x00, static_cast<uint32_t>(nbody.size()));
        id3Append(nfull, nbody);
        ID3 neg(nfull.data(), nfull.size(), true);
        CHECK_MESSAGE(!neg.isValid(), "S4_neg_invalid");
    }

    // 能红变异：ID3::Iterator::findV23Frame v2.4 压缩标志掩码 0x004c → 0x0000（M4a）
    // 能红变异：ID3::Iterator::findV23Frame v2.3 标志掩码 0x00e0 → 0x0000（M4b）
    // 能红变异：ID3::Iterator::findV22Frame mFrameSize += 6 → += 5（M9）
    TEST_CASE("ID3 frame flags skip unsupported frames and walk v2.2 frames")
    {
        std::vector<uint8_t> bodyA = id3FrameV23("TIT2", 0x0008, id3StrBytes("Bad"), true);
        id3Append(bodyA, id3FrameV23("TIT2", 0, id3StrBytes("Good"), true));
        id3Append(bodyA, id3Pad4());
        std::vector<uint8_t> fA = id3Header(4, 0x00, static_cast<uint32_t>(bodyA.size()));
        id3Append(fA, bodyA);
        ID3 tagA(fA.data(), fA.size(), true);
        if (tagA.isValid()) {
            ID3::Iterator it(tagA, "TIT2");
            bool fa = !it.done();
            CHECK_MESSAGE(fa, "S5_v24_skip_found");
            if (fa) {
                std::string sa;
                it.getString(&sa);
                CHECK_MESSAGE(sa == "Good", "S5_v24_skip_str");
            }
        } else {
            CHECK_MESSAGE(tagA.isValid(), "S5_v24_valid");
        }

        std::vector<uint8_t> bodyB = id3FrameV23("TIT2", 0x0008, id3StrBytes("Bad"), true);
        id3Append(bodyB, id3Pad4());
        std::vector<uint8_t> fB = id3Header(4, 0x00, static_cast<uint32_t>(bodyB.size()));
        id3Append(fB, bodyB);
        ID3 tagB(fB.data(), fB.size(), true);
        if (tagB.isValid()) {
            ID3::Iterator itB(tagB, "TIT2");
            CHECK_MESSAGE(itB.done(), "S5_v24_done");
        }

        std::vector<uint8_t> bodyC = id3FrameV23("TIT2", 0x0080, id3StrBytes("Bad"), false);
        id3Append(bodyC, id3Pad4());
        std::vector<uint8_t> fC = id3Header(3, 0x00, static_cast<uint32_t>(bodyC.size()));
        id3Append(fC, bodyC);
        ID3 tagC(fC.data(), fC.size(), true);
        if (tagC.isValid()) {
            ID3::Iterator itC(tagC, "TIT2");
            CHECK_MESSAGE(itC.done(), "S5_v23_done");
        }

        std::vector<uint8_t> body22 = id3FrameV22("TT2", id3StrBytes("Old"));
        id3Append(body22, id3FrameV22("TP1", id3StrBytes("Art")));
        id3Append(body22, id3Pad4());
        std::vector<uint8_t> f22 = id3Header(2, 0x00, static_cast<uint32_t>(body22.size()));
        id3Append(f22, body22);
        ID3 tag22(f22.data(), f22.size(), true);
        CHECK_MESSAGE(tag22.isValid(), "S5_v22_valid");
        if (!tag22.isValid()) {
            return;
        }
        CHECK_MESSAGE(tag22.version() == ID3::ID3_V2_2, "S5_v22_ver");
        {
            ID3::Iterator it1(tag22, "TT2");
            bool fd1 = !it1.done();
            CHECK_MESSAGE(fd1, "S5_v22_tt2_found");
            if (fd1) {
                std::string s, id;
                it1.getString(&s);
                it1.getID(&id);
                CHECK_MESSAGE(s == "Old", "S5_v22_tt2_str");
                CHECK_MESSAGE(id == "TT2", "S5_v22_tt2_id");
            }
        }
        {
            ID3::Iterator it2(tag22, "TP1");
            bool fd2 = !it2.done();
            CHECK_MESSAGE(fd2, "S5_v22_tp1_found");
            if (fd2) {
                std::string s2;
                it2.getString(&s2);
                CHECK_MESSAGE(s2 == "Art", "S5_v22_tp1_str");
            }
        }
    }

    // 能红变异：ID3::Iterator::getstring otherdata frameData += 4 → frameData += 1（M5）
    TEST_CASE("ID3v2.3 COMM second string skips language and descriptor")
    {
        const uint8_t commPayload[10] = { 0x00, 'e', 'n', 'g', 'c', 'm', 'd', 0x00, 'H', 'i' };
        std::vector<uint8_t> body
            = id3FrameV23("COMM", 0, std::vector<uint8_t>(commPayload, commPayload + 10), false);
        id3Append(body, id3Pad4());
        std::vector<uint8_t> full = id3Header(3, 0x00, static_cast<uint32_t>(body.size()));
        id3Append(full, body);
        ID3 tag(full.data(), full.size(), true);
        CHECK_MESSAGE(tag.isValid(), "S6_valid");
        if (!tag.isValid()) {
            return;
        }
        ID3::Iterator it(tag, "COMM");
        bool fnd = !it.done();
        CHECK_MESSAGE(fnd, "S6_comm_found");
        if (!fnd) {
            return;
        }
        std::string first, second;
        it.getString(&first, &second);
        CHECK_MESSAGE(second == "Hi", "S6_comm_comment");
    }

    // 能红变异：ID3::Iterator::getstring v1.1 mOffset == 126 || mOffset == 127 → mOffset ==
    // 125（M6）
    TEST_CASE("ID3v1.1 DataSourceBase track number and title decode")
    {
        std::vector<uint8_t> buf(128, 0);
        buf[0] = 'T';
        buf[1] = 'A';
        buf[2] = 'G';
        for (int i = 0; i < 30; ++i) {
            buf[3 + i] = 'A';
        }
        buf[125] = 0;
        buf[126] = 7;
        buf[127] = 17;
        Id3BufferSource src(buf);
        ID3 tag(&src, false, 0);
        CHECK_MESSAGE(tag.isValid(), "S7_valid");
        if (!tag.isValid()) {
            return;
        }
        CHECK_MESSAGE(tag.version() == ID3::ID3_V1_1, "S7_ver");
        {
            ID3::Iterator it(tag, "TRK");
            bool f1 = !it.done();
            CHECK_MESSAGE(f1, "S7_trk_found");
            if (f1) {
                std::string s1, id;
                it.getString(&s1);
                it.getID(&id);
                CHECK_MESSAGE(s1 == "7", "S7_trk_str");
                CHECK_MESSAGE(id == "TRK", "S7_getid_trk");
            }
        }
        {
            ID3::Iterator it(tag, "TT2");
            bool f2 = !it.done();
            CHECK_MESSAGE(f2, "S7_tt2_found");
            if (f2) {
                std::string s2;
                it.getString(&s2);
                CHECK_MESSAGE(s2 == std::string(30, 'A'), "S7_tt2_str");
            }
        }
    }

    // 能红变异：StringSize strnlen + 1 → 去掉 + 1（M7'）
    TEST_CASE("ID3v2.3 APIC album art length bytes and negative cases")
    {
        std::vector<uint8_t> artPayload = { 0x00, 'i',  'm',  'a',  'g',  'e',  '/',  'p', 'n',
                                            'g',  0x00, 0x03, 0x00, 0x89, 0x50, 0x4E, 0x47 };
        std::vector<uint8_t> body       = id3FrameV23("APIC", 0, artPayload, false);
        id3Append(body, id3Pad4());
        std::vector<uint8_t> full = id3Header(3, 0x00, static_cast<uint32_t>(body.size()));
        id3Append(full, body);
        ID3 tag(full.data(), full.size(), true);
        CHECK_MESSAGE(tag.isValid(), "S8_valid");
        if (!tag.isValid()) {
            return;
        }
        size_t len       = 999;
        const uint8_t *p = static_cast<const uint8_t *>(tag.getAlbumArt(&len, nullptr));
        CHECK_MESSAGE(p != nullptr, "S8_art_ptr");
        CHECK_MESSAGE(len == 4, "S8_art_len");
        if (p && len == 4) {
            const bool artBytesOk = (p[0] == 0x89 && p[1] == 0x50 && p[2] == 0x4E && p[3] == 0x47);
            CHECK_MESSAGE(artBytesOk, "S8_art_bytes");
        }

        std::vector<uint8_t> negPayloadA
            = { 0x00, 'i', 'm', 'a', 'g', 'e', '/', 'p', 'n', 'g', 0x00, 0x03 };
        std::vector<uint8_t> nbA = id3FrameV23("APIC", 0, negPayloadA, false);
        id3Append(nbA, id3Pad4());
        std::vector<uint8_t> nfA = id3Header(3, 0x00, static_cast<uint32_t>(nbA.size()));
        id3Append(nfA, nbA);
        ID3 tagNA(nfA.data(), nfA.size(), true);
        size_t lenA    = 999;
        const void *pA = tagNA.getAlbumArt(&lenA, nullptr);
        CHECK_MESSAGE(pA == nullptr, "S8_negA_null");
        CHECK_MESSAGE(lenA == 0, "S8_negA_len0");

        std::vector<uint8_t> nbB = id3FrameV23("TIT2", 0, id3StrBytes("NoArt"), false);
        id3Append(nbB, id3Pad4());
        std::vector<uint8_t> nfB = id3Header(3, 0x00, static_cast<uint32_t>(nbB.size()));
        id3Append(nfB, nbB);
        ID3 tagNB(nfB.data(), nfB.size(), true);
        size_t lenB    = 999;
        const void *pB = tagNB.getAlbumArt(&lenB, nullptr);
        CHECK_MESSAGE(pB == nullptr, "S8_negB_null");
        CHECK_MESSAGE(lenB == 0, "S8_negB_len0");

        std::vector<uint8_t> negPayloadC = { 0x00, 'i', 'm', 'g' };
        std::vector<uint8_t> nbC         = id3FrameV23("APIC", 0, negPayloadC, false);
        id3Append(nbC, id3Pad4());
        std::vector<uint8_t> nfC = id3Header(3, 0x00, static_cast<uint32_t>(nbC.size()));
        id3Append(nfC, nbC);
        ID3 tagNC(nfC.data(), nfC.size(), true);
        size_t lenC    = 999;
        const void *pC = tagNC.getAlbumArt(&lenC, nullptr);
        CHECK_MESSAGE(pC == nullptr, "S8_negC_null");
        CHECK_MESSAGE(lenC == 0, "S8_negC_len0");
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
            { "music.wav", ".wav" },           { "ring.wav", ".wav" },
            { "48000_fltp_1.aac", ".aac" },    { "WavinFlag.aac", ".aac" },
            { "music-ape.ape", ".ape" },       { "music-mkv.mkv", ".mkv" },
            { "小镇姑娘-陶喆.flac", ".flac" }, { "摇滚乐_Freesound.m4a", ".m4a" },
            { "萨克斯机.asf", ".asf" },        { "十七岁-陶喆.96.wma", ".wma" },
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
        const std::vector<std::string> expected
            = { ".aac", ".aif", ".aiff", ".amr", ".ape", ".asf",  ".au",  ".flac", ".m4a",
                ".mka", ".mkv", ".mp3",  ".nsp", ".ogg", ".opus", ".w64", ".wav",  ".wma" };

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
    // （`AvformatInitProbe.cpp`：`result.codecId = static_cast<AudioCodecID>(info.codecId)`），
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
        const auto drainRing            = [&ring, &sink, &decodedBytes]() {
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

        const unsigned long long decodedMs = decodedBytes / frameBytes * 1000ULL
            / static_cast<unsigned long long>(spec.sampleRate);

        // 双向判据（#16）：这个格式的解码输出就是 s16，直接用提取器 spec 换算才成立；
        // 全格式矩阵统一改取「解码后 spec」，见 test_media_coverage.cpp。
        const uint64_t tolerance = RealMediaFixture::coverageToleranceMs(spec.durationMs);
        const uint64_t lower     = spec.durationMs > tolerance ? spec.durationMs - tolerance : 0;
        CHECK(decodedMs >= lower);
        CHECK(decodedMs <= spec.durationMs + tolerance);
    }
}
