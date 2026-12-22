#include "ExtractorHelper.hpp"
#include "LogWrapper.h"

#define LOG_TAG "ExtractorHelper"

void ExtractorHelper::finishLyrics(DataSourceBase *source)
{
    m_lyrics = m_lyricsCollector.text();
    if (m_lyrics.empty() && m_lyricsCollector.rejected()) {
        LOGW("lyrics rejected path=%s reason=%s bytes=%zu",
             lyrics_tag::sourcePath(source).c_str(),
             lyrics_tag::reasonName(m_lyricsCollector.rejectReason()),
             m_lyricsCollector.rejectBytes());
    }
}
