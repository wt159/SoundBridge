#include "AudioResample.h"
#include "LogWrapper.h"
extern "C" {
#include <libavformat/avformat.h>
#include <libswresample/swresample.h>
}
#include <iostream>

#define LOG_TAG "AudioResample"

struct AudioResampleSpec {
    int channelNum;
    int channelLayout;
    int sampleRate;
    AVSampleFormat sampleFmt;
    int bytesPerSample;
    int samples;
    int lineSize;
};

class AudioResample::Impl {
private:
    bool m_isInit;
    int m_isAlign;
    AudioSpec m_in;
    AudioSpec m_out;
    uint8_t **m_inData;
    uint8_t **m_outData;
    SwrContext *m_swrCtx;
    AudioResampleSpec m_inSpec;
    AudioResampleSpec m_outSpec;
    // 调用方交进来的**每帧字节数**（全部声道合计）。通常等于 m_inSpec.bytesPerSample，
    // 只有 24-bit 例外：S24 在链路上是 3 字节紧凑打包（提取器与包层都按 3 B/采样记账，
    // 见 AudioCommon.hpp 的 getBytePreSampleByAudioFormat），而 swr 没有 24 位输入格式，
    // 只能按 S32 承载（4 B/采样）。两个宽度不同，所以「样本数」必须按调用方的宽度算。
    int m_inPackedBytes;
    char m_error[1024];
    sdk_utils::status_t m_initCheck;

public:
    Impl();
    ~Impl();
    void init(AudioSpec &in, AudioSpec &out);
    sdk_utils::status_t initCheck() { return m_initCheck; }
    int resample(void *in, size_t inLen, void *out, size_t *outLen);

private:
    bool AudioSpec2AudioResampleSpec(AudioSpec &in, AudioResampleSpec &out);
    void cleanup();
    bool ensureInputCapacity(int requiredSamples);
    bool ensureOutputCapacity(int requiredSamples);
    bool reallocSampleBuffer(uint8_t ***buffer, int *lineSize, int channelNum, int samples,
                             AVSampleFormat sampleFmt);
    void widenPackedInputToSwr(const uint8_t *in, size_t inLen, int inputSamples);
    void getAVErrText(int err, char *errText, int errTextSize);
    void printAudioSpec(AudioResampleSpec &spec);
};

AudioResample::Impl::Impl()
    : m_isInit(false)
    , m_isAlign(1)
    , m_in()
    , m_out()
    , m_inData(nullptr)
    , m_outData(nullptr)
    , m_swrCtx(nullptr)
    , m_inSpec()
    , m_outSpec()
    , m_inPackedBytes(0)
    , m_initCheck(sdk_utils::UNKNOWN_ERROR)
{
    LOG_INFO(LOG_TAG, "Impl::Impl()");
}

void AudioResample::Impl::cleanup()
{
    if (m_inData) {
        av_freep(&m_inData[0]);
        av_freep(&m_inData);
    }
    if (m_outData) {
        av_freep(&m_outData[0]);
        av_freep(&m_outData);
    }
    if (m_swrCtx) {
        swr_free(&m_swrCtx);
    }
    m_inData  = nullptr;
    m_outData = nullptr;
    m_swrCtx  = nullptr;
    m_isInit  = false;
}

AudioResample::Impl::~Impl()
{
    LOG_INFO(LOG_TAG, "enter");
    cleanup();
}

