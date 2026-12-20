#include "AIFFExtractor.h"
#include "ErrorUtils.h"
#include "LyricsTag.hpp"
#include "LogWrapper.h"
#include <algorithm>
#include <cstring>

#define LOG_TAG "AIFFExtractor"

using namespace sdk_utils;
using namespace AIFF;
bool AIFFExtractor::sniff(DataSourceBase *source)
{
    uint8_t buf[12] = { 0 };
    if (!readHeader(source, buf, sizeof(buf))) {
        return false;
    }
    if (memcmp(buf, "FORM", 4) != 0) {
        return false;
    }
    return (memcmp(buf + 8, "AIFF", 4) == 0) || (memcmp(buf + 8, "AIFC", 4) == 0);
}

AIFFExtractor::AIFFExtractor(DataSourceBase *source)
    : m_dataSource(source)
    , m_initCheck(NO_INIT)
    , m_validFormat(false)
    , m_dataTruncated(false)
    , m_audioSpec()
    , m_audioCodecID(AUDIO_CODEC_ID_NONE)
    , m_dataOffset(0)
    , m_dataSize(0)
    , m_reader()
    , m_nextPacketIndex(0)
{
    m_initCheck = init();
}

AIFFExtractor::~AIFFExtractor() { }

PcmPacketReader *AIFFExtractor::reader()
{
    if (m_reader == nullptr && m_dataSource != nullptr) {
        const size_t frameBytes = static_cast<size_t>(m_audioSpec.numChannel)
            * static_cast<size_t>(m_audioSpec.bytesPerSample);
        m_reader.reset(new PcmPacketReader(m_dataSource, m_dataOffset,
                                           static_cast<off64_t>(m_dataSize), frameBytes));
        m_nextPacketIndex = 0;
    }
    return m_reader.get();
}

AudioBuffer::AudioBufferPtr AIFFExtractor::packetAt(size_t index)
{
    PcmPacketReader *packetReader = reader();
    if (packetReader == nullptr) {
        return nullptr;
    }
    // 只支持顺序拉取。index == 0 是「本段包序列的第一包」：回到 SSND 起点重来
    //（新任务与顺序重放 seek 都从这里起）。其余跳跃不接受。
    if (index == 0) {
        packetReader->rewind();
        m_nextPacketIndex = 0;
    } else if (index != m_nextPacketIndex) {
        return nullptr;
    }

    AudioBuffer::AudioBufferPtr packet;
    if (!packetReader->nextPacket(packet)) {
        return nullptr;
    }
    // AIFF 的 PCM 是大端：逐包在交出之前换成主机字节序（旧形式是整段换一次）。
    AudioBuffer2HostEndian(packet, m_audioSpec);
    ++m_nextPacketIndex;
    return packet;
}

int64_t AIFFExtractor::packetBytePosition() const
{
    return m_reader != nullptr ? m_reader->position() : 0;
}

bool AIFFExtractor::parseSoundChunk(const AIFF::Chunk &ck, off64_t &offset,
                                    off64_t fileSize)
{
    uint8_t temp[8];
    if (m_dataSource->readAt(offset, temp, sizeof(temp)) < (ssize_t)sizeof(temp)) {
        return false;
    }
    offset += sizeof(temp);
    LOGI("offset=%u", U32_AT(&temp[0]));
    LOGI("blockSize=%u", U32_AT(&temp[4]));

    // 规格 T2 / 条目 6：与 wav 同一条规则——按 min(声明长度, 文件剩余) 读。
    // durationMs 仍由 COMM 的 numSampleFrames 得出（标称值不变）。
    uint64_t declaredSize
        = (ck.chunkSize > sizeof(temp)) ? ck.chunkSize - sizeof(temp) : 0;
    uint64_t available
        = (static_cast<uint64_t>(fileSize) > static_cast<uint64_t>(offset))
        ? static_cast<uint64_t>(fileSize) - static_cast<uint64_t>(offset)
        : 0;
    m_dataTruncated      = declaredSize > available;
    size_t soundDataSize = static_cast<size_t>(std::min(declaredSize, available));
    LOGI("soundDataSize=%u (declared %llu%s)", (unsigned)soundDataSize,
         (unsigned long long)declaredSize, m_dataTruncated ? ", truncated" : "");
    if (soundDataSize == 0) {
        return false;
    }
    // payload 不再在 init 期整首装载、也不整段换字节序（ADR 0003：只留 O(1) 摘要）：
    // 切片与换字节序都发生在播放期，由 packetAt() 逐包完成。
    m_dataOffset      = offset;
    m_dataSize        = soundDataSize;
    offset           += soundDataSize;
    // 可播样本按实际读到的算（规格 T2），标称时长留在 durationMs 里
    if (m_audioSpec.numChannel > 0 && m_audioSpec.bytesPerSample > 0) {
        size_t frames
            = soundDataSize / (m_audioSpec.numChannel * m_audioSpec.bytesPerSample);
        if (frames < m_audioSpec.samples) {
            m_audioSpec.samples = frames;
        }
    }
    return true;
}

