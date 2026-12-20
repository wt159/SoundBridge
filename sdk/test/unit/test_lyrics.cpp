// 内嵌歌词 P1 共享件单测（规格 §8.12 / §9.7.2 `UI-LYR10`，执行票 #659）。
//
// 覆盖：统一归一（BOM / 尾 NUL / 内部 NUL / 非法 UTF-8 / 空白判定 / 不改写）、
// USLT 解码（encoding 0x00–0x03 / BOM / 代理项 / 终止符 / 畸形）、三上限边界
// （原始 256 KiB / 归一化 64 KiB / 行数 2048，等于保留、超过拒绝）、Collector 拒绝
// 汇总、VorbisComment 流式有界读取（LYRICS 优先 / UNSYNCEDLYRICS 回退 / 键大小写 /
// 坏长度只判 malformed / 超限值不读入），以及 MP3 的 USLT 选帧优先级。

#include "../fixtures/RealMediaFixture.hpp"
#include "../fixtures/TempMediaDir.hpp"
#include "../mocks/PlayerMocks.hpp"
#include <FileSource.h>
#include <LyricsTag.hpp>
#include <doctest/doctest.h>
#include <mp3/MP3Extractor.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

const char kReplacement[] = "\xEF\xBF\xBD"; // U+FFFD

std::vector<char> readRange(const std::string &path, off64_t offset, size_t length)
{
    FileSource source(path.c_str());
    if (source.initCheck() != sdk_utils::OK) {
        return std::vector<char>();
    }
    off64_t size = 0;
    if (source.getSize(&size) != sdk_utils::OK || offset < 0 || offset >= size) {
        return std::vector<char>();
    }
    const size_t available = static_cast<size_t>(size - offset);
    const size_t count     = std::min(length, available);
    std::vector<char> out(count);
    if (count > 0 && source.readAt(offset, &out[0], count) != static_cast<ssize_t>(count)) {
        return std::vector<char>();
    }
    return out;
}

std::vector<char> readWhole(const std::string &path)
{
    FileSource source(path.c_str());
    if (source.initCheck() != sdk_utils::OK) {
        return std::vector<char>();
    }
    off64_t size = 0;
    if (source.getSize(&size) != sdk_utils::OK || size <= 0) {
        return std::vector<char>();
    }
    return readRange(path, 0, static_cast<size_t>(size));
}

std::string mediaPath(const std::string &name)
{
    return RealMediaFixture().mediaPath(name);
}

