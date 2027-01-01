// Random 洗牌袋判据（ADR 0022 决策 1–13 / 契约 §4.2，票 #332）。
// 袋归 MusicPlayList 实例所有，观测面是 randomBagBuiltForTest() / randomBagForTest()
// 三态（未建 / 剩余 k 条保序 / 已空）；洗牌注入器只在本 TU 设、由 ScopedShuffle 析构
// 复位为 nullptr（真默认 std::shuffle，不是恒等空 lambda）。
#include "../fixtures/SyntheticWav.hpp"
#include "../fixtures/TempMediaDir.hpp"
#include <MusicPlayList.h>
#include <RandomBag.h>
#include <cstdint>
#include <doctest/doctest.h>
#include <functional>
#include <future>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace sdk;

namespace {

// 与 test_playlist_advance.cpp 的 TestPlayListCallback 同形，按票面要求在本 TU 内
// 复制一份（不跨 TU 链接）。多记一个 lastCurrentUid：J7 的「补位不落在本轮已播条目上」
// 只能按身份判定——删除即压缩重编号，index 会漂，uid 不会。
struct RecordingCallback : public MusicPlayListCallback {
    int currentBufCount     = 0;
    int lastCurrentIndex    = -1;
    uint64_t lastCurrentUid = 0;

    void putMusicPlayListCurBuf(MusicPropertiesPtr property) override
    {
        ++currentBufCount;
        lastCurrentIndex = property ? static_cast<int>(property->index) : -1;
        lastCurrentUid   = property ? property->uid : 0;
    }
    void updateMusicList(std::vector<MusicPropertiesPtr> &) override { }
    void onMusicPlayListError(ErrorCode, const std::string &, int, const std::string &) override { }
};

std::shared_ptr<MusicPlayList> makePlayList(RecordingCallback &callback)
{
    static WorkQueue workQueue;
    AudioSpec devSpec;
    devSpec.sampleRate     = 16000;
    devSpec.numChannel     = 1;
    devSpec.bytesPerSample = 2;
    devSpec.bitsPerSample  = 16;
    devSpec.format         = AudioFormatS16;

    return std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
}

std::shared_ptr<MusicPlayList> makePlayListWithTracks(RecordingCallback &callback,
                                                      const std::vector<std::string> &paths)
{
    std::shared_ptr<MusicPlayList> playlist = makePlayList(callback);
    for (size_t i = 0; i < paths.size(); ++i) {
        std::promise<void> done;
        playlist->addMusicWithNotify(paths[i], [&done]() { done.set_value(); });
        done.get_future().wait();
    }
    return playlist;
}

// 洗牌注入器 RAII（票面 §3，对齐 test_switch_pending.cpp 的 ScopedOpenDelay）：
// 钩子是实例成员（袋归实例所有）。析构传 nullptr 而不是空 lambda——空 lambda 是
// 「恒等洗牌」，nullptr 才是「走默认 std::shuffle」，混用会让 J10 的计数恒为 0。
class ScopedShuffle {
public:
    ScopedShuffle(MusicPlayList &playlist, std::function<void(std::vector<uint64_t> &)> fn)
        : m_playlist(playlist)
    {
        m_playlist.setShuffleForTest(std::move(fn));
    }
    ~ScopedShuffle() { m_playlist.setShuffleForTest(nullptr); }
    ScopedShuffle(const ScopedShuffle &)            = delete;
    ScopedShuffle &operator=(const ScopedShuffle &) = delete;

private:
    MusicPlayList &m_playlist;
};

std::vector<uint64_t> uidsFor(MusicPlayList &playlist, const std::vector<size_t> &indices)
{
    std::vector<uint64_t> uids;
    uids.reserve(indices.size());
    for (size_t i = 0; i < indices.size(); ++i) {
        uids.push_back(playlist.trackUidForTest(indices[i]));
    }
    return uids;
}

// doctest 不打印 std::vector：失败信息里手写 uid 序列，变异验证要能抄到断言原文。
std::string describeUids(const std::vector<uint64_t> &uids)
{
    std::ostringstream out;
    out << '[';
    for (size_t i = 0; i < uids.size(); ++i) {
        if (i != 0) {
            out << ',';
        }
        out << uids[i];
    }
    out << ']';
    return out.str();
}

bool containsUid(const std::vector<uint64_t> &uids, uint64_t uid)
{
    for (size_t i = 0; i < uids.size(); ++i) {
        if (uids[i] == uid) {
            return true;
        }
    }
    return false;
}

} // namespace

