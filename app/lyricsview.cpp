#include "lyricsview.h"

#include <QEvent>
#include <QFontMetrics>
#include <QHelpEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QToolTip>

const QColor LyricsView::kActiveColor(0x5e, 0xdc, 0xf3);
const QColor LyricsView::kIdleColor(255, 255, 255, 150);

namespace {
/* 行高 = 字体行高 + 12：与主列表（行高 = 行高 + 10）同一量级，
   320 px 高的方框可容 11 行左右（规格 §8.12）。 */
constexpr int kLineGap         = 12;
constexpr int kLinePixelSize   = 14;
constexpr int kStatusPixelSize = 12;
} // namespace

LyricsView::LyricsView(QWidget *parent)
    : QWidget(parent)
{
    setFocusPolicy(Qt::NoFocus);
    /* 悬停补全需要收到鼠标移动（裁决 #461 Q1）：穿透属性与 `QEvent::ToolTip` 互斥。
       拖放不受影响——目标解析从鼠标下控件沿父链上溯到 acceptDrops 的主窗口。 */
    setMouseTracking(true);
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

QFont LyricsView::lineFont() const
{
    QFont lineFont = font();
    lineFont.setPixelSize(kLinePixelSize);
    return lineFont;
}

QFont LyricsView::activeLineFont() const
{
    QFont activeFont = lineFont();
    activeFont.setBold(true);
    return activeFont;
}

LyricsView::LineLayout LyricsView::lineLayout() const
{
    LineLayout result;
    result.lineHeight = 0;
    result.first      = 0;
    result.count      = 0;
    result.originY    = 0;

    if (m_mode != Lines) {
        return result;
    }
    result.lineHeight = QFontMetrics(lineFont()).height() + kLineGap;
    if (result.lineHeight <= 0) {
        return result;
    }

    const int visibleRows = qMax(1, height() / result.lineHeight);
    const int total       = m_lyrics.lines.size();

    /* 当前行垂直居中；首行之前（前奏）或纯文本档（currentLine == -1）从顶部起排。 */
    int pivot = -1;
    if (m_currentLine >= 0) {
        result.first = qMax(0, m_currentLine - visibleRows / 2);
        pivot        = m_currentLine - result.first;
    }
    result.originY
        = (pivot >= 0) ? height() / 2 - pivot * result.lineHeight - result.lineHeight / 2 : 0;

    const int last = qMin(total, result.first + visibleRows + 1);
    result.count   = qMax(0, last - result.first);
    return result;
}

int LyricsView::lineIndexAt(int y) const
{
    const LineLayout layout = lineLayout();
    if (layout.count <= 0 || layout.lineHeight <= 0) {
        return -1;
    }
    /* 控件外的 y 不属于任何行；行间空白（originY 之前 / 末行之后）同样落空。 */
    if (y < 0 || y >= height()) {
        return -1;
    }
    const int offset = y - layout.originY;
    if (offset < 0) {
        return -1;
    }
    const int row = offset / layout.lineHeight;
    if (row >= layout.count) {
        return -1;
    }
    return layout.first + row;
}

bool LyricsView::isLineElided(int index) const
{
    if (m_mode != Lines || index < 0 || index >= m_lyrics.lines.size()) {
        return false;
    }
    /* 量测字体与绘制同源：当前行加粗，字宽不同 —— 用同一份判定才不会出现
       「看起来截了但不弹」或反之。 */
    const QFont useFont = (index == m_currentLine) ? activeLineFont() : lineFont();
    const QString text  = m_lyrics.lines.at(index).text;
    return QFontMetrics(useFont).elidedText(text, Qt::ElideRight, width()) != text;
}

QString LyricsView::toolTipFor(int index) const
{
    /* 仅截断时提示（裁决 #460 Q2）：未截断行的原文已完整在屏，弹浮层只是噪音。 */
    if (!isLineElided(index)) {
        return QString();
    }
    return m_lyrics.lines.at(index).text;
}

bool LyricsView::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip) {
        QHelpEvent *help  = static_cast<QHelpEvent *>(event);
        const QString tip = toolTipFor(lineIndexAt(help->pos().y()));
        if (tip.isEmpty()) {
            /* 行间空白 / 未截断行 / 非 Lines 档：不接管。Qt 的 ToolTip 事件在
               `notify` 里沿父链冒泡，交回基类即等于「本控件无提示」。 */
            QToolTip::hideText();
            return QWidget::event(event);
        }
        QToolTip::showText(help->globalPos(), tip, this);
        return true;
    }
    return QWidget::event(event);
}

void LyricsView::leaveEvent(QEvent *event)
{
    /* 离开即收回：不留下指向上一次悬停位置的浮层。 */
    QToolTip::hideText();
    QWidget::leaveEvent(event);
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

    const QFont lineF       = lineFont();
    const QFont activeF     = activeLineFont();
    /* 绘制与命中共用同一份布局（裁决 #461 Q2）：这里不再自己算 first / originY。 */
    const LineLayout layout = lineLayout();

    for (int index = layout.first; index < layout.first + layout.count; ++index) {
        const int y = layout.originY + (index - layout.first) * layout.lineHeight;
        if (y + layout.lineHeight <= 0 || y >= height()) {
            continue;
        }
        const bool active    = (index == m_currentLine);
        const QFont &useFont = active ? activeF : lineF;
        painter.setFont(useFont);
        painter.setPen(active ? kActiveColor : kIdleColor);
        const QString elided = QFontMetrics(useFont).elidedText(m_lyrics.lines.at(index).text,
                                                                Qt::ElideRight, width());
        painter.drawText(QRect(0, y, width(), layout.lineHeight), Qt::AlignCenter, elided);
    }
}
