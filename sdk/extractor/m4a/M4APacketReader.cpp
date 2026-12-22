#include "M4APacketReader.h"
#include "LyricsTag.hpp"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

extern "C" {
#include "libavformat/avformat.h"
#include "libavutil/avutil.h"
#include "libavutil/rational.h"
}

namespace {
// —— MP4 box 定向读取（`©lyr` 原始 payload）——
// avformat 的 `av_dict_set` 会把 `ilst` data 原样当 C 字符串复制，首个 NUL 即截断，
// 无法还原 type 2 UTF-16 等未转码字节的真实长度；这里从数据源有界解析 box 取原始
// payload 与真实长度，交共享归一（内部 NUL 判 encoding）。所有步进都被父级边界约束。
struct Mp4Box {
    char type[4];
    uint64_t payloadOffset;
    uint64_t payloadSize;
    uint64_t nextOffset;
};

bool boxTypeIs(const Mp4Box &box, const char type[4])
{
    return std::memcmp(box.type, type, 4) == 0;
}

bool nextBoxInRange(DataSourceBase *source, uint64_t fileSize, uint64_t &cursor, uint64_t end,
                    Mp4Box &out)
{
    if (source == nullptr || cursor >= end) {
        return false;
    }
    if (end > fileSize || end - cursor < 8) {
        cursor = end;
        return false;
    }
    uint8_t header[8];
    if (source->readAt(static_cast<off64_t>(cursor), header, sizeof(header))
        != static_cast<ssize_t>(sizeof(header))) {
        cursor = end;
        return false;
    }
    uint64_t boxSize = (static_cast<uint64_t>(header[0]) << 24)
        | (static_cast<uint64_t>(header[1]) << 16) | (static_cast<uint64_t>(header[2]) << 8)
        | static_cast<uint64_t>(header[3]);
    std::memcpy(out.type, header + 4, 4);
    uint64_t headerSize = 8;
    if (boxSize == 1) {
        // 64-bit largesize：紧跟 8 字节大端长度。
        if (end - cursor < 16) {
            cursor = end;
            return false;
        }
        uint8_t large[8];
        if (source->readAt(static_cast<off64_t>(cursor + 8), large, sizeof(large))
            != static_cast<ssize_t>(sizeof(large))) {
            cursor = end;
            return false;
        }
        boxSize = 0;
        for (int i = 0; i < 8; ++i) {
            boxSize = (boxSize << 8) | static_cast<uint64_t>(large[i]);
        }
        headerSize = 16;
        if (boxSize < headerSize) {
            cursor = end;
            return false;
        }
    } else if (boxSize == 0) {
        // size==0：延伸到父级末尾。
        boxSize = end - cursor;
    } else if (boxSize < 8) {
        cursor = end;
        return false;
    }
    if (boxSize > end - cursor) {
        cursor = end;
        return false;
    }
    out.payloadOffset = cursor + headerSize;
    out.payloadSize   = boxSize - headerSize;
    out.nextOffset    = cursor + boxSize;
    cursor            = out.nextOffset;
    return true;
}

bool findChildBox(DataSourceBase *source, uint64_t fileSize, uint64_t begin, uint64_t end,
                  const char type[4], Mp4Box &out)
{
    uint64_t cursor = begin;
    Mp4Box box;
    while (nextBoxInRange(source, fileSize, cursor, end, box)) {
        if (boxTypeIs(box, type)) {
            out = box;
            return true;
        }
    }
    return false;
}

bool findIlstInMeta(DataSourceBase *source, uint64_t fileSize, const Mp4Box &meta, Mp4Box &ilst)
{
    const uint64_t end = meta.payloadOffset + meta.payloadSize;
    // meta 是 FullBox：先跳过 4 字节 version/flags；若该处首子 box 不合法再容错不跳。
    if (meta.payloadSize >= 4
        && findChildBox(source, fileSize, meta.payloadOffset + 4, end, "ilst", ilst)) {
        return true;
    }
    return findChildBox(source, fileSize, meta.payloadOffset, end, "ilst", ilst);
}

bool findLyricsDataPayload(DataSourceBase *source, uint64_t fileSize, uint64_t &payloadOffset,
                           uint64_t &payloadSize)
{
    const char kLyricsType[4] = { static_cast<char>(0xA9), 'l', 'y', 'r' };
    bool found                = false;
    uint64_t topCursor        = 0;
    Mp4Box top;
    while (nextBoxInRange(source, fileSize, topCursor, fileSize, top)) {
        if (!boxTypeIs(top, "moov")) {
            continue;
        }
        const uint64_t moovEnd = top.payloadOffset + top.payloadSize;
        uint64_t udtaCursor    = top.payloadOffset;
        Mp4Box udta;
        while (nextBoxInRange(source, fileSize, udtaCursor, moovEnd, udta)) {
            if (!boxTypeIs(udta, "udta")) {
                continue;
            }
            const uint64_t udtaEnd = udta.payloadOffset + udta.payloadSize;
            uint64_t metaCursor    = udta.payloadOffset;
            Mp4Box meta;
            while (nextBoxInRange(source, fileSize, metaCursor, udtaEnd, meta)) {
                if (!boxTypeIs(meta, "meta")) {
                    continue;
                }
                Mp4Box ilst;
                if (!findIlstInMeta(source, fileSize, meta, ilst)) {
                    continue;
                }
                const uint64_t ilstEnd = ilst.payloadOffset + ilst.payloadSize;
                uint64_t itemCursor    = ilst.payloadOffset;
                Mp4Box item;
                while (nextBoxInRange(source, fileSize, itemCursor, ilstEnd, item)) {
                    if (!boxTypeIs(item, kLyricsType)) {
                        continue;
                    }
                    // 多个 ©lyr 时 FFmpeg 字典后写覆盖（last-wins）：取最后一个 ©lyr 的
                    // 第一个 data 作为候选（该项无合法 data 时不回看更早的 ©lyr）。
                    found                  = false;
                    const uint64_t itemEnd = item.payloadOffset + item.payloadSize;
                    uint64_t dataCursor    = item.payloadOffset;
                    Mp4Box data;
                    while (nextBoxInRange(source, fileSize, dataCursor, itemEnd, data)) {
                        if (!boxTypeIs(data, "data")) {
                            continue;
                        }
                        // iTunes data atom 头 16 字节：size(4) + 'data'(4) + type(4) +
                        // locale(4)；box 头已吃掉 8 字节，payload 再跳过 type/locale 8 字节。
                        if (data.payloadSize >= 8) {
                            payloadOffset = data.payloadOffset + 8;
                            payloadSize   = data.payloadSize - 8;
                            found         = true;
                        }
                        break;
                    }
                }
            }
        }
    }
    return found;
}
} // namespace

