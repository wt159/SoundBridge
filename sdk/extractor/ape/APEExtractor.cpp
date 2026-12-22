#include "APEExtractor.h"
#include "AvformatInitProbe.h"
#include "ByteUtils.h"
#include "ErrorUtils.h"
#include "FormatMagic.h"
#include "LogWrapper.h"
#include <climits>
#include <cstring>
#include <vector>
extern "C" {
#include "libavutil/avutil.h"
}

#define LOG_TAG "APEExtractor"

using namespace sdk_utils;

// APE version 3.98+ uses the descriptor/header layout we parse here.
static const uint16_t kApeMinVersion     = 3980;
// APE descriptor is 52 bytes for v3.98+.
static const size_t kApeDescriptorBytes  = 52;
// APE header is at least 24 bytes (fixed portion) and can include optional fields.
static const uint32_t kApeHeaderMinBytes = 24;
// Safety cap to avoid reading unreasonable header sizes from a corrupt file.
static const uint32_t kApeHeaderMaxBytes = 1024;

static bool parseApeHeader(DataSourceBase *source, int &sampleRate, int &channels,
                           int &bitsPerSample)
{
    uint8_t desc[kApeDescriptorBytes] = { 0 };
    if (!source || source->readAt(0, desc, sizeof(desc)) < static_cast<ssize_t>(sizeof(desc))) {
        return false;
    }
    if (memcmp(desc, "MAC ", 4) != 0) {
        return false;
    }

    uint16_t version = U16LE_AT(desc + 4);
    if (version < kApeMinVersion) {
        return false;
    }

    uint32_t descriptorBytes = U32LE_AT(desc + 8);
    uint32_t headerBytes     = U32LE_AT(desc + 12);
    if (descriptorBytes < sizeof(desc) || headerBytes < kApeHeaderMinBytes
        || headerBytes > kApeHeaderMaxBytes) {
        return false;
    }

    std::vector<uint8_t> header(headerBytes);
    if (source->readAt(descriptorBytes, header.data(), headerBytes)
        < static_cast<ssize_t>(headerBytes)) {
        return false;
    }

    uint16_t bits = U16LE_AT(header.data() + 16);
    uint16_t ch   = U16LE_AT(header.data() + 18);
    uint32_t sr   = U32LE_AT(header.data() + 20);

    if (bits > 0) {
        bitsPerSample = bits;
    }
    if (ch > 0) {
        channels = ch;
    }
    if (sr > 0) {
        sampleRate = static_cast<int>(sr);
    }
    return (bitsPerSample > 0 && channels > 0 && sampleRate > 0);
}

namespace {

// APE 的探测钩子：ffmpeg 对部分 ape 给不出完整 spec / 块对齐时退回手写 APE 头解析；
// 码率缺失时按容器声明时长与文件大小估算（必须在 demux 关闭前取声明时长）。
class ApeProbeHooks : public AvformatInitHooks {
public:
    bool repairSpec(DataSourceBase *source, AudioSpec &spec) const override
    {
        int parsedSampleRate    = spec.sampleRate;
        int parsedChannels      = spec.numChannel;
        int parsedBitsPerSample = spec.bitsPerSample;
        if (parseApeHeader(source, parsedSampleRate, parsedChannels, parsedBitsPerSample)) {
            spec.sampleRate    = parsedSampleRate;
            spec.numChannel    = parsedChannels;
            spec.bitsPerSample = parsedBitsPerSample;
            LOGI("parseApeHeader ok: sr=%d ch=%d bps=%d", spec.sampleRate, spec.numChannel,
                 spec.bitsPerSample);
            return true;
        }
        LOGW("parseApeHeader failed or incomplete, sr=%d ch=%d bps=%d", spec.sampleRate,
             spec.numChannel, spec.bitsPerSample);
        return false;
    }

    int fallbackBlockAlign(const AudioSpec &spec) const override
    {
        if (spec.numChannel > 0 && spec.bitsPerSample > 0) {
            return spec.numChannel * (spec.bitsPerSample / 8);
        }
        return 0;
    }