// 能红变异：RandomBag::rebuild() 去掉「排除 currentUid」的判定（把 currentUid 也入袋）⇒
// 袋里含当前曲，本套件 9 例 / 21 断言判红（#357 res，消息含 CHECK( 9 == 8 )）。
TEST_SUITE("randomShuffleBag")
{
    // J1：D1 的结构性质——一轮内不重复。不开注入（票面禁区）：恒等排列会把旧实现
    // 退化成顺序前进，反而永不重复，M1 被掩盖。真实 std::shuffle 下旧实现的假通过率
    // 只有 (9)!/9^9 ≈ 0.094%。
    TEST_CASE("random bag visits every other track once before repeating")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(10, path));
        REQUIRE(playlist->getMusicCount() == 10);
        REQUIRE(playlist->setCurrentIndexSync(9));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);

        std::set<int> visited;
        for (int step = 1; step <= 9; ++step) {
            REQUIRE_MESSAGE(playlist->advanceToNextTrack(), "第 " << step << " 次段末前进被拒绝");
            visited.insert(callback.lastCurrentIndex);
        }
        std::set<int> expected;
        for (int index = 0; index < 9; ++index) {
            expected.insert(index);
        }
        // 9 次落点恰好等于 {0..8}：既无重复，也不含起点 9。
        CHECK_MESSAGE(visited == expected,
                      "9 次前进的访问集合大小 " << visited.size() << "，期望恰好 9（0..8）");
    }

    // J2：余量恰减 1 且永不回升。即使 J1 因概率侥幸未变红（0.094%），M1 在这里
    // 必然变红：每次前进都重洗会让余量回到 8 而不是一路降到 0。
    TEST_CASE("random bag shrinks by one on each advance")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(10, path));
        REQUIRE(playlist->getMusicCount() == 10);
        REQUIRE(playlist->setCurrentIndexSync(9));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);

        const size_t expectedAfterStep[] = { 8, 7, 6, 5, 4, 3, 2, 1, 0 };
        for (int step = 0; step < 9; ++step) {
            REQUIRE_MESSAGE(playlist->advanceToNextTrack(),
                            "第 " << (step + 1) << " 次段末前进被拒绝");
            const size_t remaining = playlist->randomBagForTest().size();
            CHECK_MESSAGE(remaining == expectedAfterStep[step],
                          "第 " << (step + 1) << " 次前进后袋余量 " << remaining << "，期望 "
                                << expectedAfterStep[step]);
        }
    }

    // J3：建袋内容 = 全集减当前，且首次前进落点是袋首。
    TEST_CASE("random bag excludes the current track at build time")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(5, path));
        REQUIRE(playlist->getMusicCount() == 5);

        const std::vector<uint64_t> uids = uidsFor(*playlist, { 0, 1, 2, 3, 4 });

        std::vector<std::vector<uint64_t>> captures;
        ScopedShuffle shuffle(*playlist, [&captures](std::vector<uint64_t> &bag) {
            captures.push_back(bag); // 恒等：收到的向量就是建袋序
        });

        REQUIRE(playlist->setCurrentIndexSync(4));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        REQUIRE(playlist->advanceToNextTrack());

        REQUIRE_MESSAGE(captures.size() == 1, "建袋应恰好调用一次洗牌注入器");
        const std::vector<uint64_t> built = { uids[0], uids[1], uids[2], uids[3] };
        CHECK_MESSAGE(captures.back() == built,
                      "建袋序 " << describeUids(captures.back()) << "，期望 " << describeUids(built)
                                << "（全集减当前 index 4）");
        CHECK_MESSAGE(callback.lastCurrentIndex == 0,
                      "首次前进落点 " << callback.lastCurrentIndex << "，期望 0（袋首）");
        const std::vector<uint64_t> remaining = { uids[1], uids[2], uids[3] };
        CHECK_MESSAGE(playlist->randomBagForTest() == remaining,
                      "剩余袋 " << describeUids(playlist->randomBagForTest()) << "，期望 "
                                << describeUids(remaining));
        CHECK_MESSAGE(containsUid(playlist->randomBagForTest(), uids[4]) == false,
                      "剩余袋不得含建袋时的当前 uid " << uids[4]);
    }

    // J4：删除按 uid 剔除，其余保序，「下一条待取」不前移。
    TEST_CASE("removing a track drops its uid and keeps the rest in order")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(5, path));
        REQUIRE(playlist->getMusicCount() == 5);

        std::vector<uint64_t> uids = uidsFor(*playlist, { 0, 1, 2, 3, 4 });
        // 恒等注入：袋序 == 列表序，落点可逐步判定（nullptr 才是默认洗牌，这里不是）。
        ScopedShuffle shuffle(*playlist, [](std::vector<uint64_t> &) {});

        REQUIRE(playlist->setCurrentIndexSync(0));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        REQUIRE(playlist->advanceToNextTrack());
        REQUIRE(callback.lastCurrentIndex == 1);
        const std::vector<uint64_t> beforeRemoval = uidsFor(*playlist, { 2, 3, 4 });
        REQUIRE_MESSAGE(playlist->randomBagForTest() == beforeRemoval,
                        "前置：删除前剩余袋应是 " << describeUids(beforeRemoval));

        // 删的是非当前条目（index 2 是 uid2，当前是 index 1）。
        CHECK(playlist->removeTrackSync(2) == PlaylistEditOutcome::RemovedOther);
        const std::vector<uint64_t> expected = { uids[3], uids[4] };
        CHECK_MESSAGE(playlist->randomBagForTest() == expected,
                      "删除后剩余袋 " << describeUids(playlist->randomBagForTest()) << "，期望 "
                                      << describeUids(expected) << "（保序、游标不前移）");
        CHECK_MESSAGE(callback.lastCurrentIndex == 1,
                      "删除非当前条目后当前仍是 index 1，实际 " << callback.lastCurrentIndex);
    }

    // J5：进 Random、显式导航都不建袋（决策 1）。
    TEST_CASE("entering random, next and previous do not build the bag")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(2, path));
        REQUIRE(playlist->getMusicCount() == 2);

        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == false, "进入 Random 本身不得建袋");

        CHECK(playlist->nextSync());
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == false, "nextSync 不得建袋");

        CHECK(playlist->previousSync());
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == false, "previousSync 不得建袋");

        CHECK(playlist->setCurrentIndexSync(0));
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == false, "setCurrentIndexSync 不得建袋");
    }

    // J5b：切出 Random 即丢弃（决策 5），切回视为新一轮——仍为「未建」。
    TEST_CASE("leaving random discards the bag")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(2, path));
        REQUIRE(playlist->getMusicCount() == 2);

        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        REQUIRE(playlist->advanceToNextTrack());
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == true, "段末前进后袋应已建");

        playlist->setPlaybackMode(MusicPlaybackMode::Sequential);
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == false, "切出 Random 后观测面应回到未建");
        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == false,
                      "切回 Random 视为新一轮，仍应是未建");
    }

    // J6：快照制（决策 8）——本轮新增不尾追，下一次重洗才纳入。
    TEST_CASE("tracks added mid-round join only after the next reshuffle")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(5, path));
        REQUIRE(playlist->getMusicCount() == 5);

        std::vector<std::vector<uint64_t>> captures;
        ScopedShuffle shuffle(*playlist,
                              [&captures](std::vector<uint64_t> &bag) { captures.push_back(bag); });

        REQUIRE(playlist->setCurrentIndexSync(0));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        REQUIRE(playlist->advanceToNextTrack());

        std::promise<void> added;
        playlist->addMusicWithNotify(path, [&added]() { added.set_value(); });
        added.get_future().wait();
        REQUIRE(playlist->getMusicCount() == 6);
        const uint64_t newUid = playlist->trackUidForTest(5);

        const std::vector<uint64_t> expectedInRound = uidsFor(*playlist, { 2, 3, 4 });
        CHECK_MESSAGE(playlist->randomBagForTest() == expectedInRound,
                      "新增后当前袋 " << describeUids(playlist->randomBagForTest()) << "，期望 "
                                      << describeUids(expectedInRound));
        CHECK_MESSAGE(containsUid(playlist->randomBagForTest(), newUid) == false,
                      "本轮新增的 uid 不得立即入袋");

        // 抽空本轮快照（uid2、uid3、uid4），下一次前进撞空重洗。
        for (int step = 0; step < 3; ++step) {
            REQUIRE(playlist->advanceToNextTrack());
        }
        REQUIRE_MESSAGE(playlist->randomBagForTest().empty(), "本轮快照应已抽空");
        REQUIRE(playlist->advanceToNextTrack());
        REQUIRE_MESSAGE(captures.size() >= 2, "撞空应触发一次重洗");
        CHECK_MESSAGE(containsUid(captures.back(), newUid),
                      "重洗集合 " << describeUids(captures.back()) << " 应含新增 uid " << newUid);
    }

    // J7：删除当前曲目后的补位从袋取（决策 9；S2「补位复用袋」）。
    TEST_CASE("seat replacement after removing the current track comes from the bag")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(5, path));
        REQUIRE(playlist->getMusicCount() == 5);

        std::vector<uint64_t> uids = uidsFor(*playlist, { 0, 1, 2, 3, 4 });
        // 恒等注入：袋序 == 列表序，落点可逐步判定（nullptr 才是默认洗牌，这里不是）。
        ScopedShuffle shuffle(*playlist, [](std::vector<uint64_t> &) {});

        REQUIRE(playlist->setCurrentIndexSync(0));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        REQUIRE(playlist->advanceToNextTrack());
        REQUIRE(playlist->advanceToNextTrack());
        REQUIRE_MESSAGE(callback.lastCurrentUid == uids[2],
                        "前置：两次前进后当前应是 uid2，实际 " << callback.lastCurrentUid);
        const std::vector<uint64_t> beforeRemoval = uidsFor(*playlist, { 3, 4 });
        REQUIRE_MESSAGE(playlist->randomBagForTest() == beforeRemoval,
                        "前置：本轮剩余袋应是 " << describeUids(beforeRemoval));

        // 删掉当前条目（uid2）：补位必须从袋首取，不得另洗全集，也不得落在本轮已播上。
        CHECK(playlist->removeTrackSync(2) == PlaylistEditOutcome::CurrentReplaced);
        CHECK_MESSAGE(callback.lastCurrentUid == uids[3],
                      "补位落点 uid=" << callback.lastCurrentUid << "，期望袋首 " << uids[3]);
        const std::set<uint64_t> played = { uids[0], uids[1], uids[2] };
        CHECK_MESSAGE(played.count(callback.lastCurrentUid) == 0,
                      "补位落在了本轮已播条目 uid=" << callback.lastCurrentUid);
        // 删除即压缩：原 index 3 的条目落到 index 2，故落点下标是 2 而不是 3。
        CHECK_MESSAGE(callback.lastCurrentIndex == 2,
                      "补位落点 index=" << callback.lastCurrentIndex << "，期望 2（原第 4 条）");
        const std::vector<uint64_t> afterReplacement = { uids[4] };
        CHECK_MESSAGE(playlist->randomBagForTest() == afterReplacement,
                      "补位后剩余袋 " << describeUids(playlist->randomBagForTest()) << "，期望 "
                                      << describeUids(afterReplacement));
    }

    // J8：自动跳过在 Random 下取袋首，不是顺序环（决策 11 / D4）。
    TEST_CASE("auto skip under random takes the bag head, not the sequential ring")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(3, path));
        REQUIRE(playlist->getMusicCount() == 3);

        std::vector<uint64_t> uids = uidsFor(*playlist, { 0, 1, 2 });
        // 恒等注入：袋序 == 列表序，落点可逐步判定（nullptr 才是默认洗牌，这里不是）。
        ScopedShuffle shuffle(*playlist, [](std::vector<uint64_t> &) {});

        REQUIRE(playlist->setCurrentIndexSync(0));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        REQUIRE(playlist->advanceToNextTrack());
        REQUIRE_MESSAGE(callback.lastCurrentUid == uids[1], "前置：当前应是 uid1");

        // 回到 index 0；袋剩余只剩 uid2。顺序环会给出 (0+1)%3 = 1，袋给出 2。
        REQUIRE(playlist->setCurrentIndexSync(0));
        const std::vector<uint64_t> remaining = { uids[2] };
        REQUIRE_MESSAGE(playlist->randomBagForTest() == remaining,
                        "前置：剩余袋应是 " << describeUids(remaining));

        REQUIRE(playlist->skipToNextPlayable());
        CHECK_MESSAGE(callback.lastCurrentIndex == 2,
                      "自动跳过落点 " << callback.lastCurrentIndex << "，期望 2（袋首）");
        CHECK_MESSAGE(callback.lastCurrentIndex != 1,
                      "自动跳过走了顺序环（落点 1），Random 下不允许第二候选来源");
    }

    // J9：失败条目取到即跳过并消耗（决策 10），袋空即止，本轮不再出现。
    TEST_CASE("a failed track is skipped and consumed for the rest of the round")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(3, path));
        REQUIRE(playlist->getMusicCount() == 3);

        std::vector<uint64_t> uids = uidsFor(*playlist, { 0, 1, 2 });
        // 恒等注入：袋序 == 列表序，落点可逐步判定（nullptr 才是默认洗牌，这里不是）。
        ScopedShuffle shuffle(*playlist, [](std::vector<uint64_t> &) {});

        REQUIRE(playlist->setCurrentIndexSync(0));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        REQUIRE(playlist->advanceToNextTrack());
        REQUIRE_MESSAGE(callback.lastCurrentUid == uids[1], "前置：当前应是 uid1");
        const std::vector<uint64_t> remaining = { uids[2] };
        REQUIRE_MESSAGE(playlist->randomBagForTest() == remaining,
                        "前置：剩余袋应是 " << describeUids(remaining));

        playlist->markTrackFailed(uids[2]);
        // 袋里只剩失败条目：取到即消耗，袋空即止（失败链不中途重洗）。
        CHECK_MESSAGE(playlist->advanceToNextTrack() == false,
                      "唯一的候选是失败条目，段末前进应返回 false");
        CHECK_MESSAGE(callback.lastCurrentUid == uids[1],
                      "失败条目不应成为当前，实际 uid=" << callback.lastCurrentUid);
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == true, "袋应保持已建（已抽空）");
        CHECK_MESSAGE(playlist->randomBagForTest().empty(), "失败条目应已被消耗");

        // 下一次前进撞空重洗：失败条目重新纳入，但排在恒等序的 uid0 之后。
        REQUIRE_MESSAGE(playlist->advanceToNextTrack(), "重洗后应有可播候选");
        CHECK_MESSAGE(callback.lastCurrentUid == uids[0],
                      "重洗后落点 uid=" << callback.lastCurrentUid << "，期望 uid0");
        CHECK_MESSAGE(callback.lastCurrentUid != uids[2],
                      "本轮失败条目被重新取为当前（应被再次跳过）");
    }

    // J10：建袋一次、撞空重洗、切出再切回重建（决策 1/4/5）。setPlaybackMode 不动袋
    // （#331 的硬约束：API 线程零分配、零洗牌），但模式代次让切出即失效——即使中间没有
    // 任何袋操作 / 观测，切回后也不会复活旧袋。这里仍断言观测面回到未建，锁住可判定形态
    // （同 J5b）。
    TEST_CASE("bag builds once, reshuffles on empty, rebuilds after re-entry")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(3, path));
        REQUIRE(playlist->getMusicCount() == 3);

        int shuffleCount = 0;
        ScopedShuffle shuffle(*playlist, [&shuffleCount](std::vector<uint64_t> &) {
            ++shuffleCount; // spy：恒等排列，只计数
        });

        REQUIRE(playlist->setCurrentIndexSync(0));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);

        REQUIRE(playlist->advanceToNextTrack());
        CHECK_MESSAGE(shuffleCount == 1, "首次前进建袋应洗牌 1 次，实际 " << shuffleCount);

        REQUIRE(playlist->advanceToNextTrack());
        CHECK_MESSAGE(shuffleCount == 1, "袋内取牌不得重洗，实际 " << shuffleCount);

        REQUIRE(playlist->advanceToNextTrack());
        CHECK_MESSAGE(shuffleCount == 2, "袋空重洗应累计 2 次，实际 " << shuffleCount);

        playlist->setPlaybackMode(MusicPlaybackMode::Sequential);
        // 模式代次让切出即失效；这里仍断言观测面回到未建。
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == false, "切出 Random 后观测面应回到未建");
        playlist->setPlaybackMode(MusicPlaybackMode::Random);

        REQUIRE(playlist->advanceToNextTrack());
        CHECK_MESSAGE(shuffleCount == 3, "切回 Random 后首次前进应重建，实际 " << shuffleCount);
    }

    // J11：单条列表的显式退化（决策 13 / S6）——重播该条并返回 true。
    TEST_CASE("single track random advance replays the track")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(1, path));
        REQUIRE(playlist->getMusicCount() == 1);

        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        CHECK_MESSAGE(playlist->advanceToNextTrack() == true,
                      "单条列表的 Random 段末前进应返回 true（重播）");
        CHECK_MESSAGE(callback.lastCurrentIndex == 0,
                      "落点 " << callback.lastCurrentIndex << "，期望仍是该条 0");
    }

    // 契约 §4.5：整序不改变洗牌袋成员（袋以 uid 记账，重洗集合不因整序改变）。
    // 能红变异：MusicPlayList::setPlaylistOrderSync 在 publishPlaylist() 前插入
    // m_randomBag.clear();
    TEST_CASE("setPlaylistOrder keeps random bag members unchanged")
    {
        TempMediaDir temp("randombag");
        const std::string path = temp.write("music.wav", makeToneWavBytes(3));
        REQUIRE_MESSAGE(!path.empty(), "cannot synthesize wav fixture");

        RecordingCallback callback;
        std::shared_ptr<MusicPlayList> playlist
            = makePlayListWithTracks(callback, std::vector<std::string>(4, path));
        REQUIRE(playlist->getMusicCount() == 4);

        REQUIRE(playlist->setCurrentIndexSync(0));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        REQUIRE(playlist->advanceToNextTrack());
        REQUIRE(playlist->randomBagBuiltForTest());

        const std::vector<uint64_t> bagBefore = playlist->randomBagForTest();
        CHECK_MESSAGE(bagBefore.size() == 2, "首次前进后剩余袋大小 " << bagBefore.size());

        CHECK(playlist->setPlaylistOrderSync({ 3, 2, 1, 0 }));
        CHECK_MESSAGE(playlist->randomBagBuiltForTest() == true, "整序不得清袋");
        CHECK_MESSAGE(playlist->randomBagForTest() == bagBefore,
                      "整序后袋 " << describeUids(playlist->randomBagForTest()) << "，期望 "
                                  << describeUids(bagBefore));
    }
}

