#include "popuppanel.h"

#include "listrow.h"

#include <QAbstractItemView>
#include <QFont>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScreen>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

namespace {
// 浮层与触发按钮之间的垂直间隙（规格 §8.7）。
constexpr int kAnchorGap      = 8;
// 可用高度不足时允许压缩到的下限；音量浮层本身比它小，取两者较小值。
constexpr int kMinPanelHeight = 120;
}

PopupPlacement placeNearAnchor(const QRect &anchorGlobal, const QRect &availableArea,
                               const QSize &panelSize, int gap)
{
    int x             = anchorGlobal.x() + (anchorGlobal.width() - panelSize.width()) / 2;
    int y             = anchorGlobal.y() - panelSize.height() - gap;
    bool flippedBelow = false;
    if (y < availableArea.top()) {
        // 上方放不下就翻到按钮下方（规格 §8.7）。
        y            = anchorGlobal.y() + anchorGlobal.height() + gap;
        flippedBelow = true;
    }

    if (x + panelSize.width() > availableArea.right()) {
        x = availableArea.right() - panelSize.width();
    }
    if (x < availableArea.left()) {
        x = availableArea.left();
    }
    if (y + panelSize.height() > availableArea.bottom()) {
        y = availableArea.bottom() - panelSize.height();
    }
    if (y < availableArea.top()) {
        y = availableArea.top();
    }
    PopupPlacement placement = { QPoint(x, y), flippedBelow };
    return placement;
}

int fitPopupHeight(const QRect &anchorGlobal, const QRect &availableArea, int preferredHeight,
                   int minHeight, int gap)
{
    const int above     = anchorGlobal.y() - availableArea.top() - gap;
    const int below     = availableArea.bottom() - (anchorGlobal.y() + anchorGlobal.height()) - gap;
    const int usable    = qMax(qMax(above, below), 0);
    const int floorSize = qMin(minHeight, preferredHeight);
    return qMin(preferredHeight, qMax(usable, floorSize));
}

PopupPanel::PopupPanel(const QString &panelObjectName, QWidget *anchor)
    : QWidget(anchor != nullptr ? anchor->window() : nullptr, Qt::Popup)
    , m_anchor(anchor)
    , m_preferredWidth(300)
    , m_preferredHeight(260)
{
    setObjectName(panelObjectName);
    setFocusPolicy(Qt::StrongFocus);
    // Qt::Popup 自带「点外部关闭」的 grab；这里只需要保证它不是独立窗口的装饰外观。
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
}

PopupPanel::~PopupPanel() = default;

void PopupPanel::setPreferredSize(int width, int height)
{
    m_preferredWidth  = width;
    m_preferredHeight = height;
}

QWidget *PopupPanel::anchor() const
{
    return m_anchor;
}

void PopupPanel::popup()
{
    if (m_anchor != nullptr) {
        QScreen *screen = m_anchor->screen();
        const QRect area
            = screen != nullptr ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
        const QRect anchorGlobal(m_anchor->mapToGlobal(QPoint(0, 0)), m_anchor->size());

        const int height
            = fitPopupHeight(anchorGlobal, area, m_preferredHeight, kMinPanelHeight, kAnchorGap);
        resize(m_preferredWidth, height);
        move(placeNearAnchor(anchorGlobal, area, size(), kAnchorGap).topLeft);
    }
    show();
    raise();
    // 初始焦点只在这里写一次：子类的 showEvent 先跑，随后被这里统一接管（规格 §8.7）。
    QWidget *focus = initialFocusWidget();
    (focus != nullptr ? focus : this)->setFocus(Qt::PopupFocusReason);
}

QWidget *PopupPanel::initialFocusWidget() const
{
    return nullptr;
}

void PopupPanel::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        hide();
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void PopupPanel::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    // 焦点回到触发按钮，键盘用户不会「掉到窗口外」（规格 §8.7）。
    if (m_anchor != nullptr) {
        m_anchor->setFocus(Qt::OtherFocusReason);
    }
}

