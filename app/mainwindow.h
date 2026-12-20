#pragma once
#include "playercontroller.h"
#include "popuppanel.h"
#include "soundbridge/sdk.h"
#include <QCheckBox>
#include <QCloseEvent>
#include <QColor>
#include <QDebug>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QPushButton>
#include <QSet>
#include <QSlider>
#include <QSpacerItem>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <memory>
using namespace soundbridge;

class LyricsView;

/* Media information struct. */
struct MediaObjectInfo {
    /* Stores the song file name. */
    QString fileName;
    /* Stores the song file path. */
    QString filePath;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    /* 构造注入（ADR 0016）：缺省 AppUiPorts = 生产现状（自建 PlayerController、
       曲库取 applicationDirPath()/../../music）。测试传替身，进程内零 SDL。 */
    MainWindow(const AppUiPorts &ports = AppUiPorts(), QWidget *parent = nullptr);
    ~MainWindow();

    /* 行状态的三元组（规格 §3.2 注记 / 裁决 #431）：hover / 选中 / 播放中各占一个通道，
       叠加时各通道不变。委托只消费本结构，判定式集中在 listRowStyle()，供 UI-V4 直接断言。 */
    struct ListRowStyle {
        bool paintBackground;
        QColor background;
        bool paintBar;
        QColor bar;
        bool boldText;
    };
    static ListRowStyle listRowStyle(bool hovered, bool selected, bool playing);

    /* 三态用色的别名：**引用绑定**而非值拷贝。`QColor` 只有在构造实参是字面量、
       且编译器能做常量初始化时才没有跨 TU 的初始化顺序问题；一旦某档色值改由
       运行时派生（如从 `listrow::kAccent` 取 RGB），值拷贝就可能先于源对象初始化
       而拿到无效色（2026-12-11 实测：播放竖条消失）。引用绑定是常量初始化，
       不受顺序影响。 */
    static const QColor &kRowHoverBg;
    static const QColor &kRowSelectedBg;
    static const QColor &kRowPlayingBar;

public slots:
    /* 渲染入口（ADR 0016 双缝之二）：由 private slots 提升为 public slots，
       不改名不改签名——既有 SLOT() 连接不变，测试直接调用注入一帧状态。 */
    void renderPlayerViewState(PlayerViewState viewState);

public:
    /* 错误弹窗的六个字段组装（UI-E2 文案半边）：从 handlePlayerError 提取为
       纯函数，呈现（QMessageBox）永久人工（规格 §9.7.5）。 */
    static QString buildErrorMessageBoxText(int codeValue, const QString &detail, int trackIndex,
                                            const QString &path, const QString &traceId);

private:
    /* 命令口（ADR 0016）：生产指向 mController.get()，注入时指向替身。
       mController 仅在生产路径持有（唯一构造点不变）。 */
    std::unique_ptr<PlayerController> mController;
    PlayerCommandPort *m_commands    = nullptr;
    QObject *m_signalSource = nullptr;
    QString mMusicDirectory;
    /* 曲库根的扫描快照（§8.13）：真 = 扫描那一刻根目录存在。默认真——「还没扫」
       按可用处理，宁可沉默也不要误报档 2。只在 scanLibraryRoot() 内刷新；
       渲染帧据此定档，不再做第二处 I/O（#442/#448 的快照口径）。 */
    bool mRootState = true;
    QStringList mRenderedPlaylist;
    /* 上次渲染的目录快照：`playlist` 只带名称，换根后可能出现「同名不同目录」的
       列表——只比名称会漏掉重建，tooltip 的第三行会停在旧值（契约 §4.4 / §3.1 注记）。 */
    QStringList mRenderedDirectories;
    int mRenderedTrackIndex = -1;
    /* 列表编辑命令之后的选中落点（§8.9）：第一次全量重建把 currentRow 放到
       min(删掉的行号, n-1)，用后清零；其余刷新仍取播放行。
       `mPendingSelectCount` 是删除后的预期条数，只有「恰好少一条」的重建才消费锚点。 */
    int mPendingSelectRow   = -1;
    int mPendingSelectCount = -1;
    /* 排序态（§8.16）：三态循环 `SORT → SORT ASC → SORT DESC → SORT ASC …`，
       没有第四态（回不到 `SORT`：扫描序在会话内已不存在）。只表达**已下发的整序**，
       不持久化。 */
    enum class SortState { None, Ascending, Descending };
    SortState mSortState     = SortState::None;
    QPushButton *mSortButton = nullptr;

