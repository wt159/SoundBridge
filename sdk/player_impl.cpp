#include "LogApi.h"
#include "MusicPlayer.h"
#include "soundbridge/player.h"
#include <map>
#include <mutex>

namespace soundbridge {

class PlayerCallbacksAdapter : public sdk::MusicPlayerListener {
public:
    explicit PlayerCallbacksAdapter(PlayerCallbacks *callbacks)
        : m_callbacks(callbacks)
    {
    }

    void onMusicPlayerStateChanged(sdk::MusicPlayerState state) override
    {
        if (m_callbacks) {
            PlayerState newState = PlayerState::Stopped;
            switch (state) {
            case sdk::MusicPlayerState::PlayingState:
                newState = PlayerState::Playing;
                break;
            case sdk::MusicPlayerState::PausedState:
                newState = PlayerState::Paused;
                break;
            case sdk::MusicPlayerState::StoppedState:
                newState = PlayerState::Stopped;
                break;
            }
            m_callbacks->onStateChanged(newState);
        }
    }

    void onMusicPlayerListCurrentIndexChanged(int index) override
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_currentIndex     = index;
            auto iter          = m_trackNames.find(index);
            m_currentTrackName = (iter != m_trackNames.end()) ? iter->second : std::string();
        }
        if (m_callbacks) {
            m_callbacks->onTrackChanged(index);
        }
    }

    void onMusicPlayerDurationChanged(uint64_t duration) override
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_duration = duration;
        }
        if (m_callbacks) {
            m_callbacks->onDurationChanged(duration);
        }
    }

    void onMusicPlayerPositionChanged(uint64_t position) override
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_position = position;
        }
        if (m_callbacks) {
            m_callbacks->onPositionChanged(position);
        }
    }

    void onMusicPlayerMusicListChanged(std::list<sdk::MusicIndex> list) override
    {
        std::list<TrackInfo> tracks;
        if (m_callbacks) {
            for (const auto &item : list) {
                TrackInfo info;
                info.index = item.index;
                info.name  = item.name;
                info.id    = item.id;
                tracks.push_back(info);
            }
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_trackNames.clear();
            m_durations.clear();
            m_directories.clear();
            m_lyrics.clear();
            for (const auto &item : list) {
                m_trackNames[item.index] = item.name;
                /* 与 m_trackNames 同批写入：快照只在发布点更新，之后只读（契约 §4.3）。 */
                m_durations[item.index]  = item.durationMs;
                /* 目录快照同批（契约 §4.4）。 */
                m_directories[item.index] = item.directory;
                /* 内嵌歌词快照同批（契约 §4.6）：空串 = 无歌词 / 空白 / 被拒。 */
                m_lyrics[item.index]      = item.lyrics;
            }
            auto iter          = m_trackNames.find(m_currentIndex);
            m_currentTrackName = (iter != m_trackNames.end()) ? iter->second : std::string();
        }
        if (m_callbacks) {
            m_callbacks->onPlaylistChanged(tracks);
        }
    }

    void onMusicPlayerError(sdk::ErrorCode code, const std::string &detail, int index,
                            const std::string &path, const std::string &traceId) override
    {
        if (m_callbacks) {
            m_callbacks->onError(static_cast<ErrorCode>(code), detail, index, path, traceId);
        }
    }

    uint64_t duration() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_duration;
    }

    uint64_t position() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_position;
    }

    std::string currentTrackName() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_currentTrackName;
    }

    /* 契约 §4.3：只读发布点快照，不入队、不碰队列线程 ⇒ 可从回调内调用。
       越界与未知同为 0。 */
    uint64_t trackDuration(int index) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto iter = m_durations.find(index);
        return (iter != m_durations.end()) ? iter->second : 0;
    }

    std::string trackDirectory(int index) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto iter = m_directories.find(index);
        return (iter != m_directories.end()) ? iter->second : std::string();
    }

    /* 契约 §4.6：只读发布点快照，不入队、不碰队列线程 ⇒ 可从回调内调用。
       越界 / 未知 / 无标签 / 空白 / 被拒一律空串。 */
    std::string trackLyrics(int index) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        auto iter = m_lyrics.find(index);
        return (iter != m_lyrics.end()) ? iter->second : std::string();
    }

private:
    PlayerCallbacks *m_callbacks;
    mutable std::mutex m_mutex;
    std::map<int, std::string> m_trackNames;
    std::map<int, uint64_t> m_durations;
    std::map<int, std::string> m_directories;
    std::map<int, std::string> m_lyrics;
    std::string m_currentTrackName;
    uint64_t m_duration = 0;
    uint64_t m_position = 0;
    int m_currentIndex  = -1;
};

class Player::Impl {
public:
    Impl(PlayerCallbacks *callbacks, const PlayerConfig &config)
        : m_adapter(callbacks)
        , m_logDir(config.logDirectory)
    {
        sdk::SdkLogConfig logConfig;
        logConfig.directory = config.logDirectory;
        sdk::InitializeLogging(logConfig);

        m_player = std::make_shared<sdk::MusicPlayer>(&m_adapter, m_logDir);
        m_player->setAutoSkipOnError(config.autoSkipOnError);
    }

    ~Impl() = default;

    void addMusicDirectory(const std::string &path) { m_player->addMusicDir(path); }

    void play() { m_player->play(); }

    void pause() { m_player->pause(); }

    void stop() { m_player->stop(); }

    void seek(uint64_t positionMs) { m_player->setPosition(positionMs); }

    void next() { m_player->next(); }

    void previous() { m_player->previous(); }

    void setCurrentTrack(int index) { m_player->setCurrentIndex(index); }

    void addTrack(const std::string &path) { m_player->addTrack(path); }

    void removeTrack(int index) { m_player->removeTrack(index); }

