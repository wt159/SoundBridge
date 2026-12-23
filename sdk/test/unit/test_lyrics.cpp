// 内嵌歌词 P1 共享件单测（规格 §8.12 / §9.7.2 `UI-LYR10`，执行票 #659）。
//
// 覆盖：统一归一（BOM / 尾 NUL / 内部 NUL / 非法 UTF-8 / 空白判定 / 不改写）、
// USLT 解码（encoding 0x00–0x03 / BOM / 代理项 / 终止符 / 畸形）、三上限边界
// （原始 256 KiB / 归一化 64 KiB / 行数 2048，等于保留、超过拒绝）、Collector 拒绝
// 汇总、VorbisComment 流式有界读取（LYRICS 优先 / UNSYNCEDLYRICS 回退 / 键大小写 /
// 坏长度只判 malformed / 超限值不读入），以及 MP3 的 USLT 选帧优先级。

#include "../fixtures/RealMediaFixture.hpp"
#include "../fixtures/SyntheticAiff.hpp"
#include "../fixtures/SyntheticWav.hpp"
#include "../fixtures/TempMediaDir.hpp"
#include "../mocks/PlayerMocks.hpp"
#include <FileSource.h>
#include <LyricsTag.hpp>
#include <mp3/MP3Extractor.h>
#include <wav/WAVExtractor.h>

// HttpMocks 自带 winsock2 / windows 头宏：放在全部项目头之后（同 test_http_source）。
// 该头在匿名 namespace 定义整组 mock 辅助函数，本文件只用到 MockHttpServer 一族，
// 未用到的内部函数在 -Werror=unused-function 下会告警，仅在包含处局部抑制。
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../mocks/HttpMocks.hpp"
#pragma GCC diagnostic pop

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <doctest/doctest.h>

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

