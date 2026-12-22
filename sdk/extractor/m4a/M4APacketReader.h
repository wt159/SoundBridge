#pragma once

#include "AvformatPacketReader.h"

namespace lyrics_tag {
class Collector;
}

// m4a 的 demux 面（票面 #64 / ADR 0003「包为唯一层间单元 / 读过 ≠ 常驻」）。
//
// 包边界只有解复用器知道：变长帧 / 块的字节长度无法从采样数反推。播放期重开一次
// demux、按 offset 顺序读包——每拉一包，边界由 demux 现场解析得到，不保留逐包时间轴、
// 不建 seek 表、不缓存已交出的包。AVIO / open / seek / 位置 / 逐包读取与记账收拢在
// AvformatPacketReader，这里只保留 m4a 的读取器钩子（歌词直读 `©lyr` 与 ADTS 包装）。
//
// 常驻状态是 O(1)：一个 AVIO 缓冲（判据公式里的独立项）+ 当前包副本（交出后归解码侧）。
// init 期的只读扫描也用它：读完整份文件只为累加标称时长，之后把 demux 整个关掉。
class M4APacketReader : public AvformatPacketReader {
public:
    M4APacketReader(DataSourceBase *source, int64_t fileSize);
    ~M4APacketReader() override;

    // 读取器钩子：直接从数据源有界解析 `moov/udta/meta/ilst/©lyr` 的 `data` 原始 payload
    // （取最后一个 ©lyr 的第一个 data）；仅在完全找不到 ©lyr 时回退 avformat 字典键
    // `lyrics`。只在 demux 句柄关闭前调用。
    void collectLyrics(lyrics_tag::Collector &collector) const override;

protected:
    // 读取器钩子：打开完成后按 extradata 决定是否给 AAC 帧还原 7 字节 ADTS 头。
    void onOpened() override;
    // 读取器钩子：启用 ADTS 时先写入 7 字节头再拷贝本包负载。
    AudioBuffer::AudioBufferPtr deliverCurrentPacket() override;

private:
    // AAC 的 ADTS 包装（m4a 的容器差异）：mov demux 交出的是裸 AAC 帧，解码侧的
    // aac parser 与量测仪器都靠 ADTS 头切帧，所以按 extradata 里的 ASC 还原 7 字节头。
    // ALAC 不走这里（无 parser，边界由提取器直接给）。
    static int sampleRateToIndex(int sampleRate);
    static bool parseAudioSpecificConfig(const uint8_t *data, int size, int &audioObjectType,
                                         int &sampleRateIndex, int &channelConfig);
    static void buildAdtsHeader(uint8_t *out, int profile, int sampleRateIndex,
                                int channelConfig, int frameLen);
    void prepareAdts();

    bool m_useAdts;
    int m_adtsProfile;
    int m_adtsSampleRateIndex;
    int m_adtsChannelConfig;
};
