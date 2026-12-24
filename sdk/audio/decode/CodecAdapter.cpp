#include "CodecAdapter.h"
#include "AudioBuffer.h"
#include "AudioDecode.h"
#include "FLACDecode.h"
#include "LogWrapper.h"
#include "VorbisDecode.h"
#include <algorithm>
#include <cstring>
#include <deque>
#include <vector>

#define LOG_TAG "CodecAdapter"

namespace {

// 适配器交出的 planar 帧的持有副本：回调期间的数据指针只在回调内有效，
// 拉取式 nextChunk 需要把帧保留到调用方消费完。
class PlanarFrameStore {
public:
    PlanarFrameStore()
        : spec()
        , storage()
        , lines()
        , linesValid(false)
    {
    }

    void assign(const AudioDecodeSpec &out)
    {
        spec       = out.spec;
        linesValid = (out.lineData != nullptr);
        storage.clear();
        lines.clear();
        const size_t samples  = static_cast<size_t>(out.spec.samples);
        const int channels    = out.spec.numChannel;
        const size_t bytesPer = static_cast<size_t>(out.spec.bytesPerSample);
        if (!linesValid || samples == 0 || channels <= 0 || bytesPer == 0) {
            return;
        }
        const size_t perChannel = samples * bytesPer;
        storage.resize(perChannel * static_cast<size_t>(channels));
        lines.resize(static_cast<size_t>(channels));
        for (int ch = 0; ch < channels; ++ch) {
            uint8_t *dst = storage.data() + perChannel * static_cast<size_t>(ch);
            if (out.lineData[ch] != nullptr) {
                std::memcpy(dst, out.lineData[ch], perChannel);
            } else {
                std::memset(dst, 0, perChannel);
            }
            lines[static_cast<size_t>(ch)] = dst;
        }
    }

    uint8_t **linePtr() { return linesValid ? lines.data() : nullptr; }
    const AudioSpec &specRef() const { return spec; }
    size_t byteSize() const { return storage.size(); }

private:
    AudioSpec spec;
    std::vector<uint8_t> storage;
    std::vector<uint8_t *> lines;
    bool linesValid;
};

void fillPlanarChunk(PlanarFrameStore &frame, SourcePcmChunk &out)
{
    out.layout   = SourcePcmChunk::Layout::Planar;
    out.spec     = frame.specRef();
    out.lineData = frame.linePtr();
    out.data     = nullptr;
    out.size     = 0;
}

// FLAC：native RA 定位，帧由 libFLAC 回调给出；包记账仍由 FLACDecode 内部完成。
class FlacCodecAdapter : public CodecAdapter, private AudioDecodeCallback {
public:
    FlacCodecAdapter(ExtractorHelper *extractor, DecodeSupplyObserver *observer,
                     std::atomic<bool> *abortFlag)
        : m_extractor(extractor)
        , m_observer(observer)
        , m_abortFlag(abortFlag)
        , m_flac()
        , m_frame()
        , m_frameReady(false)
        , m_initError("flac stream init failed")
    {
    }

    bool open() override
    {
        m_flac.reset(new FLACDecode(this));
        m_flac->setAbortFlag(m_abortFlag);
        DataSourceBase *ds = m_extractor->getDataSource();
        if (m_extractor->packetCount() != 0) {
            if (!m_flac->initFromPacketFactory(m_extractor, m_observer)) {
                m_initError = "flac packet supply init failed";
                return false;
            }
        } else if (ds != nullptr) {
            // 从文件起点喂，而不是 getAudioDataOffset()（元数据之后）。
            // libFLAC 只在读到 STREAMINFO 之后才会做整段 MD5 校验。
            if (!m_flac->initFromDataSource(ds, 0, m_extractor->getDataSize())) {
                m_initError = "flac stream init failed";
                return false;
            }
        } else {
            m_initError = "flac has no packet supply or data source";
            return false;
        }
        return true;
    }

    Status nextChunk(SourcePcmChunk &out) override
    {
        m_frameReady  = false;
        const int ret = m_flac->processOne();
        if (ret == 0) {
            return Status::EndOfStream;
        }
        if (ret < 0) {
            return Status::Error;
        }
        if (m_frameReady) {
            fillPlanarChunk(m_frame, out);
            return Status::Chunk;
        }
        return Status::Continue;
    }