VolumePopup::VolumePopup(QWidget *anchor)
    : PopupPanel("mVolumePopup", anchor)
    , m_slider(nullptr)
    , m_muteButton(nullptr)
{
    setPreferredSize(200, 56);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(4);

    m_slider = new QSlider(Qt::Horizontal, this);
    m_slider->setObjectName("mVolumeSlider");
    m_slider->setRange(0, 100);
    m_slider->setSingleStep(1);
    m_slider->setPageStep(10);
    layout->addWidget(m_slider);

    m_muteButton = new QPushButton("MUTE", this);
    m_muteButton->setObjectName("btn_mute");
    m_muteButton->setCheckable(true);
    m_muteButton->setFixedHeight(16);
    m_muteButton->setToolTip("MUTE");
    QFont muteFont = m_muteButton->font();
    muteFont.setPixelSize(9);
    m_muteButton->setFont(muteFont);
    layout->addWidget(m_muteButton);

    connect(m_slider, SIGNAL(valueChanged(int)), this, SLOT(sliderValueChanged(int)));
    connect(m_muteButton, SIGNAL(toggled(bool)), this, SLOT(muteButtonToggled(bool)));
}

void VolumePopup::sliderValueChanged(int value)
{
    // 先让外部把新取值落到播放器与界面状态，再解除静音。反过来（先解除静音）
    // 会走一次 syncFromState，把滑杆打回解除静音前的旧音量，拖动时可见回弹。
    emit volumeChanged(value);
    if (m_muteButton->isChecked()) {
        m_muteButton->setChecked(false);
    }
}

void VolumePopup::muteButtonToggled(bool checked)
{
    emit mutedChanged(checked);
}

QWidget *VolumePopup::initialFocusWidget() const
{
    // 打开时把焦点交给滑杆：Esc 之外，键盘左右键也能直接调音量（规格 §8.7）。
    return m_slider;
}

void VolumePopup::syncFromState(int volume, bool muted)
{
    if (m_slider == nullptr || m_muteButton == nullptr) {
        return;
    }
    // 回填不能回发信号：否则每次渲染都会被当成一次用户操作，写盘与下发都翻倍。
    const QSignalBlocker sliderBlocker(m_slider);
    const QSignalBlocker muteBlocker(m_muteButton);
    m_slider->setValue(volume);
    m_muteButton->setChecked(muted);
}