void appendU16Le(std::vector<char> &out, uint16_t value)
{
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void appendU32Le(std::vector<char> &out, uint32_t value)
{
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

void appendU32Be(std::vector<char> &out, uint32_t value)
{
    for (int i = 3; i >= 0; --i) {
        out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

void appendU64Le(std::vector<char> &out, uint64_t value)
{
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

void appendBytes(std::vector<char> &out, const void *data, size_t size)
{
    const char *bytes = static_cast<const char *>(data);
    out.insert(out.end(), bytes, bytes + size);
}

void appendString(std::vector<char> &out, const std::string &text)
{
    out.insert(out.end(), text.begin(), text.end());
}

uint32_t readU32Le(const std::vector<char> &data, size_t offset)
{
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value |= static_cast<uint32_t>(static_cast<uint8_t>(data[offset + i])) << (8 * i);
    }
    return value;
}

uint32_t readU32Be(const std::vector<char> &data, size_t offset)
{
    uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value = (value << 8) | static_cast<uint8_t>(data[offset + i]);
    }
    return value;
}

uint64_t readU64Le(const std::vector<char> &data, size_t offset)
{
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value |= static_cast<uint64_t>(static_cast<uint8_t>(data[offset + i])) << (8 * i);
    }
    return value;
}

void writeU32Le(std::vector<char> &data, size_t offset, uint32_t value)
{
    for (int i = 0; i < 4; ++i) {
        data[offset + i] = static_cast<char>((value >> (8 * i)) & 0xFF);
    }
}

void writeU64Le(std::vector<char> &data, size_t offset, uint64_t value)
{
    for (int i = 0; i < 8; ++i) {
        data[offset + i] = static_cast<char>((value >> (8 * i)) & 0xFF);
    }
}

// UTF-8 合法性检查（拒绝过长编码 / 代理项 / 截断 / 越界码点）。
bool isValidUtf8(const std::string &text)
{
    size_t i = 0;
    while (i < text.size()) {
        const uint8_t b = static_cast<uint8_t>(text[i]);
        if (b < 0x80) {
            ++i;
        } else if (b >= 0xC2 && b <= 0xDF) {
            if (i + 1 >= text.size()
                || (static_cast<uint8_t>(text[i + 1]) & 0xC0) != 0x80) {
                return false;
            }
            i += 2;
        } else if (b >= 0xE0 && b <= 0xEF) {
            if (i + 2 >= text.size()) {
                return false;
            }
            const uint8_t b1 = static_cast<uint8_t>(text[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(text[i + 2]);
            if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80) {
                return false;
            }
            if ((b == 0xE0 && b1 < 0xA0) || (b == 0xED && b1 > 0x9F)) {
                return false;
            }
            i += 3;
        } else if (b >= 0xF0 && b <= 0xF4) {
            if (i + 3 >= text.size()) {
                return false;
            }
            const uint8_t b1 = static_cast<uint8_t>(text[i + 1]);
            const uint8_t b2 = static_cast<uint8_t>(text[i + 2]);
            const uint8_t b3 = static_cast<uint8_t>(text[i + 3]);
            if ((b1 & 0xC0) != 0x80 || (b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80) {
                return false;
            }
            if ((b == 0xF0 && b1 < 0x90) || (b == 0xF4 && b1 > 0x8F)) {
                return false;
            }
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

std::vector<char> bytesOf(const std::string &text)
{
    return std::vector<char>(text.begin(), text.end());
}

// ---------------------------------------------------------------------------
// 构造器：USLT payload / ID3v2.3 / MP3 夹具
// ---------------------------------------------------------------------------

std::vector<char> makeUslt(uint8_t encoding, const std::string &language,
                           const std::vector<char> &descriptorBytes,
                           const std::vector<char> &textBytes)
{
    std::vector<char> payload;
    payload.push_back(static_cast<char>(encoding));
    for (size_t i = 0; i < 3; ++i) {
        payload.push_back(i < language.size() ? language[i] : ' ');
    }
    payload.insert(payload.end(), descriptorBytes.begin(), descriptorBytes.end());
    payload.push_back('\0');
    if (encoding == 0x01 || encoding == 0x02) {
        payload.push_back('\0');
    }
    payload.insert(payload.end(), textBytes.begin(), textBytes.end());
    return payload;
}

std::vector<char> makeUsltUtf8(const std::string &descriptor, const std::string &text)
{
    return makeUslt(0x03, "eng", bytesOf(descriptor), bytesOf(text));
}

std::vector<char> utf16LeAscii(const std::string &ascii)
{
    std::vector<char> out;
    for (size_t i = 0; i < ascii.size(); ++i) {
        out.push_back(ascii[i]);
        out.push_back('\0');
    }
    return out;
}

std::vector<char> buildId3v23Tag(
    const std::vector<std::pair<std::string, std::vector<char> > > &frames)
{
    std::vector<char> body;
    for (size_t i = 0; i < frames.size(); ++i) {
        appendString(body, frames[i].first);
        appendU32Be(body, static_cast<uint32_t>(frames[i].second.size()));
        body.push_back('\0');
        body.push_back('\0');
        body.insert(body.end(), frames[i].second.begin(), frames[i].second.end());
    }
    const uint32_t size = static_cast<uint32_t>(body.size());
    std::vector<char> out;
    appendString(out, "ID3");
    out.push_back('\x03');
    out.push_back('\x00');
    out.push_back('\x00');
    out.push_back(static_cast<char>((size >> 21) & 0x7F));
    out.push_back(static_cast<char>((size >> 14) & 0x7F));
    out.push_back(static_cast<char>((size >> 7) & 0x7F));
    out.push_back(static_cast<char>(size & 0x7F));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

// 真实 MP3 标签之后的 96 KiB 音频帧：足够让 MP3Extractor init 成功（O(1) 摘要）。
std::vector<char> realMp3AudioTail()
{
    const std::string path = mediaPath("小镇姑娘-陶喆.128.mp3");
    const std::vector<char> header = readRange(path, 0, 10);
    if (header.size() < 10 || std::memcmp(header.data(), "ID3", 3) != 0) {
        return std::vector<char>();
    }
    const uint32_t tagSize
        = ((static_cast<uint32_t>(header[6]) & 0x7F) << 21)
        | ((static_cast<uint32_t>(header[7]) & 0x7F) << 14)
        | ((static_cast<uint32_t>(header[8]) & 0x7F) << 7)
        | (static_cast<uint32_t>(header[9]) & 0x7F);
    return readRange(path, static_cast<off64_t>(10 + tagSize), 96 * 1024);
}

std::vector<char> buildMp3(
    const std::vector<std::pair<std::string, std::vector<char> > > &frames)
{
    std::vector<char> out = buildId3v23Tag(frames);
    const std::vector<char> audio = realMp3AudioTail();
    out.insert(out.end(), audio.begin(), audio.end());
    return out;
}

// ---------------------------------------------------------------------------
// 构造器：VorbisComment / FLAC 夹具
// ---------------------------------------------------------------------------

std::vector<char> buildVorbisPayload(const std::string &vendor,
                                     const std::vector<std::string> &entries)
{
    std::vector<char> payload;
    appendU32Le(payload, static_cast<uint32_t>(vendor.size()));
    appendString(payload, vendor);
    appendU32Le(payload, static_cast<uint32_t>(entries.size()));
    for (size_t i = 0; i < entries.size(); ++i) {
        appendU32Le(payload, static_cast<uint32_t>(entries[i].size()));
        payload.insert(payload.end(), entries[i].begin(), entries[i].end());
    }
    return payload;
}

std::vector<char> buildFlacWithComment(const std::vector<char> &commentPayload)
{
    const std::string path = mediaPath("小镇姑娘-陶喆.flac");
    // STREAMINFO 块（头 + 34 字节 payload，原 isLast=0）。
    const std::vector<char> streamInfo = readRange(path, 4, 4 + 34);
    if (streamInfo.size() != 4 + 34) {
        return std::vector<char>();
    }
    // 沿原块链找到音频起点（不读 PADDING 的 8 KiB 负载）。
    off64_t offset = 4;
    for (int guard = 0; guard < 64; ++guard) {
        const std::vector<char> blockHeader = readRange(path, offset, 4);
        if (blockHeader.size() < 4) {
            return std::vector<char>();
        }
        const uint8_t first = static_cast<uint8_t>(blockHeader[0]);
        const uint32_t blockSize = (static_cast<uint32_t>(static_cast<uint8_t>(blockHeader[1])) << 16)
            | (static_cast<uint32_t>(static_cast<uint8_t>(blockHeader[2])) << 8)
            | static_cast<uint32_t>(static_cast<uint8_t>(blockHeader[3]));
        offset += 4 + static_cast<off64_t>(blockSize);
        if (first & 0x80) {
            break;
        }
    }
    if (offset <= 4) {
        return std::vector<char>();
    }
    const std::vector<char> audioTail = readRange(path, offset, 64 * 1024);
    if (audioTail.empty()) {
        return std::vector<char>();
    }

    std::vector<char> out;
    appendString(out, "fLaC");
    out.insert(out.end(), streamInfo.begin(), streamInfo.end());
    // 新 VORBIS_COMMENT 块（type=4）作为最后一个元数据块（isLast=1）。
    const uint32_t blockSize = static_cast<uint32_t>(commentPayload.size());
    out.push_back(static_cast<char>(0x80 | 0x04));
    out.push_back(static_cast<char>((blockSize >> 16) & 0xFF));
    out.push_back(static_cast<char>((blockSize >> 8) & 0xFF));
    out.push_back(static_cast<char>(blockSize & 0xFF));
    out.insert(out.end(), commentPayload.begin(), commentPayload.end());
    out.insert(out.end(), audioTail.begin(), audioTail.end());
    return out;
}

// ---------------------------------------------------------------------------
// 构造器：M4A 夹具（在 moov/udta/meta/ilst 追加 ©lyr item）
// ---------------------------------------------------------------------------

bool findBox(const std::vector<char> &data, size_t begin, size_t end, const char type[4],
             size_t &boxOffset, size_t &boxSize)
{
    size_t offset = begin;
    while (offset + 8 <= end) {
        const uint32_t size = readU32Be(data, offset);
        if (size < 8 || offset + size > end) {
            return false;
        }
        if (std::memcmp(&data[offset + 4], type, 4) == 0) {
            boxOffset = offset;
            boxSize   = size;
            return true;
        }
        offset += size;
    }
    return false;
}

std::vector<char> makeBox(const char type[4], const std::vector<char> &payload)
{
    std::vector<char> out;
    appendU32Be(out, static_cast<uint32_t>(8 + payload.size()));
    appendBytes(out, type, 4);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

std::vector<char> buildM4aWithLyrics(const std::string &lyricsRaw)
{
    const std::vector<char> source = readWhole(mediaPath("music-alac.m4a"));
    if (source.size() < 16) {
        return std::vector<char>();
    }
    size_t moovOffset = 0;
    size_t moovSize   = 0;
    if (!findBox(source, 0, source.size(), "moov", moovOffset, moovSize)) {
        return std::vector<char>();
    }
    size_t udtaOffset = 0;
    size_t udtaSize   = 0;
    if (!findBox(source, moovOffset + 8, moovOffset + moovSize, "udta", udtaOffset, udtaSize)) {
        return std::vector<char>();
    }
    size_t metaOffset = 0;
    size_t metaSize   = 0;
    if (!findBox(source, udtaOffset + 8, udtaOffset + udtaSize, "meta", metaOffset, metaSize)) {
        return std::vector<char>();
    }
    size_t ilstOffset = 0;
    size_t ilstSize   = 0;
    if (!findBox(source, metaOffset + 12, metaOffset + metaSize, "ilst", ilstOffset, ilstSize)) {
        return std::vector<char>();
    }

    // data atom: 头(size+'data') + type(1=UTF-8) + locale(0) + 文本。
    std::vector<char> dataPayload;
    appendU32Be(dataPayload, 1);
    appendU32Be(dataPayload, 0);
    appendString(dataPayload, lyricsRaw);
    const std::vector<char> dataAtom = makeBox("data", dataPayload);

    const char lyricType[4] = { static_cast<char>(0xA9), 'l', 'y', 'r' };
    const std::vector<char> lyricItem = makeBox(lyricType, dataAtom);

    std::vector<char> newIlstPayload;
    // 原 ilst 里的全部 item 原样保留，追加 ©lyr。
    newIlstPayload.insert(newIlstPayload.end(), source.begin() + ilstOffset + 8,
                          source.begin() + ilstOffset + ilstSize);
    newIlstPayload.insert(newIlstPayload.end(), lyricItem.begin(), lyricItem.end());
    const std::vector<char> newIlst = makeBox("ilst", newIlstPayload);

    std::vector<char> newMetaPayload;
    // meta 是 fullbox：4 字节 version/flags 在最前。
    newMetaPayload.insert(newMetaPayload.end(), source.begin() + metaOffset + 8,
                          source.begin() + ilstOffset);
    newMetaPayload.insert(newMetaPayload.end(), newIlst.begin(), newIlst.end());
    newMetaPayload.insert(newMetaPayload.end(), source.begin() + ilstOffset + ilstSize,
                          source.begin() + metaOffset + metaSize);
    const std::vector<char> newMeta = makeBox("meta", newMetaPayload);

    std::vector<char> newUdtaPayload;
    newUdtaPayload.insert(newUdtaPayload.end(), source.begin() + udtaOffset + 8,
                          source.begin() + metaOffset);
    newUdtaPayload.insert(newUdtaPayload.end(), newMeta.begin(), newMeta.end());
    newUdtaPayload.insert(newUdtaPayload.end(), source.begin() + metaOffset + metaSize,
                          source.begin() + udtaOffset + udtaSize);
    const std::vector<char> newUdta = makeBox("udta", newUdtaPayload);

    std::vector<char> newMoovPayload;
    newMoovPayload.insert(newMoovPayload.end(), source.begin() + moovOffset + 8,
                          source.begin() + udtaOffset);
    newMoovPayload.insert(newMoovPayload.end(), newUdta.begin(), newUdta.end());
    newMoovPayload.insert(newMoovPayload.end(), source.begin() + udtaOffset + udtaSize,
                          source.begin() + moovOffset + moovSize);
    const std::vector<char> newMoov = makeBox("moov", newMoovPayload);

    std::vector<char> out;
    out.insert(out.end(), source.begin(), source.begin() + moovOffset);
    out.insert(out.end(), newMoov.begin(), newMoov.end());
    out.insert(out.end(), source.begin() + moovOffset + moovSize, source.end());
    return out;
}

// ---------------------------------------------------------------------------
// 构造器：APEv2 夹具（追加 footer 形态，flags=0）
// ---------------------------------------------------------------------------

std::vector<char> buildApeTag(
    const std::vector<std::pair<std::string, std::vector<char> > > &items)
{
    std::vector<char> body;
    for (size_t i = 0; i < items.size(); ++i) {
        appendU32Le(body, static_cast<uint32_t>(items[i].second.size()));
        appendU32Le(body, 0); // item flags：文本
        appendString(body, items[i].first);
        body.push_back('\0');
        body.insert(body.end(), items[i].second.begin(), items[i].second.end());
    }
    const uint32_t tagBytes = static_cast<uint32_t>(body.size() + 32);
    std::vector<char> out = body;
    appendString(out, "APETAGEX");
    appendU32Le(out, 2000); // APE_TAG_VERSION
    appendU32Le(out, tagBytes);
    appendU32Le(out, static_cast<uint32_t>(items.size()));
    appendU32Le(out, 0); // flags：footer 形态，无 header
    for (int i = 0; i < 8; ++i) {
        out.push_back('\0');
    }
    return out;
}

std::vector<char> buildApeWithTag(
    const std::vector<std::pair<std::string, std::vector<char> > > &items)
{
    std::vector<char> out = readWhole(mediaPath("music-ape.ape"));
    const std::vector<char> tag = buildApeTag(items);
    out.insert(out.end(), tag.begin(), tag.end());
    return out;
}

// ---------------------------------------------------------------------------
// 构造器：ASF/WMA 夹具（Header Object 末尾追加 Metadata Object）
// ---------------------------------------------------------------------------

std::vector<char> buildAsfMetadataObject(
    const std::vector<std::pair<std::string, std::vector<char> > > &entriesUtf16Le)
{
    // ff_asf_metadata_header：ea cb f8 c5 af 5b 77 48 84 67 aa 8c 44 fa 4c ca
    static const uint8_t kMetadataGuid[16] = { 0xea, 0xcb, 0xf8, 0xc5, 0xaf, 0x5b, 0x77, 0x48,
                                               0x84, 0x67, 0xaa, 0x8c, 0x44, 0xfa, 0x4c, 0xca };
    std::vector<char> payload;
    appendU16Le(payload, static_cast<uint16_t>(entriesUtf16Le.size()));
    for (size_t i = 0; i < entriesUtf16Le.size(); ++i) {
        const std::vector<char> name16 = utf16LeAscii(entriesUtf16Le[i].first);
        const std::vector<char> &value16 = entriesUtf16Le[i].second;
        appendU16Le(payload, 0); // language list index
        appendU16Le(payload, 0); // stream number (0 = container)
        appendU16Le(payload, static_cast<uint16_t>(name16.size()));
        appendU16Le(payload, 0); // ASF_UNICODE
        appendU32Le(payload, static_cast<uint32_t>(value16.size()));
        payload.insert(payload.end(), name16.begin(), name16.end());
        payload.insert(payload.end(), value16.begin(), value16.end());
    }
    std::vector<char> object;
    appendBytes(object, kMetadataGuid, sizeof(kMetadataGuid));
    appendU64Le(object, 24 + static_cast<uint64_t>(payload.size()));
    object.insert(object.end(), payload.begin(), payload.end());
    return object;
}

std::vector<char> injectAsfMetadata(
    const std::vector<char> &source,
    const std::vector<std::pair<std::string, std::vector<char> > > &entriesUtf16Le)
{
    if (source.size() < 30 || std::memcmp(source.data(), "\x30\x26\xb2\x75", 4) != 0) {
        return std::vector<char>();
    }
    const uint64_t headerSize = readU64Le(source, 16);
    if (headerSize < 30 || headerSize > source.size()) {
        return std::vector<char>();
    }
    const uint32_t objectCount = readU32Le(source, 24);
    const std::vector<char> metadata = buildAsfMetadataObject(entriesUtf16Le);
    const size_t newFileSize = source.size() + metadata.size();

    std::vector<char> out;
    out.reserve(newFileSize);
    out.insert(out.end(), source.begin(), source.begin() + static_cast<size_t>(headerSize));
    out.insert(out.end(), metadata.begin(), metadata.end());
    out.insert(out.end(), source.begin() + static_cast<size_t>(headerSize), source.end());

    writeU64Le(out, 16, headerSize + metadata.size());
    writeU32Le(out, 24, objectCount + 1);

    // File Properties 对象：GUID A1 DC AB 8C 47 A9 CF 11 8E E4 00 C0 0C 20 53 65；
    // 负载偏移 +16 是 File Size（u64le），随插入对象同步。
    static const uint8_t kFilePropsGuid[16] = { 0xA1, 0xDC, 0xAB, 0x8C, 0x47, 0xA9, 0xCF, 0x11,
                                                0x8E, 0xE4, 0x00, 0xC0, 0x0C, 0x20, 0x53, 0x65 };
    size_t offset = 30;
    while (offset + 24 <= headerSize) {
        const uint64_t objectSize = readU64Le(source, offset + 16);
        if (objectSize < 24) {
            break;
        }
        if (std::memcmp(&source[offset], kFilePropsGuid, 16) == 0) {
            writeU64Le(out, offset + 24 + 16, newFileSize);
            break;
        }
        offset += static_cast<size_t>(objectSize);
    }
    return out;
}

std::vector<char> utf16LeU4F60(size_t count)
{
    // U+4F60（你）UTF-16LE = 60 4F；UTF-8 每字 3 字节。
    std::vector<char> out;
    out.reserve(count * 2);
    for (size_t i = 0; i < count; ++i) {
        out.push_back('\x60');
        out.push_back('\x4F');
    }
    return out;
}

} // namespace

// ===========================================================================
// UI-LYR10：统一归一（#657）
// ===========================================================================

TEST_SUITE("LyricsTag")
{
    TEST_CASE("normalizeUtf8 strips leading BOM and trailing NULs, keeps text verbatim")
    {
        using lyrics_tag::Normalized;
        using lyrics_tag::Reason;

        const std::string bom = "\xEF\xBB\xBF";
        {
            const Normalized n = lyrics_tag::normalizeUtf8(bom + "hello");
            CHECK(n.ok());
            CHECK(n.text == "hello");
        }
        {
            // 尾部 NUL（任意个）剥掉；不改写内部空白与换行。
            std::string raw = "  line1\r\n\tline2  ";
            raw += std::string(4, '\0');
            const Normalized n = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.ok());
            CHECK(n.text == "  line1\r\n\tline2  ");
        }
        {
            // 仅 BOM + 尾部 NUL ⇒ 归一后为空串，不算拒绝。
            std::string raw = bom;
            raw += std::string(3, '\0');
            const Normalized n = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.ok());
            CHECK(n.text.empty());
        }
        {
            // 中间 BOM 不剥（只剥前导）。
            const Normalized n = lyrics_tag::normalizeUtf8(std::string("a") + bom);
            CHECK(n.ok());
            CHECK(n.text == std::string("a") + bom);
        }
        {
            // 内部 NUL ⇒ encoding 拒绝。
            const Normalized n = lyrics_tag::normalizeUtf8(std::string("ab\0cd", 5));
            CHECK_FALSE(n.ok());
            CHECK(n.reason == Reason::Encoding);
            CHECK(n.text.empty());
        }
        {
            // 前导 NUL 不是尾部 NUL，仍判 encoding。
            const Normalized n = lyrics_tag::normalizeUtf8(std::string("\0abc", 4));
            CHECK(n.reason == Reason::Encoding);
        }
    }

    TEST_CASE("normalizeUtf8 whitespace-only means empty, but non-ASCII space is text")
    {
        using lyrics_tag::Normalized;
        using lyrics_tag::Reason;

        {
            const Normalized n = lyrics_tag::normalizeUtf8(" \t\r\n\v\f");
            CHECK(n.ok());
            CHECK(n.text.empty());
        }
        {
            // U+3000（全角空格）不是 ASCII 空白 ⇒ 保留为文本。
            const Normalized n = lyrics_tag::normalizeUtf8("\xE3\x80\x80");
            CHECK(n.ok());
            CHECK(n.text == "\xE3\x80\x80");
        }
        {
            // 只要混有一个非空白字符就保留整段（不 trim）。
            const Normalized n = lyrics_tag::normalizeUtf8(" \n a \n ");
            CHECK(n.ok());
            CHECK(n.text == " \n a \n ");
        }
    }

    TEST_CASE("normalizeUtf8 replaces invalid UTF-8 with U+FFFD and output is valid")
    {
        using lyrics_tag::Reason;
        const std::string fffd = kReplacement;

        {
            const lyrics_tag::Normalized n = lyrics_tag::normalizeUtf8(std::string("\xFF", 1));
            CHECK(n.ok());
            CHECK(n.text == fffd);
        }
        {
            // 截断的 2 字节前导 ⇒ 一个 U+FFFD。
            const lyrics_tag::Normalized n = lyrics_tag::normalizeUtf8(std::string("\xC3", 1));
            CHECK(n.text == fffd);
        }
        {
            // 截断的 3 字节前导：最大子部 \xE4\xBD 替换为一个 U+FFFD。
            const lyrics_tag::Normalized n
                = lyrics_tag::normalizeUtf8(std::string("\xE4\xBD", 2));
            CHECK(n.text == fffd);
        }
        {
            // 过长编码（0xC0 0xAF）逐字节替换。
            const lyrics_tag::Normalized n
                = lyrics_tag::normalizeUtf8(std::string("\xC0\xAF", 2));
            CHECK(n.text == fffd + fffd);
        }
        {
            // UTF-8 编码的代理项（ED A0 80）不合法。
            const lyrics_tag::Normalized n
                = lyrics_tag::normalizeUtf8(std::string("\xED\xA0\x80", 3));
            CHECK(n.ok());
            CHECK(isValidUtf8(n.text));
            CHECK(n.text.find(fffd) != std::string::npos);
        }
        {
            // 合法多字节（你 = E4 BD A0）原样保留；尾随非法字节替换。
            const lyrics_tag::Normalized n
                = lyrics_tag::normalizeUtf8(std::string("\xE4\xBD\xA0\xFF" "ok", 6));
            CHECK(n.ok());
            CHECK(isValidUtf8(n.text));
            CHECK(n.text == std::string("\xE4\xBD\xA0") + fffd + "ok");
        }
        {
            // 非法序列不影响拒绝判定（仍算成功候选）。
            const lyrics_tag::Normalized n = lyrics_tag::normalizeUtf8("ok\xFF");
            CHECK(n.reason == Reason::None);
        }
    }

    TEST_CASE("three caps: raw 256 KiB, normalized 64 KiB, 2048 lines (equal kept, over rejected)")
    {
        using lyrics_tag::Normalized;
        using lyrics_tag::Reason;
        const size_t kRaw = lyrics_tag::kMaxRawBytes;
        const size_t kNorm = lyrics_tag::kMaxNormalizedBytes;
        const size_t kLines = lyrics_tag::kMaxLines;
        CHECK(kRaw == 256 * 1024);
        CHECK(kNorm == 64 * 1024);
        CHECK(kLines == 2048);

        {
            // 原始 = 256 KiB（尾部 NUL 填充到上限，剥完后归一化 = 64 KiB 整）：保留。
            std::string raw(kNorm, 'a');
            raw.append(kRaw - kNorm, '\0');
            REQUIRE(raw.size() == kRaw);
            const Normalized n = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.ok());
            CHECK(n.text.size() == kNorm);
        }
        {
            // 原始 = 256 KiB + 1 字节：oversize（不截断）。
            const std::string raw(kRaw + 1, 'a');
            const Normalized n = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.reason == Reason::Oversize);
            CHECK(n.text.empty());
        }
        {
            // 归一化 = 64 KiB 整（原始未超）：保留。
            const Normalized n = lyrics_tag::normalizeUtf8(std::string(kNorm, 'a'));
            CHECK(n.ok());
            CHECK(n.text.size() == kNorm);
        }
        {
            // 归一化 = 64 KiB + 1：oversize。
            const Normalized n = lyrics_tag::normalizeUtf8(std::string(kNorm + 1, 'a'));
            CHECK(n.reason == Reason::Oversize);
        }
        {
            // Latin-1 风格膨胀：原始 40 KiB 的 2 字节 UTF-8 解码后不膨胀；
            // 这里直接用多字节校验归一化上限按字节数：合法 3 字节字符 × 21846 = 65538 > 65536。
            std::string raw;
            for (size_t i = 0; i < 21846; ++i) {
                raw += "\xE4\xBD\xA0"; // 你，3 字节
            }
            CHECK(raw.size() < kRaw);
            const Normalized n = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.reason == Reason::Oversize);
        }
        {
            // 2048 行（2047 个 LF）：保留。
            const std::string raw = std::string("a") + std::string(kLines - 1, '\n');
            const Normalized n = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.ok());
            CHECK(n.text == raw);
        }
        {
            // 2049 行（2048 个 LF）：oversize。
            const std::string raw = std::string("a") + std::string(kLines, '\n');
            const Normalized n = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.reason == Reason::Oversize);
        }
        {
            // CRLF 只算一个行分隔；2047 个 CRLF ⇒ 2048 行保留。
            std::string raw = "a";
            for (size_t i = 0; i < kLines - 1; ++i) {
                raw += "\r\n";
            }
            const Normalized n = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.ok());
            CHECK(n.text == raw);
        }
        {
            // 2047 个 CRLF + 一个 CR ⇒ 2049 行 oversize。
            std::string raw = "a";
            for (size_t i = 0; i < kLines - 1; ++i) {
                raw += "\r\n";
            }
            raw += "\r";
            const Normalized n = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.reason == Reason::Oversize);
        }
        {
            // 单独 CR 与 LF 等价计数：2047 个 CR ⇒ 2048 行保留，2048 个 CR ⇒ oversize。
            const Normalized ok = lyrics_tag::normalizeUtf8(std::string("a") + std::string(kLines - 1, '\r'));
            CHECK(ok.ok());
            const Normalized over = lyrics_tag::normalizeUtf8(std::string("a") + std::string(kLines, '\r'));
            CHECK(over.reason == Reason::Oversize);
        }
    }

    // -----------------------------------------------------------------------
    // USLT 解码（#657）
    // -----------------------------------------------------------------------

    TEST_CASE("decodeUslt handles encodings 0x00-0x03 and reports rawBytes")
    {
        using lyrics_tag::Candidate;
        using lyrics_tag::Reason;

        {
            // 0x03 UTF-8：描述符为空，rawBytes = 文本段字节数。
            const std::vector<char> payload = makeUsltUtf8("", "第一行\n第二行");
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.emptyDescriptor);
            CHECK(c.normalized.text == "第一行\n第二行");
            CHECK(c.rawBytes == std::string("第一行\n第二行").size());
        }
        {
            // 0x00 ISO-8859-1 字节直映：0xE9 ⇒ é（C3 A9），0x41 ⇒ A。
            const std::vector<char> text = { static_cast<char>(0xE9), 'A' };
            const std::vector<char> payload = makeUslt(0x00, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == "\xC3\xA9" "A");
            CHECK(c.rawBytes == 2);
        }
        {
            // 0x00：0x00 字节直映为 NUL ⇒ 内部 NUL 判 encoding。
            const std::vector<char> text = { 'A', '\0', 'B' };
            const std::vector<char> payload = makeUslt(0x00, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Encoding);
            CHECK(c.rawBytes == 3);
        }
        {
            // 0x01 UTF-16 带 BOM（LE=FF FE）：BOM 被剥，文本转 UTF-8。
            std::vector<char> text = { static_cast<char>(0xFF), static_cast<char>(0xFE) };
            const std::vector<char> body = utf16LeAscii("Hi");
            text.insert(text.end(), body.begin(), body.end());
            const std::vector<char> payload = makeUslt(0x01, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == "Hi");
            CHECK(c.rawBytes == text.size());
        }
        {
            // 0x01 UTF-16 带 BOM（BE=FE FF）。
            std::vector<char> text = { static_cast<char>(0xFE), static_cast<char>(0xFF), 0x00, 'H', 0x00, 'i' };
            const std::vector<char> payload = makeUslt(0x01, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == "Hi");
        }
        {
            // 0x01 缺 BOM ⇒ malformed，rawBytes 仍为文本段字节数。
            const std::vector<char> text = { 0x00, 'H', 0x00, 'i' };
            const std::vector<char> payload = makeUslt(0x01, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Malformed);
            CHECK(c.rawBytes == text.size());
        }
        {
            // 0x02 UTF-16BE 无 BOM：你 = 4F 60，好 = 59 7D。
            const std::vector<char> text = { 0x4F, 0x60, 0x59, 0x7D };
            const std::vector<char> payload = makeUslt(0x02, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == "\xE4\xBD\xA0\xE5\xA5\xBD");
            CHECK(c.rawBytes == 4);
        }
        {
            // 0x02 落单尾字节丢弃。
            const std::vector<char> text = { 0x00, 'H', 0x00, 'i', 0x00 };
            const std::vector<char> payload = makeUslt(0x02, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == "Hi");
            CHECK(c.rawBytes == 5);
        }
        {
            // 0x01 代理对（U+1F600 = D83D DE00）⇒ F0 9F 98 80；落单高代理 ⇒ U+FFFD。
            std::vector<char> text = { static_cast<char>(0xFF), static_cast<char>(0xFE),
                                       0x3D, static_cast<char>(0xD8), 0x00, static_cast<char>(0xDE),
                                       0x3D, static_cast<char>(0xD8), 'A', 0x00 };
            const std::vector<char> payload = makeUslt(0x01, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(isValidUtf8(c.normalized.text));
            CHECK(c.normalized.text == std::string("\xF0\x9F\x98\x80") + kReplacement + "A");
        }
        {
            // 0x02 落单低代理项 ⇒ U+FFFD。
            const std::vector<char> text = { static_cast<char>(0xDC), 0x00, 0x00, 'A' };
            const std::vector<char> payload = makeUslt(0x02, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == std::string(kReplacement) + "A");
        }
        {
            // 非空描述符（UTF-16LE）与宽终止符 00 00。
            const std::vector<char> desc = utf16LeAscii("desc");
            std::vector<char> text = { static_cast<char>(0xFF), static_cast<char>(0xFE), 'Y', 0x00 };
            const std::vector<char> payload = makeUslt(0x01, "eng", desc, text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK_FALSE(c.emptyDescriptor);
            CHECK(c.normalized.text == "Y");
            CHECK(c.rawBytes == text.size());
        }
        {
            // 0x03 非空单字节描述符。
            const std::vector<char> payload = makeUsltUtf8("desc", "text");
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK_FALSE(c.emptyDescriptor);
            CHECK(c.normalized.text == "text");
            CHECK(c.rawBytes == 4);
        }
    }

    TEST_CASE("decodeUslt rejects malformed payloads")
    {
        using lyrics_tag::Candidate;
        using lyrics_tag::Reason;

        {
            // 帧长 < 4。
            const std::vector<char> tiny = { 0x03, 'e', 'n' };
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(tiny.data()), tiny.size());
            CHECK(c.normalized.reason == Reason::Malformed);
            CHECK(c.rawBytes == 0);
            const Candidate empty = lyrics_tag::decodeUslt(nullptr, 0);
            CHECK(empty.normalized.reason == Reason::Malformed);
        }
        {
            // encoding 0x04 不支持。
            std::vector<char> payload = { 0x04, 'e', 'n', 'g', '\0', 'A' };
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Malformed);
        }
        {
            // 单字节描述符无终止符。
            std::vector<char> payload = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Malformed);
        }
        {
            // 宽描述符无 00 00 终止符。
            std::vector<char> payload = { 0x01, 'e', 'n', 'g', 0x41, 0x00, 0x42, 0x00 };
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Malformed);
        }
        {
            // enc 0x01 BOM 之后无字节（rawLen < 2）⇒ malformed。
            std::vector<char> payload = { 0x01, 'e', 'n', 'g', '\0', '\0', static_cast<char>(0xFF) };
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Malformed);
            CHECK(c.rawBytes == 1);
        }
    }

    TEST_CASE("decodeUslt enforces raw / normalized / line caps")
    {
        using lyrics_tag::Candidate;
        using lyrics_tag::Reason;
        const size_t kRaw = lyrics_tag::kMaxRawBytes;
        const size_t kNorm = lyrics_tag::kMaxNormalizedBytes;

        {
            // 原始文本段 = 256 KiB 整（64 KiB 文本 + 尾部 NUL 填充）：保留。
            std::string text(kNorm, 'a');
            text.append(kRaw - kNorm, '\0');
            const std::vector<char> payload = makeUslt(0x03, "eng", std::vector<char>(), bytesOf(text));
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text.size() == kNorm);
            CHECK(c.rawBytes == kRaw);
        }
        {
            // 原始文本段 = 256 KiB + 1：oversize，不转码。
            std::string text(kRaw + 1, 'a');
            const std::vector<char> payload = makeUslt(0x03, "eng", std::vector<char>(), bytesOf(text));
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Oversize);
            CHECK(c.rawBytes == kRaw + 1);
        }
        {
            // 原始未超但归一化超 64 KiB：oversize。
            const std::string text(kNorm + 1, 'a');
            const std::vector<char> payload = makeUslt(0x03, "eng", std::vector<char>(), bytesOf(text));
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Oversize);
            CHECK(c.rawBytes == kNorm + 1);
        }
        {
            // 行数超 2048：oversize。
            const std::string text = std::string("a") + std::string(lyrics_tag::kMaxLines, '\n');
            const std::vector<char> payload = makeUslt(0x03, "eng", std::vector<char>(), bytesOf(text));
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Oversize);
        }
        {
            // Latin-1 直映后 UTF-8 膨胀超 64 KiB：原始 24 KiB（0xE9 × 24576）→ 49152 字节，
            // 仍未超；改用 3 字节编码的 UTF-16 样例验证上限按归一化字节数：
            // UTF-16LE 的 U+4F60 × 11000 ⇒ UTF-8 33000 字节，未超；改为 × 22000 需 44000 原始字节，
            // 归一化 66000 > 65536 ⇒ oversize。
            std::vector<char> text = { static_cast<char>(0xFF), static_cast<char>(0xFE) };
            for (size_t i = 0; i < 22000; ++i) {
                text.push_back('\x60');
                text.push_back('\x4F');
            }
            const std::vector<char> payload = makeUslt(0x01, "eng", std::vector<char>(), text);
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Oversize);
            CHECK(c.rawBytes == text.size());
        }
    }

    // -----------------------------------------------------------------------
    // 拒绝汇总
    // -----------------------------------------------------------------------

    TEST_CASE("Collector keeps first non-blank text and reports first rejection only")
    {
        using lyrics_tag::Candidate;
        using lyrics_tag::Collector;
        using lyrics_tag::Normalized;
        using lyrics_tag::Reason;

        CHECK(std::string(lyrics_tag::reasonName(Reason::Malformed)) == "malformed");
        CHECK(std::string(lyrics_tag::reasonName(Reason::Encoding)) == "encoding");
        CHECK(std::string(lyrics_tag::reasonName(Reason::Oversize)) == "oversize");
        CHECK(std::string(lyrics_tag::reasonName(Reason::None)) == "none");

        Collector collector;
        CHECK_FALSE(collector.hasText());
        CHECK_FALSE(collector.rejected());
        CHECK(collector.text().empty());

        // 空白候选不算拒绝、也不产生文本。
        collector.considerNormalized(lyrics_tag::normalizeUtf8(" \n\t"), 4);
        CHECK_FALSE(collector.hasText());
        CHECK_FALSE(collector.rejected());

        Candidate malformed;
        malformed.normalized.reason = Reason::Malformed;
        malformed.rawBytes          = 3;
        collector.consider(malformed);
        CHECK(collector.rejected());
        CHECK(collector.rejectReason() == Reason::Malformed);
        CHECK(collector.rejectBytes() == 3);
        CHECK(collector.text().empty());

        // 后续拒绝不覆盖首个拒绝记录。
        Candidate encoding;
        encoding.normalized.reason = Reason::Encoding;
        encoding.rawBytes          = 99;
        collector.consider(encoding);
        CHECK(collector.rejectReason() == Reason::Malformed);
        CHECK(collector.rejectBytes() == 3);

        // 空白候选不清除拒绝记录。
        collector.considerNormalized(lyrics_tag::normalizeUtf8("   "), 3);
        CHECK(collector.rejected());

        // 首个非空白成功候选胜出，并清除拒绝记录。
        collector.considerNormalized(lyrics_tag::normalizeUtf8("winner"), 6);
        CHECK(collector.hasText());
        CHECK(collector.text() == "winner");
        CHECK_FALSE(collector.rejected());
        CHECK(collector.rejectReason() == Reason::None);
        CHECK(collector.rejectBytes() == 0);

        // 已有文本后其余候选（含拒绝/空白）一律忽略。
        collector.considerNormalized(lyrics_tag::normalizeUtf8("later"), 5);
        collector.consider(malformed);
        CHECK(collector.text() == "winner");
        CHECK_FALSE(collector.rejected());

        // 被拒之后出现空白成功候选（空串）仍保持被拒状态。
        Collector blankAfterReject;
        blankAfterReject.consider(malformed);
        blankAfterReject.considerNormalized(Normalized(), 0);
        CHECK(blankAfterReject.rejected());
        CHECK(blankAfterReject.text().empty());
    }

    // -----------------------------------------------------------------------
    // VorbisComment（#656 / #657）
    // -----------------------------------------------------------------------

    TEST_CASE("parseVorbisComment prefers LYRICS, falls back to UNSYNCEDLYRICS, keys ignore case")
    {
        TempMediaDir temp("vorbis_priority");
        {
            const std::vector<char> payload = buildVorbisPayload(
                "test",
                { "encoder=Lavf", "LYRICS=first", "UNSYNCEDLYRICS=fallback" });
            const std::string path = temp.write("priority.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text() == "first");
            CHECK_FALSE(collector.rejected());
        }
        {
            // UNSYNCEDLYRICS 出现更早、LYRICS 更小写：仍 LYRICS 胜出（先全扫 LYRICS）。
            const std::vector<char> payload = buildVorbisPayload(
                "test", { "UNSYNCEDLYRICS=fallback", "encoder=x", "lYrIcS=lower" });
            const std::string path = temp.write("case.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text() == "lower");
        }
        {
            // 无 LYRICS ⇒ 回退 UNSYNCEDLYRICS。
            const std::vector<char> payload = buildVorbisPayload(
                "test", { "TITLE=x", "unsyncedlyrics=plain" });
            const std::string path = temp.write("fallback.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text() == "plain");
        }
        {
            // 偏移不是 0 时按 [offset, offset+size) 读取。
            std::vector<char> file(13, '\x7F');
            const std::vector<char> payload = buildVorbisPayload("v", { "LYRICS=offset" });
            file.insert(file.end(), payload.begin(), payload.end());
            const std::string path = temp.write("offset.bin", file);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 13, payload.size(), collector);
            CHECK(collector.text() == "offset");
        }
        {
            // 无歌词键：静默空串，不算拒绝。
            const std::vector<char> payload = buildVorbisPayload("test", { "ARTIST=a", "TITLE=b" });
            const std::string path = temp.write("nolyrics.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text().empty());
            CHECK_FALSE(collector.rejected());
        }
    }

    TEST_CASE("parseVorbisComment skips blank and rejected candidates, keeps first text")
    {
        TempMediaDir temp("vorbis_skip");
        {
            // 空白 → 内部 NUL（encoding 拒绝）→ 非空胜出；后一条不再考虑。
            std::string bad = "LYRICS=bad";
            bad.push_back('\0');
            bad += "value";
            const std::vector<char> payload = buildVorbisPayload(
                "test", { "LYRICS= \t", bad, "Lyrics=good", "LYRICS=second" });
            const std::string path = temp.write("skip.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text() == "good");
            CHECK_FALSE(collector.rejected());
        }
        {
            // 只有空白键值：空串且不算拒绝。
            const std::vector<char> payload = buildVorbisPayload("test", { "LYRICS= \r\n\t" });
            const std::string path = temp.write("blank.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text().empty());
            CHECK_FALSE(collector.rejected());
        }
        {
            // 只有被拒候选：首个拒绝原因与 bytes 保留（bytes = 值字节数，不含键与 '='）。
            std::string bad = "LYRICS=bad";
            bad.push_back('\0');
            bad += "value";
            const std::vector<char> payload = buildVorbisPayload("test", { bad });
            const std::string path = temp.write("rejected.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text().empty());
            REQUIRE(collector.rejected());
            CHECK(collector.rejectReason() == lyrics_tag::Reason::Encoding);
            CHECK(collector.rejectBytes() == std::string("bad\0value", 9).size());
        }
    }

    TEST_CASE("parseVorbisComment detects malformed structures without crashing")
    {
        TempMediaDir temp("vorbis_bad");
        {
            // 空 payload：连 vendor_len 都读不到。
            const std::string path = temp.write("empty.bin", std::vector<char>());
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, 0, collector);
            CHECK(collector.rejected());
            CHECK(collector.rejectReason() == lyrics_tag::Reason::Malformed);
            CHECK(collector.rejectBytes() == 0);
        }
        {
            // vendor_len 超过块长度。
            std::vector<char> payload;
            appendU32Le(payload, 0xFFFFFFFFu);
            appendU32Le(payload, 0);
            const std::string path = temp.write("vendor.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.rejectReason() == lyrics_tag::Reason::Malformed);
        }
        {
            // count 声明 2 条，但只装得下 1 条。
            const std::vector<char> payload = buildVorbisPayload("v", { "LYRICS=only" });
            std::vector<char> truncated = payload;
            // count 位于 vendor_len(4) + vendor(1) 之后。
            writeU32Le(truncated, 4 + 1, 2);
            const std::string path = temp.write("count.bin", truncated);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, truncated.size(), collector);
            // 第一条 LYRICS=only 已胜出后不再校验后续结构。
            CHECK(collector.text() == "only");
        }
        {
            // 非歌词键的 entry_len 越界 ⇒ malformed。
            std::vector<char> payload;
            appendU32Le(payload, 0); // vendor_len = 0
            appendU32Le(payload, 1); // count = 1
            appendU32Le(payload, 100); // entry_len 远超块长
            payload.push_back('X');
            const std::string path = temp.write("overrun.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.rejected());
            CHECK(collector.rejectReason() == lyrics_tag::Reason::Malformed);
        }
        {
            // LYRICS 结构坏掉时不回退 UNSYNCEDLYRICS：整块判 malformed。
            std::vector<char> payload = buildVorbisPayload("v", { "UNSYNCEDLYRICS=fallback" });
            writeU32Le(payload, 4 + 1, 2); // count 改为 2，第 2 条不存在
            const std::string path = temp.write("bad_first.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            lyrics_tag::Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text().empty());
            CHECK(collector.rejectReason() == lyrics_tag::Reason::Malformed);
        }
    }

    TEST_CASE("parseVorbisComment oversize values are rejected without reading them in")
    {
        using lyrics_tag::Collector;
        using lyrics_tag::Reason;
        TempMediaDir temp("vorbis_oversize");
        const size_t kRaw = lyrics_tag::kMaxRawBytes;
        const size_t kNorm = lyrics_tag::kMaxNormalizedBytes;
        {
            // 值 = 256 KiB + 1：oversize，bytes = 值长度。
            std::string entry = "LYRICS=";
            entry.append(kRaw + 1, 'a');
            const std::vector<char> payload = buildVorbisPayload("v", { entry });
            const std::string path = temp.write("oversize_raw.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text().empty());
            REQUIRE(collector.rejected());
            CHECK(collector.rejectReason() == Reason::Oversize);
            CHECK(collector.rejectBytes() == kRaw + 1);
        }
        {
            // 值 = 64 KiB + 1（原始未超 256 KiB）：归一化超限 ⇒ oversize。
            std::string entry = "LYRICS=";
            entry.append(kNorm + 1, 'a');
            const std::vector<char> payload = buildVorbisPayload("v", { entry });
            const std::string path = temp.write("oversize_norm.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.rejected());
            CHECK(collector.rejectReason() == Reason::Oversize);
            CHECK(collector.rejectBytes() == kNorm + 1);
        }
        {
            // 值恰为 256 KiB（64 KiB 文本 + 尾部 NUL 填充）：保留。
            std::string value(kNorm, 'a');
            value.append(kRaw - kNorm, '\0');
            const std::vector<char> payload = buildVorbisPayload("v", { "LYRICS=" + value });
            const std::string path = temp.write("equal_raw.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text().size() == kNorm);
            CHECK_FALSE(collector.rejected());
        }
        {
            // 非歌词键的超大值被跳过、既不读入也不记拒绝。
            std::string entry = "COMMENT=";
            entry.append(kRaw + 1024, 'z');
            const std::vector<char> payload = buildVorbisPayload("v", { entry, "ARTIST=x" });
            const std::string path = temp.write("huge_other.bin", payload);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            Collector collector;
            lyrics_tag::parseVorbisComment(&source, 0, payload.size(), collector);
            CHECK(collector.text().empty());
            CHECK_FALSE(collector.rejected());
        }
    }

    // -----------------------------------------------------------------------
    // MP3 USLT 选帧（#656 / #657）
    // -----------------------------------------------------------------------

    TEST_CASE("MP3 USLT selection: empty descriptor tier first, blanks and rejects continue")
    {
        TempMediaDir temp("mp3_uslt");
        struct Fixture {
            const char *name;
            std::vector<std::pair<std::string, std::vector<char> > > frames;
            std::string expected;
        };
        std::vector<Fixture> fixtures;

        {
            Fixture f;
            f.name = "select.mp3";
            // 帧序：非空描述（含合法文本）在最前；空描述档里先空白再首条非空白。
            f.frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("desc", "non-empty loses")));
            f.frames.push_back(std::make_pair(std::string("TIT2"), std::vector<char>{ 0x03, 'T' }));
            f.frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", " \n\t")));
            f.frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", "EMPTY-DESC WINS")));
            f.frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", "later loses")));
            f.expected = "EMPTY-DESC WINS";
            fixtures.push_back(f);
        }
        {
            Fixture f;
            f.name = "nonempty_only.mp3";
            // 只有非空描述档：首条畸形被拒后继续，下一条合法非空描述胜出。
            const std::vector<char> malformed = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            f.frames.push_back(std::make_pair(std::string("USLT"), malformed));
            f.frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("desc", "FALLBACK WINS")));
            f.expected = "FALLBACK WINS";
            fixtures.push_back(f);
        }
        {
            Fixture f;
            f.name = "reject_only.mp3";
            const std::vector<char> malformed = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            f.frames.push_back(std::make_pair(std::string("USLT"), malformed));
            f.expected = "";
            fixtures.push_back(f);
        }
        {
            Fixture f;
            f.name = "blank_only.mp3";
            f.frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", " \t\r\n")));
            f.expected = "";
            fixtures.push_back(f);
        }
        {
            Fixture f;
            f.name = "no_uslt.mp3";
            f.frames.push_back(std::make_pair(std::string("TIT2"), std::vector<char>{ 0x03, 'T', 'i', 't', 'l', 'e' }));
            f.expected = "";
            fixtures.push_back(f);
        }
        {
            Fixture f;
            f.name = "utf16le.mp3";
            std::vector<char> text = { static_cast<char>(0xFF), static_cast<char>(0xFE) };
            const std::vector<char> body = utf16LeAscii("Hi USLT");
            text.insert(text.end(), body.begin(), body.end());
            f.frames.push_back(std::make_pair(std::string("USLT"), makeUslt(0x01, "eng", std::vector<char>(), text)));
            f.expected = "Hi USLT";
            fixtures.push_back(f);
        }

        for (size_t i = 0; i < fixtures.size(); ++i) {
            const Fixture &f = fixtures[i];
            const std::vector<char> bytes = buildMp3(f.frames);
            REQUIRE(bytes.size() > 10);
            const std::string path = temp.write(f.name, bytes);
            REQUIRE(!path.empty());
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            MP3Extractor extractor(&source);
            INFO("fixture " << f.name);
            CHECK(extractor.initCheck() == sdk_utils::OK);
            CHECK(extractor.getLyrics() == f.expected);
        }
    }
}

// ===========================================================================
// UI-LYR11：五格式 P1 读出经 soundbridge::Player 快照可读（执行票 #659）
// ===========================================================================

namespace {

struct ExpectedTrack {
    std::string name;
    std::string lyrics;
};

bool waitForScannedTracks(soundbridge::Player &player, MockPlayerCallbacks &callback,
                          int expected, int timeoutMs = 15000)
{
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    while (player.trackCount() < expected
           || callback.playlistSnapshot().size() < static_cast<size_t>(expected)) {
        const std::chrono::milliseconds elapsed
            = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start);
        if (elapsed.count() > timeoutMs) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

int trackIndexOf(const MockPlayerCallbacks &callback, const std::string &fileName)
{
    const std::map<int, std::string> snapshot = callback.playlistSnapshot();
    for (std::map<int, std::string>::const_iterator it = snapshot.begin(); it != snapshot.end();
         ++it) {
        if (it->second == fileName) {
            return it->first;
        }
    }
    for (std::map<int, std::string>::const_iterator it = snapshot.begin(); it != snapshot.end();
         ++it) {
        if (it->second.size() >= fileName.size()
            && it->second.compare(it->second.size() - fileName.size(), fileName.size(), fileName)
                == 0) {
            return it->first;
        }
    }
    return -1;
}

void checkScannedTracks(soundbridge::Player &player, MockPlayerCallbacks &callback,
                        const std::vector<ExpectedTrack> &expected)
{
    const int count = static_cast<int>(expected.size());
    CHECK_MESSAGE(player.trackCount() == count, "trackCount=" << player.trackCount());
    CHECK_MESSAGE(callback.error_count.load() == 0, "error_count=" << callback.error_count.load());
    for (size_t i = 0; i < expected.size(); ++i) {
        INFO("fixture " << expected[i].name);
        const int index = trackIndexOf(callback, expected[i].name);
        REQUIRE_MESSAGE(index >= 0, "missing " << expected[i].name);
        CHECK(player.trackLyrics(index) == expected[i].lyrics);
        /* 歌词解析不改变既有探测结果：同一批条目的时长仍为正。 */
        CHECK(player.trackDuration(index) > 0);
    }
    /* 越界一律空串。 */
    CHECK(player.trackLyrics(-1).empty());
    CHECK(player.trackLyrics(count).empty());
}

} // namespace

TEST_SUITE("EmbeddedLyricsPlayer")
{
    TEST_CASE("UI-LYR11 mp3 USLT lyrics are readable per track through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11_mp3");
        std::vector<ExpectedTrack> expected;

        {
            std::vector<std::pair<std::string, std::vector<char> > > frames;
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("desc", "non-empty loses")));
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", " \n\t")));
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", "MP3 第一行\r\n第二行")));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_select.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_select.mp3", "MP3 第一行\r\n第二行" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char> > > frames;
            const std::vector<char> malformed = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            frames.push_back(std::make_pair(std::string("USLT"), malformed));
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("desc", "FALLBACK")));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_fallback.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_fallback.mp3", "FALLBACK" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char> > > frames;
            const std::vector<char> malformed = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            frames.push_back(std::make_pair(std::string("USLT"), malformed));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_reject.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_reject.mp3", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char> > > frames;
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", " \t\r\n")));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_blank.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_blank.mp3", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char> > > frames;
            frames.push_back(std::make_pair(std::string("TIT2"),
                                            std::vector<char>{ 0x03, 'T', 'i', 't', 'l', 'e' }));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_no_uslt.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_no_uslt.mp3", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char> > > frames;
            std::vector<char> text = { static_cast<char>(0xFF), static_cast<char>(0xFE) };
            const std::vector<char> body = utf16LeAscii("Hi");
            text.insert(text.end(), body.begin(), body.end());
            frames.push_back(
                std::make_pair(std::string("USLT"), makeUslt(0x01, "eng", std::vector<char>(), text)));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_utf16.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_utf16.mp3", "Hi" });
        }

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);
        CHECK(player.trackLyrics(-1).empty());
        CHECK(player.trackLyrics(0).empty());

        player.addMusicDirectory(temp.dir());
        REQUIRE_MESSAGE(waitForScannedTracks(player, callback, static_cast<int>(expected.size())),
                        "scan timeout");
        checkScannedTracks(player, callback, expected);
    }

    TEST_CASE("UI-LYR11 flac VorbisComment lyrics are readable per track through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11_flac");
        std::vector<ExpectedTrack> expected;
        const std::string bom = "\xEF\xBB\xBF";

        {
            std::string bad = "Lyrics=bad";
            bad.push_back('\0');
            bad += 'x';
            const std::vector<char> payload = buildVorbisPayload(
                "Lavf", { "encoder=Lavf", "LYRICS= \t", bad,
                          "lyrics=" + bom + "FLAC 歌词\r\n第二行",
                          "UNSYNCEDLYRICS=should lose" });
            const std::vector<char> bytes = buildFlacWithComment(payload);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("flac_lyrics.flac", bytes).empty());
            expected.push_back(ExpectedTrack { "flac_lyrics.flac", "FLAC 歌词\r\n第二行" });
        }
        {
            const std::vector<char> payload
                = buildVorbisPayload("Lavf", { "UNSYNCEDLYRICS=UNSYNCED 行" });
            const std::vector<char> bytes = buildFlacWithComment(payload);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("flac_unsynced.flac", bytes).empty());
            expected.push_back(ExpectedTrack { "flac_unsynced.flac", "UNSYNCED 行" });
        }
        {
            const std::vector<char> payload = buildVorbisPayload("Lavf", { "LYRICS= \r\n\t" });
            const std::vector<char> bytes = buildFlacWithComment(payload);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("flac_blank.flac", bytes).empty());
            expected.push_back(ExpectedTrack { "flac_blank.flac", "" });
        }
        {
            const std::vector<char> payload = buildVorbisPayload("Lavf", { "encoder=only" });
            const std::vector<char> bytes = buildFlacWithComment(payload);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("flac_none.flac", bytes).empty());
            expected.push_back(ExpectedTrack { "flac_none.flac", "" });
        }
        {
            // 坏 VORBIS_COMMENT 块（vendor_len 声称 4 字节，块内只有 3 字节）：只丢歌词，不让 init 失败。
            std::vector<char> payload;
            appendU32Le(payload, 4);
            appendString(payload, "ven");
            const std::vector<char> bytes = buildFlacWithComment(payload);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("flac_malformed.flac", bytes).empty());
            expected.push_back(ExpectedTrack { "flac_malformed.flac", "" });
        }
        {
            std::string entry = "LYRICS=";
            entry.append(lyrics_tag::kMaxRawBytes + 1, 'a');
            const std::vector<char> payload = buildVorbisPayload("Lavf", { entry });
            const std::vector<char> bytes = buildFlacWithComment(payload);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("flac_oversize.flac", bytes).empty());
            expected.push_back(ExpectedTrack { "flac_oversize.flac", "" });
        }

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);
        player.addMusicDirectory(temp.dir());
        REQUIRE_MESSAGE(waitForScannedTracks(player, callback, static_cast<int>(expected.size())),
                        "scan timeout");
        checkScannedTracks(player, callback, expected);
    }

    TEST_CASE("UI-LYR11 m4a ilst lyrics are readable per track through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11_m4a");
        std::vector<ExpectedTrack> expected;
        const std::string bom = "\xEF\xBB\xBF";

        {
            const std::vector<char> bytes = buildM4aWithLyrics(bom + "M4A 歌词\n第二行");
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("m4a_lyrics.m4a", bytes).empty());
            expected.push_back(ExpectedTrack { "m4a_lyrics.m4a", "M4A 歌词\n第二行" });
        }
        {
            std::string raw = "A";
            raw.push_back(static_cast<char>(0xFF));
            raw += "B";
            const std::vector<char> bytes = buildM4aWithLyrics(raw);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("m4a_invalid.m4a", bytes).empty());
            expected.push_back(ExpectedTrack { "m4a_invalid.m4a", "A" + std::string(kReplacement) + "B" });
        }
        {
            const std::vector<char> bytes = buildM4aWithLyrics(" \n\t");
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("m4a_blank.m4a", bytes).empty());
            expected.push_back(ExpectedTrack { "m4a_blank.m4a", "" });
        }
        {
            const std::vector<char> original = readWhole(mediaPath("music-alac.m4a"));
            REQUIRE(!original.empty());
            REQUIRE(!temp.write("m4a_none.m4a", original).empty());
            expected.push_back(ExpectedTrack { "m4a_none.m4a", "" });
        }
        {
            const std::vector<char> bytes
                = buildM4aWithLyrics(std::string(lyrics_tag::kMaxNormalizedBytes + 1, 'a'));
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("m4a_oversize.m4a", bytes).empty());
            expected.push_back(ExpectedTrack { "m4a_oversize.m4a", "" });
        }

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);
        player.addMusicDirectory(temp.dir());
        REQUIRE_MESSAGE(waitForScannedTracks(player, callback, static_cast<int>(expected.size())),
                        "scan timeout");
        checkScannedTracks(player, callback, expected);
    }

    TEST_CASE("UI-LYR11 ape APEv2 lyrics are readable per track through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11_ape");
        std::vector<ExpectedTrack> expected;

        {
            const std::vector<char> bytes = buildApeWithTag(
                { std::make_pair(std::string("Artist"), bytesOf("Someone")),
                  std::make_pair(std::string("Lyrics"), bytesOf("APE 歌词\n第二行")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("ape_lyrics.ape", bytes).empty());
            expected.push_back(ExpectedTrack { "ape_lyrics.ape", "APE 歌词\n第二行" });
        }
        {
            const std::vector<char> bytes = buildApeWithTag(
                { std::make_pair(std::string("lyrics"), bytesOf("lower key wins")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("ape_lowercase.ape", bytes).empty());
            expected.push_back(ExpectedTrack { "ape_lowercase.ape", "lower key wins" });
        }
        {
            const std::vector<char> bytes = buildApeWithTag(
                { std::make_pair(std::string("Lyrics"), bytesOf(" \t ")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("ape_blank.ape", bytes).empty());
            expected.push_back(ExpectedTrack { "ape_blank.ape", "" });
        }
        {
            const std::vector<char> original = readWhole(mediaPath("music-ape.ape"));
            REQUIRE(!original.empty());
            REQUIRE(!temp.write("ape_none.ape", original).empty());
            expected.push_back(ExpectedTrack { "ape_none.ape", "" });
        }
        {
            const std::vector<char> bytes = buildApeWithTag(
                { std::make_pair(std::string("Lyrics"),
                                 std::vector<char>(lyrics_tag::kMaxNormalizedBytes + 1, 'a')) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("ape_oversize.ape", bytes).empty());
            expected.push_back(ExpectedTrack { "ape_oversize.ape", "" });
        }
        {
            // 坏 APE tag（版本号不支持）：ffmpeg 忽略标签，文件照常可探测。
            std::vector<char> bytes = readWhole(mediaPath("music-ape.ape"));
            REQUIRE(!bytes.empty());
            appendString(bytes, "APETAGEX");
            appendU32Le(bytes, 9999);
            appendU32Le(bytes, 32);
            appendU32Le(bytes, 0);
            appendU32Le(bytes, 0);
            for (int i = 0; i < 8; ++i) {
                bytes.push_back('\0');
            }
            REQUIRE(!temp.write("ape_bad_tag.ape", bytes).empty());
            expected.push_back(ExpectedTrack { "ape_bad_tag.ape", "" });
        }

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);
        player.addMusicDirectory(temp.dir());
        REQUIRE_MESSAGE(waitForScannedTracks(player, callback, static_cast<int>(expected.size())),
                        "scan timeout");
        checkScannedTracks(player, callback, expected);
    }

    TEST_CASE("UI-LYR11 asf/wma WM/Lyrics and key-family fallback are readable per track")
    {
        TempMediaDir temp("lyr11_asf");
        std::vector<ExpectedTrack> expected;
        const std::vector<char> asfSource = readWhole(mediaPath("萨克斯机.asf"));
        const std::vector<char> wmaSource = readWhole(mediaPath("十七岁-陶喆.96.wma"));
        REQUIRE(!asfSource.empty());
        REQUIRE(!wmaSource.empty());

        {
            const std::vector<char> bytes = injectAsfMetadata(
                asfSource,
                { std::make_pair(std::string("WM/Lyrics"), utf16LeAscii("WM line1\r\nline2")),
                  std::make_pair(std::string("lyrics-eng"), utf16LeAscii("family loses")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("asf_wm.asf", bytes).empty());
            expected.push_back(ExpectedTrack { "asf_wm.asf", "WM line1\r\nline2" });
        }
        {
            const std::vector<char> bytes = injectAsfMetadata(
                asfSource,
                { std::make_pair(std::string("Lyrics-eng"), utf16LeAscii("family wins")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("asf_family.asf", bytes).empty());
            expected.push_back(ExpectedTrack { "asf_family.asf", "family wins" });
        }
        {
            // WM/Lyrics 仅空白 ⇒ 继续按字典顺序取键族第一条非空白。
            const std::vector<char> bytes = injectAsfMetadata(
                asfSource,
                { std::make_pair(std::string("WM/Lyrics"), utf16LeAscii("  \t\r\n")),
                  std::make_pair(std::string("lyrics-eng"), utf16LeAscii("after blank")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("asf_blank.asf", bytes).empty());
            expected.push_back(ExpectedTrack { "asf_blank.asf", "after blank" });
        }
        {
            REQUIRE(!temp.write("asf_none.asf", asfSource).empty());
            expected.push_back(ExpectedTrack { "asf_none.asf", "" });
        }
        {
            // 22000 个 U+4F60 ⇒ UTF-16LE 44000 字节（≤ UINT16_MAX），UTF-8 66000 字节 > 64 KiB。
            const std::vector<char> bytes = injectAsfMetadata(
                asfSource,
                { std::make_pair(std::string("WM/Lyrics"), utf16LeU4F60(22000)) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("asf_oversize.asf", bytes).empty());
            expected.push_back(ExpectedTrack { "asf_oversize.asf", "" });
        }
        {
            const std::vector<char> bytes = injectAsfMetadata(
                wmaSource,
                { std::make_pair(std::string("WM/Lyrics"), utf16LeAscii("WMA lyrics")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wma_lyrics.wma", bytes).empty());
            expected.push_back(ExpectedTrack { "wma_lyrics.wma", "WMA lyrics" });
        }

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);
        player.addMusicDirectory(temp.dir());
        REQUIRE_MESSAGE(waitForScannedTracks(player, callback, static_cast<int>(expected.size())),
                        "scan timeout");
        checkScannedTracks(player, callback, expected);
    }
}
