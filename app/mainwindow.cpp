#include "mainwindow.h"
#include "ExtractorFactory.h"
#include "UrlSource.h"
#include "listrow.h"
#include "lyrics.h"
#include "lyricsview.h"
#include "runtimeshape.h"
#include <QApplication>
#include <algorithm>
#include <QBoxLayout>
#include <QCoreApplication>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfoList>
#include <QGuiApplication>
#include <QMimeData>
#include <QUrl>
#include <QMessageBox>
#include <QPainter>
#include <QRandomGenerator>
#include <QScreen>
#include <QSettings>
#include <QStyledItemDelegate>
#include <QThread>
#include <vector>

namespace {
constexpr const char *kTag = "MainWindow";
/* 播放中标记与行时长两个角色的值真源在 app/listrow.h（主列表与面板共用绘制单元）。 */
constexpr int kRolePlaying = listrow::kRolePlaying;

/* musicLayout 里有十七处间隔器，参数只有「宽 / 高 / 水平策略 / 垂直策略」四元组之差。
   收成一个工厂函数后，调用点只剩数字与策略，排布意图比一串裸构造调用好读。 */
QSpacerItem *layoutSpacer(int width, int height, QSizePolicy::Policy horizontal,
                          QSizePolicy::Policy vertical)
{
    return new QSpacerItem(width, height, horizontal, vertical);
}

PlaybackMode sanitizePlaybackMode(int rawMode)
{
    switch (static_cast<PlaybackMode>(rawMode)) {
    case PlaybackMode::Sequential:
    case PlaybackMode::Loop:
    case PlaybackMode::Random:
    case PlaybackMode::SingleOnce:
    case PlaybackMode::SingleLoop:
        return static_cast<PlaybackMode>(rawMode);
    }
    return PlaybackMode::Sequential;
}

class MusicItemDelegate : public listrow::RowDelegate {
public:
    MusicItemDelegate(QObject *parent)
        : listrow::RowDelegate(
              [](bool hovered, bool selected, bool playing) {
                  const MainWindow::ListRowStyle row
                      = MainWindow::listRowStyle(hovered, selected, playing);
                  listrow::RowVisual visual;
                  visual.paintBackground = row.paintBackground;
                  visual.background      = row.background;
                  visual.paintBar        = row.paintBar;
                  visual.bar             = row.bar;   /* 竖条色也逐项复制，不在此另派生 */
                  visual.boldText        = row.boldText;
                  return visual;
              },
              8, parent)
    {
    }
};

// 收藏集合的落盘形态：QStringList。QSet 的迭代序不稳定，先排序再写，避免每次写盘
// 都产生一份"看起来变了"的值（规格 §6.1）。
QStringList favoritesToList(const QSet<QString> &favorites)
{
    QStringList list;
    for (const QString &id : favorites) {
        list.push_back(id);
    }
    list.sort();
    return list;
}

// 三个写盘点共用（规格 §6.1）：QSettings 写失败是静默的，只在 status() 上体现。
// 记 Warning 而非 Error——设置没存住不影响本次会话的播放。
void warnIfSettingsWriteFailed(const QSettings &settings)
{
    if (settings.status() != QSettings::NoError) {
        LogPrintf(LogLevel::Warning, kTag, "settings write failed status=%d",
                  static_cast<int>(settings.status()));
    }
}

/* 文件过滤器与拖放预过滤的唯一来源 = ExtractorFactory 注册表（规格 §8.10）。
   不维护第二套白名单：注册表增删格式时 UI 自动跟随，大小写口径与扫描同源。 */
QString audioFileFilter()
{
    const std::vector<std::string> extensions = ExtractorFactory::registeredExtensions();
    QStringList patterns;
    for (const std::string &extension : extensions) {
        patterns.push_back("*" + QString::fromStdString(extension));
    }
    return "Audio files (" + patterns.join(QStringLiteral(" ")) + ")";
}

bool isSupportedAudioPath(const QString &path)
{
    return ExtractorFactory::isSupportedExtension(QFileInfo(path).suffix().toStdString());
}

/* §8.11 提交预检与 §8.10 拖放共用的放行判定（唯一分类点）：只认字面 `http://`
   前缀；`.mpd` 判定直接调 SDK 的 UrlSource::isMpdExtensionUrl（剥 `?#`、大小写
   不敏感、不解码百分号），与分派层同源，不留第二套实现。 */
enum class UrlVerdict {
    Allowed,
    NotHttp,
    Dash,
};

UrlVerdict classifyHttpUrl(const QString &url)
{
    if (!url.startsWith(QStringLiteral("http://"))) {
        return UrlVerdict::NotHttp;
    }
    if (UrlSource::isMpdExtensionUrl(url.toStdString())) {
        return UrlVerdict::Dash;
    }
    return UrlVerdict::Allowed;
}

/* 拖放放行：每个 URL 要么是本地文件，要么在 http:// 放行范围内；任一不合即整批拒绝
   （规格 §8.10 拖放表下的 2026-12-06 注记，无「部分接受」）。 */
bool hasOnlyDroppableUrls(const QMimeData *mimeData)
{
    if (mimeData == nullptr || !mimeData->hasUrls()) {
        return false;
    }
    const QList<QUrl> urls = mimeData->urls();
    if (urls.isEmpty()) {
        return false;
    }
    for (const QUrl &url : urls) {
        if (!url.isLocalFile()) {
            if (classifyHttpUrl(url.toString()) != UrlVerdict::Allowed) {
                return false;
            }
            continue;
        }
    }
    return true;
}
}

QString MainWindow::playbackModeText(PlaybackMode mode) const
{
    switch (mode) {
    case PlaybackMode::Sequential:
        return "Sequential";
    case PlaybackMode::Loop:
        return "Loop";
    case PlaybackMode::Random:
        return "Random";
    case PlaybackMode::SingleOnce:
        return "Single Once";
    case PlaybackMode::SingleLoop:
        return "Single Loop";
    }
    return "Sequential";
}

void MainWindow::updatePlaybackModeButton(PlaybackMode mode)
{
    const QString modeText = playbackModeText(mode);
    if (mPushButton[4] != nullptr) {
        const QString tip = "Playback mode: " + modeText;
        mPushButton[4]->setToolTip(tip);
        mPushButton[4]->setStatusTip(tip);
        mPushButton[4]->setAccessibleDescription(tip);
    }
}

/* 两档背景 + 一条竖条（规格 §3.2 注记 / §7 更正八 / 裁决 #431）。
   选中与播放中共用强调档：播放语义由竖条与字重承担，背景不再靠 alpha 微差
   区分三态。色值与映射的唯一来源在 `listrow`（§8.6 注记）：面板转调同一份，
   本函数只做**逐项复制**——不自行追加竖条，两处三态通道逐字同构（更正八）。 */
const QColor &MainWindow::kRowHoverBg    = listrow::kHoverBg;
const QColor &MainWindow::kRowSelectedBg = listrow::kSelectedBg;
const QColor &MainWindow::kRowPlayingBar = listrow::kPlayingBar;

MainWindow::ListRowStyle MainWindow::listRowStyle(bool hovered, bool selected, bool playing)
{
    const listrow::RowVisual shared = listrow::rowVisual(hovered, selected, playing);
    ListRowStyle row;
    row.paintBackground = shared.paintBackground;
    row.background      = shared.background;
    row.paintBar        = shared.paintBar;
    row.bar             = shared.bar;
    row.boldText        = shared.boldText;
    return row;
}

MainWindow::MainWindow(const AppUiPorts &ports, QWidget *parent)
    : QMainWindow(parent)
{
    /* res.qrc 随 app_core 静态库链接（ADR 0017）；静态库里的资源需显式初始化，
       否则链接器可能丢弃未被引用的 qrc 目标文件。重复调用安全。 */
    Q_INIT_RESOURCE(res);

    /* Initialize UI layout */
    musicLayout();
    applyWindowPolicy();
    /* 拖放（规格 §8.10）：主窗口接外部拖入；两个列表不启用内建拖放。 */
    setAcceptDrops(true);

    /* Initialize media player */
    mediaPlayerInit(ports.player);
    /* 信号源（ADR 0016）：生产 = mController；注入 = 替身的 QObject 面。
       接口本身不是 QObject，无法从 PlayerCommandPort* 交叉转型，由注入方显式给出。 */
    m_signalSource = (ports.player != nullptr) ? ports.playerSignals : mController.get();

    /* 曲库根（规格 §8.10）：注入 > `library/music_root` > 默认探测；默认值不落盘。 */
    mMusicDirectory  = resolveMusicRoot(ports.musicDirectory);
    mSelectFiles     = ports.selector.selectFiles;
    mSelectDirectory = ports.selector.selectDirectory;

    /* 浮层（ADR 0015）：与触发按钮同窗口，Qt::Popup 自带点外部关闭。 */
    mVolumePopup   = new VolumePopup(mPushButton[6]);
    mPlaylistPopup = new PlaylistPopup(mPushButton[5]);
    mAddPopup      = new AddPopup(mPushButton[7]);
    mUrlPopup      = new UrlPopup(mPushButton[7]);

    /* 音量写盘去抖（规格 §6.1）：滑杆拖动每像素一次 valueChanged，不能逐次写盘。 */
    mVolumeSaveTimer = new QTimer(this);
    mVolumeSaveTimer->setSingleShot(true);
    mVolumeSaveTimer->setInterval(400);
    connect(mVolumeSaveTimer, SIGNAL(timeout()), this, SLOT(persistVolumeState()));

    /* 切歌等待守卫（#289）：150 ms 迟滞，超窗才上屏 SWITCHING。 */
    mSwitchGuardTimer = new QTimer(this);
    mSwitchGuardTimer->setSingleShot(true);
    mSwitchGuardTimer->setInterval(150);
    connect(mSwitchGuardTimer, SIGNAL(timeout()), this, SLOT(switchGuardTimeout()));

    connect(mVolumePopup, SIGNAL(volumeChanged(int)), this, SLOT(volumeSliderChanged(int)));
    connect(mVolumePopup, SIGNAL(mutedChanged(bool)), this, SLOT(muteToggled(bool)));
    connect(mPlaylistPopup, SIGNAL(trackActivated(int)), this, SLOT(panelTrackActivated(int)));
    connect(mPlaylistPopup, SIGNAL(trackRemoveRequested(int)), this,
            SLOT(panelTrackRemoveRequested(int)));
    connect(mPlaylistPopup, SIGNAL(trackMoveRequested(int, int)), this,
            SLOT(panelTrackMoveRequested(int, int)));
    connect(mPlaylistPopup, SIGNAL(clearPlaylistRequested()), this,
            SLOT(panelClearPlaylistRequested()));
    connect(mAddPopup, SIGNAL(openFilesRequested()), this, SLOT(requestOpenFiles()));
    connect(mAddPopup, SIGNAL(setLibraryFolderRequested()), this,
            SLOT(requestSetLibraryFolder()));
    connect(mAddPopup, SIGNAL(rescanRequested()), this, SLOT(requestRescanLibrary()));
    connect(mAddPopup, SIGNAL(openUrlRequested()), this, SLOT(requestOpenUrl()));
    connect(mUrlPopup, SIGNAL(urlSubmitted(QString)), this, SLOT(submitOpenUrl(QString)));

    restoreWindowState();

    /* Scan songs */
    scanSongs();

    /* Connect button signals */
    connect(mPushButton[0], SIGNAL(clicked()), this, SLOT(btn_previous_clicked()));
    connect(mPushButton[1], SIGNAL(clicked()), this, SLOT(btn_play_clicked()));
    connect(mPushButton[2], SIGNAL(clicked()), this, SLOT(btn_next_clicked()));
    connect(mPushButton[3], SIGNAL(clicked()), this, SLOT(btn_favorite_clicked()));
    connect(mPushButton[4], SIGNAL(clicked()), this, SLOT(btn_playMode_clicked()));
    connect(mPushButton[5], SIGNAL(clicked()), this, SLOT(btn_playList_clicked()));
    connect(mPushButton[6], SIGNAL(clicked()), this, SLOT(btn_volume_clicked()));
    connect(mPushButton[7], SIGNAL(clicked()), this, SLOT(btn_add_clicked()));

    /* List signals */
    connect(mListWidget, SIGNAL(itemClicked(QListWidgetItem *)), this,
            SLOT(listItemClicked(QListWidgetItem *)));

    /* 搜索（§8.15）：`textChanged` 而非 `textEdited`——程序化 `setText` 只发前者。 */
    connect(mSearchEdit, SIGNAL(textChanged(QString)), this, SLOT(searchTextChanged(QString)));
    connect(mSortButton, SIGNAL(clicked()), this, SLOT(btn_sort_clicked()));

    /* Slider signals */
    connect(mDurationSlider, SIGNAL(sliderReleased()), this, SLOT(durationSliderReleased()));
    connect(mAutoSkipCheck, SIGNAL(toggled(bool)), this, SLOT(autoSkipToggled(bool)));
    if (m_signalSource != nullptr) {
        connect(m_signalSource, SIGNAL(viewStateChanged(PlayerViewState)), this,
                SLOT(renderPlayerViewState(PlayerViewState)));
        connect(m_signalSource,
                SIGNAL(errorOccurred(int, QString, int, QString, QString, bool)), this,
                SLOT(handlePlayerError(int, QString, int, QString, QString, bool)));
        connect(m_signalSource, SIGNAL(trackSwitchSettled()), this,
                SLOT(playerTrackSwitchSettled()));
    }

    /* Remove focus */
    this->setFocus();
    renderPlayerViewState(m_commands->viewState());
}