PlaylistPopup::PlaylistPopup(QWidget *anchor)
    : PopupPanel("mPlaylistPopup", anchor)
    , m_list(nullptr)
    , m_actionRow(nullptr)
    , m_moveUp(nullptr)
    , m_moveDown(nullptr)
    , m_clearButton(nullptr)
    , m_confirm(nullptr)
    , m_confirmText(nullptr)
    , m_confirmButton(nullptr)
    , m_cancelButton(nullptr)
{
    setPreferredSize(300, 260);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(0);

    /* **无父构造**是契约，不是疏忽（§7 更正九第 6 条 /
       [#493](https://github.com/wt159/SoundBridge/issues/493)）： `QAbstractScrollArea`
       在构造期就建好滚动条子控件，此时代码还没 `setObjectName`。有父构造会在名字就位前完成首次
       polish，祖先选择器 `QListWidget#mPanelList QScrollBar:vertical` 匹配失败且结果被
       `QStyleSheetStyle` 缓存 ⇒ qss 的 6 px 不生效，退化为原生 17 px
       （实测面板行宽因此从 288 挤到 271）。无父构造把首次 polish 推迟到
       `show()`，那时名字已就位；主列表历来是这条事实路径。
       契约：**列表控件的 `objectName` 必须在首次 polish 之前就位**，
       因此列表一律无父构造，再交给布局。 */
    m_list = new QListWidget();
    m_list->setObjectName("mPanelList");
    m_list->setUniformItemSizes(true);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    /* 不设 `setTextElideMode`：截断的唯一真源是委托的 `listrow::elidedName`
       （§3.1 注第 7 条 / §3.7 注）。视图这一路对文本不生效，见 mainwindow.cpp
       同处注释与 #474 的「声明值 ≠ 生效值」形态。 */
    /* 与主列表共用同一绘制单元与同一三态映射（§8.6 注记 / §7 更正八）：
       映射只有一份实现（`listrow::rowVisual`），面板**直接**转调它。
       两处装饰逐项同构——播放行都有背景 + 竖条 + 加粗，面板不再另立「青色前景」
       这条文本色通道（§3.2 注记：文本色不承载任何行状态）。
       此前这里传 `nullptr`，叠加「委托清掉 State_Selected」与「qss 无
       `#mPanelList::item:selected`」两条，面板的当前行在两条绘制路径上都没人画。
       内边距取 qss `QListWidget#mPanelList::item { padding: 2px 6px }` 的 6。 */
    m_list->setItemDelegate(new listrow::RowDelegate(
        [](bool hovered, bool selected, bool playing) {
            return listrow::rowVisual(hovered, selected, playing);
        },
        6, m_list));
    layout->addWidget(m_list);

    /* 底部操作条（§8.14）：MOVE UP / MOVE DOWN 在左、CLEAR 靠右。
       窗口不给这一行 objectName——§1.3 的锚点表只登记三个按钮，容器不参与锚点集合比对
       （容器身份由同格的 mPanelConfirm 承担，见 §8.9 注）。 */
    m_actionRow               = new QWidget(this);
    QHBoxLayout *actionLayout = new QHBoxLayout(m_actionRow);
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(4);

    m_moveUp = new QPushButton("MOVE UP");
    m_moveUp->setObjectName("btn_moveUp");
    actionLayout->addWidget(m_moveUp);

    m_moveDown = new QPushButton("MOVE DOWN");
    m_moveDown->setObjectName("btn_moveDown");
    actionLayout->addWidget(m_moveDown);

    actionLayout->addStretch(1);

    /* 常态入口（§8.9）：单条删除没有确认，清空必须过确认条。 */
    m_clearButton = new QPushButton("CLEAR");
    m_clearButton->setObjectName("btn_clear");
    actionLayout->addWidget(m_clearButton);

    layout->addWidget(m_actionRow);

    /* 内嵌确认条：PlaylistPopup 内部的一行 QWidget，不新增浮层机制（ADR 0015）。 */
    m_confirm = new QWidget(this);
    m_confirm->setObjectName("mPanelConfirm");
    QHBoxLayout *confirmLayout = new QHBoxLayout(m_confirm);
    confirmLayout->setContentsMargins(0, 0, 0, 0);
    confirmLayout->setSpacing(4);

    m_confirmText = new QLabel(m_confirm);
    m_confirmText->setTextFormat(Qt::PlainText);
    confirmLayout->addWidget(m_confirmText, 1);

    m_confirmButton = new QPushButton("CLEAR", m_confirm);
    m_confirmButton->setObjectName("btn_confirmClear");
    confirmLayout->addWidget(m_confirmButton);

    m_cancelButton = new QPushButton("CANCEL", m_confirm);
    m_cancelButton->setObjectName("btn_cancelClear");
    confirmLayout->addWidget(m_cancelButton);

    layout->addWidget(m_confirm);
    setConfirmVisible(false);

    connect(m_list, SIGNAL(itemClicked(QListWidgetItem *)), this,
            SLOT(listItemClicked(QListWidgetItem *)));
    connect(m_list, SIGNAL(currentRowChanged(int)), this, SLOT(updateMoveButtons()));
    connect(m_moveUp, SIGNAL(clicked()), this, SLOT(moveUpClicked()));
    connect(m_moveDown, SIGNAL(clicked()), this, SLOT(moveDownClicked()));
    connect(m_clearButton, SIGNAL(clicked()), this, SLOT(clearButtonClicked()));
    connect(m_confirmButton, SIGNAL(clicked()), this, SLOT(confirmClearClicked()));
    connect(m_cancelButton, SIGNAL(clicked()), this, SLOT(cancelClearClicked()));

    /* 构造末尾先算一次：空列表下两条都必须是禁用的，不能等第一次信号。 */
    updateMoveButtons();
}

void PlaylistPopup::listItemClicked(QListWidgetItem *item)
{
    if (item == nullptr) {
        return;
    }
    const int index = m_list->row(item);
    hide();
    emit trackActivated(index);
}

