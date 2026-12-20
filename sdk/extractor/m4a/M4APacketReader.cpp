#include "M4APacketReader.h"
#include "LyricsTag.hpp"
#include "LogWrapper.h"
#include "AbortInterrupt.hpp"
#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstring>
#include <string>

extern "C" {
#include "libavformat/avformat.h"
#include "libavutil/avutil.h"
#include "libavutil/rational.h"
}

#define LOG_TAG "M4APacketReader"

namespace {
// AVIO 缓冲：判据公式里的固定项（64 KB），与素材时长无关。
const int kIoBufferSize = 64 * 1024;

// 饱和加法：SEEK_CUR / SEEK_END 的 int64_t 偏移累加不得有符号溢出（UB）。
int64_t saturatingAdd(int64_t a, int64_t b)
{
    if (b > 0 && a > INT64_MAX - b) return INT64_MAX;
    if (b < 0 && a < INT64_MIN - b) return INT64_MIN;
    return a + b;
}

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

M4AStreamInfo::M4AStreamInfo()
    : codecId(0)
    , sampleRate(0)
    , channels(0)
    , bitsPerCodedSample(0)
    , bitsPerRawSample(0)
    , bitRate(0)
    , blockAlign(0)
    , timeBaseMs(0.0)
    , extradata()
{
}

M4APacketReader::M4APacketReader(DataSourceBase *source, int64_t fileSize)
    : m_ioData()
    , m_fmt(nullptr)
    , m_avio(nullptr)
    , m_pkt(nullptr)
    , m_audioIndex(-1)
    , m_lastPacketDuration(0)
    , m_boundaryMicros(0)
    , m_useAdts(false)
    , m_adtsProfile(1)
    , m_adtsSampleRateIndex(0)
    , m_adtsChannelConfig(0)
{
    m_ioData.source = source;
    m_ioData.pos    = 0;
    m_ioData.size   = static_cast<int64_t>(fileSize);
}

M4APacketReader::~M4APacketReader()
{
    close();
}

int M4APacketReader::avioRead(void *opaque, uint8_t *buf, int buf_size)
{
    if (!opaque || !buf || buf_size <= 0) {
        return AVERROR_EOF;
    }
    AvioData *ctx = reinterpret_cast<AvioData *>(opaque);
    if (!ctx->source) {
        return AVERROR_EOF;
    }
    // P1：自定义 AVIO 的 read_packet 阻塞点。只认 m_abortDecode，
    // 绝不复用 cancelRequested()（含 seek 槽会误中断合法 seek）。
    if (sbAbortRequested(ctx->source)) {
        return AVERROR_EXIT;
    }
    ssize_t n = ctx->source->readAt(ctx->pos, buf, static_cast<size_t>(buf_size));
    if (n <= 0) {
        return AVERROR_EOF;
    }
    ctx->pos += n;
    return static_cast<int>(n);
}

int64_t M4APacketReader::avioSeek(void *opaque, int64_t offset, int whence)
{
    if (!opaque) {
        return -1;
    }
    AvioData *ctx = reinterpret_cast<AvioData *>(opaque);
    if (!ctx->source) {
        return -1;
    }
    if (whence == AVSEEK_SIZE) {
        return ctx->size;
    }

    int64_t newPos = ctx->pos;
    switch (whence & ~AVSEEK_FORCE) {
    case SEEK_SET:
        newPos = offset;
        break;
    case SEEK_CUR:
        newPos = saturatingAdd(ctx->pos, offset);
        break;
    case SEEK_END:
        newPos = saturatingAdd(ctx->size, offset);
        break;
    default:
        return -1;
    }

    if (newPos < 0) {
        newPos = 0;
    }
    if (ctx->size >= 0 && newPos > ctx->size) {
        newPos = ctx->size;
    }
    ctx->pos = newPos;
    return ctx->pos;
}

bool M4APacketReader::open()
{
    if (m_fmt != nullptr) {
        return true;
    }
    if (m_ioData.source == nullptr || m_ioData.size <= 0) {
        return false;
    }
    m_ioData.pos         = 0;
    m_lastPacketDuration = 0;

    uint8_t *ioBuffer = static_cast<uint8_t *>(av_malloc(kIoBufferSize));
    if (!ioBuffer) {
        LOGE("av_malloc failed");
        return false;
    }

    m_avio = avio_alloc_context(ioBuffer, kIoBufferSize, 0, &m_ioData,
                                &M4APacketReader::avioRead, nullptr,
                                &M4APacketReader::avioSeek);
    if (!m_avio) {
        av_free(ioBuffer);
        LOGE("avio_alloc_context failed");
        return false;
    }

    m_fmt = avformat_alloc_context();
    if (!m_fmt) {
        avio_context_free(&m_avio);
        LOGE("avformat_alloc_context failed");
        return false;
    }
    m_fmt->pb     = m_avio;
    m_fmt->flags |= AVFMT_FLAG_CUSTOM_IO;

    // P1：让 FFmpeg 在 avformat_open_input / av_read_frame 的阻塞点也能看到同一取消信号。
    // opaque 直接挂 DataSourceBase*，不改 AvioData、不新增状态。
    m_fmt->interrupt_callback.callback = &sbAbortInterruptCallback;
    m_fmt->interrupt_callback.opaque   = m_ioData.source;

    int ret = avformat_open_input(&m_fmt, nullptr, nullptr, nullptr);
    if (ret < 0) {
        LOGW("avformat_open_input failed: %d", ret);
        // open_input 失败时自己释放了 m_fmt，把口径归一成 close() 能处理的状态。
        m_fmt = nullptr;
        avio_context_free(&m_avio);
        return false;
    }

    ret = avformat_find_stream_info(m_fmt, nullptr);
    if (ret < 0) {
        LOGW("avformat_find_stream_info failed: %d", ret);
        close();
        return false;
    }

    m_audioIndex = av_find_best_stream(m_fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (m_audioIndex < 0) {
        LOGW("no audio stream");
        close();
        return false;
    }

    m_pkt = av_packet_alloc();
    if (!m_pkt) {
        LOGE("av_packet_alloc failed");
        close();
        return false;
    }
    prepareAdts();
    return true;
}

void M4APacketReader::close()
{
    if (m_pkt != nullptr) {
        av_packet_free(&m_pkt);
    }
    if (m_fmt != nullptr) {
        avformat_close_input(&m_fmt);
    }
    if (m_avio != nullptr) {
        avio_context_free(&m_avio);
    }
    m_audioIndex = -1;
}

bool M4APacketReader::streamInfo(M4AStreamInfo &info) const
{
    if (m_fmt == nullptr || m_audioIndex < 0 || m_audioIndex >= static_cast<int>(m_fmt->nb_streams)) {
        return false;
    }
    AVStream *audioStream = m_fmt->streams[m_audioIndex];
    if (audioStream == nullptr || audioStream->codecpar == nullptr) {
        return false;
    }
    AVCodecParameters *par = audioStream->codecpar;
    info.codecId           = static_cast<int>(par->codec_id);
    info.sampleRate        = par->sample_rate;
    info.channels          = par->channels;
    info.bitsPerCodedSample = par->bits_per_coded_sample;
    info.bitsPerRawSample   = par->bits_per_raw_sample;
    info.bitRate            = static_cast<int>(par->bit_rate);
    info.blockAlign         = static_cast<int>(par->block_align);
    info.timeBaseMs         = av_q2d(audioStream->time_base) * 1000.0;
    info.extradata.clear();
    if (par->extradata != nullptr && par->extradata_size > 0) {
        info.extradata.assign(par->extradata, par->extradata + par->extradata_size);
    }
    return true;
}

void M4APacketReader::collectLyrics(lyrics_tag::Collector &collector) const
{
    DataSourceBase *source = m_ioData.source;
    if (source != nullptr && m_ioData.size > 0) {
        uint64_t payloadOffset = 0;
        uint64_t payloadSize   = 0;
        if (findLyricsDataPayload(source, static_cast<uint64_t>(m_ioData.size), payloadOffset,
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

bool M4APacketReader::nextPacket(AudioBuffer::AudioBufferPtr &packet)
{
    packet.reset();
    if (!isOpen() && !open()) {
        return false;
    }

    // 现场重算的 CPU 成本只记独立指标（规格第 5 节）：量的是 demux 把帧 / 块头
    // 解析成边界的那一段，不含下面的负载拷贝（拷贝由解码侧的 alloc/free 记账）。
    const std::chrono::steady_clock::time_point begin = std::chrono::steady_clock::now();
    int ret = 0;
    for (;;) {
        ret = av_read_frame(m_fmt, m_pkt);
        if (ret < 0) {
            break;
        }
        if (m_pkt->stream_index == m_audioIndex && m_pkt->size > 0) {
            break;
        }
        av_packet_unref(m_pkt);
    }
    const std::chrono::steady_clock::duration elapsed = std::chrono::steady_clock::now() - begin;
    m_boundaryMicros.fetch_add(static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count()));

    if (ret < 0) {
        // 包耗尽与坏数据都走到这里：可解性不在提取器判定（ADR 0002），
        // 交给播放期的「包耗尽 + EOS 汇总」兜底，能解多少播多少。
        return false;
    }

    m_lastPacketDuration = m_pkt->duration;
    const size_t payload = static_cast<size_t>(m_pkt->size);
    const size_t prefix  = m_useAdts ? 7u : 0u;
    AudioBuffer::AudioBufferPtr out
        = std::make_shared<AudioBuffer>(payload + prefix);
    if (m_useAdts) {
        uint8_t adts[7];
        buildAdtsHeader(adts, m_adtsProfile, m_adtsSampleRateIndex, m_adtsChannelConfig,
                        static_cast<int>(payload + prefix));
        std::memcpy(out->data(), adts, sizeof(adts));
    }
    std::memcpy(out->data() + prefix, m_pkt->data, payload);
    av_packet_unref(m_pkt);
    packet = out;
    return true;
}

bool M4APacketReader::seekTo(int64_t offset)
{
    // 顺序重放档（#49 第二档）只用到 0：整个 demux 关掉重开，等价于「从流头重新迭代」。
    // 任意偏移走 demux 的字节 seek，可用时不必自己维护一张 seek 表。
    close();
    if (!open()) {
        return false;
    }
    if (offset <= 0) {
        return true;
    }
    if (avformat_seek_file(m_fmt, -1, INT64_MIN, offset, INT64_MAX, AVSEEK_FLAG_BYTE) < 0) {
        LOGW("byte seek to %lld failed", static_cast<long long>(offset));
        return false;
    }
    avformat_flush(m_fmt);
    return true;
}

int64_t M4APacketReader::position() const
{
    if (m_fmt == nullptr || m_fmt->pb == nullptr) {
        return 0;
    }
    return static_cast<off64_t>(avio_tell(m_fmt->pb));
}

int64_t M4APacketReader::declaredDurationUs() const
{
    return m_fmt != nullptr ? m_fmt->duration : 0;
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
