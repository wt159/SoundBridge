#include "lyricssession.h"

#include <QFile>

namespace {

bool readLrcFile(const QString &path, QString *content)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    *content = QString::fromUtf8(file.readAll());
    return true;
}

/* 剥 BOM：LRC 编辑器常写 UTF-8 BOM，留着会让首个 `[` 前多一个字符，
   第一行时间标签静默失配。 */
void stripUtf8Bom(QString &content)
{
    if (content.startsWith(QChar(0xFEFF))) {
        content.remove(0, 1);
    }
}

} // namespace

LyricsSession::LyricsSession(Reader reader)
    : m_reader(reader ? reader : Reader(readLrcFile))
{
}

LyricsLoad LyricsSession::update(const QString &trackId, const QString &embeddedLyrics)
{
    LyricsLoad load;
    if (trackId == m_trackId && embeddedLyrics == m_embedded) {
        return load;
    }
    m_trackId   = trackId;
    m_embedded  = embeddedLyrics;

    if (trackId.isEmpty()) {
        /* 无当前曲目：沉默口径，不显示占位文案（§8.12 / §2.5）。 */
        load.outcome = LyricsOutcome::Empty;
        return load;
    }

    load.locatedPath = locateLrcFile(trackId);
    QString content;
    if (!load.locatedPath.isEmpty()) {
        if (m_reader(load.locatedPath, &content)) {
            stripUtf8Bom(content);
        } else {
            load.openFailed = true;
            content.clear();
        }
    }

    load.lyrics     = parseLrc(content);
    load.sourcePath = load.locatedPath;
    if (load.lyrics.isEmpty() && !embeddedLyrics.isEmpty()) {
        /* `.lrc` 缺失 / 打开失败 / 零可读行时回退内嵌文本歌词（§8.12 / #659）。
           内嵌命中时来源路径为空，表示来源非文件。 */
        load.lyrics = parseLrc(embeddedLyrics);
        load.sourcePath.clear();
    }
    load.outcome = load.lyrics.isEmpty() ? LyricsOutcome::NoLyrics : LyricsOutcome::Lines;
    return load;
}