    int fallbackBitRate(int64_t declaredUs, int64_t fileSize) const override
    {
        if (declaredUs <= 0 || fileSize <= 0) {
            return 0;
        }
        const double seconds = static_cast<double>(declaredUs) / AV_TIME_BASE;
        if (seconds <= 0.0) {
            return 0;
        }
        return static_cast<int>((fileSize * 8.0) / seconds);
    }
};

} // namespace

bool APEExtractor::sniff(DataSourceBase *source)
{
    return format_magic::matchesMagic(source, ".ape");
}

APEExtractor::APEExtractor(DataSourceBase *source)
    : m_dataSource(source)
    , m_initCheck(NO_INIT)
    , m_audioCodecID(AUDIO_CODEC_ID_NONE)
    , m_codecExtraData(nullptr)
    , m_audioSpec()
    , m_bitRate(0)
    , m_blockAlign(0)
    , m_fileSize(0)
    , m_audioPacketCount(0)
    , m_reader()
    , m_nextPacketIndex(0)
    , m_sequenceOffset(0)
{
    m_initCheck = initWithFFmpegDemux();
}

APEExtractor::~APEExtractor() { }

APEPacketReader *APEExtractor::reader()
{
    // 解复用面在播放期（解码线程第一次拉包时）创建：init 期的 demux 在扫描结束后已经关掉了。
    if (m_reader == nullptr && m_dataSource != nullptr && m_fileSize > 0) {
        m_reader.reset(new APEPacketReader(m_dataSource, m_fileSize));
        m_nextPacketIndex = 0;
        m_sequenceOffset  = 0;
    }
    return m_reader.get();
}

AudioBuffer::AudioBufferPtr APEExtractor::packetAt(size_t index)
{
    APEPacketReader *packetReader = reader();
    if (packetReader == nullptr) {
        return nullptr;
    }
    // 只支持顺序拉取。index == 0 是「本段包序列的第一包」：回到本段起点重来
    // （新任务从流头开始，顺序重放 seek 之后同样回到流头）。其余跳跃不接受。
    if (index == 0) {
        if (!packetReader->seekTo(m_sequenceOffset)) {
            return nullptr;
        }
        m_nextPacketIndex = 0;
    } else if (index != m_nextPacketIndex) {
        return nullptr;
    }

    AudioBuffer::AudioBufferPtr packet;
    if (!packetReader->nextPacket(packet)) {
        return nullptr;
    }
    ++m_nextPacketIndex;
    return packet;
}

bool APEExtractor::seekPacketByte(int64_t offset)
{
    APEPacketReader *packetReader = reader();
    if (packetReader == nullptr) {
        return false;
    }
    if (!packetReader->seekTo(offset)) {
        return false;
    }
    m_sequenceOffset  = offset;
    m_nextPacketIndex = 0;
    return true;
}

int64_t APEExtractor::packetBytePosition() const
{
    return m_reader != nullptr ? m_reader->position() : 0;
}

status_t APEExtractor::initWithFFmpegDemux()
{
    // init 期的 demux 只服务这一次只读扫描（ADR 0003：只留 O(1) 摘要）。
    // 实测（ffmpeg 4.4.4）：ape 的 pkt->duration 恒为 0，标称时长总是落到容器声明值兜底。
    ApeProbeHooks hooks;
    AvformatInitResult result;
    const status_t status
        = avformat_init::probe<APEPacketReader>(m_dataSource, &hooks, &lyricsCollector(), result);
    if (status != OK) {
        return status;
    }
    m_fileSize         = result.fileSize;
    m_audioCodecID     = result.codecId;
    m_audioSpec        = result.spec;
    m_bitRate          = result.bitRate;
    m_blockAlign       = result.blockAlign;
    m_codecExtraData   = result.codecExtraData;
    m_audioPacketCount = result.packetCount;
    finishLyrics(m_dataSource);
    normalizeAudioSpec(m_audioSpec);
    return OK;
}
