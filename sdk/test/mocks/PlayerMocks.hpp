#pragma once

#include "../../MusicPlayer.h"
#include "../include/soundbridge/player.h"
#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

class MockPlayerCallbacks : public soundbridge::PlayerCallbacks {
public:
    std::atomic<int> state_change_count { 0 };
    std::atomic<int> track_change_count { 0 };
    std::atomic<int> duration_change_count { 0 };
    std::atomic<int> position_change_count { 0 };
    std::atomic<int> playlist_change_count { 0 };
    std::atomic<int> error_count { 0 };
    std::atomic<int> last_track_index { -1 };
    std::atomic<uint64_t> last_duration { 0 };
    std::atomic<uint64_t> last_position { 0 };

    mutable std::mutex mutex;
    std::string last_trace_id;
    std::map<int, std::string> track_names;
    // #72：状态序列要按到达顺序留档，才能断言「相邻状态不重复」。
    std::vector<soundbridge::PlayerState> state_sequence;
    // #86 / T01：六个回调按到达顺序留档，供「曲目三连」「error→state」等契约判据复用。
    std::vector<std::string> event_sequence;
    // #88 / T03：位置值序列，用于断言同曲单调 / 换曲归零 / seek 合法回退。
    std::vector<uint64_t> position_values;
    // 标量由回调线程写、测试线程读，且读点不在锁内 ⇒ 必须是原子（#336）。
    std::atomic<soundbridge::PlayerState> last_state { soundbridge::PlayerState::Stopped };
    std::atomic<soundbridge::ErrorCode> last_error_code { soundbridge::ErrorCode::Unknown };
    std::string last_error_detail;
    std::atomic<int> last_error_track_index { -1 };
    std::string last_error_path;

    void reset()
    {
        state_change_count    = 0;
        track_change_count    = 0;
        duration_change_count = 0;
        position_change_count = 0;
        playlist_change_count = 0;
        error_count           = 0;
        last_track_index      = -1;
        last_duration         = 0;
        last_position         = 0;
        {
            std::lock_guard<std::mutex> lock(mutex);
            last_trace_id.clear();
            track_names.clear();
            state_sequence.clear();
            event_sequence.clear();
            position_values.clear();
        }
        last_state.store(soundbridge::PlayerState::Stopped);
    }

    void onStateChanged(soundbridge::PlayerState state) override
    {
        // 发布序：先在锁内入列，再写标量与计数。反序会让「标量/计数」超前于序列，
        // 于是「等计数、读序列」或「谓词读标量、断言读序列」的判据能拿到尚未入列的值（#336/#334）。
        std::lock_guard<std::mutex> lock(mutex);
        state_sequence.push_back(state);
        event_sequence.push_back("state");
        last_state.store(state);
        state_change_count.fetch_add(1);
    }

    std::vector<soundbridge::PlayerState> stateSequence() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return state_sequence;
    }

    std::vector<std::string> eventSequence() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return event_sequence;
    }

    std::vector<uint64_t> positionValues() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return position_values;
    }

    // 找不到返回 events.size()；调用方可用它断言两个事件的先后。
    static size_t firstEvent(const std::vector<std::string> &events, const std::string &name)
    {
        for (size_t i = 0; i < events.size(); ++i) {
            if (events[i] == name) {
                return i;
            }
        }
        return events.size();
    }

    static size_t countEvents(const std::vector<std::string> &events, const std::string &name)
    {
        size_t n = 0;
        for (size_t i = 0; i < events.size(); ++i) {
            if (events[i] == name) {
                ++n;
            }
        }
        return n;
    }

    std::map<int, std::string> playlistSnapshot() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return track_names;
    }

    // string 无法原子化：按 #336 的规范，只在锁内写、只通过持锁访问器读。
    std::string errorDetail() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return last_error_detail;
    }

    void onTrackChanged(int index) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("track");
        last_track_index.store(index);
        track_change_count.fetch_add(1);
    }

    void onDurationChanged(uint64_t durationMs) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("duration");
        last_duration.store(durationMs);
        duration_change_count.fetch_add(1);
    }

    void onPositionChanged(uint64_t positionMs) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("position");
        position_values.push_back(positionMs);
        last_position.store(positionMs);
        position_change_count.fetch_add(1);
    }

    void onPlaylistChanged(const std::list<soundbridge::TrackInfo> &tracks) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("playlist");
        track_names.clear();
        for (const auto &track : tracks) {
            track_names[track.index] = track.name;
        }
        playlist_change_count.fetch_add(1);
    }

    void onError(soundbridge::ErrorCode code, const std::string &detail, int trackIndex,
                 const std::string &path, const std::string &traceId) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("error");
        last_error_code.store(code);
        last_error_detail      = detail;
        last_error_track_index.store(trackIndex);
        last_error_path        = path;
        last_trace_id          = traceId;
        error_count.fetch_add(1);
    }

    bool hasTrack(int index) const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return track_names.find(index) != track_names.end();
    }

    std::string getTrackName(int index) const
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = track_names.find(index);
        return (it != track_names.end()) ? it->second : std::string();
    }
};