    /* 面板落点（§8.9 / §8.14，**全局下标**）：重排与面板内删除共用。只用一次、
       对重排**不设条数守卫**（重排条数不变，「恰好少一条」的守卫在那里恒真）。
       只喂面板——面板 row 恒等于全局下标，主列表光标不跟着跳。 */
    int mPendingPanelRow = -1;

    /* Music list. */
    QListWidget *mListWidget;
    /* 搜索框（§8.15）：左栏 `mNowPlayingTitle` 与列表之间，恒可见、恒可用。
       与排序按钮同一行（§8.16），行内不起容器控件。 */
    QLineEdit *mSearchEdit = nullptr;
    /* 过滤态的**唯一**行号映射（§3.8.1）：`mVisibleGlobals[row] = globalIndex`，
       `mGlobalRows[globalIndex] = row`（不命中为 -1）。两者同批由 `rebuildRows` 写入，
       禁止任何调用点自算。 */
    QVector<int> mVisibleGlobals;
    QVector<int> mGlobalRows;

    /* 空列表的状态标识（§8.13）：叠在 `mListWidget->viewport()` 中央的一行短句。
       档位快照 `mEmptyHintTier`：-1 = 尚未定档、0 = 沉默、1 = 未配置根、2 = 目录不可用。
       只在**档位变化时**写 `setText` / `setVisible`，位置帧零写入。 */
    QLabel *mEmptyHint = nullptr;
    int mEmptyHintTier = -1;

    /* Playback progress slider. */
    QSlider *mDurationSlider;

    /* Player control buttons. */
    QPushButton *mPushButton[8];

    /* Vertical layouts. */
    QVBoxLayout *mVBoxLayout[3];

    /* Horizontal layouts. */
    QHBoxLayout *mHBoxLayout[4];

    /* Vertical containers. */
    QWidget *mVWidget[3];

    /* Horizontal containers. */
    QWidget *mHWidget[4];

    /* Label text. 下标 1 曾承载封面图，随歌词占位（§8.12 / #438）作废并置空。 */
    QLabel *mLabel[4];
    QLabel *mNowPlayingTitle;
    QLabel *mNowPlayingSubtitle;
    QCheckBox *mAutoSkipCheck;

    /* 歌词区（§8.12）：占原封面位，三态自绘。`mLyricsTrackId` 是已加载歌词对应的
       身份键（空 = 未加载 / 无曲目），切歌判定与收藏共用同一条 `TrackInfo::id`。 */
    LyricsView *mLyricsView = nullptr;
    QString mLyricsTrackId;
    /* 当前已加载歌词对应的内嵌原文快照（来自 `PlayerViewState::embeddedLyrics`）。
       身份键或内嵌原文任一变化即重载：`.lrc` 优先、内嵌兜底、不合并。 */
    QString mLyricsEmbedded;

    /* 浮层（ADR 0015）。mListMask 已删除。 */
    VolumePopup *mVolumePopup;
    PlaylistPopup *mPlaylistPopup;
    AddPopup *mAddPopup;
    UrlPopup *mUrlPopup;

    /* 收藏（本地偏好，ADR 0014）。 */
    QSet<QString> mFavorites;
    QString mCurrentTrackId;

    /* 音量写盘去抖（规格 §6.1）。 */
    QTimer *mVolumeSaveTimer;

    /* 切歌等待的「切换中」呈现（地图 #285 / #289）：切歌命令提交起计时，
       超过 150 ms 未收到换曲结果才上屏 `SWITCHING`；撤回三条路——
       `trackSwitchSettled` 信号（TC 反映，含同曲重播）、错误信号（错误优先）、
       渲染帧发现列表清空。等待期 `PlayerState` 保持原值（SDK 契约），
       本计时纯 UI 层，不引入 SDK 事件。 */
    QTimer *mSwitchGuardTimer = nullptr;
    bool mSwitchingActive     = false;
    int mSwitchFromIndex      = -1;