M4APacketReader::M4APacketReader(DataSourceBase *source, int64_t fileSize)
    : AvformatPacketReader(source, fileSize)
    , m_useAdts(false)
    , m_adtsProfile(1)
    , m_adtsSampleRateIndex(0)
    , m_adtsChannelConfig(0)
{
}

M4APacketReader::~M4APacketReader() { }

void M4APacketReader::collectLyrics(lyrics_tag::Collector &collector) const
{
    DataSourceBase *source = dataSource();
    if (source != nullptr && dataSize() > 0) {
        uint64_t payloadOffset = 0;
        uint64_t payloadSize   = 0;
        if (findLyricsDataPayload(source, static_cast<uint64_t>(dataSize()), payloadOffset,
                                  payloadSize)) {
            // 超限值不读入 / 不分配：按真实长度记 oversize（原始 > 256 KiB 口径）。
            if (payloadSize > lyrics_tag::kMaxRawBytes) {
                lyrics_tag::Candidate candidate;
                candidate.normalized.reason = lyrics_tag::Reason::Oversize;
                candidate.rawBytes          = static_cast<size_t>(std::min<uint64_t>(
                    payloadSize, static_cast<uint64_t>(SIZE_MAX)));
                collector.consider(candidate);
                return;
            }
            std::string raw(static_cast<size_t>(payloadSize), '\0');
            if (payloadSize == 0
                || source->readAt(static_cast<off64_t>(payloadOffset), &raw[0], raw.size())
                    == static_cast<ssize_t>(raw.size())) {
                lyrics_tag::considerUtf8Value(collector, payloadSize == 0 ? "" : raw.data(),
                                              raw.size());
                return;
            }
        }
    }
    // 直接解析完全找不到 ©lyr（如非标准布局）时才回退 avformat 字典键 `lyrics`
    // （FFmpeg mov demuxer 把 `ilst` 的 `©lyr` 落到该键；av_dict_get 默认大小写不敏感，
    // 只取基础键、不按语言后缀挑选，#656 §4）。标准布局必须以直接解析为准。
    if (m_fmt == nullptr || m_fmt->metadata == nullptr) {
        return;
    }
    const AVDictionaryEntry *entry = av_dict_get(m_fmt->metadata, "lyrics", nullptr, 0);
    if (entry != nullptr && entry->value != nullptr) {
        lyrics_tag::considerUtf8Value(collector, entry->value, std::strlen(entry->value));
    }
}

void M4APacketReader::onOpened()
{
    prepareAdts();
}