status_t AIFFExtractor::init()
{
    off64_t offset = 0, fileSize = 0;
    int invalidChunkCount = 0;
    lyrics_tag::Collector lyricsCollector;
    m_dataSource->getSize(&fileSize);
    while (1) {
        if (offset >= fileSize) {
            break;
        }
        uint8_t chunkHeader[8];
        if (m_dataSource->readAt(offset, chunkHeader, sizeof(chunkHeader))
            < (ssize_t)sizeof(chunkHeader)) {
            m_validFormat = false;
            break;
        }
        offset += sizeof(chunkHeader);
        Chunk ck;
        ck.chunkID   = U32_AT(&chunkHeader[0]);
        ck.chunkSize = U32_AT(&chunkHeader[4]);
        LOGI("chunkID=%#x, chunkSize=%d", ck.chunkID, ck.chunkSize);

        if (ck.chunkID == kChunkID_FORM) {
            uint8_t formType[4];
            if (m_dataSource->readAt(offset, formType, sizeof(formType))
                < (ssize_t)sizeof(formType)) {
                m_validFormat = false;
                break;
            }
            offset += sizeof(formType);
            if (memcmp(formType, "AIFF", 4) == 0) {
                m_validFormat = true;
            } else if (memcmp(formType, "AIFC", 4) == 0) {
                m_validFormat = true;
            } else {
                m_validFormat = false;
                break;
            }

        } else if (ck.chunkID == kChunkID_COMM) {
            // COMM 最小长度 18 字节（channels 2 + frames 4 + sampleSize 2 + rate 10）；
            // chunkSize < 18 原实现会让下面的 offset 加法无符号下溢回退。
            if (ck.chunkSize < 18) {
                LOG_ERROR(LOG_TAG, "invalid COMM chunkSize=%u", (unsigned)ck.chunkSize);
                m_validFormat = false;
                break;
            }
            uint8_t temp[18];
            if (m_dataSource->readAt(offset, temp, sizeof(temp)) < (ssize_t)sizeof(temp)) {
                m_validFormat = false;
                break;
            }
            offset += sizeof(temp);
            std::shared_ptr<CommonChunk> cChunk(new CommonChunk());
            cChunk->chunkID         = ck.chunkID;
            cChunk->chunkSize       = ck.chunkSize;
            cChunk->numChannels     = U16_AT(&temp[0]);
            cChunk->numSampleFrames = U32_AT(&temp[2]);
            cChunk->sampleSize      = U16_AT(&temp[6]);
            cChunk->sampleRate      = (uint32_t)ieee754_80bits_to_long_double(&temp[8]);
            LOGI("numChannels=%u", cChunk->numChannels);
            LOGI("numSampleFrames=%u", cChunk->numSampleFrames);
            LOGI("sampleSize=%u", cChunk->sampleSize);
            LOGI("sampleRate=%u", cChunk->sampleRate);
            // COMM 字段全部来自不可信文件字节：与 WAV 同口径做值域白名单，
            // 拒绝 sampleRate==0（durationMs 除零）、sampleSize<8（步长 0 死循环）、
            // 越界声道数与非白名单位深。
            const bool channelsOk = cChunk->numChannels >= 1 && cChunk->numChannels <= 8;
            const uint16_t bits   = cChunk->sampleSize;
            const bool bitsOk     = bits == 8 || bits == 16 || bits == 24 || bits == 32 || bits == 64;
            if (!channelsOk || !bitsOk || cChunk->sampleRate == 0) {
                LOG_ERROR(LOG_TAG, "invalid COMM fields: channels=%u sampleSize=%u sampleRate=%u",
                          (unsigned)cChunk->numChannels, (unsigned)cChunk->sampleSize,
                          (unsigned)cChunk->sampleRate);
                m_validFormat = false;
                break;
            }
            commonChunk2AudioSpec(cChunk.get(), m_audioSpec);
            offset += ck.chunkSize - sizeof(temp);
        } else if (ck.chunkID == kChunkID_FVER) {
            uint8_t temp[4];
            if (m_dataSource->readAt(offset, temp, sizeof(temp)) < (ssize_t)sizeof(temp)) {
                m_validFormat = false;
                break;
            }
            offset += sizeof(temp);
            // FVER 只对 AIFC 有意义，读出来只为日志：不保留 chunk 表（#61 的 O(1) 摘要）。
            LOGI("timestamp=%u", U32_AT(&temp[0]));
        } else if (ck.chunkID == kChunkID_SSND) {
            if (!parseSoundChunk(ck, offset, fileSize)) {
                m_validFormat = false;
                break;
            }
        } else if (ck.chunkID == kChunkID_ID3) {
            // #660 P2：`ID3 ` chunk 有界读入内存，交既有 ID3 解析 USLT（与 mp3 同一份规则）。
            // 只影响歌词：读不足 / 非 ID3 头静默，chunk 偏移与奇偶 padding 仍走下方统一规则。
            lyrics_tag::collectUsltFromId3Chunk(m_dataSource, offset, ck.chunkSize,
                                                lyricsCollector);
            offset += static_cast<off64_t>(ck.chunkSize);
        } else {
            // 未知 chunk（`CHAN` 通道布局、`FLLR` 填充、AIFC 扩展块…）：**连 payload 一起跳过**。
            // 只计数不前进会把 payload 当下一段头继续读，累计超限后整个文件判死——真实世界的
            // AIFF/AIFC 几乎都带这类块（#518）。
            if (invalidChunkCount++ > 15) {
                m_validFormat = false;
                break;
            }
            // 头已在上面消耗 8 字节，故 `chunkSize == 0` 时 offset 仍前进、不会原地打转；
            // 上面的上限保留，它挡的是「连续十几个 0 长块」这类病态输入。
            // padding 不在这里加：它与块的种类无关，统一交给循环尾部的规则（见下）。
            LOGI("skip unknown chunkID=%#x, bytes=%u", ck.chunkID, (unsigned)ck.chunkSize);
            offset += static_cast<off64_t>(ck.chunkSize);
        }

        // chunk 一律在**偶字节边界**上对齐：`chunkSize` 为奇数时，其后还有 1 字节 padding，
        // 而 padding **不计入** chunkSize。这条对已知块同样成立——旧实现只在未知块上补，
        // 于是尾部带 padding 的 `SSND` 会把 offset 停在最后一个 padding 字节上，下一轮拿它
        // 当 chunk 头读、`readAt` 不足 8 字节 ⇒ 整份文件判 NO_INIT。真实素材 TagLib
        // `tests/data/noise.aif`（1ch / 24-bit / 44.1kHz，101 帧）正是这种形状：`SSND`
        // 声明 311 B（8 B 头 + 101 × 3 B，奇数），文件末尾多 1 字节 padding，曾让 `.aif`
        // 完全打不开（#521）。合成素材的 `SSND` 恒为偶数，长期绕过了这一格。
        // FORM 是唯一例外：它的「payload」就是后续所有 chunk，跳过它等于跳过整个文件。
        // 只对 FORM 放行不是「宽松」而是必需的语义区分。
        if (ck.chunkID != kChunkID_FORM && (ck.chunkSize & 1) != 0) {
            offset += 1;
        }
    }

    if (!m_validFormat) {
        return NO_INIT;
    }

    m_lyrics = lyricsCollector.text();
    if (m_lyrics.empty() && lyricsCollector.rejected()) {
        LOGW("lyrics rejected path=%s reason=%s bytes=%zu",
             lyrics_tag::sourcePath(m_dataSource).c_str(),
             lyrics_tag::reasonName(lyricsCollector.rejectReason()),
             lyricsCollector.rejectBytes());
    }

    m_audioCodecID = AUDIO_CODEC_ID_NONE;
    normalizeAudioSpec(m_audioSpec);
    return OK;
}

