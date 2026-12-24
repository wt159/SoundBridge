#pragma once

#include "../resample/AudioResample.h"
#include "AudioCommon.hpp"
#include "AudioDecode.h"
#include "AudioRingBuffer.h"
#include "CodecAdapter.h"
#include "Lazy.hpp"
#include "Optional.hpp"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

class ExtractorHelper;

// 取消信号（stop / 取消位 / seek 槽里还挂着没被处理的目标）：输出阶段写 ring
// 等待空间时据此中断；解码线程只把取消当作结果，不把它当成取消信号读回来。
class DecodeCancelProbe {
public:
    virtual ~DecodeCancelProbe() { }
    virtual bool cancelRequested() const = 0;
};

// PCM 输出阶段（GLOSSARY「解码器内部」）：把源格式 PCM 块变成写入 ring 的 PCM
// 的唯一阶段。它不决定何时拉下一块（供给节拍归播放任务泵），也不读写播放任务状态。
class PcmOutputStage {
public:
    enum class InitOutcome { Ok, ResamplerInitFailed };
    enum class WriteOutcome {
        Ok, // 已按口径处理（可能全部丢弃或写入）
        NoFrame, // planar 帧无效（0 字节或无 lineData），未交付
        Canceled, // ring 等待期被取消
        ResamplerFailed, // 运行期重采样失败
        ResamplerInitFailed // 首帧覆盖后重建重采样器失败
    };
    struct WriteResult {
        WriteOutcome outcome;
        bool firstDelivery;
        uint64_t firstDeliveryElapsedUs;

        WriteResult()
            : outcome(WriteOutcome::Ok)
            , firstDelivery(false)
            , firstDeliveryElapsedUs(0)
        {
        }
    };

    PcmOutputStage(AudioRingBuffer *ring, const AudioSpec &devSpec);
    ~PcmOutputStage();

    // 新任务：源/设备规格对、懒重采样器布置与段内输出计量复位。
    // 是否信任提取器声明的 PCM 格式由 codec 策略给出（不在这里感知 codec 枚举）。
    InitOutcome beginTask(ExtractorHelper *extractor, const CodecPolicy &policy);
    // 观测点从 start() 入口起算（stop() join 之后调用）。
    void resetDeliveryObservation();
    // 解码线程的第一件事：段基准归零，再清 ring（规格 4.4）。
    void beginNewSegment();
    // seek：段基准、ring 清零、seek 丢弃与已解帧计量复位。
    void beginSeek(uint64_t targetMs, bool replaySourceDiscard);
    // 写入一块源格式 PCM。planar 帧在这里交错，重采样与 ring 口径只在这里做。
    WriteResult writeChunk(const SourcePcmChunk &chunk, const DecodeCancelProbe &cancel);

    const AudioSpec &sourceSpec() const { return m_srcSpec; }
    uint64_t durationMs() const { return m_srcSpec.durationMs; }
    // 播放位置 = (segmentBaseBytes + ring 段内已读字节) / bytesPerMs。
    uint64_t positionMs() const;
    bool hasNominalTimeline() const { return durationMs() > 0 && m_decodedRate > 0; }
    // EOS 汇总的「解出多少」事实：seekBaseMs + 已解出帧数折算。
    uint64_t measuredMs() const;
    uint64_t seekBaseMs() const { return m_seekBaseMs; }
    uint64_t startToFirstPcmUs() const { return m_startToFirstPcmUs.load(); }
    size_t heldBufferCapacity() const
    {
        return m_interleaveBuf.capacity() + m_resampleBuf.capacity();
    }

    // 内部测试接缝（合同测试用）：懒重采样器是否已布置 / 是否已创建。
    bool resamplerArmed() const { return m_lazyResample.isInit(); }
    bool resamplerCreated() const
    {
        return m_lazyResample.isInit() && m_lazyResample->IsValueCreated();
    }

private:
    WriteOutcome writeDecodedBytes(const char *pcm, size_t pcmSize, const DecodeCancelProbe &cancel,
                                   WriteResult &result);
    std::shared_ptr<AudioResample> createResampler();
    bool deviceSpecSupportsResample() const;
    // 与 ring 内容同一档的 bytesPerMs：重采样生效时是设备格式，否则是源格式。
    uint64_t positionBytesPerMs() const;
    void applySegmentBase(uint64_t targetMs);

    AudioRingBuffer *m_ring;
    AudioSpec m_devSpec;
    AudioSpec m_srcSpec;
    uint64_t m_bytesPerMs;

    Optional<Lazy<std::shared_ptr<AudioResample>>> m_lazyResample;
    // 首帧的实测规格还没覆盖过 m_srcSpec（规格 6.2 S3：无条件覆盖一次）。
    bool m_firstDecodeFrame;
    std::vector<char> m_interleaveBuf;
    std::vector<char> m_resampleBuf;

    size_t m_seekDiscardBytes;
    size_t m_processedBytes;
    // 段基准（消费端 O(1)，不是 ring 成员）：seek / 切歌时更新；单位与 ring 内容一致。
    std::atomic<uint64_t> m_segmentBaseBytes;
    // 首帧之前字节口径未知时先把 seek 目标寄存在这里，首帧后补算。
    uint64_t m_pendingSeekBaseMs;
    // EOS 汇总的计量：源格式帧数、采样率与帧字节数。
    uint64_t m_decodedFrames;
    uint32_t m_decodedRate;
    size_t m_pcmFrameBytes;
    uint64_t m_seekBaseMs;

    std::chrono::steady_clock::time_point m_startClock;
    bool m_firstPcmNoted;
    std::atomic<uint64_t> m_startToFirstPcmUs;
};
