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
    , m_initCheck(NO_INIT)
    , m_sequence(
          [this]() -> std::unique_ptr<M4APacketReader> {
              // 懒建条件（与迁移前 reader() 逐字等价）：数据源有效且探测到了文件大小。
              if (m_dataSource == nullptr || m_initState.fileSize <= 0) {
                  return std::unique_ptr<M4APacketReader>();
              }
              return std::unique_ptr<M4APacketReader>(
                  new M4APacketReader(m_dataSource, m_initState.fileSize));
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
    // 段起点 0；seekTo 的结果透传给调用方（失败即 false / packetAt(0) 返回 nullptr）。
    const status_t status
        = initAvformatExtractor<M4APacketReader>(m_dataSource, nullptr, m_initState);
    if (status == OK) {
        m_sequence.setSeek(0);
    }
    return status;
}
