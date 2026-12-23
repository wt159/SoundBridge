#include "FormatMagic.h"
#include "ExtractorHelper.hpp"
#include <cstring>

namespace format_magic {

namespace {

    bool sniffWav(DataSourceBase *source)
    {
        uint8_t buf[12] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        return std::memcmp(buf, "RIFF", 4) == 0 && std::memcmp(buf + 8, "WAVE", 4) == 0;
    }

    bool sniffAiff(DataSourceBase *source)
    {
        uint8_t buf[12] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        if (std::memcmp(buf, "FORM", 4) != 0) {
            return false;
        }
        return std::memcmp(buf + 8, "AIFF", 4) == 0 || std::memcmp(buf + 8, "AIFC", 4) == 0;
    }

    bool sniffFlac(DataSourceBase *source)
    {
        uint8_t buf[4] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        return std::memcmp(buf, "fLaC", 4) == 0;
    }

    bool sniffOgg(DataSourceBase *source)
    {
        uint8_t buf[4] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        return std::memcmp(buf, "OggS", 4) == 0;
    }

    bool sniffMp3(DataSourceBase *source)
    {
        uint8_t buf[3] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        if (std::memcmp(buf, "ID3", 3) == 0) {
            return true;
        }
        // MPEG 音频帧同步 + layer 位非 00（layer 位 00 留给 ADTS）。
        return buf[0] == 0xFF && (buf[1] & 0xE0) == 0xE0 && (buf[1] & 0x06) != 0;
    }

    bool sniffApe(DataSourceBase *source)
    {
        uint8_t buf[4] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        return std::memcmp(buf, "MAC ", 4) == 0;
    }

    bool sniffMkv(DataSourceBase *source)
    {
        uint8_t buf[4] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        // EBML header: 1A 45 DF A3
        return buf[0] == 0x1A && buf[1] == 0x45 && buf[2] == 0xDF && buf[3] == 0xA3;
    }

    bool sniffAac(DataSourceBase *source)
    {
        uint8_t probe[10] = { 0 };
        off64_t fileSize  = 0;
        off64_t offset    = 0;
        if (source != nullptr && source->getSize(&fileSize) == sdk_utils::OK && fileSize >= 10
            && source->readAt(0, probe, 10) == 10) {
            offset = static_cast<off64_t>(id3PrefixSize(probe, static_cast<size_t>(fileSize)));
        }
        uint8_t buf[4] = { 0 };
        if (!readHeader(source, offset, buf, sizeof(buf))) {
            return false;
        }
        if (std::memcmp(buf, "ADIF", 4) == 0) {
            return true;
        }
        // ADTS：12-bit 同步 + layer 位固定 00（0xF6 掩码忽略 ID / protection 位）。
        return buf[0] == 0xFF && (buf[1] & 0xF6) == 0xF0;
    }

    bool sniffAsf(DataSourceBase *source)
    {
        uint8_t buf[16] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        const uint8_t asfGuid[16] = { 0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11,
                                      0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C };
        return std::memcmp(buf, asfGuid, sizeof(asfGuid)) == 0;
    }

    bool sniffM4a(DataSourceBase *source)
    {
        uint8_t buf[12] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        return std::memcmp(buf + 4, "ftyp", 4) == 0;
    }

    bool sniffAmr(DataSourceBase *source)
    {
        uint8_t buf[5] = { 0 };
        if (!readHeader(source, buf, sizeof(buf))) {
            return false;
        }
        return std::memcmp(buf, "#!AMR", 5) == 0;
    }

    struct MagicRule {
        const char *extension;
        bool (*matches)(DataSourceBase *);
    };

    // 顺序 = 魔数回退的规范优先级（原 sniffExtensionByMagic 的分支顺序）。
    const MagicRule kRules[] = {
        { ".wav", sniffWav }, { ".aiff", sniffAiff }, { ".flac", sniffFlac }, { ".ogg", sniffOgg },
        { ".mp3", sniffMp3 }, { ".ape", sniffApe },   { ".mkv", sniffMkv },   { ".aac", sniffAac },
        { ".asf", sniffAsf }, { ".m4a", sniffM4a },   { ".amr", sniffAmr },
    };

} // namespace

size_t id3PrefixSize(const uint8_t *data, size_t size)
{
    if (data == nullptr || size < 10 || std::memcmp(data, "ID3", 3) != 0) {
        return 0;
    }
    const size_t tagSize = ((data[6] & 0x7f) << 21) | ((data[7] & 0x7f) << 14)
        | ((data[8] & 0x7f) << 7) | (data[9] & 0x7f);
    const size_t prefix = tagSize + 10;
    return (prefix > size) ? 10 : prefix;
}

std::string sniffExtensionByMagic(DataSourceBase *source)
{
    if (source == nullptr) {
        return std::string();
    }
    for (const MagicRule &rule : kRules) {
        if (rule.matches(source)) {
            return std::string(rule.extension);
        }
    }
    return std::string();
}

bool matchesMagic(DataSourceBase *source, const char *extension)
{
    if (source == nullptr || extension == nullptr) {
        return false;
    }
    for (const MagicRule &rule : kRules) {
        if (std::strcmp(rule.extension, extension) == 0) {
            return rule.matches(source);
        }
    }
    return false;
}

} // namespace format_magic
