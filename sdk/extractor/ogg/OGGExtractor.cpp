#include "OGGExtractor.h"
#include "ByteUtils.h"
#include "LyricsTag.hpp"
#include "LogWrapper.h"
#include "type_name.hpp"
#include <algorithm>
#include <cstring>
#include <vector>

#define LOG_TAG "OGGExtractor"

using namespace sdk_utils;
using namespace OGG;

namespace {

constexpr uint16_t kMaxCodecParameterNum = 15;

// 一页的 O(1) 视图：头 + 段表 + 负载位置。init 只读扫描不留页表，
// 所以这里按 offset 逐页读，读完就丢（ADR 0003「读过 ≠ 常驻」）。
struct PageView {
    uint8_t headerType      = 0;
    uint64_t granule        = 0;
    uint32_t serial         = 0;
    uint8_t numSegments     = 0;
    uint8_t segmentTable[PAGE_SEGMENT_NUM_MAX] = { 0 };
    off64_t payloadOffset   = 0;
    off64_t nextOffset      = 0;
};

// 读一页的头与段表，并算出负载范围。返回 false 表示：读不到完整页（截断 / 链断）。
// 不校验 CRC（与改造前一致）：页链完整性只影响「还能读多少」，不在这里判可解性。
bool readPage(DataSourceBase *source, off64_t fileSize, off64_t offset, PageView &page)
{
    const off64_t kHeaderBytes = 27;
    if (source == nullptr || offset < 0 || offset + kHeaderBytes > fileSize) {
        return false;
    }
    uint8_t header[kHeaderBytes];
    if (source->readAt(offset, header, sizeof(header))
        != static_cast<ssize_t>(sizeof(header))) {
        return false;
    }
    if (memcmp(header, PAGE_IDENTIFICATION, 4) != 0) {
        return false;
    }
    page.headerType  = header[5];
    page.granule     = U64LE_AT(header + 6);
    page.serial      = U32LE_AT(header + 14);
    page.numSegments = header[26];
    if (source->readAt(offset + kHeaderBytes, page.segmentTable, page.numSegments)
        != static_cast<ssize_t>(page.numSegments)) {
        return false;
    }
    size_t payloadBytes = 0;
    for (uint8_t i = 0; i < page.numSegments; ++i) {
        payloadBytes += page.segmentTable[i];
    }
    page.payloadOffset = offset + kHeaderBytes + page.numSegments;
    page.nextOffset    = page.payloadOffset + static_cast<off64_t>(payloadBytes);
    if (page.nextOffset > fileSize) {
        return false;
    }
    return true;
}

// codec 识别与改造前逐项一致；多出的只是长度检查（旧代码对短包 memcmp 越界读）。
AudioCodecID detectCodec(const uint8_t *data, size_t size, AudioSpec &spec)
{
    if (data == nullptr) {
        return AUDIO_CODEC_ID_NONE;
    }
    if (size >= 5 && memcmp(data, "\177fLaC", 5) == 0) {
        return AUDIO_CODEC_ID_FLAC;
    }
    if (size >= 8 && memcmp(data, "OpusHead", 8) == 0) {
        return AUDIO_CODEC_ID_OPUS;
    }
    if (size >= 7 && memcmp(data, "\x01vorbis", 7) == 0) {
        if (size >= 16) {
            spec.numChannel = static_cast<uint8_t>(data[11]);
            spec.sampleRate = U32LE_AT(data + 12);
        }
        return AUDIO_CODEC_ID_VORBIS;
    }
    if (size >= 8 && memcmp(data, "Speex   ", 8) == 0) {
        return AUDIO_CODEC_ID_SPEEX;
    }
    if (size >= 8 && memcmp(data, "CELT    ", 8) == 0) {
        return AUDIO_CODEC_ID_CELT;
    }
    if (size >= 8 && memcmp(data, "PCM     ", 8) == 0) {
        return AUDIO_CODEC_ID_NONE;
    }
    return AUDIO_CODEC_ID_NONE;
}

// ---------------------------------------------------------------------------
// 内嵌文本歌词（#660 P2）：按 Ogg lacing 跨页重组音频流（serial == audioSerial）的第 2 个
// packet（Vorbis comment），不整包读入：只记每页贡献的连续字节区间，解析经共享的
// VorbisCommentView 走 `LyricsTag` 同一份 KEY=value 状态机。
// ---------------------------------------------------------------------------

struct PacketSpan {
    off64_t offset  = 0;
    uint64_t length = 0;
};

class PacketCommentView : public lyrics_tag::VorbisCommentView {
public:
    PacketCommentView(DataSourceBase *source, const std::vector<PacketSpan> &spans,
                      uint64_t prefixBytes)
        : m_source(source)
        , m_spans(spans)
        , m_prefix(prefixBytes)
    {
        uint64_t total = 0;
        m_ends.reserve(spans.size());
        for (size_t i = 0; i < spans.size(); ++i) {
            total += spans[i].length;
            m_ends.push_back(total);
        }
        m_viewSize = total > prefixBytes ? total - prefixBytes : 0;
    }

