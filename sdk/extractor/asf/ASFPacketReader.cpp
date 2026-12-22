#include "ASFPacketReader.h"
#include "LyricsTag.hpp"
#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

extern "C" {
#include "libavformat/avformat.h"
#include "libavutil/avutil.h"
}

namespace {
// 键族 `lyrics` 或 `lyrics-` 前缀（ASCII 大小写不敏感；ASF 的 `ID3` 属性经 FFmpeg 读成
// `lyrics-<lang>` / `lyrics-<desc>-<lang>`）。不按语言挑选（#656 §4）。
bool isLyricsFamilyKey(const char *key)
{
    if (key == nullptr) {
        return false;
    }
    static const char kBase[] = "lyrics";
    for (size_t i = 0; kBase[i] != '\0'; ++i) {
        char c = key[i];
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
        if (c != kBase[i]) {
            return false;
        }
    }
    return key[6] == '\0' || key[6] == '-';
}

std::string asciiLowerKey(const char *key)
{
    std::string out(key == nullptr ? "" : key);
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] >= 'A' && out[i] <= 'Z') {
            out[i] = static_cast<char>(out[i] - 'A' + 'a');
        }
    }
    return out;
}

struct LyricsFamilyEntry {
    std::string sortKey; // ASCII 小写化 key：字典序的定义（与键大小写不敏感匹配一致）
    const char *value;
};

bool bySortKey(const LyricsFamilyEntry &a, const LyricsFamilyEntry &b)
{
    if (a.sortKey != b.sortKey) {
        return a.sortKey < b.sortKey;
    }
    return std::strcmp(a.value, b.value) < 0;
}
} // namespace

void ASFPacketReader::collectLyrics(lyrics_tag::Collector &collector) const
{
    if (m_fmt == nullptr || m_fmt->metadata == nullptr) {
        return;
    }
    // 1) `WM/Lyrics`（约定键，大小写不敏感），由 ffmpeg 把 UTF-16LE 转成 UTF-8。
    const AVDictionaryEntry *wm = av_dict_get(m_fmt->metadata, "WM/Lyrics", nullptr, 0);
    if (wm != nullptr && wm->value != nullptr) {
        lyrics_tag::considerUtf8Value(collector, wm->value, std::strlen(wm->value));
    }
    if (collector.hasText()) {
        return;
    }
    // 2) 缺失/空白/被拒时：先收集全部键族条目，按 ASCII 小写键的字典序升序排列，
    //    再依序归一，首条归一化后非空白者胜出（空白 / 被拒继续下一条）。
    std::vector<LyricsFamilyEntry> entries;
    const AVDictionaryEntry *entry = nullptr;
    while ((entry = av_dict_get(m_fmt->metadata, "", entry, AV_DICT_IGNORE_SUFFIX)) != nullptr) {
        if (!isLyricsFamilyKey(entry->key) || entry->value == nullptr) {
            continue;
        }
        LyricsFamilyEntry item;
        item.sortKey = asciiLowerKey(entry->key);
        item.value   = entry->value;
        entries.push_back(item);
    }
    std::sort(entries.begin(), entries.end(), bySortKey);
    for (size_t i = 0; i < entries.size(); ++i) {
        lyrics_tag::considerUtf8Value(collector, entries[i].value, std::strlen(entries[i].value));
        if (collector.hasText()) {
            return;
        }
    }
}