class MockMusicPlayerListener : public sdk::MusicPlayerListener {
public:
    std::atomic<int> state_change_count { 0 };
    std::atomic<int> index_change_count { 0 };
    std::atomic<int> duration_change_count { 0 };
    std::atomic<int> position_change_count { 0 };
    std::atomic<int> list_change_count { 0 };
    std::atomic<int> error_count { 0 };
    std::atomic<int> last_current_index { -1 };
    std::atomic<uint64_t> last_duration { 0 };
    std::atomic<uint64_t> last_position { 0 };

    mutable std::mutex mutex;
    std::string last_trace_id;
    std::map<int, std::string> music_list;
    std::atomic<sdk::MusicPlayerState> last_state { sdk::MusicPlayerState::StoppedState };
    std::atomic<sdk::ErrorCode> last_error_code { sdk::ErrorCode::Unknown };
    std::string last_error_detail;
    // #86 / T01：内部 listener 也留一份事件序列，供错误路径顺序判据使用。
    std::vector<std::string> event_sequence;
    int last_error_index = -1;
    std::string last_error_path;

    void reset()
    {
        state_change_count    = 0;
        index_change_count    = 0;
        duration_change_count = 0;
        position_change_count = 0;
        list_change_count     = 0;
        error_count           = 0;
        last_current_index    = -1;
        last_duration         = 0;
        last_position         = 0;
        {
            std::lock_guard<std::mutex> lock(mutex);
            last_trace_id.clear();
            music_list.clear();
            event_sequence.clear();
        }
        last_state.store(sdk::MusicPlayerState::StoppedState);
    }

    // 一次持锁读两个量（规格 A-T2）：本类所有回调都在同一把 mutex 内先写标量
    // （last_current_index）再累加计数（index_change_count），因此持锁读到的两个值
    // 必然属于同一时刻。分两次 load() 会在读取间隙撕裂成「旧下标 + 新计数」，
    // 后续断言就会指向错误的量。
    struct IndexSnapshot
    {
        int index;
        int count;
    };

    IndexSnapshot indexSnapshot() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        IndexSnapshot snapshot;
        snapshot.index = last_current_index.load();
        snapshot.count = index_change_count.load();
        return snapshot;
    }

    void onMusicPlayerStateChanged(sdk::MusicPlayerState state) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("state");
        last_state.store(state);
        state_change_count.fetch_add(1);
    }

    void onMusicPlayerListCurrentIndexChanged(int index) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("track");
        last_current_index.store(index);
        index_change_count.fetch_add(1);
    }

    void onMusicPlayerDurationChanged(uint64_t durationMs) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("duration");
        last_duration.store(durationMs);
        duration_change_count.fetch_add(1);
    }

    void onMusicPlayerPositionChanged(uint64_t positionMs) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("position");
        last_position.store(positionMs);
        position_change_count.fetch_add(1);
    }

    void onMusicPlayerMusicListChanged(std::list<sdk::MusicIndex> tracks) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("playlist");
        music_list.clear();
        for (const auto &track : tracks) {
            music_list[track.index] = track.name;
        }
        list_change_count.fetch_add(1);
    }

    void onMusicPlayerError(sdk::ErrorCode code, const std::string &detail, int index,
                            const std::string &path, const std::string &traceId) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        event_sequence.push_back("error");
        last_error_code.store(code);
        last_error_detail = detail;
        last_error_index  = index;
        last_error_path   = path;
        last_trace_id     = traceId;
        error_count.fetch_add(1);
    }

    std::vector<std::string> eventSequence() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return event_sequence;
    }

    static size_t firstEvent(const std::vector<std::string> &events, const std::string &name)
    {
        for (size_t i = 0; i < events.size(); ++i) {
            if (events[i] == name) {
                return i;
            }
        }
        return events.size();
    }

    static size_t countEvents(const std::vector<std::string> &events, const std::string &name)
    {
        size_t n = 0;
        for (size_t i = 0; i < events.size(); ++i) {
            if (events[i] == name) {
                ++n;
            }
        }
        return n;
    }

    bool hasTrack(int index) const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return music_list.find(index) != music_list.end();
    }

    std::string getTrackName(int index) const
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = music_list.find(index);
        return (it != music_list.end()) ? it->second : std::string();
    }
};
