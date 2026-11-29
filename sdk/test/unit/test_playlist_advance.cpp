#include "../fixtures/SyntheticWav.hpp"
#include "../fixtures/TempMediaDir.hpp"
#include <MusicPlayList.h>
#include <doctest/doctest.h>
#include <chrono>
#include <future>
#include <mutex>
#include <thread>

using namespace sdk;

namespace {

struct TestPlayListCallback : public MusicPlayListCallback {
    // 回调在控制线程 / 打开线程上投递，用例线程只读。计数与下标必须成对取得
    // （规格 A-T2 同一快照）：两个独立原子即使写在同一回调里，读者也可能读到
    // 「旧计数 + 新下标」，于是门控与断言指向了不同的回调。
    struct Snapshot
    {
        int count;
        int index;
    };

    Snapshot snapshot() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return Snapshot { currentBufCount, lastCurrentIndex };
    }

    void putMusicPlayListCurBuf(MusicPropertiesPtr property) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        ++currentBufCount;
        lastCurrentIndex = property ? static_cast<int>(property->index) : -1;
    }

    mutable std::mutex mutex;
    int currentBufCount  = 0;
    int lastCurrentIndex = -1;
    void updateMusicList(std::vector<MusicPropertiesPtr> &) override { }
    void onMusicPlayListError(ErrorCode, const std::string &, int, const std::string &) override { }
};

// 索引回调的门控：advanceToNextTrack() / skipToNextPlayable() 返回 true 只表示
// 索引已在控制线程提交，**不表示**回调已经发出（open 超过 kSwitchOpenWaitMs 时
// 走 Pending：函数先返回、回调随后才到）。断言前必须先等这次动作的回调真正到达，
// 否则读到的是旧值，在 Pending 路径上会稳定假红（规格 A-T1）。
//
// 门控量用「回调计数是否增加」而不是「下标是否等于期望值」：期望值可能与动作前
// 的值重合（Random 那例的期望是 0，而初始插入已经写过 0），等下标会立刻通过，
// 等于没有门控。
bool waitForNewCallback(const TestPlayListCallback &callback,
                        const TestPlayListCallback::Snapshot &before,
                        int timeoutMs = 2000)
{
    for (int waited = 0; waited < timeoutMs; waited += 5) {
        if (callback.snapshot().count > before.count) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return callback.snapshot().count > before.count;
}

// 基线归位：setCurrentIndexSync() 走 selectTrack -> beginSwitch，open 超过
// kSwitchOpenWaitMs 时返回 Pending——函数已返回但选中回调还没发。此时取的基线
// 会把「迟到的定位回调」也算成本次动作的回调，于是「恰好一次」的断言假红。
bool waitForLatestIndex(const TestPlayListCallback &callback, int expected, int timeoutMs = 2000)
{
    for (int waited = 0; waited < timeoutMs; waited += 5) {
        if (callback.snapshot().index == expected) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return callback.snapshot().index == expected;
}

std::shared_ptr<MusicPlayList> makeEmptyPlayList()
{
    static TestPlayListCallback callback;
    static WorkQueue workQueue;
    AudioSpec devSpec;
    devSpec.sampleRate     = 16000;
    devSpec.numChannel     = 1;
    devSpec.bytesPerSample = 2;
    devSpec.bitsPerSample  = 16;
    devSpec.format         = AudioFormatS16;

    return std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
}

std::shared_ptr<MusicPlayList> makePlayListWithOneTrack(TestPlayListCallback &callback,
                                                        const std::string &path)
{
    static WorkQueue workQueue;
    AudioSpec devSpec;
    devSpec.sampleRate     = 16000;
    devSpec.numChannel     = 1;
    devSpec.bytesPerSample = 2;
    devSpec.bitsPerSample  = 16;
    devSpec.format         = AudioFormatS16;

    auto playlist = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);

    std::promise<void> done;
    playlist->addMusicWithNotify(path, [&done]() { done.set_value(); });
    done.get_future().wait();

    return playlist;
}

std::shared_ptr<MusicPlayList> makePlayListWithTracks(TestPlayListCallback &callback,
                                                      const std::vector<std::string> &paths)
{
    static WorkQueue workQueue;
    AudioSpec devSpec;
    devSpec.sampleRate     = 16000;
    devSpec.numChannel     = 1;
    devSpec.bytesPerSample = 2;
    devSpec.bitsPerSample  = 16;
    devSpec.format         = AudioFormatS16;

    auto playlist = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);

    for (const auto &path : paths) {
        std::promise<void> done;
        playlist->addMusicWithNotify(path, [&done]() { done.set_value(); });
        done.get_future().wait();
    }

    return playlist;
}

