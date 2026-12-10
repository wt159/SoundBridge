#include "../fixtures/SyntheticWav.hpp"
#include "../fixtures/TempMediaDir.hpp"
#include "../mocks/PlayerMocks.hpp"
#include <AudioCommon.hpp>
#include <MusicPlayList.h>
#include <doctest/doctest.h>
#include <future>
#include <thread>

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
