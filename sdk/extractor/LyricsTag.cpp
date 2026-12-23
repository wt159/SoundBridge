#include "LyricsTag.hpp"
#include "mp3/ID3.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace lyrics_tag {

namespace {

    const uint32_t kReplacementChar = 0xFFFD;

    bool isContinuationByte(uint8_t b)
    {
        return (b & 0xC0) == 0x80;
    }

    void appendCodePoint(std::string &out, uint32_t cp)
    {
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    // 容错 UTF-8 解码：非法序列按「最大子部」替换为一个 U+FFFD，输出必为合法 UTF-8。
    std::string sanitizeUtf8(const char *data, size_t size)
    {
        std::string out;
        out.reserve(size);
        size_t i = 0;
        while (i < size) {
            const uint8_t b = static_cast<uint8_t>(data[i]);
            if (b < 0x80) {
                out.push_back(static_cast<char>(b));
                ++i;
                continue;
            }
            if (b >= 0xC2 && b <= 0xDF) {
                if (i + 1 < size && isContinuationByte(static_cast<uint8_t>(data[i + 1]))) {
                    out.append(data + i, 2);
                    i += 2;
                } else {
                    appendCodePoint(out, kReplacementChar);
                    ++i;
                }
                continue;
            }
            if (b >= 0xE0 && b <= 0xEF) {
                bool secondOk
                    = (i + 1 < size) && isContinuationByte(static_cast<uint8_t>(data[i + 1]));
                if (secondOk) {
                    const uint8_t b2 = static_cast<uint8_t>(data[i + 1]);
                    if ((b == 0xE0 && b2 < 0xA0) || (b == 0xED && b2 > 0x9F)) {
                        secondOk = false; // overlong / surrogate
                    }
                }
                if (!secondOk) {
                    appendCodePoint(out, kReplacementChar);
                    ++i;
                    continue;
                }
                if (i + 2 < size && isContinuationByte(static_cast<uint8_t>(data[i + 2]))) {
                    out.append(data + i, 3);
                    i += 3;
                } else {
                    appendCodePoint(out, kReplacementChar);
                    i += 2; // consume lead + valid second (maximal subpart)
                }
                continue;
            }
            if (b >= 0xF0 && b <= 0xF4) {
                bool secondOk
                    = (i + 1 < size) && isContinuationByte(static_cast<uint8_t>(data[i + 1]));
                if (secondOk) {
                    const uint8_t b2 = static_cast<uint8_t>(data[i + 1]);
                    if ((b == 0xF0 && b2 < 0x90) || (b == 0xF4 && b2 > 0x8F)) {
                        secondOk = false; // overlong / > U+10FFFF
                    }
                }
                if (!secondOk) {
                    appendCodePoint(out, kReplacementChar);
                    ++i;
                    continue;
                }
                if (i + 2 < size && isContinuationByte(static_cast<uint8_t>(data[i + 2]))) {
                    if (i + 3 < size && isContinuationByte(static_cast<uint8_t>(data[i + 3]))) {
                        out.append(data + i, 4);
                        i += 4;
                    } else {
                        appendCodePoint(out, kReplacementChar);
                        i += 3;
                    }
                } else {
                    appendCodePoint(out, kReplacementChar);
                    i += 2;
                }
                continue;
            }
            // 孤立续字节 / 0xC0–0xC1 / 0xF5–0xFF
            appendCodePoint(out, kReplacementChar);
            ++i;
        }
        return out;
    }

    bool isAsciiWhitespace(uint8_t b)
    {
        return b == 0x20 || b == 0x09 || b == 0x0A || b == 0x0D || b == 0x0B || b == 0x0C;
    }

    // 统一归一核心：rawLimit 已由调用方先行检查（USLT 的原始文本段 / VorbisComment 值）。
    Normalized normalizeCore(const char *data, size_t size)
    {
        Normalized result;
        const uint8_t *bytes = reinterpret_cast<const uint8_t *>(data);

        // 1) 剥前导 U+FEFF（EF BB BF）
        size_t begin = 0;
        if (size >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
            begin = 3;
        }
        // 2) 剥尾部 U+0000
        size_t end = size;
        while (end > begin && bytes[end - 1] == 0x00) {
            --end;
        }
        // 3) 剩余仍含 U+0000 → encoding
        for (size_t i = begin; i < end; ++i) {
            if (bytes[i] == 0x00) {
                result.reason = Reason::Encoding;
                return result;
            }
        }

        // 4) 容错解码（非法序列 → U+FFFD）
        std::string sanitized = sanitizeUtf8(data + begin, end - begin);
        if (sanitized.size() > kMaxNormalizedBytes) {
            result.reason = Reason::Oversize;
            return result;
        }
        // 5) 原始行数上限（按 CRLF/LF/CR 切分；空行也计；空文本不参与）
        if (!sanitized.empty()) {
            size_t lines = 1;
            for (size_t i = 0; i < sanitized.size(); ++i) {
                const char c = sanitized[i];
                if (c == '\r') {
                    ++lines;
                    if (i + 1 < sanitized.size() && sanitized[i + 1] == '\n') {
                        ++i;
                    }
                } else if (c == '\n') {
                    ++lines;
                }
            }
            if (lines > kMaxLines) {
                result.reason = Reason::Oversize;
                return result;
            }
        }
        // 6) 仅当整段只含 ASCII 空白字符 → 无歌词（空串，不算拒绝）
        bool allWhitespace = true;
        for (size_t i = 0; i < sanitized.size(); ++i) {
            if (!isAsciiWhitespace(static_cast<uint8_t>(sanitized[i]))) {
                allWhitespace = false;
                break;
            }
        }
        if (allWhitespace) {
            result.text.clear();
        } else {
            result.text = sanitized;
        }
        return result;
    }

    std::string decodeUtf16(const uint8_t *data, size_t size, bool bigEndian)
    {
        std::string out;
        out.reserve(size);
        const size_t units = size / 2; // 落单的尾字节丢弃
        size_t i           = 0;
        while (i < units) {
            const uint8_t lo    = bigEndian ? data[2 * i + 1] : data[2 * i];
            const uint8_t hi    = bigEndian ? data[2 * i] : data[2 * i + 1];
            const uint16_t unit = static_cast<uint16_t>((hi << 8) | lo);
            if (unit >= 0xD800 && unit <= 0xDBFF) {
                if (i + 1 < units) {
                    const uint8_t lo2   = bigEndian ? data[2 * (i + 1) + 1] : data[2 * (i + 1)];
                    const uint8_t hi2   = bigEndian ? data[2 * (i + 1)] : data[2 * (i + 1) + 1];
                    const uint16_t next = static_cast<uint16_t>((hi2 << 8) | lo2);
                    if (next >= 0xDC00 && next <= 0xDFFF) {
                        const uint32_t cp = 0x10000u
                            + ((static_cast<uint32_t>(unit) - 0xD800u) << 10)
                            + (static_cast<uint32_t>(next) - 0xDC00u);
                        appendCodePoint(out, cp);
                        i += 2;
                        continue;
                    }
                }
                appendCodePoint(out, kReplacementChar); // 未配对高代理项
                ++i;
                continue;
            }
            if (unit >= 0xDC00 && unit <= 0xDFFF) {
                appendCodePoint(out, kReplacementChar); // 未配对低代理项
                ++i;
                continue;
            }
            appendCodePoint(out, unit);
            ++i;
        }
        return out;
    }

    // DataSource 区间 → VorbisCommentView（FLAC 的既有入口走这一层，行为逐字不变）。
    class SourceCommentView : public VorbisCommentView {
    public:
        SourceCommentView(DataSourceBase *source, uint64_t begin, uint64_t size)
            : m_source(source)
            , m_begin(begin)
            , m_size(size)
        {
        }

        uint64_t size() const override { return m_size; }

        bool read(uint64_t rel, char *out, size_t len) const override
        {
            if (len == 0) {
                return true;
            }
            if (rel > m_size || len > m_size - rel) {
                return false;
            }
            const off64_t off = static_cast<off64_t>(m_begin + rel);
            return m_source->readAt(off, out, len) == static_cast<ssize_t>(len);
        }

    private:
        DataSourceBase *m_source;
        uint64_t m_begin;
        uint64_t m_size;
    };

    // 有界区域读取（VorbisComment）：所有访问都不越过 [0, view.size())。
    bool readU32Le(const VorbisCommentView &view, uint64_t rel, uint32_t &out)
    {
        uint8_t buf[4];
        if (!view.read(rel, reinterpret_cast<char *>(buf), sizeof(buf))) {
            return false;
        }
        out = static_cast<uint32_t>(buf[0]) | (static_cast<uint32_t>(buf[1]) << 8)
            | (static_cast<uint32_t>(buf[2]) << 16) | (static_cast<uint32_t>(buf[3]) << 24);
        return true;
    }

    bool readBytes(const VorbisCommentView &view, uint64_t rel, char *out, size_t len)
    {
        if (len == 0) {
            return true;
        }
        return view.read(rel, out, len);
    }

    bool equalsAsciiIgnoreCase(const char *a, size_t aLen, const char *b)
    {
        const size_t bLen = std::strlen(b);
        if (aLen != bLen) {
            return false;
        }
        for (size_t i = 0; i < aLen; ++i) {
            char ca = a[i];
            char cb = b[i];
            if (ca >= 'a' && ca <= 'z') {
                ca = static_cast<char>(ca - 'a' + 'A');
            }
            if (cb >= 'a' && cb <= 'z') {
                cb = static_cast<char>(cb - 'a' + 'A');
            }
            if (ca != cb) {
                return false;
            }
        }
        return true;
    }

    // 单趟扫描：结构畸形返回 false（由调用方记一条 malformed）。
    bool scanVorbisPass(const VorbisCommentView &view, const char *wantedKey, Collector &collector)
    {
        const uint64_t size = view.size();
        if (size < 4) {
            return false;
        }
        uint32_t vendorLen = 0;
        if (!readU32Le(view, 0, vendorLen)) {
            return false;
        }
        if (vendorLen > size - 4) {
            return false;
        }
        uint64_t rel = static_cast<uint64_t>(4) + vendorLen;
        if (size - rel < 4) {
            return false;
        }
        uint32_t count = 0;
        if (!readU32Le(view, rel, count)) {
            return false;
        }
        rel += 4;
        for (uint32_t i = 0; i < count; ++i) {
            if (collector.hasText()) {
                return true;
            }
            if (size - rel < 4) {
                return false;
            }
            uint32_t entryLen = 0;
            if (!readU32Le(view, rel, entryLen)) {
                return false;
            }
            rel += 4;
            if (entryLen > size - rel) {
                return false;
            }
            // 只读键前缀（最多 16 字节）以定位 '='；其它键不读入、不分配。
            const size_t keyProbe = std::min<size_t>(entryLen, 16);
            char probe[16];
            if (keyProbe > 0 && !readBytes(view, rel, probe, keyProbe)) {
                return false;
            }
            size_t eqPos = keyProbe;
            for (size_t k = 0; k < keyProbe; ++k) {
                if (probe[k] == '=') {
                    eqPos = k;
                    break;
                }
            }
            if (eqPos < keyProbe && equalsAsciiIgnoreCase(probe, eqPos, wantedKey)) {
                const uint64_t valueLen = static_cast<uint64_t>(entryLen) - (eqPos + 1);
                Candidate candidate;
                if (valueLen > kMaxRawBytes) {
                    candidate.normalized.reason = Reason::Oversize;
                    candidate.rawBytes          = static_cast<size_t>(
                        std::min<uint64_t>(valueLen, static_cast<uint64_t>(SIZE_MAX)));
                    collector.consider(candidate);
                } else {
                    std::string raw(static_cast<size_t>(valueLen), '\0');
                    if (valueLen > 0
                        && !readBytes(view, rel + eqPos + 1, &raw[0],
                                      static_cast<size_t>(valueLen))) {
                        return false;
                    }
                    candidate.normalized = normalizeUtf8(raw.data(), raw.size());
                    candidate.rawBytes   = raw.size();
                    collector.consider(candidate);
                }
            }
            rel += entryLen;
        }
        return true;
    }

    // 与 ID3.cpp 的 kMaxMetadataSize 同口径（3 MiB）：超过它的 ID3 头会被 ID3 自己拒绝，
    // 这里提前挡住，避免按 chunkSize / 声明长度做大分配。
    const uint64_t kMaxId3TagBodyBytes = 3 * 1024 * 1024;

} // namespace

const char *reasonName(Reason reason)
{
    switch (reason) {
    case Reason::Malformed:
        return "malformed";
    case Reason::Encoding:
        return "encoding";
    case Reason::Oversize:
        return "oversize";
    case Reason::None:
    default:
        return "none";
    }
}

Normalized normalizeUtf8(const char *data, size_t size)
{
    if (data == nullptr) {
        size = 0;
    }
    if (size > kMaxRawBytes) {
        Normalized result;
        result.reason = Reason::Oversize;
        return result;
    }
    return normalizeCore(data == nullptr ? "" : data, size);
}

void Collector::considerNormalized(const Normalized &normalized, size_t rawBytes,
                                   bool emptyDescriptor)
{
    Candidate candidate;
    candidate.normalized      = normalized;
    candidate.rawBytes        = rawBytes;
    candidate.emptyDescriptor = emptyDescriptor;
    consider(candidate);
}

void Collector::consider(const Candidate &candidate)
{
    if (!m_text.empty()) {
        return;
    }
    if (candidate.normalized.reason != Reason::None) {
        if (m_rejectReason == Reason::None) {
            m_rejectReason = candidate.normalized.reason;
            m_rejectBytes  = candidate.rawBytes;
        }
        return;
    }
    if (!candidate.normalized.text.empty()) {
        m_text         = candidate.normalized.text;
        m_rejectReason = Reason::None; // 最终文本非空 ⇒ 丢弃拒绝记录
        m_rejectBytes  = 0;
    }
}

Candidate decodeUslt(const uint8_t *payload, size_t size)
{
    Candidate out;
    if (payload == nullptr || size < 4) {
        out.normalized.reason = Reason::Malformed;
        out.rawBytes          = 0;
        return out;
    }
    const uint8_t enc = payload[0];
    if (enc > 0x03) {
        out.normalized.reason = Reason::Malformed;
        out.rawBytes          = 0;
        return out;
    }

    const bool wide = (enc == 0x01 || enc == 0x02);
    size_t descEnd  = size;
    bool found      = false;
    size_t pos      = 4;
    if (!wide) {
        while (pos < size) {
            if (payload[pos] == 0x00) {
                descEnd = pos;
                found   = true;
                break;
            }
            ++pos;
        }
    } else {
        while (pos + 1 < size) {
            if (payload[pos] == 0x00 && payload[pos + 1] == 0x00) {
                descEnd = pos;
                found   = true;
                break;
            }
            pos += 2;
        }
    }
    if (!found) {
        out.normalized.reason = Reason::Malformed;
        out.rawBytes          = 0;
        return out;
    }

    out.emptyDescriptor    = (descEnd == 4);
    const size_t textStart = descEnd + (wide ? 2 : 1);
    const size_t rawLen    = size - textStart;
    out.rawBytes           = rawLen;
    if (rawLen > kMaxRawBytes) {
        out.normalized.reason = Reason::Oversize;
        return out;
    }

    const uint8_t *text = payload + textStart;
    switch (enc) {
    case 0x00: {
        // ISO-8859-1：字节直映 U+0000–U+00FF。
        std::string latin1;
        latin1.reserve(rawLen);
        for (size_t i = 0; i < rawLen; ++i) {
            appendCodePoint(latin1, text[i]);
        }
        out.normalized = normalizeCore(latin1.data(), latin1.size());
        break;
    }
    case 0x01: {
        if (rawLen < 2) {
            out.normalized.reason = Reason::Malformed;
            break;
        }
        bool bigEndian = false;
        if (text[0] == 0xFE && text[1] == 0xFF) {
            bigEndian = true;
        } else if (text[0] == 0xFF && text[1] == 0xFE) {
            bigEndian = false;
        } else {
            out.normalized.reason = Reason::Malformed;
            break;
        }
        const std::string decoded = decodeUtf16(text + 2, rawLen - 2, bigEndian);
        out.normalized            = normalizeCore(decoded.data(), decoded.size());
        break;
    }
    case 0x02: {
        const std::string decoded = decodeUtf16(text, rawLen, true);
        out.normalized            = normalizeCore(decoded.data(), decoded.size());
        break;
    }
    case 0x03:
    default: {
        out.normalized = normalizeCore(reinterpret_cast<const char *>(text), rawLen);
        break;
    }
    }
    return out;
}

void parseVorbisComment(DataSourceBase *source, off64_t offset, uint64_t size, Collector &collector)
{
    if (source == nullptr || offset < 0 || collector.hasText()) {
        return;
    }
    const SourceCommentView view(source, static_cast<uint64_t>(offset), size);
    parseVorbisComment(view, collector);
}

void parseVorbisComment(const VorbisCommentView &view, Collector &collector)
{
    if (collector.hasText()) {
        return;
    }
    Normalized malformed;
    malformed.reason = Reason::Malformed;
    if (!scanVorbisPass(view, "LYRICS", collector)) {
        collector.considerNormalized(malformed, 0);
        return;
    }
    if (!collector.hasText()) {
        if (!scanVorbisPass(view, "UNSYNCEDLYRICS", collector)) {
            collector.considerNormalized(malformed, 0);
            return;
        }
    }
}

void collectUslt(const ID3 &id3, Collector &collector)
{
    for (int pass = 0; pass < 2 && !collector.hasText(); ++pass) {
        const bool wantEmptyDescriptor = (pass == 0);
        ID3::Iterator it(id3, "USLT");
        while (!it.done() && !collector.hasText()) {
            size_t len         = 0;
            const uint8_t *raw = it.getData(&len);
            if (raw != nullptr) {
                const Candidate candidate  = decodeUslt(raw, len);
                // 结构畸形（描述符都无法定位）归入非空描述档，仍参与拒绝记录。
                const bool descriptorEmpty = candidate.normalized.reason == Reason::Malformed
                    ? false
                    : candidate.emptyDescriptor;
                if (descriptorEmpty == wantEmptyDescriptor) {
                    collector.consider(candidate);
                }
            }
            it.next();
        }
    }
}

void collectUsltFromId3Chunk(DataSourceBase *source, off64_t offset, uint64_t chunkSize,
                             Collector &collector)
{
    if (source == nullptr || offset < 0 || collector.hasText()) {
        return;
    }
    off64_t fileSize = 0;
    if (source->getSize(&fileSize) != sdk_utils::OK || fileSize <= offset) {
        return;
    }
    const uint64_t available = static_cast<uint64_t>(fileSize) - static_cast<uint64_t>(offset);
    const uint64_t limit     = std::min<uint64_t>(chunkSize, available);
    if (limit < 10) {
        return;
    }
    uint8_t header[10];
    if (source->readAt(offset, header, sizeof(header)) != static_cast<ssize_t>(sizeof(header))) {
        return;
    }
    if (std::memcmp(header, "ID3", 3) != 0) {
        return;
    }
    // ID3v2 头 size 是 4 字节 syncsafe 整数（最高位必须为 0）。
    for (int i = 6; i < 10; ++i) {
        if ((header[i] & 0x80) != 0) {
            return;
        }
    }
    const uint64_t tagBody = (static_cast<uint64_t>(header[6]) << 21)
        | (static_cast<uint64_t>(header[7]) << 14) | (static_cast<uint64_t>(header[8]) << 7)
        | static_cast<uint64_t>(header[9]);
    if (tagBody > kMaxId3TagBodyBytes) {
        return;
    }
    const uint64_t tagBytes = 10 + tagBody;
    if (tagBytes > limit) {
        return; // 声明长度超出 chunk 或文件剩余：读不足，按无标签静默
    }
    std::vector<uint8_t> data(static_cast<size_t>(tagBytes));
    if (source->readAt(offset, data.data(), data.size()) != static_cast<ssize_t>(data.size())) {
        return;
    }
    ID3 id3(data.data(), data.size(), true);
    if (!id3.isValid()) {
        return;
    }
    collectUslt(id3, collector);
}

void considerUtf8Value(Collector &collector, const char *value, size_t valueLen)
{
    if (collector.hasText()) {
        return;
    }
    if (valueLen > kMaxRawBytes) {
        Candidate candidate;
        candidate.normalized.reason = Reason::Oversize;
        candidate.rawBytes          = valueLen;
        collector.consider(candidate);
        return;
    }
    Candidate candidate;
    candidate.normalized = normalizeUtf8(value == nullptr ? "" : value, valueLen);
    candidate.rawBytes   = valueLen;
    collector.consider(candidate);
}

} // namespace lyrics_tag