void appendU16Be(std::vector<char> &out, uint16_t value)
{
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
    out.push_back(static_cast<char>(value & 0xFF));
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
            if (i + 1 >= text.size() || (static_cast<uint8_t>(text[i + 1]) & 0xC0) != 0x80) {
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

std::vector<char>
buildId3v23Tag(const std::vector<std::pair<std::string, std::vector<char>>> &frames)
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
    const std::string path         = mediaPath("小镇姑娘-陶喆.128.mp3");
    const std::vector<char> header = readRange(path, 0, 10);
    if (header.size() < 10 || std::memcmp(header.data(), "ID3", 3) != 0) {
        return std::vector<char>();
    }
    const uint32_t tagSize = ((static_cast<uint32_t>(header[6]) & 0x7F) << 21)
        | ((static_cast<uint32_t>(header[7]) & 0x7F) << 14)
        | ((static_cast<uint32_t>(header[8]) & 0x7F) << 7)
        | (static_cast<uint32_t>(header[9]) & 0x7F);
    return readRange(path, static_cast<off64_t>(10 + tagSize), 96 * 1024);
}

std::vector<char> buildMp3(const std::vector<std::pair<std::string, std::vector<char>>> &frames)
{
    std::vector<char> out         = buildId3v23Tag(frames);
    const std::vector<char> audio = realMp3AudioTail();
    out.insert(out.end(), audio.begin(), audio.end());
    return out;
}

struct Id3FrameSpec {
    std::string id;
    std::vector<char> payload;
    uint16_t flags;
    Id3FrameSpec(const std::string &frameId, const std::vector<char> &data, uint16_t frameFlags = 0)
        : id(frameId)
        , payload(data)
        , flags(frameFlags)
    {
    }
};

std::vector<char> buildMp3WithId3Frames(uint8_t version, const std::vector<Id3FrameSpec> &frames)
{
    std::vector<char> body;
    for (size_t i = 0; i < frames.size(); ++i) {
        appendString(body, frames[i].id);
        const uint32_t frameSize = static_cast<uint32_t>(frames[i].payload.size());
        if (version == 4) {
            body.push_back(static_cast<char>((frameSize >> 21) & 0x7F));
            body.push_back(static_cast<char>((frameSize >> 14) & 0x7F));
            body.push_back(static_cast<char>((frameSize >> 7) & 0x7F));
            body.push_back(static_cast<char>(frameSize & 0x7F));
        } else {
            appendU32Be(body, frameSize);
        }
        appendU16Be(body, frames[i].flags);
        body.insert(body.end(), frames[i].payload.begin(), frames[i].payload.end());
    }
    const uint32_t size = static_cast<uint32_t>(body.size());
    std::vector<char> out;
    appendString(out, "ID3");
    out.push_back(static_cast<char>(version));
    out.push_back('\x00');
    out.push_back('\x00');
    out.push_back(static_cast<char>((size >> 21) & 0x7F));
    out.push_back(static_cast<char>((size >> 14) & 0x7F));
    out.push_back(static_cast<char>((size >> 7) & 0x7F));
    out.push_back(static_cast<char>(size & 0x7F));
    out.insert(out.end(), body.begin(), body.end());
    const std::vector<char> audio = realMp3AudioTail();
    out.insert(out.end(), audio.begin(), audio.end());
    return out;
}

// 分组标识帧：分组位（v2.3 0x0020 / v2.4 0x0040）置位时，payload 首字节是 group id，
// 其后才是原有 USLT payload。group id 取 0x00，使旧实现误把它当 encoding=0 解析出正文。
std::vector<char> groupedUsltPayload(const std::string &text)
{
    std::vector<char> payload;
    payload.push_back('\0');
    const std::vector<char> uslt = makeUsltUtf8("", text);
    payload.insert(payload.end(), uslt.begin(), uslt.end());
    return payload;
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
    const std::string path             = mediaPath("小镇姑娘-陶喆.flac");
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
        const uint32_t blockSize
            = (static_cast<uint32_t>(static_cast<uint8_t>(blockHeader[1])) << 16)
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

std::vector<char> buildM4aWithLyrics(const std::string &lyricsRaw, uint32_t dataType = 1)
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

    // data atom: 头(size+'data') + type(1=UTF-8 / 2=UTF-16 等) + locale(0) + 原始字节。
    std::vector<char> dataPayload;
    appendU32Be(dataPayload, dataType);
    appendU32Be(dataPayload, 0);
    appendString(dataPayload, lyricsRaw);
    const std::vector<char> dataAtom = makeBox("data", dataPayload);

    const char lyricType[4]           = { static_cast<char>(0xA9), 'l', 'y', 'r' };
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

std::vector<char> buildApeTag(const std::vector<std::pair<std::string, std::vector<char>>> &items)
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
    std::vector<char> out   = body;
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

std::vector<char>
buildApeWithTag(const std::vector<std::pair<std::string, std::vector<char>>> &items)
{
    std::vector<char> out       = readWhole(mediaPath("music-ape.ape"));
    const std::vector<char> tag = buildApeTag(items);
    out.insert(out.end(), tag.begin(), tag.end());
    return out;
}

// ---------------------------------------------------------------------------
// 构造器：ASF/WMA 夹具（Header Object 末尾追加 Metadata Object）
// ---------------------------------------------------------------------------

std::vector<char>
buildAsfMetadataObject(const std::vector<std::pair<std::string, std::vector<char>>> &entriesUtf16Le)
{
    // ff_asf_metadata_header：ea cb f8 c5 af 5b 77 48 84 67 aa 8c 44 fa 4c ca
    static const uint8_t kMetadataGuid[16] = { 0xea, 0xcb, 0xf8, 0xc5, 0xaf, 0x5b, 0x77, 0x48,
                                               0x84, 0x67, 0xaa, 0x8c, 0x44, 0xfa, 0x4c, 0xca };
    std::vector<char> payload;
    appendU16Le(payload, static_cast<uint16_t>(entriesUtf16Le.size()));
    for (size_t i = 0; i < entriesUtf16Le.size(); ++i) {
        const std::vector<char> name16   = utf16LeAscii(entriesUtf16Le[i].first);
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

std::vector<char>
injectAsfMetadata(const std::vector<char> &source,
                  const std::vector<std::pair<std::string, std::vector<char>>> &entriesUtf16Le)
{
    if (source.size() < 30 || std::memcmp(source.data(), "\x30\x26\xb2\x75", 4) != 0) {
        return std::vector<char>();
    }
    const uint64_t headerSize = readU64Le(source, 16);
    if (headerSize < 30 || headerSize > source.size()) {
        return std::vector<char>();
    }
    const uint32_t objectCount       = readU32Le(source, 24);
    const std::vector<char> metadata = buildAsfMetadataObject(entriesUtf16Le);
    const size_t newFileSize         = source.size() + metadata.size();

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
    size_t offset                           = 30;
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
            std::string raw     = "  line1\r\n\tline2  ";
            raw                += std::string(4, '\0');
            const Normalized n  = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.ok());
            CHECK(n.text == "  line1\r\n\tline2  ");
        }
        {
            // 仅 BOM + 尾部 NUL ⇒ 归一后为空串，不算拒绝。
            std::string raw     = bom;
            raw                += std::string(3, '\0');
            const Normalized n  = lyrics_tag::normalizeUtf8(raw);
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
            const lyrics_tag::Normalized n = lyrics_tag::normalizeUtf8(std::string("\xE4\xBD", 2));
            CHECK(n.text == fffd);
        }
        {
            // 过长编码（0xC0 0xAF）逐字节替换。
            const lyrics_tag::Normalized n = lyrics_tag::normalizeUtf8(std::string("\xC0\xAF", 2));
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
                = lyrics_tag::normalizeUtf8(std::string("\xE4\xBD\xA0\xFF"
                                                        "ok",
                                                        6));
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
        const size_t kRaw   = lyrics_tag::kMaxRawBytes;
        const size_t kNorm  = lyrics_tag::kMaxNormalizedBytes;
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
            const Normalized n    = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.ok());
            CHECK(n.text == raw);
        }
        {
            // 2049 行（2048 个 LF）：oversize。
            const std::string raw = std::string("a") + std::string(kLines, '\n');
            const Normalized n    = lyrics_tag::normalizeUtf8(raw);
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
            raw                += "\r";
            const Normalized n  = lyrics_tag::normalizeUtf8(raw);
            CHECK(n.reason == Reason::Oversize);
        }
        {
            // 单独 CR 与 LF 等价计数：2047 个 CR ⇒ 2048 行保留，2048 个 CR ⇒ oversize。
            const Normalized ok
                = lyrics_tag::normalizeUtf8(std::string("a") + std::string(kLines - 1, '\r'));
            CHECK(ok.ok());
            const Normalized over
                = lyrics_tag::normalizeUtf8(std::string("a") + std::string(kLines, '\r'));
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
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.emptyDescriptor);
            CHECK(c.normalized.text == "第一行\n第二行");
            CHECK(c.rawBytes == std::string("第一行\n第二行").size());
        }
        {
            // 0x00 ISO-8859-1 字节直映：0xE9 ⇒ é（C3 A9），0x41 ⇒ A。
            const std::vector<char> text    = { static_cast<char>(0xE9), 'A' };
            const std::vector<char> payload = makeUslt(0x00, "eng", std::vector<char>(), text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text
                  == "\xC3\xA9"
                     "A");
            CHECK(c.rawBytes == 2);
        }
        {
            // 0x00：0x00 字节直映为 NUL ⇒ 内部 NUL 判 encoding。
            const std::vector<char> text    = { 'A', '\0', 'B' };
            const std::vector<char> payload = makeUslt(0x00, "eng", std::vector<char>(), text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Encoding);
            CHECK(c.rawBytes == 3);
        }
        {
            // 0x01 UTF-16 带 BOM（LE=FF FE）：BOM 被剥，文本转 UTF-8。
            std::vector<char> text       = { static_cast<char>(0xFF), static_cast<char>(0xFE) };
            const std::vector<char> body = utf16LeAscii("Hi");
            text.insert(text.end(), body.begin(), body.end());
            const std::vector<char> payload = makeUslt(0x01, "eng", std::vector<char>(), text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == "Hi");
            CHECK(c.rawBytes == text.size());
        }
        {
            // 0x01 UTF-16 带 BOM（BE=FE FF）。
            std::vector<char> text
                = { static_cast<char>(0xFE), static_cast<char>(0xFF), 0x00, 'H', 0x00, 'i' };
            const std::vector<char> payload = makeUslt(0x01, "eng", std::vector<char>(), text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == "Hi");
        }
        {
            // 0x01 缺 BOM ⇒ malformed，rawBytes 仍为文本段字节数。
            const std::vector<char> text    = { 0x00, 'H', 0x00, 'i' };
            const std::vector<char> payload = makeUslt(0x01, "eng", std::vector<char>(), text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Malformed);
            CHECK(c.rawBytes == text.size());
        }
        {
            // 0x02 UTF-16BE 无 BOM：你 = 4F 60，好 = 59 7D。
            const std::vector<char> text    = { 0x4F, 0x60, 0x59, 0x7D };
            const std::vector<char> payload = makeUslt(0x02, "eng", std::vector<char>(), text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == "\xE4\xBD\xA0\xE5\xA5\xBD");
            CHECK(c.rawBytes == 4);
        }
        {
            // 0x02 落单尾字节丢弃。
            const std::vector<char> text    = { 0x00, 'H', 0x00, 'i', 0x00 };
            const std::vector<char> payload = makeUslt(0x02, "eng", std::vector<char>(), text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == "Hi");
            CHECK(c.rawBytes == 5);
        }
        {
            // 0x01 代理对（U+1F600 = D83D DE00）⇒ F0 9F 98 80；落单高代理 ⇒ U+FFFD。
            std::vector<char> text          = { static_cast<char>(0xFF),
                                                static_cast<char>(0xFE),
                                                0x3D,
                                                static_cast<char>(0xD8),
                                                0x00,
                                                static_cast<char>(0xDE),
                                                0x3D,
                                                static_cast<char>(0xD8),
                                                'A',
                                                0x00 };
            const std::vector<char> payload = makeUslt(0x01, "eng", std::vector<char>(), text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(isValidUtf8(c.normalized.text));
            CHECK(c.normalized.text == std::string("\xF0\x9F\x98\x80") + kReplacement + "A");
        }
        {
            // 0x02 落单低代理项 ⇒ U+FFFD。
            const std::vector<char> text    = { static_cast<char>(0xDC), 0x00, 0x00, 'A' };
            const std::vector<char> payload = makeUslt(0x02, "eng", std::vector<char>(), text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text == std::string(kReplacement) + "A");
        }
        {
            // 非空描述符（UTF-16LE）与宽终止符 00 00。
            const std::vector<char> desc = utf16LeAscii("desc");
            std::vector<char> text
                = { static_cast<char>(0xFF), static_cast<char>(0xFE), 'Y', 0x00 };
            const std::vector<char> payload = makeUslt(0x01, "eng", desc, text);
            const Candidate c               = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK_FALSE(c.emptyDescriptor);
            CHECK(c.normalized.text == "Y");
            CHECK(c.rawBytes == text.size());
        }
        {
            // 0x03 非空单字节描述符。
            const std::vector<char> payload = makeUsltUtf8("desc", "text");
            const Candidate c               = lyrics_tag::decodeUslt(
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
            const Candidate c            = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(tiny.data()), tiny.size());
            CHECK(c.normalized.reason == Reason::Malformed);
            CHECK(c.rawBytes == 0);
            const Candidate empty = lyrics_tag::decodeUslt(nullptr, 0);
            CHECK(empty.normalized.reason == Reason::Malformed);
        }
        {
            // encoding 0x04 不支持。
            std::vector<char> payload = { 0x04, 'e', 'n', 'g', '\0', 'A' };
            const Candidate c         = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Malformed);
        }
        {
            // 单字节描述符无终止符。
            std::vector<char> payload = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            const Candidate c         = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Malformed);
        }
        {
            // 宽描述符无 00 00 终止符。
            std::vector<char> payload = { 0x01, 'e', 'n', 'g', 0x41, 0x00, 0x42, 0x00 };
            const Candidate c         = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Malformed);
        }
        {
            // enc 0x01 BOM 之后无字节（rawLen < 2）⇒ malformed。
            std::vector<char> payload
                = { 0x01, 'e', 'n', 'g', '\0', '\0', static_cast<char>(0xFF) };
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
        const size_t kRaw  = lyrics_tag::kMaxRawBytes;
        const size_t kNorm = lyrics_tag::kMaxNormalizedBytes;

        {
            // 原始文本段 = 256 KiB 整（64 KiB 文本 + 尾部 NUL 填充）：保留。
            std::string text(kNorm, 'a');
            text.append(kRaw - kNorm, '\0');
            const std::vector<char> payload
                = makeUslt(0x03, "eng", std::vector<char>(), bytesOf(text));
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.ok());
            CHECK(c.normalized.text.size() == kNorm);
            CHECK(c.rawBytes == kRaw);
        }
        {
            // 原始文本段 = 256 KiB + 1：oversize，不转码。
            std::string text(kRaw + 1, 'a');
            const std::vector<char> payload
                = makeUslt(0x03, "eng", std::vector<char>(), bytesOf(text));
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Oversize);
            CHECK(c.rawBytes == kRaw + 1);
        }
        {
            // 原始未超但归一化超 64 KiB：oversize。
            const std::string text(kNorm + 1, 'a');
            const std::vector<char> payload
                = makeUslt(0x03, "eng", std::vector<char>(), bytesOf(text));
            const Candidate c = lyrics_tag::decodeUslt(
                reinterpret_cast<const uint8_t *>(payload.data()), payload.size());
            CHECK(c.normalized.reason == Reason::Oversize);
            CHECK(c.rawBytes == kNorm + 1);
        }
        {
            // 行数超 2048：oversize。
            const std::string text = std::string("a") + std::string(lyrics_tag::kMaxLines, '\n');
            const std::vector<char> payload
                = makeUslt(0x03, "eng", std::vector<char>(), bytesOf(text));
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
            const Candidate c               = lyrics_tag::decodeUslt(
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
                "test", { "encoder=Lavf", "LYRICS=first", "UNSYNCEDLYRICS=fallback" });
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
            const std::vector<char> payload
                = buildVorbisPayload("test", { "TITLE=x", "unsyncedlyrics=plain" });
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
            const std::string path          = temp.write("nolyrics.bin", payload);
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
            const std::vector<char> payload
                = buildVorbisPayload("test", { "LYRICS= \t", bad, "Lyrics=good", "LYRICS=second" });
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
            const std::string path          = temp.write("blank.bin", payload);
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
            bad                             += "value";
            const std::vector<char> payload  = buildVorbisPayload("test", { bad });
            const std::string path           = temp.write("rejected.bin", payload);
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
            std::vector<char> truncated     = payload;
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
        const size_t kRaw  = lyrics_tag::kMaxRawBytes;
        const size_t kNorm = lyrics_tag::kMaxNormalizedBytes;
        {
            // 值 = 256 KiB + 1：oversize，bytes = 值长度。
            std::string entry = "LYRICS=";
            entry.append(kRaw + 1, 'a');
            const std::vector<char> payload = buildVorbisPayload("v", { entry });
            const std::string path          = temp.write("oversize_raw.bin", payload);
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
            const std::string path          = temp.write("oversize_norm.bin", payload);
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
            const std::string path          = temp.write("equal_raw.bin", payload);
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
            const std::string path          = temp.write("huge_other.bin", payload);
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
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            std::string expected;
        };
        std::vector<Fixture> fixtures;

        {
            Fixture f;
            f.name = "select.mp3";
            // 帧序：非空描述（含合法文本）在最前；空描述档里先空白再首条非空白。
            f.frames.push_back(
                std::make_pair(std::string("USLT"), makeUsltUtf8("desc", "non-empty loses")));
            f.frames.push_back(
                std::make_pair(std::string("TIT2"), std::vector<char> { 0x03, 'T' }));
            f.frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", " \n\t")));
            f.frames.push_back(
                std::make_pair(std::string("USLT"), makeUsltUtf8("", "EMPTY-DESC WINS")));
            f.frames.push_back(
                std::make_pair(std::string("USLT"), makeUsltUtf8("", "later loses")));
            f.expected = "EMPTY-DESC WINS";
            fixtures.push_back(f);
        }
        {
            Fixture f;
            f.name                            = "nonempty_only.mp3";
            // 只有非空描述档：首条畸形被拒后继续，下一条合法非空描述胜出。
            const std::vector<char> malformed = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            f.frames.push_back(std::make_pair(std::string("USLT"), malformed));
            f.frames.push_back(
                std::make_pair(std::string("USLT"), makeUsltUtf8("desc", "FALLBACK WINS")));
            f.expected = "FALLBACK WINS";
            fixtures.push_back(f);
        }
        {
            Fixture f;
            f.name                            = "reject_only.mp3";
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
            f.frames.push_back(std::make_pair(std::string("TIT2"),
                                              std::vector<char> { 0x03, 'T', 'i', 't', 'l', 'e' }));
            f.expected = "";
            fixtures.push_back(f);
        }
        {
            Fixture f;
            f.name                       = "utf16le.mp3";
            std::vector<char> text       = { static_cast<char>(0xFF), static_cast<char>(0xFE) };
            const std::vector<char> body = utf16LeAscii("Hi USLT");
            text.insert(text.end(), body.begin(), body.end());
            f.frames.push_back(std::make_pair(std::string("USLT"),
                                              makeUslt(0x01, "eng", std::vector<char>(), text)));
            f.expected = "Hi USLT";
            fixtures.push_back(f);
        }

        for (size_t i = 0; i < fixtures.size(); ++i) {
            const Fixture &f              = fixtures[i];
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

bool waitForScannedTracks(soundbridge::Player &player, MockPlayerCallbacks &callback, int expected,
                          int timeoutMs = 15000)
{
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    while (player.trackCount() < expected
           || callback.playlistSnapshot().size() < static_cast<size_t>(expected)) {
        const std::chrono::milliseconds elapsed
            = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()
                                                                    - start);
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
    const std::vector<soundbridge::TrackRecord> records = player.trackRecords();
    REQUIRE_MESSAGE(static_cast<int>(records.size()) == count, "trackRecords=" << records.size());
    for (size_t i = 0; i < expected.size(); ++i) {
        INFO("fixture " << expected[i].name);
        const int index = trackIndexOf(callback, expected[i].name);
        REQUIRE_MESSAGE(index >= 0, "missing " << expected[i].name);
        CHECK(player.trackLyrics(index) == expected[i].lyrics);
        CHECK(player.trackRecord(index).lyrics == expected[i].lyrics);
        CHECK(records[static_cast<size_t>(index)].lyrics == expected[i].lyrics);
        /* 歌词解析不改变既有探测结果：同一批条目的时长仍为正。 */
        CHECK(player.trackDuration(index) > 0);
        CHECK(player.trackRecord(index).durationMs == player.trackDuration(index));
    }
    /* 越界一律空串。 */
    CHECK(player.trackLyrics(-1).empty());
    CHECK(player.trackLyrics(count).empty());
    CHECK(player.trackRecord(-1).index == -1);
    CHECK(player.trackRecord(count).index == -1);
    CHECK(player.trackRecord(-1).lyrics.empty());
    CHECK(player.trackRecord(count).lyrics.empty());
}

} // namespace

// ===========================================================================
// P2（#660）容器夹具构造器：Ogg lacing / 跨页重组、Matroska Tags、AIFF/WAV
// chunk 列表。全部合成或改写临时目录里的副本，不落库任何二进制素材。
// ===========================================================================

namespace {

// ---- Ogg 页 / lacing / CRC（多项式 0x04C11DB7，无反射、无终值 XOR）----

struct OggPage {
    uint8_t headerType = 0;
    uint64_t granule   = 0;
    uint32_t serial    = 0;
    uint32_t sequence  = 0;
    std::vector<uint8_t> segments;
    std::vector<char> payload;
};

uint32_t oggCrc32(const char *data, size_t size)
{
    static uint32_t table[256];
    static bool tableReady = false;
    if (!tableReady) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t r = i << 24;
            for (int bit = 0; bit < 8; ++bit) {
                r = (r & 0x80000000u) != 0 ? ((r << 1) ^ 0x04C11DB7u) : (r << 1);
            }
            table[i] = r;
        }
        tableReady = true;
    }
    uint32_t crc = 0;
    for (size_t i = 0; i < size; ++i) {
        const uint8_t byte = static_cast<uint8_t>(data[i]);
        crc                = (crc << 8) ^ table[((crc >> 24) & 0xFFu) ^ byte];
    }
    return crc;
}

