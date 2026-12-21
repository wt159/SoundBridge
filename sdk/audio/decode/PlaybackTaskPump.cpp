#include "PlaybackTaskPump.h"
#include "CodecAdapter.h"
#include "LogWrapper.h"
extern "C" {
#include "libavutil/avutil.h"
}
#include <chrono>
#include <cstdio>
#include <thread>

#define LOG_TAG "PlaybackTaskPump"

PlaybackTaskPump::PlaybackTaskPump(AudioRingBuffer *ring, PcmOutputStage *output)
    : m_ring(ring)
    , m_output(output)
    , m_extractor(nullptr)
    , m_codecID(AUDIO_CODEC_ID_NONE)
    , m_state(StreamDecoderState::IDLE)
    , m_errorCode(sdk::ErrorCode::Ok)
    , m_errorMutex()
    , m_errorDetail()
    , m_stopRequest(false)
    , m_seekRequestMs(-1)
    , m_abortDecode(false)
    , m_abortSource(nullptr)
    , m_reconnectAttempts(0)
    , m_skippedFrames(0)
    , m_pendingFrameSkip(false)
    , m_frameSkipWithDataAfter(false)
    , m_md5Mismatch(false)
    , m_peakHeldBytes(0)
    , m_silenceFills(0)
    , m_underrunTicks(0)
    , m_deviceWriteFailures(0)
    , m_prefillTimeouts(0)
    , m_initScanUs(0)
    , m_packetHeldBytes(0)
    , m_bufferedFrameBytes(0)
    , m_packetsPulled(0)
    , m_packetsPulledAtFirstPcm(0)
    , m_threadFinished(true)
    , m_thread()
{
}

PlaybackTaskPump::~PlaybackTaskPump()
{
    stop();
}

size_t PlaybackTaskPump::calculateMinWriteSpace(AudioCodecID codecId)
{
    switch (codecId) {
    case AUDIO_CODEC_ID_FLAC:
        return 32 * 1024; // 32KB - FLAC frame typically 16-64KB
    case AUDIO_CODEC_ID_VORBIS:
        return 16 * 1024; // 16KB - Vorbis typical ov_read is 8KB
    case AUDIO_CODEC_ID_AAC:
    case AUDIO_CODEC_ID_MP3:
        return 8 * 1024; // 8KB - FFmpeg conservative
    default:
        return 4 * 1024; // 4KB default
    }
}

sdk_utils::status_t PlaybackTaskPump::start(ExtractorHelper *extractor, bool startThread)
{
    stop();
    // 观测点从这个时刻起算（= start() 的入口）。放在 stop() 之后，
    // 免得把上一次任务的 join 时间算进首播延迟。
    m_output->resetDeliveryObservation();
    m_peakHeldBytes.store(0);
    m_silenceFills.store(0);
    m_underrunTicks.store(0);
    m_deviceWriteFailures.store(0);
    m_prefillTimeouts.store(0);
    m_initScanUs.store(0);
    m_packetHeldBytes    = 0;
    m_bufferedFrameBytes = 0;
    m_packetsPulled.store(0);
    m_packetsPulledAtFirstPcm.store(0);
    m_reconnectAttempts.store(0);

    m_errorCode.store(sdk::ErrorCode::Ok);
    {
        std::lock_guard<std::mutex> lock(m_errorMutex);
        m_errorDetail.clear();
    }
    m_extractor = extractor;
    if (m_ring == nullptr || m_extractor == nullptr) {
        setError(sdk::ErrorCode::DecodeInitFailed, "decoder start with null ring or extractor");
        return sdk_utils::INVALID_OPERATION;
    }
    // P1：把唯一取消信号注入数据源层。start() 首行已 stop()，旧的绑定已解。
    DataSourceBase *ds = m_extractor->getDataSource();
    if (ds != nullptr) {
        ds->setAbortFlag(&m_abortDecode);
        m_abortSource = ds;
    }
    // 观测点：提取器 init（只读扫描）耗时由工厂量好，这里抄进本任务的仪表。
    m_initScanUs.store(m_extractor->initScanMicros());
    // 分配记账的第一个采样点：init 完成后提取器已经持有多少字节。
    refreshHeldPeak();

    m_codecID = m_extractor->getAudioCodecID();
    // 源/设备规格对与懒重采样器布置归 PCM 输出阶段（含首帧覆盖规则）。
    if (m_output->beginTask(m_extractor, m_codecID) != PcmOutputStage::InitOutcome::Ok) {
        setError(sdk::ErrorCode::DecodeInitFailed, "resample init failed");
        return sdk_utils::INVALID_OPERATION;
    }

    m_stopRequest.store(false);
    m_abortDecode.store(false);
    m_seekRequestMs.store(-1);
    m_skippedFrames         = 0;
    m_pendingFrameSkip      = false;
    m_frameSkipWithDataAfter = false;
    m_md5Mismatch           = false;
    // 这里刻意**不**清 ring：reset() 只能由解码线程发起（规格 4.4），
    // 新段的清零由 threadFunc() 的第一件事完成。
    if (startThread) {
        m_threadFinished.store(false, std::memory_order_release);
        m_state.store(StreamDecoderState::DECODING);
        m_thread = std::thread(&PlaybackTaskPump::threadFunc, this);
    } else {
        m_threadFinished.store(true, std::memory_order_release);
        m_state.store(StreamDecoderState::IDLE);
    }
    return sdk_utils::OK;
}