void MainWindow::createMusicWidgets()
{
    /* Buttons */
    for (int i = 0; i < 8; i++)
        mPushButton[i] = new QPushButton();

    /* Labels：下标 1 曾是封面图（`:/images/cd.png`），随歌词占位（§7 更正六 /
       §8.12）作废。显式置空而不是缩小数组：其余三处的下标保持原值，读者不必
       重新记一遍映射。 */
    for (int i = 0; i < 4; i++)
        mLabel[i] = (i == 1) ? nullptr : new QLabel();
    mNowPlayingTitle    = new QLabel();
    mNowPlayingSubtitle = new QLabel();
    mNowPlayingTitle->setObjectName("mNowPlayingTitle");
    mNowPlayingSubtitle->setObjectName("mNowPlayingSubtitle");
    mLabel[2]->setObjectName("mPositionLabel");
    mLabel[3]->setObjectName("mDurationLabel");
    mAutoSkipCheck      = new QCheckBox("Auto skip on error");
    mAutoSkipCheck->setObjectName("mAutoSkipCheck");

    for (int i = 0; i < 3; i++) {
        /* Vertical containers */
        mVWidget[i] = new QWidget();
        mVWidget[i]->setAutoFillBackground(true);
        /* Vertical layouts */
        mVBoxLayout[i] = new QVBoxLayout();
    }

    for (int i = 0; i < 4; i++) {
        /* Horizontal containers */
        mHWidget[i] = new QWidget();
        mHWidget[i]->setAutoFillBackground(true);
        /* Horizontal layouts */
        mHBoxLayout[i] = new QHBoxLayout();
    }

    /* Playback progress */
    mDurationSlider = new QSlider(Qt::Horizontal);
    mDurationSlider->setMinimumSize(300, 15);
    mDurationSlider->setMaximumHeight(15);
    mDurationSlider->setObjectName("mDurationSlider");

    /* Music list */
    mListWidget = new QListWidget();
    mListWidget->setObjectName("mListWidget");
    mListWidget->resize(310, 265);
    mListWidget->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    mListWidget->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    mListWidget->setSelectionMode(QAbstractItemView::SingleSelection);
    mListWidget->setSelectionBehavior(QAbstractItemView::SelectRows);
    mListWidget->setItemDelegate(new MusicItemDelegate(mListWidget));
    {
        QFont listFont = mListWidget->font();
        listFont.setPixelSize(16);
        listFont.setWeight(QFont::Medium);
        mListWidget->setFont(listFont);
        mListWidget->setSpacing(0);
        mListWidget->setUniformItemSizes(true);
        /* 不设 `setTextElideMode`：截断的唯一真源是委托的 `listrow::elidedName`
           （§3.1 注第 7 条 / §3.7 注）。委托先 `opt.text.clear()` 再进
           `CE_ItemViewItem`，所以视图这一路对文本不生效——写在这里只会成为
           第三处「声明值 ≠ 生效值」（#474 形态）。 */
        const int rowHeight = QFontMetrics(listFont).height() + 10;
        mListWidget->setGridSize(QSize(0, rowHeight));
        /* 列表外观全部归 style.qss（规格 §7 更正五第 3 条）：运行期 setStyleSheet
           一律违规，唯一的装载点是 main.cpp 的 qApp->setStyleSheet。 */
    }

    /* Set object names */
    mPushButton[0]->setObjectName("btn_previous");
    mPushButton[1]->setObjectName("btn_play");
    mPushButton[2]->setObjectName("btn_next");
    mPushButton[3]->setObjectName("btn_favorite");
    mPushButton[4]->setObjectName("btn_mode");
    mPushButton[5]->setObjectName("btn_menu");
    mPushButton[6]->setObjectName("btn_volume");
    mPushButton[7]->setObjectName("btn_add");

    /* Set button state（doc/app-ui-spec.md §8.4–§8.6）：收藏 checkable、菜单可点性由列表驱动、
       音量不做 checkable（静音由浮层里的 btn_mute 表达）。 */
    mPushButton[1]->setCheckable(true);
    mPushButton[3]->setCheckable(true);
    mPushButton[3]->setEnabled(false);
    mPushButton[3]->setToolTip("Favorite");
    mPushButton[3]->setAccessibleDescription("Favorite");
    mPushButton[5]->setToolTip("Playlist");
    mPushButton[5]->setAccessibleDescription("Playlist");
    mPushButton[6]->setToolTip("Volume: 100%");
    mPushButton[6]->setAccessibleDescription("Volume: 100%");
    /* 曲库入口（规格 §8.10）：文本按钮，恒 enabled——空列表恰是最需要入口的场景。 */
    mPushButton[7]->setText("Add music");
    mPushButton[7]->setToolTip("Add music");
    mPushButton[7]->setAccessibleDescription("Add music");
    mPushButton[7]->setMinimumSize(92, 25);
    mPushButton[7]->setMaximumSize(92, 25);
    QFont addFont = mPushButton[7]->font();
    addFont.setPixelSize(10);
    mPushButton[7]->setFont(addFont);
}

void MainWindow::setupRootLayout()
{
    /* H0 layout */
    /* 两栏只锁宽度；高度交给布局计算，否则 480 的死值会盖掉最小窗口下的实际需求。 */
    mVWidget[0]->setMinimumWidth(310);
    mVWidget[0]->setMaximumWidth(310);
    mVWidget[1]->setMinimumWidth(320);
    QSpacerItem *hSpacer0 = layoutSpacer(70, 480, QSizePolicy::Minimum, QSizePolicy::Maximum);

    QSpacerItem *hSpacer1 = layoutSpacer(65, 480, QSizePolicy::Minimum, QSizePolicy::Maximum);

    QSpacerItem *hSpacer2 = layoutSpacer(60, 480, QSizePolicy::Minimum, QSizePolicy::Maximum);

    mHBoxLayout[0]->addSpacerItem(hSpacer0);
    mHBoxLayout[0]->addWidget(mVWidget[0]);
    mHBoxLayout[0]->addSpacerItem(hSpacer1);
    mHBoxLayout[0]->addWidget(mVWidget[1]);
    mHBoxLayout[0]->addSpacerItem(hSpacer2);
    mHBoxLayout[0]->setContentsMargins(0, 0, 0, 0);

    mHWidget[0]->setLayout(mHBoxLayout[0]);
    setCentralWidget(mHWidget[0]);

    /* V0 layout */
    /* 列表最小高度按最小窗口 960×540 反推：左栏其余控件的硬高度与布局间距合计约 300，
       最小尺寸下需给列表留出可滚动区域，取 150（约 5 行）。列表本身可滚动，
       不承担内容高度，故这是可压缩项。 */
    const int kListMinHeight = 150;
    mListWidget->setMinimumSize(310, kListMinHeight);
    mHWidget[1]->setMinimumSize(310, 80);
    mHWidget[1]->setMaximumHeight(80);
    mLabel[0]->setMinimumSize(310, 95);
    mLabel[0]->setMaximumHeight(95);
    mNowPlayingTitle->setMinimumSize(310, 28);
    mNowPlayingSubtitle->setMinimumSize(310, 18);
    mNowPlayingTitle->setMaximumHeight(28);
    mNowPlayingSubtitle->setMaximumHeight(18);
    QSpacerItem *vSpacer0 = layoutSpacer(310, 10, QSizePolicy::Minimum, QSizePolicy::Maximum);
    QSpacerItem *vSpacer1 = layoutSpacer(310, 30, QSizePolicy::Minimum, QSizePolicy::Maximum);

    /* 搜索行（§8.15 / §8.16）：`mSearchEdit` 吃剩余宽度，排序按钮（后续落在右端）与它同一行。
       行内不起容器控件——`addLayout` 直接挂到纵向布局，锚点集合不多一个无名容器。
       先 `setObjectName` 再进布局（§7 更正九第 6 条）：否则 ID 选择器在首次 polish 前
       匹配失败并被缓存。不带 `setClearButtonEnabled`：那会引入未登记子控件
       `qt_clear_button`，锚点集合与 qss 各多一条路径（§8.15）。 */
    mSearchEdit = new QLineEdit();
    mSearchEdit->setObjectName("mSearchEdit");
    mSearchEdit->setPlaceholderText(QStringLiteral("Search"));
    /* 搜索行零垂直增量承诺的上界（§8.16）：一行输入框，24–28 px。 */
    mSearchEdit->setMinimumSize(0, 24);
    mSearchEdit->setMaximumHeight(28);
    {
        /* 占位符颜色走调色板（Qt 5.12+ 的 PlaceholderText 档）：qss 没有这一项，
           默认灰在透明底上读不出来。 */
        QPalette searchPalette = mSearchEdit->palette();
        searchPalette.setColor(QPalette::PlaceholderText, QColor(255, 255, 255, 100));
        mSearchEdit->setPalette(searchPalette);
    }
    /* 排序按钮在搜索行右端（§8.16）：一个按钮同时承担入口与唯一指示，零垂直增量。 */
    mSortButton = new QPushButton(QStringLiteral("SORT"));
    mSortButton->setObjectName("btn_sort");
    mSortButton->setMinimumSize(0, 24);
    mSortButton->setMaximumHeight(28);

    QHBoxLayout *searchRow = new QHBoxLayout();
    searchRow->setContentsMargins(0, 0, 0, 0);
    searchRow->setSpacing(4);
    searchRow->addWidget(mSearchEdit, 1);
    searchRow->addWidget(mSortButton);

    mVBoxLayout[0]->addWidget(mLabel[0]);
    mVBoxLayout[0]->addWidget(mNowPlayingSubtitle);
    mVBoxLayout[0]->addWidget(mNowPlayingTitle);
    mVBoxLayout[0]->addLayout(searchRow);
    mVBoxLayout[0]->addWidget(mListWidget);
    mVBoxLayout[0]->addSpacerItem(vSpacer0);
    mVBoxLayout[0]->addWidget(mAutoSkipCheck);
    mVBoxLayout[0]->addWidget(mHWidget[1]);
    mVBoxLayout[0]->addSpacerItem(vSpacer1);
    mVBoxLayout[0]->setContentsMargins(0, 0, 0, 0);

    mVWidget[0]->setLayout(mVBoxLayout[0]);
}

