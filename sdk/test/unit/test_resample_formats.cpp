#include <AudioCommon.hpp>
#include <AudioResample.h>
#include <cstring>
#include <doctest/doctest.h>
#include <vector>

using namespace sdk_utils;

namespace {

AudioSpec makeInputSpec(AudioFormat format = AudioFormatS16)
{
    AudioSpec spec;
    spec.sampleRate     = 44100;
    spec.format         = format;
    spec.numChannel     = 2;
    spec.bitsPerSample  = getBytePreSampleByAudioFormat(format) * 8;
    spec.bytesPerSample = getBytePreSampleByAudioFormat(format);
    spec.samples        = 1024;
    return spec;
}

AudioSpec makeOutputSpec(AudioFormat format = AudioFormatS16)
{
    AudioSpec spec;
    spec.sampleRate     = 48000;
    spec.format         = format;
    spec.numChannel     = 2;
    spec.bitsPerSample  = getBytePreSampleByAudioFormat(format) * 8;
    spec.bytesPerSample = getBytePreSampleByAudioFormat(format);
    spec.samples        = 1024;
    return spec;
}

} // namespace

TEST_SUITE("AudioResample Error Handling")
{
    TEST_CASE("resample with null input pointer returns error")
    {
        AudioSpec inSpec  = makeInputSpec();
        AudioSpec outSpec = makeOutputSpec();

        AudioResample resample(inSpec, outSpec);
        if (resample.initCheck() != sdk_utils::OK) {
            return; // Skip if resample can't be initialized
        }

        std::vector<uint8_t> outBuffer(2048);
        size_t outLen = outBuffer.size();

        int result = resample.resample(outBuffer.data(), 0, outBuffer.data(), &outLen);
        CHECK(result != sdk_utils::OK);
    }

    TEST_CASE("resample with zero input length")
    {
        AudioSpec inSpec  = makeInputSpec();
        AudioSpec outSpec = makeOutputSpec();

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<uint8_t> inBuffer(1024, 0);
        std::vector<uint8_t> outBuffer(2048);
        size_t outLen = outBuffer.size();

        int result = resample.resample(inBuffer.data(), 0, outBuffer.data(), &outLen);
        CHECK(result != sdk_utils::OK);
    }

    TEST_CASE("resample with null output length pointer")
    {
        AudioSpec inSpec  = makeInputSpec();
        AudioSpec outSpec = makeOutputSpec();

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<uint8_t> inBuffer(1024, 0);
        std::vector<uint8_t> outBuffer(2048);

        int result = resample.resample(inBuffer.data(), inBuffer.size(), outBuffer.data(), nullptr);
        CHECK(result != sdk_utils::OK);
    }

    TEST_CASE("resample with minimum valid sample rate")
    {
        AudioSpec inSpec;
        inSpec.sampleRate     = 1;
        inSpec.numChannel     = 2;
        inSpec.bitsPerSample  = 16;
        inSpec.bytesPerSample = 2;
        inSpec.format         = AudioFormatS16;
        inSpec.samples        = 1024;

        AudioSpec outSpec = makeOutputSpec();
        AudioResample resample(inSpec, outSpec);

        CHECK(resample.initCheck() == sdk_utils::OK);
    }

    TEST_CASE("resample with invalid channel count")
    {
        AudioSpec inSpec  = makeInputSpec();
        inSpec.numChannel = 0; // Invalid

        AudioSpec outSpec = makeOutputSpec();
        AudioResample resample(inSpec, outSpec);

        CHECK(resample.initCheck() != sdk_utils::OK);
    }

    TEST_CASE("resample with unknown format")
    {
        AudioSpec inSpec = makeInputSpec();
        inSpec.format    = AudioFormatUnknown;

        AudioSpec outSpec = makeOutputSpec();
        AudioResample resample(inSpec, outSpec);

        CHECK(resample.initCheck() != sdk_utils::OK);
    }

    TEST_CASE("resample without initialization")
    {
        AudioResample resample; // Not initialized
        CHECK(resample.initCheck() != sdk_utils::OK);

        std::vector<uint8_t> inBuffer(1024, 0);
        std::vector<uint8_t> outBuffer(2048);
        size_t outLen = outBuffer.size();

        int result = resample.resample(inBuffer.data(), inBuffer.size(), outBuffer.data(), &outLen);
        CHECK(result != sdk_utils::OK);
    }

    TEST_CASE("resample grows input buffer for oversized streaming pcm block")
    {
        AudioSpec inSpec  = makeInputSpec(AudioFormatFLT32);
        AudioSpec outSpec = makeOutputSpec(AudioFormatS16);

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        const size_t oversizedSamples = 1152;
        const size_t inLen            = oversizedSamples * static_cast<size_t>(inSpec.numChannel)
            * static_cast<size_t>(inSpec.bytesPerSample);
        REQUIRE(inLen == 9216);

        std::vector<uint8_t> inBuffer(inLen, 0);
        std::vector<uint8_t> outBuffer(16384, 0);
        size_t outLen = outBuffer.size();

        int result = resample.resample(inBuffer.data(), inBuffer.size(), outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    // 能红变异：删掉 resample 入口的 in == nullptr || out == nullptr 校验 →
    // 空指针传入崩溃，断言红。
    TEST_CASE("resample rejects null input or output buffer with valid lengths")
    {
        AudioSpec inSpec  = makeInputSpec();
        AudioSpec outSpec = makeOutputSpec();
        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<uint8_t> inBuffer(2048, 0);
        std::vector<uint8_t> outBuffer(4096, 0);
        size_t outLen = outBuffer.size();
        CHECK(resample.resample(nullptr, inBuffer.size(), outBuffer.data(), &outLen) < 0);
        outLen = outBuffer.size();
        CHECK(resample.resample(inBuffer.data(), inBuffer.size(), nullptr, &outLen) < 0);
    }

    // 能红变异：删掉 swr_convert 前的容量上界校验 → 忽略 *outLen=1 仍返回 0/越界写，result < 0
    // 与哨兵断言红。
    TEST_CASE("resample rejects insufficient output capacity without writing output")
    {
        AudioSpec inSpec  = makeInputSpec();
        AudioSpec outSpec = makeOutputSpec();
        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<uint8_t> inBuffer(2048, 0); // 512 帧 S16 立体声
        std::vector<uint8_t> outBuffer(8, 0xA5);
        size_t outLen = 1;

        const int result
            = resample.resample(inBuffer.data(), inBuffer.size(), outBuffer.data(), &outLen);
        CHECK(result < 0);
        CHECK(outLen > 1); // 回填所需容量
        for (size_t i = 0; i < outBuffer.size(); ++i) {
            CHECK(outBuffer[i] == 0xA5);
        }
    }

    // weak: 旧实现重试同样成功，差异仅为失败路径资源泄漏（需 LSan/ASan 才能观测）；
    // 断言保留作为 #644 D2「失败后可重入」的契约判据。
    TEST_CASE("failed init can be retried with valid spec") // weak:
    {
        AudioSpec badSpec = makeInputSpec();
        badSpec.numChannel = 0; // init 走到 swr 阶段失败，残留部分成员由重入前清理
        AudioSpec outSpec = makeOutputSpec();
        AudioResample resample(badSpec, outSpec);
        REQUIRE(resample.initCheck() != sdk_utils::OK);

        AudioSpec goodSpec = makeInputSpec();
        resample.init(goodSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<uint8_t> inBuffer(2048, 0);
        std::vector<uint8_t> outBuffer(8192, 0);
        size_t outLen = outBuffer.size();
        const int result
            = resample.resample(inBuffer.data(), inBuffer.size(), outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);

        // 已初始化后再 init 仍走 m_isInit 幂等早退：状态保持且可继续重采样。
        resample.init(goodSpec, outSpec);
        CHECK(resample.initCheck() == sdk_utils::OK);
        outLen = outBuffer.size();
        CHECK(resample.resample(inBuffer.data(), inBuffer.size(), outBuffer.data(), &outLen)
              == sdk_utils::OK);
        CHECK(outLen > 0);
    }
}

TEST_SUITE("AudioResample Format Conversion")
{
    TEST_CASE("resample S16 to S16 (same format, different rate)")
    {
        AudioSpec inSpec  = makeInputSpec(AudioFormatS16);
        AudioSpec outSpec = makeOutputSpec(AudioFormatS16);

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<int16_t> inBuffer(1024, 0);
        std::vector<int16_t> outBuffer(2048, 0);
        size_t outLen = outBuffer.size() * sizeof(int16_t);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int16_t),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("resample S32 to S32")
    {
        AudioSpec inSpec  = makeInputSpec(AudioFormatS32);
        AudioSpec outSpec = makeOutputSpec(AudioFormatS32);

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<int32_t> inBuffer(1024, 0);
        std::vector<int32_t> outBuffer(2048, 0);
        size_t outLen = outBuffer.size() * sizeof(int32_t);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int32_t),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("resample FLT32 to FLT32")
    {
        AudioSpec inSpec  = makeInputSpec(AudioFormatFLT32);
        AudioSpec outSpec = makeOutputSpec(AudioFormatFLT32);

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<float> inBuffer(1024, 0.0f);
        std::vector<float> outBuffer(2048, 0.0f);
        size_t outLen = outBuffer.size() * sizeof(float);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(float),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("resample DBL64 to DBL64")
    {
        AudioSpec inSpec  = makeInputSpec(AudioFormatDBL64);
        AudioSpec outSpec = makeOutputSpec(AudioFormatDBL64);

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<double> inBuffer(1024, 0.0);
        std::vector<double> outBuffer(2048, 0.0);
        size_t outLen = outBuffer.size() * sizeof(double);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(double),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("resample S16 to S32 format conversion")
    {
        AudioSpec inSpec  = makeInputSpec(AudioFormatS16);
        AudioSpec outSpec = makeOutputSpec(AudioFormatS32);

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<int16_t> inBuffer(1024, 0);
        std::vector<int32_t> outBuffer(2048, 0);
        size_t outLen = outBuffer.size() * sizeof(int32_t);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int16_t),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("resample S32 to S16 format conversion")
    {
        AudioSpec inSpec  = makeInputSpec(AudioFormatS32);
        AudioSpec outSpec = makeOutputSpec(AudioFormatS16);

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<int32_t> inBuffer(1024, 0);
        std::vector<int16_t> outBuffer(2048, 0);
        size_t outLen = outBuffer.size() * sizeof(int16_t);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int32_t),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("resample S24 packed input widens to 32-bit before conversion")
    {
        // #520：24-bit 在链路上是 3 字节紧凑打包（S24），swr 没有 24 位输入格式，
        // 只能按 S32 承载。这里同采样率、只换格式，判的是「三字节有没有被当成一组读」。
        AudioSpec inSpec  = makeInputSpec(AudioFormatS24);
        AudioSpec outSpec = makeInputSpec(AudioFormatS16);
        REQUIRE(inSpec.bytesPerSample == 3);
        REQUIRE(outSpec.bytesPerSample == 2);

        AudioResample resample(inSpec, outSpec);
        // 基线（#520 修好前）：S24 落到 default ⇒ AV_SAMPLE_FMT_NONE ⇒ init 失败。
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        const size_t frames  = 1024;
        const size_t samples = frames * static_cast<size_t>(inSpec.numChannel);
        std::vector<uint8_t> inBuffer(samples * 3, 0);
        for (size_t i = 0; i < samples; ++i) {
            inBuffer[i * 3]     = 0xFF;
            inBuffer[i * 3 + 1] = 0xFF;
            inBuffer[i * 3 + 2] = 0x7F; // 24-bit 满量程正值 0x7FFFFF（小端打包）
        }

        std::vector<int16_t> outBuffer(4096, 0);
        size_t outLen = outBuffer.size() * sizeof(int16_t);
        CHECK(resample.resample(inBuffer.data(), inBuffer.size(), outBuffer.data(), &outLen)
              == sdk_utils::OK);

        const size_t produced = outLen / sizeof(int16_t);
        REQUIRE(produced > 0);
        /* 满量程正输入必须映射成满量程正输出。错位解释（把 2 个样本当成 1 个 4 字节字）
           会解出负值或极小值，所以「全为正且接近 32767」这一条同时锁住分组与极性。 */
        for (size_t i = 0; i < produced; ++i) {
            CHECK(outBuffer[i] > 30000);
        }
    }

    TEST_CASE("resample S24 silence stays silent")
    {
        // 对照：证明上一条不是「恒满量程」。全零的 24-bit 输入必须得到全零 S16 输出。
        AudioSpec inSpec  = makeInputSpec(AudioFormatS24);
        AudioSpec outSpec = makeInputSpec(AudioFormatS16);

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        const size_t frames = 256;
        std::vector<uint8_t> inBuffer(frames * static_cast<size_t>(inSpec.numChannel) * 3, 0);
        std::vector<int16_t> outBuffer(2048, 1);
        size_t outLen = outBuffer.size() * sizeof(int16_t);
        CHECK(resample.resample(inBuffer.data(), inBuffer.size(), outBuffer.data(), &outLen)
              == sdk_utils::OK);

        const size_t produced = outLen / sizeof(int16_t);
        REQUIRE(produced > 0);
        for (size_t i = 0; i < produced; ++i) {
            CHECK(outBuffer[i] == 0);
        }
    }

    TEST_CASE("resample with same sample rate")
    {
        AudioSpec inSpec  = makeInputSpec();
        AudioSpec outSpec = makeInputSpec(); // Same specs

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<int16_t> inBuffer(1024, 0);
        std::vector<int16_t> outBuffer(2048, 0);
        size_t outLen = outBuffer.size() * sizeof(int16_t);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int16_t),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("resample U8 format")
    {
        AudioSpec inSpec  = makeInputSpec(AudioFormatU8);
        AudioSpec outSpec = makeOutputSpec(AudioFormatU8);

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<uint8_t> inBuffer(1024, 128); // Mid-point for U8
        std::vector<uint8_t> outBuffer(2048, 0);
        size_t outLen = outBuffer.size();

        int result = resample.resample(inBuffer.data(), inBuffer.size(), outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("consecutive resample calls maintain consistency")
    {
        AudioSpec inSpec  = makeInputSpec();
        AudioSpec outSpec = makeOutputSpec();

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<int16_t> inBuffer(1024, 0);

        std::vector<int16_t> out1(2048, 0);
        std::vector<int16_t> out2(2048, 0);
        std::vector<int16_t> out3(2048, 0);

        size_t outLen1 = out1.size() * sizeof(int16_t);
        size_t outLen2 = out2.size() * sizeof(int16_t);
        size_t outLen3 = out3.size() * sizeof(int16_t);

        int ret1 = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int16_t),
                                     out1.data(), &outLen1);
        int ret2 = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int16_t),
                                     out2.data(), &outLen2);
        int ret3 = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int16_t),
                                     out3.data(), &outLen3);

        CHECK(ret1 == sdk_utils::OK);
        CHECK(ret2 == sdk_utils::OK);
        CHECK(ret3 == sdk_utils::OK);

        CHECK(outLen1 > 0);
        CHECK(outLen2 > 0);
        CHECK(outLen3 > 0);
    }

    TEST_CASE("resample with downsampling")
    {
        AudioSpec inSpec;
        inSpec.sampleRate     = 48000;
        inSpec.format         = AudioFormatS16;
        inSpec.numChannel     = 2;
        inSpec.bitsPerSample  = 16;
        inSpec.bytesPerSample = 2;
        inSpec.samples        = 1024;

        AudioSpec outSpec;
        outSpec.sampleRate     = 44100; // Lower than input
        outSpec.format         = AudioFormatS16;
        outSpec.numChannel     = 2;
        outSpec.bitsPerSample  = 16;
        outSpec.bytesPerSample = 2;
        outSpec.samples        = 1024;

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<int16_t> inBuffer(1024, 0);
        std::vector<int16_t> outBuffer(2048, 0);
        size_t outLen = outBuffer.size() * sizeof(int16_t);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int16_t),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("resample with mono channel")
    {
        AudioSpec inSpec;
        inSpec.sampleRate     = 44100;
        inSpec.format         = AudioFormatS16;
        inSpec.numChannel     = 1; // Mono
        inSpec.bitsPerSample  = 16;
        inSpec.bytesPerSample = 2;
        inSpec.samples        = 1024;

        AudioSpec outSpec;
        outSpec.sampleRate     = 48000;
        outSpec.format         = AudioFormatS16;
        outSpec.numChannel     = 1; // Mono
        outSpec.bitsPerSample  = 16;
        outSpec.bytesPerSample = 2;
        outSpec.samples        = 1024;

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<int16_t> inBuffer(1024, 0);
        std::vector<int16_t> outBuffer(2048, 0);
        size_t outLen = outBuffer.size() * sizeof(int16_t);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int16_t),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }

    TEST_CASE("resample with channel conversion")
    {
        AudioSpec inSpec;
        inSpec.sampleRate     = 44100;
        inSpec.format         = AudioFormatS16;
        inSpec.numChannel     = 2; // Stereo
        inSpec.bitsPerSample  = 16;
        inSpec.bytesPerSample = 2;
        inSpec.samples        = 1024;

        AudioSpec outSpec;
        outSpec.sampleRate     = 48000;
        outSpec.format         = AudioFormatS16;
        outSpec.numChannel     = 1; // Mono (channel conversion)
        outSpec.bitsPerSample  = 16;
        outSpec.bytesPerSample = 2;
        outSpec.samples        = 1024;

        AudioResample resample(inSpec, outSpec);
        REQUIRE(resample.initCheck() == sdk_utils::OK);

        std::vector<int16_t> inBuffer(1024, 0);
        std::vector<int16_t> outBuffer(2048, 0);
        size_t outLen = outBuffer.size() * sizeof(int16_t);

        int result = resample.resample(inBuffer.data(), inBuffer.size() * sizeof(int16_t),
                                       outBuffer.data(), &outLen);
        CHECK(result == sdk_utils::OK);
        CHECK(outLen > 0);
    }
}
