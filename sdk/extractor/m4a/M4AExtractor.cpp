#include "M4AExtractor.h"
#include "AvformatInitProbe.h"
#include "ErrorUtils.h"
#include "FormatMagic.h"

#define LOG_TAG "M4AExtractor"

using namespace sdk_utils;

bool M4AExtractor::sniff(DataSourceBase *source)
{
    return format_magic::matchesMagic(source, ".m4a");
}

M4AExtractor::M4AExtractor(DataSourceBase *source)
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
          [this]() -> std::unique_ptr<M4APacketReader> {
              // 懒建条件（与迁移前 reader() 逐字等价）：数据源有效且探测到了文件大小。
              if (m_dataSource == nullptr || m_fileSize <= 0) {
                  return std::unique_ptr<M4APacketReader>();
              }
              return std::unique_ptr<M4APacketReader>(new M4APacketReader(m_dataSource, m_fileSize));
          },
          [](M4APacketReader *reader, int64_t offset) { return reader->seekTo(offset); })
{
    m_initCheck = initWithFFmpegDemux();
}

M4AExtractor::~M4AExtractor() { }

status_t M4AExtractor::initWithFFmpegDemux()
{
    // init 期的 demux 只服务这一次只读扫描（ADR 0003：只留 O(1) 摘要）；moov 即便在尾部
    // 也只是被读一遍，不留下任何随包数增长的索引 / 逐包时间轴 / seek 表。
    // 标称时长按包时间轴累加优先，mdhd/mvhd 的声明值只兜底（stts 解出的时间轴不受脏字段污染）。
    AvformatInitResult result;
    const status_t status
        = avformat_init::probe<M4APacketReader>(m_dataSource, nullptr, &lyricsCollector(), result);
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
