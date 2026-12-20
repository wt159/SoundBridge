#include "playercontroller.h"

#include "listrow.h"

namespace {
using listrow::formatTime;
} // namespace

// 文件级错误的原因文案：措辞归 app 层（规格 §5.2 的 13 行 / 10 串穷尽表）。
// 9 个可达码各一句专属文案；4 个零上报枚举值共用 PLAYBACK ERROR（依据是
// player-state-contract.md §6.2）。switch 是 14 个标签的穷举、无 default：
// 新增码缺少 case 会在构建日志里留 -Wswitch 警告，硬守卫是审计项
// （scripts/audit_invariants.py 的 errorReasonText 集合比对）。
QString PlayerController::errorReasonText(soundbridge::ErrorCode code)
{
    switch (code) {
    case soundbridge::ErrorCode::Ok:
        return QString();
    case soundbridge::ErrorCode::ExtractorUnsupported:
        return "FORMAT NOT SUPPORTED";
    case soundbridge::ErrorCode::ExtractorInitFailed:
        return "FILE IS DAMAGED - CANNOT PLAY";
    case soundbridge::ErrorCode::FileOpenFailed:
        return "FILE CANNOT BE OPENED";
    case soundbridge::ErrorCode::DecodeInitFailed:
        return "FILE CANNOT BE DECODED";
    case soundbridge::ErrorCode::DataCorrupted:
        return "FILE IS CORRUPTED";
    case soundbridge::ErrorCode::DataTruncated:
        return "FILE MAY BE INCOMPLETE";
    case soundbridge::ErrorCode::PlayerNoCurrent:
        return "NO TRACK SELECTED";
    case soundbridge::ErrorCode::AudioDeviceOpenFailed:
        return "AUDIO DEVICE CANNOT BE OPENED";
    case soundbridge::ErrorCode::AudioDeviceStartFailed:
        return "AUDIO DEVICE CANNOT BE STARTED";
    case soundbridge::ErrorCode::ResampleInitFailed:
    case soundbridge::ErrorCode::ResampleFailed:
    case soundbridge::ErrorCode::PlaylistEmpty:
    case soundbridge::ErrorCode::Unknown:
        return "PLAYBACK ERROR";
    }
    // 手工 cast 出的未知数值（不属于任何枚举）：旧行为 UNKNOWN ERROR，现为 PLAYBACK ERROR。
    return "PLAYBACK ERROR";
}

// 提示文案按「原因 + 位置 + 处置」拼：处置来自 ErrorInfo.action / autoSkip（ADR 0001），
// 位置来自已播到的 curPositionMs（规格 8.3：必须带已播到的位置）。
QString PlayerController::composeErrorSubtitle(soundbridge::ErrorCode code, bool autoSkip,
                                               qulonglong positionMs, int trackIndex,
                                               const QString &detail, const QString &path)
{
    /* 显式命令失败（§5.2 注记 1）：trackIndex < 0 且 path 非空 = addTrack 单文件加入失败。
       detail 是内部英文术语，不得外显；本次也没有发生播放跳过/停止与播放位置，
       故只给错误码基础文案，既不拼 ` - SKIPPED/STOPPED` 也不拼 ` AT mm:ss`。 */
    if (trackIndex < 0 && !path.isEmpty()) {
        return errorReasonText(code);
    }

    // 批量扫描汇总（不绑定曲目）：detail 就是「N 个文件无法播放」，直接显示计数
    if (trackIndex < 0 && !detail.isEmpty()) {
        return detail.toUpper();
    }

    const soundbridge::ErrorInfo &info = soundbridge::GetErrorInfo(code);
    QString subtitle                   = errorReasonText(code);
    if (info.recoverable && info.action != soundbridge::ErrorAction::None && positionMs > 0) {
        subtitle += " AT " + formatTime(positionMs);
    }
    if (info.action == soundbridge::ErrorAction::SkipTrack) {
        subtitle += autoSkip ? " - SKIPPED" : " - STOPPED";
    }
    return subtitle;
}

