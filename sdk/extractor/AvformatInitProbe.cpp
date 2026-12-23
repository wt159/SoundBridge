#include "AvformatInitProbe.h"
#include "LogWrapper.h"
#include <cstring>

#define LOG_TAG "AvformatInitProbe"

using namespace sdk_utils;

namespace {

// bits → 采样字节与归一化格式（源格式 PCM 口径由 AudioCommon 决定）。
void deriveSampleFields(AudioSpec &spec)
{
    spec.bytesPerSample = spec.bitsPerSample > 0 ? (spec.bitsPerSample + 7) / 8 : 0;
    spec.format         = getAudioFormatByBitPreSample(spec.bitsPerSample);
}

} // namespace

AvformatInitResult::AvformatInitResult()
    : fileSize(0)
    , codecId(AUDIO_CODEC_ID_NONE)
    , spec()
    , bitRate(0)
    , blockAlign(0)
    , codecExtraData(nullptr)
    , packetCount(0)
{
}

AvformatInitState::AvformatInitState()
    : fileSize(0)
    , codecId(AUDIO_CODEC_ID_NONE)
    , spec()
    , bitRate(0)
    , blockAlign(0)
    , codecExtraData(nullptr)
{
}

namespace avformat_init {

void applyStreamFields(int sampleRate, int channels, int bitsPerCodedSample, int bitsPerRawSample,
                       AudioSpec &spec)
{
    spec.sampleRate    = sampleRate;
    spec.numChannel    = channels;
    spec.bitsPerSample = bitsPerCodedSample > 0 ? bitsPerCodedSample : bitsPerRawSample;
    deriveSampleFields(spec);
}

AudioBuffer::AudioBufferPtr copyExtradata(const uint8_t *data, size_t size)
{
    if (data == nullptr || size == 0) {
        return AudioBuffer::AudioBufferPtr();
    }
    AudioBuffer::AudioBufferPtr buffer = std::make_shared<AudioBuffer>(size);
    std::memcpy(buffer->data(), data, size);
    return buffer;
}

bool resolveFileSize(DataSourceBase *source, int64_t &fileSize)
{
    if (source == nullptr) {
        LOGW("invalid file size");
        return false;
    }
    off64_t size = 0;
    source->getSize(&size);
    if (size <= 0) {
        LOGW("invalid file size");
        return false;
    }
    fileSize = static_cast<int64_t>(size);
    return true;
}

sdk_utils::status_t probeOpened(AvformatPacketReader &reader, DataSourceBase *source,
                                const AvformatInitHooks *hooks, lyrics_tag::Collector *collector,
                                AvformatInitResult &result)
{
    if (!reader.open()) {
        LOGW("demux open failed");
        return NO_INIT;
    }

    AvformatStreamInfo info;
    if (!reader.streamInfo(info)) {
        LOGW("invalid audio stream");
        reader.close();
        return NO_INIT;
    }

    result.codecId = static_cast<AudioCodecID>(info.codecId);
    applyStreamFields(info.sampleRate, info.channels, info.bitsPerCodedSample,
                      info.bitsPerRawSample, result.spec);
    if ((result.spec.bitsPerSample == 0 || result.spec.sampleRate == 0
         || result.spec.numChannel == 0)
        && hooks != nullptr) {
        hooks->repairSpec(source, result.spec);
        deriveSampleFields(result.spec);
    }
    result.bitRate    = info.bitRate;
    result.blockAlign = info.blockAlign;
    if (result.blockAlign == 0 && hooks != nullptr) {
        const int fallback = hooks->fallbackBlockAlign(result.spec);
        if (fallback > 0) {
            result.blockAlign = fallback;
        }
    }
    result.codecExtraData = copyExtradata(info.extradata.empty() ? nullptr : info.extradata.data(),
                                          info.extradata.size());

    // 内嵌歌词：demux 关闭前把容器字典投进共享收集口（失败只丢歌词，不影响探测）。
    if (collector != nullptr) {
        reader.collectLyrics(*collector);
    }

    // 只读扫描：逐包走完整份文件，只为按包时间轴累加标称时长，逐包丢掉负载。
    // 时长归属（#15 / #39）：逐包 duration 累加优先，容器声明只兜底。
    int64_t totalPktDuration = 0;
    AudioBuffer::AudioBufferPtr packet;
    while (reader.nextPacket(packet)) {
        ++result.packetCount;
        if (reader.lastPacketDuration() > 0) {
            totalPktDuration += reader.lastPacketDuration();
        }
        packet.reset();
    }
    const uint64_t measuredMs = (totalPktDuration > 0 && info.timeBaseMs > 0)
        ? static_cast<uint64_t>(totalPktDuration * info.timeBaseMs + 0.5)
        : 0;
    const int64_t declaredUs  = reader.declaredDurationUs();

    if (result.bitRate == 0 && hooks != nullptr) {
        const int fallback = hooks->fallbackBitRate(declaredUs, result.fileSize);
        if (fallback > 0) {
            result.bitRate = fallback;
        }
    }

    // demux 到此为止：播放期按需重开一个（规格 4.3 所有权清单）。
    reader.close();

    if (measuredMs > 0) {
        result.spec.durationMs = measuredMs;
    } else if (declaredUs > 0) {
        result.spec.durationMs = static_cast<uint64_t>(declaredUs / 1000);
    }
    if (hooks != nullptr) {
        hooks->onDurationResolved(result.spec, measuredMs, declaredUs);
    }

    if (result.packetCount == 0) {
        LOGW("no audio payload found");
        return NO_INIT;
    }

    LOGI("probe ok, codec=%#x, audioPackets=%zu", result.codecId, result.packetCount);
    return OK;
}

} // namespace avformat_init
