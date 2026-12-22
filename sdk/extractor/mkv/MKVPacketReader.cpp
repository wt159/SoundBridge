#include "MKVPacketReader.h"
#include "LyricsTag.hpp"
#include <cstring>

extern "C" {
#include "libavcodec/avcodec.h"
#include "libavformat/avformat.h"
#include "libavutil/avutil.h"
}

namespace {
// 精确键匹配（av_dict_get 默认 ASCII 大小写不敏感、要求整键相等）：`LYRICS-<lang>` /
// `lyrics-<lang>` 这类语言后缀键与其它自定义键天然不命中（#660 P2）。
void considerExactKey(AVDictionary *metadata, const char *key,
                      lyrics_tag::Collector &collector)
{
    if (metadata == nullptr || collector.hasText()) {
        return;
    }
    AVDictionaryEntry *entry = av_dict_get(metadata, key, nullptr, 0);
    if (entry != nullptr && entry->value != nullptr) {
        lyrics_tag::considerUtf8Value(collector, entry->value, std::strlen(entry->value));
    }
}
} // namespace

void MKVPacketReader::collectLyrics(lyrics_tag::Collector &collector) const
{
    if (m_fmt == nullptr || m_fmt->iformat == nullptr || m_fmt->iformat->name == nullptr) {
        return;
    }
    AVStream *audioStream = (m_audioIndex >= 0
                             && m_audioIndex < static_cast<int>(m_fmt->nb_streams))
        ? m_fmt->streams[m_audioIndex]
        : nullptr;
    const char *demuxer = m_fmt->iformat->name;

    // 容器门控（实测 vendored FFmpeg 4.4.4 的落键形状）：
    //  - Matroska（demuxer 名 "matroska,webm"）：Tags SimpleTag 按 Targets 落 format 或流
    //    metadata，键保留原大小写 ⇒ 两处都查；
    //  - Ogg-Opus（demuxer "ogg" 且音频流 codec_id == OPUS）：OpusTags 落音频流 metadata；
    //  - 其余（`.w64` / `.au` / `.nsp` / `.amr` 等）不读歌词，恒空串。
    const bool isMatroska = std::strstr(demuxer, "matroska") != nullptr
        || std::strstr(demuxer, "webm") != nullptr;
    const bool isOggOpus = std::strstr(demuxer, "ogg") != nullptr && audioStream != nullptr
        && audioStream->codecpar != nullptr
        && audioStream->codecpar->codec_id == AV_CODEC_ID_OPUS;
    if (!isMatroska && !isOggOpus) {
        return;
    }

    AVDictionary *formatMeta = isMatroska ? m_fmt->metadata : nullptr;
    AVDictionary *streamMeta = audioStream != nullptr ? audioStream->metadata : nullptr;

    // 键优先级：LYRICS（format → 音频流）先于 UNSYNCEDLYRICS（format → 音频流）；
    // 空白 / 被拒的候选不阻断后续候选（与 P1 的 Collector 口径一致）。
    const char *const kKeys[2] = { "LYRICS", "UNSYNCEDLYRICS" };
    for (int k = 0; k < 2 && !collector.hasText(); ++k) {
        considerExactKey(formatMeta, kKeys[k], collector);
        considerExactKey(streamMeta, kKeys[k], collector);
    }
}