PlayerController::PlayerController(const soundbridge::PlayerConfig &config, QObject *parent)
    : QObject(parent)
    , m_player(new soundbridge::Player(this, config))
    , m_playbackMode(soundbridge::PlaybackMode::Sequential)
    , m_autoSkipOnError(config.autoSkipOnError)
{
    qRegisterMetaType<PlayerViewState>("PlayerViewState");
    m_player->setAutoSkipOnError(config.autoSkipOnError);
    m_viewState.autoSkipOnError = config.autoSkipOnError;
}

PlayerController::~PlayerController() = default;

void PlayerController::addMusicDirectory(const std::string &path)
{
    m_player->addMusicDirectory(path);
}

void PlayerController::addTrack(const std::string &path)
{
    m_player->addTrack(path);
}

/* 列表编辑（地图 #260 / 执行票 #269）：下标语义与越界丢弃完全交给 SDK，
   界面不做二次判定——`removeTrack` 越界时 SDK 静默丢弃（ADR 0018）。 */
void PlayerController::removeTrack(int index)
{
    m_player->removeTrack(index);
}

void PlayerController::clearPlaylist()
{
    m_player->clearPlaylist();
}

/* 重排（规格 §8.14 / 契约 §4.5）：合法性判定与静默丢弃都在 SDK，界面只挡可见的边界
   （首/末行禁用），不做第二次越界判定。 */
void PlayerController::moveTrack(int from, int to)
{
    m_player->moveTrack(from, to);
}

/* 整序（规格 §8.16 / 契约 §4.5）：合法性判定在 SDK；界面只保证入参是「当前列表的排列」，
   排序计算留在 app（比较规则是呈现层的事，不下沉 SDK）。 */
void PlayerController::setPlaylistOrder(const std::vector<int> &order)
{
    m_player->setPlaylistOrder(order);
}

void PlayerController::playPause()
{
    switch (m_player->state()) {
    case soundbridge::PlayerState::Stopped:
    case soundbridge::PlayerState::Paused:
        m_player->play();
        break;
    case soundbridge::PlayerState::Playing:
        m_player->pause();
        break;
    }
}

void PlayerController::nextTrack()
{
    if (m_player->trackCount() == 0) {
        return;
    }
    m_player->stop();
    m_player->next();
    m_player->play();
}

void PlayerController::previousTrack()
{
    if (m_player->trackCount() == 0) {
        return;
    }
    m_player->stop();
    m_player->previous();
    m_player->play();
}

void PlayerController::selectTrack(int index)
{
    if (index < 0 || index >= m_player->trackCount()) {
        return;
    }
    m_player->stop();
    m_player->setCurrentTrack(index);
    m_player->play();
}

void PlayerController::seekSeconds(int seconds)
{
    if (seconds < 0) {
        return;
    }
    m_player->seek(static_cast<uint64_t>(seconds) * 1000);
}

void PlayerController::setPlaybackMode(soundbridge::PlaybackMode mode)
{
    m_playbackMode = mode;
    m_player->setPlaybackMode(mode);
    publishViewState();
}

soundbridge::PlaybackMode PlayerController::playbackMode() const
{
    return m_playbackMode;
}

void PlayerController::setAutoSkipOnError(bool enabled)
{
    m_autoSkipOnError = enabled;
    m_player->setAutoSkipOnError(enabled);
    publishViewState();
}

bool PlayerController::autoSkipOnError() const
{
    return m_autoSkipOnError;
}

void PlayerController::setVolume(int percent)
{
    m_player->setVolume(percent);
}

int PlayerController::volume() const
{
    return m_player->volume();
}

void PlayerController::setMuted(bool muted)
{
    m_player->setMuted(muted);
}

bool PlayerController::muted() const
{
    return m_player->muted();
}

int PlayerController::trackCount() const
{
    return m_player->trackCount();
}

int PlayerController::currentTrackIndex() const
{
    return m_currentTrackIndex;
}

const PlayerViewState &PlayerController::viewState() const
{
    return m_viewState;
}

void PlayerController::onStateChanged(soundbridge::PlayerState state)
{
    m_viewState.playerState = static_cast<int>(state);
    if (m_errorSubtitleActive) {
        // 错误提示要留到用户下一次操作或换曲，别被随后的 Playing/Paused 立刻覆盖
        publishViewState();
        return;
    }
    switch (state) {
    case soundbridge::PlayerState::Stopped:
        m_viewState.subtitle = "IDLE";
        break;
    case soundbridge::PlayerState::Playing:
    case soundbridge::PlayerState::Paused:
        m_viewState.subtitle = "NOW PLAYING";
        break;
    }
    publishViewState();
}