    LoopAction seek(const AudioSpec &sourceSpec, uint64_t targetMs, CodecAdapterHost &host) override
    {
        host.enterSeeking();
        host.beginOutputSeek(targetMs, false);
        host.clearAbort();
        const FLAC__uint64 targetSample
            = static_cast<FLAC__uint64>(targetMs) * sourceSpec.sampleRate / 1000;
        if (!m_flac->seekToSample(targetSample)) {
            if (host.durationMs() > 0 && targetMs > host.durationMs()) {
                // 目标超出可解内容：不新增拒绝出口，交给 EOS 汇总（#49）。
                host.finishAtEndOfStream(false);
                return LoopAction::Stop;
            }
            host.reportError("flac seek failed");
            return LoopAction::Stop;
        }
        host.markDecoding();
        return LoopAction::Continue;
    }

    LoopAction endOfStream(CodecAdapterHost &host) override
    {
        host.finishAtEndOfStream(m_flac->md5MismatchAtEndOfStream());
        return LoopAction::Stop;
    }

    const char *initErrorDetail() const override { return m_initError; }
    const char *decodeErrorDetail() const override { return "flac decode failed"; }

private:
    void onAudioDecodeCallback(AudioDecodeSpec &out) override
    {
        m_frame.assign(out);
        m_frameReady = true;
    }

    void onAudioDecodeSkip() override { }

    ExtractorHelper *m_extractor;
    DecodeSupplyObserver *m_observer;
    std::atomic<bool> *m_abortFlag;
    std::unique_ptr<FLACDecode> m_flac;
    PlanarFrameStore m_frame;
    bool m_frameReady;
    const char *m_initError;
};

// Vorbis：libvorbisfile 直读数据源，坏页返回 OV_HOLE（HoleSkipped）。
class VorbisCodecAdapter : public CodecAdapter, private AudioDecodeCallback {
public:
    VorbisCodecAdapter(ExtractorHelper *extractor, std::atomic<bool> *abortFlag)
        : m_extractor(extractor)
        , m_abortFlag(abortFlag)
        , m_vorbis()
        , m_frame()
        , m_frameReady(false)
        , m_initError("vorbis stream init failed")
    {
    }

    bool open() override
    {
        m_vorbis.reset(new VorbisDecode(this));
        m_vorbis->setAbortFlag(m_abortFlag);
        DataSourceBase *ds = m_extractor->getDataSource();
        if (ds == nullptr) {
            m_initError = "vorbis has no data source";
            return false;
        }
        if (!m_vorbis->initVFFromSource(ds, m_extractor->getDataSize())) {
            m_initError = "vorbis stream init failed";
            return false;
        }
        return true;
    }

    Status nextChunk(SourcePcmChunk &out) override
    {
        m_frameReady  = false;
        const int ret = m_vorbis->decodeOne();
        if (ret == 0) {
            return Status::EndOfStream;
        }
        if (ret < 0) {
            return Status::Error;
        }
        if (ret == kVorbisHoleSkipped) {
            return Status::HoleSkipped;
        }
        if (m_frameReady) {
            fillPlanarChunk(m_frame, out);
            return Status::Chunk;
        }
        return Status::Continue;
    }

    LoopAction seek(const AudioSpec &sourceSpec, uint64_t targetMs, CodecAdapterHost &host) override
    {
        (void)sourceSpec;
        host.enterSeeking();
        host.beginOutputSeek(targetMs, false);
        if (!m_vorbis->seekToMs(targetMs)) {
            if (host.durationMs() > 0 && targetMs > host.durationMs()) {
                // 目标超出可解内容：不新增拒绝出口，交给 EOS 汇总（#49）。
                host.clearAbort();
                host.finishAtEndOfStream(false);
                return LoopAction::Stop;
            }
            host.reportError("vorbis seek failed");
            return LoopAction::Stop;
        }
        // Vorbis 的取消位要在定位成功后才清（失败时保留断点语义）。
        host.clearAbort();
        host.markDecoding();
        return LoopAction::Continue;
    }