bool parseOggPages(const std::vector<char> &bytes, std::vector<OggPage> &pages)
{
    pages.clear();
    size_t offset = 0;
    while (offset < bytes.size()) {
        if (bytes.size() - offset < 27 || std::memcmp(&bytes[offset], "OggS", 4) != 0) {
            return false;
        }
        OggPage page;
        page.headerType          = static_cast<uint8_t>(bytes[offset + 5]);
        page.granule             = readU64Le(bytes, offset + 6);
        page.serial              = readU32Le(bytes, offset + 14);
        page.sequence            = readU32Le(bytes, offset + 18);
        const size_t numSegments = static_cast<uint8_t>(bytes[offset + 26]);
        if (bytes.size() - offset < 27 + numSegments) {
            return false;
        }
        size_t payloadSize = 0;
        for (size_t i = 0; i < numSegments; ++i) {
            const uint8_t len = static_cast<uint8_t>(bytes[offset + 27 + i]);
            page.segments.push_back(len);
            payloadSize += len;
        }
        const size_t payloadStart = offset + 27 + numSegments;
        if (bytes.size() - payloadStart < payloadSize) {
            return false;
        }
        page.payload.assign(bytes.begin() + static_cast<std::ptrdiff_t>(payloadStart),
                            bytes.begin()
                                + static_cast<std::ptrdiff_t>(payloadStart + payloadSize));
        pages.push_back(page);
        offset = payloadStart + payloadSize;
    }
    return !pages.empty();
}

std::vector<char> buildOggPage(const OggPage &fields)
{
    std::vector<char> page;
    appendString(page, "OggS");
    page.push_back('\0');
    page.push_back(static_cast<char>(fields.headerType));
    appendU64Le(page, fields.granule);
    appendU32Le(page, fields.serial);
    appendU32Le(page, fields.sequence);
    appendU32Le(page, 0); // CRC 占位，页定型后回填
    page.push_back(static_cast<char>(fields.segments.size()));
    for (size_t i = 0; i < fields.segments.size(); ++i) {
        page.push_back(static_cast<char>(fields.segments[i]));
    }
    page.insert(page.end(), fields.payload.begin(), fields.payload.end());
    writeU32Le(page, 22, oggCrc32(&page[0], page.size()));
    return page;
}

// 把一个完整 packet 编成 1..N 页：首页 headerType = firstHeaderType（0x00 新包），
// 后续页 0x01（continued）；每页最多 maxSegmentsPerPage 个 lacing 段（1..255）。
// lacing 整除 255 时补一个 0 长度终止段——与真实编码器一致。
std::vector<char> buildOggPacketPages(const std::vector<char> &packet, uint32_t serial,
                                      uint32_t &nextSequence, size_t maxSegmentsPerPage,
                                      uint8_t firstHeaderType)
{
    std::vector<uint8_t> lacing;
    size_t remaining = packet.size();
    while (remaining >= 255) {
        lacing.push_back(255);
        remaining -= 255;
    }
    lacing.push_back(static_cast<uint8_t>(remaining));

    std::vector<char> out;
    size_t segIndex   = 0;
    size_t payloadPos = 0;
    bool first        = true;
    while (segIndex < lacing.size()) {
        const size_t take = std::min(maxSegmentsPerPage, lacing.size() - segIndex);
        OggPage page;
        page.headerType   = first ? firstHeaderType : static_cast<uint8_t>(0x01);
        page.granule      = 0;
        page.serial       = serial;
        page.sequence     = nextSequence++;
        size_t payloadLen = 0;
        for (size_t i = 0; i < take; ++i) {
            const uint8_t len = lacing[segIndex + i];
            page.segments.push_back(len);
            payloadLen += len;
        }
        page.payload.assign(packet.begin() + static_cast<std::ptrdiff_t>(payloadPos),
                            packet.begin() + static_cast<std::ptrdiff_t>(payloadPos + payloadLen));
        const std::vector<char> raw = buildOggPage(page);
        out.insert(out.end(), raw.begin(), raw.end());
        segIndex   += take;
        payloadPos += payloadLen;
        first       = false;
    }
    return out;
}

