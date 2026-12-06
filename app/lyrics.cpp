#include "lyrics.h"

#include <QDir>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace {

/* 时间标签内容（方括号以内）→ 毫秒；不匹配返回 -1。
   `5` / `50` / `500` 都按秒的小数部分解释：右补零到 3 位，三者同为 500 ms。 */
qint64 parseTimeTag(const QString &tag)
{
    static const QRegularExpression re(
        QStringLiteral("^(\\d{1,3}):([0-5]?\\d)(?:[.:](\\d{1,3}))?$"));
    const QRegularExpressionMatch match = re.match(tag);
    if (!match.hasMatch()) {
        return -1;
    }
    const qint64 minutes = match.captured(1).toLongLong();
    const qint64 seconds = match.captured(2).toLongLong();
    qint64 fraction      = 0;
    QString digits       = match.captured(3);
    if (!digits.isEmpty()) {
        while (digits.size() < 3) {
            digits.append(QLatin1Char('0'));
        }
        digits.truncate(3);
        fraction = digits.toLongLong();
    }
    return minutes * 60000 + seconds * 1000 + fraction;
}

struct Entry {
    QStringList tags; /* 空 ⇒ 裸文本行 */
    QString text;
};

}  // namespace

int Lyrics::lineIndexAt(qulonglong positionMs) const
{
    if (!timed) {
        return -1;
    }
    int current = -1;
    for (int i = 0; i < lines.size(); ++i) {
        const qint64 timeMs = lines.at(i).timeMs;
        if (timeMs < 0) {
            continue;
        }
        if (static_cast<qulonglong>(timeMs) > positionMs) {
            break;
        }
        current = i;
    }
    return current;
}

Lyrics parseLrc(const QString &content)
{
    Lyrics lyrics;

    QString normalized = content;
    normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    const QStringList rawLines = normalized.split(QLatin1Char('\n'));

    qint64 offsetMs = 0;
    QVector<Entry> entries;
    entries.reserve(rawLines.size());

    for (const QString &rawLine : rawLines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty()) {
            continue;
        }

        /* 行首连续的方括号组：全是时间标签才是歌词行，出现任何不可解析的组
           （[ti:] / [ar:] / 未知键）就整行丢弃——构造成本低的猜测只会把元数据
           混进歌词。 */
        QStringList tags;
        int pos         = 0;
        bool sawGroup   = false;
        bool allParsed  = true;
        while (pos < line.size() && line.at(pos) == QLatin1Char('[')) {
            const int close = line.indexOf(QLatin1Char(']'), pos + 1);
            if (close < 0) {
                allParsed = false;
                break;
            }
            const QString group = line.mid(pos + 1, close - pos - 1).trimmed();
            sawGroup            = true;
            if (group.startsWith(QStringLiteral("offset:"), Qt::CaseInsensitive)) {
                bool ok      = false;
                const qint64 value = group.mid(7).trimmed().toLongLong(&ok);
                if (ok) {
                    offsetMs = value;
                }
            } else if (parseTimeTag(group) >= 0) {
                tags.push_back(group);
            } else {
                allParsed = false;
            }
            pos = close + 1;
        }
        if (sawGroup && !allParsed) {
            continue;
        }

        const QString text = line.mid(pos).trimmed();
        if (text.isEmpty()) {
            continue;
        }
        Entry entry;
        entry.tags = tags;
        entry.text = text;
        entries.push_back(entry);
    }

    bool anyTimed = false;
    for (const Entry &entry : entries) {
        if (!entry.tags.isEmpty()) {
            anyTimed = true;
            break;
        }
    }

    if (!anyTimed) {
        /* 纯文本档：保留裸文本行；带标签的文件（anyTimed）里裸文本行无锚点，
           与时间轴无法对齐，一律丢弃。 */
        QVector<LyricLine> out;
        out.reserve(entries.size());
        for (const Entry &entry : entries) {
            if (entry.tags.isEmpty()) {
                out.push_back(LyricLine{-1, entry.text});
            }
        }
        lyrics.lines = out;
        lyrics.timed = false;
        return lyrics;
    }

    QVector<LyricLine> out;
    for (const Entry &entry : entries) {
        for (const QString &tag : entry.tags) {
            qint64 timeMs = parseTimeTag(tag) - offsetMs;
            if (timeMs < 0) {
                timeMs = 0;
            }
            out.push_back(LyricLine{timeMs, entry.text});
        }
    }
    /* 稳定排序：同一时间点的多行保持文件内顺序。 */
    std::stable_sort(out.begin(), out.end(),
                     [](const LyricLine &left, const LyricLine &right) {
                         return left.timeMs < right.timeMs;
                     });
    lyrics.lines = out;
    lyrics.timed = true;
    return lyrics;
}

QString locateLrcFile(const QString &trackId)
{
    if (trackId.isEmpty()) {
        return QString();
    }
    if (trackId.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
        || trackId.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive)) {
        return QString();
    }
    const int slash = trackId.lastIndexOf(QLatin1Char('/'));
    if (slash <= 0) {
        return QString();
    }

    const QString dirPath  = trackId.left(slash);
    const QString fileName = trackId.mid(slash + 1);
    const int dot          = fileName.lastIndexOf(QLatin1Char('.'));
    const QString base     = (dot > 0) ? fileName.left(dot) : fileName;
    if (base.isEmpty()) {
        return QString();
    }

    QDir dir(dirPath);
    if (!dir.exists()) {
        return QString();
    }

    /* 大小写已折叠，故比较一律 CaseInsensitive；精确 `<基名>.lrc` 优先于
       `<基名>.<lang>.lrc`，同为变体时取目录枚举顺序的第一条（确定性由
       entryList 的排序保证）。 */
    QString variant;
    const QStringList entries = dir.entryList(QDir::Files | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
        if (!entry.endsWith(QStringLiteral(".lrc"), Qt::CaseInsensitive)) {
            continue;
        }
        const QString stem = entry.left(entry.size() - 4);
        if (QString::compare(stem, base, Qt::CaseInsensitive) == 0) {
            return dir.absoluteFilePath(entry);
        }
        if (variant.isEmpty() && stem.size() > base.size() + 1
            && stem.startsWith(base, Qt::CaseInsensitive)
            && stem.at(base.size()) == QLatin1Char('.')) {
            variant = dir.absoluteFilePath(entry);
        }
    }
    return variant;
}
