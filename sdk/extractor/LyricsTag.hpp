#pragma once

// 内嵌文本歌词共享件（地图 #652 / 裁决 #655–#658 / 执行票 #659）。
//
// 只做「候选原始字节 → 归一化 UTF-8 原文」与「按容器候选顺序收集」两件事：
//   - 统一归一（#657 §2）：剥前导 BOM、剥尾部 NUL、仍含 NUL 判 encoding、
//     非法 UTF-8 序列逐段替换为 U+FFFD；除此之外不改写文本（不 trim、不折行）。
//     仅当整段不含任何 ASCII 空白（0x20/09/0A/0D/0B/0C）时结果为空串（不算拒绝）。
//   - 三上限（#657 §4）：原始候选 > 256 KiB、归一化后 UTF-8 > 64 KiB、
//     按 CRLF/LF/CR 切分后行数 > 2048 一律整条拒绝（不截断；等于上限保留）。
//   - USLT（#657 §2）：encoding(1)+language(3)+descriptor(终止串)+text；
//     0x00 ISO-8859-1、0x01 UTF-16 带 BOM、0x02 UTF-16BE 无 BOM、0x03 UTF-8。
//   - VorbisComment（#653 §1.2 / #656 §4）：流式/有界读取，只认 LYRICS（先）与
//     UNSYNCEDLYRICS（回退），键 ASCII 大小写不敏感；坏长度只判 malformed。
//
// 纯函数 + 不抛异常；绝不返回非法 UTF-8。调用方（各提取器 init）把结果缓存为
// `getLyrics()` 的返回值，最终为空且曾拒绝时由提取器发至多一条 LOGW（不打印正文）。

#include "DataSource.hpp"
#include <cstddef>
#include <cstdint>
#include <string>

struct ID3;

namespace lyrics_tag {

enum class Reason {
    None,
    Malformed, // 结构畸形（帧长不足 / 描述终止符缺失 / BOM 缺失 / 坏长度）
    // 归一化后仍含内部 NUL（非尾部 NUL）：典型是未转码的 UTF-16 / 二进制原始字节直存。
    Encoding,
    Oversize, // 三个上限任一被超过
};

const char *reasonName(Reason reason);

// 三上限（#657 §4）。
static const size_t kMaxRawBytes        = 256 * 1024;
static const size_t kMaxNormalizedBytes = 64 * 1024;
static const size_t kMaxLines           = 2048;

struct Normalized {
    // 归一化后的合法 UTF-8 原文；仅空白时为 empty。
    std::string text;
    Reason reason = Reason::None;

    bool ok() const { return reason == Reason::None; }
};

struct Candidate {
    Normalized normalized;
    // 该候选原始歌词字段字节数（USLT 为描述符之后的原始文本段字节数；日志 bytes= 口径）。
    size_t rawBytes      = 0;
    // USLT 专用：内容描述为空（帧选择时优先）。非 USLT 候选不使用。
    bool emptyDescriptor = false;
};

// 原始 UTF-8 候选（未归一）→ 统一归一。raw 超 256 KiB 直接判 oversize。
Normalized normalizeUtf8(const char *data, size_t size);
inline Normalized normalizeUtf8(const std::string &raw)
{
    return normalizeUtf8(raw.data(), raw.size());
}

// USLT 帧 payload（不含 10 字节帧头）→ 解码 + 统一归一。
// rawBytes 始终为该候选原始文本段字节数（描述符之后、转码前）；结构未知时为 0。
Candidate decodeUslt(const uint8_t *payload, size_t size);

// 候选收集器：首个归一化后非空白者胜出；只保留「尚未成功时的首个拒绝」。
class Collector {
public:
    void consider(const Candidate &candidate);
    void considerNormalized(const Normalized &normalized, size_t rawBytes,
                            bool emptyDescriptor = false);

    const std::string &text() const { return m_text; }
    bool hasText() const { return !m_text.empty(); }
    bool rejected() const { return m_text.empty() && m_rejectReason != Reason::None; }
    Reason rejectReason() const { return rejected() ? m_rejectReason : Reason::None; }
    size_t rejectBytes() const { return rejected() ? m_rejectBytes : 0; }

private:
    std::string m_text;
    Reason m_rejectReason = Reason::None;
    size_t m_rejectBytes  = 0;
};

// VorbisComment 字节视图（#660 P2）：FLAC（DataSource 区间）与 OGG（按 lacing 跨页
// 重组的第 2 个 packet）共用同一份 `KEY=value` 解析状态机，不复制第二份解析。
// read(rel, out, len) 只允许访问 [0, size())，越界 / 短读返回 false。
class VorbisCommentView {
public:
    virtual ~VorbisCommentView() { }
    virtual uint64_t size() const                                = 0;
    virtual bool read(uint64_t rel, char *out, size_t len) const = 0;
};

// VorbisComment payload（`u32le vendor_len + vendor + u32le count +
// count×(u32le entry_len + "KEY=value")`）
// 自 DataSource 的 [offset, offset+size) 流式读取：先全部 LYRICS（文件顺序），无结果再全部
// UNSYNCEDLYRICS（文件顺序）。所有边界检查失败只记一条 malformed；非歌词条目只按 offset 跳过，
// 不分配/不读入；值超 256 KiB 不读入，直接记 oversize。
void parseVorbisComment(DataSourceBase *source, off64_t offset, uint64_t size,
                        Collector &collector);

// 同一份 VorbisComment 解析（OGG 跨页 packet 经 VorbisCommentView 喂入）。
void parseVorbisComment(const VorbisCommentView &view, Collector &collector);

// ID3v2.3 / 2.4 `USLT` 选帧（#656 / #657 / 执行票 #659）：空 content descriptor 的帧全部
// 优先于非空描述帧，各档内按帧序；逐候选被拒或空白继续，首条归一化后非空白者胜出。
// mp3（DataSource ID3）与 aiff / wav（ID3 chunk 内存 ID3）共用这一份实现。
void collectUslt(const ID3 &id3, Collector &collector);

// 容器 ID3 chunk（AIFF `ID3 ` / WAV `id3 ` / `ID3 `）的 [offset, offset+chunkSize)：
// 按 min(chunkSize, 文件剩余) 有界读入内存（不超过 ID3 自身的 3 MiB 标签上限，不按声明
// 长度盲分配），交既有 ID3 解析 `USLT` 写入 collector；读不足 / 非 ID3 头静默返回，
// 不与越界 chunk 纠缠。容器循环的偏移与 padding 语义由各提取器自己保持。
void collectUsltFromId3Chunk(DataSourceBase *source, off64_t offset, uint64_t chunkSize,
                             Collector &collector);

// avformat 字典字符串值（FFmpeg 已转成 UTF-8）→ 统一归一后喂 collector。
// valueLen 超限时不拷贝，直接记 oversize。
void considerUtf8Value(Collector &collector, const char *value, size_t valueLen);

// 拒绝日志 `path=` 用：`toString()` 定义在 DataSource 上；非 DataSource 派生的
// DataSourceBase（MemorySource / 测试源等）返回空串，不做未定义行为的向下转型。
inline std::string sourcePath(DataSourceBase *source)
{
    if (source == nullptr) {
        return std::string();
    }
    DataSource *dataSource = dynamic_cast<DataSource *>(source);
    if (dataSource == nullptr) {
        return std::string();
    }
    return dataSource->toString();
}

} // namespace lyrics_tag