// 用新 header packet 重建真实 Ogg/Opus 文件：保留 packetPageIndex 之前的页（OpusHead /
// Vorbis 识别头）与之后的音频页；新 packet 可占 1..N 页，后续页序号顺延并重算 CRC。
std::vector<char> rebuildOggHeaderPacket(const std::vector<char> &source, size_t packetPageIndex,
                                         const std::vector<char> &packet, size_t maxSegmentsPerPage)
{
    std::vector<OggPage> pages;
    if (!parseOggPages(source, pages) || packetPageIndex >= pages.size()) {
        return std::vector<char>();
    }
    std::vector<char> out;
    for (size_t i = 0; i < packetPageIndex; ++i) {
        const std::vector<char> raw = buildOggPage(pages[i]);
        out.insert(out.end(), raw.begin(), raw.end());
    }
    uint32_t nextSequence               = pages[packetPageIndex].sequence;
    const std::vector<char> replacement = buildOggPacketPages(
        packet, pages[packetPageIndex].serial, nextSequence, maxSegmentsPerPage, 0x00);
    out.insert(out.end(), replacement.begin(), replacement.end());
    for (size_t i = packetPageIndex + 1; i < pages.size(); ++i) {
        OggPage page                = pages[i];
        page.sequence               = nextSequence++;
        const std::vector<char> raw = buildOggPage(page);
        out.insert(out.end(), raw.begin(), raw.end());
    }
    return out;
}

std::vector<char> makeVorbisCommentPacket(const std::vector<std::string> &entries)
{
    std::vector<char> packet;
    appendBytes(packet, "\x03vorbis", 7);
    const std::vector<char> payload = buildVorbisPayload("Xiph.Org libVorbis I", entries);
    packet.insert(packet.end(), payload.begin(), payload.end());
    return packet;
}

std::vector<char> makeOpusTagsPacket(const std::vector<std::string> &entries)
{
    std::vector<char> packet;
    appendString(packet, "OpusTags");
    const std::vector<char> payload = buildVorbisPayload("libopus 1.1", entries);
    packet.insert(packet.end(), payload.begin(), payload.end());
    return packet;
}

// ---- EBML / Matroska Tags（在真实 mkv/mka 的 Tags 位置原位换内容，总长不变）----

bool readEbmlVint(const std::vector<char> &data, size_t pos, uint64_t &value, size_t &length)
{
    if (pos >= data.size()) {
        return false;
    }
    const uint8_t first = static_cast<uint8_t>(data[pos]);
    size_t len          = 1;
    uint8_t mask        = 0x80;
    while (len <= 8 && (first & mask) == 0) {
        mask >>= 1;
        ++len;
    }
    if (len > 8 || pos + len > data.size()) {
        return false;
    }
    value = static_cast<uint64_t>(first & (mask - 1));
    for (size_t i = 1; i < len; ++i) {
        value = (value << 8) | static_cast<uint8_t>(data[pos + i]);
    }
    length = len;
    return true;
}

bool readEbmlId(const std::vector<char> &data, size_t pos, uint64_t &id, size_t &length)
{
    uint64_t stripped = 0;
    size_t len        = 0;
    if (!readEbmlVint(data, pos, stripped, len)) {
        return false;
    }
    uint64_t raw = 0;
    for (size_t i = 0; i < len; ++i) {
        raw = (raw << 8) | static_cast<uint8_t>(data[pos + i]);
    }
    id     = raw;
    length = len;
    return true;
}

void appendEbmlId(std::vector<char> &out, uint64_t id)
{
    size_t len = 4;
    if (id <= 0xFFull) {
        len = 1;
    } else if (id <= 0xFFFFull) {
        len = 2;
    } else if (id <= 0xFFFFFFull) {
        len = 3;
    }
    for (size_t i = 0; i < len; ++i) {
        out.push_back(static_cast<char>((id >> (8 * (len - 1 - i))) & 0xFFu));
    }
}

void appendEbmlSize(std::vector<char> &out, uint64_t value)
{
    size_t len = 1;
    while (len < 8 && value >= ((static_cast<uint64_t>(1) << (7 * len)) - 1)) {
        ++len;
    }
    const uint64_t encoded = value | (static_cast<uint64_t>(1) << (7 * len));
    for (size_t i = 0; i < len; ++i) {
        out.push_back(static_cast<char>((encoded >> (8 * (len - 1 - i))) & 0xFFu));
    }
}

