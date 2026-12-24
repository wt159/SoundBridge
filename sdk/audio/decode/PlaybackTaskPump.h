#pragma once

#include "../../ErrorCode.hpp"
#include "AudioCommon.hpp"
#include "CodecAdapter.h"
#include "DecodeSupplyObserver.h"
#include "ErrorUtils.h"
#include "PcmOutputStage.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

class AudioRingBuffer;
class CodecAdapter;
class DataSourceBase;
class ExtractorHelper;

enum class StreamDecoderState { IDLE, DECODING, SEEKING, EOS, ERROR };

// 播放任务泵（GLOSSARY「解码器内部」）：AudioStreamDecoder 内唯一推动播放任务状态
// 迁移的单元——持有 seek 槽与定位窗口、stop/cancel、码流适配器生命周期、LIVE 直通
// seek 短路与重连预算；按 ring 空间决定的供给节拍拉取下一块；包记账、EOS 汇总与
// 错误分类都在这里收口。它不写 ring，不开口径（那是 PCM 输出阶段）。
class PlaybackTaskPump : public DecodeSupplyObserver, public DecodeCancelProbe {
public:
    PlaybackTaskPump(AudioRingBuffer *ring, PcmOutputStage *output);
    ~PlaybackTaskPump();

    sdk_utils::status_t start(ExtractorHelper *extractor, bool startThread);
    void stop();
    void requestStop();
    void seekToMs(uint64_t targetMs);

    StreamDecoderState state() const;
    sdk::ErrorCode errorCode() const;
    std::string errorDetail() const;
    bool canDecode() const;
    bool isThreadFinished() const { return m_threadFinished.load(std::memory_order_acquire); }
    int liveReconnectAttempts() const
    {
        return m_reconnectAttempts.load(std::memory_order_acquire);
    }

    void noteSilenceFill();
    void noteUnderrun();
    void noteDeviceWriteFailure();
    void notePrefillTimeout();

    // 测试专用钩子（票 #304）：只允许控制线程调用。
    void setPendingSeekForTest(int64_t targetMs);
    int64_t pendingSeekMsForTest() const;

    // 观测仪表取数点。
    size_t peakHeldBytes() const { return m_peakHeldBytes.load(); }
    size_t silenceFills() const { return m_silenceFills.load(); }
    size_t underrunTicks() const { return m_underrunTicks.load(); }
    size_t deviceWriteFailures() const { return m_deviceWriteFailures.load(); }
    size_t prefillTimeouts() const { return m_prefillTimeouts.load(); }
    uint64_t initScanUs() const { return m_initScanUs.load(); }
    size_t packetsPulled() const { return m_packetsPulled.load(); }
    size_t packetsPulledAtFirstPcm() const { return m_packetsPulledAtFirstPcm.load(); }
    ExtractorHelper *extractor() const { return m_extractor; }

    // DecodeSupplyObserver：包记账挂在 alloc/free/pull 事件上。
    void onPacketAcquired(size_t bytes) override;
    void onPacketReleased(size_t bytes) override;
    void onPacketPulled(size_t totalPulled) override;
    void onBufferedFrameBytes(size_t bytes) override;

    // DecodeCancelProbe
    bool cancelRequested() const override;

private:
    enum ReconnectResult { kReconnectResumed, kReconnectExhausted, kReconnectInterrupted };
    enum class EofAction { NotHandled, ContinueLoop, Error };
    class AdapterHost;

    void threadFunc();
    // P3 重连状态机：预算 + 无状态重开 + 规格一致性准入。
    ReconnectResult reconnectForLiveCore();
    bool isLivePassthrough() const;
    EofAction handleEofDiagnostics(CodecAdapter &adapter);
    void recordFirstDelivery(const PcmOutputStage::WriteResult &result);

    void refreshHeldPeak();
    void noteHeldBytes(size_t bytes);
    void noteSkippedFrame(uint64_t count = 1);
    void finishAtEndOfStream();
    void setError(sdk::ErrorCode code, const char *detail);

    AudioRingBuffer *m_ring;
    PcmOutputStage *m_output;
    ExtractorHelper *m_extractor;
    AudioCodecID m_codecID;
    // codec 能力策略：start() 在控制线程算一次，解码线程与 canDecode() 只读。
    CodecPolicy m_policy;

    std::atomic<StreamDecoderState> m_state;
    std::atomic<sdk::ErrorCode> m_errorCode;
    mutable std::mutex m_errorMutex;
    std::string m_errorDetail;
    std::atomic<bool> m_stopRequest;
    std::atomic<int64_t> m_seekRequestMs;
    std::atomic<bool> m_abortDecode;
    // 仅在控制线程（start / stop）写：记录本次注入的数据源，stop 时解绑避免悬垂。
    DataSourceBase *m_abortSource;

    // P3 重连状态机的尝试计数（解码线程写、任意线程读）。
    std::atomic<int> m_reconnectAttempts;

    // 坏帧（规格 4.1 / F1）：跳过的帧/页/包数只进日志与 detail，不做机器可读字段。
    uint64_t m_skippedFrames;
    bool m_pendingFrameSkip;
    bool m_frameSkipWithDataAfter;
    // flac 的 STREAMINFO MD5 不符（EOS 汇总处按「是否解到标称长度」分类）。
    bool m_md5Mismatch;

    // 观测点：全部是「本次播放任务」的口径，start() 清零后重新累积。
    std::atomic<size_t> m_peakHeldBytes;
    std::atomic<size_t> m_silenceFills;
    std::atomic<size_t> m_underrunTicks;
    std::atomic<size_t> m_deviceWriteFailures;
    std::atomic<size_t> m_prefillTimeouts;
    std::atomic<uint64_t> m_initScanUs;
    // 解码侧此刻手上的包字节数（alloc/free 增量，只在解码线程读写）。
    size_t m_packetHeldBytes;
    // 适配器排队帧副本的持有字节数（与包字节分开记账，只在解码线程读写）。
    size_t m_bufferedFrameBytes;
    std::atomic<size_t> m_packetsPulled;
    std::atomic<size_t> m_packetsPulledAtFirstPcm;

    // 线程退出标记：threadFunc 的所有出口都置 true（含早退）。
    std::atomic<bool> m_threadFinished;
    std::thread m_thread;
};
