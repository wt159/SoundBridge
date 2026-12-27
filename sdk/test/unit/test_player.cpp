#include "../fixtures/SyntheticWav.hpp"
#include "../fixtures/TempMediaDir.hpp"
#include "../mocks/PlayerMocks.hpp"
#include <AudioCommon.hpp>
#include <MusicPlayList.h>
#include <chrono>
#include <doctest/doctest.h>
#include <future>
#include <thread>

namespace {

template <typename Predicate> bool waitFor(Predicate predicate, int timeoutMs, int stepMs = 10)
{
    for (int waited = 0; waited < timeoutMs; waited += stepMs) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));
    }
    return predicate();
}

void tickGapUs()
{
    const size_t t0 = Timer::getCurrentTimePoint<Timer::microsecond_t>();
    while (Timer::getCurrentTimePoint<Timer::microsecond_t>() - t0 < 3) { }
}

std::vector<std::string> sliceEvents(const std::vector<std::string> &events, size_t from)
{
    std::vector<std::string> out;
    for (size_t i = from; i < events.size(); ++i) {
        out.push_back(events[i]);
    }
    return out;
}

} // namespace

TEST_SUITE("PlayerCallbacks")
{
    TEST_CASE("MockPlayerCallbacks default values")
    {
        MockPlayerCallbacks callback;
        CHECK(callback.state_change_count == 0);
        CHECK(callback.track_change_count == 0);
        CHECK(callback.error_count == 0);
        CHECK(callback.last_track_index == -1);
    }

    TEST_CASE("MockPlayerCallbacks reset")
    {
        MockPlayerCallbacks callback;
        callback.error_count        = 5;
        callback.state_change_count = 3;
        callback.reset();
        CHECK(callback.error_count == 0);
        CHECK(callback.state_change_count == 0);
    }
}

TEST_SUITE("MusicPlayerListener")
{
    TEST_CASE("MockMusicPlayerListener default values")
    {
        MockMusicPlayerListener listener;
        CHECK(listener.state_change_count == 0);
        CHECK(listener.error_count == 0);
        CHECK(listener.last_current_index == -1);
    }

    TEST_CASE("MockMusicPlayerListener reset")
    {
        MockMusicPlayerListener listener;
        listener.error_count = 5;
        listener.reset();
        CHECK(listener.error_count == 0);
    }
}