void MainWindow::setupCenterLayout()
{
    /* H1 layout */
    for (int i = 0; i < 3; i++) {
        mPushButton[i]->setMinimumSize(80, 80);
    }
    QSpacerItem *hSpacer3 = layoutSpacer(40, 80, QSizePolicy::Expanding, QSizePolicy::Expanding);
    QSpacerItem *hSpacer4 = layoutSpacer(40, 80, QSizePolicy::Expanding, QSizePolicy::Expanding);
    mHBoxLayout[1]->addWidget(mPushButton[0]);
    mHBoxLayout[1]->addSpacerItem(hSpacer3);
    mHBoxLayout[1]->addWidget(mPushButton[1]);
    mHBoxLayout[1]->addSpacerItem(hSpacer4);
    mHBoxLayout[1]->addWidget(mPushButton[2]);
    mHBoxLayout[1]->setContentsMargins(0, 0, 0, 0);

    mHWidget[1]->setLayout(mHBoxLayout[1]);

    /* V1 layout */
    QSpacerItem *vSpacer2 = layoutSpacer(320, 40, QSizePolicy::Minimum, QSizePolicy::Maximum);
    QSpacerItem *vSpacer3 = layoutSpacer(320, 20, QSizePolicy::Minimum, QSizePolicy::Maximum);
    QSpacerItem *vSpacer4 = layoutSpacer(320, 30, QSizePolicy::Minimum, QSizePolicy::Maximum);
    /* 歌词区（§8.12）：占原封面位的 320×320 方框，几何与让位前一致——右栏高度
       需求不变，§7 更正六的 `UI-V2` 口径才继续成立。 */
    mLyricsView = new LyricsView();
    mLyricsView->setObjectName("mLyricsView");
    mLyricsView->setMinimumSize(320, 320);
    mLyricsView->setEmpty();
    /* 传输行容器内部为 H2(20) + 间隔 10 + H3(60) = 90；此前的 min/max 80 与内容自相
       矛盾，高度不足时先压掉 H2 的时长标签。改为 90，并让 V2 间距归零（间隔由 spacer 提供）。 */
    mVWidget[2]->setMinimumSize(320, 90);
    mVWidget[2]->setMaximumHeight(90);
    mVBoxLayout[1]->addSpacerItem(vSpacer2);
    mVBoxLayout[1]->addWidget(mLyricsView);
    mVBoxLayout[1]->addSpacerItem(vSpacer3);
    mVBoxLayout[1]->addWidget(mDurationSlider);
    mVBoxLayout[1]->addWidget(mVWidget[2]);
    mVBoxLayout[1]->addSpacerItem(vSpacer4);
    mVBoxLayout[1]->setContentsMargins(0, 0, 0, 0);

    mVWidget[1]->setLayout(mVBoxLayout[1]);
}

void MainWindow::setupRightLayout()
{
    QPalette textPalette;
    /* V2 layout */
    QSpacerItem *vSpacer5 = layoutSpacer(300, 10, QSizePolicy::Minimum, QSizePolicy::Maximum);
    mHWidget[2]->setMinimumSize(320, 20);
    mHWidget[3]->setMinimumSize(320, 60);
    mVBoxLayout[2]->addWidget(mHWidget[2]);
    mVBoxLayout[2]->addSpacerItem(vSpacer5);
    mVBoxLayout[2]->addWidget(mHWidget[3]);
    mVBoxLayout[2]->setContentsMargins(0, 0, 0, 0);
    mVBoxLayout[2]->setSpacing(0);

    mVWidget[2]->setLayout(mVBoxLayout[2]);

    /* H2 layout */
    QFont timeFont;
    timeFont.setPixelSize(10);

    /* Set label text */
    mLabel[0]->setText("SoundBridge");
    mNowPlayingSubtitle->setText("NOW PLAYING");
    mNowPlayingTitle->setText("—");
    mLabel[2]->setText("00:00");
    mLabel[3]->setText("00:00");
    mLabel[2]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    mLabel[3]->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    mLabel[3]->setAlignment(Qt::AlignRight);
    mLabel[2]->setAlignment(Qt::AlignLeft);
    mLabel[2]->setFont(timeFont);
    mLabel[3]->setFont(timeFont);

    textPalette.setColor(QPalette::WindowText, Qt::white);
    mLabel[0]->setPalette(textPalette);
    mLabel[2]->setPalette(textPalette);
    mLabel[3]->setPalette(textPalette);
    mNowPlayingTitle->setPalette(textPalette);
    QPalette subPal = textPalette;
    subPal.setColor(QPalette::WindowText, QColor(255, 255, 255, 160));
    mNowPlayingSubtitle->setPalette(subPal);

    QFont headerFont;
    headerFont.setPixelSize(12);
    headerFont.setWeight(QFont::Medium);
    headerFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.6);
    mLabel[0]->setFont(headerFont);
    mLabel[0]->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    mLabel[0]->setContentsMargins(0, 0, 0, 6);

    QFont nowTitleFont;
    nowTitleFont.setPixelSize(18);
    nowTitleFont.setWeight(QFont::DemiBold);
    mNowPlayingTitle->setFont(nowTitleFont);
    QFont nowSubFont;
    nowSubFont.setPixelSize(10);
    nowSubFont.setWeight(QFont::Medium);
    mNowPlayingSubtitle->setFont(nowSubFont);
    mNowPlayingSubtitle->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    mNowPlayingTitle->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    mNowPlayingSubtitle->setContentsMargins(0, 2, 0, 0);
    mNowPlayingTitle->setContentsMargins(0, 0, 0, 8);

    /* 空列表的状态标识（§8.13 / 地图 #498）：叠在列表视口中央的一行英文短句。
       父取 `viewport()` 而不是列表自身——挂在列表上会盖住滚动条；挂上去也不破拖放，
       `findDnDTarget` 沿 `parentWidget()` 上溯到 `acceptDrops()` 的主窗口（#466）。
       几何交给零边距布局：手工 `setGeometry` 不随 `resizeEvent` 重算，实测见 #500，
       而主窗口没有可复用的 `eventFilter`（零个），走过滤要另写一套视口钩子。
       字号只在**这一处**声明，与 `IDLE` / `NO LYRICS` 同属状态标识档；qss 只写颜色
       —— qss 的 `font-size` 会覆盖 `setFont`，而 `sizeHint()` 量的是代码那一份
       （§7 更正九 / #474）。放在 subtitle 字体设定之后，取的才是最终值。 */
    mEmptyHint = new QLabel(mListWidget->viewport());
    mEmptyHint->setObjectName("mEmptyHint");
    mEmptyHint->setFont(mNowPlayingSubtitle->font());
    mEmptyHint->setAlignment(Qt::AlignCenter);
    mEmptyHint->setWordWrap(false);
    /* 不接管鼠标：既不吃点击，也不影响主窗口接拖放。 */
    mEmptyHint->setAttribute(Qt::WA_TransparentForMouseEvents);
    /* `QLabel` 构造后即为隐藏，这里再显式声明一次：呈现由档位驱动，不靠"默认"，
       且档位 0 的写法是 `setVisible(false)` 而不是只清空文本。 */
    mEmptyHint->setVisible(false);
    {
        QBoxLayout *hintLayout = new QBoxLayout(QBoxLayout::LeftToRight, mListWidget->viewport());
        hintLayout->setContentsMargins(0, 0, 0, 0);
        hintLayout->setSpacing(0);
        hintLayout->addWidget(mEmptyHint, 0, Qt::AlignCenter);
    }

    QFont autoSkipFont = mAutoSkipCheck->font();
    autoSkipFont.setPixelSize(10);
    mAutoSkipCheck->setFont(autoSkipFont);
    mAutoSkipCheck->setChecked(true);
    updatePlaybackModeButton(PlaybackMode::Sequential);

    mHBoxLayout[2]->addWidget(mLabel[2]);
    mHBoxLayout[2]->addWidget(mLabel[3]);

    mHBoxLayout[2]->setContentsMargins(0, 0, 0, 0);
    mHWidget[2]->setLayout(mHBoxLayout[2]);
}

