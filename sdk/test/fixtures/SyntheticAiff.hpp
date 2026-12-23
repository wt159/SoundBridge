#pragma once
#include <cstddef>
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
 *            - `padUnknownChunks = false` 造「缺 padding」的对照素材，用来证明判据不是恒真；
 *            - `framesOverride` 让数据段长度可控：24-bit 单声道配奇数帧 ⇒ `SSND` 的
 *              chunkSize 为奇数 ⇒ 文件末尾多 1 字节 padding（TagLib `noise.aif` 的 311 B
 *              就是这个形状，见 #521）。这条路径与「未知块奇偶」是两件事，别混成一条。
 *          已知块（COMM / SSND）一律按标准布局写；PCM 用 32 帧换向的方波，
 *          任意一小段都含非零样本，便于断言「取到的是哪一段大端数据换成了主机序」。
 *          `bitsPerSample = 24` 产出 3 字节紧凑打包的样本，用来压 #520 的
 *          「24-bit 没有字节序分支、下游也没有 3 B/采样承载」那条路径。
 *
 *          只服务于测试：采样率按 < 65536 编码（80 位 extended 的尾数直接左移 48 位）。
 *          FORM 的 size 按规范**含**尾部 padding；上游有的写入器会少算这 1 字节
 *          （TagLib 那份 4391 vs 4392），解析器不依赖 formSize，故这里不刻意复刻。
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
    int seconds         = 1;
    uint32_t sampleRate = 16000;
    uint16_t channels   = 1;
    uint16_t bitsPerSample = 16; // 16 或 24；24 用来压 #520 的「3 字节紧凑打包」分支
    int16_t amplitude       = 8000; // 以 16-bit 幅度表述，24-bit 时左移 8 位写入
    // 0 = 由 sampleRate × seconds 推出；非 0 时直接用它。24-bit 单声道配奇数帧可造出
    // 奇数长度的 SSND（chunkSize = 8 + 3 × frames），用来覆盖「已知块也要补 padding」。
    uint32_t framesOverride = 0;
    // 每个元素 = 一个未知块（一律写 `FLLR`）的 payload 字节数。
    std::vector<uint32_t> unknownChunkSizes;
    // 前 N 个未知块写在 COMM **之前**：mutagen `8k-4ch-1s-silence.aif` 的 `CHAN` 正在这个位置。
    // 解析器对块序不敏感，但判据应当照真实形状建，别把「CHAN 一定在 COMM 之后」写进假设。
    std::size_t unknownChunksBeforeComm = 0;
    // false = 故意不写奇数长度块的 padding 字节（对照素材，不该被当成正常路径）。
    bool padUnknownChunks               = true;
    // true = FORM 的 size 字段写成「body − 1」，复刻 TagLib `noise.aif` 的写法（4391 vs 4392：
    // 它没把尾部 padding 算进去）。解析器不读 formSize，这条用来证明「不依赖它」，
    // 同时让「FORM 例外」那条规则变得可判——真按 chunkSize 奇偶给 FORM 补字节，头就错位。
    bool formSizeShortByOne             = false;
};

// 一个 chunk 在文件里占的字节数：8 字节头 + payload + （奇数长度时的 1 字节 padding）。
inline uint32_t aiffChunkSpan(uint32_t payloadSize, bool pad)
{
    return 8 + payloadSize + ((pad && (payloadSize & 1) != 0) ? 1u : 0u);
}

inline void appendUnknownChunk(std::vector<char> &bytes, size_t &offset, uint32_t size, bool pad)
{
    std::memcpy(&bytes[offset], "FLLR", 4);
    putBE32(bytes, offset + 4, size);
    std::memset(&bytes[offset + 8], 0x5A, size);
    offset += 8 + size;
    if (pad && (size & 1) != 0) {
        bytes[offset] = 0; // padding 内容按规范无意义，写 0 让「跳过」与「当数据读」都可辨
        offset += 1;
    }
}

inline std::vector<char> makeAiffBytes(const AiffLayout &layout)
{
    const int seconds         = layout.seconds < 1 ? 1 : layout.seconds;
    const uint16_t bits       = layout.bitsPerSample == 24 ? 24 : 16;
    const uint32_t bytesEach  = bits / 8u;
    const uint32_t frameBytes = static_cast<uint32_t>(layout.channels) * bytesEach;
    const uint32_t frames     = layout.framesOverride != 0
            ? layout.framesOverride
            : layout.sampleRate * static_cast<uint32_t>(seconds);
    const uint32_t dataSize   = frames * frameBytes;
    const uint32_t ssndSize   = 8 + dataSize; // offset + blockSize 各 4 字节
    const uint32_t ssndPad    = ssndSize & 1u;
    const size_t beforeComm   = layout.unknownChunksBeforeComm < layout.unknownChunkSizes.size()
          ? layout.unknownChunksBeforeComm
          : layout.unknownChunkSizes.size();

    uint32_t body = 4; // formType 'AIFF'
    for (size_t i = 0; i < beforeComm; ++i) {
        body += aiffChunkSpan(layout.unknownChunkSizes[i], layout.padUnknownChunks);
    }
    body += 8 + 18; // COMM
    for (size_t i = beforeComm; i < layout.unknownChunkSizes.size(); ++i) {
        body += aiffChunkSpan(layout.unknownChunkSizes[i], layout.padUnknownChunks);
    }
    body += 8 + ssndSize + ssndPad;

    std::vector<char> bytes(8 + body, 0);
    std::memcpy(&bytes[0], "FORM", 4);
    putBE32(bytes, 4, layout.formSizeShortByOne ? body - 1 : body);
    std::memcpy(&bytes[8], "AIFF", 4);

    size_t offset = 12;
    for (size_t i = 0; i < beforeComm; ++i) {
        appendUnknownChunk(bytes, offset, layout.unknownChunkSizes[i], layout.padUnknownChunks);
    }

    std::memcpy(&bytes[offset], "COMM", 4);
    putBE32(bytes, offset + 4, 18);
    putBE16(bytes, offset + 8, layout.channels);
    putBE32(bytes, offset + 10, frames);
    putBE16(bytes, offset + 14, bits); // sampleSize
    putBE80(bytes, offset + 16, layout.sampleRate);
    offset += 8 + 18;

    for (size_t i = beforeComm; i < layout.unknownChunkSizes.size(); ++i) {
        appendUnknownChunk(bytes, offset, layout.unknownChunkSizes[i], layout.padUnknownChunks);
    }

    std::memcpy(&bytes[offset], "SSND", 4);
    putBE32(bytes, offset + 4, ssndSize);
    putBE32(bytes, offset + 8, 0); // offset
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
    // 奇数长度的 SSND 之后那 1 字节 padding 已计入 `body`，`bytes` 零初始化即为全 0；
    // 需要「缺 padding」的对照素材时改 `padUnknownChunks` 不生效——那条只管未知块。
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