void PlaylistPopup::keyPressEvent(QKeyEvent *event)
{
    /* 方向键在本层显式处理，不依赖「焦点是否真的落进了列表」这条管道：
       实测 offscreen 下 `QApplication::focusWidget()` 是浮层自身而不是列表
       （窗口未激活时 `m_list->setFocus` 不生效），靠焦点的写法在两种宿主上行为不同。
       上下移动的是 `currentRow`——正是 `Delete` 会读的那个量（§8.6 注记 / 裁决 #468），
       所以这里必须与它同源，不能另立一个「光标下标」。 */
    if (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) {
        if (m_list != nullptr && m_list->count() > 0) {
            const int row    = m_list->currentRow();
            const int delta  = (event->key() == Qt::Key_Down) ? 1 : -1;
            const int target = qBound(0, (row < 0 ? 0 : row) + delta, m_list->count() - 1);
            if (target != row) {
                m_list->setCurrentRow(target);
                m_list->scrollToItem(m_list->item(target), QAbstractItemView::EnsureVisible);
            }
        }
        event->accept();
        return;
    }

    /* 面板内 Delete 必须在 Esc 分支之前拦下（§8.9）：删完面板不关，可接着连删。
       无选中时同样 accept——否则事件会冒泡到 MainWindow，删掉的是主列表那一行。 */
    if (event->key() == Qt::Key_Delete) {
        const int row = m_list != nullptr ? m_list->currentRow() : -1;
        if (row >= 0) {
            emit trackRemoveRequested(row);
        }
        event->accept();
        return;
    }
    PopupPanel::keyPressEvent(event);
}

void PlaylistPopup::hideEvent(QHideEvent *event)
{
    /* 复位规则（§8.9）：面板一关就回到常态，下次打开不存在残留确认态。 */
    setConfirmVisible(false);
    PopupPanel::hideEvent(event);
}

void PlaylistPopup::clearButtonClicked()
{
    setConfirmVisible(true);
}

void PlaylistPopup::confirmClearClicked()
{
    /* 先关面板再发命令：关面板经 hideEvent 复位确认态，也保证这个按钮不可能再被点到
       ——§8.9 要求确认只发一次 `clearPlaylist()`。 */
    hide();
    emit clearPlaylistRequested();
}

void PlaylistPopup::cancelClearClicked()
{
    setConfirmVisible(false);
}

/* 上移 / 下移（§8.14）：对象是 `currentRow`，与 Delete 同一个量；边界由按钮可用态挡住，
   这里再判一次是为了让程序化调用也零命令（禁用按钮的 click() 本身不会发 clicked）。 */
void PlaylistPopup::moveUpClicked()
{
    if (m_list == nullptr || m_actionRow == nullptr || !m_actionRow->isVisible()) {
        return; // 确认态整行隐藏时连程序化调用也不得下发（§8.14 的确认态条款）
    }
    const int row = m_list->currentRow();
    if (row <= 0 || row >= m_list->count()) {
        return;
    }
    emit trackMoveRequested(row, row - 1);
}

void PlaylistPopup::moveDownClicked()
{
    if (m_list == nullptr || m_actionRow == nullptr || !m_actionRow->isVisible()) {
        return;
    }
    const int row = m_list->currentRow();
    if (row < 0 || row >= m_list->count() - 1) {
        return;
    }
    emit trackMoveRequested(row, row + 1);
}

/* 可用态只用一条判定式（§8.14）：`up = row > 0`、`down = row >= 0 && row < count - 1`。
   三个调用点缺一不可——条数 5 → 1 而 row 仍是 0 时 `currentRowChanged` 不发信号。 */
void PlaylistPopup::updateMoveButtons()
{
    if (m_moveUp == nullptr || m_moveDown == nullptr || m_list == nullptr) {
        return;
    }
    const int row   = m_list->currentRow();
    const int count = m_list->count();
    m_moveUp->setEnabled(row > 0);
    m_moveDown->setEnabled(row >= 0 && row < count - 1);
}

