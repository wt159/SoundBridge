#pragma once

#include "AudioBuffer.h"
#include "AudioCommon.hpp"
#include "AvformatPacketReader.h"
#include "DataSource.hpp"
#include "ErrorUtils.h"
#include <cstdint>
#include <memory>

namespace lyrics_tag {
class Collector;
}

// avformat 只读扫描的格式差异钩子（可选，四种格式按需覆写）：
// 打开 demux、读流事实、逐包扫描与时长 / 歌词收尾都在探测里，钩子只表达各格式的例外。
class AvformatInitHooks {
public:
    virtual ~AvformatInitHooks() { }
    // spec 缺字段（sampleRate / numChannel / bitsPerSample 任一为 0）时从容器头补齐（APE）。
    virtual bool repairSpec(DataSourceBase *source, AudioSpec &spec) const
    {
        (void)source;
        (void)spec;
        return false;
    }
    // blockAlign 为 0 时的兜底（APE：声道数 × 采样字节）；返回 0 表示不补。
    virtual int fallbackBlockAlign(const AudioSpec &spec) const
    {
        (void)spec;
        return 0;
    }
    // 关 demux 前的 bitRate 兜底（APE：文件大小 ÷ 声明时长）；返回 0 表示不补。
    virtual int fallbackBitRate(int64_t declaredUs, int64_t fileSize) const
    {
        (void)declaredUs;
        (void)fileSize;
        return 0;
    }
    // 时长选定后的格式特有诊断（ASF：对比容器声明与包时间轴）。
    virtual void onDurationResolved(const AudioSpec &spec, uint64_t measuredMs,
                                    int64_t declaredUs) const
    {
        (void)spec;
        (void)measuredMs;
        (void)declaredUs;
    }
};

// 一次 init 只读扫描的自包含结果（成功时填满；探测不持有读取器或 demux）。
struct AvformatInitResult {
    AvformatInitResult();
    int64_t fileSize;
    AudioCodecID codecId;
    AudioSpec spec;
    int bitRate;
    int blockAlign;
    AudioBuffer::AudioBufferPtr codecExtraData;
    size_t packetCount;
};

namespace avformat_init {

// 流事实 → 采样描述（sampleRate / channels / bits（coded 优先，raw 兜底）/
// bytesPerSample / format）：四种 avformat 提取器与 HLS 共用同一份换算。
void applyStreamFields(int sampleRate, int channels, int bitsPerCodedSample, int bitsPerRawSample,
                       AudioSpec &spec);

// 把 codec 的 extradata 拷成定长摘要 Buffer（空则 nullptr）。
AudioBuffer::AudioBufferPtr copyExtradata(const uint8_t *data, size_t size);

// 取文件大小并打统一日志；失败返回 false。
bool resolveFileSize(DataSourceBase *source, int64_t &fileSize);

// 探测一次只读扫描（ADR 0003）：open → 流事实 → spec / extradata / 码率 / 块对齐 →
// 歌词候选投进 collector → 逐包累加标称时长（包时间轴优先，容器声明兜底）→ 关 demux →
// 0 包判错。成功时 result 自包含。歌词收尾仍归调用方的 ExtractorHelper::finishLyrics()。
sdk_utils::status_t probeOpened(AvformatPacketReader &reader, DataSourceBase *source,
                                const AvformatInitHooks *hooks,
                                lyrics_tag::Collector *collector, AvformatInitResult &result);

// 取文件大小 + 构造该格式的读取器后交给 probeOpened；失败时按统一日志口径返回 NO_INIT。
template <typename Reader>
inline sdk_utils::status_t probe(DataSourceBase *source, const AvformatInitHooks *hooks,
                                 lyrics_tag::Collector *collector, AvformatInitResult &result)
{
    int64_t fileSize = 0;
    if (!resolveFileSize(source, fileSize)) {
        return sdk_utils::NO_INIT;
    }
    result.fileSize = fileSize;
    Reader reader(source, fileSize);
    return probeOpened(reader, source, hooks, collector, result);
}

} // namespace avformat_init
