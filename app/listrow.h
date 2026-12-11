#pragma once

// 列表行绘制单元（规格 §3.1 注记 / §3.7 / §8.6 注记；地图 #442 / 执行票 #445）。
//
// 主列表与播放列表面板**共用**同一「名称区 + 时长槽」绘制，避免同一曲目在两处
// 信息量不同（#427 收口登记的「两套 delegate 未收敛」只收敛这一个绘制单元）。
// 行装饰（背景 / 左侧竖条 / 字重）不在此处决定：由调用方以 RowVisual 回调给出，
// 主列表仍走 MainWindow::listRowStyle（§3.2 三态通道），面板不装饰。
//
// 时长槽口径（§3.1 注记）：恒定宽度、右对齐、次色；`durationMs == 0` 渲染 `--:--`
// （LIVE / 未探测 / 探测失败三态在列表不可分，故一律占位，不留空槽）。

#include <QColor>
#include <QFontMetrics>
#include <QRect>
#include <QString>
#include <QStyledItemDelegate>
#include <Qt>

#include <functional>

namespace listrow {

/* 播放中标记的角色（值不变：Qt::UserRole + 1，测试宿主的 kPlayingRole 与之对齐）。 */
constexpr int kRolePlaying = Qt::UserRole + 1;
/* 行内时长（qulonglong，毫秒）。与 playlist 同序写入，缺失按 0 处理。 */
constexpr int kRoleDuration = Qt::UserRole + 2;

/* 与进度条右侧时长标签同一口径（mm:ss 累加，75 分钟显示 `75:00`）。
   规格 §3.1 注 3 要求时长只有这一种方言，列表槽不许另立 h:mm:ss。 */
QString formatTime(qulonglong timeMs);

/* 列表槽口径：0 = 标称时长未知 ⇒ `--:--`；其余同 formatTime。 */
QString formatListDuration(qulonglong durationMs);

/* 剥出「相对曲库根」的目录（规格 §3.1 注记；契约 §4.4 把相对化归呈现层）。
   absoluteDir 来自 Player::trackDirectory()：分隔符已是 '/'、含末尾 '/'。
   规则：分隔符统一、补末尾 '/'、Windows 大小写不敏感；**剥根失败返回原值**
   （根外瞬态条目 ⇒ 呈现层显示绝对目录，属可见降级而非丢弃）。 */
QString relativeDirectory(const QString &absoluteDir, const QString &musicRoot);

/* 列表行 tooltip 的**唯一**组装点（规格 §3.1 注记第 1/3 条、§8.6 注记）。
   两行：`name` 原文 ⏎ 时长；目录非空时追加第三行。主列表与面板都调它，
   避免同一曲目在两处信息量不同。 */
QString composeToolTip(const QString &name, qulonglong durationMs, const QString &directory);

/* 槽宽按字体量测，不写字面像素（规格 §3.7；`UI-P4` 的无 CJK 字体环境）。 */
int gutterWidth(const QFontMetrics &metrics, int padding);

/* 名称区与槽区。槽右边界对齐行右边界；名称区右边界不侵入槽区（§3.7 分区）。 */
QRect nameRect(const QRect &rowRect, int gutter, int padding);
QRect gutterRect(const QRect &rowRect, int gutter, int padding);

/* 行装饰（§3.2 三态通道）：主列表由 listRowStyle 填，面板给默认（不装饰）。 */
struct RowVisual {
    bool paintBackground = false;
    QColor background;
    bool paintBar = false;
    QColor bar;
    bool boldText = false;
};

/* 三态映射的**唯一**实现（规格 §8.6 注记 / 裁决 #467）：主列表与播放列表面板都转调它。
   返回的 `RowVisual` 只含「背景 + 字重」，**不含竖条**——竖条是主列表独有的装饰，
   由 `MainWindow::listRowStyle` 转调后自行追加，面板永不加。
   两处各写一份映射时，「同一状态两种呈现」会重新长出来，故禁止复制。 */
RowVisual rowVisual(bool hovered, bool selected, bool playing);

/* 三态用色：全仓唯一的色值来源，`MainWindow::kRow*` 是它们的别名。
   `kAccent` 是强调色相在 C++ 侧的唯一字面量——选中底、播放竖条与面板播放行
   前景都由它派生，避免同一 RGB 在多处复制后各自漂移（qss 侧的 `#5edcf3`
   属样式声明，另计）。 */
extern const QColor kAccent;
extern const QColor kHoverBg;
extern const QColor kSelectedBg;
extern const QColor kPlayingBar;

class RowDelegate : public QStyledItemDelegate {
public:
    using VisualFn = std::function<RowVisual(bool hovered, bool selected, bool playing)>;

    RowDelegate(VisualFn visual, int padding, QObject *parent = nullptr)
        : QStyledItemDelegate(parent)
        , m_visual(std::move(visual))
        , m_padding(padding)
    {
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option,
               const QModelIndex &index) const override;

    /* 本委托对三态给出的视觉（只读访问器，供判据断言「调用方确实喂了映射」）。
       传 `nullptr` 构造的委托在此返回全默认值——这正是面板曾经的缺陷形态，
       故 `UI-M7` 用它锁住「面板必须转调共享映射」这条不变量。 */
    RowVisual visualFor(bool hovered, bool selected, bool playing) const
    {
        return m_visual ? m_visual(hovered, selected, playing) : RowVisual();
    }

private:
    VisualFn m_visual;
    int m_padding;
};

} // namespace listrow
