#include "APEPacketReader.h"
#include "LyricsTag.hpp"
#include <cstring>

extern "C" {
#include "libavformat/avformat.h"
#include "libavutil/avutil.h"
}

void APEPacketReader::collectLyrics(lyrics_tag::Collector &collector) const
{
    if (m_fmt == nullptr || m_fmt->metadata == nullptr) {
        return;
    }
    // APEv2 文本项由 ffmpeg 原样落入字典（键惯例 `Lyrics`，大小写不敏感匹配；二进制项不进字典）。
    const AVDictionaryEntry *entry = av_dict_get(m_fmt->metadata, "Lyrics", nullptr, 0);
    if (entry != nullptr && entry->value != nullptr) {
        lyrics_tag::considerUtf8Value(collector, entry->value, std::strlen(entry->value));
    }
}
