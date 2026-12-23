#include "MKVExtractor.h"
#include "AvformatInitProbe.h"
#include "ErrorUtils.h"
#include "FormatMagic.h"

#define LOG_TAG "MKVExtractor"

using namespace sdk_utils;

bool MKVExtractor::sniff(DataSourceBase *source)
{
    return format_magic::matchesMagic(source, ".mkv");
}

MKVExtractor::MKVExtractor(DataSourceBase *source)
    : m_dataSource(source)
    , m_audioCodecID(AUDIO_CODEC_ID_NONE)
    , m_codecExtraData(nullptr)
    , m_initCheck(NO_INIT)
    , m_audioSpec()
    , m_bitRate(0)
    , m_blockAlign(0)
    , m_fileSize(0)
    , m_audioPacketCount(0)
    , m_sequence(
          [this]() -> std::unique_ptr<MKVPacketReader> {
              // 懒建条件（与迁移前 reader() 逐字等价）：数据源有效且探测到了文件大小。
              if (m_dataSource == nullptr || m_fileSize <= 0) {
                  return std::unique_ptr<MKVPacketReader>();
              }
              return std::unique_ptr<MKVPacketReader>(new MKVPacketReader(m_dataSource, m_fileSize));
          },
          [](MKVPacketReader *reader, int64_t offset) { return reader->seekTo(offset); })
{
    m_initCheck = initWithFFmpegDemux();
}

MKVExtractor::~MKVExtractor() { }

status_t MKVExtractor::initWithFFmpegDemux()
{
    // init 期的 demux 只服务这一次只读扫描（ADR 0003：只留 O(1) 摘要）。
    // 标称时长以包时间轴累加为准，Segment/Duration 只兜底：Matroska 封装器写错的字段真实存在
    // （music-mkv.mkv 把 393216 个采样当毫秒写成 393.216 s，实际只有 24.576 s）。
    AvformatInitResult result;
    const status_t status
        = avformat_init::probe<MKVPacketReader>(m_dataSource, nullptr, &lyricsCollector(), result);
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