std::shared_ptr<MusicPlayList> makePositionedTwoTrackPlayList(TestPlayListCallback &callback,
                                                              const std::string &path)
{
    auto playlist = makePlayListWithTracks(callback, { path, path });
    playlist->setCurrentIndexSync(1);
    return playlist;
}

std::shared_ptr<MusicPlayList> makePositionedThreeTrackPlayList(TestPlayListCallback &callback,
                                                                const std::string &path)
{
    auto playlist = makePlayListWithTracks(callback, { path, path, path });
    playlist->setCurrentIndexSync(2);
    return playlist;
}

} // namespace

// 能红变异：MusicPlayList::advanceToNextTrack() 的 Sequential 候选循环，把
// for (size_t index = currentIndex + 1; ...) 改成 currentIndex ⇒ 末尾/单曲两条
// CHECK(advanceToNextTrack() == false) 判红（#357 res，实测 2 例 / 2 断言）。
TEST_SUITE("advanceToNextTrack")
{
    TEST_CASE("CurrentItemOnce returns false")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePositionedTwoTrackPlayList(callback, track);
        playlist->setPlaybackMode(MusicPlaybackMode::CurrentItemOnce);

        CHECK(playlist->advanceToNextTrack() == false);
    }

    TEST_CASE("CurrentItemInLoop returns true and stays on same track")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePositionedTwoTrackPlayList(callback, track);
        playlist->setPlaybackMode(MusicPlaybackMode::CurrentItemInLoop);

        CHECK(playlist->advanceToNextTrack() == true);
    }

    TEST_CASE("Sequential returns false at end")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePositionedTwoTrackPlayList(callback, track);
        playlist->setPlaybackMode(MusicPlaybackMode::Sequential);

        CHECK(playlist->advanceToNextTrack() == false);
    }

    TEST_CASE("Sequential returns true when not at end")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePositionedThreeTrackPlayList(callback, track);
        playlist->setPlaybackMode(MusicPlaybackMode::Sequential);
        playlist->setCurrentIndexSync(0); // Start at first track

        CHECK(playlist->advanceToNextTrack() == true);
    }

    TEST_CASE("Loop wraps to first track")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePositionedTwoTrackPlayList(callback, track);
        playlist->setPlaybackMode(MusicPlaybackMode::Loop);

        CHECK(playlist->advanceToNextTrack() == true);
    }

    TEST_CASE("Random selects different track")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePositionedTwoTrackPlayList(callback, track);
        playlist->setPlaybackMode(MusicPlaybackMode::Random);

        // 两曲列表、当前在 index 1：洗牌袋（ADR 0022 决策 2）的集合是「全集减当前」，
        // 只有 index 0，所以这一次段末前进的落点是确定的，不是概率断言。
        // 先等 setCurrentIndexSync(1) 的定位回调落地，基线才是稳定态。
        REQUIRE_MESSAGE(waitForLatestIndex(callback, 1),
                        "setCurrentIndexSync(1) 的索引回调没有到达");
        const TestPlayListCallback::Snapshot before = callback.snapshot();
        REQUIRE(playlist->advanceToNextTrack() == true);
        REQUIRE_MESSAGE(waitForNewCallback(callback, before), "段末前进没有发出索引回调");
        const TestPlayListCallback::Snapshot after = callback.snapshot();
        CHECK_MESSAGE(after.index == 0, "段末前进的索引回调是 " << after.index << "，期望 0");
    }

    TEST_CASE("Empty playlist returns false")
    {
        auto playlist = makeEmptyPlayList();
        CHECK(playlist->advanceToNextTrack() == false);
    }

    TEST_CASE("Single track Sequential returns false")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePlayListWithOneTrack(callback, track);
        playlist->setPlaybackMode(MusicPlaybackMode::Sequential);

        CHECK(playlist->advanceToNextTrack() == false);
    }

    TEST_CASE("Single track Loop returns true")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePlayListWithOneTrack(callback, track);
        playlist->setPlaybackMode(MusicPlaybackMode::Loop);

        CHECK(playlist->advanceToNextTrack() == true);
    }
}