    LoopAction endOfStream(CodecAdapterHost &host) override
    {
        host.finishAtEndOfStream(false);
        return LoopAction::Stop;
    }

    const char *initErrorDetail() const override { return m_initError; }
    const char *decodeErrorDetail() const override { return "vorbis decode failed"; }

private:
    void onAudioDecodeCallback(AudioDecodeSpec &out) override
    {
        m_frame.assign(out);
        m_frameReady = true;
    }

    void onAudioDecodeSkip() override { }

    ExtractorHelper *m_extractor;
    std::atomic<bool> *m_abortFlag;
    std::unique_ptr<VorbisDecode> m_vorbis;
    PlanarFrameStore m_frame;
    bool m_frameReady;
    const char *m_initError;
};

// PCM（wav / aiff）：包负载就是 interleaved PCM；包持有跨输出阶段写 ring，
// 直到 releaseChunk() 才释放（与旧 onPacketReleased 的时机一致）。
class PcmCodecAdapter : public CodecAdapter {
public:
    PcmCodecAdapter(ExtractorHelper *extractor, DecodeSupplyObserver *observer)
        : m_extractor(extractor)
        , m_observer(observer)
        , m_cursor()
        , m_packet()
    {
    }

    bool open() override
    {
        m_cursor.reset(new PacketCursor(m_extractor));
        return true;
    }

    Status nextChunk(SourcePcmChunk &out) override
    {
        AudioBuffer::AudioBufferPtr packet;
        if (!m_cursor->nextPacket(packet)) {
            return Status::EndOfStream;
        }
        m_observer->onPacketAcquired(packet->size());
        m_observer->onPacketPulled(m_cursor->packetsProduced());
        m_packet     = packet;
        out.layout   = SourcePcmChunk::Layout::Interleaved;
        out.spec     = AudioSpec();
        out.lineData = nullptr;
        out.data     = packet->data();
        out.size     = packet->size();
        return Status::Chunk;
    }

    void releaseChunk() override
    {
        if (m_packet != nullptr) {
            m_observer->onPacketReleased(m_packet->size());
            m_packet.reset();
        }
    }

    ~PcmCodecAdapter() override { releaseChunk(); }

    LoopAction seek(const AudioSpec &sourceSpec, uint64_t targetMs, CodecAdapterHost &host) override
    {
        (void)sourceSpec;
        // 无限流上任何 seek 都静默忽略：不进 SEEKING、不改段基准（#153 D21）。
        if (host.livePassthrough()) {
            return LoopAction::Continue;
        }
        host.enterSeeking();
        host.beginOutputSeek(targetMs, true);
        host.clearAbort();
        if (m_cursor) {
            m_cursor->rewind();
        }
        host.markDecoding();
        return LoopAction::Continue;
    }

    bool canPull(size_t availableWrite, size_t minWriteSpace) const override
    {
        return availableWrite >= minWriteSpace;
    }

    LoopAction endOfStream(CodecAdapterHost &host) override
    {
        const CodecAdapterHost::EofDiagnosis diagnosis = host.diagnoseEof(*this);
        if (diagnosis == CodecAdapterHost::EofDiagnosis::ContinueLoop) {
            return LoopAction::Continue;
        }
        if (diagnosis == CodecAdapterHost::EofDiagnosis::Stop) {
            return LoopAction::Stop;
        }
        if (host.stopRequested() || host.abortRequested()) {
            return LoopAction::Stop;
        }
        host.finishAtEndOfStream(false);
        return LoopAction::Stop;
    }

    bool onReconnected() override
    {
        if (m_cursor) {
            m_cursor->rewind();
        }
        return true;
    }

private:
    ExtractorHelper *m_extractor;
    DecodeSupplyObserver *m_observer;
    std::unique_ptr<PacketCursor> m_cursor;
    AudioBuffer::AudioBufferPtr m_packet;
};

// FFmpeg 逐包分支（mp3 / aac / mkv / opus 等）：一份包可解出多帧，事件队列
// 保留「帧 / 坏包跳过 / 错误」的产生顺序；包持有到该包的事件消费完才释放。
class FfmpegCodecAdapter : public CodecAdapter, private AudioDecodeCallback {
public:
    FfmpegCodecAdapter(AudioCodecID codecId, ExtractorHelper *extractor,
                       DecodeSupplyObserver *observer, const AudioSpec &sourceSpec)
        : m_codecId(codecId)
        , m_extractor(extractor)
        , m_observer(observer)
        , m_sourceSpec(sourceSpec)
        , m_decode()
        , m_cursor()
        , m_events()
        , m_atEnd(false)
        , m_flushed(false)
        , m_flushOk(true)
        , m_hasCurrentPacket(false)
        , m_currentPacketBytes(0)
        , m_queuedFrameBytes(0)
        , m_initError("ffmpeg packet decoder init failed")
    {
    }