void MainWindow::setupTransportLayout()
{
    /* H3 layout */
    QSpacerItem *hSpacer5 = layoutSpacer(0, 60, QSizePolicy::Minimum, QSizePolicy::Maximum);
    QSpacerItem *hSpacer6 = layoutSpacer(80, 60, QSizePolicy::Maximum, QSizePolicy::Maximum);
    QSpacerItem *hSpacer7 = layoutSpacer(80, 60, QSizePolicy::Maximum, QSizePolicy::Maximum);
    QSpacerItem *hSpacer8 = layoutSpacer(80, 60, QSizePolicy::Maximum, QSizePolicy::Maximum);
    QSpacerItem *hSpacer9 = layoutSpacer(0, 60, QSizePolicy::Minimum, QSizePolicy::Maximum);
    QSpacerItem *hSpacer10 = layoutSpacer(80, 60, QSizePolicy::Maximum, QSizePolicy::Maximum);

    for (int i = 3; i < 7; i++) {
        mPushButton[i]->setMinimumSize(25, 25);
        mPushButton[i]->setMaximumSize(25, 25);
    }

    mHBoxLayout[3]->addSpacerItem(hSpacer5);
    mHBoxLayout[3]->addWidget(mPushButton[3]);
    mHBoxLayout[3]->addSpacerItem(hSpacer6);
    mHBoxLayout[3]->addWidget(mPushButton[4]);
    mHBoxLayout[3]->addSpacerItem(hSpacer7);
    mHBoxLayout[3]->addWidget(mPushButton[5]);
    mHBoxLayout[3]->addSpacerItem(hSpacer8);
    mHBoxLayout[3]->addWidget(mPushButton[6]);
    mHBoxLayout[3]->addSpacerItem(hSpacer10);
    mHBoxLayout[3]->addWidget(mPushButton[7]);
    mHBoxLayout[3]->addSpacerItem(hSpacer9);
    mHBoxLayout[3]->setContentsMargins(0, 0, 0, 0);
    mHBoxLayout[3]->setAlignment(Qt::AlignHCenter);

    mHWidget[3]->setLayout(mHBoxLayout[3]);

    QTimer::singleShot(0, this, [this]() {
        mListWidget->doItemsLayout();
        mListWidget->viewport()->update();
    });
}

void MainWindow::musicLayout()
{
    createMusicWidgets();
    setupRootLayout();
    setupCenterLayout();
    setupRightLayout();
    setupTransportLayout();
}

MainWindow::~MainWindow() { }
void MainWindow::applyWindowPolicy()
{
    setWindowFlags(Qt::Window);
    setWindowTitle("SoundBridge");
    setMinimumSize(960, 540);
    resize(1200, 720);
}

void MainWindow::restoreWindowState()
{
    QSettings settings;
    const QByteArray geometry       = settings.value("window/geometry").toByteArray();
    const bool maximized            = settings.value("window/maximized", false).toBool();
    const bool autoSkipOnError      = settings.value("playback/auto_skip_on_error", true).toBool();
    const PlaybackMode playbackMode = sanitizePlaybackMode(
        settings.value("playback/mode", static_cast<int>(PlaybackMode::Sequential)).toInt());
    settings.setValue("playback/mode", static_cast<int>(playbackMode));
    if (mAutoSkipCheck != nullptr) {
        mAutoSkipCheck->setChecked(autoSkipOnError);
    }
    m_commands->setAutoSkipOnError(autoSkipOnError);
    m_commands->setPlaybackMode(playbackMode);
    updatePlaybackModeButton(playbackMode);

    /* 音量 / 静音（规格 §6.1）：越界钳制并回写修正值，与 playback/mode 的既有先例一致；
       类型错误的脏值按默认值 100 处理，而不是被 toInt() 悄悄读成 0。 */
    bool volumeOk          = false;
    const int storedVolume = settings.value("playback/volume", 100).toInt(&volumeOk);
    // 取值范围的真源在 SDK（Player::setVolume 自己按端点钳制），app 侧这次钳制只负责
    // 修复被外部改坏的存量值，并把修正后的值回写——与 playback/mode 的既有先例一致。
    const int volume = qBound(0, volumeOk ? storedVolume : 100, 100);
    if (volume != storedVolume) {
        settings.setValue("playback/volume", volume);
    }
    const bool muted = settings.value("playback/muted", false).toBool();
    m_commands->setVolume(volume);
    m_commands->setMuted(muted);
    updateVolumeUi();

    /* 收藏集合（规格 §6.1 / §8.4）：空串丢弃。悬挂条目保留，不做启动期 GC。 */
    mFavorites.clear();
    const QStringList favoriteIds = settings.value("library/favorites").toStringList();
    for (const QString &id : favoriteIds) {
        if (!id.isEmpty()) {
            mFavorites.insert(id);
        }
    }
    updateFavoriteButton();

    if (!geometry.isEmpty()) {
        restoreGeometry(geometry);
    } else {
        QScreen *screen = QGuiApplication::primaryScreen();
        if (screen != nullptr) {
            const QRect area = screen->availableGeometry();
            move(area.center() - rect().center());
        }
    }

    if (maximized) {
        setWindowState(windowState() | Qt::WindowMaximized);
    }
}

void MainWindow::persistWindowState()
{
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("window/maximized", isMaximized());
    settings.setValue("playback/auto_skip_on_error", m_commands->autoSkipOnError());
    settings.setValue("playback/mode", static_cast<int>(m_commands->playbackMode()));
    settings.setValue("playback/volume", m_commands->volume());
    settings.setValue("playback/muted", m_commands->muted());
    settings.setValue("library/favorites", favoritesToList(mFavorites));
    /* 曲库根兜底（§8.10）：确认目录时已即时写过，这里只防中途异常丢写；
       默认探测结果永不落盘。 */
    if (mMusicRootFromUser) {
        settings.setValue("library/music_root", mMusicDirectory);
    }
    warnIfSettingsWriteFailed(settings);
}

void MainWindow::persistVolumeState()
{
    QSettings settings;
    settings.setValue("playback/volume", m_commands->volume());
    settings.setValue("playback/muted", m_commands->muted());
    warnIfSettingsWriteFailed(settings);
}

void MainWindow::updateVolumeUi()
{
    const int volume = m_commands->volume();
    const bool muted = m_commands->muted();
    const QString tip = muted ? QStringLiteral("Volume: muted")
                              : QStringLiteral("Volume: %1%").arg(volume);
    if (mPushButton[6] != nullptr) {
        mPushButton[6]->setToolTip(tip);
        mPushButton[6]->setAccessibleDescription(tip);
    }
    if (mVolumePopup != nullptr) {
        mVolumePopup->syncFromState(volume, muted);
    }
}

void MainWindow::updateFavoriteButton()
{
    if (mPushButton[3] == nullptr) {
        return;
    }
    const bool hasTrack  = !mCurrentTrackId.isEmpty();
    const bool favorited = hasTrack && mFavorites.contains(mCurrentTrackId);
    mPushButton[3]->setEnabled(hasTrack);
    mPushButton[3]->setChecked(favorited);
    const QString tip = favorited ? QStringLiteral("Favorited") : QStringLiteral("Favorite");
    mPushButton[3]->setToolTip(tip);
    mPushButton[3]->setAccessibleDescription(tip);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    persistWindowState();
    QMainWindow::closeEvent(event);
}

void MainWindow::btn_play_clicked()
{
    clearFilesIgnoredNotice();
    m_commands->playPause();
}

void MainWindow::btn_next_clicked()
{
    if (stepWithinHits(1)) {
        return;
    }
    m_commands->nextTrack();
    beginSwitchGuard();
}

void MainWindow::btn_previous_clicked()
{
    if (stepWithinHits(-1)) {
        return;
    }
    m_commands->previousTrack();
    beginSwitchGuard();
}

/* 过滤态的显式切歌（§3.8.3，有意非对称）：用户按上/下一首是在**命中集**内推进，
   SDK 的自动推进仍走全体顺序（事后改写会触发「重建 → 切歌 → 重建」的连锁）。
   返回 true = 已由本函数决定（含「边界处不发命令」）；false = 未过滤，走原路径。 */
bool MainWindow::stepWithinHits(int delta)
{
    if (!isFilterActive()) {
        return false;
    }
    const int hits = mVisibleGlobals.size();
    if (hits == 0) {
        return true; /* 无命中：没有可切的目标，零命令 */
    }
    const int cursor = globalToRow(m_commands->currentTrackIndex());
    int targetRow    = -1;
    switch (m_commands->playbackMode()) {
    case PlaybackMode::Sequential:
        /* 命中集边界按模式收束（§3.8.3）：Sequential 停在末尾，不绕回。 */
        targetRow = (cursor < 0) ? (delta > 0 ? 0 : hits - 1) : cursor + delta;
        if (targetRow < 0 || targetRow >= hits) {
            return true;
        }
        break;
    case PlaybackMode::Loop:
        targetRow = (cursor < 0) ? (delta > 0 ? 0 : hits - 1)
                                 : (cursor + delta + hits) % hits;
        break;
    case PlaybackMode::Random: {
        if (hits == 1) {
            targetRow = 0;
            break;
        }
        do {
            targetRow = QRandomGenerator::global()->bounded(hits);
        } while (targetRow == cursor);
        break;
    }
    case PlaybackMode::SingleOnce:
        return true; /* 单曲语义：不前进 */
    case PlaybackMode::SingleLoop:
        targetRow = (cursor >= 0) ? cursor : 0; /* 单曲语义：重播本曲 */
        break;
    }
    /* 与 §3.3 同一条命令链（`selectTrack` 内部即 stop → setCurrentTrack → play），
       传的是**全局下标**，不是行号。 */
    m_commands->selectTrack(mVisibleGlobals.at(targetRow));
    beginSwitchGuard();
    return true;
}

void MainWindow::btn_favorite_clicked()
{
    if (mCurrentTrackId.isEmpty()) {
        return;
    }
    if (mFavorites.contains(mCurrentTrackId)) {
        mFavorites.remove(mCurrentTrackId);
    } else {
        mFavorites.insert(mCurrentTrackId);
    }
    // 收藏低频，且用户预期"点了就存住"，不走去抖（规格 §6.1）。
    QSettings settings;
    settings.setValue("library/favorites", favoritesToList(mFavorites));
    warnIfSettingsWriteFailed(settings);
    updateFavoriteButton();
}

void MainWindow::btn_playMode_clicked()
{
    PlaybackMode nextMode = m_commands->playbackMode();
    switch (nextMode) {
    case PlaybackMode::Sequential:
        nextMode = PlaybackMode::Loop;
        break;
    case PlaybackMode::Loop:
        nextMode = PlaybackMode::Random;
        break;
    case PlaybackMode::Random:
        nextMode = PlaybackMode::SingleOnce;
        break;
    case PlaybackMode::SingleOnce:
        nextMode = PlaybackMode::SingleLoop;
        break;
    case PlaybackMode::SingleLoop:
        nextMode = PlaybackMode::Sequential;
        break;
    }
    m_commands->setPlaybackMode(nextMode);
}