void AudioResample::Impl::init(AudioSpec &in, AudioSpec &out)
{
    LOG_INFO(LOG_TAG, "enter");
    if (m_isInit) {
        LOG_WARNING(LOG_TAG, "already init");
        return;
    }
    // 上一次 init 若中途失败（m_isInit 仍为 false）会残留部分成员：入口先清理再初始化，
    // 避免覆盖旧指针造成泄漏。
    cleanup();
    m_initCheck     = sdk_utils::UNKNOWN_ERROR;
    m_inSpec        = AudioResampleSpec();
    m_outSpec       = AudioResampleSpec();
    m_inPackedBytes = 0;
    LOG_INFO(LOG_TAG, "av log level: %d", av_log_get_level());
    av_log_set_level(AV_LOG_TRACE);
    LOG_INFO(LOG_TAG, "av log level: %d", av_log_get_level());
    av_log_set_callback([](void *, int level, const char *fmt, va_list vl) {
        char line[1024];
        vsnprintf(line, sizeof(line), fmt, vl);
        switch (level) {
        case AV_LOG_INFO:
            LOG_INFO(LOG_TAG, "%s", line);
            break;
        case AV_LOG_WARNING:
            LOG_WARNING(LOG_TAG, "%s", line);
            break;
        case AV_LOG_ERROR:
            LOG_ERROR(LOG_TAG, "%s", line);
            break;
        case AV_LOG_FATAL:
            LOG_FATAL(LOG_TAG, "%s", line);
            break;
        default:
            break;
        }
    });
    m_in  = in;
    m_out = out;
    LOGD("in  spec %d %d %d", m_in.sampleRate, m_in.numChannel, m_in.format);
    LOGD("out spec %d %d %d", m_out.sampleRate, m_out.numChannel, m_out.format);
    if (!AudioSpec2AudioResampleSpec(m_in, m_inSpec)) {
        LOG_ERROR(LOG_TAG, "AudioSpec2AudioResampleSpec input failed");
        cleanup();
        return;
    }
    // 调用方的帧宽优先按「格式 × 每声道字节数」算（24-bit 的 3 与 swr 的 4 就在这里分开）；
    // 格式未知（mp3/ogg 的首帧前）时退回 swr 的帧宽，与旧行为一致。
    const int packedBytesPerSample = getBytePreSampleByAudioFormat(m_in.format);
    m_inPackedBytes = packedBytesPerSample > 0 ? m_in.numChannel * packedBytesPerSample
                                               : m_inSpec.bytesPerSample;
    printAudioSpec(m_inSpec);
    m_out.samples = m_inSpec.samples * m_out.sampleRate / m_inSpec.sampleRate;
    if (!AudioSpec2AudioResampleSpec(m_out, m_outSpec)) {
        LOG_ERROR(LOG_TAG, "AudioSpec2AudioResampleSpec output failed");
        cleanup();
        return;
    }
    printAudioSpec(m_outSpec);
    m_swrCtx = swr_alloc_set_opts(nullptr, m_outSpec.channelLayout, m_outSpec.sampleFmt,
                                  m_outSpec.sampleRate, m_inSpec.channelLayout, m_inSpec.sampleFmt,
                                  m_inSpec.sampleRate, 0, nullptr);
    if (!m_swrCtx) {
        LOG_WARNING(LOG_TAG, "swr_alloc_set_opts failed");
        cleanup();
        return;
    }
    int ret = swr_init(m_swrCtx);
    if (ret < 0) {
        getAVErrText(ret, m_error, sizeof(m_error));
        LOG_ERROR(LOG_TAG, "swr_init failed: %s", m_error);
        cleanup();
        return;
    }
    if (m_in.numChannel <= 0 || m_out.numChannel <= 0) {
        LOG_ERROR(LOG_TAG, "invalid channel count: in=%d out=%d", m_in.numChannel,
                  m_out.numChannel);
        cleanup();
        return;
    }
    m_inData  = (uint8_t **)av_malloc(sizeof(uint8_t *) * m_in.numChannel);
    m_outData = (uint8_t **)av_malloc(sizeof(uint8_t *) * m_out.numChannel);
    // 两块数组元素未初始化：先分别置首元素空指针，再判空。
    // 否则一块成功、另一块失败时 cleanup() 会对未初始化的 m_xxxData[0] 执行 av_freep。
    if (m_inData)
        m_inData[0] = nullptr;
    if (m_outData)
        m_outData[0] = nullptr;
    if (!m_inData || !m_outData) {
        LOG_ERROR(LOG_TAG, "av_malloc channel pointer array failed");
        cleanup();
        return;
    }
    ret = av_samples_alloc(m_inData, &m_inSpec.lineSize, m_in.numChannel, m_inSpec.samples,
                           m_inSpec.sampleFmt, m_isAlign);
    if (ret <= 0) {
        getAVErrText(ret, m_error, sizeof(m_error));
        LOG_ERROR(LOG_TAG, "in av_samples_alloc failed: %s", m_error);
        cleanup();
        return;
    }
    LOG_INFO(LOG_TAG, "ret: %d, m_inSpec.lineSize: %d", ret, m_inSpec.lineSize);
    ret = av_samples_alloc(m_outData, &m_outSpec.lineSize, m_out.numChannel, m_outSpec.samples,
                           m_outSpec.sampleFmt, m_isAlign);
    if (ret <= 0) {
        getAVErrText(ret, m_error, sizeof(m_error));
        LOG_ERROR(LOG_TAG, "out av_samples_alloc failed: %s", m_error);
        cleanup();
        return;
    }
    LOG_INFO(LOG_TAG, "ret: %d, m_outSpec.lineSize: %d", ret, m_outSpec.lineSize);
    m_initCheck = sdk_utils::OK;
    m_isInit    = true;
    LOG_INFO(LOG_TAG, "exit");
}