// RandomBag 接口契约（ADR 0022）：袋是纯单线程状态机，用合成 uid 向量直接锁住
// 懒建 / 一次一条 / 袋空重洗 / 剩余段删除 / 快照代次失配丢弃 / 单条列表退化。
TEST_SUITE("RandomBag")
{
    TEST_CASE("pickNext builds lazily, excludes the current track and consumes one uid")
    {
        RandomBag bag;
        int shuffleCalls = 0;
        bag.setShuffle([&shuffleCalls](std::vector<uint64_t> &) { ++shuffleCalls; });

        uint64_t uid = 0;
        // mode != Random 不建袋、不出牌。
        CHECK(bag.pickNext({ 1, 2, 3, 4 }, 1, MusicPlaybackMode::Sequential, 7, true, uid)
              == false);
        CHECK(bag.built(MusicPlaybackMode::Random, 7) == false);
        CHECK(shuffleCalls == 0);

        CHECK(bag.pickNext({ 1, 2, 3, 4 }, 1, MusicPlaybackMode::Random, 7, true, uid) == true);
        CHECK(uid == 2);
        CHECK(shuffleCalls == 1);
        CHECK(bag.built(MusicPlaybackMode::Random, 7) == true);
        CHECK(bag.remaining(MusicPlaybackMode::Random, 7) == std::vector<uint64_t>({ 3, 4 }));
        bag.setShuffle(nullptr);
    }

    TEST_CASE("empty bag reshuffles only when allowReshuffle is set")
    {
        RandomBag bag;
        int shuffleCalls = 0;
        bag.setShuffle([&shuffleCalls](std::vector<uint64_t> &) { ++shuffleCalls; });

        uint64_t uid = 0;
        REQUIRE(bag.pickNext({ 10, 20 }, 10, MusicPlaybackMode::Random, 3, true, uid) == true);
        CHECK(uid == 20);
        CHECK(shuffleCalls == 1);
        CHECK(bag.remaining(MusicPlaybackMode::Random, 3).empty());

        // 袋空且不允许重洗：失败链在袋空处终止，注入器不再调用。
        CHECK(bag.pickNext({ 10, 20 }, 10, MusicPlaybackMode::Random, 3, false, uid) == false);
        CHECK(shuffleCalls == 1);

        // 允许重洗：恰好重洗一次并取首条。
        CHECK(bag.pickNext({ 10, 20 }, 10, MusicPlaybackMode::Random, 3, true, uid) == true);
        CHECK(uid == 20);
        CHECK(shuffleCalls == 2);
        bag.setShuffle(nullptr);
    }

    TEST_CASE("remove erases only the remaining segment and is idempotent")
    {
        RandomBag bag;
        bag.setShuffle([](std::vector<uint64_t> &) {});

        uint64_t uid = 0;
        REQUIRE(bag.pickNext({ 1, 2, 3, 4 }, 1, MusicPlaybackMode::Random, 5, true, uid) == true);
        CHECK(uid == 2);
        REQUIRE(bag.remaining(MusicPlaybackMode::Random, 5) == std::vector<uint64_t>({ 3, 4 }));

        // 已消耗前缀里的 uid 不参与删除：无操作。
        bag.remove(2, MusicPlaybackMode::Random, 5);
        CHECK(bag.remaining(MusicPlaybackMode::Random, 5) == std::vector<uint64_t>({ 3, 4 }));

        bag.remove(3, MusicPlaybackMode::Random, 5);
        CHECK(bag.remaining(MusicPlaybackMode::Random, 5) == std::vector<uint64_t>({ 4 }));
        bag.remove(3, MusicPlaybackMode::Random, 5); // 幂等
        CHECK(bag.remaining(MusicPlaybackMode::Random, 5) == std::vector<uint64_t>({ 4 }));
        bag.setShuffle(nullptr);
    }

    TEST_CASE("mode or generation mismatch discards the bag and forces a rebuild")
    {
        RandomBag bag;
        int shuffleCalls = 0;
        bag.setShuffle([&shuffleCalls](std::vector<uint64_t> &) { ++shuffleCalls; });

        uint64_t uid = 0;
        REQUIRE(bag.pickNext({ 1, 2, 3 }, 1, MusicPlaybackMode::Random, 7, true, uid) == true);
        REQUIRE(bag.built(MusicPlaybackMode::Random, 7) == true);

        // 模式失配：观测即真正丢弃，随后观测面回到未建。
        CHECK(bag.built(MusicPlaybackMode::Sequential, 7) == false);
        CHECK(bag.built(MusicPlaybackMode::Random, 7) == false);
        CHECK(bag.remaining(MusicPlaybackMode::Random, 7).empty());

        // 新代次下重建（注入器再调用一次）。
        REQUIRE(bag.pickNext({ 1, 2, 3 }, 1, MusicPlaybackMode::Random, 8, true, uid) == true);
        CHECK(uid == 2);
        CHECK(shuffleCalls == 2);

        // 代次失配同样丢弃。
        CHECK(bag.built(MusicPlaybackMode::Random, 9) == false);
        CHECK(bag.built(MusicPlaybackMode::Random, 8) == false);
        bag.setShuffle(nullptr);
    }

    TEST_CASE("single track list replays the current uid without reshaping the bag")
    {
        RandomBag bag;
        int shuffleCalls = 0;
        bag.setShuffle([&shuffleCalls](std::vector<uint64_t> &) { ++shuffleCalls; });

        uint64_t uid = 0;
        CHECK(bag.pickNext({ 5 }, 5, MusicPlaybackMode::Random, 1, true, uid) == true);
        CHECK(uid == 5);
        CHECK(shuffleCalls == 1); // 首次懒建只在空袋上洗一次
        CHECK(bag.built(MusicPlaybackMode::Random, 1) == true);

        CHECK(bag.pickNext({ 5 }, 5, MusicPlaybackMode::Random, 1, false, uid) == true);
        CHECK(uid == 5);
        CHECK(shuffleCalls == 1);
        bag.setShuffle(nullptr);
    }
}