void PlayerController::onTrackChanged(int index)
{
    m_currentTrackIndex   = index;
    m_errorSubtitleActive = false;
    // 当前曲内嵌歌词原文随换曲帧刷新（契约 §4.6）：与 trackId 同帧发布，切歌同帧重载。
    m_viewState.embeddedLyrics
        = QString::fromUtf8(m_player->trackLyrics(index).c_str());
    // 撤回信号先于状态帧：主窗口先清「切换中」，随后到达的渲染帧恢复状态文案
    // （同曲重播也撤回——TC 就是结果到达的唯一事实，#289）。
    emit trackSwitchSettled();
    publishViewState();
}

void PlayerController::onDurationChanged(uint64_t durationMs)
{
    m_viewState.durationMs = static_cast<qulonglong>(durationMs);
    publishViewState();
}

void PlayerController::onPositionChanged(uint64_t positionMs)
{
    m_viewState.positionMs = static_cast<qulonglong>(positionMs);
    publishViewState();
}

void PlayerController::onPlaylistChanged(const std::list<soundbridge::TrackInfo> &tracks)
{
    QStringList names;
    QStringList ids;
    QStringList directories;
    QVector<qulonglong> durations;
    names.reserve(static_cast<int>(tracks.size()));
    ids.reserve(static_cast<int>(tracks.size()));
    directories.reserve(static_cast<int>(tracks.size()));
    durations.reserve(static_cast<int>(tracks.size()));
    for (const auto &track : tracks) {
        names.push_back(QString::fromUtf8(track.name.c_str()));
        ids.push_back(QString::fromUtf8(track.id.c_str()));
        /* 发布点快照（契约 §4.3）：只在此处取值，位置帧不重取（`UI-S12`）。 */
        durations.push_back(static_cast<qulonglong>(m_player->trackDuration(track.index)));
        /* 目录快照同批（契约 §4.4）：URL 来源与越界为空串，相对化归呈现层。 */
        directories.push_back(QString::fromUtf8(m_player->trackDirectory(track.index).c_str()));
    }
    m_viewState.playlist            = names;
    m_viewState.trackIds            = ids;
    m_viewState.playlistDurationsMs = durations;
    m_viewState.playlistDirectories = directories;
    // 列表帧到达时按当前曲下标重取内嵌歌词（契约 §4.6）：首曲的 onTrackChanged 先于
    // onPlaylistChanged 时前者取不到快照，这里与标题同帧补齐。
    m_viewState.embeddedLyrics
        = QString::fromUtf8(m_player->trackLyrics(m_currentTrackIndex).c_str());
    publishViewState();
}

void PlayerController::onError(soundbridge::ErrorCode code, const std::string &detail,
                               int trackIndex, const std::string &path, const std::string &traceId)
{
    const QString detailText = QString::fromUtf8(detail.c_str());
    const QString pathText   = QString::fromUtf8(path.c_str());
    m_viewState.subtitle     = composeErrorSubtitle(code, m_autoSkipOnError,
                                                m_viewState.positionMs, trackIndex, detailText,
                                                pathText);
    m_errorSubtitleActive = true;
    publishViewState();
    emit errorOccurred(static_cast<int>(code), detailText, trackIndex, pathText,
                       QString::fromUtf8(traceId.c_str()), m_autoSkipOnError);
}

void PlayerController::publishViewState()
{
    m_viewState.playbackMode      = static_cast<int>(m_playbackMode);
    m_viewState.autoSkipOnError   = m_autoSkipOnError;
    m_viewState.currentTrackIndex = m_currentTrackIndex;
    m_viewState.formattedDuration = formatTime(m_viewState.durationMs);
    m_viewState.formattedPosition = formatTime(m_viewState.positionMs);
    if (m_currentTrackIndex >= 0 && m_currentTrackIndex < m_viewState.playlist.size()) {
        m_viewState.title = m_viewState.playlist.at(m_currentTrackIndex);
    } else {
        m_viewState.title = "—";
    }
    emit viewStateChanged(m_viewState);
}