int AudioResample::Impl::resample(void *in, size_t inLen, void *out, size_t *outLen)
{
    if (in == nullptr || out == nullptr || outLen == nullptr || inLen == 0 || *outLen == 0) {
        LOG_WARNING(LOG_TAG, "in/out/outLen is invalid");
        return -1;
    }
    if (!m_isInit) {
        LOG_WARNING(LOG_TAG, "not init");
        return -1;
    }
    // 帧数按**调用方的**帧宽算：24-bit 是 3 B/采样打包、swr 侧是 4 B，用 swr 的宽度做除数
    // 会把帧数少算 1/4（等于丢掉四分之一样本，且越往后错得越多）。
    int inputSamples = static_cast<int>((inLen + static_cast<size_t>(m_inPackedBytes) - 1)
                                        / static_cast<size_t>(m_inPackedBytes));
    if (!ensureInputCapacity(inputSamples)) {
        LOG_WARNING(LOG_TAG, "ensureInputCapacity failed, inLen: %zu, inputSamples: %d", inLen,
                    inputSamples);
        return -3;
    }

    int outputSamples = av_rescale_rnd(swr_get_delay(m_swrCtx, m_inSpec.sampleRate) + inputSamples,
                                       m_outSpec.sampleRate, m_inSpec.sampleRate, AV_ROUND_UP);
    if (outputSamples <= 0) {
        LOG_WARNING(LOG_TAG, "invalid outputSamples: %d", outputSamples);
        return -4;
    }
    // 输出容量契约：用 AV_ROUND_UP 的上界在 swr_convert 之前校验，容量不足时不写 out、
    // 不消费输入（swr 状态不变），把所需字节数回填 *outLen 并返回 -4 供调用方扩容重试。
    const int maxOutSize = av_samples_get_buffer_size(nullptr, m_outSpec.channelNum, outputSamples,
                                                      m_outSpec.sampleFmt, m_isAlign);
    if (maxOutSize <= 0) {
        LOG_WARNING(LOG_TAG, "av_samples_get_buffer_size(max) failed: %d", maxOutSize);
        return -4;
    }
    if (static_cast<size_t>(maxOutSize) > *outLen) {
        LOG_WARNING(LOG_TAG, "output buffer too small: need %d, capacity %zu", maxOutSize, *outLen);
        *outLen = static_cast<size_t>(maxOutSize);
        return -4;
    }
    if (!ensureOutputCapacity(outputSamples)) {
        LOG_WARNING(LOG_TAG, "ensureOutputCapacity failed, inputSamples: %d, outputSamples: %d",
                    inputSamples, outputSamples);
        return -4;
    }

    if (m_inPackedBytes != m_inSpec.bytesPerSample) {
        widenPackedInputToSwr(static_cast<const uint8_t *>(in), inLen, inputSamples);
    } else if (inLen < (size_t)m_inSpec.lineSize) {
        memset(m_inData[0], 0, m_inSpec.lineSize);
        memcpy(m_inData[0], in, inLen);
    } else {
        memcpy(m_inData[0], in, inLen);
    }
    // LOG_DEBUG(LOG_TAG, "inLen: %d, in_samples: %d", inLen, m_inSpec.samples);
    int ret
        = swr_convert(m_swrCtx, m_outData, outputSamples, (const uint8_t **)m_inData, inputSamples);
    if (ret < 0) {
        getAVErrText(ret, m_error, sizeof(m_error));
        LOG_ERROR(LOG_TAG, "swr_convert failed: %s", m_error);
        return ret;
    }
    int outSize = av_samples_get_buffer_size(nullptr, m_out.numChannel, ret, m_outSpec.sampleFmt,
                                             m_isAlign);
    if (outSize <= 0) {
        LOG_FATAL(LOG_TAG, "av_samples_get_buffer_size failed, outSize: %d", outSize);
        return -4;
    }
    if (static_cast<size_t>(outSize) > *outLen) {
        // 上界检查已保证不越界；保留防御性检查，绝不写超出容量的 out。
        LOG_ERROR(LOG_TAG, "outSize %d exceeds capacity %zu", outSize, *outLen);
        return -4;
    }
    memcpy(out, m_outData[0], outSize);
    *outLen = outSize;
    return 0;
}

