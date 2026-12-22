#include "LogApi.h"
#include "MusicPlayer.h"
#include "soundbridge/player.h"
#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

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
            m_currentIndex = index;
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
        // 发布点唯一快照（GLOSSARY「曲目列表快照」）：按列表顺序整批写入一份条目表，
        // TrackInfo 列表与各按条查询都从这份表派生，不再拆成四张按 index 的镜像表。
        std::vector<sdk::MusicIndex> snapshot(list.begin(), list.end());
        std::list<TrackInfo> tracks;
        if (m_callbacks) {
            for (const auto &item : snapshot) {
                TrackInfo info;
                info.index = item.index;
                info.name  = item.name;
                info.id    = item.id;
                tracks.push_back(info);
            }
        }
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_tracks = std::move(snapshot);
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
        const sdk::MusicIndex *item = findTrackLocked(m_currentIndex);
        return (item != nullptr) ? item->name : std::string();
    }

    /* 契约 §4.3：只读发布点快照，不入队、不碰队列线程 ⇒ 可从回调内调用。
       越界与未知同为 0。 */
    uint64_t trackDuration(int index) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const sdk::MusicIndex *item = findTrackLocked(index);
        return (item != nullptr) ? item->durationMs : 0;
    }

    std::string trackDirectory(int index) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const sdk::MusicIndex *item = findTrackLocked(index);
        return (item != nullptr) ? item->directory : std::string();
    }

    /* 契约 §4.6：只读发布点快照，不入队、不碰队列线程 ⇒ 可从回调内调用。
       越界 / 未知 / 无标签 / 空白 / 被拒一律空串。 */
    std::string trackLyrics(int index) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const sdk::MusicIndex *item = findTrackLocked(index);
        return (item != nullptr) ? item->lyrics : std::string();
    }

    /* 契约 §4.7：整条记录一次取齐；越界返回默认记录。只读同一份发布点快照。 */
    TrackRecord trackRecord(int index) const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const sdk::MusicIndex *item = findTrackLocked(index);
        return (item != nullptr) ? toRecord(*item) : TrackRecord();
    }

    /* 契约 §4.7：整表一次读取；按快照已有的列表顺序（index 升序）返回。 */
    std::vector<TrackRecord> trackRecords() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::vector<TrackRecord> records;
        records.reserve(m_tracks.size());
        for (const auto &item : m_tracks) {
            records.push_back(toRecord(item));
        }
        return records;
    }

private:
    static TrackRecord toRecord(const sdk::MusicIndex &item)
    {
        TrackRecord record;
        record.index      = item.index;
        record.name       = item.name;
        record.id         = item.id;
        record.durationMs = item.durationMs;
        record.directory  = item.directory;
        record.lyrics     = item.lyrics;
        return record;
    }

    /* 快照按 index 升序且与列表位置同序（MusicPlayList 入列 / 删除压缩 / 重排都按位置
       重编号）；返回的表项指针只在持 m_mutex 时有效。 */
    const sdk::MusicIndex *findTrackLocked(int index) const
    {
        auto iter = std::lower_bound(m_tracks.begin(), m_tracks.end(), index,
                                     [](const sdk::MusicIndex &item, int value) {
                                         return item.index < value;
                                     });
        return (iter != m_tracks.end() && iter->index == index) ? &(*iter) : nullptr;
    }

    PlayerCallbacks *m_callbacks;
    mutable std::mutex m_mutex;
    std::vector<sdk::MusicIndex> m_tracks;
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

    TrackRecord trackRecord(int index) const { return m_adapter.trackRecord(index); }

    std::vector<TrackRecord> trackRecords() const { return m_adapter.trackRecords(); }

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

TrackRecord Player::trackRecord(int index) const
{
    return m_impl->trackRecord(index);
}

std::vector<TrackRecord> Player::trackRecords() const
{
    return m_impl->trackRecords();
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