    uint64_t size() const override { return m_viewSize; }

    bool read(uint64_t rel, char *out, size_t len) const override
    {
        if (len == 0) {
            return true;
        }
        if (rel > m_viewSize || len > m_viewSize - rel) {
            return false;
        }
        uint64_t pos       = rel + m_prefix;
        uint64_t remaining = len;
        size_t index       = static_cast<size_t>(
            std::upper_bound(m_ends.begin(), m_ends.end(), pos) - m_ends.begin());
        while (remaining > 0) {
            if (index >= m_spans.size()) {
                return false;
            }
            const PacketSpan &span   = m_spans[index];
            const uint64_t spanStart = m_ends[index] - span.length;
            if (pos < spanStart) {
                return false;
            }
            const uint64_t inSpan = pos - spanStart;
            const uint64_t take   = std::min<uint64_t>(remaining, span.length - inSpan);
            if (m_source->readAt(span.offset + static_cast<off64_t>(inSpan), out,
                                 static_cast<size_t>(take))
                != static_cast<ssize_t>(take)) {
                return false;
            }
            out       += take;
            pos       += take;
            remaining -= take;
            ++index;
        }
        return true;
    }

private:
    DataSourceBase *m_source;
    const std::vector<PacketSpan> &m_spans;
    std::vector<uint64_t> m_ends;
    uint64_t m_prefix;
    uint64_t m_viewSize = 0;
};

enum class PacketScanResult {
    Found,
    Absent,
    Malformed,
};

// 从音频逻辑流（serial == audioSerial）的第一个 packet 起数，重组第 2 个 packet：
//  - 段表按 255 字节续接判定包边界；跨页由 headerType & 0x01（continued）接续；
//  - 只收集该 packet 的字节区间（每页至多一段），区间数上限 16K ⇒ 有界内存；
//  - 页面从文件头按偏移链读（readPage 只看 27B 头 + 段表，读完就丢）。
PacketScanResult collectSecondPacket(DataSourceBase *source, off64_t fileSize,
                                     uint32_t audioSerial, std::vector<PacketSpan> &spans,
                                     uint64_t &packetBytes)
{
    spans.clear();
    packetBytes = 0;
    const size_t kMaxSpans = 16384;

    off64_t offset    = 0;
    bool inPacket     = false;
    int currentIndex  = -1;
    int nextIndex     = 0;
    while (offset < fileSize) {
        PageView page;
        if (!readPage(source, fileSize, offset, page)) {
            // 页链截断：没凑齐第 2 个 packet 就按没有处理（ADR 0002 降级），
            // 但包组装到一半被打断是结构畸形。
            return (inPacket && currentIndex == 1) ? PacketScanResult::Malformed
                                                   : PacketScanResult::Absent;
        }
        offset = page.nextOffset;
        if (page.serial != audioSerial) {
            continue;
        }
        const bool continued = (page.headerType & 0x01) != 0;
        uint64_t payloadPos  = static_cast<uint64_t>(page.payloadOffset);
        int start            = 0;
        if (continued && !inPacket) {
            // 本页首段是某个未在追踪的包的续段：整段跳过到它的终止段（< 255）。
            bool ended = false;
            for (uint8_t i = 0; i < page.numSegments; ++i) {
                const uint8_t len = page.segmentTable[i];
                payloadPos += len;
                if (len < 255) {
                    start = static_cast<int>(i) + 1;
                    ended = true;
                    break;
                }
            }
            if (!ended) {
                continue;
            }
        } else if (!continued && inPacket) {
            // 上一页的包未写终止段即被新页打断（缺 continuation 标记）。
            if (currentIndex == 1) {
                return PacketScanResult::Malformed;
            }
            inPacket     = false;
            currentIndex = -1;
        }
        for (int i = start; i < static_cast<int>(page.numSegments); ++i) {
            const uint8_t len = page.segmentTable[i];
            if (!inPacket) {
                currentIndex = nextIndex++;
                inPacket     = true;
            }
            if (currentIndex == 1) {
                if (len > 0) {
                    if (!spans.empty()
                        && spans.back().offset + static_cast<off64_t>(spans.back().length)
                            == static_cast<off64_t>(payloadPos)) {
                        spans.back().length += len;
                    } else {
                        if (spans.size() >= kMaxSpans) {
                            return PacketScanResult::Malformed;
                        }
                        PacketSpan span;
                        span.offset = static_cast<off64_t>(payloadPos);
                        span.length = len;
                        spans.push_back(span);
                    }
                    packetBytes += len;
                }
            }
            payloadPos += len;
            if (len < 255) {
                if (currentIndex == 1) {
                    return PacketScanResult::Found;
                }
                inPacket     = false;
                currentIndex = -1;
            }
        }
    }
    return (inPacket && currentIndex == 1) ? PacketScanResult::Malformed
                                           : PacketScanResult::Absent;
}

} // namespace

