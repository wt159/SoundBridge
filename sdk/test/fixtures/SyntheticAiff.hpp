#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

/**
 * @brief 合成 AIFF 素材（#518）：FORM/AIFF + COMM(18) [+ 若干未知 chunk] + SSND，PCM16/PCM24 大端。
 *
 * @details 真实世界的 AIFF/AIFC 几乎都带 AIFFExtractor 不认识的块（`CHAN` 通道布局、
 *          `FLLR` 填充、AIFC 扩展块），而 chunk 又在**偶字节边界**上对齐——padding 字节
 *          **不计入** chunkSize。合成素材把这两件事变成可控、可断言的字节：
 *            - `unknownChunkSizes` 逐项注入未知块，长度取奇数才能逼出 padding 分支；
 *            - `padUnknownChunks = false` 造「缺 padding」的对照素材，用来证明判据不是恒真。
 *          已知块（COMM / SSND）一律按标准布局写；PCM 用 32 帧换向的方波，
 *          任意一小段都含非零样本，便于断言「取到的是哪一段大端数据换成了主机序」。
 *          `bitsPerSample = 24` 产出 3 字节紧凑打包的样本，用来压 #520 的
 *          「24-bit 没有字节序分支、下游也没有 3 B/采样承载」那条路径。
 *
 *          只服务于测试：采样率按 < 65536 编码（80 位 extended 的尾数直接左移 48 位）。
 */
namespace synthetic_aiff {

inline void putBE16(std::vector<char> &bytes, size_t offset, uint16_t value)
{
    bytes[offset]     = static_cast<char>((value >> 8) & 0xFF);
    bytes[offset + 1] = static_cast<char>(value & 0xFF);
}

inline void putBE32(std::vector<char> &bytes, size_t offset, uint32_t value)
{
    for (int i = 0; i < 4; ++i) {
        bytes[offset + i] = static_cast<char>((value >> (24 - 8 * i)) & 0xFF);
    }
}

// 80-bit IEEE 754 extended：1 符号 + 15 指数（bias 16383）+ 64 位尾数（含隐含整数位）。
// 整数采样率写成「尾数 = value << 48、指数 = 16383 + 63 - 48 = 16398」。
inline void putBE80(std::vector<char> &bytes, size_t offset, uint32_t value)
{
    const uint16_t exponent = 16398;
    const uint64_t mantissa = static_cast<uint64_t>(value) << 48;
    bytes[offset]           = static_cast<char>((exponent >> 8) & 0xFF);
    bytes[offset + 1]       = static_cast<char>(exponent & 0xFF);
    for (int i = 0; i < 8; ++i) {
        bytes[offset + 2 + i] = static_cast<char>((mantissa >> (56 - 8 * i)) & 0xFF);
    }
}

struct AiffLayout {
    int seconds                = 1;
    uint32_t sampleRate        = 16000;
    uint16_t channels          = 1;
    uint16_t bitsPerSample     = 16; // 16 或 24；24 用来压 #520 的「3 字节紧凑打包」分支
    int16_t amplitude          = 8000; // 以 16-bit 幅度表述，24-bit 时左移 8 位写入
    // 每个元素 = 一个未知块（一律写 `FLLR`）的 payload 字节数。
    std::vector<uint32_t> unknownChunkSizes;
    // false = 故意不写奇数长度块的 padding 字节（对照素材，不该被当成正常路径）。
    bool padUnknownChunks = true;
};

inline std::vector<char> makeAiffBytes(const AiffLayout &layout)
{
    const int seconds         = layout.seconds < 1 ? 1 : layout.seconds;
    const uint16_t bits       = layout.bitsPerSample == 24 ? 24 : 16;
    const uint32_t bytesEach  = bits / 8u;
    const uint32_t frameBytes = static_cast<uint32_t>(layout.channels) * bytesEach;
    const uint32_t frames     = layout.sampleRate * static_cast<uint32_t>(seconds);
    const uint32_t dataSize   = frames * frameBytes;

    uint32_t body = 4;       // formType 'AIFF'
    body += 8 + 18;          // COMM
    for (size_t i = 0; i < layout.unknownChunkSizes.size(); ++i) {
        const uint32_t size = layout.unknownChunkSizes[i];
        body += 8 + size;
        if (layout.padUnknownChunks && (size & 1) != 0) {
            body += 1;
        }
    }
    body += 8 + 8 + dataSize; // SSND（offset + blockSize 各 4 字节）

    std::vector<char> bytes(8 + body, 0);
    std::memcpy(&bytes[0], "FORM", 4);
    putBE32(bytes, 4, body);
    std::memcpy(&bytes[8], "AIFF", 4);

    size_t offset = 12;
    std::memcpy(&bytes[offset], "COMM", 4);
    putBE32(bytes, offset + 4, 18);
    putBE16(bytes, offset + 8, layout.channels);
    putBE32(bytes, offset + 10, frames);
    putBE16(bytes, offset + 14, bits); // sampleSize
    putBE80(bytes, offset + 16, layout.sampleRate);
    offset += 8 + 18;

    for (size_t i = 0; i < layout.unknownChunkSizes.size(); ++i) {
        const uint32_t size = layout.unknownChunkSizes[i];
        std::memcpy(&bytes[offset], "FLLR", 4);
        putBE32(bytes, offset + 4, size);
        std::memset(&bytes[offset + 8], 0x5A, size);
        offset += 8 + size;
        if (layout.padUnknownChunks && (size & 1) != 0) {
            bytes[offset] = 0; // padding 内容按规范无意义，写 0 让「跳过」与「当数据读」都可辨
            offset += 1;
        }
    }

    std::memcpy(&bytes[offset], "SSND", 4);
    putBE32(bytes, offset + 4, 8 + dataSize);
    putBE32(bytes, offset + 8, 0);  // offset
    putBE32(bytes, offset + 12, 0); // blockSize
    offset += 16;

    for (uint32_t i = 0; i < frames; ++i) {
        const int32_t wide
            = ((i / 32) % 2 == 0) ? layout.amplitude : -static_cast<int32_t>(layout.amplitude);
        // 24-bit 的样本值按 16-bit 幅度左移 8 位写：低位 8 个 0，换算回 16-bit 时无量化差，
        // 断言侧可以用「首样本 == amplitude」这一条同时覆盖 16/24 两档。
        const uint32_t sample = static_cast<uint32_t>(wide) << (bits - 16);
        for (uint16_t ch = 0; ch < layout.channels; ++ch) {
            const size_t pos = offset + static_cast<size_t>(i) * frameBytes + ch * bytesEach;
            if (bits == 24) {
                bytes[pos]     = static_cast<char>((sample >> 16) & 0xFF);
                bytes[pos + 1] = static_cast<char>((sample >> 8) & 0xFF);
                bytes[pos + 2] = static_cast<char>(sample & 0xFF);
            } else {
                putBE16(bytes, pos, static_cast<uint16_t>(sample & 0xFFFF));
            }
        }
    }
    return bytes;
}

inline std::vector<char> makeToneAiffBytesAt(int seconds, uint32_t sampleRate, uint16_t channels)
{
    AiffLayout layout;
    layout.seconds    = seconds;
    layout.sampleRate = sampleRate;
    layout.channels   = channels;
    return makeAiffBytes(layout);
}

} // namespace synthetic_aiff
