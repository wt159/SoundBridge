#include "ASFExtractor.h"
#include "AvformatInitProbe.h"
#include "ErrorUtils.h"
#include "FormatMagic.h"
#include "LogWrapper.h"

#define LOG_TAG "ASFExtractor"

using namespace sdk_utils;

bool ASFExtractor::sniff(DataSourceBase *source)
{
    return format_magic::matchesMagic(source, ".asf");
}

namespace {

// ASF 的探测钩子：容器声明时长与包时间轴偏差超过 1% 时告警（仍用包时间轴）；
// 没有包时间轴时回落声明值并记录。
class AsfProbeHooks : public AvformatInitHooks {
public:
    void onDurationResolved(const AudioSpec &spec, uint64_t measuredMs,
                            int64_t declaredUs) const override
    {
        if (measuredMs > 0) {
            const uint64_t declaredMs
                = declaredUs > 0 ? static_cast<uint64_t>(declaredUs / 1000) : 0;
            const uint64_t diff
                = declaredMs > measuredMs ? declaredMs - measuredMs : measuredMs - declaredMs;
            if (declaredMs > 0 && diff * 100 > declaredMs) {
                LOGW("declared duration %llu ms disagrees with packet timeline %llu ms (using "
                     "packet timeline)",
                     static_cast<unsigned long long>(declaredMs),
                     static_cast<unsigned long long>(measuredMs));
            }
        } else if (declaredUs > 0) {
            LOGW("no packet timeline, fall back to container duration %llu ms",
                 static_cast<unsigned long long>(spec.durationMs));
        }
    }
};

} // namespace

ASFExtractor::ASFExtractor(DataSourceBase *source)
    : m_dataSource(source)
    , m_initCheck(NO_INIT)
    , m_sequence(
          [this]() -> std::unique_ptr<ASFPacketReader> {
              // 懒建条件（与迁移前 reader() 逐字等价）：数据源有效且探测到了文件大小。
              if (m_dataSource == nullptr || m_initState.fileSize <= 0) {
                  return std::unique_ptr<ASFPacketReader>();
              }
              return std::unique_ptr<ASFPacketReader>(
                  new ASFPacketReader(m_dataSource, m_initState.fileSize));
          },
          [](ASFPacketReader *reader, int64_t offset) { return reader->seekTo(offset); })
{
    m_initCheck = initWithFFmpegDemux();
}

ASFExtractor::~ASFExtractor() { }

status_t ASFExtractor::initWithFFmpegDemux()
{
    // init 期的 demux 只服务这一次只读扫描（ADR 0003：只留 O(1) 摘要）。
    // 尾部 Simple Index Object 由 ffmpeg demux 内部按需读取，自仓不缓存整首索引。
    // 时长归属（#15 / #39 / bad-input "asf duration follows the packet timeline"）：
    // 逐包 duration 累加优先，File Properties 的 playDuration / 容器 fmt->duration 只兜底。
    AsfProbeHooks hooks;
    // 段起点 0；seekTo 的结果透传给调用方（失败即 false / packetAt(0) 返回 nullptr）。
    const status_t status
        = initAvformatExtractor<ASFPacketReader>(m_dataSource, &hooks, m_initState);
    if (status == OK) {
        m_sequence.setSeek(0);
    }
    return status;
}
