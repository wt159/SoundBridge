#pragma once

#include "AudioBuffer.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <utility>

// 顺序包提取器共用的外壳（ADR 0003）：
//
// 九个走「顺序包序列」的提取器（ape / asf / m4a / mkv / mp3 / aac / flac / wav / aiff）
// 原先各自复制同一套状态机：懒建 Reader 的条件、只支持顺序拉取的游标守卫、
// 「index == 0 回到本段起点重来」、`seekPacketByte` 的定位与下限、`packetBytePosition`
// 的转发。这里只写一份；格式差异全部收在构造时传入的三个闭包里：
//   - `factory`：首次拉包时懒建 Reader（条件不满足返回空指针，下次拉包再试）；
//   - `restart`：把 Reader 定位到某偏移，返回 false 表示这次重开失败；
//   - `postProcess`：交出前的后处理（仅 aiff 的字节序转换，其余为空）。
//
// 协议（#57 / #60–#64 / ADR 0003，逐条与迁移前各提取器的内联写法等价）：
//   - 总数未知（kUnknownPacketCount）：序列以 `nextPacket` 返回 false 结束。
//   - 只支持顺序拉取：`index == 0` 是「本段包序列的第一包」，回到段起点重来；
//     `index != 0 && index != 下一包序号` 返回 nullptr（不消费、不移动游标）。
//   - 常驻 O(1)：Reader 生命周期、下一包序号、段起点（一个 int64_t）与重开策略；
//     不缓存包表、不持有 payload。
//   - 懒建：构造与 init 期不建 Reader（规格 4.3 所有权清单），首次 `packetAt` /
//     `seekPacketByte` 才调 factory；`reader()` 访问器不触发懒建（观测指标
//     `packetBoundaryMicros` / `heldPayloadBytes` 用它）。
//
// 实例是提取器的成员，随提取器构造；`Reader` 的完整类型由包含本头的提取器头文件提供。
template <typename Reader>
class SequentialPacketSource {
public:
    typedef std::function<std::unique_ptr<Reader>()> ReaderFactory;
    typedef std::function<bool(Reader *, int64_t)> Restart;
    typedef std::function<void(AudioBuffer::AudioBufferPtr &)> PostProcess;

    // 构造闭包捕获所属提取器的 this：只随提取器原地构造，不允许拷贝 / 移动
    // （移动后闭包仍指向旧对象；提取器本身都继承 NonCopyable）。
    SequentialPacketSource(const SequentialPacketSource &) = delete;
    SequentialPacketSource &operator=(const SequentialPacketSource &) = delete;

    SequentialPacketSource(ReaderFactory factory, Restart restart,
                           PostProcess postProcess = PostProcess())
        : m_factory(std::move(factory))
        , m_restart(std::move(restart))
        , m_postProcess(std::move(postProcess))
        , m_reader()
        , m_nextPacketIndex(0)
        , m_sequenceOffset(0)
        , m_startOffset(0)
        , m_minSeekOffset(0)
        , m_seekable(false)
    {
    }

    // 本段包序列的起点（init 末尾设置；懒建 Reader 时游标与段起点都回到这里）。
    // mp3 / aac 的起点是音频首帧（ID3v2 前缀之后），其余为 0。
    void setStart(int64_t offset)
    {
        m_startOffset    = offset;
        m_sequenceOffset = offset;
    }

    // 允许 `seekPacketByte`：小于 minOffset 的偏移 clamp 到 minOffset。
    // 不调用 = 不支持（wav / aiff 沿用 ExtractorHelper 基类默认的 false）。
    // APE / ASF / M4A / MKV / FLAC 传 0：各自的 Reader 本就把 ≤ 0 或越界偏移当流头 / clamp，
    // 行为与原来直接转发一致；MP3 / AAC 传音频首帧（0 在调用方语境里是「流头」）。
    void setSeek(int64_t minOffset)
    {
        m_seekable      = true;
        m_minSeekOffset = minOffset;
    }

    AudioBuffer::AudioBufferPtr packetAt(size_t index)
    {
        Reader *reader = ensureReader();
        if (reader == nullptr) {
            return nullptr;
        }
        // 只支持顺序拉取。index == 0 是「本段包序列的第一包」：回到本段起点重来
        // （新任务从流头开始，顺序重放 seek 之后同样从段起点重新开始）。其余跳跃不接受。
        if (index == 0) {
            if (!m_restart(reader, m_sequenceOffset)) {
                return nullptr;
            }
            m_nextPacketIndex = 0;
        } else if (index != m_nextPacketIndex) {
            return nullptr;
        }

        AudioBuffer::AudioBufferPtr packet;
        if (!reader->nextPacket(packet)) {
            return nullptr;
        }
        if (m_postProcess) {
            m_postProcess(packet);
        }
        ++m_nextPacketIndex;
        return packet;
    }

    bool seekPacketByte(int64_t offset)
    {
        if (!m_seekable) {
            return false;
        }
        Reader *reader = ensureReader();
        if (reader == nullptr) {
            return false;
        }
        if (offset < m_minSeekOffset) {
            offset = m_minSeekOffset;
        }
        if (!m_restart(reader, offset)) {
            return false;
        }
        // 段起点跟着走：随后游标回到 0 时，packetAt(0) 从这里重新开始
        // （flac 的 native seek 依赖这一点；mp3 / aac 的 clamp 已在上面完成）。
        m_sequenceOffset  = offset;
        m_nextPacketIndex = 0;
        return true;
    }

    int64_t packetBytePosition() const
    {
        return m_reader != nullptr ? m_reader->position() : 0;
    }

    // 观测用访问器：不触发懒建（Reader 未建时返回 nullptr）。
    Reader *reader() const { return m_reader.get(); }

private:
    Reader *ensureReader()
    {
        if (m_reader == nullptr && m_factory) {
            m_reader = m_factory();
            if (m_reader != nullptr) {
                m_nextPacketIndex = 0;
                // 懒建时游标与段起点一起回到本段起点（与迁移前各 reader() 的内联写法等价）。
                m_sequenceOffset = m_startOffset;
            }
        }
        return m_reader.get();
    }

private:
    ReaderFactory m_factory;
    Restart m_restart;
    PostProcess m_postProcess;
    std::unique_ptr<Reader> m_reader;
    size_t m_nextPacketIndex;
    // 本段包序列的起点（顺序重放 seek 或 native seek 之后为目标偏移）。
    int64_t m_sequenceOffset;
    // init 末尾设置的起点（mp3 / aac 为音频首帧，其余为 0）。
    int64_t m_startOffset;
    int64_t m_minSeekOffset;
    bool m_seekable;
};