std::vector<char> ebmlElement(uint64_t id, const std::vector<char> &payload)
{
    std::vector<char> out;
    appendEbmlId(out, id);
    appendEbmlSize(out, payload.size());
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

void appendEbmlChild(std::vector<char> &parent, uint64_t id, const std::vector<char> &payload)
{
    const std::vector<char> child = ebmlElement(id, payload);
    parent.insert(parent.end(), child.begin(), child.end());
}

std::vector<char> matroskaSimpleTag(const std::string &name, const std::string &value)
{
    std::vector<char> inner;
    appendEbmlChild(inner, 0x45A3, bytesOf(name)); // TagName
    appendEbmlChild(inner, 0x4487, bytesOf(value)); // TagString
    return ebmlElement(0x67C8, inner); // SimpleTag
}

// tagUid 为空 = 文件级 Tag（Targets 为空，落 AVFormatContext.metadata）；
// 非空 = 指向该 TrackUID 的流级 Tag（落 AVStream.metadata）。
std::vector<char> matroskaTag(const std::vector<std::pair<std::string, std::string>> &entries,
                              const std::vector<char> &tagUid)
{
    std::vector<char> targets;
    if (!tagUid.empty()) {
        appendEbmlChild(targets, 0x63C5, tagUid); // TrackUID
    }
    std::vector<char> inner;
    appendEbmlChild(inner, 0x63C0, targets); // Targets
    for (size_t i = 0; i < entries.size(); ++i) {
        const std::vector<char> simpleTag = matroskaSimpleTag(entries[i].first, entries[i].second);
        inner.insert(inner.end(), simpleTag.begin(), simpleTag.end());
    }
    return ebmlElement(0x7373, inner); // Tag
}

// 真实 TrackUID 原始字节（音频流级 Tag 必须引用它，FFmpeg 才把元数据挂到 AVStream）。
std::vector<char> findMatroskaTrackUid(const std::vector<char> &source)
{
    for (size_t i = 0; i + 3 < source.size(); ++i) {
        if (static_cast<uint8_t>(source[i]) == 0x73
            && static_cast<uint8_t>(source[i + 1]) == 0xC5) {
            uint64_t uidLen = 0;
            size_t lenBytes = 0;
            if (!readEbmlVint(source, i + 2, uidLen, lenBytes) || uidLen == 0 || uidLen > 8) {
                return std::vector<char>();
            }
            const size_t dataStart = i + 2 + lenBytes;
            if (dataStart + uidLen > source.size()) {
                return std::vector<char>();
            }
            return std::vector<char>(source.begin() + static_cast<std::ptrdiff_t>(dataStart),
                                     source.begin()
                                         + static_cast<std::ptrdiff_t>(dataStart + uidLen));
        }
    }
    return std::vector<char>();
}

// 把真实 mkv/mka 的 Tags 元素原位换成 tagsPayload：用 Void 元素补齐到原长度，
// 后续元素偏移与 SeekHead 相对位置完全不变（delta 0，文件仍自洽）。
std::vector<char> buildMatroskaWithTags(const std::vector<char> &source,
                                        const std::vector<char> &tagsPayload)
{
    uint64_t id    = 0;
    uint64_t size  = 0;
    size_t idLen   = 0;
    size_t sizeLen = 0;
    if (!readEbmlId(source, 0, id, idLen) || !readEbmlVint(source, idLen, size, sizeLen)) {
        return std::vector<char>();
    }
    size_t pos = idLen + sizeLen + static_cast<size_t>(size);
    if (!readEbmlId(source, pos, id, idLen) || !readEbmlVint(source, pos + idLen, size, sizeLen)
        || id != 0x18538067ull) {
        return std::vector<char>();
    }
    const size_t segPayloadStart = pos + idLen + sizeLen;
    const size_t segEnd = std::min(source.size(), segPayloadStart + static_cast<size_t>(size));
    size_t tagsStart    = 0;
    size_t tagsEnd      = 0;
    size_t child        = segPayloadStart;
    while (child < segEnd) {
        uint64_t childId   = 0;
        uint64_t childSize = 0;
        size_t cidLen      = 0;
        size_t csizeLen    = 0;
        if (!readEbmlId(source, child, childId, cidLen)
            || !readEbmlVint(source, child + cidLen, childSize, csizeLen)) {
            return std::vector<char>();
        }
        const size_t childEnd = child + cidLen + csizeLen + static_cast<size_t>(childSize);
        if (childEnd > segEnd) {
            return std::vector<char>();
        }
        if (childId == 0x1254C367ull) {
            tagsStart = child;
            tagsEnd   = childEnd;
            break;
        }
        child = childEnd;
    }
    if (tagsStart == 0) {
        return std::vector<char>();
    }
    const size_t oldTotal     = tagsEnd - tagsStart;
    const size_t payloadLimit = oldTotal - 5; // 4 字节 ID + 1 字节短 size
    if (payloadLimit >= 127 || tagsPayload.size() + 2 > payloadLimit) {
        return std::vector<char>();
    }
    std::vector<char> payload        = tagsPayload;
    const size_t pad                 = payloadLimit - payload.size(); // >= 2
    const std::vector<char> voidElem = ebmlElement(0xEC, std::vector<char>(pad - 2, 0));
    payload.insert(payload.end(), voidElem.begin(), voidElem.end());
    const std::vector<char> newTags = ebmlElement(0x1254C367ull, payload);
    if (newTags.size() != oldTotal) {
        return std::vector<char>();
    }
    std::vector<char> out;
    out.reserve(source.size());
    out.insert(out.end(), source.begin(), source.begin() + static_cast<std::ptrdiff_t>(tagsStart));
    out.insert(out.end(), newTags.begin(), newTags.end());
    out.insert(out.end(), source.begin() + static_cast<std::ptrdiff_t>(tagsEnd), source.end());
    return out;
}

// ---- AIFF / WAV chunk 列表构造器（统一偶字节对齐 padding）----

void appendAiffChunk(std::vector<char> &out, const char chunkId[4],
                     const std::vector<char> &payload)
{
    appendString(out, std::string(chunkId, 4));
    appendU32Be(out, static_cast<uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
    if ((payload.size() & 1u) != 0) {
        out.push_back('\0');
    }
}

std::vector<char>
buildAiffWithChunks(const std::vector<std::pair<std::string, std::vector<char>>> &chunks)
{
    std::vector<char> body;
    appendString(body, "AIFF");
    for (size_t i = 0; i < chunks.size(); ++i) {
        if (chunks[i].first.size() != 4) {
            return std::vector<char>();
        }
        appendAiffChunk(body, chunks[i].first.c_str(), chunks[i].second);
    }
    std::vector<char> out;
    appendString(out, "FORM");
    appendU32Be(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::vector<char> aiffCommPayload(uint16_t channels, uint32_t frames, uint16_t bits,
                                  uint32_t sampleRate)
{
    std::vector<char> comm(18, 0);
    synthetic_aiff::putBE16(comm, 0, channels);
    synthetic_aiff::putBE32(comm, 2, frames);
    synthetic_aiff::putBE16(comm, 6, bits);
    synthetic_aiff::putBE80(comm, 8, sampleRate);
    return comm;
}

std::vector<char> aiffSsndPayload(uint32_t frames, uint16_t channels)
{
    std::vector<char> ssnd(8, 0); // offset=0, blockSize=0
    ssnd.reserve(8 + static_cast<size_t>(frames) * channels * 2u);
    for (uint32_t i = 0; i < frames; ++i) {
        const uint16_t value = ((i / 32) % 2 == 0) ? 8000 : static_cast<uint16_t>(-8000);
        for (uint16_t ch = 0; ch < channels; ++ch) {
            ssnd.push_back(static_cast<char>((value >> 8) & 0xFF));
            ssnd.push_back(static_cast<char>(value & 0xFF));
        }
    }
    return ssnd;
}

void appendWavChunk(std::vector<char> &out, const char chunkId[4], const std::vector<char> &payload)
{
    appendBytes(out, chunkId, 4);
    appendU32Le(out, static_cast<uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
    if ((payload.size() & 1u) != 0) {
        out.push_back('\0'); // RIFF padding 不计入 chunkSize
    }
}

std::vector<char>
buildWavWithChunks(const std::vector<std::pair<std::string, std::vector<char>>> &chunks)
{
    std::vector<char> body;
    appendString(body, "WAVE");
    for (size_t i = 0; i < chunks.size(); ++i) {
        if (chunks[i].first.size() != 4) {
            return std::vector<char>();
        }
        appendWavChunk(body, chunks[i].first.c_str(), chunks[i].second);
    }
    std::vector<char> out;
    appendString(out, "RIFF");
    appendU32Le(out, static_cast<uint32_t>(body.size()));
    out.insert(out.end(), body.begin(), body.end());
    return out;
}

std::vector<char> wavFmtPayload(uint16_t channels, uint32_t sampleRate, uint16_t bits)
{
    const uint16_t blockAlign = static_cast<uint16_t>(channels * (bits / 8));
    std::vector<char> fmt;
    appendU16Le(fmt, 1); // WAVE_FORMAT_PCM
    appendU16Le(fmt, channels);
    appendU32Le(fmt, sampleRate);
    appendU32Le(fmt, sampleRate * blockAlign);
    appendU16Le(fmt, blockAlign);
    appendU16Le(fmt, bits);
    return fmt;
}

std::vector<char> wavPcmSamples(uint32_t frames, uint16_t channels, uint16_t bits)
{
    std::vector<char> pcm;
    for (uint32_t i = 0; i < frames; ++i) {
        const int16_t value = ((i / 32) % 2 == 0) ? 8000 : -8000;
        for (uint16_t ch = 0; ch < channels; ++ch) {
            if (bits == 8) {
                pcm.push_back(static_cast<char>(static_cast<int8_t>(value >> 8)));
            } else {
                appendU16Le(pcm, static_cast<uint16_t>(value));
            }
        }
    }
    return pcm;
}

// 容器 ID3 chunk 的 payload：既有 ID3v2.3 构造器（USLT）；oddLength 时多塞 1 字节让
// chunk 长度为奇数（超出 ID3 声明长度的部分解析器不看），用来逼出 chunk 后的 padding。
std::vector<char>
makeId3ChunkPayload(const std::vector<std::pair<std::string, std::vector<char>>> &frames,
                    bool oddLength)
{
    std::vector<char> payload = buildId3v23Tag(frames);
    if (oddLength && (payload.size() & 1u) == 0) {
        payload.push_back('\0');
    }
    return payload;
}

std::vector<char> makeId3ChunkWithUslt(const std::string &descriptor, const std::string &text,
                                       bool oddLength = false)
{
    std::vector<std::pair<std::string, std::vector<char>>> frames;
    frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8(descriptor, text)));
    return makeId3ChunkPayload(frames, oddLength);
}

// 强制 chunk 长度为偶数：WAV 主循环（P2 之前）不补 chunk padding，data 之前的 chunk
// 必须偶数长度才不破坏既有偏移语义。
std::vector<char> makeEvenId3Chunk(std::vector<char> payload)
{
    if ((payload.size() & 1u) != 0) {
        payload.push_back('\0');
    }
    return payload;
}

} // namespace

TEST_SUITE("EmbeddedLyricsPlayer")
{
    TEST_CASE("UI-LYR11 mp3 USLT lyrics are readable per track through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11_mp3");
        std::vector<ExpectedTrack> expected;

        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            frames.push_back(
                std::make_pair(std::string("USLT"), makeUsltUtf8("desc", "non-empty loses")));
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", " \n\t")));
            frames.push_back(
                std::make_pair(std::string("USLT"), makeUsltUtf8("", "MP3 第一行\r\n第二行")));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_select.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_select.mp3", "MP3 第一行\r\n第二行" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            const std::vector<char> malformed = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            frames.push_back(std::make_pair(std::string("USLT"), malformed));
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("desc", "FALLBACK")));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_fallback.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_fallback.mp3", "FALLBACK" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            const std::vector<char> malformed = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            frames.push_back(std::make_pair(std::string("USLT"), malformed));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_reject.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_reject.mp3", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", " \t\r\n")));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_blank.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_blank.mp3", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            frames.push_back(std::make_pair(std::string("TIT2"),
                                            std::vector<char> { 0x03, 'T', 'i', 't', 'l', 'e' }));
            const std::vector<char> bytes = buildMp3(frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_no_uslt.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_no_uslt.mp3", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            std::vector<char> text       = { static_cast<char>(0xFF), static_cast<char>(0xFE) };
            const std::vector<char> body = utf16LeAscii("Hi");
            text.insert(text.end(), body.begin(), body.end());
            frames.push_back(std::make_pair(std::string("USLT"),
                                            makeUslt(0x01, "eng", std::vector<char>(), text)));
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

    TEST_CASE("UI-LYR11 mp3 grouped USLT frames are treated as absent")
    {
        TempMediaDir temp("lyr11_mp3_group");
        std::vector<ExpectedTrack> expected;
        {
            // ID3v2.3 只有一条带分组位（0x0020）的 USLT：视作候选不存在（空串、不拒绝）。
            std::vector<Id3FrameSpec> frames;
            frames.push_back(
                Id3FrameSpec(std::string("USLT"), groupedUsltPayload("GROUPED LOSES"), 0x0020));
            const std::vector<char> bytes = buildMp3WithId3Frames(3, frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_group_only.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_group_only.mp3", "" });
        }
        {
            // 分组 USLT 排在正常 USLT 之前：跳过分组帧，返回正常帧文本。
            std::vector<Id3FrameSpec> frames;
            frames.push_back(
                Id3FrameSpec(std::string("USLT"), groupedUsltPayload("GROUPED LOSES"), 0x0020));
            frames.push_back(Id3FrameSpec(std::string("USLT"), makeUsltUtf8("", "NORMAL WINS")));
            const std::vector<char> bytes = buildMp3WithId3Frames(3, frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_group_then_normal.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_group_then_normal.mp3", "NORMAL WINS" });
        }
        {
            // ID3v2.4 分组位（0x0040）同样按「候选不存在」跳过。
            std::vector<Id3FrameSpec> frames;
            frames.push_back(
                Id3FrameSpec(std::string("USLT"), groupedUsltPayload("V24 GROUPED"), 0x0040));
            const std::vector<char> bytes = buildMp3WithId3Frames(4, frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_v24_group_only.mp3", bytes).empty());
            expected.push_back(ExpectedTrack { "mp3_v24_group_only.mp3", "" });
        }
        {
            std::vector<Id3FrameSpec> frames;
            frames.push_back(
                Id3FrameSpec(std::string("USLT"), groupedUsltPayload("V24 GROUPED"), 0x0040));
            frames.push_back(
                Id3FrameSpec(std::string("USLT"), makeUsltUtf8("", "V24 NORMAL WINS")));
            const std::vector<char> bytes = buildMp3WithId3Frames(4, frames);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mp3_v24_group_then_normal.mp3", bytes).empty());
            expected.push_back(
                ExpectedTrack { "mp3_v24_group_then_normal.mp3", "V24 NORMAL WINS" });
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

    TEST_CASE("UI-LYR11 flac VorbisComment lyrics are readable per track "
              "through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11_flac");
        std::vector<ExpectedTrack> expected;
        const std::string bom = "\xEF\xBB\xBF";

        {
            std::string bad = "Lyrics=bad";
            bad.push_back('\0');
            bad                             += 'x';
            const std::vector<char> payload  = buildVorbisPayload(
                "Lavf",
                { "encoder=Lavf", "LYRICS= \t", bad, "lyrics=" + bom + "FLAC 歌词\r\n第二行",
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
            const std::vector<char> bytes   = buildFlacWithComment(payload);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("flac_blank.flac", bytes).empty());
            expected.push_back(ExpectedTrack { "flac_blank.flac", "" });
        }
        {
            const std::vector<char> payload = buildVorbisPayload("Lavf", { "encoder=only" });
            const std::vector<char> bytes   = buildFlacWithComment(payload);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("flac_none.flac", bytes).empty());
            expected.push_back(ExpectedTrack { "flac_none.flac", "" });
        }
        {
            // 坏 VORBIS_COMMENT 块（vendor_len 声称 4 字节，块内只有 3 字节）：只丢歌词，不让 init
            // 失败。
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
            const std::vector<char> bytes   = buildFlacWithComment(payload);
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
            // data type 2 = UTF-16 原始字节（未转码）：UTF-16LE "AB" 含内部 NUL ⇒
            // encoding 拒绝（旧实现经 av_dict 截成 "A" 返回）。
            const std::string utf16le("A\0B\0", 4);
            const std::vector<char> bytes = buildM4aWithLyrics(utf16le, 2);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("m4a_utf16le_type2.m4a", bytes).empty());
            expected.push_back(ExpectedTrack { "m4a_utf16le_type2.m4a", "" });
        }
        {
            // data type 2 UTF-16BE "AB"（00 41 00 42）：首字节 NUL ⇒ encoding 拒绝。
            const std::string utf16be("\0A\0B", 4);
            const std::vector<char> bytes = buildM4aWithLyrics(utf16be, 2);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("m4a_utf16be_type2.m4a", bytes).empty());
            expected.push_back(ExpectedTrack { "m4a_utf16be_type2.m4a", "" });
        }
        {
            std::string raw = "A";
            raw.push_back(static_cast<char>(0xFF));
            raw                           += "B";
            const std::vector<char> bytes  = buildM4aWithLyrics(raw);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("m4a_invalid.m4a", bytes).empty());
            expected.push_back(
                ExpectedTrack { "m4a_invalid.m4a", "A" + std::string(kReplacement) + "B" });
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
            const std::vector<char> bytes
                = buildApeWithTag({ std::make_pair(std::string("Lyrics"), bytesOf(" \t ")) });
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
            // 键族按字典序（ASCII 小写化 key 升序）取首条非空白：插入顺序与字典序相反，
            // 字典序第一条 lyrics-eng 胜出，而非先插入的 lyrics-zho。
            const std::vector<char> bytes = injectAsfMetadata(
                asfSource,
                { std::make_pair(std::string("lyrics-zho"), utf16LeAscii("ZHO LOSES")),
                  std::make_pair(std::string("lyrics-fra"), utf16LeAscii("FRA LOSES")),
                  std::make_pair(std::string("lyrics-eng"), utf16LeAscii("ENG WINS")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("asf_key_order.asf", bytes).empty());
            expected.push_back(ExpectedTrack { "asf_key_order.asf", "ENG WINS" });
        }
        {
            // 字典序第一条空白 ⇒ 继续按字典序取第二条非空白。
            const std::vector<char> bytes = injectAsfMetadata(
                asfSource,
                { std::make_pair(std::string("lyrics-zho"), utf16LeAscii("ZHO FALLBACK")),
                  std::make_pair(std::string("lyrics-eng"), utf16LeAscii(" \t\r\n")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("asf_key_fallback.asf", bytes).empty());
            expected.push_back(ExpectedTrack { "asf_key_fallback.asf", "ZHO FALLBACK" });
        }
        {
            REQUIRE(!temp.write("asf_none.asf", asfSource).empty());
            expected.push_back(ExpectedTrack { "asf_none.asf", "" });
        }
        {
            // 22000 个 U+4F60 ⇒ UTF-16LE 44000 字节（≤ UINT16_MAX），UTF-8 66000 字节 > 64 KiB。
            const std::vector<char> bytes = injectAsfMetadata(
                asfSource, { std::make_pair(std::string("WM/Lyrics"), utf16LeU4F60(22000)) });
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

    // =======================================================================
    // UI-LYR11 P2（#660）：ogg / mkv / mka / opus / aiff / aif / wav
    // =======================================================================

    TEST_CASE("UI-LYR11 P2 ogg VorbisComment lyrics are readable per track "
              "through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11p2_ogg");
        std::vector<ExpectedTrack> expected;
        const std::string bom          = "\xEF\xBB\xBF";
        const std::vector<char> source = readWhole(mediaPath("Ringtones-耳聆网.ogg"));
        REQUIRE(!source.empty());

        {
            const std::vector<char> bytes = rebuildOggHeaderPacket(
                source, 1,
                makeVorbisCommentPacket({ "encoder=Lavf", "LYRICS= \t",
                                          "lyrics=" + bom + "OGG 歌词\r\n第二行",
                                          "UNSYNCEDLYRICS=should lose" }),
                255);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("ogg_lyrics.ogg", bytes).empty());
            expected.push_back(ExpectedTrack { "ogg_lyrics.ogg", "OGG 歌词\r\n第二行" });
        }
        {
            const std::vector<char> bytes = rebuildOggHeaderPacket(
                source, 1, makeVorbisCommentPacket({ "UNSYNCEDLYRICS=UNSYNCED 行" }), 255);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("ogg_unsynced.ogg", bytes).empty());
            expected.push_back(ExpectedTrack { "ogg_unsynced.ogg", "UNSYNCED 行" });
        }
        {
            // 第 2 个 packet > 单页上限（255 段 × 255 B = 65025 B）：按 Ogg lacing 跨页续接重组。
            const std::vector<char> packet = makeVorbisCommentPacket(
                { "PADDING=" + std::string(70000, 'p'), "LYRICS=跨页重组歌词" });
            const std::vector<char> bytes = rebuildOggHeaderPacket(source, 1, packet, 255);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("ogg_multipage.ogg", bytes).empty());
            expected.push_back(ExpectedTrack { "ogg_multipage.ogg", "跨页重组歌词" });
        }
        {
            // Comment packet 不以 `\x03vorbis` 开头：只丢歌词，探测/播放列表照常。
            std::vector<char> packet;
            appendString(packet, "\x03vorbi");
            const std::vector<char> payload = buildVorbisPayload("Lavf", { "LYRICS=bad prefix" });
            packet.insert(packet.end(), payload.begin(), payload.end());
            const std::vector<char> bytes = rebuildOggHeaderPacket(source, 1, packet, 255);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("ogg_bad_prefix.ogg", bytes).empty());
            expected.push_back(ExpectedTrack { "ogg_bad_prefix.ogg", "" });
        }
        {
            const std::vector<char> bytes = rebuildOggHeaderPacket(
                source, 1, makeVorbisCommentPacket({ "LYRICS= \r\n\t" }), 255);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("ogg_blank.ogg", bytes).empty());
            expected.push_back(ExpectedTrack { "ogg_blank.ogg", "" });
        }
        {
            REQUIRE(!temp.write("ogg_none.ogg", source).empty());
            expected.push_back(ExpectedTrack { "ogg_none.ogg", "" });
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

    TEST_CASE("UI-LYR11 P2 mkv/mka Matroska Tags lyrics are readable per track "
              "through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11p2_mkv");
        std::vector<ExpectedTrack> expected;
        const std::vector<char> mkvSource = readWhole(mediaPath("music-mkv.mkv"));
        const std::vector<char> mkaSource = readWhole(mediaPath("music-mka.mka"));
        REQUIRE(!mkvSource.empty());
        REQUIRE(!mkaSource.empty());
        const std::vector<char> audioUid = findMatroskaTrackUid(mkvSource);
        REQUIRE(!audioUid.empty());
        const std::vector<char> noUid;
        typedef std::vector<std::pair<std::string, std::string>> TagEntries;
        auto makeMkv = [&mkvSource](const std::vector<std::vector<char>> &tags) {
            std::vector<char> payload;
            for (size_t i = 0; i < tags.size(); ++i) {
                payload.insert(payload.end(), tags[i].begin(), tags[i].end());
            }
            return buildMatroskaWithTags(mkvSource, payload);
        };

        {
            // 文件级 LYRICS 优先于流级 LYRICS；CUSTOM 等自定义键不参与。
            const std::vector<char> bytes
                = makeMkv({ matroskaTag(TagEntries { { "LYRICS", "MKV 歌词\r\n第二行" } }, noUid),
                            matroskaTag(TagEntries { { "LYRICS", "流级" } }, audioUid) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mkv_lyrics.mkv", bytes).empty());
            expected.push_back(ExpectedTrack { "mkv_lyrics.mkv", "MKV 歌词\r\n第二行" });
        }
        {
            // 文件级没有 LYRICS 时查音频流 metadata（AVStream.metadata）。
            const std::vector<char> bytes
                = makeMkv({ matroskaTag(TagEntries { { "LYRICS", "流级歌词" } }, audioUid) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mkv_stream.mkv", bytes).empty());
            expected.push_back(ExpectedTrack { "mkv_stream.mkv", "流级歌词" });
        }
        {
            const std::vector<char> bytes = makeMkv(
                { matroskaTag(TagEntries { { "UNSYNCEDLYRICS", "UNSYNCED 回退" } }, noUid) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mkv_unsynced.mkv", bytes).empty());
            expected.push_back(ExpectedTrack { "mkv_unsynced.mkv", "UNSYNCED 回退" });
        }
        {
            const std::vector<char> bytes = makeMkv({ matroskaTag(
                TagEntries { { "LYRICS", " \t" }, { "UNSYNCEDLYRICS", "after blank" } }, noUid) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mkv_blank_fallback.mkv", bytes).empty());
            expected.push_back(ExpectedTrack { "mkv_blank_fallback.mkv", "after blank" });
        }
        {
            const std::vector<char> bytes
                = makeMkv({ matroskaTag(TagEntries { { "LYRICS", " \r\n\t" } }, noUid) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mkv_blank.mkv", bytes).empty());
            expected.push_back(ExpectedTrack { "mkv_blank.mkv", "" });
        }
        {
            // `LYRICS-<lang>` / `lyrics-<lang>` 语言后缀键与自定义键一律忽略。
            const std::vector<char> bytes = makeMkv({ matroskaTag(
                TagEntries {
                    { "LYRICS-eng", "lang" }, { "lyrics-fra", "lang2" }, { "CUSTOM", "c" } },
                noUid) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mkv_ignore.mkv", bytes).empty());
            expected.push_back(ExpectedTrack { "mkv_ignore.mkv", "" });
        }
        {
            // 大小写不敏感的整键匹配（与 VorbisComment 的键口径一致）；CUSTOM 忽略。
            const std::vector<char> bytes = makeMkv({ matroskaTag(
                TagEntries { { "lyrics", "lower key" }, { "CUSTOM", "c" } }, noUid) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mkv_lowercase.mkv", bytes).empty());
            expected.push_back(ExpectedTrack { "mkv_lowercase.mkv", "lower key" });
        }
        {
            const std::vector<char> bytes = makeMkv(
                { matroskaTag(TagEntries { { "UNSYNCEDLYRICS", "流级回退" } }, audioUid) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mkv_stream_unsynced.mkv", bytes).empty());
            expected.push_back(ExpectedTrack { "mkv_stream_unsynced.mkv", "流级回退" });
        }
        {
            REQUIRE(!temp.write("mkv_none.mkv", mkvSource).empty());
            expected.push_back(ExpectedTrack { "mkv_none.mkv", "" });
        }
        {
            // `.mka` 与 `.mkv` 共用 MKVExtractor：Matroska Tags 同样读出。
            const std::vector<char> payload
                = matroskaTag(TagEntries { { "LYRICS", "MKA 歌词" } }, noUid);
            const std::vector<char> bytes = buildMatroskaWithTags(mkaSource, payload);
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("mka_lyrics.mka", bytes).empty());
            expected.push_back(ExpectedTrack { "mka_lyrics.mka", "MKA 歌词" });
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

    TEST_CASE("UI-LYR11 P2 opus OpusTags lyrics are readable per track through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11p2_opus");
        std::vector<ExpectedTrack> expected;
        const std::string bom          = "\xEF\xBB\xBF";
        const std::vector<char> source = readWhole(mediaPath("music-opus.opus"));
        REQUIRE(!source.empty());
        auto makeOpus = [&source](const std::vector<std::string> &entries) {
            return rebuildOggHeaderPacket(source, 1, makeOpusTagsPacket(entries), 255);
        };

        {
            // 注：同一 metadata 字典里同名键会被 vendored FFmpeg 以 `;` 合并（ff_vorbis_comment），
            // 所以 Opus 侧重单条 LYRICS 的读出与 UNSYNCEDLYRICS 回退，不重复造同名键。
            const std::vector<char> bytes
                = makeOpus({ "ENCODER=opusenc", "LYRICS=" + bom + "OPUS 歌词\r\n第二行",
                             "UNSYNCEDLYRICS=should lose" });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("opus_lyrics.opus", bytes).empty());
            expected.push_back(ExpectedTrack { "opus_lyrics.opus", "OPUS 歌词\r\n第二行" });
        }
        {
            const std::vector<char> bytes = makeOpus({ "UNSYNCEDLYRICS=UNSYNCED opus" });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("opus_unsynced.opus", bytes).empty());
            expected.push_back(ExpectedTrack { "opus_unsynced.opus", "UNSYNCED opus" });
        }
        {
            const std::vector<char> bytes
                = makeOpus({ "LYRICS= \r\n\t", "UNSYNCEDLYRICS=after blank" });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("opus_blank_fallback.opus", bytes).empty());
            expected.push_back(ExpectedTrack { "opus_blank_fallback.opus", "after blank" });
        }
        {
            const std::vector<char> bytes
                = makeOpus({ "LYRICS-eng=lang lose", "lyrics-eng=lang lose", "CUSTOM=ignored" });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("opus_ignore.opus", bytes).empty());
            expected.push_back(ExpectedTrack { "opus_ignore.opus", "" });
        }
        {
            REQUIRE(!temp.write("opus_none.opus", source).empty());
            expected.push_back(ExpectedTrack { "opus_none.opus", "" });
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

    TEST_CASE("UI-LYR11 P2 aiff/aif ID3 chunk USLT lyrics are readable per track "
              "through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11p2_aiff");
        std::vector<ExpectedTrack> expected;
        const std::vector<char> comm = aiffCommPayload(1, 800, 16, 8000);
        const std::vector<char> ssnd = aiffSsndPayload(800, 1);
        typedef std::pair<std::string, std::vector<char>> Chunk;

        {
            const std::vector<char> bytes = buildAiffWithChunks(
                { Chunk("COMM", comm), Chunk("SSND", ssnd),
                  Chunk("ID3 ", makeId3ChunkWithUslt("", "AIFF 歌词\r\n第二行")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("aiff_id3.aiff", bytes).empty());
            expected.push_back(ExpectedTrack { "aiff_id3.aiff", "AIFF 歌词\r\n第二行" });
        }
        {
            // 与 mp3 同一份 USLT 选帧：空描述档内按帧序，首条非空白胜出。
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            frames.push_back(
                std::make_pair(std::string("USLT"), makeUsltUtf8("desc", "non-empty loses")));
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", " \n\t")));
            frames.push_back(std::make_pair(std::string("USLT"), makeUsltUtf8("", "AIF 优先")));
            const std::vector<char> bytes = buildAiffWithChunks(
                { Chunk("COMM", comm), Chunk("ID3 ", makeId3ChunkPayload(frames, false)),
                  Chunk("SSND", ssnd) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("aif_id3_priority.aif", bytes).empty());
            expected.push_back(ExpectedTrack { "aif_id3_priority.aif", "AIF 优先" });
        }
        {
            // 奇数长度的 ID3 chunk 在 COMM 之前：chunk 尾要吃掉 1 字节 padding 才能找到 COMM。
            const std::vector<char> bytes = buildAiffWithChunks(
                { Chunk("ID3 ", makeId3ChunkWithUslt("", "AIFF 奇数长度", true)),
                  Chunk("COMM", comm), Chunk("SSND", ssnd) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("aiff_odd_id3_first.aiff", bytes).empty());
            expected.push_back(ExpectedTrack { "aiff_odd_id3_first.aiff", "AIFF 奇数长度" });
        }
        {
            const std::vector<char> oddUnknown(5, 'Z');
            const std::vector<char> bytes = buildAiffWithChunks(
                { Chunk("COMM", comm), Chunk("FLLR", oddUnknown),
                  Chunk("ID3 ", makeId3ChunkWithUslt("", "FLLR padding 之后")),
                  Chunk("SSND", ssnd) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("aiff_odd_unknown_then_id3.aiff", bytes).empty());
            expected.push_back(
                ExpectedTrack { "aiff_odd_unknown_then_id3.aiff", "FLLR padding 之后" });
        }
        {
            std::vector<char> text       = { static_cast<char>(0xFF), static_cast<char>(0xFE) };
            const std::vector<char> body = utf16LeAscii("AIFF UTF16");
            text.insert(text.end(), body.begin(), body.end());
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            frames.push_back(std::make_pair(std::string("USLT"),
                                            makeUslt(0x01, "eng", std::vector<char>(), text)));
            const std::vector<char> bytes = buildAiffWithChunks(
                { Chunk("COMM", comm), Chunk("ID3 ", makeId3ChunkPayload(frames, false)),
                  Chunk("SSND", ssnd) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("aiff_id3_utf16.aiff", bytes).empty());
            expected.push_back(ExpectedTrack { "aiff_id3_utf16.aiff", "AIFF UTF16" });
        }
        {
            // 坏 ID3 chunk（不是 ID3 头）：只丢歌词，不影响探测。
            const std::vector<char> bad(14, 'x');
            const std::vector<char> bytes = buildAiffWithChunks(
                { Chunk("COMM", comm), Chunk("ID3 ", bad), Chunk("SSND", ssnd) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("aiff_id3_malformed.aiff", bytes).empty());
            expected.push_back(ExpectedTrack { "aiff_id3_malformed.aiff", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            const std::vector<char> malformed = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            frames.push_back(std::make_pair(std::string("USLT"), malformed));
            const std::vector<char> bytes = buildAiffWithChunks(
                { Chunk("COMM", comm), Chunk("ID3 ", makeId3ChunkPayload(frames, false)),
                  Chunk("SSND", ssnd) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("aiff_id3_reject.aiff", bytes).empty());
            expected.push_back(ExpectedTrack { "aiff_id3_reject.aiff", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            frames.push_back(
                std::make_pair(std::string("USLT"),
                               makeUsltUtf8("", std::string(lyrics_tag::kMaxRawBytes + 1, 'a'))));
            const std::vector<char> bytes = buildAiffWithChunks(
                { Chunk("COMM", comm), Chunk("ID3 ", makeId3ChunkPayload(frames, false)),
                  Chunk("SSND", ssnd) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("aiff_id3_oversize.aiff", bytes).empty());
            expected.push_back(ExpectedTrack { "aiff_id3_oversize.aiff", "" });
        }
        {
            const std::vector<char> bytes
                = buildAiffWithChunks({ Chunk("COMM", comm), Chunk("SSND", ssnd) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("aiff_control_no_id3.aif", bytes).empty());
            expected.push_back(ExpectedTrack { "aiff_control_no_id3.aif", "" });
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

    TEST_CASE("UI-LYR11 P2 wav id3/ID3 chunk USLT lyrics are readable per track "
              "through Player::trackLyrics")
    {
        TempMediaDir temp("lyr11p2_wav");
        std::vector<ExpectedTrack> expected;
        const std::vector<char> fmt = wavFmtPayload(1, 8000, 16);
        const std::vector<char> pcm = wavPcmSamples(800, 1, 16);
        typedef std::pair<std::string, std::vector<char>> Chunk;

        {
            const std::vector<char> bytes = buildWavWithChunks(
                { Chunk("fmt ", fmt), Chunk("data", pcm),
                  Chunk("ID3 ", makeId3ChunkWithUslt("", "WAV 歌词\r\n第二行")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wav_id3_after_data.wav", bytes).empty());
            expected.push_back(ExpectedTrack { "wav_id3_after_data.wav", "WAV 歌词\r\n第二行" });
        }
        {
            const std::vector<char> bytes = buildWavWithChunks(
                { Chunk("fmt ", fmt), Chunk("data", pcm),
                  Chunk("id3 ", makeId3ChunkWithUslt("", "wav lowercase id3")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wav_id3_lowercase.wav", bytes).empty());
            expected.push_back(ExpectedTrack { "wav_id3_lowercase.wav", "wav lowercase id3" });
        }
        {
            const std::vector<char> bytes = buildWavWithChunks(
                { Chunk("fmt ", fmt),
                  Chunk("ID3 ", makeEvenId3Chunk(makeId3ChunkWithUslt("", "WAV 前置 ID3"))),
                  Chunk("data", pcm) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wav_id3_before_data.wav", bytes).empty());
            expected.push_back(ExpectedTrack { "wav_id3_before_data.wav", "WAV 前置 ID3" });
        }
        {
            // 奇数长度的 data（8-bit 801 帧）后有 1 字节 padding，再跟 ID3 chunk。
            const std::vector<char> fmt8 = wavFmtPayload(1, 8000, 8);
            const std::vector<char> pcm8 = wavPcmSamples(801, 1, 8);
            const std::vector<char> bytes
                = buildWavWithChunks({ Chunk("fmt ", fmt8), Chunk("data", pcm8),
                                       Chunk("ID3 ", makeId3ChunkWithUslt("", "奇数 data 后")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wav_odd_data_pad.wav", bytes).empty());
            expected.push_back(ExpectedTrack { "wav_odd_data_pad.wav", "奇数 data 后" });
        }
        {
            // data 之后的未知奇数块同样带 1 字节 padding，尾部扫描要跳过它才找到 ID3。
            const std::vector<char> oddChunk(5, 'q');
            const std::vector<char> bytes = buildWavWithChunks(
                { Chunk("fmt ", fmt), Chunk("data", pcm), Chunk("FLLR", oddChunk),
                  Chunk("ID3 ", makeId3ChunkWithUslt("", "奇数块 padding 之后")) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wav_odd_chunk_between.wav", bytes).empty());
            expected.push_back(
                ExpectedTrack { "wav_odd_chunk_between.wav", "奇数块 padding 之后" });
        }
        {
            const std::vector<char> bytes = buildWavWithChunks(
                { Chunk("fmt ", fmt), Chunk("data", pcm),
                  Chunk("ID3 ", makeId3ChunkWithUslt("", "奇数 ID3 尾部", true)) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wav_odd_id3_tail.wav", bytes).empty());
            expected.push_back(ExpectedTrack { "wav_odd_id3_tail.wav", "奇数 ID3 尾部" });
        }
        {
            // 合法无 ID3 对照：逐字段与既有 WAV 解析一致（init OK、spec / 可播样本不变）。
            const std::vector<char> bytes
                = buildWavWithChunks({ Chunk("fmt ", fmt), Chunk("data", pcm) });
            REQUIRE(!bytes.empty());
            const std::string path = temp.write("wav_control_no_id3.wav", bytes);
            REQUIRE(!path.empty());
            expected.push_back(ExpectedTrack { "wav_control_no_id3.wav", "" });
            FileSource source(path.c_str());
            REQUIRE(source.initCheck() == sdk_utils::OK);
            WAVExtractor extractor(&source);
            CHECK(extractor.initCheck() == sdk_utils::OK);
            const AudioSpec spec = extractor.getAudioSpec();
            CHECK(spec.sampleRate == 8000);
            CHECK(spec.numChannel == 1);
            CHECK(spec.samples == 800u);
            CHECK(spec.durationMs == 100u);
            CHECK(extractor.getLyrics().empty());
        }
        {
            // data 之后的尾部只剩 5 字节（不足一个 chunk 头）：尾部扫描静默停止，data 结果不变。
            std::vector<char> bytes
                = buildWavWithChunks({ Chunk("fmt ", fmt), Chunk("data", pcm) });
            REQUIRE(!bytes.empty());
            appendString(bytes, "junk!");
            writeU32Le(bytes, 4, static_cast<uint32_t>(bytes.size() - 8));
            REQUIRE(!temp.write("wav_tail_garbage.wav", bytes).empty());
            expected.push_back(ExpectedTrack { "wav_tail_garbage.wav", "" });
        }
        {
            // 坏 ID3 chunk（不是 ID3 头）：只丢歌词，不影响探测。
            const std::vector<char> bad(14, 'x');
            const std::vector<char> bytes = buildWavWithChunks(
                { Chunk("fmt ", fmt), Chunk("data", pcm), Chunk("id3 ", bad) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wav_id3_malformed.wav", bytes).empty());
            expected.push_back(ExpectedTrack { "wav_id3_malformed.wav", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            const std::vector<char> malformed = { 0x03, 'e', 'n', 'g', 'x', 'y' };
            frames.push_back(std::make_pair(std::string("USLT"), malformed));
            const std::vector<char> bytes
                = buildWavWithChunks({ Chunk("fmt ", fmt), Chunk("data", pcm),
                                       Chunk("ID3 ", makeId3ChunkPayload(frames, false)) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wav_id3_reject.wav", bytes).empty());
            expected.push_back(ExpectedTrack { "wav_id3_reject.wav", "" });
        }
        {
            std::vector<std::pair<std::string, std::vector<char>>> frames;
            frames.push_back(
                std::make_pair(std::string("USLT"),
                               makeUsltUtf8("", std::string(lyrics_tag::kMaxRawBytes + 1, 'a'))));
            const std::vector<char> bytes
                = buildWavWithChunks({ Chunk("fmt ", fmt), Chunk("data", pcm),
                                       Chunk("ID3 ", makeId3ChunkPayload(frames, false)) });
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write("wav_id3_oversize.wav", bytes).empty());
            expected.push_back(ExpectedTrack { "wav_id3_oversize.wav", "" });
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

    TEST_CASE("UI-LYR11 P2 http URL embedded lyrics stay empty")
    {
        TempMediaDir temp("lyr11p2_http");
        const std::vector<char> fmt      = wavFmtPayload(1, 8000, 16);
        const std::vector<char> pcm      = wavPcmSamples(800, 1, 16);
        const std::vector<char> wavBytes = buildWavWithChunks(
            { std::make_pair(std::string("fmt "), fmt), std::make_pair(std::string("data"), pcm),
              std::make_pair(std::string("ID3 "), makeId3ChunkWithUslt("", "HTTP 歌词")) });
        REQUIRE(!wavBytes.empty());
        REQUIRE(!temp.write("local.wav", wavBytes).empty());

        {
            // 对照：同一份字节走本地文件探测时内嵌歌词可读。
            MockPlayerCallbacks callback;
            soundbridge::PlayerConfig config;
            config.logDirectory = "./log";
            soundbridge::Player player(&callback, config);
            player.addMusicDirectory(temp.dir());
            REQUIRE_MESSAGE(waitForScannedTracks(player, callback, 1), "scan timeout");
            CHECK(callback.error_count.load() == 0);
            CHECK(player.trackLyrics(0) == "HTTP 歌词");
        }

        const std::vector<uint8_t> serverBytes(wavBytes.begin(), wavBytes.end());
        sb_httpmock::MockHttpServer server(serverBytes);
        REQUIRE(server.port() > 0);
        const std::string url = server.url("/lyrics.wav");

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);
        player.addTrack(url);
        REQUIRE_MESSAGE(waitForScannedTracks(player, callback, 1), "scan timeout");
        CHECK(callback.error_count.load() == 0);
        CHECK(player.trackCount() == 1);
        CHECK(player.trackLyrics(0).empty());
        CHECK(player.trackDuration(0) > 0);
    }

    TEST_CASE("UI-LYR11 P2 shared MKVExtractor w64/au/nsp/amr containers stay empty")
    {
        TempMediaDir temp("lyr11p2_mkv_others");
        std::vector<ExpectedTrack> expected;
        const std::pair<const char *, const char *> fixtures[] = {
            { "music-w64.w64", "w64_none.w64" },
            { "music-au.au", "au_none.au" },
            { "music-nsp.nsp", "nsp_none.nsp" },
            { "music-amr.amr", "amr_none.amr" },
        };
        for (size_t i = 0; i < sizeof(fixtures) / sizeof(fixtures[0]); ++i) {
            const std::vector<char> bytes = readWhole(mediaPath(fixtures[i].first));
            REQUIRE(!bytes.empty());
            REQUIRE(!temp.write(fixtures[i].second, bytes).empty());
            expected.push_back(ExpectedTrack { fixtures[i].second, "" });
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