    /* 选择器注入（§8.10 测试接缝）：为空函数 ⇒ 生产路径弹 QFileDialog。 */
    std::function<QStringList()> mSelectFiles;
    std::function<QString()> mSelectDirectory;
    /* 换根/重扫的链式第二步（§8.10）：非空 = 等列表空帧后要提交的根。 */
    QString mPendingLibraryScan;
    /* 常驻 subtitle 覆盖（§5.2 注记 2）：剔除汇总档与 §8.11 两条 URL 预检拒绝共用，
       保留到下一次非空提交/拖入等显式用户命令或新错误。 */
    QString mFilesIgnoredText;
    bool mFilesIgnoredActive = false;
    /* 曲库根是否由用户确认过（§6.1）：只有为真时 closeEvent 才兜底写键。 */
    bool mMusicRootFromUser = false;

    std::string mAppDir;
    std::string mLogDir;

    /* #608 D1：musicLayout / renderPlayerViewState 的分段实现（纯搬运，顺序不变）。 */
    void createMusicWidgets();
    void setupRootLayout();
    void setupCenterLayout();
    void setupRightLayout();
    void setupTransportLayout();
    void applyViewStateChrome(const PlayerViewState &viewState, PlayerState state,
                              PlaybackMode mode, int index);
    void applyViewStateList(const PlayerViewState &viewState, int index);

protected:
    /* Build the music UI layout. */
    void musicLayout();

    void closeEvent(QCloseEvent *event);

    /* 主列表的 Delete（§8.9）：QListWidget 不处理该键，事件自然上抛到这里。 */
    void keyPressEvent(QKeyEvent *event) override;

    /* 拖放（规格 §8.10）：file:// 与放行范围内的 http://，先文件、再目录、最后 URL。 */
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

    /* Scan local songs. */
    void scanSongs();
    /* 扫描指定根（启动扫描、换根与重扫共用；目录不存在只记 Warning）。 */
    void scanLibraryRoot(const QString &root);
    /* 空列表状态标识的定档与呈现（§8.13）：只读 `mMusicDirectory` + `mRootState`，
       并在列表帧与档位刷新处调用；不在位置帧调用。 */
    void updateEmptyHint();

    /* 列表过滤（§8.15 / §3.8）：查询只做**视图投影**，绝不改写 SDK 顺序，也不留副本。
       - `computeVisibleGlobals`：按 `name` 子串、大小写不敏感匹配；空/纯空白查询 = 全量。
       - `rebuildRows`：唯一重建入口，写 `mVisibleGlobals` / `mGlobalRows` 与两处快照。
       - `rowToGlobal` / `globalToRow`：全仓**唯一**一对映射，非法参数返回 -1。
       - `applyFilter`：键入 / 清空 / 重建后重投都走它。 */
    QVector<int> computeVisibleGlobals(const QStringList &playlist, const QString &query) const;
    void rebuildRows(const PlayerViewState &viewState);
    int rowToGlobal(int row) const;
    int globalToRow(int global) const;
    bool isFilterActive() const;
    void applyFilter();
    /* 播放标记与选中只在**命中集**上写（§3.2 / §3.8.1）：`globalToRow` 返回 -1 时
       整列不写、也不动 currentRow（当前曲目不在命中集）。 */
    void applyPlayingAndSelection(int index, const QString &title, bool center);
    /* 过滤态的显式切歌（§3.8.3）：在命中集内推进一步。返回 true = 已处理
       （含「边界处零命令」），false = 未过滤，调用方走 SDK 的整序推进。 */
    bool stepWithinHits(int delta);
    /* 整序（§8.16）：按 `name` 的 `toCaseFolded()` 码点序稳定排序，降序在比较器层取反；
       计算留在 app，只把「现有下标的排列」交给 SDK。 */
    void updateSortButton();
    /* 清空 + 重扫的链式第一步（§8.10）：列表非空时等空帧，空列表直接扫。 */
    void restartLibraryScan(const QString &root);
    /* 曲库根三级解析（§8.10）：注入 > `library/music_root` > 默认探测。 */
    QString resolveMusicRoot(const QString &injected) const;
    void clearFilesIgnoredNotice();
    /* 常驻 subtitle 覆盖（剔除汇总档与 URL 预检拒绝共用一套，§5.2 注记 2 / §8.11）。 */
    void showPinnedNotice(const QString &text);

