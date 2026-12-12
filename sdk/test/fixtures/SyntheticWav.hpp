#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

/**
 * @brief 合成 WAV 素材：标准 44 字节 RIFF/WAVE 头 + PCM16/PCM24。
 * @details 判据要的是可控时长与可控负载，不依赖 `music/` 下的真实素材：
 *          - `makeSilentWavBytes`：全零数据，用于 EOS / 欠流 / 写失败判据；
 *          - `makeToneWavBytes`：非零方波，用于「只让全零负载失败」的静音分支判据
 *            （规格 §7.2），保证正常分支读出的 PCM 不可能整块为零。
 *          默认 44.1 kHz / 双声道；`makeToneWavBytesAt` 可指定采样率与声道数，
 *          供需要复刻特定素材规格的用例使用（#360）。
 *          `bitsPerSample = 24` 产出 3 字节紧凑打包的 PCM（小端），样本值仍是
 *          「16-bit 幅度左移 8 位」——用来压 #520 的 3 B/采样路径，换算回 16-bit 无量化差。
 */
inline std::vector<char> makeWavBytes(int seconds, int16_t amplitude, uint32_t sampleRate,
                                      uint16_t channels, uint16_t bitsPerSample = 16)
{
    const uint32_t bytesEach  = bitsPerSample / 8u;
    const uint32_t blockAlign = channels * bytesEach;
    const uint32_t dataSize
        = sampleRate * blockAlign * static_cast<uint32_t>(seconds < 1 ? 1 : seconds);
    std::vector<char> bytes(44 + dataSize, 0);

    auto putU16 = [&bytes](size_t offset, uint16_t value) {
        bytes[offset]     = static_cast<char>(value & 0xFF);
        bytes[offset + 1] = static_cast<char>((value >> 8) & 0xFF);
    };
    auto putU32 = [&bytes](size_t offset, uint32_t value) {
        for (int i = 0; i < 4; ++i) {
            bytes[offset + i] = static_cast<char>((value >> (8 * i)) & 0xFF);
        }
    };

    std::memcpy(&bytes[0], "RIFF", 4);
    putU32(4, 36 + dataSize);
    std::memcpy(&bytes[8], "WAVE", 4);
    std::memcpy(&bytes[12], "fmt ", 4);
    putU32(16, 16);
    putU16(20, 1); // WAVE_FORMAT_PCM
    putU16(22, channels);
    putU32(24, sampleRate);
    putU32(28, sampleRate * blockAlign);
    putU16(32, static_cast<uint16_t>(blockAlign));
    putU16(34, bitsPerSample);
    std::memcpy(&bytes[36], "data", 4);
    putU32(40, dataSize);

    if (amplitude != 0) {
        // 32 样本换向的方波：任意 4096 B 块都含非零样本，不会与「全零负载」判据混淆。
        const size_t samples = dataSize / blockAlign;
        for (size_t i = 0; i < samples; ++i) {
            const int32_t wide
                = ((i / 32) % 2 == 0) ? amplitude : -static_cast<int32_t>(amplitude);
            const uint32_t sample = static_cast<uint32_t>(wide) << (bitsPerSample - 16);
            for (uint16_t ch = 0; ch < channels; ++ch) {
                const size_t offset = 44 + i * blockAlign + ch * bytesEach;
                if (bitsPerSample == 24) {
                    bytes[offset]     = static_cast<char>(sample & 0xFF);
                    bytes[offset + 1] = static_cast<char>((sample >> 8) & 0xFF);
                    bytes[offset + 2] = static_cast<char>((sample >> 16) & 0xFF);
                } else {
                    bytes[offset]     = static_cast<char>(sample & 0xFF);
                    bytes[offset + 1] = static_cast<char>((sample >> 8) & 0xFF);
                }
            }
        }
    }
    return bytes;
}

inline std::vector<char> makeWavBytes(int seconds, int16_t amplitude)
{
    return makeWavBytes(seconds, amplitude, 44100, 2);
}

inline std::vector<char> makeSilentWavBytes(int seconds) { return makeWavBytes(seconds, 0); }

inline std::vector<char> makeToneWavBytes(int seconds) { return makeWavBytes(seconds, 8000); }

inline std::vector<char> makeToneWavBytesAt(int seconds, uint32_t sampleRate, uint16_t channels)
{
    return makeWavBytes(seconds, 8000, sampleRate, channels);
}