void MainWindow::btn_playList_clicked()
{
    const PlayerViewState &viewState = m_commands->viewState();
    LogPrintf(LogLevel::Debug, kTag, "btn_playList_clicked count=%d visible=%d",
              viewState.playlist.size(), mPlaylistPopup->isVisible() ? 1 : 0);
    if (viewState.playlist.isEmpty()) {
        return;
    }
    if (mPlaylistPopup->isVisible()) {
        mPlaylistPopup->hide();
        return;
    }
    mPlaylistPopup->setTracks(viewState.playlist, viewState.playlistDurationsMs,
                              viewState.playlistDirectories, mMusicDirectory,
                              viewState.currentTrackIndex, -1);
    mPlaylistPopup->popup();
    LogPrintf(LogLevel::Debug, kTag, "panel popup visible=%d size=%dx%d pos=%d,%d",
              mPlaylistPopup->isVisible() ? 1 : 0, mPlaylistPopup->width(),
              mPlaylistPopup->height(), mPlaylistPopup->x(), mPlaylistPopup->y());
}

void MainWindow::btn_volume_clicked()
{
    LogPrintf(LogLevel::Debug, kTag, "btn_volume_clicked visible=%d",
              mVolumePopup->isVisible() ? 1 : 0);
    if (mVolumePopup->isVisible()) {
        mVolumePopup->hide();
        return;
    }
    updateVolumeUi();
    mVolumePopup->popup();
    LogPrintf(LogLevel::Debug, kTag, "volume popup visible=%d size=%dx%d pos=%d,%d",
              mVolumePopup->isVisible() ? 1 : 0, mVolumePopup->width(), mVolumePopup->height(),
              mVolumePopup->x(), mVolumePopup->y());
}

void MainWindow::volumeSliderChanged(int volume)
{
    m_commands->setVolume(volume);
    updateVolumeUi();
    mVolumeSaveTimer->start();
}

void MainWindow::muteToggled(bool muted)
{
    m_commands->setMuted(muted);
    updateVolumeUi();
    // 静音是离散事件，直接写，不等去抖。
    persistVolumeState();
}

void MainWindow::panelTrackActivated(int index)
{
    m_commands->selectTrack(index);
    beginSwitchGuard();
}

void MainWindow::panelTrackRemoveRequested(int index)
{
    clearFilesIgnoredNotice();
    /* 面板 row 恒等于全局下标（面板不参与过滤，§8.15）⇒ 这里不做行号映射。 */
    if (index < 0 || index >= m_commands->trackCount()) {
        return;
    }
    /* 面板落点用全局下标：重建后 `setTracks(preferredRow)` 直接钳到 n-1。 */
    mPendingPanelRow = index;
    m_commands->removeTrack(index);
}

void MainWindow::panelClearPlaylistRequested()
{
    clearFilesIgnoredNotice();
    m_commands->clearPlaylist();
}

void MainWindow::requestRemoveTrack(int row)
{
    clearFilesIgnoredNotice();
    /* 行号来自某次渲染的快照：先过唯一映射（§3.8.1），命令执行时刻列表可能已经变短，
       越界直接丢弃，也不记锚点——否则锚点会劫持之后某次重扫的 currentRow。 */
    const int global = rowToGlobal(row);
    if (global < 0 || global >= m_commands->trackCount()) {
        return;
    }
    /* 先记账再下发：命令返回时 SDK 已把列表改短，渲染帧随之到达，届时按这一行定选中。
       记账口径是**可见行 / 可见条数**——过滤态下删除后命中集重算，条数仍是「恰好少一条」
       （可见口径），落点仍是 `min(可见行, n-1)`。命令被丢弃或期间发生重扫都让锚点作废。 */
    const int visibleCount = mListWidget->count();
    mPendingSelectRow      = row;
    mPendingSelectCount    = (visibleCount > 0 ? visibleCount : m_commands->trackCount()) - 1;
    /* 面板（若开着）按**全局**下标落点：两个视图的坐标在过滤态下不同，不能共用一个值。 */
    mPendingPanelRow       = global;
    m_commands->removeTrack(global);
}

/* 面板重排（§8.14）：对象是面板 currentRow，也就是全局下标（面板不参与过滤）。
   越界与 from == to 直接丢弃，不记落点——与删除同一条纪律：锚点只由真正下发的命令产生。 */
void MainWindow::panelTrackMoveRequested(int from, int to)
{
    clearFilesIgnoredNotice();
    if (from < 0 || to < 0 || from == to || from >= m_commands->trackCount()
        || to >= m_commands->trackCount()) {
        return;
    }
    /* 消费一次、不设条数守卫：重排条数不变，删除那套「恰好少一条」在这里恒真。
       落点只喂面板；主列表光标不跟着跳（不是从主列表发起的编辑）。 */
    mPendingPanelRow = to;
    m_commands->moveTrack(from, to);
}

/* 切歌等待守卫（#289）：从命令提交起计时，超过 150 ms 未收到换曲结果才上屏。
   被新命令取代 = 重启计时（已上屏的 SWITCHING 保留——仍在切歌中）。 */
void MainWindow::beginSwitchGuard()
{
    clearFilesIgnoredNotice();
    mSwitchFromIndex = m_commands->currentTrackIndex();
    mSwitchGuardTimer->start();
}

void MainWindow::clearSwitchGuard()
{
    mSwitchGuardTimer->stop();
    mSwitchingActive = false;
}

void MainWindow::switchGuardTimeout()
{
    /* 等待期 PlayerState 保持原值（SDK 契约，ADR 0020）：不会出现状态回调帮我们
       收尾，只能靠本计时器上屏。直接改 label——后续渲染帧由 mSwitchingActive
       叠加保持同一文案。 */
    mSwitchingActive = true;
    mNowPlayingSubtitle->setText(QStringLiteral("SWITCHING"));
}

