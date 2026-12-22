#pragma once
#include "AudioBuffer.h"
#include "AudioCommon.hpp"
#include "ErrorUtils.h"
#include "NonCopyable.hpp"
#include <vector>

class ExtractorHelper;
struct SourcePcmChunk;

// 量测仪器（测试专用，GLOSSARY「解码器内部」·解码量测仪器）：构造即同步解完整段，
// 交出合并后的 interleaved PCM、解码后的 spec 与拉包计数。它与播放任务泵共用
// 码流适配器接缝：按 codec 与供给形态选适配器、逐块拉取源格式 PCM 块直到 EOS，
// 不再按 codec 自己分支，也不再走整块 metadata 回退路径。
// 生产链（AudioStreamDecoder）不经过本类（规格第 3 节 / ADR 0003）。
class AudioDecodeProcess : public NonCopyable {
public:
    explicit AudioDecodeProcess(ExtractorHelper *extractor);
    ~AudioDecodeProcess();
    sdk_utils::status_t initCheck() { return m_initCheck; }
    AudioBuffer::AudioBufferPtr getDecodeBuffer(void) { return m_decBuf; }
    AudioSpec getDecodeSpec(void) { return m_spec; }
    // 仪器读数：本次解码从包工厂逐包拿到多少包（经适配器的 DecodeSupplyObserver 上报）。
    // 只用于断言「增量路径确实逐包走过」，不参与任何生产判据。
    size_t payloadPacketCount() const { return m_payloadPacketCount; }

private:
    sdk_utils::status_t init();
    void appendPlanarChunk(const SourcePcmChunk &chunk);
    void appendInterleavedChunk(const SourcePcmChunk &chunk);
    void mergeDecodeBuffer(AudioBufferPtr &outBuf,
                           std::vector<AudioBuffer::AudioBufferPtr> &inBufVec);
    void finalizeDecodeBuffer();

    ExtractorHelper *m_extractor;
    AudioCodecID m_codecID;
    AudioSpec m_spec;
    size_t m_decSize;
    std::vector<AudioBuffer::AudioBufferPtr> m_decBufVec;
    AudioBuffer::AudioBufferPtr m_decBuf;
    sdk_utils::status_t m_initCheck;
    size_t m_payloadPacketCount;
};
