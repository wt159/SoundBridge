#include "PcmOutputStage.h"
#include "ExtractorHelper.hpp"
#include "LogWrapper.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

#define LOG_TAG "PcmOutputStage"

namespace {
bool shouldTrustExtractorPcmFormat(AudioCodecID codecId)
{
    return codecId == AUDIO_CODEC_ID_NONE || codecId == AUDIO_CODEC_ID_FLAC
        || codecId == AUDIO_CODEC_ID_VORBIS;
}
} // namespace

PcmOutputStage::PcmOutputStage(AudioRingBuffer *ring, const AudioSpec &devSpec)
    : m_ring(ring)
    , m_devSpec(devSpec)
    , m_srcSpec()
    , m_bytesPerMs(0)
    , m_lazyResample()
    , m_firstDecodeFrame(true)
    , m_interleaveBuf()
    , m_resampleBuf()
    , m_seekDiscardBytes(0)
    , m_processedBytes(0)
    , m_segmentBaseBytes(0)
    , m_pendingSeekBaseMs(0)
    , m_decodedFrames(0)
    , m_decodedRate(0)
    , m_pcmFrameBytes(0)
    , m_seekBaseMs(0)
    , m_startClock()
    , m_firstPcmNoted(false)
    , m_startToFirstPcmUs(0)
{
}

PcmOutputStage::~PcmOutputStage() { }

std::shared_ptr<AudioResample> PcmOutputStage::createResampler()
{
    AudioSpec inSpec  = m_srcSpec;
    AudioSpec outSpec = m_devSpec;
    inSpec.samples    = 1024;
    auto r            = std::make_shared<AudioResample>(inSpec, outSpec);
    if (!r || r->initCheck() != sdk_utils::OK) {
        LOGE("lazy resample init failed");
        return nullptr;
    }
    LOGI("lazy resample init ok, format=%d", m_srcSpec.format);
    return r;
}

bool PcmOutputStage::deviceSpecSupportsResample() const
{
    return m_devSpec.sampleRate > 0 && m_devSpec.numChannel > 0 && m_devSpec.bytesPerSample > 0
        && m_devSpec.format != AudioFormatUnknown;
}

void PcmOutputStage::resetDeliveryObservation()
{
    m_startClock    = std::chrono::steady_clock::now();
    m_firstPcmNoted = false;
    m_startToFirstPcmUs.store(0);
}

PcmOutputStage::InitOutcome PcmOutputStage::beginTask(ExtractorHelper *extractor,
                                                      AudioCodecID codecId)
{
    m_srcSpec = extractor->getAudioSpec();

    if (!shouldTrustExtractorPcmFormat(codecId)) {
        m_srcSpec.format         = AudioFormatUnknown;
        m_srcSpec.bytesPerSample = 0;
    }

    m_bytesPerMs = static_cast<uint64_t>(m_srcSpec.sampleRate)
        * static_cast<uint64_t>(m_srcSpec.numChannel)
        * static_cast<uint64_t>(m_srcSpec.bytesPerSample) / 1000;

    m_lazyResample     = Optional<Lazy<std::shared_ptr<AudioResample>>>();
    m_firstDecodeFrame = true;
    // 规格 6.2 S3：工厂无条件建。声明值恰好等于 device spec 时也要建——首帧的实测值
    // 可能还要覆盖它。设备规格没有 PCM 格式时不建：没有重采样目标格式，建了也只会 init 失败。
    if (!deviceSpecSupportsResample()) {
        LOGW("device spec has no pcm format, resampling disabled");
    } else {
        m_lazyResample.emplace(
            [this]() -> std::shared_ptr<AudioResample> { return createResampler(); });
        if (!(m_srcSpec == m_devSpec)) {
            if (m_srcSpec.format != AudioFormatUnknown) {
                auto r = m_lazyResample->Value();
                if (r == nullptr) {
                    return InitOutcome::ResamplerInitFailed;
                }
            } else {
                LOGI("srcSpec format unknown, defer resample init to first decode callback");
            }
        }
    }

    m_seekDiscardBytes = 0;
    m_processedBytes   = 0;
    // 新任务 = 新段：位置从 0 起算（切歌后不复用旧曲的已消费字节）。
    m_segmentBaseBytes.store(0);
    m_pendingSeekBaseMs = 0;
    m_decodedFrames     = 0;
    m_seekBaseMs        = 0;
    // 解出量的计量：源格式每帧字节数与采样率；format 未知的容器在首帧回调里回填。
    m_decodedRate       = static_cast<uint32_t>(m_srcSpec.sampleRate);
    m_pcmFrameBytes
        = static_cast<size_t>(m_srcSpec.numChannel) * static_cast<size_t>(m_srcSpec.bytesPerSample);
    return InitOutcome::Ok;
}

