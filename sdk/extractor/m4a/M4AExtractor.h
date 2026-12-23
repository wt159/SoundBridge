#pragma once
#include "AudioDecode.h"
#include "AvformatInitProbe.h"
#include "DataSource.hpp"
#include "ExtractorHelper.hpp"
#include "M4APacketReader.h"
#include "NonCopyable.hpp"
#include "SequentialPacketSource.hpp"
#include <memory>

// m4a 提取器（票面 #64 / ADR 0003）。
//
// init 期只做一次只读扫描：逐包累加标称时长（包时间轴优先，容器声明只兜底），
// 扫描结束就把 demux 关掉，只留 O(1) 定长摘要：spec、标称时长、codec id、extradata、
// 文件大小（存在 AvformatInitState 里）。moov 在文件尾部也只是被读一遍，不缓存整首索引、不建 seek
// 表。
//
// 播放期的包边界由 M4APacketReader 现场重算：AAC 由 Reader 还原 7 字节 ADTS 头
// （解码侧 aac parser 与量测仪器都靠它切帧），ALAC 没有 parser，边界由提取器直接给。
class M4AExtractor : public ExtractorHelper, public NonCopyable {
public:
    explicit M4AExtractor(DataSourceBase *source);
    static bool sniff(DataSourceBase *source);
    ~M4AExtractor();
    virtual sdk_utils::status_t initCheck() { return m_initCheck; }
    virtual AudioSpec getAudioSpec() { return m_initState.spec; }
    virtual AudioCodecID getAudioCodecID() { return m_initState.codecId; }
    virtual AudioBuffer::AudioBufferPtr getCodecExtraData() { return m_initState.codecExtraData; }
    virtual int getBitRate() { return m_initState.bitRate; }
    virtual int getBlockAlign() { return m_initState.blockAlign; }
    virtual DataSourceBase *getDataSource() { return m_dataSource; }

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
        const M4APacketReader *reader = m_sequence.reader();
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
    SequentialPacketSource<M4APacketReader> m_sequence;
};
