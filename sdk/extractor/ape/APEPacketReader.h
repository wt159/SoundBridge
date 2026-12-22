#pragma once

#include "AvformatPacketReader.h"

namespace lyrics_tag {
class Collector;
}

// ape 的 demux 面（票面 #64 / ADR 0003「包为唯一层间单元 / 读过 ≠ 常驻」）。
//
// 包边界只有解复用器知道：变长帧 / 块的字节长度无法从采样数反推。播放期重开一次
// demux、按 offset 顺序读包——每拉一包，边界由 demux 现场解析得到，不保留逐包时间轴、
// 不建 seek 表、不缓存已交出的包。AVIO / open / seek / 位置 / 逐包读取与记账收拢在
// AvformatPacketReader，这里只保留 ape 的读取器钩子。
//
// 常驻状态是 O(1)：一个 AVIO 缓冲（判据公式里的独立项）+ 当前包副本（交出后归解码侧）。
// init 期的只读扫描也用它：读完整份文件只为累加标称时长，之后把 demux 整个关掉。
class APEPacketReader : public AvformatPacketReader {
public:
    APEPacketReader(DataSourceBase *source, int64_t fileSize)
        : AvformatPacketReader(source, fileSize)
    {
    }

    // 读取器钩子：APEv2 文本项 `Lyrics`（键惯例，大小写不敏感匹配）。
    void collectLyrics(lyrics_tag::Collector &collector) const override;
};