void PcmOutputStage::beginNewSegment()
{
    applySegmentBase(0);
    m_ring->reset();
}

void PcmOutputStage::beginSeek(uint64_t targetMs, bool replaySourceDiscard)
{
    // 段基准先于 ring 归零更新：消费端此刻看到的是「目标 + 旧段已读」的短暂高估，
    // 而不是掉回 0（后者正是段基准必须离开 ring 的原因）。
    applySegmentBase(targetMs);
    m_ring->reset();
    m_processedBytes   = 0;
    m_seekDiscardBytes = 0;
    if (replaySourceDiscard && m_bytesPerMs != 0) {
        // 位置口径与丢弃口径分开：ring 里是「写进去的那一档」PCM，
        // m_seekDiscardBytes 数的是重采样之前的源格式 PCM，两者不互相换算。
        m_seekDiscardBytes = static_cast<size_t>(targetMs) * m_bytesPerMs;
    }
    m_decodedFrames = 0;
    m_seekBaseMs    = targetMs;
}

uint64_t PcmOutputStage::positionBytesPerMs() const
{
    if (m_bytesPerMs == 0) {
        return 0;
    }
    // ring 里装的是「写进去的那一档」PCM：重采样生效时是设备格式，否则是源格式。
    // 判断条件与 writeChunk 建重采样器的条件一致（同一份 spec 比较）。
    if (!deviceSpecSupportsResample() || (m_srcSpec == m_devSpec)) {
        return m_bytesPerMs;
    }
    return static_cast<uint64_t>(m_devSpec.sampleRate) * static_cast<uint64_t>(m_devSpec.numChannel)
        * static_cast<uint64_t>(m_devSpec.bytesPerSample) / 1000;
}

void PcmOutputStage::applySegmentBase(uint64_t targetMs)
{
    const uint64_t bytesPerMs = positionBytesPerMs();
    if (bytesPerMs == 0) {
        // 首帧之前还不知道 PCM 格式（mp3 / aac 等容器头不声明 bytesPerSample），
        // 算不出字节基准。先寄存目标，等首帧确定字节口径后补算。
        m_segmentBaseBytes.store(0);
        m_pendingSeekBaseMs = targetMs;
        return;
    }
    m_segmentBaseBytes.store(targetMs * bytesPerMs);
    m_pendingSeekBaseMs = 0;
}

uint64_t PcmOutputStage::positionMs() const
{
    const uint64_t bytesPerMs = positionBytesPerMs();
    if (bytesPerMs == 0 || m_ring == nullptr) {
        return 0;
    }
    // 规格 #55 第 3 节：segmentBaseBytes 是消费端 O(1) 段基准，与 ring 分开存。
    // ring 的 readPos() 只数「本段内被消费端取走的字节」，seek 时会归零；
    // 两者相加才是全程单调的位置，单独用任何一个都会在 seek / 切歌时跳数字。
    const uint64_t consumedThisSegment = m_ring->readPos();
    return (m_segmentBaseBytes.load(std::memory_order_relaxed) + consumedThisSegment) / bytesPerMs;
}

uint64_t PcmOutputStage::measuredMs() const
{
    if (!hasNominalTimeline()) {
        return 0;
    }
    return m_seekBaseMs + m_decodedFrames * 1000 / static_cast<uint64_t>(m_decodedRate);
}