void PlaybackTaskPump::requestStop()
{
    m_stopRequest.store(true);
    m_abortDecode.store(true);
}

void PlaybackTaskPump::stop()
{
    requestStop();
    if (m_thread.joinable()) {
        m_thread.join();
    }
    m_threadFinished.store(true, std::memory_order_release);
    // P1：解码线程已退出，解绑裸指针，避免 decoder 析构后数据源持有悬垂 flag。
    if (m_abortSource != nullptr) {
        m_abortSource->setAbortFlag(nullptr);
        m_abortSource = nullptr;
    }
    m_stopRequest.store(false);
    m_abortDecode.store(false);
    // join 之后已无解码线程可消费该槽；残留值会让 cancelRequested() 永远为真。
    m_seekRequestMs.store(-1);
    m_state.store(StreamDecoderState::IDLE);
}

void PlaybackTaskPump::seekToMs(uint64_t targetMs)
{
    if (m_state.load() == StreamDecoderState::IDLE
        || m_state.load() == StreamDecoderState::ERROR) {
        return;
    }
    // seek 的取消只由目标槽承载（#59 单槽语义）：cancelRequested() 已经把「槽内有值」
    // 视为取消；刻意不置 m_abortDecode（它是 stop 的读回调 ABORT 信号）。
    m_seekRequestMs.store(static_cast<int64_t>(targetMs));
}

StreamDecoderState PlaybackTaskPump::state() const
{
    return m_state.load();
}

sdk::ErrorCode PlaybackTaskPump::errorCode() const
{
    return m_errorCode.load();
}

std::string PlaybackTaskPump::errorDetail() const
{
    std::lock_guard<std::mutex> lock(m_errorMutex);
    return m_errorDetail;
}

void PlaybackTaskPump::onPacketAcquired(size_t bytes)
{
    m_packetHeldBytes += bytes;
    refreshHeldPeak();
}

void PlaybackTaskPump::onPacketReleased(size_t bytes)
{
    m_packetHeldBytes = m_packetHeldBytes > bytes ? m_packetHeldBytes - bytes : 0;
    refreshHeldPeak();
}

void PlaybackTaskPump::onPacketPulled(size_t totalPulled)
{
    m_packetsPulled.store(totalPulled);
}

void PlaybackTaskPump::onBufferedFrameBytes(size_t bytes)
{
    m_bufferedFrameBytes = bytes;
    refreshHeldPeak();
}

void PlaybackTaskPump::refreshHeldPeak()
{
    size_t held = m_packetHeldBytes + m_bufferedFrameBytes;
    if (m_extractor != nullptr) {
        held += m_extractor->heldPayloadBytes();
    }
    // 解码器自己的两块固定缓冲：只随单帧大小变化，不随素材时长增长（判据里的 O(1) 项）。
    if (m_output != nullptr) {
        held += m_output->heldBufferCapacity();
    }
    noteHeldBytes(held);
}

void PlaybackTaskPump::noteHeldBytes(size_t bytes)
{
    size_t peak = m_peakHeldBytes.load(std::memory_order_relaxed);
    while (bytes > peak
           && !m_peakHeldBytes.compare_exchange_weak(peak, bytes, std::memory_order_relaxed)) {
    }
}

void PlaybackTaskPump::noteSilenceFill()
{
    const StreamDecoderState current = m_state.load();
    if (current != StreamDecoderState::SEEKING && !m_stopRequest.load()
        && !m_abortDecode.load()) {
        return;
    }
    m_silenceFills.fetch_add(1, std::memory_order_relaxed);
}