TEST_SUITE("LegacyMusicPlayer")
{
    TEST_CASE("Default playback mode is sequential")
    {
        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        sdk::MusicPlayer player(&listener, logDir);
        CHECK(player.playbackMode() == sdk::MusicPlaybackMode::Sequential);
    }

    TEST_CASE("Set and verify playback mode")
    {
        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        sdk::MusicPlayer player(&listener, logDir);

        player.setPlaybackMode(sdk::MusicPlaybackMode::CurrentItemOnce);
        CHECK(player.playbackMode() == sdk::MusicPlaybackMode::CurrentItemOnce);

        player.setPlaybackMode(sdk::MusicPlaybackMode::CurrentItemInLoop);
        CHECK(player.playbackMode() == sdk::MusicPlaybackMode::CurrentItemInLoop);

        player.setPlaybackMode(sdk::MusicPlaybackMode::Random);
        CHECK(player.playbackMode() == sdk::MusicPlaybackMode::Random);

        player.setPlaybackMode(sdk::MusicPlaybackMode::Loop);
        CHECK(player.playbackMode() == sdk::MusicPlaybackMode::Loop);
    }

    TEST_CASE("Play without track reports error")
    {
        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        sdk::MusicPlayer player(&listener, logDir);

        player.play();

        auto start = std::chrono::steady_clock::now();
        while (listener.error_count == 0) {
            auto elapsed = std::chrono::steady_clock::now() - start;
            if (elapsed > std::chrono::milliseconds(3000)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        CHECK(listener.error_count > 0);
    }
}

TEST_SUITE("PublicPlayer")
{
    TEST_CASE("Default playback mode is sequential")
    {
        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);
        CHECK(player.playbackMode() == soundbridge::PlaybackMode::Sequential);
    }

    TEST_CASE("Set and verify playback mode")
    {
        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        player.setPlaybackMode(soundbridge::PlaybackMode::SingleOnce);
        CHECK(player.playbackMode() == soundbridge::PlaybackMode::SingleOnce);

        player.setPlaybackMode(soundbridge::PlaybackMode::SingleLoop);
        CHECK(player.playbackMode() == soundbridge::PlaybackMode::SingleLoop);

        player.setPlaybackMode(soundbridge::PlaybackMode::Random);
        CHECK(player.playbackMode() == soundbridge::PlaybackMode::Random);

        player.setPlaybackMode(soundbridge::PlaybackMode::Loop);
        CHECK(player.playbackMode() == soundbridge::PlaybackMode::Loop);
    }

    TEST_CASE("Play without track reports error")
    {
        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        player.play();

        auto start = std::chrono::steady_clock::now();
        while (callback.error_count == 0) {
            auto elapsed = std::chrono::steady_clock::now() - start;
            if (elapsed > std::chrono::milliseconds(3000)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        CHECK(callback.error_count > 0);
    }

    TEST_CASE("Add music directory loads tracks")
    {
        // 目录加载曾经整个依赖 music/：原来的守卫只是「目录里有没有素材」的探测，失败就裸
        // return。改成自建目录 + 自造两个 wav，「扫描到几个」才是判据。
        TempMediaDir temp("playerdir");
        const std::string first  = temp.write("first.wav", makeToneWavBytes(2));
        const std::string second = temp.write("second.wav", makeToneWavBytes(2));
        REQUIRE_MESSAGE(!first.empty(), "cannot synthesize first.wav");
        REQUIRE_MESSAGE(!second.empty(), "cannot synthesize second.wav");

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        player.addMusicDirectory(temp.dir());

        auto start = std::chrono::steady_clock::now();
        while (player.trackCount() < 2) {
            auto elapsed = std::chrono::steady_clock::now() - start;
            if (elapsed > std::chrono::milliseconds(5000)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }

        CHECK_MESSAGE(player.trackCount() == 2,
                      "目录里放了 2 个 wav，扫到 " << player.trackCount() << " 个");
    }

    /* 契约 §4.3：按条时长读的是 onPlaylistChanged 发布点建的快照。
       端到端覆盖「探测期时长 → updateMusicList → 适配器快照 → Player::trackDuration」。 */
    TEST_CASE("Track duration snapshot is readable per index")
    {
        TempMediaDir temp("playerduration");
        const std::string first  = temp.write("first.wav", makeToneWavBytes(2));
        const std::string second = temp.write("second.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!first.empty(), "cannot synthesize first.wav");
        REQUIRE_MESSAGE(!second.empty(), "cannot synthesize second.wav");

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        /* 越界一律 0：列表还是空的时候就已经成立，无需等待扫描。 */
        CHECK(player.trackDuration(-1) == 0);
        CHECK(player.trackDuration(0) == 0);

        player.addMusicDirectory(temp.dir());
        auto start = std::chrono::steady_clock::now();
        while (player.trackCount() < 2) {
            auto elapsed = std::chrono::steady_clock::now() - start;
            if (elapsed > std::chrono::milliseconds(5000)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        REQUIRE_MESSAGE(player.trackCount() == 2, "扫到 " << player.trackCount() << " 个");

        /* 2 s / 3 s 素材：两条都有非零标称时长，合计至少 4 s（不假设扫描顺序）。 */
        CHECK(player.trackDuration(0) > 0);
        CHECK(player.trackDuration(1) > 0);
        CHECK(player.trackDuration(0) + player.trackDuration(1) >= 4000);
        CHECK(player.trackDuration(2) == 0);
    }

    /* 契约 §4.4：按条目录读的是同一批发布点快照；端到端覆盖
       「FileProperties::fileDir → updateMusicList → 适配器快照 → Player::trackDirectory」。 */
    TEST_CASE("Track directory snapshot is readable per index")
    {
        TempMediaDir temp("playerdir");
        const std::string first  = temp.write("first.wav", makeToneWavBytes(2));
        const std::string second = temp.write("second.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!first.empty(), "cannot synthesize first.wav");
        REQUIRE_MESSAGE(!second.empty(), "cannot synthesize second.wav");

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        /* 越界一律空串：列表还是空的时候就已经成立。 */
        CHECK(player.trackDirectory(-1).empty());
        CHECK(player.trackDirectory(0).empty());

        player.addMusicDirectory(temp.dir());
        auto start = std::chrono::steady_clock::now();
        while (player.trackCount() < 2) {
            auto elapsed = std::chrono::steady_clock::now() - start;
            if (elapsed > std::chrono::milliseconds(5000)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        REQUIRE_MESSAGE(player.trackCount() == 2, "扫到 " << player.trackCount() << " 个");

        /* 两条在同一目录：目录逐字相同、非空、分隔符已归一为 '/'、含末尾 '/'。 */
        std::string expected = temp.dir();
        for (size_t i = 0; i < expected.size(); ++i) {
            if (expected[i] == '\\') {
                expected[i] = '/';
            }
        }
        if (expected.empty() || expected[expected.size() - 1] != '/') {
            expected += '/';
        }
        CHECK(player.trackDirectory(0) == expected);
        CHECK(player.trackDirectory(1) == expected);
        CHECK(player.trackDirectory(2).empty());
        CHECK(player.trackDirectory(-1).empty());
    }

    /* 契约 §4.7：整条曲目记录一次取齐，字段与按条单字段查询一致；空表 / 越界返回默认值。 */
    TEST_CASE("Track records snapshot carries every field and matches single-field queries")
    {
        TempMediaDir temp("playerrecord");
        const std::string first  = temp.write("first.wav", makeToneWavBytes(2));
        const std::string second = temp.write("second.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!first.empty(), "cannot synthesize first.wav");
        REQUIRE_MESSAGE(!second.empty(), "cannot synthesize second.wav");

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        /* 快照尚未发布：整表为空，按条返回默认记录。 */
        CHECK(player.trackRecords().empty());
        const soundbridge::TrackRecord empty = player.trackRecord(0);
        CHECK(empty.index == -1);
        CHECK(empty.name.empty());
        CHECK(empty.id.empty());
        CHECK(empty.durationMs == 0);
        CHECK(empty.directory.empty());
        CHECK(empty.lyrics.empty());

        player.addMusicDirectory(temp.dir());
        auto start = std::chrono::steady_clock::now();
        while (player.trackCount() < 2) {
            auto elapsed = std::chrono::steady_clock::now() - start;
            if (elapsed > std::chrono::milliseconds(5000)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        REQUIRE_MESSAGE(player.trackCount() == 2, "扫到 " << player.trackCount() << " 个");

        const std::vector<soundbridge::TrackRecord> records = player.trackRecords();
        REQUIRE(records.size() == 2);
        const std::map<int, std::string> names = callback.playlistSnapshot();
        for (int i = 0; i < 2; ++i) {
            const soundbridge::TrackRecord &record = records[static_cast<size_t>(i)];
            const soundbridge::TrackRecord single  = player.trackRecord(i);
            CHECK(record.index == i);
            CHECK(record.name == names.at(i));
            CHECK(record.id == single.id);
            CHECK(record.durationMs == player.trackDuration(i));
            CHECK(record.durationMs > 0);
            CHECK(record.directory == player.trackDirectory(i));
            CHECK(!record.directory.empty());
            CHECK(record.lyrics == player.trackLyrics(i));
            CHECK(record.lyrics.empty());
            CHECK(single.index == record.index);
            CHECK(single.name == record.name);
            CHECK(single.durationMs == record.durationMs);
            CHECK(single.directory == record.directory);
            CHECK(single.lyrics == record.lyrics);
        }
        const soundbridge::TrackRecord outOfRange = player.trackRecord(2);
        CHECK(outOfRange.index == -1);
        CHECK(outOfRange.name.empty());
        CHECK(outOfRange.id.empty());
        CHECK(outOfRange.durationMs == 0);
        CHECK(outOfRange.directory.empty());
        CHECK(outOfRange.lyrics.empty());
    }

    /* 契约 §4.4 的空串第一条：URL 来源的 fileDir 是 URL 前缀而非目录。
       判定点是 FileProperties::parseFileName（与扩展名剥离共用同一处前缀检查）。 */
    TEST_CASE("URL sources are marked so the directory channel stays empty")
    {
        sdk::FileProperties http;
        http.fullPath = "http://host/a/x.mp3?token=1";
        http.parseFileName();
        CHECK(http.urlSource);
        CHECK(http.fileDir == "http://host/a/");
        CHECK(http.fileName == "x.mp3");

        sdk::FileProperties local;
        local.fullPath = "D:/music/a/x.mp3";
        local.parseFileName();
        CHECK_FALSE(local.urlSource);
        CHECK(local.fileDir == "D:/music/a/");
    }

    TEST_CASE("Position starts at zero")
    {
        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        CHECK(player.position() == 0);
    }

    // 能红变异：Player::setAutoSkipOnError 实参 enabled → !enabled
    TEST_CASE("autoSkipOnError config and runtime setter match facade")
    {
        {
            MockPlayerCallbacks callback;
            soundbridge::PlayerConfig config;
            config.logDirectory    = "./log";
            config.autoSkipOnError = false;
            soundbridge::Player player(&callback, config);
            CHECK(player.autoSkipOnError() == false);
            player.setAutoSkipOnError(true);
            CHECK(player.autoSkipOnError() == true);
            player.setAutoSkipOnError(false);
            CHECK(player.autoSkipOnError() == false);
        }
        {
            MockPlayerCallbacks callback;
            soundbridge::PlayerConfig config;
            config.logDirectory = "./log";
            soundbridge::Player player(&callback, config);
            CHECK(player.autoSkipOnError() == true);
        }
    }

    // 能红变异：Impl::setVolume 的 percent = 0 → percent = 100
    TEST_CASE("volume and mute clamp and stay orthogonal on facade")
    {
        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        player.setVolume(30);
        CHECK(player.volume() == 30);
        player.setVolume(-5);
        CHECK(player.volume() == 0);
        player.setVolume(150);
        CHECK(player.volume() == 100);
        player.setVolume(40);
        player.setMuted(true);
        CHECK(player.muted() == true);
        CHECK(player.volume() == 40);
        player.setMuted(false);
        CHECK(player.muted() == false);
        CHECK(player.volume() == 40);
    }

    // 能红变异：Player::next 转发 m_impl->next() → m_impl->previous()
    TEST_CASE("next previous and SingleLoop navigation on three tracks")
    {
        TempMediaDir temp("pubNavThree");
        const std::string p0 = temp.write("a.wav", makeToneWavBytes(2));
        const std::string p1 = temp.write("b.wav", makeToneWavBytes(2));
        const std::string p2 = temp.write("c.wav", makeToneWavBytes(2));
        REQUIRE(!p0.empty());
        REQUIRE(!p1.empty());
        REQUIRE(!p2.empty());

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        player.addTrack(p0);
        REQUIRE(
            waitFor([&callback]() { return callback.playlist_change_count.load() >= 1; }, 3000));
        player.addTrack(p1);
        REQUIRE(
            waitFor([&callback]() { return callback.playlist_change_count.load() >= 2; }, 3000));
        player.addTrack(p2);
        REQUIRE(
            waitFor([&callback]() { return callback.playlist_change_count.load() >= 3; }, 3000));
        REQUIRE(waitFor([&callback]() { return callback.track_change_count.load() >= 1; }, 3000));
        REQUIRE(callback.last_track_index.load() == 0);

        const int tcBase = callback.track_change_count.load();
        player.previous();
        REQUIRE(waitFor(
            [&callback, tcBase]() { return callback.track_change_count.load() >= tcBase + 1; },
            2000));
        CHECK(callback.last_track_index.load() == 2);

        player.next();
        REQUIRE(waitFor(
            [&callback, tcBase]() { return callback.track_change_count.load() >= tcBase + 2; },
            2000));
        CHECK(callback.last_track_index.load() == 0);

        player.setPlaybackMode(soundbridge::PlaybackMode::SingleLoop);
        player.next();
        REQUIRE(waitFor(
            [&callback, tcBase]() { return callback.track_change_count.load() >= tcBase + 3; },
            2000));
        CHECK(callback.last_track_index.load() == 1);

        CHECK(callback.track_change_count.load() == tcBase + 3);
        CHECK(callback.state_change_count.load() == 0);
        CHECK(player.state() == soundbridge::PlayerState::Stopped);
    }

    // 能红变异：clearPlaylistSync 的 m_musicListProperties.empty() → false
    TEST_CASE("clearPlaylist on empty list is idempotent without callbacks")
    {
        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        const int plBase    = callback.playlist_change_count.load();
        const int tcBase    = callback.track_change_count.load();
        const int scBase    = callback.state_change_count.load();
        const int erBase    = callback.error_count.load();
        const size_t evBase = callback.eventSequence().size();

        player.clearPlaylist();
        tickGapUs();
        player.play();
        REQUIRE(waitFor([&callback, erBase]() { return callback.error_count.load() >= erBase + 1; },
                        3000));

        CHECK(callback.playlist_change_count.load() - plBase == 0);
        CHECK(callback.track_change_count.load() - tcBase == 0);
        CHECK(callback.state_change_count.load() - scBase == 0);
        CHECK(player.trackCount() == 0);
        CHECK(callback.error_count.load() - erBase == 1);
        CHECK(callback.last_error_code.load() == soundbridge::ErrorCode::PlayerNoCurrent);
        CHECK(sliceEvents(callback.eventSequence(), evBase)
              == std::vector<std::string> { "error" });
    }

    // 能红变异：clearPlaylistSync 的 publishPlaylist() → m_count.store(0)
    TEST_CASE("clearPlaylist on non-empty stopped list publishes PL then SC once")
    {
        TempMediaDir temp("pubClearStopped");
        const std::string p0 = temp.write("a.wav", makeToneWavBytes(2));
        const std::string p1 = temp.write("b.wav", makeToneWavBytes(2));
        REQUIRE(!p0.empty());
        REQUIRE(!p1.empty());

        MockPlayerCallbacks callback;
        soundbridge::PlayerConfig config;
        config.logDirectory = "./log";
        soundbridge::Player player(&callback, config);

        player.addTrack(p0);
        REQUIRE(
            waitFor([&callback]() { return callback.playlist_change_count.load() >= 1; }, 3000));
        player.addTrack(p1);
        REQUIRE(
            waitFor([&callback]() { return callback.playlist_change_count.load() >= 2; }, 3000));
        REQUIRE(waitFor([&callback]() { return callback.track_change_count.load() >= 1; }, 3000));

        const int plBase    = callback.playlist_change_count.load();
        const int tcBase    = callback.track_change_count.load();
        const int scBase    = callback.state_change_count.load();
        const int erBase    = callback.error_count.load();
        const size_t evBase = callback.eventSequence().size();

        player.clearPlaylist();
        REQUIRE(waitFor(
            [&callback, scBase]() { return callback.state_change_count.load() >= scBase + 1; },
            3000));
        player.play();
        REQUIRE(waitFor([&callback, erBase]() { return callback.error_count.load() >= erBase + 1; },
                        3000));

        CHECK(callback.playlist_change_count.load() - plBase == 1);
        CHECK(callback.track_change_count.load() - tcBase == 0);
        CHECK(callback.state_change_count.load() - scBase == 1);
        CHECK(player.trackCount() == 0);
        CHECK(callback.playlistSnapshot().empty());
        CHECK(callback.last_error_code.load() == soundbridge::ErrorCode::PlayerNoCurrent);
        CHECK(sliceEvents(callback.eventSequence(), evBase)
              == std::vector<std::string>({ "playlist", "state", "error" }));
    }
}

TEST_SUITE("MusicPlayerVolume")
{
    // 音量语义（ADR 0013 / 规格 §8.5）：钳制与「静音不改取值」都是纯状态，不用起播。
    TEST_CASE("volume defaults to 100 and clamps out-of-range values")
    {
        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        sdk::MusicPlayer player(&listener, logDir);

        CHECK(player.volume() == 100);
        CHECK_FALSE(player.muted());

        player.setVolume(-5);
        CHECK(player.volume() == 0);

        player.setVolume(150);
        CHECK(player.volume() == 100);

        player.setVolume(37);
        CHECK(player.volume() == 37);
    }

    TEST_CASE("muting keeps the volume value")
    {
        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        sdk::MusicPlayer player(&listener, logDir);

        player.setVolume(42);
        player.setMuted(true);
        CHECK(player.muted());
        CHECK(player.volume() == 42);

        player.setMuted(false);
        CHECK_FALSE(player.muted());
        CHECK(player.volume() == 42);
    }
}
