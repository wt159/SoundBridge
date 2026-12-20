#include "WAVExtractor.h"
#include "ErrorUtils.h"
#include "LogWrapper.h"
#include "LyricsTag.hpp"
#include <algorithm>
#include <cstring>

#define LOG_TAG "WAVExtractor"

using namespace sdk_utils;
bool WAVExtractor::sniff(DataSourceBase *source)
{
    uint8_t buf[12] = { 0 };
    if (!readHeader(source, buf, sizeof(buf))) {
        return false;
    }
    return memcmp(buf, "RIFF", 4) == 0 && memcmp(buf + 8, "WAVE", 4) == 0;
}

#define CHANNEL_MASK_USE_CHANNEL_ORDER 0

enum {
    WAVE_FORMAT_PCM        = 0x0001,
    WAVE_FORMAT_IEEE_FLOAT = 0x0003,
    WAVE_FORMAT_ALAW       = 0x0006,
    WAVE_FORMAT_MULAW      = 0x0007,
    WAVE_FORMAT_MSGSM      = 0x0031,
    WAVE_FORMAT_EXTENSIBLE = 0xFFFE
};

static const char *WAVEEXT_SUBFORMAT   = "\x00\x00\x00\x00\x10\x00\x80\x00\x00\xAA\x00\x38\x9B\x71";
static const char *AMBISONIC_SUBFORMAT = "\x00\x00\x21\x07\xD3\x11\x86\x44\xC8\xC1\xCA\x00\x00\x00";

static uint32_t U32_LE_AT(const uint8_t *ptr)
{
    return ptr[3] << 24 | ptr[2] << 16 | ptr[1] << 8 | ptr[0];
}

static uint16_t U16_LE_AT(const uint8_t *ptr)
{
    return ptr[1] << 8 | ptr[0];
}

// 内嵌文本歌词（#660 P2）：`data` 之后继续只读扫描 RIFF chunk，只认 `id3 ` / `ID3 `。
// 与既有主循环不同，这里按 RIFF 规范对奇数长度 chunk 跳过 1 字节 padding（否则 data 为
// 奇数大小时会错位一字节）；任何越界 / 截断 / 畸形都只是停止扫描（不进 ID3），绝不改变
// 已经确定的 data 结果——不改 PCM 数据边界、解码路径与既有 WAV 行为。
namespace {

bool isId3ChunkId(const uint8_t *chunkHeader)
{
    return !memcmp(chunkHeader, "id3 ", 4) || !memcmp(chunkHeader, "ID3 ", 4);
}

void scanWavLyricsAfterData(DataSourceBase *source, off64_t offset, size_t remainingSize,
                            lyrics_tag::Collector &collector)
{
    while (remainingSize >= 8 && !collector.hasText()) {
        uint8_t chunkHeader[8];
        if (source->readAt(offset, chunkHeader, sizeof(chunkHeader))
            < static_cast<ssize_t>(sizeof(chunkHeader))) {
            return;
        }
        remainingSize -= sizeof(chunkHeader);
        offset += static_cast<off64_t>(sizeof(chunkHeader));

        const uint32_t chunkSize = U32_LE_AT(&chunkHeader[4]);
        if (chunkSize > remainingSize) {
            return;
        }
        if (isId3ChunkId(chunkHeader)) {
            lyrics_tag::collectUsltFromId3Chunk(source, offset, chunkSize, collector);
        }
        offset += static_cast<off64_t>(chunkSize);
        if ((chunkSize & 1u) != 0) {
            // 奇数长度 chunk 的 padding 不计入 chunkSize（RIFF 偶字节对齐）。
            offset += 1;
            if (remainingSize > 0) {
                remainingSize -= 1;
            }
        }
    }
}

} // namespace

WAVExtractor::WAVExtractor(DataSourceBase *source)
    : m_dataSource(source)
    , m_initCheck(NO_INIT)
    , m_validFormat(false)
    , m_dataTruncated(false)
    , m_waveFormat(0)
    , m_channelMask(0)
    , m_dataOffset(0)
    , m_dataSize(0)
    , m_audioSpec()
    , m_audioCodecID(AUDIO_CODEC_ID_NONE)
    , m_reader()
    , m_nextPacketIndex(0)
{
    m_initCheck = init();
}

WAVExtractor::~WAVExtractor() { }