void PlaybackTaskPump::noteUnderrun()
{
    m_underrunTicks.fetch_add(1, std::memory_order_relaxed);
}

void PlaybackTaskPump::noteDeviceWriteFailure()
{
    m_deviceWriteFailures.fetch_add(1, std::memory_order_relaxed);
}

void PlaybackTaskPump::notePrefillTimeout()
{
    m_prefillTimeouts.fetch_add(1, std::memory_order_relaxed);
}

void PlaybackTaskPump::setPendingSeekForTest(int64_t targetMs)
{
    m_seekRequestMs.store(targetMs, std::memory_order_release);
}

int64_t PlaybackTaskPump::pendingSeekMsForTest() const
{
    return m_seekRequestMs.load(std::memory_order_acquire);
}

void PlaybackTaskPump::noteSkippedFrame(uint64_t count)
{
    m_skippedFrames += count;
    m_pendingFrameSkip = true;
}

void PlaybackTaskPump::finishAtEndOfStream()
{
    // 分配记账的最后一个采样点。
    refreshHeldPeak();

    // 规格 F1 / F2：跳帧之后还有数据才算坏帧，优先级高于截断。
    if (m_frameSkipWithDataAfter) {
        char detail[128];
        std::snprintf(detail, sizeof(detail), "skipped %llu undecodable frame(s)",
                      static_cast<unsigned long long>(m_skippedFrames));
        setError(sdk::ErrorCode::DataCorrupted, detail);
        return;
    }

    if (m_extractor != nullptr && m_extractor->isDataTruncated()) {
        setError(sdk::ErrorCode::DataTruncated, "declared payload length exceeds the file size");
        return;
    }

    const bool haveNominal   = m_output->hasNominalTimeline();
    const uint64_t measuredMs = haveNominal ? m_output->measuredMs() : 0;
    const uint64_t durationMs = m_output->durationMs();
    const bool shortOfNominal = haveNominal && measuredMs < durationMs
        && (durationMs - measuredMs) * 20 > durationMs;
    const bool seekPastEnd = haveNominal && m_output->seekBaseMs() > durationMs;

    // flac 的整段 MD5：截断会让 MD5 同样不符，所以「解不到标称长度」时按截断处理，
    // 只有「解到了标称长度却对不上」才是流内坏帧。
    if (m_md5Mismatch && !shortOfNominal && !seekPastEnd) {
        setError(sdk::ErrorCode::DataCorrupted, "flac stream md5 mismatch");
        return;
    }

    if (shortOfNominal || seekPastEnd) {
        char detail[128];
        if (seekPastEnd && !shortOfNominal) {
            std::snprintf(detail, sizeof(detail), "seek target %llu ms exceeds nominal %llu ms",
                          static_cast<unsigned long long>(m_output->seekBaseMs()),
                          static_cast<unsigned long long>(durationMs));
        } else {
            std::snprintf(detail, sizeof(detail), "decoded %llu ms of nominal %llu ms",
                          static_cast<unsigned long long>(measuredMs),
                          static_cast<unsigned long long>(durationMs));
        }
        setError(sdk::ErrorCode::DataTruncated, detail);
        return;
    }

    m_state.store(StreamDecoderState::EOS);
}

void PlaybackTaskPump::setError(sdk::ErrorCode code, const char *detail)
{
    {
        std::lock_guard<std::mutex> lock(m_errorMutex);
        m_errorDetail = (detail != nullptr) ? detail : "";
    }
    m_errorCode.store(code);
    m_state.store(StreamDecoderState::ERROR);
}

bool PlaybackTaskPump::cancelRequested() const
{
    return m_stopRequest.load() || m_abortDecode.load() || m_seekRequestMs.load() >= 0;
}

bool PlaybackTaskPump::canDecode() const
{
    StreamDecoderState currentState = m_state.load();

    // 未启动或已结束
    if (currentState == StreamDecoderState::IDLE || currentState == StreamDecoderState::EOS
        || currentState == StreamDecoderState::ERROR) {
        return false;
    }

    // 停止或 seek 请求
    if (cancelRequested()) {
        return false;
    }

    // ring 无空间
    const size_t minSpace = calculateMinWriteSpace(m_codecID);

    if (m_ring->availableWrite() < minSpace) {
        return false;
    }

    return true;
}