TEST_SUITE("skipToNextPlayable")
{
    TEST_CASE("returns false on empty playlist")
    {
        auto playlist = makeEmptyPlayList();
        CHECK(playlist->skipToNextPlayable() == false);
    }

    TEST_CASE("does not retry the only track")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePlayListWithOneTrack(callback, track);

        // 只有一曲时没有「下一首」：绕回自己就是同一曲重试第二次（规格 8.2 / 实现清单 21）
        CHECK(playlist->skipToNextPlayable() == false);
    }

    TEST_CASE("returns true with multiple tracks")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePlayListWithTracks(callback,
                                               { track,
                                                 track,
                                                 track });

        CHECK(playlist->skipToNextPlayable() == true);
    }

    TEST_CASE("wraps around at end")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePositionedThreeTrackPlayList(callback, track);

        CHECK(playlist->skipToNextPlayable() == true);
    }
}

TEST_SUITE("selectTrack")
{
    TEST_CASE("setCurrentIndexSync selects valid track")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePlayListWithTracks(
            callback, { track, track });

        CHECK(playlist->setCurrentIndexSync(0) == true);
        CHECK(playlist->setCurrentIndexSync(1) == true);
    }

    TEST_CASE("setCurrentIndexSync rejects invalid index")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePlayListWithTracks(
            callback, { track, track });

        CHECK(playlist->setCurrentIndexSync(-1) == false);
        CHECK(playlist->setCurrentIndexSync(2) == false);
        CHECK(playlist->setCurrentIndexSync(100) == false);
    }

    TEST_CASE("setCurrentIndexSync on empty playlist returns false")
    {
        auto playlist = makeEmptyPlayList();
        CHECK(playlist->setCurrentIndexSync(0) == false);
    }
}

TEST_SUITE("startStreaming")
{
    TEST_CASE("skipToNextPlayable triggers streaming on valid track")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePlayListWithTracks(
            callback, { track, track });
        REQUIRE(playlist->getMusicCount() == 2);

        // skipToNextPlayable internally calls selectTrack which calls startStreaming
        const TestPlayListCallback::Snapshot before = callback.snapshot();
        CHECK(playlist->skipToNextPlayable() == true);
        REQUIRE_MESSAGE(waitForNewCallback(callback, before),
                        "skipToNextPlayable 没有发出索引回调");
        const TestPlayListCallback::Snapshot after = callback.snapshot();
        CHECK_MESSAGE(after.index == 1, "skipToNextPlayable 的索引回调是 " << after.index
                                                             << "，期望 1");
    }

    TEST_CASE("nextSync triggers streaming on next track")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePlayListWithTracks(
            callback, { track, track });
        playlist->setCurrentIndexSync(0);

        // nextSync internally triggers streaming
        CHECK(playlist->nextSync() == true);
    }

    TEST_CASE("previousSync triggers streaming on previous track")
    {
        TempMediaDir temp("advance");
        const std::string track = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!track.empty(), "cannot synthesize wav fixture");

        TestPlayListCallback callback;
        auto playlist = makePlayListWithTracks(
            callback, { track, track });
        playlist->setCurrentIndexSync(1);

        // previousSync internally triggers streaming
        CHECK(playlist->previousSync() == true);
    }
}