    /* Initialize media player. */
    void mediaPlayerInit(PlayerCommandPort *injectedPort);
    void applyWindowPolicy();
    void restoreWindowState();
    void persistWindowState();
    void updatePlaybackModeButton(PlaybackMode mode);
    QString playbackModeText(PlaybackMode mode) const;
    /* 音量与收藏的可见状态回填（规格 §8.4 / §8.5）。 */
    void updateFavoriteButton();
    void updateVolumeUi();

    /* 列表编辑的统一下发点（主列表 Delete 与面板 Delete 共用）。 */
    void requestRemoveTrack(int row);

    /* 「切换中」守卫（#289）：四个切歌命令槽的公共启动点 / 撤回公共尾部。 */
    void beginSwitchGuard();
    void clearSwitchGuard();

    /* 歌词跟随（§8.12）：身份键变化即「清空 + 重载」，位置只改当前行。
       两步在同一次渲染内完成，不产生中间空白帧。 */
    void updateLyrics(const QString &trackId, qulonglong positionMs,
                      const QString &embeddedLyrics);

protected:
private slots:
    /* Play button clicked. */
    void btn_play_clicked();

    /* Next track button clicked. */
    void btn_next_clicked();

    /* Previous track button clicked. */
    void btn_previous_clicked();

    /* Favorite button clicked. */
    void btn_favorite_clicked();

    /* Play mode button clicked. */
    void btn_playMode_clicked();

    /* Playlist button clicked. */
    void btn_playList_clicked();

    /* Volume button clicked. */
    void btn_volume_clicked();

    /* 曲库入口（规格 §8.10）：btn_add 与四项菜单的槽。 */
    void btn_add_clicked();
    void requestOpenFiles();
    void requestSetLibraryFolder();
    void requestRescanLibrary();
    /* URL 入口（规格 §8.11）：显示浮层 / 提交预检与下发。 */
    void requestOpenUrl();
    void submitOpenUrl(const QString &url);

    /* List item clicked. */
    void listItemClicked(QListWidgetItem *);

    /* 搜索框文本变化（§8.15）：必须接 `textChanged`——`setText` 只发它，
       而 `Esc` 清空与判据驱动都走 `setText`。 */
    void searchTextChanged(const QString &text);
    /* 排序按钮（§8.16）：一次点击 = 一次整序命令。 */
    void btn_sort_clicked();

    /* Duration slider released. */
    void durationSliderReleased();

    /* Auto skip checkbox toggled. */
    void autoSkipToggled(bool checked);

    /* 音量写盘（去抖计时器与 closeEvent 都走它，故须为槽）。 */
    void persistVolumeState();

    /* 音量滑杆变化（拖动即改）。 */
    void volumeSliderChanged(int volume);

    /* 静音开关切换。 */
    void muteToggled(bool muted);

    /* 面板内条目被点击（= selectTrack + 关闭面板）。 */
    void panelTrackActivated(int index);

    /* 面板内 Delete（删单条，面板不关闭）与确认条确认（清空）。 */
    void panelTrackRemoveRequested(int index);
    void panelTrackMoveRequested(int from, int to);
    void panelClearPlaylistRequested();

    void handlePlayerError(int code, const QString &detail, int trackIndex, const QString &path,
                           const QString &traceId, bool autoSkipEnabled);

    /* 切歌计时器超窗（#289）：上屏 `SWITCHING`。 */
    void switchGuardTimeout();

    /* SDK 换曲结果到达（TC 反映，PlayerController 转发的 Qt 信号半边）：撤回。 */
    void playerTrackSwitchSettled();
};