    ~FfmpegCodecAdapter() override
    {
        clearEvents();
        releaseCurrentPacket();
    }

    bool open() override
    {
        std::unique_ptr<AudioDecode> decode = createDecoder();
        if (decode == nullptr) {
            m_initError = "ffmpeg packet decoder init failed";
            return false;
        }
        m_decode = std::move(decode);
        // 新任务从流头开始：提取器可能还停在上一任务读到的位置。
        m_extractor->seekPacketByte(0);
        m_cursor.reset(new PacketCursor(m_extractor));
        return true;
    }

    Status nextChunk(SourcePcmChunk &out) override
    {
        if (m_events.empty()) {
            if (m_flushed || m_atEnd) {
                return Status::EndOfStream;
            }
            AudioBuffer::AudioBufferPtr packet;
            if (!m_cursor->nextPacket(packet)) {
                m_atEnd = true;
                return Status::EndOfStream;
            }
            m_observer->onPacketAcquired(packet->size());
            m_observer->onPacketPulled(m_cursor->packetsProduced());
            m_hasCurrentPacket   = true;
            m_currentPacketBytes = packet->size();
            const int ret        = m_decode->decodePacket(packet);
            if (ret < 0) {
                m_events.push_back(Event(Event::Error));
            }
            if (m_events.empty()) {
                // 这一包没有产出（例如解码器预热）：旧循环释放包后继续拉下一包。
                releaseCurrentPacket();
                return Status::Continue;
            }
        }

        Event &ev = m_events.front();
        if (ev.kind == Event::Frame) {
            fillPlanarChunk(ev.frame, out);
            return Status::Chunk;
        }
        if (ev.kind == Event::Skip) {
            return Status::HoleSkipped;
        }
        return Status::Error;
    }

    void releaseChunk() override
    {
        if (!m_events.empty()) {
            dropFrontEvent();
        }
        if (m_events.empty()) {
            releaseCurrentPacket();
        }
    }

    LoopAction seek(const AudioSpec &sourceSpec, uint64_t targetMs, CodecAdapterHost &host) override
    {
        (void)sourceSpec;
        if (host.livePassthrough()) {
            return LoopAction::Continue;
        }
        host.enterSeeking();
        host.beginOutputSeek(targetMs, true);
        host.clearAbort();
        // FFmpeg 重放档：先置 DECODING，再重建游标/解码器；重建失败是错误出口。
        host.markDecoding();
        if (!reinitForSeek()) {
            host.reportError("ffmpeg packet decoder reinit failed");
            return LoopAction::Stop;
        }
        return LoopAction::Continue;
    }

    bool canPull(size_t availableWrite, size_t minWriteSpace) const override
    {
        return availableWrite >= minWriteSpace;
    }

    LoopAction endOfStream(CodecAdapterHost &host) override
    {
        if (!m_flushed) {
            const CodecAdapterHost::EofDiagnosis diagnosis = host.diagnoseEof(*this);
            if (diagnosis == CodecAdapterHost::EofDiagnosis::ContinueLoop) {
                return LoopAction::Continue;
            }
            if (diagnosis == CodecAdapterHost::EofDiagnosis::Stop) {
                return LoopAction::Stop;
            }
            m_flushed = true;
            m_flushOk = (m_decode->flushDecode() >= 0);
            return LoopAction::Continue;
        }
        // 冲刷出的帧已交付完：先看取消/新 seek，再看冲刷失败，最后 EOS 汇总。
        if (host.stopRequested()) {
            return LoopAction::Stop;
        }
        if (host.seekPending()) {
            host.clearAbort();
            return LoopAction::Continue;
        }
        if (!m_flushOk) {
            host.reportError("decode flush failed");
            return LoopAction::Stop;
        }
        host.finishAtEndOfStream(false);
        return LoopAction::Stop;
    }