// 紧凑打包 → swr 承载宽度的唯一一档：24-bit 的 3 B/采样 → S32 的 4 B/采样。
// 每个样本左移 8 位，符号位顶进 bit31，数值大小不变（0x7FFFFF → 0x7FFFFF00，按 int32
// 解释仍是满量程正值），所以这一步是**等值扩宽**，不是近似或抖动。#520 之前这里的
// 24-bit 输入直接落到 default（AV_SAMPLE_FMT_NONE），init 失败、播放 start 期即 ERROR。
void AudioResample::Impl::widenPackedInputToSwr(const uint8_t *in, size_t inLen, int inputSamples)
{
    memset(m_inData[0], 0, static_cast<size_t>(m_inSpec.lineSize));
    if (m_inPackedBytes != m_in.numChannel * 3 || m_inSpec.bytesPerSample != m_in.numChannel * 4) {
        // 以后若有别的「打包宽度 ≠ 承载宽度」格式接进来，必须在这里显式加分支，
        // 不许让它带着未扩宽的数据进 swr（那会按错误的偏移解释样本）。
        LOG_ERROR(LOG_TAG, "unsupported packed frame bytes: %d -> %d", m_inPackedBytes,
                  m_inSpec.bytesPerSample);
        return;
    }

    const size_t srcFrame = static_cast<size_t>(m_inPackedBytes);
    size_t frames         = inLen / srcFrame;
    if (frames > static_cast<size_t>(inputSamples)) {
        frames = static_cast<size_t>(inputSamples);
    }
    int32_t *dst = reinterpret_cast<int32_t *>(m_inData[0]);
    for (size_t f = 0; f < frames; ++f) {
        const uint8_t *src = in + f * srcFrame;
        for (int ch = 0; ch < m_in.numChannel; ++ch) {
            const uint32_t packed = static_cast<uint32_t>(src[0])
                | (static_cast<uint32_t>(src[1]) << 8) | (static_cast<uint32_t>(src[2]) << 16);
            dst[f * m_in.numChannel + ch]  = static_cast<int32_t>(packed << 8);
            src                           += 3;
        }
    }
}

