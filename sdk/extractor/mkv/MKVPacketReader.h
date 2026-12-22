#pragma once

#include "AvformatPacketReader.h"

namespace lyrics_tag {
class Collector;
}

// mkv 的 demux 面（票面 #63 / ADR 0003「包为唯一层间单元 / 读过 ≠ 常驻」）。
//
// mkv 的块边界只有解复用器知道：变长块 + 交错 cluster，字节长度无法从采样数反推。
// 所以播放期重开一次 demux、按 offset 顺序读块——每拉一包，边界由 demux 现场解析
// 经过的 cluster / block 头得到，不保留逐包时间轴、不建 seek 表、不缓存已交出的包。
// AVIO / open / seek / 位置 / 逐包读取与记账收拢在 AvformatPacketReader，这里只保留
// mkv 及共享本读取器的扩展名的读取器钩子。
//
// 常驻状态是 O(1)：一个 AVIO 缓冲（判据公式里的独立项）+ 当前包副本（交出后归解码侧）。
// init 期的只读扫描也用它：读完整份文件只为累加标称时长，之后把 demux 整个关掉。
class MKVPacketReader : public AvformatPacketReader {
public:
    MKVPacketReader(DataSourceBase *source, int64_t fileSize)
        : AvformatPacketReader(source, fileSize)
    {
    }

    // 读取器钩子（#660 P2）：仅 Matroska（`.mkv` / `.mka`）查 `AVFormatContext.metadata`
    // 与音频流 `AVStream.metadata` 的 `LYRICS`→`UNSYNCEDLYRICS`；仅 Ogg-Opus（`.opus`）
    // 查音频流 metadata 的同一对键；其余容器不读（恒空）。只在 demux 句柄关闭前调用
    // （值指针属于 AVFormatContext / AVStream 的字典）。
    void collectLyrics(lyrics_tag::Collector &collector) const override;
};
