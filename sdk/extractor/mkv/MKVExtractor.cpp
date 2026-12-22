#include "MKVExtractor.h"
#include "AvformatInitProbe.h"
#include "ErrorUtils.h"
#include "FormatMagic.h"

#define LOG_TAG "MKVExtractor"

using namespace sdk_utils;

bool MKVExtractor::sniff(DataSourceBase *source)
{
    return format_magic::matchesMagic(source, ".mkv");
}

MKVExtractor::MKVExtractor(DataSourceBase *source)
    : m_dataSource(source)
    , m_audioCodecID(AUDIO_CODEC_ID_NONE)
    , m_codecExtraData(nullptr)
    , m_initCheck(NO_INIT)
    , m_audioSpec()
    , m_bitRate(0)
    , m_blockAlign(0)
    , m_fileSize(0)
    , m_audioPacketCount(0)
    , m_reader()
    , m_nextPacketIndex(0)
    , m_sequenceOffset(0)
{
    m_initCheck = initWithFFmpegDemux();
}

MKVExtractor::~MKVExtractor() { }

MKVPacketReader *MKVExtractor::reader()
{
    // 解复用面在播放期（解码线程第一次拉包时）创建：init 期的 demux 在扫描结束后已经关掉了。
    if (m_reader == nullptr && m_dataSource != nullptr && m_fileSize > 0) {
        m_reader.reset(new MKVPacketReader(m_dataSource, m_fileSize));
        m_nextPacketIndex = 0;
        m_sequenceOffset  = 0;
    }
    return m_reader.get();
}

AudioBuffer::AudioBufferPtr MKVExtractor::packetAt(size_t index)
{
    MKVPacketReader *packetReader = reader();
    if (packetReader == nullptr) {
        return nullptr;
    }
    // 只支持顺序拉取。index == 0 是「本段包序列的第一包」：回到本段起点重来
    // （新任务从流头开始，顺序重放 seek 之后同样回到流头）。其余跳跃不接受。
    if (index == 0) {
        if (!packetReader->seekTo(m_sequenceOffset)) {
            return nullptr;
        }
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

bool MKVExtractor::seekPacketByte(int64_t offset)
{
    MKVPacketReader *packetReader = reader();
    if (packetReader == nullptr) {
        return false;
    }
    if (!packetReader->seekTo(offset)) {
        return false;
    }
    m_sequenceOffset  = offset;
    m_nextPacketIndex = 0;
    return true;
}

int64_t MKVExtractor::packetBytePosition() const
{
    return m_reader != nullptr ? m_reader->position() : 0;
}

status_t MKVExtractor::initWithFFmpegDemux()
{
    // init 期的 demux 只服务这一次只读扫描（ADR 0003：只留 O(1) 摘要）。
    // 标称时长以包时间轴累加为准，Segment/Duration 只兜底：Matroska 封装器写错的字段真实存在
    // （music-mkv.mkv 把 393216 个采样当毫秒写成 393.216 s，实际只有 24.576 s）。
    AvformatInitResult result;
    const status_t status
        = avformat_init::probe<MKVPacketReader>(m_dataSource, nullptr, &lyricsCollector(), result);
    if (status != OK) {
        return status;
    }
    m_fileSize         = result.fileSize;
    m_audioCodecID     = result.codecId;
    m_audioSpec        = result.spec;
    m_bitRate          = result.bitRate;
    m_blockAlign       = result.blockAlign;
    m_codecExtraData   = result.codecExtraData;
    m_audioPacketCount = result.packetCount;
    finishLyrics(m_dataSource);
    normalizeAudioSpec(m_audioSpec);
    return OK;
}