    bool onReconnected() override
    {
        // 重开已把提取器 m_consumed 归零：新建游标即从新窗口头迭代。
        clearEvents();
        releaseCurrentPacket();
        m_atEnd   = false;
        m_flushed = false;
        m_flushOk = true;
        m_cursor.reset(new PacketCursor(m_extractor));
        std::unique_ptr<AudioDecode> decode = createDecoder();
        if (decode == nullptr) {
            return false;
        }
        m_decode = std::move(decode);
        return true;
    }

    const char *initErrorDetail() const override { return m_initError; }
    const char *decodeErrorDetail() const override { return "decode failed"; }

private:
    struct Event {
        enum Kind { Frame, Skip, Error };
        explicit Event(Kind k)
            : kind(k)
            , frame()
        {
        }
        Kind kind;
        PlanarFrameStore frame;
    };

    std::unique_ptr<AudioDecode> createDecoder()
    {
        AudioCodecConfig config;
        config.sampleRate    = m_sourceSpec.sampleRate;
        config.channels      = m_sourceSpec.numChannel;
        config.bitsPerSample = m_sourceSpec.bitsPerSample;
        config.bitRate       = m_extractor != nullptr ? m_extractor->getBitRate() : 0;
        config.blockAlign    = m_extractor != nullptr ? m_extractor->getBlockAlign() : 0;
        config.extraData     = m_extractor != nullptr ? m_extractor->getCodecExtraData() : nullptr;

        std::unique_ptr<AudioDecode> decode(new AudioDecode(m_codecId, this, config));
        if (decode->initCheck() != sdk_utils::OK) {
            LOGE("ffmpeg packet decoder init failed, codec=%#x", m_codecId);
            return std::unique_ptr<AudioDecode>();
        }
        return decode;
    }

    bool reinitForSeek()
    {
        clearEvents();
        releaseCurrentPacket();
        m_atEnd   = false;
        m_flushed = false;
        m_flushOk = true;
        // 顺序重放（#49 第二档）：编解码器与游标从包序列起点重建。
        m_extractor->seekPacketByte(0);
        m_cursor.reset(new PacketCursor(m_extractor));
        std::unique_ptr<AudioDecode> decode = createDecoder();
        if (decode == nullptr) {
            return false;
        }
        m_decode = std::move(decode);
        return true;
    }

    void releaseCurrentPacket()
    {
        if (m_hasCurrentPacket) {
            m_observer->onPacketReleased(m_currentPacketBytes);
            m_hasCurrentPacket   = false;
            m_currentPacketBytes = 0;
        }
    }

    // 排队帧副本也计入分配记账：解码线程此刻同时持有包 + 队列里的帧。
    void reportQueuedFrameBytes()
    {
        if (m_observer != nullptr) {
            m_observer->onBufferedFrameBytes(m_queuedFrameBytes);
        }
    }

    void dropFrontEvent()
    {
        const Event &ev = m_events.front();
        if (ev.kind == Event::Frame) {
            m_queuedFrameBytes = m_queuedFrameBytes > ev.frame.byteSize()
                ? m_queuedFrameBytes - ev.frame.byteSize()
                : 0;
            reportQueuedFrameBytes();
        }
        m_events.pop_front();
    }

    void clearEvents()
    {
        m_events.clear();
        if (m_queuedFrameBytes != 0) {
            m_queuedFrameBytes = 0;
            reportQueuedFrameBytes();
        }
    }

    void onAudioDecodeCallback(AudioDecodeSpec &out) override
    {
        m_events.push_back(Event(Event::Frame));
        m_events.back().frame.assign(out);
        m_queuedFrameBytes += m_events.back().frame.byteSize();
        reportQueuedFrameBytes();
    }

    void onAudioDecodeSkip() override { m_events.push_back(Event(Event::Skip)); }

