#pragma once

#include "../../ErrorCode.hpp"
#include "../resample/AudioResample.h"
#include "AudioCommon.hpp"
#include "AudioDecode.h"
#include "AudioRingBuffer.h"
#include "DecodeSupplyObserver.h"
#include "ErrorUtils.h"
#include "ExtractorHelper.hpp"
#include "Lazy.hpp"
#include "NonCopyable.hpp"
#include "Optional.hpp"
#include "PcmOutputStage.h"
#include "PlaybackTaskPump.h"
#include "StreamMetrics.h"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// 流式解码器的唯一公开 interface。内部是三个私有单元（GLOSSARY「解码器内部」）：
// 播放任务泵（PlaybackTaskPump）、PCM 输出阶段（PcmOutputStage）与两者和 codec 之间的
// 码流适配器接缝（CodecAdapter）。
class AudioStreamDecoder : public NonCopyable {
public:
    AudioStreamDecoder(AudioRingBuffer *ring, const AudioSpec &devSpec);
    ~AudioStreamDecoder();

    // 启动一次播放任务：先 stop() + join 上一次任务，再起一个新的解码线程。
    // 每次 start() 必定是新线程；join 由调用线程在起线程之前完成，禁止 detach / 后台 join。
    // 新任务自带新的 ring（规格 4.3），所以这里不清 ring：reset() 由新解码线程的第一件事做。
    sdk_utils::status_t start(ExtractorHelper *extractor);
    // startThread=false 只做初始化（供只检查状态/生命周期的场合），不会产出任何数据：
    // 同步解码入口已按 #18 删除，解码只能由 threadFunc 驱动。
    sdk_utils::status_t start(ExtractorHelper *extractor, bool startThread);
    // 置取消位并 join。幂等；join 只在调用它的线程上发生。
    void stop();
    // 只置取消位、不 join：切歌软取消把旧任务移入退役槽时使用
    // （规格 doc/buffering-switching-spec.md §5）。join 仍由 stop() 完成，调用点
    // 是退役线程退出后的消费拍，以及下一次切歌 / stop / 析构。
    void requestStop();
    void seekToMs(uint64_t targetMs);

    StreamDecoderState state() const;
    // 播放位置 = (segmentBaseBytes + ring 段内已读字节) / bytesPerMs（规格 #55 第 3 节）。
    // 段基准在 seek / 切歌（start）时更新；durationMs 为 0（未知）时位置照常按已消费 PCM 报，
    // 不凭空推算总长、也不把位置夹到 [0, duration] 之外。
    uint64_t positionMs() const;
    // 提取器 init 期给出的标称时长，播放期间不变；0 表示未知。
    uint64_t durationMs() const;
    bool canDecode() const;
    // 解码线程是否已退出（含早退）。切歌软取消的退役槽据此做非阻塞回收：
    // 只有为 true 时才 join，避免下一次控制事件被旧任务的阻塞读顶住（规格 §5）。
    bool isThreadFinished() const { return m_pump.isThreadFinished(); }

    // 进入 ERROR 之前先写原因：错误码只表达原因，处置由调用方按 ErrorInfo 决定
    // （docs/adr/0001-error-code-expresses-cause.md）。未进入 ERROR 时返回 Ok。
    sdk::ErrorCode errorCode() const;
    std::string errorDetail() const;

    // P3 重连状态机的事件计数仪表（规格 §10.2 事件计数判据的取数点，票 #159）：
    // 只统计「真正走到重开一步」的尝试（等待期被打断的不计）。
    int liveReconnectAttempts() const { return m_pump.liveReconnectAttempts(); }

    // 四个观测点的快照（规格第 5 节 / 票面 #56）。它们是仪表，不是判据：
    // 本票只要求可读、可复现，不在这里对任何数值判红绿。
    // 线程安全：可从消费线程读取，不影响解码线程。
    StreamMetrics metrics() const;
    // 消费端在静默窗口交付一块静音时调用，供 metrics().silenceFills 记账。
    // 只有解码器自己看得见的静默窗口（SEEKING / 已请求停止 / 已置取消位）里的调用才计数。
    void noteSilenceFill();
    // 消费端在「DECODING 且非静默窗口」时从 ring 读到 0 字节：记一拍欠流。
    // 观测项，不设阈值（规格 §4）。
    void noteUnderrun();
    // 设备 write() 返回 < 0：记一次写失败。只记录，不改失败后的行为（规格 §4.5）。
    void noteDeviceWriteFailure();
    // 首播门槛等待超时：记一次到点放行（规格 §2.3）。
    void notePrefillTimeout();

    // 以下两个是 SDK 内部测试专用钩子（票 #304），不进 soundbridge::Player 公开 API。
    // 用途：让「stop() 清空未消费 seek 槽」这条契约可以被确定性判据覆盖。
    void setPendingSeekForTest(int64_t targetMs);
    int64_t pendingSeekMsForTest() const;

private:
    PcmOutputStage m_output;
    PlaybackTaskPump m_pump;
};