PcmPacketReader *WAVExtractor::reader()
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

AudioBuffer::AudioBufferPtr WAVExtractor::packetAt(size_t index)
{
    PcmPacketReader *packetReader = reader();
    if (packetReader == nullptr) {
        return nullptr;
    }
    // 只支持顺序拉取。index == 0 是「本段包序列的第一包」：回到数据块起点重来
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
    ++m_nextPacketIndex;
    return packet;
}

int64_t WAVExtractor::packetBytePosition() const
{
    return m_reader != nullptr ? m_reader->position() : 0;
}

status_t WAVExtractor::parseFmtChunk(off64_t offset, uint32_t chunkSize)
{
    if (chunkSize < 16) {
        return NO_INIT;
    }

    uint8_t formatSpec[40];
    if (m_dataSource->readAt(offset, formatSpec, 2) < 2) {
        return NO_INIT;
    }

    m_waveFormat = U16_LE_AT(formatSpec);
    if (m_waveFormat != WAVE_FORMAT_PCM && m_waveFormat != WAVE_FORMAT_IEEE_FLOAT
        && m_waveFormat != WAVE_FORMAT_ALAW && m_waveFormat != WAVE_FORMAT_MULAW
        && m_waveFormat != WAVE_FORMAT_MSGSM && m_waveFormat != WAVE_FORMAT_EXTENSIBLE) {
        LOG_ERROR(LOG_TAG, "Unsupported wave format (%d)", m_waveFormat);
        return ERROR_UNSUPPORTED;
    }

    uint8_t fmtSize = 16;
    if (m_waveFormat == WAVE_FORMAT_EXTENSIBLE) {
        fmtSize = 40;
    }
    if (m_dataSource->readAt(offset, formatSpec, fmtSize) < fmtSize) {
        return NO_INIT;
    }

    m_audioSpec.numChannel = U16_LE_AT(&formatSpec[2]);
    if (m_audioSpec.numChannel < 1 || m_audioSpec.numChannel > 8) {
        LOG_ERROR(LOG_TAG, "Unsupported number of channels (%d)", m_audioSpec.numChannel);
        return ERROR_UNSUPPORTED;
    }
    LOG_INFO(LOG_TAG, "numChannels=%d", m_audioSpec.numChannel);

    if (m_waveFormat != WAVE_FORMAT_EXTENSIBLE) {
        if (m_audioSpec.numChannel != 1 && m_audioSpec.numChannel != 2) {
            LOG_WARNING(LOG_TAG,
                        "More than 2 channels (%d) in non-WAVE_EXT, unknown channel mask",
                        m_audioSpec.numChannel);
        }
    }

    m_audioSpec.sampleRate = U32_LE_AT(&formatSpec[4]);
    LOG_INFO(LOG_TAG, "sampleRate=%d", m_audioSpec.sampleRate);
    if (m_audioSpec.sampleRate == 0) {
        LOG_ERROR(LOG_TAG, "Invalid sample rate (%d)", m_audioSpec.sampleRate);
        return ERROR_MALFORMED;
    }

    m_audioSpec.bitsPerSample  = U16_LE_AT(&formatSpec[14]);
    m_audioSpec.bytesPerSample = m_audioSpec.bitsPerSample >> 3;
    m_audioSpec.format         = getAudioFormatByBitPreSample(m_audioSpec.bitsPerSample);
    LOG_INFO(LOG_TAG, "bitsPerSample=%d", m_audioSpec.bitsPerSample);
    LOG_INFO(LOG_TAG, "bytesPerSample=%d", m_audioSpec.bytesPerSample);
    LOG_INFO(LOG_TAG, "format=%d", m_audioSpec.format);
    if (m_waveFormat == WAVE_FORMAT_EXTENSIBLE) {
        uint16_t validBitsPerSample = U16_LE_AT(&formatSpec[18]);
        if (validBitsPerSample != m_audioSpec.bitsPerSample) {
            if (validBitsPerSample != 0) {
                LOG_ERROR(LOG_TAG, "validBits(%d) != bitsPerSample(%d) are not supported",
                          validBitsPerSample, m_audioSpec.bitsPerSample);
                return ERROR_UNSUPPORTED;
            } else {
                LOG_WARNING(LOG_TAG, "WAVE_EXT has 0 valid bits per sample, ignoring");
            }
        }

        m_channelMask = U32_LE_AT(&formatSpec[20]);
        LOG_DEBUG(LOG_TAG, "numChannels=%d channelMask=0x%x", m_audioSpec.numChannel,
                  m_channelMask);
        if ((m_channelMask >> 18) != 0) {
            LOG_ERROR(LOG_TAG, "invalid channel mask 0x%x", m_channelMask);
            return ERROR_MALFORMED;
        }

        if ((m_channelMask != CHANNEL_MASK_USE_CHANNEL_ORDER)
            && (m_channelMask != (uint32_t)m_audioSpec.numChannel)) {
            LOG_ERROR(LOG_TAG, "invalid number of channels (%d) in channel mask (0x%x)",
                      m_channelMask, m_channelMask);
            return ERROR_MALFORMED;
        }

        m_waveFormat = U16_LE_AT(&formatSpec[24]);
        if (memcmp(&formatSpec[26], WAVEEXT_SUBFORMAT, 14)
            && memcmp(&formatSpec[26], AMBISONIC_SUBFORMAT, 14)) {
            LOG_ERROR(LOG_TAG, "unsupported GUID");
            return ERROR_UNSUPPORTED;
        }
    }

    // #585：EXTENSIBLE 解析出子格式后与非扩展分支走同一份位深/格式白名单，
    // 不允许扩展头绕过校验（此前 EXTENSIBLE 分支不校验位深，扩展型 64-bit
    // float 会被放行，与非扩展分支的显式拒绝不一致）。
    if (m_waveFormat == WAVE_FORMAT_PCM) {
        if (m_audioSpec.bitsPerSample != 8 && m_audioSpec.bitsPerSample != 16
            && m_audioSpec.bitsPerSample != 24 && m_audioSpec.bitsPerSample != 32) {
            return ERROR_UNSUPPORTED;
        }
    } else if (m_waveFormat == WAVE_FORMAT_IEEE_FLOAT) {
        // IEEE float 仅支持 32-bit；64-bit double 明确不支持并拒绝（#585 裁决）。
        if (m_audioSpec.bitsPerSample != 32) {
            return ERROR_UNSUPPORTED;
        }
    } else if (m_waveFormat == WAVE_FORMAT_MSGSM) {
        if (m_audioSpec.bitsPerSample != 0) {
            return ERROR_UNSUPPORTED;
        }
    } else if (m_waveFormat == WAVE_FORMAT_MULAW || m_waveFormat == WAVE_FORMAT_ALAW) {
        if (m_audioSpec.bitsPerSample != 8) {
            return ERROR_UNSUPPORTED;
        }
    } else {
        return ERROR_UNSUPPORTED;
    }

    m_validFormat = true;
    return OK;
}