    void clearPlaylist() { m_player->clearPlaylist(); }

    void moveTrack(int from, int to) { m_player->moveTrack(from, to); }

    void setPlaylistOrder(const std::vector<int> &order) { m_player->setPlaylistOrder(order); }

    int trackCount() const { return m_player->getMusicCount(); }

    PlayerState state() const
    {
        auto s = m_player->state();
        switch (s) {
        case sdk::MusicPlayerState::PlayingState:
            return PlayerState::Playing;
        case sdk::MusicPlayerState::PausedState:
            return PlayerState::Paused;
        case sdk::MusicPlayerState::StoppedState:
            return PlayerState::Stopped;
        }
        return PlayerState::Stopped;
    }

    uint64_t duration() const { return m_adapter.duration(); }

    uint64_t position() const { return m_adapter.position(); }

    uint64_t trackDuration(int index) const { return m_adapter.trackDuration(index); }

    std::string trackDirectory(int index) const { return m_adapter.trackDirectory(index); }

    std::string trackLyrics(int index) const { return m_adapter.trackLyrics(index); }

    std::string currentTrackName() const { return m_adapter.currentTrackName(); }

    void setPlaybackMode(PlaybackMode mode)
    {
        switch (mode) {
        case PlaybackMode::Sequential:
            m_player->setPlaybackMode(sdk::MusicPlaybackMode::Sequential);
            break;
        case PlaybackMode::Loop:
            m_player->setPlaybackMode(sdk::MusicPlaybackMode::Loop);
            break;
        case PlaybackMode::Random:
            m_player->setPlaybackMode(sdk::MusicPlaybackMode::Random);
            break;
        case PlaybackMode::SingleOnce:
            m_player->setPlaybackMode(sdk::MusicPlaybackMode::CurrentItemOnce);
            break;
        case PlaybackMode::SingleLoop:
            m_player->setPlaybackMode(sdk::MusicPlaybackMode::CurrentItemInLoop);
            break;
        }
    }

    PlaybackMode playbackMode() const
    {
        switch (m_player->playbackMode()) {
        case sdk::MusicPlaybackMode::Sequential:
            return PlaybackMode::Sequential;
        case sdk::MusicPlaybackMode::Loop:
            return PlaybackMode::Loop;
        case sdk::MusicPlaybackMode::Random:
            return PlaybackMode::Random;
        case sdk::MusicPlaybackMode::CurrentItemOnce:
            return PlaybackMode::SingleOnce;
        case sdk::MusicPlaybackMode::CurrentItemInLoop:
            return PlaybackMode::SingleLoop;
        }
        return PlaybackMode::Sequential;
    }

    void setAutoSkipOnError(bool enabled) { m_player->setAutoSkipOnError(enabled); }

    bool autoSkipOnError() const { return m_player->autoSkipOnError(); }

    void setVolume(int percent) { m_player->setVolume(percent); }

    int volume() const { return m_player->volume(); }

    void setMuted(bool muted) { m_player->setMuted(muted); }

    bool muted() const { return m_player->muted(); }

private:
    PlayerCallbacksAdapter m_adapter;
    std::shared_ptr<sdk::MusicPlayer> m_player;
    std::string m_logDir;
};

Player::Player(PlayerCallbacks *callbacks, const PlayerConfig &config)
    : m_impl(new Impl(callbacks, config))
{
}

Player::~Player() = default;

void Player::addMusicDirectory(const std::string &path)
{
    m_impl->addMusicDirectory(path);
}

void Player::play()
{
    m_impl->play();
}

void Player::pause()
{
    m_impl->pause();
}

void Player::stop()
{
    m_impl->stop();
}

void Player::seek(uint64_t positionMs)
{
    m_impl->seek(positionMs);
}

void Player::next()
{
    m_impl->next();
}

void Player::previous()
{
    m_impl->previous();
}

void Player::setCurrentTrack(int index)
{
    m_impl->setCurrentTrack(index);
}

int Player::trackCount() const
{
    return m_impl->trackCount();
}

void Player::addTrack(const std::string &path)
{
    m_impl->addTrack(path);
}

void Player::removeTrack(int index)
{
    m_impl->removeTrack(index);
}

void Player::clearPlaylist()
{
    m_impl->clearPlaylist();
}

void Player::moveTrack(int from, int to)
{
    m_impl->moveTrack(from, to);
}

void Player::setPlaylistOrder(const std::vector<int> &order)
{
    m_impl->setPlaylistOrder(order);
}

PlayerState Player::state() const
{
    return m_impl->state();
}

uint64_t Player::duration() const
{
    return m_impl->duration();
}

uint64_t Player::position() const
{
    return m_impl->position();
}

uint64_t Player::trackDuration(int index) const
{
    return m_impl->trackDuration(index);
}

std::string Player::trackDirectory(int index) const
{
    return m_impl->trackDirectory(index);
}

std::string Player::trackLyrics(int index) const
{
    return m_impl->trackLyrics(index);
}

std::string Player::currentTrackName() const
{
    return m_impl->currentTrackName();
}

void Player::setPlaybackMode(PlaybackMode mode)
{
    m_impl->setPlaybackMode(mode);
}

PlaybackMode Player::playbackMode() const
{
    return m_impl->playbackMode();
}

void Player::setAutoSkipOnError(bool enabled)
{
    m_impl->setAutoSkipOnError(enabled);
}

bool Player::autoSkipOnError() const
{
    return m_impl->autoSkipOnError();
}

void Player::setVolume(int percent)
{
    m_impl->setVolume(percent);
}

int Player::volume() const
{
    return m_impl->volume();
}

void Player::setMuted(bool muted)
{
    m_impl->setMuted(muted);
}

bool Player::muted() const
{
    return m_impl->muted();
}

} // namespace soundbridge
