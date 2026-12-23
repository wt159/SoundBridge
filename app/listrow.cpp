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
    int second  = static_cast<int>(timeMs / 1000);
    int minute  = second / 60;
    second     %= 60;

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

QString relativeDirectory(const QString &absoluteDir, const QString &musicRoot)
{
    if (absoluteDir.isEmpty()) {
        return QString();
    }
    /* 归一化：分隔符统一 '/'、根补末尾 '/'（absoluteDir 已带末尾 '/'）。 */
    QString dir = absoluteDir;
    dir.replace('\\', '/');

    QString root = musicRoot;
    root.replace('\\', '/');
    if (root.isEmpty()) {
        return dir;
    }
    if (!root.endsWith('/')) {
        root += '/';
    }

    /* Windows 下大小写不敏感（与 id 的折叠方向一致，但**用途不同**——这里只做
       前缀剥离，不承担身份语义）。 */
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif

    if (!dir.startsWith(root, cs)) {
        return dir; // 根外瞬态条目：无「相对曲库根」的定义，回落绝对目录。
    }
    const QString relative = dir.mid(root.size());
    return relative.isEmpty() ? QString() : relative;
}

QString composeToolTip(const QString &name, qulonglong durationMs, const QString &directory)
{
    /* 两行基线：第一行 name 原文（不解析、不改写）、第二行时长；
       目录非空才追加第三行——空目录退回两行，不构造空行、不写占位。 */
    QString tip = name + "\n" + formatListDuration(durationMs);
    if (!directory.isEmpty()) {
        tip += "\n" + directory;
    }
    return tip;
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

QString elidedName(const QFontMetrics &metrics, const QString &name, int width)
{
    /* 全仓唯一的省略点：`paint()` 与 `UI-L8` 都调这里，两处不可能给出不同的串。
       `ElideMiddle` 而非 `ElideRight`：尾部预算 ≈ `(width − adv("…")) / 2`，与名称
       总长无关，故格式段在任意长度下都可读（§3.1 注第 3 条）；`ElideRight` 恰好把
       格式段所在的尾部先吃掉，这正是本图要修的那件事。 */
    return metrics.elidedText(name, Qt::ElideMiddle, width);
}

/* 强调色相的 C++ 唯一字面量（规格 §3.2 注记 / §8.6 注记）：选中底与播放竖条
   都由它派生。注意派生值因此是**动态初始化**——`MainWindow::kRow*`
   必须是引用绑定而不是值拷贝，否则会踩跨 TU 的初始化顺序（2026-12-11 实测）。 */
const QColor kAccent(94, 220, 243);

const QColor kHoverBg(255, 255, 255, 10);
const QColor kSelectedBg(kAccent.red(), kAccent.green(), kAccent.blue(), 56);
const QColor kPlayingBar(kAccent.red(), kAccent.green(), kAccent.blue(), 200);

RowVisual rowVisual(bool hovered, bool selected, bool playing)
{
    /* 两档背景：选中与播放共用强调档，hover 用弱档（与 §3.2 注记一致）。
       播放语义由竖条与字重承担，背景不靠 alpha 微差区分三态。
       竖条是本函数的返回值而不是调用方的追加项（§7 更正八）：两处列表的
       三态通道必须逐项同构，否则「同一状态两种呈现」会重新长出来。 */
    RowVisual visual;
    visual.paintBackground = playing || selected || hovered;
    visual.background      = (playing || selected) ? kSelectedBg : kHoverBg;
    visual.paintBar        = playing;
    visual.bar             = kPlayingBar;
    visual.boldText        = playing;
    return visual;
}

void RowDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
                        const QModelIndex &index) const
{
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);

    const bool hovered  = (opt.state & QStyle::State_MouseOver) != 0;
    const bool selected = (opt.state & QStyle::State_Selected) != 0;
    const bool playing  = index.data(kRolePlaying).toBool();

    const RowVisual visual = visualFor(hovered, selected, playing);

    painter->save();
    if (visual.paintBackground) {
        painter->fillRect(opt.rect, visual.background);
    }
    if (visual.paintBar) {
        /* 宽度取 kBarWidth（全仓唯一字面量）；从行左边界起、满行高，不内缩。 */
        QRect bar(opt.rect.left(), opt.rect.top(), kBarWidth, opt.rect.height());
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
    opt.state           &= ~QStyle::State_Selected;
    opt.backgroundBrush  = Qt::NoBrush;

    QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

    const QFontMetrics metrics(opt.font);
    /* 内边距由调用方给：主列表 qss 是 `padding: 4px 8px`、面板是 `2px 6px`，
       名称起点与槽右边界都用它，视觉留白与既有行一致。 */
    const int gutter     = gutterWidth(metrics, m_padding);
    const QRect nameArea = nameRect(opt.rect, gutter, m_padding);
    const QRect slotArea = gutterRect(opt.rect, gutter, m_padding);

    QColor textColor          = opt.palette.color(QPalette::Text);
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
                      elidedName(metrics, name, nameArea.width()));

    /* 槽用次色：只降不透明度，不改色相 —— 不构成第二个行状态通道。 */
    QColor dim = textColor;
    dim.setAlphaF(0.55);
    painter->setPen(dim);
    painter->drawText(slotArea, Qt::AlignRight | Qt::AlignVCenter,
                      formatListDuration(index.data(kRoleDuration).toULongLong()));

    painter->restore();
}

} // namespace listrow