status_t WAVExtractor::parseDataChunk(off64_t offset, uint32_t chunkSize)
{
    m_dataOffset = offset;

    // 规格 T2 / 条目 6：按 min(声明长度, 文件剩余) 读，按 clamp 后的长度算可播样本。
    // 不 clamp 的两条后果都在这一行里：短读 → NO_INIT（整个文件一个字都不播），
    // 以及 44 字节头就能要 4GB 的分配点（#24）。
    off64_t fileSize = 0;
    if (m_dataSource->getSize(&fileSize) != OK || fileSize < 0) {
        fileSize = 0;
    }
    uint64_t available
        = (static_cast<uint64_t>(fileSize) > static_cast<uint64_t>(m_dataOffset))
        ? static_cast<uint64_t>(fileSize) - static_cast<uint64_t>(m_dataOffset)
        : 0;
    uint64_t declaredSize = static_cast<uint64_t>(chunkSize);
    m_dataTruncated       = declaredSize > available;
    m_dataSize            = static_cast<size_t>(std::min(declaredSize, available));
    LOG_INFO(LOG_TAG, "dataOffset=%lu, dataSize=%lu (declared %lu%s)",
             (long unsigned)m_dataOffset, (long unsigned)m_dataSize,
             (long unsigned)declaredSize, m_dataTruncated ? ", truncated" : "");

    if (m_waveFormat == WAVE_FORMAT_MSGSM) {
        // 65 bytes decode to 320 8kHz samples
        m_audioSpec.durationMs = 1000000LL * (chunkSize / 65 * 320) / 8000;
    } else {
        if (!m_audioSpec.bytesPerSample || !m_audioSpec.numChannel)
            return ERROR_MALFORMED;

        // durationMs 仍报头里声明的值：文件确实声称那么长，「实测短于标称」
        // 才是可判定的信号（T2）。samples 反映真正解得出的部分。
        size_t declaredSamples
            = chunkSize / (m_audioSpec.numChannel * m_audioSpec.bytesPerSample);
        m_audioSpec.samples = m_dataSize
            / (m_audioSpec.numChannel * m_audioSpec.bytesPerSample);
        if (!m_audioSpec.sampleRate)
            return ERROR_MALFORMED;

        m_audioSpec.durationMs = 1000LL * declaredSamples / m_audioSpec.sampleRate;
        LOG_INFO(LOG_TAG, "durationMs = %lu", (long unsigned)m_audioSpec.durationMs);
    }

    if (m_dataSize == 0) {
        // 一帧都没有：连「解出多少播多少」都无从谈起，按拒绝兜底（规格 3.2 P1₀/P2）
        LOG_ERROR(LOG_TAG, "no playable data bytes");
        return NO_INIT;
    }

    m_audioCodecID = AUDIO_CODEC_ID_NONE;
    // payload 不再在 init 期整首装载（ADR 0003：只留 O(1) 摘要），
    // 负载由 packetAt() 在播放期按 offset 现场切片读出。
    normalizeAudioSpec(m_audioSpec);
    return OK;
}