void PlaylistPopup::setConfirmVisible(bool visible)
{
    if (m_actionRow == nullptr || m_confirm == nullptr) {
        return;
    }
    /* 确认态整行顶替（§8.14）：只藏 `btn_clear` 会让 `<n>` 过期后还能点移动。 */
    m_actionRow->setVisible(!visible);
    m_confirm->setVisible(visible);
    if (visible) {
        updateConfirmText();
    }
    /* 隐藏 / 恢复整行会让可用态失去一次刷新机会（条数没变、row 没变都不发信号）。 */
    updateMoveButtons();
}

void PlaylistPopup::updateConfirmText()
{
    if (m_confirmText == nullptr || m_list == nullptr) {
        return;
    }
    /* 文案逐字取 §1.4：`Clear all <n> tracks?`，<n> 无前导零。 */
    m_confirmText->setText(QString("Clear all %1 tracks?").arg(m_list->count()));
}

QWidget *PlaylistPopup::initialFocusWidget() const
{
    // 焦点进列表，方向键可直接换行（规格 §8.7）；Esc 由 QListWidget 上抛给底座。
    return m_list;
}

void PlaylistPopup::setTracks(const QVector<PlaylistRow> &rows, const QString &musicRoot,
                              int currentIndex, int preferredRow)
{
    if (m_list == nullptr) {
        return;
    }
    m_list->clear();
    for (int i = 0; i < rows.size(); ++i) {
        const PlaylistRow &row = rows.at(i);
        QListWidgetItem *item  = new QListWidgetItem(row.name, m_list);
        /* 与主列表同一份快照：面板也走同一时长槽（§8.6 注记），缺项按 0 = 未知。 */
        item->setData(listrow::kRoleDuration, row.durationMs);
        /* 与主列表逐字一致的 toolTip（§8.6 注记）：共用一个组装点，不各写一份。 */
        item->setToolTip(listrow::composeToolTip(
            row.name, row.durationMs, listrow::relativeDirectory(row.directory, musicRoot)));
    }
    updateCurrentIndex(currentIndex);
    if (preferredRow >= 0 && m_list->count() > 0) {
        const int target = qMin(preferredRow, m_list->count() - 1);
        m_list->setCurrentRow(target, QItemSelectionModel::ClearAndSelect);
        /* updateCurrentIndex 刚把视口滚到播放行；落点行也要可见，连删才看得见邻居。 */
        m_list->scrollToItem(m_list->item(target), QAbstractItemView::EnsureVisible);
    }
    /* 确认态在面板开着时列表被改（例如刚用 Delete 删了一条）：条数要跟着变。 */
    if (m_confirm != nullptr && m_confirm->isVisible()) {
        updateConfirmText();
    }
    /* 第三个可用态刷新点（§8.14）：全量重建后条数变了，而 currentRow 可能恰好没变。 */
    updateMoveButtons();
}

AddPopup::AddPopup(QWidget *anchor)
    : PopupPanel("mAddPopup", anchor)
    , m_openFiles(nullptr)
    , m_setLibraryFolder(nullptr)
    , m_rescan(nullptr)
    , m_openUrl(nullptr)
{
    /* 四项内容自适应：4 × 28 高 + 3 × 2 间距 + 上下留白 12 = 130（§8.10 / §8.11）。 */
    setPreferredSize(200, 130);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 6, 6, 6);
    layout->setSpacing(2);

    m_openFiles = new QPushButton("Open files", this);
    m_openFiles->setObjectName("btn_addFiles");
    layout->addWidget(m_openFiles);

    m_setLibraryFolder = new QPushButton("Set library folder", this);
    m_setLibraryFolder->setObjectName("btn_addDir");
    layout->addWidget(m_setLibraryFolder);

    m_rescan = new QPushButton("Rescan library", this);
    m_rescan->setObjectName("btn_rescan");
    layout->addWidget(m_rescan);

    m_openUrl = new QPushButton("Open URL", this);
    m_openUrl->setObjectName("btn_addUrl");
    layout->addWidget(m_openUrl);

    connect(m_openFiles, SIGNAL(clicked()), this, SLOT(openFilesClicked()));
    connect(m_setLibraryFolder, SIGNAL(clicked()), this, SLOT(setLibraryFolderClicked()));
    connect(m_rescan, SIGNAL(clicked()), this, SLOT(rescanClicked()));
    connect(m_openUrl, SIGNAL(clicked()), this, SLOT(openUrlClicked()));
}

