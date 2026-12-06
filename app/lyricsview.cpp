#include "lyricsview.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPaintEvent>

const QColor LyricsView::kActiveColor(0x5e, 0xdc, 0xf3);
const QColor LyricsView::kIdleColor(255, 255, 255, 150);

namespace {
/* 行高 = 字体行高 + 12：与主列表（行高 = 行高 + 10）同一量级，
   320 px 高的方框可容 11 行左右（规格 §8.12）。 */
constexpr int kLineGap = 12;
constexpr int kLinePixelSize = 14;
constexpr int kStatusPixelSize = 12;
}  // namespace

LyricsView::LyricsView(QWidget *parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
}

void LyricsView::setEmpty()
{
    m_lyrics      = Lyrics();
    m_mode        = Empty;
    m_currentLine = -1;
    update();
}

void LyricsView::setNoLyrics()
{
    m_lyrics      = Lyrics();
    m_mode        = NoLyrics;
    m_currentLine = -1;
    update();
}

void LyricsView::setLyrics(const Lyrics &lyrics)
{
    m_lyrics      = lyrics;
    m_mode        = lyrics.isEmpty() ? NoLyrics : Lines;
    m_currentLine = -1;
    update();
}

void LyricsView::setPositionMs(qulonglong positionMs)
{
    const int current = m_lyrics.lineIndexAt(positionMs);
    if (current == m_currentLine) {
        return;
    }
    m_currentLine = current;
    update();
}

QStringList LyricsView::lines() const
{
    QStringList out;
    out.reserve(m_lyrics.lines.size());
    for (const LyricLine &line : m_lyrics.lines) {
        out.push_back(line.text);
    }
    return out;
}

QString LyricsView::statusText() const
{
    if (m_mode == NoLyrics) {
        return QStringLiteral("NO LYRICS");
    }
    return QString();
}

QString LyricsView::currentText() const
{
    if (m_currentLine < 0 || m_currentLine >= m_lyrics.lines.size()) {
        return QString();
    }
    return m_lyrics.lines.at(m_currentLine).text;
}

QSize LyricsView::sizeHint() const
{
    return QSize(320, 320);
}

void LyricsView::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::TextAntialiasing, true);

    if (m_mode != Lines) {
        QFont statusFont = font();
        statusFont.setPixelSize(kStatusPixelSize);
        statusFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
        painter.setFont(statusFont);
        painter.setPen(kIdleColor);
        painter.drawText(rect(), Qt::AlignCenter, statusText());
        return;
    }

    QFont lineFont = font();
    lineFont.setPixelSize(kLinePixelSize);
    QFont activeFont = lineFont;
    activeFont.setBold(true);

    const int lineHeight = QFontMetrics(lineFont).height() + kLineGap;
    const int visibleRows = qMax(1, height() / lineHeight);
    const int count       = m_lyrics.lines.size();

    /* 当前行垂直居中；首行之前（前奏）或纯文本档（currentLine == -1）从顶部起排。 */
    int first  = 0;
    int pivot  = -1;
    if (m_currentLine >= 0) {
        first = qMax(0, m_currentLine - visibleRows / 2);
        pivot = m_currentLine - first;
    }
    const int originY = (pivot >= 0) ? height() / 2 - pivot * lineHeight - lineHeight / 2 : 0;
    const int last    = qMin(count, first + visibleRows + 1);

    for (int index = first; index < last; ++index) {
        const int y = originY + (index - first) * lineHeight;
        if (y + lineHeight <= 0 || y >= height()) {
            continue;
        }
        const bool active    = (index == m_currentLine);
        const QFont &useFont = active ? activeFont : lineFont;
        painter.setFont(useFont);
        painter.setPen(active ? kActiveColor : kIdleColor);
        const QString elided = QFontMetrics(useFont).elidedText(
            m_lyrics.lines.at(index).text, Qt::ElideRight, width());
        painter.drawText(QRect(0, y, width(), lineHeight), Qt::AlignCenter, elided);
    }
}