bool OGGExtractor::sniff(DataSourceBase *source)
{
    uint8_t buf[4] = { 0 };
    if (!readHeader(source, buf, sizeof(buf))) {
        return false;
    }
    return memcmp(buf, "OggS", 4) == 0;
}

OGGExtractor::OGGExtractor(DataSourceBase *source)
    : m_dataSource(source)
    , m_audioCodecID(AUDIO_CODEC_ID_NONE)
    , m_initCheck(NO_INIT)
    , m_validFormat(false)
    , m_spec()
    , m_dataSize(0)
{
    m_initCheck = init();
}

OGGExtractor::~OGGExtractor() { }

status_t OGGExtractor::init()
{
    off64_t fileSize = 0;
    if (m_dataSource == nullptr || m_dataSource->getSize(&fileSize) != OK || fileSize <= 0) {
        return NO_INIT;
    }
    m_dataSize = fileSize;

    // init 只读扫描（ADR 0003）：逐页走过与改造前相同的页链，只为拿
    //   1) 首个音频包的 codec 签名与 spec（前 15 个段之内）；
    //   2) 音频流末页的 granulePosition（= 累计 PCM 采样数，换算成标称时长）。
    // 页表与每页负载都不留：Vorbis / FLAC 的解码由 libvorbisfile / libFLAC
    // 在播放期经 DataSource 回调直接读，native random access 不受影响。
    bool firstPageSeen   = false;
    bool audioFound      = false;
    uint32_t audioSerial = 0;
    uint64_t lastGranule = 0;
    int segmentsExamined = 0;
    off64_t offset       = 0;

    while (offset < fileSize) {
        PageView page;
        if (!readPage(m_dataSource, fileSize, offset, page)) {
            if (!firstPageSeen) {
                // 首页都不是完整页：不是 ogg，或者头部结构自身不自洽（头坏）。
                return NO_INIT;
            }
            // 后续页断了 = 截断。按 ADR 0002 降级：能读多少算多少，不新增拒绝出口。
            LOGW("ogg page chain stops at %lld (file size %lld)", (long long)offset,
                 (long long)fileSize);
            break;
        }
        firstPageSeen = true;
        m_validFormat = true;

        if (!audioFound) {
            off64_t segmentOffset = page.payloadOffset;
            for (uint8_t i = 0; i < page.numSegments; ++i) {
                const size_t length = page.segmentTable[i];
                if (length > 0) {
                    uint8_t signature[16] = { 0 };
                    const size_t probe    = length < sizeof(signature) ? length : sizeof(signature);
                    if (m_dataSource->readAt(segmentOffset, signature, probe)
                        == static_cast<ssize_t>(probe)) {
                        const AudioCodecID codec = detectCodec(signature, probe, m_spec);
                        if (codec != AUDIO_CODEC_ID_NONE
                            || (length >= 8 && memcmp(signature, "PCM     ", 8) == 0)) {
                            m_audioCodecID = codec;
                            audioSerial    = page.serial;
                            audioFound     = true;
                            break;
                        }
                    }
                }
                segmentOffset += static_cast<off64_t>(length);
                if (++segmentsExamined > kMaxCodecParameterNum) {
                    break;
                }
            }
        }

        if (audioFound && page.serial == audioSerial && page.granule > 0) {
            lastGranule = page.granule;
        }
        offset = page.nextOffset;
    }

    if (!m_validFormat || !audioFound) {
        if (!audioFound) {
            LOGE("can not find audio pkt");
        }
        return NO_INIT;
    }

    // 时长归属（#15）：末页 granulePosition 是音频流累计的 PCM 采样数
    //（Vorbis / FLAC / Speex 语义一致）。不取的话 durationMs 恒为 0。
    if (lastGranule > 0 && m_spec.sampleRate > 0) {
        m_spec.durationMs = lastGranule * 1000ULL / static_cast<uint64_t>(m_spec.sampleRate);
        LOGD("durationMs from last granule: %llu samples -> %llu ms",
             (unsigned long long)lastGranule, (unsigned long long)m_spec.durationMs);
    }

    // 内嵌文本歌词（#660 P2）：只有 Vorbis 走本提取器；`\x03vorbis` 后 7 字节起是
    // VorbisComment，复用 FLAC 的同一份 KEY=value 解析（先 LYRICS 后 UNSYNCEDLYRICS）。
    // 无 comment packet / 无歌词键 / 仅空白静默；comment 结构畸形才在最终为空时记一条日志。
    if (m_audioCodecID == AUDIO_CODEC_ID_VORBIS) {
        lyrics_tag::Collector lyricsCollector;
        std::vector<PacketSpan> spans;
        uint64_t packetBytes = 0;
        const PacketScanResult scan
            = collectSecondPacket(m_dataSource, fileSize, audioSerial, spans, packetBytes);
        lyrics_tag::Normalized malformed;
        malformed.reason = lyrics_tag::Reason::Malformed;
        if (scan == PacketScanResult::Malformed) {
            lyricsCollector.considerNormalized(malformed, 0);
        } else if (scan == PacketScanResult::Found) {
            const PacketCommentView fullView(m_dataSource, spans, 0);
            char prefix[7];
            if (packetBytes < sizeof(prefix) || fullView.size() < sizeof(prefix)
                || !fullView.read(0, prefix, sizeof(prefix))
                || memcmp(prefix, "\x03vorbis", sizeof(prefix)) != 0) {
                lyricsCollector.considerNormalized(malformed, 0);
            } else {
                const PacketCommentView commentView(m_dataSource, spans, sizeof(prefix));
                lyrics_tag::parseVorbisComment(commentView, lyricsCollector);
            }
        }
        m_lyrics = lyricsCollector.text();
        if (m_lyrics.empty() && lyricsCollector.rejected()) {
            LOGW("lyrics rejected path=%s reason=%s bytes=%zu",
                 lyrics_tag::sourcePath(m_dataSource).c_str(),
                 lyrics_tag::reasonName(lyricsCollector.rejectReason()),
                 lyricsCollector.rejectBytes());
        }
    }

    normalizeAudioSpec(m_spec);
    return OK;
}
