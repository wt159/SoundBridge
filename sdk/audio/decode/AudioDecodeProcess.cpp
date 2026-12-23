#include "AudioDecodeProcess.h"
#include "CodecAdapter.h"
#include "ExtractorHelper.hpp"
#include "LogWrapper.h"
#include <cstring>
#include <memory>
#include <string>

#define LOG_TAG "AudioDecodeProcess"

using namespace sdk_utils;

namespace {

// 包记账观察者：量测仪器只关心「总共从包工厂拉了多少包」，
// 分配字节记账属于播放链的峰值观测，这里不记。
class PacketCountObserver : public DecodeSupplyObserver {
public:
    PacketCountObserver()
        : m_pulled(0)
    {
    }

    void onPacketAcquired(size_t bytes) override { (void)bytes; }
    void onPacketReleased(size_t bytes) override { (void)bytes; }
    void onPacketPulled(size_t totalPulled) override { m_pulled = totalPulled; }

    size_t pulled() const { return m_pulled; }

private:
    size_t m_pulled;
};

// 量测仪器的适配器协议宿主：没有 LIVE 重连 / 取消 / 背压语义，
// 只承接 EOS 协议里的冲刷失败出口。
class ProcessHost : public CodecAdapterHost {
public:
    ProcessHost()
        : m_failed(false)
        , m_error()
    {
    }

    bool failed() const { return m_failed; }
    const std::string &error() const { return m_error; }

    bool livePassthrough() const override { return false; }
    uint64_t durationMs() const override { return 0; }
    void enterSeeking() override { }
    void beginOutputSeek(uint64_t targetMs, bool replay) override
    {
        (void)targetMs;
        (void)replay;
    }
    void clearAbort() override { }
    void markDecoding() override { }
    EofDiagnosis diagnoseEof(CodecAdapter &adapter) override
    {
        (void)adapter;
        return EofDiagnosis::NotHandled;
    }
    bool stopRequested() const override { return false; }
    bool abortRequested() const override { return false; }
    bool seekPending() const override { return false; }
    void finishAtEndOfStream(bool md5Mismatch) override { (void)md5Mismatch; }
    void reportError(const char *detail) override
    {
        m_failed = true;
        m_error  = (detail != nullptr) ? detail : "";
    }

private:
    bool m_failed;
    std::string m_error;
};

} // namespace

AudioDecodeProcess::AudioDecodeProcess(ExtractorHelper *extractor)
    : m_extractor(extractor)
    , m_decSize(0)
    , m_payloadPacketCount(0)
{
    m_decBufVec.clear();
    m_spec    = m_extractor->getAudioSpec();
    m_codecID = m_extractor->getAudioCodecID();
    LOG_INFO(LOG_TAG, "m_codecID: %#x", m_codecID);
    m_initCheck = init();
    if (m_initCheck < OK) {
        LOG_ERROR(LOG_TAG, "init failed");
    }
}

AudioDecodeProcess::~AudioDecodeProcess() { }

void AudioDecodeProcess::appendPlanarChunk(const SourcePcmChunk &chunk)
{
    const AudioSpec &spec           = chunk.spec;
    const size_t samples            = static_cast<size_t>(spec.samples);
    const int channels              = spec.numChannel;
    const size_t bytesPerSample     = static_cast<size_t>(spec.bytesPerSample);
    const size_t size               = samples * static_cast<size_t>(channels) * bytesPerSample;
    AudioBuffer::AudioBufferPtr buf = std::make_shared<AudioBuffer>(size);
    off64_t offset                  = 0;
    for (size_t i = 0; i < samples; ++i) {
        for (int ch = 0; ch < channels; ++ch) {
            if (chunk.lineData != nullptr && chunk.lineData[ch] != nullptr && bytesPerSample > 0) {
                std::memcpy(buf->data() + offset, chunk.lineData[ch] + bytesPerSample * i,
                            bytesPerSample);
            }
            offset += static_cast<off64_t>(bytesPerSample);
        }
    }
    m_spec     = spec;
    m_decSize += static_cast<size_t>(offset);
    m_decBufVec.push_back(buf);
}

void AudioDecodeProcess::appendInterleavedChunk(const SourcePcmChunk &chunk)
{
    AudioBuffer::AudioBufferPtr buf = std::make_shared<AudioBuffer>(chunk.size);
    if (chunk.size > 0 && chunk.data != nullptr) {
        std::memcpy(buf->data(), chunk.data, chunk.size);
    }
    m_decSize += chunk.size;
    m_decBufVec.push_back(buf);
}

