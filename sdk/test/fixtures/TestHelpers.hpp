#pragma once

// 测试侧共享小工具（#617 D1）：只收口逐字相同的轮询/排空/写文件/spec 副本。
// 仅测试 TU 包含，不进入生产编译面；调用点的超时/步长/断言保持不变。
// 不依赖 doctest，避免夹具头与断言宏产生耦合。

#include <AudioCommon.hpp>
#include <AudioRingBuffer.h>
#include <AudioStreamDecoder.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace sb_test {

#pragma push_macro("ERROR")
#undef ERROR
inline bool waitForDecoderState(AudioStreamDecoder &decoder, StreamDecoderState expectedState,
                                int timeoutMs)
{
    const int pollMs = 5;
    int elapsed      = 0;
    while (elapsed <= timeoutMs) {
        const StreamDecoderState state = decoder.state();
        if (state == expectedState) {
            return true;
        }
        if (state == StreamDecoderState::ERROR) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
        elapsed += pollMs;
    }
    return false;
}

inline bool waitForDecoderStateWithDrain(AudioStreamDecoder &decoder, AudioRingBuffer &ring,
                                         StreamDecoderState expectedState, int timeoutMs)
{
    const int pollMs = 5;
    int elapsed      = 0;
    std::vector<char> drain(4096);
    while (elapsed <= timeoutMs) {
        while (ring.availableRead() > 0) {
            const size_t once = std::min(drain.size(), ring.availableRead());
            if (ring.read(drain.data(), once) == 0) {
                break;
            }
        }

        const StreamDecoderState state = decoder.state();
        if (state == expectedState) {
            return true;
        }
        if (state == StreamDecoderState::ERROR) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(pollMs));
        elapsed += pollMs;
    }
    return false;
}
#pragma pop_macro("ERROR")

// 消费端驱动：从 ring 取走恰好 bytes 字节（跨多次 read），超时返回已取到的量。
inline size_t drainBytes(AudioRingBuffer &ring, size_t bytes, int timeoutMs = 5000)
{
    std::vector<char> buf(4096);
    size_t total = 0;
    int waited   = 0;
    while (total < bytes && waited <= timeoutMs) {
        const size_t avail = ring.availableRead();
        if (avail == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            waited += 2;
            continue;
        }
        const size_t once = std::min({ buf.size(), avail, bytes - total });
        const size_t got  = ring.read(buf.data(), once);
        if (got == 0) {
            break;
        }
        total += got;
    }
    return total;
}

inline bool writeBytes(const std::string &path, const std::vector<char> &bytes)
{
    std::ofstream out(path.c_str(), std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return out.good();
}

inline AudioSpec makeSpec(uint64_t durationMs)
{
    AudioSpec spec;
    spec.sampleRate     = 48000;
    spec.numChannel     = 1;
    spec.bitsPerSample  = 16;
    spec.bytesPerSample = 2;
    spec.format         = AudioFormatS16;
    spec.samples        = 0;
    spec.durationMs     = durationMs;
    return spec;
}

} // namespace sb_test