AudioBuffer::AudioBufferPtr M4APacketReader::deliverCurrentPacket()
{
    if (!m_useAdts) {
        return AvformatPacketReader::deliverCurrentPacket();
    }
    const size_t payload = static_cast<size_t>(m_pkt->size);
    const size_t prefix  = 7u;
    AudioBuffer::AudioBufferPtr out
        = std::make_shared<AudioBuffer>(payload + prefix);
    uint8_t adts[7];
    buildAdtsHeader(adts, m_adtsProfile, m_adtsSampleRateIndex, m_adtsChannelConfig,
                    static_cast<int>(payload + prefix));
    std::memcpy(out->data(), adts, sizeof(adts));
    std::memcpy(out->data() + prefix, m_pkt->data, payload);
    return out;
}

int M4APacketReader::sampleRateToIndex(int sampleRate)
{
    static const int kSampleRates[] = { 96000, 88200, 64000, 48000, 44100, 32000, 24000,
                                        22050, 16000, 12000, 11025, 8000,  7350 };
    for (int i = 0; i < (int)(sizeof(kSampleRates) / sizeof(kSampleRates[0])); ++i) {
        if (kSampleRates[i] == sampleRate) {
            return i;
        }
    }
    return -1;
}

bool M4APacketReader::parseAudioSpecificConfig(const uint8_t *data, int size,
                                               int &audioObjectType, int &sampleRateIndex,
                                               int &channelConfig)
{
    if (!data || size < 2) {
        return false;
    }
    int bitpos   = 0;
    auto getBits = [&](int n) -> int {
        int out = 0;
        for (int i = 0; i < n; ++i) {
            int byte = (bitpos >> 3);
            int bit  = 7 - (bitpos & 7);
            if (byte >= size) {
                return -1;
            }
            out = (out << 1) | ((data[byte] >> bit) & 1);
            bitpos++;
        }
        return out;
    };

    int aot = getBits(5);
    if (aot < 0) {
        return false;
    }
    if (aot == 31) {
        int ext = getBits(6);
        if (ext < 0) {
            return false;
        }
        aot = 32 + ext;
    }
    int srIndex = getBits(4);
    if (srIndex < 0) {
        return false;
    }
    if (srIndex == 0x0F) {
        int sr = getBits(24);
        if (sr < 0) {
            return false;
        }
        srIndex = sampleRateToIndex(sr);
    }
    int ch = getBits(4);
    if (ch < 0) {
        return false;
    }

    audioObjectType = aot;
    sampleRateIndex = srIndex;
    channelConfig   = ch;
    return true;
}

void M4APacketReader::buildAdtsHeader(uint8_t *out, int profile, int sampleRateIndex,
                                      int channelConfig, int frameLen)
{
    if (profile < 0) {
        profile = 1;
    }
    out[0] = 0xFF;
    out[1] = 0xF1;
    out[2] = (uint8_t)(((profile & 0x03) << 6) | ((sampleRateIndex & 0x0F) << 2)
                       | ((channelConfig >> 2) & 0x01));
    out[3] = (uint8_t)(((channelConfig & 0x03) << 6) | ((frameLen >> 11) & 0x03));
    out[4] = (uint8_t)((frameLen >> 3) & 0xFF);
    out[5] = (uint8_t)(((frameLen & 0x07) << 5) | 0x1F);
    out[6] = 0xFC;
}

void M4APacketReader::prepareAdts()
{
    m_useAdts              = false;
    m_adtsProfile          = 1;
    m_adtsSampleRateIndex  = 0;
    m_adtsChannelConfig    = 0;
    if (m_fmt == nullptr || m_audioIndex < 0
        || m_audioIndex >= static_cast<int>(m_fmt->nb_streams)) {
        return;
    }
    AVStream *audioStream = m_fmt->streams[m_audioIndex];
    if (audioStream == nullptr || audioStream->codecpar == nullptr) {
        return;
    }
    AVCodecParameters *par = audioStream->codecpar;
    if (par->codec_id != AV_CODEC_ID_AAC) {
        return; // ALAC 没有 parser，边界由提取器直接给，不做 ADTS 包装
    }

    int aot     = 2;
    int srIndex = sampleRateToIndex(par->sample_rate);
    int chCfg   = par->channels;
    if (par->extradata != nullptr && par->extradata_size > 0) {
        int paot = 0, psr = -1, pch = 0;
        if (parseAudioSpecificConfig(par->extradata, par->extradata_size, paot, psr, pch)) {
            aot = paot;
            if (psr >= 0) {
                srIndex = psr;
            }
            if (pch > 0) {
                chCfg = pch;
            }
        }
    }
    if (srIndex < 0) {
        return;
    }

    m_useAdts             = true;
    int profile           = aot - 1;
    if (aot == 5 || aot == 29) {
        profile = 1;
    }
    m_adtsProfile         = profile;
    m_adtsSampleRateIndex = srIndex;
    m_adtsChannelConfig   = chCfg;
}