void MainWindow::playerTrackSwitchSettled()
{
    /* TC 反映（含同曲重播）：撤回，随后的状态渲染帧恢复 subtitle。 */
    clearSwitchGuard();
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    /* 搜索框的 Esc（§8.15）：`QLineEdit` 不处理 Esc，事件自然上抛到这里——与 §8.9 的
       `Delete` 同一管道，不注册 `QShortcut`（那依赖窗口激活，offscreen 判据会退化）。
       只在搜索框持焦点且查询非空时拦截；清空即走 `textChanged` → `applyFilter` 全量重建。 */
    if (event->key() == Qt::Key_Escape && mSearchEdit != nullptr
        && QApplication::focusWidget() == mSearchEdit && !mSearchEdit->text().isEmpty()) {
        mSearchEdit->clear();
        event->accept();
        return;
    }

    /* 主列表的 Delete（§8.9）：`QListWidget` 默认不处理该键，事件自然上抛到这里。
       不用 `QShortcut`——它依赖窗口激活，offscreen 下判据会退化成「测快捷键有没有注册」。

       只有焦点在主列表（或其 viewport）时才生效：§8.9 的「作用视图」只有两处列表，
       焦点在播放键 / 复选框 / 进度条上时按 Delete 不该删掉一条曲目。 */
    if (event->key() == Qt::Key_Delete) {
        QWidget *focused     = QApplication::focusWidget();
        const bool listFocus = mListWidget != nullptr
            && (focused == mListWidget || focused == mListWidget->viewport());
        if (!listFocus) {
            QMainWindow::keyPressEvent(event);
            return;
        }
        const int row = mListWidget->currentRow();
        if (row >= 0) {
            requestRemoveTrack(row);
        }
        event->accept();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::listItemClicked(QListWidgetItem *item)
{
    /* 行号 → 全局下标（§3.8.1 的唯一映射）：过滤态下两者不同。 */
    const int row           = mListWidget->row(item);
    const int clickedIndex  = rowToGlobal(row);
    if (clickedIndex < 0) {
        return;
    }
    int selectedCount      = 0;
    if (mListWidget && mListWidget->selectionModel()) {
        selectedCount = mListWidget->selectionModel()->selectedIndexes().size();
    }
    LogPrintf(LogLevel::Debug, kTag, "thread listItemClicked cur=%p ui=%p",
              QThread::currentThread(), qApp ? qApp->thread() : nullptr);
    LogPrintf(LogLevel::Debug, kTag,
              "listItemClicked idx=%d playing=%d selectedCount=%d itemSelected=%d itemPlaying=%d",
              clickedIndex, m_commands->currentTrackIndex(), selectedCount,
              item ? item->isSelected() : -1, item ? item->data(kRolePlaying).toBool() : -1);
    m_commands->selectTrack(clickedIndex);
    beginSwitchGuard();
}

void MainWindow::durationSliderReleased()
{
    /* Seek playback to slider position */
    LogPrintf(LogLevel::Debug, kTag, "durationSliderReleased: %d", mDurationSlider->value());
    m_commands->seekSeconds(mDurationSlider->value());
}

void MainWindow::autoSkipToggled(bool checked)
{
    m_commands->setAutoSkipOnError(checked);
}

void MainWindow::scanSongs()
{
    scanLibraryRoot(mMusicDirectory);
}

void MainWindow::scanLibraryRoot(const QString &root)
{
    /* 空根守卫（§4.4 硬要求）：安装态没有曲库根时，这里必须直接返回。
       缺了它 QDir("").absolutePath() 会落到**进程工作目录**且 exists() 为真——
       安装态首次启动就会去扫 cwd，判据是「安装态下 addMusicDirectory 零调用」。
       静默返回也是语义的一部分：根为空是正常状态，不扫描、不告警、不弹窗。 */
    if (root.isEmpty()) {
        /* 根为空 ⇒ 档 1，正是本节要说明的那一档；守卫早退前也要定一次档。 */
        updateEmptyHint();
        return;
    }
    QDir dir(root);
    QDir libraryDir(dir.absolutePath());
    /* 快照（§8.13）：这里算一次就固定，渲染帧不再 I/O。目录被外部删除后须重扫才
       落到档 2——与 §8.10 的「换根 / 重扫」语义一致，不新增刷新点。 */
    mRootState = libraryDir.exists();
    if (mRootState) {
        m_commands->addMusicDirectory(libraryDir.absolutePath().toUtf8().constData());
    } else {
        LogMessage(LogLevel::Warning, kTag, "dir not exist");
        LogPrintf(LogLevel::Warning, kTag, "dir is %s", root.toUtf8().constData());
    }
    updateEmptyHint();
}

void MainWindow::updateEmptyHint()
{
    /* 三态定档（§8.13）。判定输入只有两项配置层事实：`mMusicDirectory` 与扫描快照
       `mRootState` —— 不判「扫描是否结束」（没有完成信号：被剔除汇总 `onMusicPlayListError`
       只在有文件被剔除时触发；零结果扫描也只在**列表为空**时才零回调，列表非空时会发
       一帧且与其它触发同形、不可判别，依据见 §8.13 注记），也不判「目录里有没有
       可播放音频」（那是数据态，一律沉默）。 */

    /* 档位只在**列表零行**时成立：这是 §8.13 能力边界的首句。列表非空时叠文案会
       盖在行上，而且档 1 完全可能与满列表共存——`Open files` 与拖入都不写
       `mMusicDirectory`，用户完全可以「没配曲库根但有 20 首」。 */
    int tier = 0;
    if (mListWidget->count() == 0) {
        if (mMusicDirectory.isEmpty()) {
            tier = 1;
        } else if (!mRootState) {
            tier = 2;
        } else if (isFilterActive() && !mRenderedPlaylist.isEmpty()) {
            /* 全量非空、命中为空 ⇒ `NO MATCHES`（§8.15 三行真值表）。全量为空时写它是
               假陈述——没有可匹配的对象，与 #499「空态只陈述配置事实」同一条纪律。 */
            tier = 3;
        }
    }
    /* 只在档位变化时写：位置帧逐帧重写会平白带出一次 update（§8.13「呈现」）。
       `isVisible()` 在有祖先隐藏时恒假，不能拿来当"已写过"的标志，故用档位快照。 */
    if (tier == mEmptyHintTier) {
        return;
    }
    mEmptyHintTier = tier;
    switch (tier) {
    case 1:
        mEmptyHint->setText(QStringLiteral("NO LIBRARY FOLDER"));
        break;
    case 2:
        mEmptyHint->setText(QStringLiteral("LIBRARY FOLDER MISSING"));
        break;
    case 3:
        mEmptyHint->setText(QStringLiteral("NO MATCHES"));
        break;
    default:
        mEmptyHint->setText(QString());
        break;
    }
    mEmptyHint->setVisible(tier != 0);
}

/* —— 列表过滤（§8.15 / §3.8）：唯一映射 + 唯一重建入口 —— */

QVector<int> MainWindow::computeVisibleGlobals(const QStringList &playlist,
                                               const QString &query) const
{
    /* 匹配只认 `name`、子串、大小写不敏感（§3.8.2）。不复用 `id` 的 Windows 折叠：
       那是平台条件行为，同一查询会在两端命中不同集合。空 / 纯空白 = 不过滤。 */
    const QString needle = query.trimmed();
    QVector<int> visible;
    visible.reserve(playlist.size());
    for (int i = 0; i < playlist.size(); ++i) {
        if (needle.isEmpty() || playlist.at(i).contains(needle, Qt::CaseInsensitive)) {
            visible.append(i);
        }
    }
    return visible;
}

bool MainWindow::isFilterActive() const
{
    return mSearchEdit != nullptr && !mSearchEdit->text().trimmed().isEmpty();
}

int MainWindow::rowToGlobal(int row) const
{
    if (row < 0 || row >= mVisibleGlobals.size()) {
        return -1;
    }
    return mVisibleGlobals.at(row);
}

int MainWindow::globalToRow(int global) const
{
    if (global < 0 || global >= mGlobalRows.size()) {
        return -1;
    }
    return mGlobalRows.at(global);
}

void MainWindow::rebuildRows(const PlayerViewState &viewState)
{
    /* 单一重建入口：一次算好命中集与反查表，之后所有路径只读这两张表。 */
    mVisibleGlobals = computeVisibleGlobals(
        viewState.playlist, mSearchEdit != nullptr ? mSearchEdit->text() : QString());
    mGlobalRows.fill(-1, viewState.playlist.size());
    for (int row = 0; row < mVisibleGlobals.size(); ++row) {
        mGlobalRows[mVisibleGlobals.at(row)] = row;
    }

    mListWidget->clear();
    for (int row = 0; row < mVisibleGlobals.size(); ++row) {
        const int global    = mVisibleGlobals.at(row);
        const QString &name = viewState.playlist.at(global);
        QListWidgetItem *playlistItem = new QListWidgetItem(name, mListWidget);
        /* 行内时长（§3.1 注记 / §3.7）：与 playlist 同序的快照，缺项按 0 = 未知，
           委托据此渲染 `--:--`；位置帧不重写本角色（`UI-S12`）。 */
        playlistItem->setData(listrow::kRoleDuration,
                              viewState.playlistDurationsMs.value(global, 0));
        /* 长名与同名出口（§3.1 注记）：组装收敛到 listrow::composeToolTip——
           第一行条目文本原文、第二行时长、第三行相对曲库根的目录（空则两行）。 */
        playlistItem->setToolTip(listrow::composeToolTip(
            name, viewState.playlistDurationsMs.value(global, 0),
            listrow::relativeDirectory(viewState.playlistDirectories.value(global), mMusicDirectory)));
        LogPrintf(LogLevel::Debug, kTag, "onPlaylist: row=%d global=%d %s", row, global,
                  name.toUtf8().constData());
    }
    /* 快照取**全量**：`playlistChanged` 判的是 SDK 列表，不是命中集——过滤变化不能
       伪装成列表变化，否则面板 / 空态会跟着误判。 */
    mRenderedPlaylist    = viewState.playlist;
    mRenderedDirectories = viewState.playlistDirectories;
}

void MainWindow::applyPlayingAndSelection(int index, const QString &title, bool center)
{
    for (int i = 0; i < mListWidget->count(); ++i) {
        QListWidgetItem *item = mListWidget->item(i);
        if (item != nullptr) {
            item->setData(kRolePlaying, false);
        }
    }
    if (mListWidget->selectionModel() != nullptr) {
        mListWidget->selectionModel()->clearSelection();
    }
    /* 行号只经 `globalToRow`：返回 -1（当前曲目不在命中集）⇒ 整列不写、不代选。 */
    const int row = globalToRow(index);
    if (row >= 0) {
        QListWidgetItem *item = mListWidget->item(row);
        if (item != nullptr) {
            item->setData(kRolePlaying, true);
            mListWidget->setCurrentItem(item);
            item->setSelected(true);
            if (center) {
                mListWidget->scrollToItem(item, QAbstractItemView::PositionAtCenter);
            }
            mNowPlayingTitle->setText(title);
        }
        mListWidget->setCurrentRow(row, QItemSelectionModel::ClearAndSelect);
    }
    mRenderedTrackIndex = index;
}

void MainWindow::applyFilter()
{
    if (mListWidget == nullptr) {
        return;
    }
    /* 键入 / 清空 / 重建后重投全走这里：读 `text()`（不缓存查询），全量重建，不防抖
       （千条 2.44 ms / 固定 1 帧，§8.15）。 */
    const PlayerViewState &viewState = m_commands->viewState();
    mListWidget->setUpdatesEnabled(false);
    rebuildRows(viewState);
    applyPlayingAndSelection(viewState.currentTrackIndex, viewState.title, true);
    mListWidget->setUpdatesEnabled(true);
    mListWidget->doItemsLayout();
    mListWidget->viewport()->update();
    updateEmptyHint();
}

void MainWindow::searchTextChanged(const QString &text)
{
    Q_UNUSED(text);
    applyFilter();
}

void MainWindow::updateSortButton()
{
    if (mSortButton == nullptr) {
        return;
    }
    switch (mSortState) {
    case SortState::None:
        mSortButton->setText(QStringLiteral("SORT"));
        break;
    case SortState::Ascending:
        mSortButton->setText(QStringLiteral("SORT ASC"));
        break;
    case SortState::Descending:
        mSortButton->setText(QStringLiteral("SORT DESC"));
        break;
    }
}

/* 整序一次（§8.16 / §3.8.5）：键只有 `name`，比较器 = `toCaseFolded()` 后的码点序。
   否决 `localeAwareCompare`（判定值随系统 locale 变）；同键不追加大小写 tiebreak；
   降序在比较器层取反、**不得** `reverse()` 升序结果（那会把同键组内部序一起翻掉）。
   计算留在 app，SDK 只收「现有下标的排列」。 */
void MainWindow::btn_sort_clicked()
{
    const PlayerViewState &viewState = m_commands->viewState();
    const int count                  = viewState.playlist.size();
    /* 只对「已渲染的全量」排序：列表仍在变化（命令在途）时不下发，避免排列长度失配。 */
    if (count < 2 || m_commands->trackCount() != count) {
        return;
    }
    const bool descending = (mSortState == SortState::Ascending);

    QVector<QString> folded;
    folded.reserve(count);
    for (int i = 0; i < count; ++i) {
        folded.append(viewState.playlist.at(i).toCaseFolded());
    }

    std::vector<int> order(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
        order[static_cast<size_t>(i)] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&folded, descending](int a, int b) {
        const int cmp = QString::compare(folded.at(a), folded.at(b), Qt::CaseSensitive);
        if (cmp == 0) {
            return false; /* 同键：稳定排序保持入列序，两个方向都是 */
        }
        return descending ? (cmp > 0) : (cmp < 0);
    });

    mSortState = descending ? SortState::Descending : SortState::Ascending;
    updateSortButton();
    m_commands->setPlaylistOrder(order);
}

QString MainWindow::resolveMusicRoot(const QString &injected) const
{
    /* 规格 §8.10 三级：注入 > `library/music_root` > 默认探测。默认探测结果不写键
       ——否则 portable 包首次运行就把「包旁的 music」固化成用户设置。 */
    if (!injected.isEmpty()) {
        return injected;
    }
    QSettings settings;
    const QString stored = settings.value("library/music_root").toString();
    if (!stored.isEmpty()) {
        return stored;
    }
    /* 安装态不做默认探测（§4.4）：没有 `library/music_root` 就是空根，交给
       `scanLibraryRoot()` 的空根守卫静默丢弃。探测 `<exe>/music` 与
       `<exe>/../../music` 只对便携态有意义——便携包自带 `music/README.txt` 占位，
       而安装目录里的 `music/` 属于用户数据，不该被当成默认曲库。 */
    if (!sb_app::isPortableRuntime()) {
        return QString();
    }
    const QString appDir    = QCoreApplication::applicationDirPath();
    const QString besideExe = appDir + "/music";
    if (QDir(besideExe).exists()) {
        return besideExe;
    }
    return appDir + "/../../music";
}

void MainWindow::restartLibraryScan(const QString &root)
{
    if (root.isEmpty()) {
        return;
    }
    if (m_commands->trackCount() == 0) {
        /* 空列表的清空是幂等丢弃、不发列表帧——链式等待会永久挂起（§8.10）。 */
        scanLibraryRoot(root);
        return;
    }
    /* `clearPlaylistSync` 内置 `cancelScan()`（ADR 0021 决策 6「清空胜」）：先清后扫与
       先扫后清都会被取消，只能等清空的空帧到达后再提交扫描（renderPlayerViewState 消费）。 */
    mPendingLibraryScan = root;
    m_commands->clearPlaylist();
}

void MainWindow::clearFilesIgnoredNotice()
{
    mFilesIgnoredActive = false;
    mFilesIgnoredText.clear();
}

void MainWindow::showPinnedNotice(const QString &text)
{
    /* 常驻覆盖：写字段 + 立即上屏，后续渲染帧按优先级继续显示它（§5.2 注记 2）。 */
    mFilesIgnoredText   = text;
    mFilesIgnoredActive = true;
    mNowPlayingSubtitle->setText(text);
}

void MainWindow::btn_add_clicked()
{
    LogPrintf(LogLevel::Debug, kTag, "btn_add_clicked visible=%d",
              mAddPopup->isVisible() ? 1 : 0);
    if (mAddPopup->isVisible()) {
        mAddPopup->hide();
        return;
    }
    mAddPopup->popup();
}

void MainWindow::requestOpenFiles()
{
    clearFilesIgnoredNotice();
    QStringList paths;
    if (mSelectFiles) {
        paths = mSelectFiles();
    } else {
        paths = QFileDialog::getOpenFileNames(this, "Open files", mMusicDirectory,
                                              audioFileFilter());
    }
    /* 按返回顺序逐个下发（§8.10）；取消/空返回零命令。UI 侧不去重、不预过滤：
       对话框已按注册扩展名过滤，手输路径交 SDK sniff。 */
    for (const QString &path : paths) {
        if (!path.isEmpty()) {
            m_commands->addTrack(path.toUtf8().constData());
        }
    }
}

void MainWindow::requestSetLibraryFolder()
{
    clearFilesIgnoredNotice();
    QString directory;
    if (mSelectDirectory) {
        directory = mSelectDirectory();
    } else {
        directory = QFileDialog::getExistingDirectory(this, "Set library folder",
                                                      mMusicDirectory);
    }
    if (directory.isEmpty()) {
        return; /* 取消：零命令、零可见变化（§8.10）。 */
    }
    mMusicDirectory    = directory;
    mMusicRootFromUser = true;
    QSettings settings;
    settings.setValue("library/music_root", directory);
    warnIfSettingsWriteFailed(settings);
    restartLibraryScan(directory);
}

void MainWindow::requestRescanLibrary()
{
    clearFilesIgnoredNotice();
    if (mMusicDirectory.isEmpty()) {
        LogPrintf(LogLevel::Warning, kTag, "rescan without library root");
        return;
    }
    restartLibraryScan(mMusicDirectory);
}

void MainWindow::requestOpenUrl()
{
    mUrlPopup->popup();
}

void MainWindow::submitOpenUrl(const QString &url)
{
    /* 浮层已由 UrlPopup 关闭（三种终态都关，§8.11）；这里只决定命令与文案。 */
    if (url.isEmpty()) {
        /* 空/全空白等同 CANCEL：零命令，也不清常驻档（不是一次命令）。 */
        return;
    }
    /* 非空提交是显式用户命令：常驻档到此为止（§5.2 注记 2 的寿命规则）。 */
    clearFilesIgnoredNotice();
    switch (classifyHttpUrl(url)) {
    case UrlVerdict::NotHttp:
        showPinnedNotice(QStringLiteral("ONLY HTTP:// URLS ARE SUPPORTED"));
        return;
    case UrlVerdict::Dash:
        showPinnedNotice(QStringLiteral("DASH IS NOT SUPPORTED"));
        return;
    case UrlVerdict::Allowed:
        m_commands->addTrack(url.toUtf8().constData());
        return;
    }
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    /* file:// 与放行范围内的 http://（§8.10 注记）；其它 MIME 或任一越界 URL 在
       进入即拒绝，系统给禁止光标。 */
    if (hasOnlyDroppableUrls(event->mimeData())) {
        event->acceptProposedAction();
        return;
    }
    event->ignore();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    if (!hasOnlyDroppableUrls(event->mimeData())) {
        event->ignore();
        return;
    }
    /* 拖入是显式用户命令：旧常驻档（剔除汇总 / URL 预检拒绝）到此为止（§5.2 注记 2）。 */
    clearFilesIgnoredNotice();

    QStringList files;
    QStringList directories;
    QStringList urls;
    int ignored = 0;
    for (const QUrl &url : event->mimeData()->urls()) {
        if (!url.isLocalFile()) {
            /* 放行范围已由谓词保证（http:// 且非 .mpd）；不做扩展名白名单（§8.11 代价 3）。 */
            urls.push_back(url.toString());
            continue;
        }
        const QString path = url.toLocalFile();
        const QFileInfo info(path);
        if (info.isDir()) {
            directories.push_back(path);
        } else if (info.isFile() && isSupportedAudioPath(path)) {
            files.push_back(path);
        } else {
            /* 未注册扩展名，或既非文件也非目录（路径已失效）。 */
            ++ignored;
        }
    }

    event->acceptProposedAction();
    /* 顺序固定先文件、再目录、最后 URL（§8.10 注记）；目录内容不预筛，交 SDK 扫描白名单。 */
    for (const QString &path : files) {
        m_commands->addTrack(path.toUtf8().constData());
    }
    for (const QString &path : directories) {
        m_commands->addMusicDirectory(path.toUtf8().constData());
    }
    for (const QString &url : urls) {
        m_commands->addTrack(url.toUtf8().constData());
    }
    if (ignored > 0) {
        showPinnedNotice(QString("%1 FILES IGNORED - UNSUPPORTED FORMAT").arg(ignored));
    }
}

void MainWindow::mediaPlayerInit(PlayerCommandPort *injectedPort)
{
    mAppDir = QCoreApplication::applicationDirPath().toStdString();
#ifdef _WIN32
    mLogDir = mAppDir + "/log";
#else
#define TONAME1(x) #x
#define TONAME(x)  TONAME1(x)
    mLogDir  = "/var/log/";
    mLogDir += TONAME(EXE_NAME);
#endif // _WIN32

    if (injectedPort != nullptr) {
        /* 注入路径（ADR 0016）：不建 Player、不拉起 SDL、不建日志目录。
           信号源由构造函数按 AppUiPorts::playerSignals 回填。 */
        m_commands = injectedPort;
        return;
    }

    QDir dir(mLogDir.c_str());
    if (!dir.exists())
        dir.mkdir(mLogDir.c_str());

    PlayerConfig config;
    config.logDirectory    = mLogDir;
    config.autoSkipOnError = true;
    mController.reset(new PlayerController(config));
    m_commands     = mController.get();
    m_signalSource = mController.get();
    updatePlaybackModeButton(m_commands->playbackMode());
}

void MainWindow::applyViewStateChrome(const PlayerViewState &viewState, PlayerState state,
                                       PlaybackMode mode, int index)
{
    LogPrintf(LogLevel::Debug, kTag, "thread renderPlayerViewState cur=%p ui=%p",
              QThread::currentThread(), qApp ? qApp->thread() : nullptr);
    LogPrintf(LogLevel::Debug, kTag, "render state=%d playing=%d", static_cast<int>(state), index);

    switch (state) {
    case PlayerState::Stopped:
        mPushButton[1]->setChecked(false);
        break;
    case PlayerState::Playing:
        mPushButton[1]->setChecked(true);
        break;
    case PlayerState::Paused:
        mPushButton[1]->setChecked(false);
        break;
    }

    updatePlaybackModeButton(mode);
    if (mAutoSkipCheck != nullptr && mAutoSkipCheck->isChecked() != viewState.autoSkipOnError) {
        mAutoSkipCheck->blockSignals(true);
        mAutoSkipCheck->setChecked(viewState.autoSkipOnError);
        mAutoSkipCheck->blockSignals(false);
    }

    /* 切歌等待的撤回判定（#289）：列表清空 / 无当前曲目（清空不产生 TC）。
       TC 反映走 trackSwitchSettled 信号（同曲重播也撤回，帧推断做不到）。 */
    if ((mSwitchGuardTimer->isActive() || mSwitchingActive)
        && (viewState.playlist.isEmpty() || viewState.currentTrackIndex < 0)) {
        clearSwitchGuard();
    }
    /* 换根/重扫的链式第二步（§8.10）：清空的空帧到达后才提交扫描（ADR 0021 决策 6）。 */
    if (!mPendingLibraryScan.isEmpty() && viewState.playlist.isEmpty()) {
        const QString root = mPendingLibraryScan;
        mPendingLibraryScan.clear();
        scanLibraryRoot(root);
    }
    /* subtitle 上屏：切换中优先于已到达的状态文案。错误到达时 handlePlayerError
       先撤回守卫，本处自然回落到错误文案（错误优先于一切已到达的结果）。 */
    /* 剔除汇总档（§5.2 注记 2）优先于状态文案、低于 SWITCHING；保留到下一次显式
       用户命令或新错误——否则随后到达的渲染帧会立刻把它覆盖掉（§9.3 步骤 25）。 */
    mNowPlayingSubtitle->setText(mSwitchingActive
                                     ? QStringLiteral("SWITCHING")
                                     : (mFilesIgnoredActive ? mFilesIgnoredText
                                                            : viewState.subtitle));

    /* 收藏态（§8.4）：键来自 TrackInfo::id；切曲瞬间允许一帧残留，下一次渲染校正。 */
    mCurrentTrackId.clear();
    if (index >= 0 && index < viewState.trackIds.size()) {
        mCurrentTrackId = viewState.trackIds.at(index);
    }
    updateFavoriteButton();
    if (mRenderedTrackIndex != index) {
        // 身份键链路的现场读数（SDK deriveMusicId → TrackInfo::id → viewState.trackIds）。
        // 空键显式写 `(none)`：首帧（列表尚未到达）与「派生失败」是两件事，别混在同一个
        // `track key= index=` 的空格后面。
        const QByteArray key
            = mCurrentTrackId.isEmpty() ? QByteArrayLiteral("(none)") : mCurrentTrackId.toUtf8();
        LogPrintf(LogLevel::Debug, kTag, "track key=%s index=%d", key.constData(), index);
    }

    /* 歌词跟随（§8.12）：身份键与位置都取自本帧状态——不新开位置通道，
       `positionMs` 仍是唯一时间源（ADR 0012 单向口径）。 */
    updateLyrics(mCurrentTrackId, viewState.positionMs, viewState.embeddedLyrics);

    /* 列表为空时面板没有内容可显示，按钮直接禁用（§8.6）。 */
    if (mPushButton[5] != nullptr) {
        mPushButton[5]->setEnabled(!viewState.playlist.isEmpty());
    }
    /* 排序按钮可用态在既有渲染帧里重算，不新开重算点（§8.16）：单条 / 空列表都禁用
       ——单条排序是恒等排列，SDK 会静默丢弃。 */
    if (mSortButton != nullptr) {
        /* 列表被整体替换后顺序主张作废（§8.16 注 / #548）：空帧到达即把指示写回
           `SORT`。§8.10 的换根 / 重扫链必经空帧（「等空帧再扫」是既有机制），逐条
           删到空同样经过 —— 复位点因此不需要新钩子。此时列表若重新填满，顺序**就是**
           扫描序，保持 `SORT ASC` / `SORT DESC` 才是假陈述。 */
        if (viewState.playlist.isEmpty() && mSortState != SortState::None) {
            mSortState = SortState::None;
            updateSortButton();
        }
        mSortButton->setEnabled(viewState.playlist.size() >= 2);
    }

    /* 空列表不变量（§8.9）：只禁用按钮会留下一个空面板，必须顺手关掉。 */
    if (mPlaylistPopup != nullptr && viewState.playlist.isEmpty()
        && mPlaylistPopup->isVisible()) {
        mPlaylistPopup->hide();
    }
}

void MainWindow::applyViewStateList(const PlayerViewState &viewState, int index)
{
    const bool playlistChanged = (mRenderedPlaylist != viewState.playlist)
                                 || (mRenderedDirectories != viewState.playlistDirectories);
    const bool trackChanged    = (mRenderedTrackIndex != index);
    /* 重排落点（§8.14）：条数不变 ⇒ 不设条数守卫，消费一次即清零；**只喂面板**。 */
    int panelMoveRow = -1;
    if (playlistChanged) {
        /* 重建只写「命中集」（§8.15）：过滤态下 `mVisibleGlobals` 是唯一的行号真源。 */
        mListWidget->setUpdatesEnabled(false);
        rebuildRows(viewState);
    }

    if (playlistChanged || trackChanged) {
        applyPlayingAndSelection(index, viewState.title, trackChanged);

        /* 列表编辑后的选中落点（§8.9）：只有「删完那一帧」按 min(删掉的行号, n-1)，
           其余刷新仍按播放行。播放标记与加粗不受影响——它们由 kRolePlaying 与播放
           下标决定，与 currentRow 解耦，连删才不会退化成「删当前播放行」。 */
        if (playlistChanged && mPendingSelectRow >= 0) {
            const int pendingRow = mPendingSelectRow;
            const int expected   = mPendingSelectCount;
            mPendingSelectRow   = -1;
            mPendingSelectCount = -1;
            /* 条数不是「恰好少一条」⇒ 这次重建不是本命令的结果（命令被丢弃或期间重扫），
               不做落点，避免选中跳到与编辑无关的行。 */
            if (mListWidget->count() == expected) {
                if (pendingRow >= 0 && mListWidget->count() > 0) {
                    mListWidget->setCurrentRow(qMin(pendingRow, mListWidget->count() - 1),
                                               QItemSelectionModel::ClearAndSelect);
                }
            }
        }

        /* 面板落点（§8.9 / §8.14）：重排与面板内删除共用，值已是全局下标；
           重排不做条数守卫（条数恒不变），删除的守卫在主列表那一支。主列表光标不动。 */
        if (playlistChanged && mPendingPanelRow >= 0) {
            panelMoveRow     = mPendingPanelRow;
            mPendingPanelRow = -1;
        }
    }

    if (playlistChanged) {
        mListWidget->setUpdatesEnabled(true);
        mListWidget->doItemsLayout();
        mListWidget->viewport()->update();
        /* 条数只在列表帧变 ⇒ 空态档位只在这里重算（§8.13）。位置帧零写入，
           #427 的位置帧预算（17.7–20.5 µs）不受影响。 */
        updateEmptyHint();
    } else if (trackChanged) {
        mListWidget->viewport()->update();
    }

    /* 面板可见时跟随（§8.6）：重建走全量、仅换曲走高亮 + 居中。
       删完那一帧把同一个落点交给面板，连删才删的是邻居而不是播放行（§8.9）。 */
    if (mPlaylistPopup != nullptr && mPlaylistPopup->isVisible()) {
        if (playlistChanged) {
            /* 面板只吃**面板口径**的落点（全局下标，列表编辑命令那一帧才有值）；
               主列表那个落点是可见行，两个坐标系不能混用。 */
            mPlaylistPopup->setTracks(viewState.playlist, viewState.playlistDurationsMs,
                                      viewState.playlistDirectories, mMusicDirectory, index,
                                      panelMoveRow);
        } else if (trackChanged) {
            mPlaylistPopup->updateCurrentIndex(index);
        }
    }

    if (viewState.playlist.isEmpty() || index < 0 || index >= mListWidget->count()) {
        mNowPlayingTitle->setText(viewState.title);
    }
}

void MainWindow::renderPlayerViewState(PlayerViewState viewState)
{
    const PlayerState state = static_cast<PlayerState>(viewState.playerState);
    const PlaybackMode mode = static_cast<PlaybackMode>(viewState.playbackMode);
    const int index         = viewState.currentTrackIndex;

    applyViewStateChrome(viewState, state, mode, index);
    applyViewStateList(viewState, index);
    const qulonglong durationMs = viewState.durationMs;
    mDurationSlider->setRange(0, durationMs / 1000);
    mLabel[3]->setText(viewState.formattedDuration);

    const qulonglong positionMs = viewState.positionMs;
    if (!mDurationSlider->isSliderDown()) {
        mDurationSlider->setValue(positionMs / 1000);
    }
    mLabel[2]->setText(viewState.formattedPosition);
}

/* 歌词跟随（§8.12）。身份键或内嵌原文任一变化才重载：位置帧只推当前行，不重复枚举目录。
   切歌时的「清空 + 重载」都在本函数内完成，调用点在渲染尾部，故列表标记与歌词
   同帧更新，不出现「先空白再出词」的中间帧。两源优先级：同目录 `.lrc` 优先，
   内嵌文本歌词兜底，不合并（§8.12 / #659）。 */
void MainWindow::updateLyrics(const QString &trackId, qulonglong positionMs,
                              const QString &embeddedLyrics)
{
    if (mLyricsView == nullptr) {
        return;
    }

    if (trackId != mLyricsTrackId || embeddedLyrics != mLyricsEmbedded) {
        mLyricsTrackId = trackId;
        mLyricsEmbedded = embeddedLyrics;
        if (trackId.isEmpty()) {
            /* 无当前曲目：沉默口径，不显示占位文案（§8.12 / §2.5）。 */
            mLyricsView->setEmpty();
            return;
        }

        const QString path = locateLrcFile(trackId);
        QString content;
        if (!path.isEmpty()) {
            QFile file(path);
            if (file.open(QIODevice::ReadOnly)) {
                content = QString::fromUtf8(file.readAll());
                /* 剥 BOM：LRC 编辑器常写 UTF-8 BOM，留着会让首个 `[` 前多一个字符，
                   第一行时间标签静默失配。 */
                if (content.startsWith(QChar(0xFEFF))) {
                    content.remove(0, 1);
                }
            } else {
                LogPrintf(LogLevel::Warning, kTag, "lyrics open failed path=%s",
                          path.toUtf8().constData());
            }
        }

        Lyrics lyrics = parseLrc(content);
        QString sourcePath = path;
        if (lyrics.isEmpty() && !embeddedLyrics.isEmpty()) {
            /* `.lrc` 缺失 / 打开失败 / 零可读行时回退内嵌文本歌词（§8.12 / #659）。
               内嵌命中时日志 `path=` 记为空，表示来源非文件。 */
            lyrics = parseLrc(embeddedLyrics);
            sourcePath.clear();
        }
        if (lyrics.isEmpty()) {
            /* 两源皆无（定位失败 / 打不开 / 空文件 / 零可读行 / 无内嵌或内嵌零可读行）
               统一落「无歌词」：错误只说这一件事，不弹窗、不区分原因（§8.12）。 */
            mLyricsView->setNoLyrics();
            LogPrintf(LogLevel::Debug, kTag, "lyrics none key=%s path=%s",
                      trackId.toUtf8().constData(), path.toUtf8().constData());
        } else {
            mLyricsView->setLyrics(lyrics);
            LogPrintf(LogLevel::Debug, kTag, "lyrics loaded lines=%d timed=%d path=%s",
                      lyrics.lines.size(), lyrics.timed ? 1 : 0,
                      sourcePath.toUtf8().constData());
        }
    }

    mLyricsView->setPositionMs(positionMs);
}

QString MainWindow::buildErrorMessageBoxText(int codeValue, const QString &detail, int trackIndex,
                                             const QString &path, const QString &traceId)
{
    const ErrorCode code  = static_cast<ErrorCode>(codeValue);
    const ErrorInfo &info = GetErrorInfo(code);
    QString message;
    message += "Message: "
        + QString::fromUtf8(FormatError(code, std::string(detail.toUtf8().constData())).c_str())
        + "\n";
    message += "Module: " + QString::fromUtf8(ToString(info.module)) + "\n";
    message += "Severity: " + QString::fromUtf8(ToString(info.severity)) + "\n";
    message += "Action: " + QString::fromUtf8(ToString(info.action)) + "\n";
    if (trackIndex >= 0) {
        message += "Index: " + QString::number(trackIndex) + "\n";
    }
    if (!path.isEmpty()) {
        message += "File: " + path + "\n";
    }
    if (!traceId.isEmpty()) {
        message += "Trace: " + traceId + "\n";
    }
    return message.trimmed();
}

void MainWindow::handlePlayerError(int codeValue, const QString &detail, int trackIndex,
                                   const QString &path, const QString &traceId,
                                   bool autoSkipEnabled)
{
    /* 错误优先（#289）：撤回「切换中」，错误文案覆盖等待期文案。 */
    clearFilesIgnoredNotice();
    const bool wasSwitching = mSwitchingActive;
    clearSwitchGuard();
    if (wasSwitching) {
        mNowPlayingSubtitle->setText(m_commands->viewState().subtitle);
    }

    const QString message = buildErrorMessageBoxText(codeValue, detail, trackIndex, path, traceId);
    const QString title   = "Playback Error";

    if (autoSkipEnabled) {
        LogPrintf(LogLevel::Warning, kTag, "auto-skip error trace=%s: %s",
                  traceId.toUtf8().constData(), message.toUtf8().constData());
        return;
    }

    QMessageBox::warning(this, title, message);
}
