#pragma once

#include "ASFPacketReader.h"
#include "AudioDecode.h"
#include "AvformatInitProbe.h"
#include "DataSource.hpp"
#include "ExtractorHelper.hpp"
#include "NonCopyable.hpp"
#include "SequentialPacketSource.hpp"
#include <memory>

// asf / wma 提取器（票面 #64 / ADR 0003，同一提取器承接两个扩展名）。
//
// init 期只做一次只读扫描：逐包累加标称时长（包时间轴优先，容器声明只兜底），扫描结束
// 就把 demux 关掉，只留 O(1) 定长摘要。asf 的尾部 Simple Index Object 由 ffmpeg demux
// 内部按需读取，自仓不缓存整首索引、不建 seek 表。
//
// 播放期的包边界由 ASFPacketReader 现场重算：wmav2 在 ffmpeg 里没有 parser，边界只能由
// 提取器逐包给出。.asf / .wma 共用同一个 reader，是容器差异，不是契约分叉。
class ASFExtractor : public ExtractorHelper, public NonCopyable {
public:
    explicit ASFExtractor(DataSourceBase *source);
    static bool sniff(DataSourceBase *source);
    virtual sdk_utils::status_t initCheck() { return m_initCheck; }
    virtual AudioSpec getAudioSpec() { return m_initState.spec; }
    virtual AudioCodecID getAudioCodecID() { return m_initState.codecId; }
    virtual AudioBuffer::AudioBufferPtr getCodecExtraData() { return m_initState.codecExtraData; }
    virtual int getBitRate() { return m_initState.bitRate; }
    virtual int getBlockAlign() { return m_initState.blockAlign; }
    virtual DataSourceBase *getDataSource() { return m_dataSource; }
    virtual ~ASFExtractor();

    // 包工厂的单包面（#64 / ADR 0003）：总数事先未知，边界按 offset 现场重算，
    // 任何「先把整份文件数一遍再建表」的做法都会把常驻内存按包数放大。
    virtual size_t packetCount() { return ExtractorHelper::kUnknownPacketCount; }
    virtual AudioBuffer::AudioBufferPtr packetAt(size_t index)
    {
        return m_sequence.packetAt(index);
    }
    virtual bool seekPacketByte(int64_t offset) { return m_sequence.seekPacketByte(offset); }
    virtual int64_t packetBytePosition() const { return m_sequence.packetBytePosition(); }

    // 分配记账：init 不持有 payload，播放期的 demux 面只持 AVIO 缓冲（判据公式里的
    // 独立项，口径上不混进这个数）；交出去的包归解码侧 alloc/free 记账。
    virtual size_t heldPayloadBytes() const { return 0; }

    // 现场重算包边界的 CPU 成本（独立指标，不设阈值；见规格第 5 节末段）。
    virtual uint64_t packetBoundaryMicros() const
    {
        const ASFPacketReader *reader = m_sequence.reader();
        return reader != nullptr ? reader->boundaryMicros() : 0;
    }

private:
    sdk_utils::status_t initWithFFmpegDemux();

private:
    DataSourceBase *m_dataSource;
    sdk_utils::status_t m_initCheck;
    // init 只读扫描留下的 O(1) 摘要（文件大小 / codec / spec / 码率 / 块对齐 / extradata）；
    // 播放期懒建 Reader 的构造闭包从 fileSize 取值。extradata 只有几十字节，不是音频负载。
    AvformatInitState m_initState;
    // 顺序包序列（ADR 0003）：Reader 懒建、游标守卫、段起点与 seek 下限都在外壳里；
    // demux 面在**播放期**才创建（规格 4.3 所有权清单）。
    SequentialPacketSource<ASFPacketReader> m_sequence;
};