    AudioCodecID m_codecId;
    ExtractorHelper *m_extractor;
    DecodeSupplyObserver *m_observer;
    const AudioSpec &m_sourceSpec;
    std::unique_ptr<AudioDecode> m_decode;
    std::unique_ptr<PacketCursor> m_cursor;
    std::deque<Event> m_events;
    bool m_atEnd;
    bool m_flushed;
    bool m_flushOk;
    bool m_hasCurrentPacket;
    size_t m_currentPacketBytes;
    // 队列里尚未消费的帧副本字节数（只在解码线程读写）。
    size_t m_queuedFrameBytes;
    const char *m_initError;
};

} // namespace

CodecPolicy codecPolicyFor(AudioCodecID codecId, size_t packetCount)
{
    CodecPolicy policy;
    policy.adapterKind              = CodecAdapterKind::None;
    // 格式信任只按 codec：FLAC / Vorbis 自己产出已知格式帧，NONE 是声明即 PCM 的原始流；
    // 其余 codec 的提取器 spec 可能只是猜测，交给首帧实测覆盖。
    policy.trustsExtractorPcmFormat = codecId == AUDIO_CODEC_ID_NONE
        || codecId == AUDIO_CODEC_ID_FLAC || codecId == AUDIO_CODEC_ID_VORBIS;

    // ring 写入空间档位（字节）：与旧 calculateMinWriteSpace 的 switch 逐项相同。
    if (codecId == AUDIO_CODEC_ID_FLAC) {
        policy.minWriteSpaceBytes = 32 * 1024; // 32KB - FLAC frame typically 16-64KB
    } else if (codecId == AUDIO_CODEC_ID_VORBIS) {
        policy.minWriteSpaceBytes = 16 * 1024; // 16KB - Vorbis typical ov_read is 8KB
    } else if (codecId == AUDIO_CODEC_ID_AAC || codecId == AUDIO_CODEC_ID_MP3) {
        policy.minWriteSpaceBytes = 8 * 1024; // 8KB - FFmpeg conservative
    } else {
        policy.minWriteSpaceBytes = 4 * 1024; // 4KB default
    }

    // 适配器选型：条件与顺序逐字沿用旧 createCodecAdapter 的 if 链。
    if (codecId == AUDIO_CODEC_ID_FLAC) {
        policy.adapterKind = CodecAdapterKind::Flac;
    } else if (codecId == AUDIO_CODEC_ID_VORBIS) {
        policy.adapterKind = CodecAdapterKind::Vorbis;
    } else if (codecId == AUDIO_CODEC_ID_NONE && packetCount != 0) {
        policy.adapterKind = CodecAdapterKind::Pcm;
    } else if (packetCount == ExtractorHelper::kUnknownPacketCount
               || ((codecId == AUDIO_CODEC_ID_MP3 || codecId == AUDIO_CODEC_ID_AAC)
                   && packetCount != 0)) {
        policy.adapterKind = CodecAdapterKind::Ffmpeg;
    }
    return policy;
}

std::unique_ptr<CodecAdapter> createCodecAdapter(AudioCodecID codecId, ExtractorHelper *extractor,
                                                 DecodeSupplyObserver *observer,
                                                 const AudioSpec &sourceSpec,
                                                 std::atomic<bool> *abortFlag)
{
    if (extractor == nullptr) {
        return std::unique_ptr<CodecAdapter>();
    }
    const CodecPolicy policy = codecPolicyFor(codecId, extractor->packetCount());
    switch (policy.adapterKind) {
    case CodecAdapterKind::Flac:
        return std::unique_ptr<CodecAdapter>(new FlacCodecAdapter(extractor, observer, abortFlag));
    case CodecAdapterKind::Vorbis:
        return std::unique_ptr<CodecAdapter>(new VorbisCodecAdapter(extractor, abortFlag));
    case CodecAdapterKind::Pcm:
        return std::unique_ptr<CodecAdapter>(new PcmCodecAdapter(extractor, observer));
    case CodecAdapterKind::Ffmpeg:
        return std::unique_ptr<CodecAdapter>(
            new FfmpegCodecAdapter(codecId, extractor, observer, sourceSpec));
    case CodecAdapterKind::None:
        break;
    }
    return std::unique_ptr<CodecAdapter>();
}
