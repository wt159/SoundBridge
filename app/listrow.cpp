#include "listrow.h"

#include <QApplication>
#include <QBrush>
#include <QFont>
#include <QModelIndex>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QVariant>

namespace listrow {

QString formatTime(qulonglong timeMs)
{
    int second = static_cast<int>(timeMs / 1000);
    int minute = second / 60;
    second %= 60;

    QString formatted
        = (minute >= 10 ? QString::number(minute, 10) : "0" + QString::number(minute, 10));
    formatted += (second >= 10 ? ":" : ":0") + QString::number(second, 10);
    return formatted;
}

QString formatListDuration(qulonglong durationMs)
{
    /* 0 是「标称时长未知」的单一信号（契约 §7）：渲染 `--:--`，不是 `00:00`。 */
    if (durationMs == 0) {
        return QStringLiteral("--:--");
    }
    return formatTime(durationMs);
}

int gutterWidth(const QFontMetrics &metrics, int padding)
{
    const int placeholder = metrics.horizontalAdvance(QStringLiteral("--:--"));
    const int longest     = metrics.horizontalAdvance(QStringLiteral("99:59"));
    return qMax(placeholder, longest) + padding * 2;
}

QRect nameRect(const QRect &rowRect, int gutter, int padding)
{
    const int left  = rowRect.left() + padding;
    const int right = rowRect.right() - gutter;
    return QRect(left, rowRect.top(), qMax(0, right - left + 1), rowRect.height());
}

QRect gutterRect(const QRect &rowRect, int gutter, int padding)
{
    const int right      = rowRect.right() - padding;
    const int innerWidth = qMax(0, gutter - padding * 2);
    const int left       = qMax(rowRect.left() + padding, right - innerWidth + 1);
    return QRect(left, rowRect.top(), qMax(0, right - left + 1), rowRect.height());
}

void RowDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                        const QModelIndex &index) const
{
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);

    const bool hovered  = (opt.state & QStyle::State_MouseOver) != 0;
    const bool selected = (opt.state & QStyle::State_Selected) != 0;
    const bool playing  = index.data(kRolePlaying).toBool();

    const RowVisual visual = m_visual ? m_visual(hovered, selected, playing) : RowVisual();

    painter->save();
    if (visual.paintBackground) {
        painter->fillRect(opt.rect, visual.background);
    }
    if (visual.paintBar) {
        QRect bar(opt.rect.left(), opt.rect.top(), 3, opt.rect.height());
        painter->fillRect(bar, visual.bar);
    }
    if (visual.boldText) {
        opt.font.setBold(true);
    }

    /* 背景 / hover / 选中块仍由样式画满整行（§3.2 注记把背景交给 qss）：
       清掉文本与 State_Selected 后再进样式，样式只负责块与焦点框，不画字。
       文本色不承载行状态——它由 palettes / ForegroundRole 决定，与三态无关。 */
    const QString name = index.data(Qt::DisplayRole).toString();
    opt.text.clear();
    opt.state &= ~QStyle::State_Selected;
    opt.backgroundBrush = Qt::NoBrush;

    QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

    const QFontMetrics metrics(opt.font);
    /* 内边距由调用方给：主列表 qss 是 `padding: 4px 8px`、面板是 `2px 6px`，
       名称起点与槽右边界都用它，视觉留白与既有行一致。 */
    const int gutter = gutterWidth(metrics, m_padding);
    const QRect nameArea = nameRect(opt.rect, gutter, m_padding);
    const QRect slotArea = gutterRect(opt.rect, gutter, m_padding);

    QColor textColor = opt.palette.color(QPalette::Text);
    const QVariant foreground = index.data(Qt::ForegroundRole);
    if (foreground.canConvert<QBrush>()) {
        const QBrush brush = qvariant_cast<QBrush>(foreground);
        if (brush.style() != Qt::NoBrush) {
            textColor = brush.color();
        }
    }

    painter->setFont(opt.font);
    painter->setPen(textColor);
    painter->drawText(nameArea, Qt::AlignLeft | Qt::AlignVCenter,
                      metrics.elidedText(name, Qt::ElideRight, nameArea.width()));

    /* 槽用次色：只降不透明度，不改色相 —— 不构成第二个行状态通道。 */
    QColor dim = textColor;
    dim.setAlphaF(0.55);
    painter->setPen(dim);
    painter->drawText(slotArea, Qt::AlignRight | Qt::AlignVCenter,
                      formatListDuration(index.data(kRoleDuration).toULongLong()));

    painter->restore();
}

} // namespace listrow