bool AudioResample::Impl::AudioSpec2AudioResampleSpec(AudioSpec &in, AudioResampleSpec &out)
{
    bool ret          = true;
    out.channelLayout = av_get_default_channel_layout(in.numChannel);
    out.channelNum    = in.numChannel;
    out.sampleRate    = in.sampleRate;
    out.samples       = in.samples;
    switch (in.format) {
    case AudioFormatU8:
    case AudioFormatS8:
        out.sampleFmt = AV_SAMPLE_FMT_U8;
        break;
    case AudioFormatU16:
    case AudioFormatS16:
    case AudioFormatU16BE:
    case AudioFormatS16BE:
        out.sampleFmt = AV_SAMPLE_FMT_S16;
        break;
    case AudioFormatS32:
    case AudioFormatS32BE:
        out.sampleFmt = AV_SAMPLE_FMT_S32;
        break;
    case AudioFormatFLT32:
    case AudioFormatFLT32BE:
        out.sampleFmt = AV_SAMPLE_FMT_FLT;
        break;
    case AudioFormatDBL64:
    case AudioFormatDBL64BE:
        out.sampleFmt = AV_SAMPLE_FMT_DBL;
        break;
    case AudioFormatS24:
        // swr 没有 24 位紧凑格式（只有 U8/S16/S32/FLT/DBL 一族），24-bit 一律按 S32 承载：
        // 输入在拷进 m_inData 时左移 8 位扩宽，数值大小不变。bytesPerSample 随之是 4（每声道），
        // 与调用方的 3 字节打包宽度不同 —— 样本数按 m_inPackedBytes 算，别用这个字段。
        // S24BE / U24 / U24BE 仍是 default：全仓没有生产者（见 #520 普查），真要接时再逐档定语义。
        out.sampleFmt = AV_SAMPLE_FMT_S32;
        break;
    default:
        out.sampleFmt = AV_SAMPLE_FMT_NONE;
        LOG_ERROR(LOG_TAG, "unsupport format: %d", in.format);
        ret = false;
        break;
    }
    out.bytesPerSample = in.numChannel * av_get_bytes_per_sample(out.sampleFmt);
    return ret;
}

bool AudioResample::Impl::ensureInputCapacity(int requiredSamples)
{
    if (requiredSamples <= m_inSpec.samples) {
        return true;
    }

    if (!reallocSampleBuffer(&m_inData, &m_inSpec.lineSize, m_in.numChannel, requiredSamples,
                             m_inSpec.sampleFmt)) {
        return false;
    }

    m_inSpec.samples = requiredSamples;
    return true;
}

bool AudioResample::Impl::ensureOutputCapacity(int requiredSamples)
{
    if (requiredSamples <= m_outSpec.samples) {
        return true;
    }

    if (!reallocSampleBuffer(&m_outData, &m_outSpec.lineSize, m_out.numChannel, requiredSamples,
                             m_outSpec.sampleFmt)) {
        return false;
    }

    m_outSpec.samples = requiredSamples;
    return true;
}

bool AudioResample::Impl::reallocSampleBuffer(uint8_t ***buffer, int *lineSize, int channelNum,
                                              int samples, AVSampleFormat sampleFmt)
{
    uint8_t **newBuffer = (uint8_t **)av_malloc(sizeof(uint8_t *) * channelNum);
    if (newBuffer == nullptr) {
        LOG_ERROR(LOG_TAG, "av_malloc sample buffer failed");
        return false;
    }

    int newLineSize = 0;
    int ret = av_samples_alloc(newBuffer, &newLineSize, channelNum, samples, sampleFmt, m_isAlign);
    if (ret <= 0) {
        getAVErrText(ret, m_error, sizeof(m_error));
        LOG_ERROR(LOG_TAG, "av_samples_alloc failed: %s", m_error);
        av_freep(&newBuffer);
        return false;
    }

    if (*buffer != nullptr) {
        av_freep(&(*buffer)[0]);
        av_freep(buffer);
    }

    *buffer   = newBuffer;
    *lineSize = newLineSize;
    return true;
}

void AudioResample::Impl::getAVErrText(int err, char *errText, int errTextSize)
{
    av_strerror(err, errText, errTextSize);
}

void AudioResample::Impl::printAudioSpec(AudioResampleSpec &spec)
{
    LOG_INFO(LOG_TAG, "chL:%d, ch:%d, Rate:%d, samples:%d, Fmt:%d, bytesPerSample:%d",
             spec.channelLayout, spec.channelNum, spec.sampleRate, spec.samples, spec.sampleFmt,
             spec.bytesPerSample);
}

AudioResample::AudioResample()
    : m_impl(new AudioResample::Impl())
{
}

AudioResample::AudioResample(AudioSpec &in, AudioSpec &out)
    : AudioResample()
{
    m_impl->init(in, out);
}

AudioResample::~AudioResample() { }

void AudioResample::init(AudioSpec &in, AudioSpec &out)
{
    m_impl->init(in, out);
}

sdk_utils::status_t AudioResample::initCheck()
{
    return m_impl->initCheck();
}

int AudioResample::resample(void *in, size_t inLen, void *out, size_t *outLen)
{
    return m_impl->resample(in, inLen, out, outLen);
}