void AddPopup::openFilesClicked()
{
    hide();
    emit openFilesRequested();
}

void AddPopup::setLibraryFolderClicked()
{
    hide();
    emit setLibraryFolderRequested();
}

void AddPopup::rescanClicked()
{
    hide();
    emit rescanRequested();
}

void AddPopup::openUrlClicked()
{
    hide();
    emit openUrlRequested();
}

QWidget *AddPopup::initialFocusWidget() const
{
    /* 焦点落在第一项：Tab/回车即可走完三项，Esc 由底座处理（§8.7）。 */
    return m_openFiles;
}

void PlaylistPopup::updateCurrentIndex(int index)
{
    if (m_list == nullptr) {
        return;
    }
    /* 播放态的唯一载体是 `listrow::kRolePlaying`（§8.6 注记 / 裁决 #479 Q0）。
       逐项写入：先全量置假，再把播放项置真——不全量写会在列表缩短后留下陈旧位。
       此前这里用 `setFont` / `setForeground` 写字重与青色前景：那两条是 item 级
       装饰写入，既绕过委托（同一状态两处呈现），又让文本色承载行状态（违反 §3.2
       注记）。两项已删除（§7 更正八）。 */
    for (int i = 0; i < m_list->count(); ++i) {
        QListWidgetItem *item = m_list->item(i);
        if (item == nullptr) {
            continue;
        }
        item->setData(listrow::kRolePlaying, i == index);
    }
    if (index >= 0 && index < m_list->count()) {
        m_list->setCurrentRow(index);
        m_list->scrollToItem(m_list->item(index), QAbstractItemView::PositionAtCenter);
    }
}

UrlPopup::UrlPopup(QWidget *anchor)
    : PopupPanel("mUrlPopup", anchor)
    , m_edit(nullptr)
    , m_confirm(nullptr)
    , m_cancel(nullptr)
{
    /* 单行输入 + 一行按钮：28 + 6 + 28 + 上下留白 16 = 78（§8.11）。 */
    setPreferredSize(320, 78);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);

    m_edit = new QLineEdit(this);
    m_edit->setObjectName("mUrlEdit");
    layout->addWidget(m_edit);

    QHBoxLayout *buttons = new QHBoxLayout();
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(4);
    buttons->addStretch(1);

    m_confirm = new QPushButton("OPEN", this);
    m_confirm->setObjectName("btn_urlConfirm");
    buttons->addWidget(m_confirm);

    m_cancel = new QPushButton("CANCEL", this);
    m_cancel->setObjectName("btn_urlCancel");
    buttons->addWidget(m_cancel);

    layout->addLayout(buttons);

    /* 两个提交入口同槽（§8.11）：回车与点 OPEN 是同一个终态。 */
    connect(m_confirm, SIGNAL(clicked()), this, SLOT(submitClicked()));
    connect(m_cancel, SIGNAL(clicked()), this, SLOT(cancelClicked()));
    connect(m_edit, SIGNAL(returnPressed()), this, SLOT(submitClicked()));
}

QString UrlPopup::url() const
{
    return m_edit != nullptr ? m_edit->text().trimmed() : QString();
}

QWidget *UrlPopup::initialFocusWidget() const
{
    // 输入框必须拿到初始焦点，否则打开即无法键入（§8.11）。
    return m_edit;
}

void UrlPopup::showEvent(QShowEvent *event)
{
    PopupPanel::showEvent(event);
    /* 每次打开清空（§8.11）：上一次的输入不跨会话残留，拒绝后也不保留。 */
    if (m_edit != nullptr) {
        m_edit->clear();
    }
}

void UrlPopup::submitClicked()
{
    /* 先关再发（与 §8.9 确认条同纪律）：浮层是一次性命令面，终态只有一个。 */
    const QString submitted = url();
    hide();
    emit urlSubmitted(submitted);
}

void UrlPopup::cancelClicked()
{
    hide();
}
