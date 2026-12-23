#include "AudioStreamDecoder.h"

AudioStreamDecoder::AudioStreamDecoder(AudioRingBuffer *ring, const AudioSpec &devSpec)
    : m_output(ring, devSpec)
    , m_pump(ring, &m_output)
{
}

AudioStreamDecoder::~AudioStreamDecoder()
{
    stop();
}

sdk_utils::status_t AudioStreamDecoder::start(ExtractorHelper *extractor, bool startThread)
{
    return m_pump.start(extractor, startThread);
}

sdk_utils::status_t AudioStreamDecoder::start(ExtractorHelper *extractor)
{
    return start(extractor, true);
}

void AudioStreamDecoder::requestStop()
{
    m_pump.requestStop();
}

void AudioStreamDecoder::stop()
{
    m_pump.stop();
}

void AudioStreamDecoder::seekToMs(uint64_t targetMs)
{
    m_pump.seekToMs(targetMs);
}

StreamDecoderState AudioStreamDecoder::state() const
{
    return m_pump.state();
}

uint64_t AudioStreamDecoder::positionMs() const
{
    return m_output.positionMs();
}

uint64_t AudioStreamDecoder::durationMs() const
{
    return m_output.durationMs();
}

bool AudioStreamDecoder::canDecode() const
{
    return m_pump.canDecode();
}

sdk::ErrorCode AudioStreamDecoder::errorCode() const
{
    return m_pump.errorCode();
}

std::string AudioStreamDecoder::errorDetail() const
{
    return m_pump.errorDetail();
}

StreamMetrics AudioStreamDecoder::metrics() const
{
    StreamMetrics out;
    out.peakHeldBytes           = m_pump.peakHeldBytes();
    out.silenceFills            = m_pump.silenceFills();
    out.startToFirstPcmUs       = m_output.startToFirstPcmUs();
    out.initScanUs              = m_pump.initScanUs();
    out.packetsPulled           = m_pump.packetsPulled();
    out.packetsPulledAtFirstPcm = m_pump.packetsPulledAtFirstPcm();
    // 现场重算包边界的 CPU 成本是提取器侧的独立指标（只记录、不设阈值）。
    ExtractorHelper *extractor  = m_pump.extractor();
    out.packetBoundaryMicros    = extractor != nullptr ? extractor->packetBoundaryMicros() : 0;
    out.underrunTicks           = m_pump.underrunTicks();
    out.deviceWriteFailures     = m_pump.deviceWriteFailures();
    out.prefillTimeouts         = m_pump.prefillTimeouts();
    return out;
}

void AudioStreamDecoder::noteSilenceFill()
{
    m_pump.noteSilenceFill();
}

void AudioStreamDecoder::noteUnderrun()
{
    m_pump.noteUnderrun();
}

void AudioStreamDecoder::noteDeviceWriteFailure()
{
    m_pump.noteDeviceWriteFailure();
}

void AudioStreamDecoder::notePrefillTimeout()
{
    m_pump.notePrefillTimeout();
}

void AudioStreamDecoder::setPendingSeekForTest(int64_t targetMs)
{
    m_pump.setPendingSeekForTest(targetMs);
}

int64_t AudioStreamDecoder::pendingSeekMsForTest() const
{
    return m_pump.pendingSeekMsForTest();
}
