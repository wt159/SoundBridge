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
    , m_initCheck(NO_INIT)
    , m_sequence(
          [this]() -> std::unique_ptr<MKVPacketReader> {
              // 懒建条件（与迁移前 reader() 逐字等价）：数据源有效且探测到了文件大小。
              if (m_dataSource == nullptr || m_initState.fileSize <= 0) {
                  return std::unique_ptr<MKVPacketReader>();
              }
              return std::unique_ptr<MKVPacketReader>(
                  new MKVPacketReader(m_dataSource, m_initState.fileSize));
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
    // 段起点 0；seekTo 的结果透传给调用方（失败即 false / packetAt(0) 返回 nullptr）。
    const status_t status
        = initAvformatExtractor<MKVPacketReader>(m_dataSource, nullptr, m_initState);
    if (status == OK) {
        m_sequence.setSeek(0);
    }
    return status;
}