void AudioDecodeProcess::mergeDecodeBuffer(AudioBufferPtr &outBuf,
                                           std::vector<AudioBuffer::AudioBufferPtr> &inBufVec)
{
    size_t size = 0;
    for (auto &buf : inBufVec) {
        size += buf->size();
    }
    LOGI("mergeDecodeBuffer size: %ld", size);
    outBuf         = std::make_shared<AudioBuffer>(size);
    off64_t offset = 0;
    for (auto &buf : inBufVec) {
        outBuf->setData(offset, buf->size(), buf->data());
        offset += buf->size();
    }
}

void AudioDecodeProcess::finalizeDecodeBuffer()
{
    mergeDecodeBuffer(m_decBuf, m_decBufVec);
    m_decBufVec.clear();
    size_t bytesPreMs = m_spec.sampleRate * m_spec.numChannel * m_spec.bytesPerSample;
    if (bytesPreMs == 0) {
        // #21：一帧都没解出来时 bytesPerSample 可能仍是 0（mp3/ogg 的 spec 允许未知），
        // 这里不能除，否则整除崩溃；时长留 0，语义交给 #15 定案。
        LOG_WARNING(LOG_TAG, "bytesPerMs is 0 (no decoded frame), durationMs left 0");
        m_spec.durationMs = 0;
    } else {
        m_spec.durationMs = m_decSize * 1000 / bytesPreMs;
    }
}

status_t AudioDecodeProcess::init()
{
    // 与播放任务泵同一条解码接缝（GLOSSARY「码流适配器」）：按 codec 与供给形态选适配器，
    // 逐块拉取源格式 PCM 块直到 EOS；FFmpeg 适配器在 EOS 处需要补一次 flush() 取完延迟帧。
    const AudioSpec sourceSpec = m_spec;
    PacketCountObserver observer;
    std::unique_ptr<CodecAdapter> adapter
        = createCodecAdapter(m_codecID, m_extractor, &observer, sourceSpec, nullptr);
    if (!adapter) {
        LOG_ERROR(LOG_TAG, "no codec adapter for codec %#x", m_codecID);
        return INVALID_OPERATION;
    }
    if (!adapter->open()) {
        LOG_ERROR(LOG_TAG, "%s", adapter->initErrorDetail());
        return INVALID_OPERATION;
    }

    ProcessHost host;
    for (;;) {
        SourcePcmChunk chunk;
        const CodecAdapter::Status status = adapter->nextChunk(chunk);
        if (status == CodecAdapter::Status::Chunk) {
            if (chunk.layout == SourcePcmChunk::Layout::Planar) {
                appendPlanarChunk(chunk);
            } else {
                appendInterleavedChunk(chunk);
            }
            adapter->releaseChunk();
            continue;
        }
        if (status == CodecAdapter::Status::Continue
            || status == CodecAdapter::Status::HoleSkipped) {
            adapter->releaseChunk();
            continue;
        }
        if (status == CodecAdapter::Status::Error) {
            adapter->releaseChunk();
            LOG_ERROR(LOG_TAG, "%s", adapter->decodeErrorDetail());
            return INVALID_OPERATION;
        }
        // EndOfStream：适配器协议决定是否先冲刷并回到主循环（FFmpeg 补一次 flush）。
        if (adapter->endOfStream(host) == CodecAdapter::LoopAction::Continue) {
            continue;
        }
        if (host.failed()) {
            LOG_ERROR(LOG_TAG, "%s", host.error().c_str());
            return INVALID_OPERATION;
        }
        break;
    }
    m_payloadPacketCount = observer.pulled();

    if (m_codecID == AUDIO_CODEC_ID_NONE) {
        // 原始 PCM：包负载就是 interleaved PCM，spec 沿用提取器声明（不按字节重算时长）。
        if (m_decBufVec.empty()) {
            LOGE("packet supply yielded no payload");
            return INVALID_OPERATION;
        }
        mergeDecodeBuffer(m_decBuf, m_decBufVec);
        m_decBufVec.clear();
        m_decSize = m_decBuf->size();
        return NO_ERROR;
    }

    finalizeDecodeBuffer();
    return NO_ERROR;
}
