#pragma once

// app 层 UI 自动化的双注入缝（ADR 0016，地图 #248 / 执行票 #257）。
//
// 本头文件是接缝的唯一声明点：
// 1. `PlayerViewState`：三层真相源的唯一状态事实（ADR 0012），从 playercontroller.h
//    上移至此——命令口与渲染入口都以它为载体，放在一起避免循环包含。
// 2. `PlayerCommandPort`：纯虚命令口，22 个公开方法与 `PlayerController` 同名同签名
//    （app/playercontroller.h）。`MainWindow` 只依赖本接口；生产实现是
//    `PlayerController`，测试注入记录型 fake（QObject + 同签名信号，
//    复用既有 `SLOT()` 字符串连接）。
// 3. `AppUiPorts`：构造注入参数。四字段全空缺省 = 生产现状（自建 `PlayerController`、
//    曲库根按规格 §8.10 三级解析、选择器弹 `QFileDialog`）。
//    `playerSignals` 与 `player` 指向同一对象：接口本身不是 QObject（不能让
//    `PlayerController` 出现第二个 QObject 子对象），信号连接需要 QObject 面，
//    故由注入方显式给出；生产路径由 `mediaPlayerInit()` 自填。
//
// 不变量（ADR 0016）：`soundbridge::Player` 公开面零改动；注入路径不构造
// `PlayerController`，测试进程零 SDL。

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <vector>

#include "soundbridge/sdk.h"

/* 唯一状态事实（ADR 0012）。原声明在 playercontroller.h，随接缝上移。 */
struct PlayerViewState {
    int playerState       = static_cast<int>(soundbridge::PlayerState::Stopped);
    int playbackMode      = static_cast<int>(soundbridge::PlaybackMode::Sequential);
    bool autoSkipOnError  = true;
    int currentTrackIndex = -1;
    qulonglong durationMs = 0;
    qulonglong positionMs = 0;
    QStringList playlist;
    /* 当前曲的内嵌歌词原文（#655 / #658）：来自发布点快照（列表帧随
       `Player::trackRecords()` 同表取，换曲帧取 `Player::trackLyrics(index)`），
       合法 UTF-8；空串 = 无内嵌歌词 / 空白 / 被拒。只放当前曲一个字段，不含全列表
       歌词数组；位置帧不重取（`UI-S12` 同口径）。优先级（`.lrc` 优先、内嵌兜底）在
       `MainWindow::updateLyrics` 决定，本状态不携带来源标记。 */
    QString embeddedLyrics;
    /* 与 playlist 同序的行内时长（毫秒），来自 SDK 的发布点快照（§3.1 注记 / 契约 §4.3
       / §4.7）。只在 onPlaylistChanged 一次性填充；位置帧不写不读（`UI-S12`）。
       缺项按 0 = 未知。 */
    QVector<qulonglong> playlistDurationsMs;
    /* 与 playlist 同序的目录（SDK 归一化的绝对目录，含末尾 '/'），来自
       Player::trackRecords()（§3.1 注记 / 契约 §4.4 / §4.7）。同样只在 onPlaylistChanged
       填充；URL 来源与越界为空串。相对化（剥曲库根）在呈现层做。 */
    QStringList playlistDirectories;
    // 与 playlist 同序的派生身份键（ADR 0014），来自 TrackInfo::id，可为空串。
    QStringList trackIds;
    QString title = "—";
    QString artist;
    QString album;
    QString formattedDuration = "00:00";
    QString formattedPosition = "00:00";
    QString subtitle          = "IDLE";
};

Q_DECLARE_METATYPE(PlayerViewState)

/* 命令口（ADR 0016）：22 个方法与 PlayerController 公开面逐一对应。
   列表编辑三条（removeTrack / clearPlaylist / moveTrack，地图 #260 / #535）与单文件加入
   （addTrack，地图 #374 / 规格 §8.10）都只覆盖 UI 真正有的入口。 */
class PlayerCommandPort {
public:
    virtual ~PlayerCommandPort() = default;

    virtual void addMusicDirectory(const std::string &path)      = 0;
    /* 单文件加入（规格 §8.10）：打开文件与拖入文件两个入口共用；不复制、不改根、不去重。 */
    virtual void addTrack(const std::string &path)               = 0;
    /* 下标按「执行时刻」解释，越界丢弃（与 SDK 的 `Player::removeTrack` 同语义）。 */
    virtual void removeTrack(int index)                          = 0;
    /* 空列表上幂等；非空则变为「无当前曲目」并停下（ADR 0018）。 */
    virtual void clearPlaylist()                                 = 0;
    /* 上移 / 下移一行（规格 §8.14）：`to` = 移动完成后的最终下标，与 SDK 同语义。 */
    virtual void moveTrack(int from, int to)                     = 0;
    /* 整序（规格 §8.16）：入参必须是现有下标的排列；否则 SDK 静默丢弃、零回调。 */
    virtual void setPlaylistOrder(const std::vector<int> &order) = 0;
    virtual void playPause()                                     = 0;
    virtual void nextTrack()                                     = 0;
    virtual void previousTrack()                                 = 0;
    virtual void selectTrack(int index)                          = 0;
    virtual void seekSeconds(int seconds)                        = 0;
    virtual void setPlaybackMode(soundbridge::PlaybackMode mode) = 0;
    virtual soundbridge::PlaybackMode playbackMode() const       = 0;
    virtual void setAutoSkipOnError(bool enabled)                = 0;
    virtual bool autoSkipOnError() const                         = 0;
    virtual void setVolume(int percent)                          = 0;
    virtual int volume() const                                   = 0;
    virtual void setMuted(bool muted)                            = 0;
    virtual bool muted() const                                   = 0;
    virtual int trackCount() const                               = 0;
    virtual int currentTrackIndex() const                        = 0;
    virtual const PlayerViewState &viewState() const             = 0;
};

/* 选择器注入（规格 §8.10 测试接缝）：文件/目录选择结果的提供者。
   两个成员都为空函数 ⇒ 生产路径弹 `QFileDialog`；注入后测试不弹真对话框
   （offscreen 下静态入口模态阻塞，见 docs/research/library-entry-test-facts.md）。 */
struct UiSelectionProvider {
    /* 返回选中的文件路径列表（按用户选择顺序）；空列表 = 取消。 */
    std::function<QStringList()> selectFiles;
    /* 返回选中目录（绝对路径）；空串 = 取消。 */
    std::function<QString()> selectDirectory;
};

/* 构造注入参数（ADR 0016 / ADR 0017）：缺省 = 生产现状。 */
struct AppUiPorts {
    /* 命令口替身；nullptr ⇒ 自建 PlayerController（生产路径）。 */
    PlayerCommandPort *player = nullptr;
    /* 同一对象的 QObject 面（信号源），供 `SLOT()` 字符串连接复用；生产自填。 */
    QObject *playerSignals    = nullptr;
    /* 曲库根；空 ⇒ 规格 §8.10 三级解析（`library/music_root` > 默认探测）。 */
    QString musicDirectory;
    /* 选择器注入；两个成员皆为空函数 ⇒ 生产路径弹 QFileDialog。 */
    UiSelectionProvider selector;
};