PcmOutputStage::WriteResult PcmOutputStage::writeChunk(const SourcePcmChunk &chunk,
                                                       const DecodeCancelProbe &cancel)
{
    WriteResult result;

    if (chunk.layout == SourcePcmChunk::Layout::Planar) {
        // 规格 6.2 S3：采样率/声道以解码首帧实测为准，且必须**无条件**覆盖。
        if (m_firstDecodeFrame && chunk.spec.sampleRate > 0 && chunk.spec.numChannel > 0
            && chunk.spec.bytesPerSample > 0 && chunk.spec.format != AudioFormatUnknown) {
            m_firstDecodeFrame = false;

            AudioSpec frameSpec;
            frameSpec.sampleRate     = chunk.spec.sampleRate;
            frameSpec.numChannel     = chunk.spec.numChannel;
            frameSpec.format         = chunk.spec.format;
            frameSpec.bytesPerSample = chunk.spec.bytesPerSample;
            frameSpec.bitsPerSample  = chunk.spec.bitsPerSample;

            if (!(m_srcSpec == frameSpec) || m_srcSpec.bytesPerSample != frameSpec.bytesPerSample) {
                m_srcSpec.sampleRate     = frameSpec.sampleRate;
                m_srcSpec.numChannel     = frameSpec.numChannel;
                m_srcSpec.format         = frameSpec.format;
                m_srcSpec.bytesPerSample = frameSpec.bytesPerSample;
                m_srcSpec.bitsPerSample  = frameSpec.bitsPerSample;
                m_bytesPerMs             = static_cast<uint64_t>(m_srcSpec.sampleRate)
                    * static_cast<uint64_t>(m_srcSpec.numChannel)
                    * static_cast<uint64_t>(m_srcSpec.bytesPerSample) / 1000;

                // 覆盖后按新规格重建：原先可能已按声明值建过，留着就是拿错参数做重采样。
                // 与设备规格相等就把工厂丢掉（不需要重采样）。
                m_lazyResample = Optional<Lazy<std::shared_ptr<AudioResample>>>();
                if (!(m_srcSpec == m_devSpec) && deviceSpecSupportsResample()) {
                    m_lazyResample.emplace(
                        [this]() -> std::shared_ptr<AudioResample> { return createResampler(); });
                    if (m_lazyResample->Value() == nullptr) {
                        result.outcome = WriteOutcome::ResamplerInitFailed;
                        return result;
                    }
                }
            }
        }

        // seek 发生在首帧之前：此刻字节口径已经确定，把当时寄存的段基准补上。
        if (m_pendingSeekBaseMs != 0) {
            const uint64_t bytesPerMs = positionBytesPerMs();
            if (bytesPerMs != 0) {
                m_segmentBaseBytes.store(m_pendingSeekBaseMs * bytesPerMs);
                m_pendingSeekBaseMs = 0;
            }
        }

        const size_t frameBytes = static_cast<size_t>(chunk.spec.samples)
            * static_cast<size_t>(chunk.spec.numChannel)
            * static_cast<size_t>(chunk.spec.bytesPerSample);
        if (frameBytes == 0 || chunk.lineData == nullptr) {
            result.outcome = WriteOutcome::NoFrame;
            return result;
        }

        // 首帧的真实规格：解码器说了算，EOS 汇总的换算基准跟着它走。
        if (chunk.spec.sampleRate > 0 && chunk.spec.numChannel > 0
            && chunk.spec.bytesPerSample > 0) {
            m_decodedRate   = static_cast<uint32_t>(chunk.spec.sampleRate);
            m_pcmFrameBytes = static_cast<size_t>(chunk.spec.numChannel)
                * static_cast<size_t>(chunk.spec.bytesPerSample);
        }

        // planar → interleaved：重采样之前统一交错口径。
        m_interleaveBuf.resize(frameBytes);
        size_t offset = 0;
        for (size_t i = 0; i < static_cast<size_t>(chunk.spec.samples); ++i) {
            for (int ch = 0; ch < chunk.spec.numChannel; ++ch) {
                std::memcpy(m_interleaveBuf.data() + offset,
                            chunk.lineData[ch] + static_cast<size_t>(chunk.spec.bytesPerSample) * i,
                            static_cast<size_t>(chunk.spec.bytesPerSample));
                offset += static_cast<size_t>(chunk.spec.bytesPerSample);
            }
        }

        result.outcome = writeDecodedBytes(m_interleaveBuf.data(), frameBytes, cancel, result);
        return result;
    }

    // Interleaved（PCM 包）：字节本身就是最终布局。
    result.outcome = writeDecodedBytes(chunk.data, chunk.size, cancel, result);
    return result;
}

