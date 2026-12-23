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
    , m_sequence(
          [this]() -> std::unique_ptr<APEPacketReader> {
              // 懒建条件（与迁移前 reader() 逐字等价）：数据源有效且探测到了文件大小。
              if (m_dataSource == nullptr || m_fileSize <= 0) {
                  return std::unique_ptr<APEPacketReader>();
              }
              return std::unique_ptr<APEPacketReader>(new APEPacketReader(m_dataSource, m_fileSize));
          },
          [](APEPacketReader *reader, int64_t offset) { return reader->seekTo(offset); })
{
    m_initCheck = initWithFFmpegDemux();
}

APEExtractor::~APEExtractor() { }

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
    // 段起点 0；seekTo 的结果透传给调用方（失败即 false / packetAt(0) 返回 nullptr）。
    m_sequence.setSeek(0);
    return OK;
}