void AIFFExtractor::commonChunk2AudioSpec(const AIFF::CommonChunk *cChunk, AudioSpec &audioSpec)
{
    audioSpec.numChannel     = cChunk->numChannels;
    audioSpec.sampleRate     = cChunk->sampleRate;
    audioSpec.bitsPerSample  = cChunk->sampleSize;
    audioSpec.bytesPerSample = cChunk->sampleSize >> 3;
    audioSpec.format         = getAudioFormatByBitPreSample(cChunk->sampleSize);
    audioSpec.samples        = cChunk->numSampleFrames;
    audioSpec.durationMs
        = cChunk->sampleRate > 0 ? (uint64_t)cChunk->numSampleFrames * 1000 / cChunk->sampleRate : 0;
    LOGI("durationMs=%llu", audioSpec.durationMs);
}

void AIFFExtractor::AudioBuffer2HostEndian(AudioBuffer::AudioBufferPtr &audioBuf,
                                           const AudioSpec &spec)
{
    // AIFF is big endian
    if (!is_little_endian() || audioBuf == nullptr || spec.bytesPerSample <= 0) {
        return;
    }

    const size_t bytesPerSample = static_cast<size_t>(spec.bytesPerSample);
    for (size_t i = 0; i + bytesPerSample <= audioBuf->size(); i += bytesPerSample) {
        if (spec.bytesPerSample == 2) {
            uint16_t *p = (uint16_t *)(audioBuf->data() + i);
            *p          = U16_AT((uint8_t *)(audioBuf->data() + i));
        } else if (spec.bytesPerSample == 3) {
            // 24-bit PCM 是 3 字节紧凑打包、没有 4 字节对齐的容器，#520 之前这里没有分支，
            // 于是大端样本被原样交给下游（S24 的语义是小端打包）。逐字节倒序即可，
            // 不必借助 32 位整型：读越界 1 字节在包尾会踩到下一个包的元数据。
            uint8_t *p = (uint8_t *)(audioBuf->data() + i);
            const uint8_t head = p[0];
            p[0]               = p[2];
            p[2]               = head;
        } else if (spec.bytesPerSample == 4) {
            uint32_t *p = (uint32_t *)(audioBuf->data() + i);
            *p          = U32_AT((uint8_t *)(audioBuf->data() + i));
        } else if (spec.bytesPerSample == 8) {
            uint64_t *p = (uint64_t *)(audioBuf->data() + i);
            *p          = U64_AT((uint8_t *)(audioBuf->data() + i));
        }
    }
}