bool PlaybackTaskPump::isLivePassthrough() const
{
    return m_output->durationMs() == 0 && m_extractor != nullptr
        && m_extractor->supportsLiveReconnect();
}

PlaybackTaskPump::ReconnectResult PlaybackTaskPump::reconnectForLiveCore()
{
    // P3 重连状态机（doc/live-source-spec.md §5.2/§5.3，#149/#150 / ADR 0007）：
    // 状态机（预算、等待、终局）归解码线程；提取器只执行无状态重开原语。
    for (int attempt = 0; attempt < 3; ++attempt) {
        // 1 s 固定间隔：100 ms 分片 ×10，取消 / 新 seek 随时可打断（不裸 sleep）。
        for (int slice = 0; slice < 10; ++slice) {
            if (m_stopRequest.load() || m_abortDecode.load()
                || m_seekRequestMs.load() >= 0) {
                return kReconnectInterrupted;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        if (m_stopRequest.load() || m_abortDecode.load()) {
            return kReconnectInterrupted;
        }
        // 尝试计数仪表：只统计「真正走到重开一步」的尝试。
        m_reconnectAttempts.fetch_add(1, std::memory_order_release);

        // 无状态重开原语：open 失败 = 本次重连失败，计入预算。
        if (!m_extractor->reopenConnection()) {
            LOGW("live reconnect attempt %d: reopen failed", attempt + 1);
            continue;
        }

        // 规格一致性准入：重开后的流身份（codec + AudioSpec 身份字段 + 标称时长）
        // 与首次 open 一致才成功；不做隐式规格切换。
        const AudioSpec spec = m_extractor->getAudioSpec();
        const AudioSpec &src  = m_output->sourceSpec();
        if (m_extractor->getAudioCodecID() != m_codecID
            || spec.sampleRate != src.sampleRate
            || spec.format != src.format
            || spec.numChannel != src.numChannel
            || spec.bitsPerSample != src.bitsPerSample
            || spec.bytesPerSample != src.bytesPerSample
            || spec.durationMs != src.durationMs) {
            LOGW("live reconnect attempt %d: spec mismatch, counted as failed", attempt + 1);
            continue;
        }
        LOGI("live reconnect attempt %d: reopened and admitted", attempt + 1);
        return kReconnectResumed;
    }
    return kReconnectExhausted;
}

PlaybackTaskPump::EofAction PlaybackTaskPump::handleEofDiagnostics(CodecAdapter &adapter)
{
    // P3 单一入口：EOF 之前先查一次诊断旁路（消费即失效）。LIVE 上 EOF = 供给停滞、
    // 数据源层失败进重连通道；AVERROR_EXIT = 取消；AVERROR_INVALIDDATA = 内容层坏数据。
    int readErr         = 0;
    const bool hasDiag  = (m_extractor != nullptr) && m_extractor->consumeLastReadError(&readErr);
    if (hasDiag && isLivePassthrough() && readErr != AVERROR_EXIT
        && readErr != AVERROR_INVALIDDATA) {
        const ReconnectResult rc = reconnectForLiveCore();
        if (rc == kReconnectResumed) {
            if (!adapter.onReconnected()) {
                setError(sdk::ErrorCode::FileOpenFailed,
                         "live source reconnect budget exhausted");
                return EofAction::Error;
            }
            return EofAction::ContinueLoop;
        }
        if (rc == kReconnectExhausted) {
            setError(sdk::ErrorCode::FileOpenFailed,
                     "live source reconnect budget exhausted");
            return EofAction::Error;
        }
        return EofAction::ContinueLoop; // stop / 取消 / 新 seek
    }
    return EofAction::NotHandled;
}

void PlaybackTaskPump::recordFirstDelivery(const PcmOutputStage::WriteResult &result)
{
    if (!result.firstDelivery) {
        return;
    }
    // 并行判据的结构证据：首帧交付那一刻供给序列走到哪。
    // 采样顺序与旧 writeDecodedBytes 一致：先包数，再重采一次持有峰值。
    m_packetsPulledAtFirstPcm.store(m_packetsPulled.load());
    refreshHeldPeak();
}

void PlaybackTaskPump::threadFunc()
{
    // 所有出口（含早退）都置退出标记：退役槽据此做非阻塞回收（规格 §5）。
    struct ExitMarker {
        explicit ExitMarker(std::atomic<bool> &flag)
            : finished(flag)
        {
        }
        ~ExitMarker() { finished.store(true, std::memory_order_release); }
        std::atomic<bool> &finished;
    } exitMarker(m_threadFinished);

    if (m_ring == nullptr || m_extractor == nullptr) {
        setError(sdk::ErrorCode::DecodeInitFailed, "decoder thread without ring or extractor");
        return;
    }

    // 新段起点的清零只在这一处：解码线程是 ring 的唯一生产者，也是唯一能 reset 的人。
    m_output->beginNewSegment();

    std::unique_ptr<CodecAdapter> adapter = createCodecAdapter(
        m_codecID, m_extractor, this, m_output->sourceSpec(), &m_abortDecode);
    if (!adapter) {
        // 提取器既不属于任何增量分支（既无包工厂也无 DataSource），按解码失败汇总。
        setError(sdk::ErrorCode::DataCorrupted, "decode failed");
        if (m_stopRequest.load()) {
            m_state.store(StreamDecoderState::IDLE);
        }
        return;
    }
    if (!adapter->open()) {
        setError(sdk::ErrorCode::DecodeInitFailed, adapter->initErrorDetail());
        return;
    }

    bool flushIssued = false;
    bool flushOk     = true;

    for (;;) {
        if (m_stopRequest.load()) {
            break;
        }

        const int64_t seekMs = m_seekRequestMs.exchange(-1);
        if (seekMs >= 0) {
            // P3 归零例外的实现层短路（#153 D21）：无限流上任何 seek 都静默忽略，
            // 不进 SEEKING、不改段基准（重放路径的 av_seek_frame 必败会被误变 EOS）。
            if (adapter->liveSeekShortCircuit() && isLivePassthrough()) {
                continue;
            }
            m_state.store(StreamDecoderState::SEEKING);
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
            const uint64_t targetMs = static_cast<uint64_t>(seekMs);
            m_output->beginSeek(targetMs, adapter->replayOnSeek());
            if (!adapter->clearAbortAfterSeek()) {
                m_abortDecode.store(false);
            }

            const AudioSpec &sourceSpec = m_output->sourceSpec();
            if (adapter->markDecodingBeforeSeek()) {
                // FFmpeg 重放档：先置 DECODING，再重建游标/解码器；重建失败是错误出口。
                m_state.store(StreamDecoderState::DECODING);
                if (!adapter->seekTo(sourceSpec, targetMs)) {
                    setError(sdk::ErrorCode::DataCorrupted, adapter->reinitErrorDetail());
                    break;
                }
            } else {
                const bool ok = adapter->seekTo(sourceSpec, targetMs);
                if (!ok) {
                    const uint64_t durationMs = m_output->durationMs();
                    if (adapter->seekFailureChecksPastEnd() && durationMs > 0
                        && targetMs > durationMs) {
                        // 目标超出可解内容：不新增拒绝出口，交给 EOS 汇总（#49）。
                        m_abortDecode.store(false);
                        finishAtEndOfStream();
                        break;
                    }
                    setError(sdk::ErrorCode::DataCorrupted, adapter->seekErrorDetail());
                    break;
                }
                if (adapter->clearAbortAfterSeek()) {
                    m_abortDecode.store(false);
                }
                m_state.store(StreamDecoderState::DECODING);
            }
            flushIssued = false;
            flushOk     = true;
            continue;
        }

        // 取消位已置但还没取到 seek 目标：可能是 stop（上面已处理）或新 seek 正在路上。
        if (m_abortDecode.load()) {
            if (m_seekRequestMs.load() >= 0) {
                continue;
            }
            break;
        }

        // 背压停在解码线程：ring 写不下就先不拉下一块（连带暂停提取器）。
        // 只有逐包 pull 的 PCM / FFmpeg 旧循环有这道门；FLAC / Vorbis 沿用旧节拍，
        // 由输出阶段写 ring 时等待空间（ring 小于 minSpace 也不会自锁）。
        if (adapter->usesBackpressureGate()
            && m_ring->availableWrite() < calculateMinWriteSpace(m_codecID)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }

        SourcePcmChunk chunk;
        const CodecAdapter::Status status = adapter->nextChunk(chunk);

        if (status == CodecAdapter::Status::Chunk) {
            if (chunk.layout == SourcePcmChunk::Layout::Planar) {
                // 与旧 onAudioDecodeCallback 的两道门相同：停止先置取消位，取消则丢弃这一帧。
                if (m_stopRequest.load()) {
                    m_abortDecode.store(true);
                    adapter->releaseChunk();
                    continue;
                }
                if (cancelRequested()) {
                    adapter->releaseChunk();
                    continue;
                }
            }

            const PcmOutputStage::WriteResult wr = m_output->writeChunk(chunk, *this);
            recordFirstDelivery(wr);

            if (chunk.layout == SourcePcmChunk::Layout::Planar) {
                if (wr.outcome == PcmOutputStage::WriteOutcome::ResamplerInitFailed) {
                    setError(sdk::ErrorCode::DecodeInitFailed, "resample init failed");
                } else if (wr.outcome == PcmOutputStage::WriteOutcome::ResamplerFailed) {
                    setError(sdk::ErrorCode::DataCorrupted, "resample failed");
                } else if (wr.outcome == PcmOutputStage::WriteOutcome::Ok) {
                    // 跳帧之后又解出了数据 → 这一次是「坏帧」而不是「截断」。
                    if (m_pendingFrameSkip) {
                        m_pendingFrameSkip       = false;
                        m_frameSkipWithDataAfter = true;
                    }
                }
                adapter->releaseChunk();
                continue;
            }

            // Interleaved（PCM 包）：写入失败沿用旧 PCM 分支的取消/失败分支。
            if (wr.outcome == PcmOutputStage::WriteOutcome::ResamplerFailed) {
                setError(sdk::ErrorCode::DataCorrupted, "resample failed");
            }
            adapter->releaseChunk();
            const bool written = (wr.outcome == PcmOutputStage::WriteOutcome::Ok
                                  || wr.outcome == PcmOutputStage::WriteOutcome::NoFrame);
            if (!written) {
                if (m_stopRequest.load()) {
                    break;
                }
                if (m_seekRequestMs.load() >= 0) {
                    continue;
                }
                setError(sdk::ErrorCode::DataCorrupted, "decode failed");
                break;
            }
            continue;
        }

        if (status == CodecAdapter::Status::Continue) {
            adapter->releaseChunk();
            continue;
        }

        if (status == CodecAdapter::Status::HoleSkipped) {
            // 坏页/坏包：记账后继续读下一块，EOS 处汇总成一条 DataCorrupted。
            noteSkippedFrame();
            adapter->releaseChunk();
            continue;
        }

        if (status == CodecAdapter::Status::Error) {
            adapter->releaseChunk();
            if (m_stopRequest.load()) {
                break;
            }
            if (m_seekRequestMs.load() >= 0) {
                m_abortDecode.store(false);
                continue;
            }
            setError(sdk::ErrorCode::DataCorrupted, adapter->decodeErrorDetail());
            break;
        }

        // EndOfStream
        if (adapter->needsFlush()) {
            if (!flushIssued) {
                if (adapter->usesReadDiagnostics()) {
                    const EofAction act = handleEofDiagnostics(*adapter);
                    if (act == EofAction::ContinueLoop) {
                        continue;
                    }
                    if (act == EofAction::Error) {
                        break;
                    }
                }
                flushIssued = true;
                flushOk     = adapter->flush();
                continue;
            }
            // 冲刷出的帧已交付完：先看取消/新 seek，再看冲刷失败，最后 EOS 汇总。
            if (m_stopRequest.load()) {
                break;
            }
            if (m_seekRequestMs.load() >= 0) {
                m_abortDecode.store(false);
                continue;
            }
            if (!flushOk) {
                setError(sdk::ErrorCode::DataCorrupted, "decode flush failed");
                break;
            }
            m_md5Mismatch = adapter->md5Mismatch();
            finishAtEndOfStream();
            break;
        }

        if (adapter->usesReadDiagnostics()) {
            const EofAction act = handleEofDiagnostics(*adapter);
            if (act == EofAction::ContinueLoop) {
                continue;
            }
            if (act == EofAction::Error) {
                break;
            }
            // PCM 逐包分支的 EOS：取消优先于 EOS 汇总。
            if (m_stopRequest.load() || m_abortDecode.load()) {
                break;
            }
            m_md5Mismatch = adapter->md5Mismatch();
            finishAtEndOfStream();
            break;
        }

        // FLAC / Vorbis 直接 EOS：EOS 汇总前先问整段 MD5（FLAC）/ 恒 false（Vorbis）。
        m_md5Mismatch = adapter->md5Mismatch();
        finishAtEndOfStream();
        break;
    }

    if (m_stopRequest.load()) {
        m_state.store(StreamDecoderState::IDLE);
    }
}