status_t WAVExtractor::init()
{
    uint8_t header[12];
    if (m_dataSource->readAt(0, header, sizeof(header)) < (ssize_t)sizeof(header)) {
        return NO_INIT;
    }

    if (memcmp(header, "RIFF", 4) || memcmp(&header[8], "WAVE", 4)) {
        return NO_INIT;
    }

    size_t totalSize = U32_LE_AT(&header[4]);

    off64_t offset       = 12;
    size_t remainingSize = totalSize;
    lyrics_tag::Collector lyricsCollector;
    while (remainingSize >= 8) {
        uint8_t chunkHeader[8];
        if (m_dataSource->readAt(offset, chunkHeader, 8) < 8) {
            return NO_INIT;
        }

        remainingSize -= 8;
        offset        += 8;

        uint32_t chunkSize = U32_LE_AT(&chunkHeader[4]);
        LOG_INFO(LOG_TAG, "chunkSize=%lu", (long unsigned)chunkSize);

        if (chunkSize > remainingSize) {
            return NO_INIT;
        }

        if (!memcmp(chunkHeader, "fmt ", 4)) {
            const status_t fmtStatus = parseFmtChunk(offset, chunkSize);
            if (fmtStatus != OK) {
                return fmtStatus;
            }
        } else if (!memcmp(chunkHeader, "data", 4)) {
            if (m_validFormat) {
                const status_t dataStatus = parseDataChunk(offset, chunkSize);
                // #660 P2：`data` 之后继续只读扫描定位 tag（允许 id3 chunk 出现在 data 之后）。
                // data 的状态与边界已定，尾部扫描只影响歌词，不影响 initCheck。
                off64_t tailOffset       = offset + static_cast<off64_t>(chunkSize);
                size_t tailRemaining     = remainingSize - chunkSize;
                if ((chunkSize & 1u) != 0) {
                    tailOffset += 1;
                    if (tailRemaining > 0) {
                        tailRemaining -= 1;
                    }
                }
                scanWavLyricsAfterData(m_dataSource, tailOffset, tailRemaining, lyricsCollector);
                m_lyrics = lyricsCollector.text();
                if (m_lyrics.empty() && lyricsCollector.rejected()) {
                    LOGW("lyrics rejected path=%s reason=%s bytes=%zu",
                         lyrics_tag::sourcePath(m_dataSource).c_str(),
                         lyrics_tag::reasonName(lyricsCollector.rejectReason()),
                         lyricsCollector.rejectBytes());
                }
                return dataStatus;
            }
        } else if (isId3ChunkId(chunkHeader)) {
            // data 之前的 `id3 `/`ID3 `：读法不变（未知 chunk 原本也只是按 chunkSize 跳过）。
            lyrics_tag::collectUsltFromId3Chunk(m_dataSource, offset, chunkSize, lyricsCollector);
        }
        offset += chunkSize;
    }

    return NO_INIT;
}