PcmOutputStage::WriteOutcome PcmOutputStage::writeDecodedBytes(const char *pcm, size_t pcmSize,
                                                               const DecodeCancelProbe &cancel,
                                                               WriteResult &result)
{
    if (pcm == nullptr || pcmSize == 0) {
        return WriteOutcome::Ok;
    }

    size_t skipped = 0;
    if (m_seekDiscardBytes > m_processedBytes) {
        size_t remainDiscard = m_seekDiscardBytes - m_processedBytes;
        if (remainDiscard >= pcmSize) {
            m_processedBytes += pcmSize;
            return WriteOutcome::Ok;
        }
        skipped           = remainDiscard;
        m_processedBytes += skipped;
    }

    const char *writePtr = pcm + skipped;
    size_t writeLen      = pcmSize - skipped;

    if (m_pcmFrameBytes > 0) {
        m_decodedFrames += static_cast<uint64_t>(writeLen / m_pcmFrameBytes);
    }

    const char *outData = writePtr;
    size_t outLen       = writeLen;
    std::shared_ptr<AudioResample> resamplePtr
        = m_lazyResample.isInit() && m_lazyResample->IsValueCreated() ? m_lazyResample->Value()
                                                                      : nullptr;
    if (resamplePtr != nullptr && writeLen > 0) {
        uint64_t numerator = static_cast<uint64_t>(writeLen)
            * static_cast<uint64_t>(m_devSpec.sampleRate)
            * static_cast<uint64_t>(m_devSpec.numChannel)
            * static_cast<uint64_t>(m_devSpec.bytesPerSample);
        uint64_t denominator = static_cast<uint64_t>(m_srcSpec.sampleRate)
            * static_cast<uint64_t>(m_srcSpec.numChannel)
            * static_cast<uint64_t>(m_srcSpec.bytesPerSample);
        size_t estimate
            = (denominator == 0) ? writeLen : static_cast<size_t>(numerator / denominator + 4096);
        if (estimate < writeLen) {
            estimate = writeLen;
        }
        m_resampleBuf.resize(estimate);
        size_t resampleLen = estimate;
        int ret
            = resamplePtr->resample((void *)writePtr, writeLen, m_resampleBuf.data(), &resampleLen);
        if (ret < 0 && resampleLen > estimate) {
            // 容量不足：resample 在写 out 前以回填所需容量返回负值，按需扩容重试一次。
            const size_t grown = resampleLen;
            m_resampleBuf.resize(grown);
            size_t retryLen = grown;
            ret         = resamplePtr->resample((void *)writePtr, writeLen, m_resampleBuf.data(),
                                                &retryLen);
            resampleLen = retryLen;
        }
        if (ret < 0) {
            LOG_ERROR(LOG_TAG, "resample failed: %d", ret);
            return WriteOutcome::ResamplerFailed;
        }
        outData = m_resampleBuf.data();
        outLen  = resampleLen;
    }

    size_t written = 0;
    while (written < outLen) {
        if (cancel.cancelRequested()) {
            return WriteOutcome::Canceled;
        }
        size_t avail = m_ring->availableWrite();
        if (avail == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        size_t once = std::min(avail, outLen - written);
        size_t got  = m_ring->write(outData + written, once);
        if (got == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        written += got;
    }

    // 观测点：start() → 首次把 PCM 交给消费端（ring 写入成功）。
    // 只记第一次；seek 之后的重新起算不属于首播延迟（规格第 5 节）。
    if (!m_firstPcmNoted && written > 0) {
        m_firstPcmNoted = true;
        const std::chrono::steady_clock::duration elapsed
            = std::chrono::steady_clock::now() - m_startClock;
        const uint64_t elapsedUs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count());
        m_startToFirstPcmUs.store(elapsedUs);
        result.firstDelivery          = true;
        result.firstDeliveryElapsedUs = elapsedUs;
    }

    m_processedBytes += (pcmSize - skipped);
    return WriteOutcome::Ok;
}
