// pending 切换判据（ADR 0020 / 地图 #285）。
// 本机只有 NVMe SSD：慢介质用 FileSource::setOpenDelayForTest 注入（ADR 0011），
// 让 open 落到 50 ms 等待窗口之外，把「有界等待 + 后台续做」的每条分支变成可判定的：
// pending 提交、pending 失败、stop / 删目标作废、新意图顶替、补位重排、候选续做、
// play 意图。注入开关默认 0，测完由 RAII guard 归零。
#include "../fixtures/SyntheticWav.hpp"
#include "../fixtures/TempMediaDir.hpp"
#include "../fixtures/TestHelpers.hpp"
#include "../mocks/PlayerMocks.hpp"
#include <FileSource.h>
#include <IAudioDevice.h>
#include <MusicPlayList.h>
#include <MusicPlayer.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <doctest/doctest.h>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace sdk;

namespace {

// 进程级注入开关的 RAII guard：析构归零，不泄漏给同一二进制里的后续用例。
class ScopedOpenDelay {
public:
    explicit ScopedOpenDelay(uint32_t ms) { FileSource::setOpenDelayForTest(ms); }
    ~ScopedOpenDelay() { FileSource::setOpenDelayForTest(0); }
    ScopedOpenDelay(const ScopedOpenDelay &)            = delete;
    ScopedOpenDelay &operator=(const ScopedOpenDelay &) = delete;
};

// TC / 重开失败 / settlement 三类事件按发生顺序抄录。TC 与 settlement 都可能从
// 控制队列线程到达（pending 回投），加锁后读。
struct SwitchRecordingCallback : public MusicPlayListCallback {
    mutable std::mutex mutex;
    std::vector<int> currentIndexes; // 每次 TC 的载荷 index
    std::vector<ErrorCode> openFailures; // onPlaybackOpenFailed 的错误码
    std::vector<int> openFailureIndexes;
    std::vector<SwitchSettlement> settlements;
    std::vector<SwitchOrigin> settlementOrigins;
    // 每次 TC 发出时已经发过的 settlement 次数：用于断言「先 TC 后 settlement」次序。
    std::vector<size_t> settlementCountAtTc;

    void putMusicPlayListCurBuf(MusicPropertiesPtr property) override
    {
        if (property == nullptr) {
            return;
        }
        std::lock_guard<std::mutex> lock(mutex);
        currentIndexes.push_back(static_cast<int>(property->index));
        settlementCountAtTc.push_back(settlements.size());
    }
    void updateMusicList(std::vector<MusicPropertiesPtr> &) override { }
    void onMusicPlayListError(ErrorCode, const std::string &, int, const std::string &) override { }
    void onPlaybackOpenFailed(ErrorCode code, const std::string &, int index,
                              const std::string &) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        openFailures.push_back(code);
        openFailureIndexes.push_back(index);
    }
    void onPendingSwitchSettled(SwitchSettlement settlement, SwitchOrigin origin) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        settlements.push_back(settlement);
        settlementOrigins.push_back(origin);
    }

    std::vector<int> snapshotIndexes() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return currentIndexes;
    }
    size_t openFailureCount() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return openFailures.size();
    }
    size_t settlementCount() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return settlements.size();
    }
    size_t lastTcSettlementCount() const
    {
        std::lock_guard<std::mutex> lock(mutex);
        return settlementCountAtTc.empty() ? 0 : settlementCountAtTc.back();
    }
};

template <typename Predicate> bool waitFor(Predicate predicate, int timeoutMs, int stepMs = 20)
{
    for (int waited = 0; waited < timeoutMs; waited += stepMs) {
        if (predicate()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(stepMs));
    }
    return predicate();
}

using sb_test::writeBytes;

// 播放器把控制命令丢进工作队列异步执行，固定 sleep 容易跑在命令前面。
bool waitForState(MusicPlayer &player, MusicPlayerState want, int timeoutMs = 3000)
{
    return waitFor([&player, want]() { return player.state() == want; }, timeoutMs);
}

AudioSpec pendingTestSpec()
{
    AudioSpec devSpec;
    devSpec.sampleRate     = 16000;
    devSpec.numChannel     = 1;
    devSpec.bytesPerSample = 2;
    devSpec.bitsPerSample  = 16;
    devSpec.format         = AudioFormatS16;
    return devSpec;
}

// 纯内存设备替身（不依赖声卡 / SDL dummy，任何环境都不走 skipCase）：
// 立即排空（getQueuedBytes 恒 0，消费拍不被 256 KB 背压挡住），按「全零负载 / 非零负载」
// 分别计数 write，精确区分「消费旧 ring PCM」与「灌静音块」。所有状态一把锁保护。
class PendingSwitchFakeDevice : public IAudioDevice {
public:
    std::vector<AudDevPair> getDeviceList() override { return {}; }
    int getDeviceSpec(AudioSpec &spec) override
    {
        spec = pendingTestSpec();
        return 0;
    }
    int selectDevice(uint64_t) override { return -1; }
    int open() override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_open = true;
        ++m_openCalls;
        return 0;
    }
    int close() override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_open = false;
        ++m_closeCalls;
        return 0;
    }
    bool isOpen() const override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_open;
    }
    int start() override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_open) {
            return -1;
        }
        ++m_startCalls;
        return 0;
    }
    int stop() override { return 0; }
    int write(const void *data, size_t len) override
    {
        if (data == nullptr || len == 0) {
            return -1;
        }
        const unsigned char *bytes = static_cast<const unsigned char *>(data);
        bool allZero               = true;
        for (size_t i = 0; i < len; ++i) {
            if (bytes[i] != 0) {
                allZero = false;
                break;
            }
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_open) {
            return -1;
        }
        ++m_writeCalls;
        if (allZero) {
            ++m_zeroWriteCalls;
        } else {
            ++m_nonZeroWriteCalls;
        }
        return 0;
    }
    size_t getQueuedBytes() const override { return 0; }
    void clearQueue() override
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        ++m_clearQueueCalls;
    }

    size_t openCalls() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_openCalls;
    }
    size_t writeCalls() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_writeCalls;
    }
    size_t zeroWriteCalls() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_zeroWriteCalls;
    }
    size_t nonZeroWriteCalls() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_nonZeroWriteCalls;
    }
    size_t clearQueueCalls() const
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_clearQueueCalls;
    }

private:
    mutable std::mutex m_mutex;
    bool m_open                = false;
    size_t m_openCalls         = 0;
    size_t m_closeCalls        = 0;
    size_t m_startCalls        = 0;
    size_t m_writeCalls        = 0;
    size_t m_zeroWriteCalls    = 0;
    size_t m_nonZeroWriteCalls = 0;
    size_t m_clearQueueCalls   = 0;
};

// 排空控制队列：排在所有已投递任务之后执行一个标记任务。
void drainControlQueue(WorkQueue &workQueue)
{
    auto done = std::make_shared<std::atomic<bool>>(false);
    workQueue.asyncRunTask([done]() { done->store(true, std::memory_order_release); });
    waitFor([&done]() { return done->load(std::memory_order_acquire); }, 3000, 10);
}

} // namespace

// 能红变异：MusicPlayList::switchPending() 改成恒返回 false ⇒ 本套件多条用例判红（#357 res）。
TEST_SUITE("MusicPlayList Pending Switch")
{
    // ADR 0020 决策 1/2：超窗后意图已接受，commit 由 IO 结果回投触发；TC 只在
    // commit 时发出，等待期当前任务与选中项保持旧值。
    TEST_CASE("pending switch commits via the control queue and publishes selection once")
    {
        TempMediaDir temp("pendCommit");
        const std::vector<char> tone = makeToneWavBytes(1);
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(temp.file("t1.wav"), tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t1.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));
        const size_t tcBaseline = callback.snapshotIndexes().size();
        REQUIRE(callback.snapshotIndexes().back() == 0);

        ScopedOpenDelay delay(300);
        CHECK(playlist->nextSync() == true);
        CHECK(playlist->switchPending() == true);
        // 等待期不发布目标曲：TC 计数不变、当前任务仍是旧曲。
        CHECK(callback.snapshotIndexes().size() == tcBaseline);
        PlaybackTaskPtr duringWait = playlist->currentTask();
        REQUIRE(duringWait != nullptr);
        CHECK(duringWait->trackUid == playlist->trackUidForTest(0));

        // commit 后恰好一次 TC、指向新曲、任务已接管。
        REQUIRE(
            waitFor([&]() { return callback.snapshotIndexes().size() == tcBaseline + 1; }, 2000));
        CHECK(playlist->switchPending() == false);
        CHECK(callback.snapshotIndexes().back() == 1);
        PlaybackTaskPtr committed = playlist->currentTask();
        REQUIRE(committed != nullptr);
        CHECK(committed->trackUid == playlist->trackUidForTest(1));
        // 一次命令一个最终结果：settlement 恰好一次 Committed（User）。
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Committed);
        CHECK(callback.settlementOrigins.front() == SwitchOrigin::User);
    }

    // ADR 0020 决策 4 / #276：pending 重开失败只报一次错、不改播放状态、旧任务继续。
    TEST_CASE("pending open failure reports once and keeps the old task")
    {
        TempMediaDir temp("pendFail");
        const std::vector<char> tone = makeToneWavBytes(1);
        const std::string t1         = temp.file("t1.wav");
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(t1, tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(t1));
        REQUIRE(playlist->setCurrentIndexSync(0));
        const size_t tcBaseline = callback.snapshotIndexes().size();

        // 目标文件在入列之后、重开之前被删：open 在延迟之后失败。
        REQUIRE(std::remove(t1.c_str()) == 0);
        ScopedOpenDelay delay(300);
        CHECK(playlist->nextSync() == true);
        CHECK(playlist->switchPending() == true);

        REQUIRE(waitFor([&]() { return callback.openFailureCount() == 1; }, 2000));
        CHECK(callback.openFailures.front() == ErrorCode::FileOpenFailed);
        CHECK(callback.openFailureIndexes.front() == 1);
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Failed);
        CHECK(callback.settlementOrigins.front() == SwitchOrigin::User);
        CHECK(playlist->switchPending() == false);
        // 失败不改当前曲目：TC 计数不变，旧任务还活着（设备语义由播放器层保证）。
        CHECK(callback.snapshotIndexes().size() == tcBaseline);
        PlaybackTaskPtr task = playlist->currentTask();
        REQUIRE(task != nullptr);
        CHECK(task->trackUid == playlist->trackUidForTest(0));
    }

    // ADR 0020 决策 3：stop 作废在途切换；晚到的 IO 结果被代际守卫静默丢弃。
    TEST_CASE("stop cancels a pending switch and the late result is dropped")
    {
        TempMediaDir temp("pendStop");
        const std::vector<char> tone = makeToneWavBytes(1);
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(temp.file("t1.wav"), tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t1.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));
        const size_t tcBaseline = callback.snapshotIndexes().size();

        ScopedOpenDelay delay(300);
        CHECK(playlist->nextSync() == true);
        CHECK(playlist->switchPending() == true);
        playlist->stopCurrentTask();
        CHECK(playlist->switchPending() == false);
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Cancelled);
        CHECK(callback.settlementOrigins.front() == SwitchOrigin::User);

        // 300 ms 注入的 open 返回后，晚到的结果不得再建任务、不得发布 TC。
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        CHECK(callback.snapshotIndexes().size() == tcBaseline);
        CHECK(callback.settlementCount() == 1);
        CHECK(playlist->currentTask() == nullptr);
    }

    // ADR 0020 决策 3：再次切歌只保留最新目标；被顶替的 pending 不产生终态。
    TEST_CASE("a newer switch supersedes the pending one")
    {
        TempMediaDir temp("pendSup");
        const std::vector<char> tone = makeToneWavBytes(1);
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(temp.file("t1.wav"), tone));
        REQUIRE(writeBytes(temp.file("t2.wav"), tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t1.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t2.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));
        // 注意：addTrackSync 首条入列会发布 TC（空列表首发设当前），
        // setCurrentIndexSync(0) 又发一次；基线必须取在 pending 开始之前。
        const size_t tcBaseline = callback.snapshotIndexes().size();

        ScopedOpenDelay delay(300);
        CHECK(playlist->nextSync() == true); // 目标 t1：pending
        CHECK(playlist->switchPending() == true);
        // 执行器串行：t1 的在途 open 无法取消，t2 的请求在它返回后才开始服务。
        CHECK(playlist->setCurrentIndexSync(2) == true);
        CHECK(playlist->switchPending() == true);

        REQUIRE(
            waitFor([&]() { return callback.snapshotIndexes().size() == tcBaseline + 1; }, 3000));
        CHECK(playlist->switchPending() == false);
        CHECK(callback.snapshotIndexes().back() == 2);
        // 一次命令一个最终结果：被顶替者静默，只有 t2 的 Committed。
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Committed);
        CHECK(callback.openFailureCount() == 0);
    }

    // ADR 0020 决策 3：删除 pending 目标作废切换，晚到结果丢弃。
    TEST_CASE("removing the pending target cancels the switch")
    {
        TempMediaDir temp("pendRm");
        const std::vector<char> tone = makeToneWavBytes(1);
        const std::string t1         = temp.file("t1.wav");
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(t1, tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(t1));
        REQUIRE(playlist->setCurrentIndexSync(0));
        const size_t tcBaseline = callback.snapshotIndexes().size();

        ScopedOpenDelay delay(300);
        CHECK(playlist->nextSync() == true);
        CHECK(playlist->switchPending() == true);
        CHECK(playlist->removeTrackSync(1) == PlaylistEditOutcome::RemovedOther);
        CHECK(playlist->switchPending() == false);
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Cancelled);

        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        CHECK(callback.snapshotIndexes().size() == tcBaseline);
        CHECK(playlist->currentTask() != nullptr);
        CHECK(playlist->currentTask()->trackUid == playlist->trackUidForTest(0));
    }

    // ADR 0018 §3 + ADR 0020：补位 pending 的目标再被删时，作废并由本次删除的
    // 补位序重新落点——「列表非空必有当前曲目」不因作废而破。
    TEST_CASE("cancelling a seat-replacement pending re-seats a new current track")
    {
        TempMediaDir temp("pendSeat");
        const std::vector<char> tone = makeToneWavBytes(1);
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(temp.file("t1.wav"), tone));
        REQUIRE(writeBytes(temp.file("t2.wav"), tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t1.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t2.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));
        const size_t tcBaseline = callback.snapshotIndexes().size();

        ScopedOpenDelay delay(300);
        // 删当前曲目 → 补位 pending 到 t1（压缩后 t1 在 index 0）。
        CHECK(playlist->removeTrackSync(0) == PlaylistEditOutcome::CurrentReplaced);
        CHECK(playlist->switchPending() == true);
        // 再删补位目标（现在在 index 0）→ 作废 + 重新补位到 t2（压缩后 index 0）。
        CHECK(playlist->removeTrackSync(0) == PlaylistEditOutcome::CurrentReplaced);
        CHECK(playlist->switchPending() == true);

        REQUIRE(
            waitFor([&]() { return callback.snapshotIndexes().size() == tcBaseline + 1; }, 3000));
        CHECK(playlist->switchPending() == false);
        // 两次结算：删 P1 目标作废（Cancelled），重新补位 t2 的 pending 完成（Committed）。
        REQUIRE(callback.settlementCount() == 2);
        CHECK(callback.settlements[0] == SwitchSettlement::Cancelled);
        CHECK(callback.settlements[1] == SwitchSettlement::Committed);
        CHECK(callback.settlementOrigins[1] == SwitchOrigin::SeatReplacement);
        PlaybackTaskPtr task = playlist->currentTask();
        REQUIRE(task != nullptr);
        CHECK(task->trackUid == playlist->trackUidForTest(0));
    }

    // ADR 0020 决策 4：段末前进同样可转 pending；失败终态归属不变。
    TEST_CASE("end-of-stream advance may go pending and stop cancels it")
    {
        TempMediaDir temp("pendEos");
        const std::vector<char> tone = makeToneWavBytes(1);
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(temp.file("t1.wav"), tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t1.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));

        ScopedOpenDelay delay(300);
        CHECK(playlist->advanceToNextTrack() == true);
        CHECK(playlist->switchPending() == true);
        playlist->stopCurrentTask();
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Cancelled);
        CHECK(callback.settlementOrigins.front() == SwitchOrigin::EndOfStream);
    }

    // ADR 0020 决策 4：候选循环在 pending 失败后从下一个候选继续；中间候选只
    // 报一次错，一次命令一个最终结果（切到 t2）。
    TEST_CASE("auto-skip continues from the next candidate after a pending failure")
    {
        TempMediaDir temp("pendSkip");
        const std::vector<char> tone = makeToneWavBytes(1);
        const std::string t1         = temp.file("t1.wav");
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(t1, tone));
        REQUIRE(writeBytes(temp.file("t2.wav"), tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(t1));
        REQUIRE(playlist->addTrackSync(temp.file("t2.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));

        REQUIRE(std::remove(t1.c_str()) == 0);
        ScopedOpenDelay delay(300);
        CHECK(playlist->skipToNextPlayable() == true); // t1：pending
        CHECK(playlist->switchPending() == true);

        // t1 失败（300 ms 后）→ 从 t2 续做 → t2 也转 pending（执行器串行）→
        // 再 300 ms 后 commit。总计约 600 ms，判据超时给 4 s。
        REQUIRE(waitFor(
            [&]() {
                const std::vector<int> idx = callback.snapshotIndexes();
                return idx.size() >= 2 && idx.back() == 2;
            },
            4000));
        CHECK(playlist->switchPending() == false);
        // 中间候选恰好一次 FileOpenFailed；终态只有一个 Committed。
        REQUIRE(callback.openFailureCount() == 1);
        CHECK(callback.openFailures.front() == ErrorCode::FileOpenFailed);
        CHECK(callback.openFailureIndexes.front() == 1);
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Committed);
        CHECK(callback.settlementOrigins.front() == SwitchOrigin::AutoSkip);
        PlaybackTaskPtr task = playlist->currentTask();
        REQUIRE(task != nullptr);
        CHECK(task->trackUid == playlist->trackUidForTest(2));
    }

    // ADR 0020 决策 4「一次命令最多一个最终结果（切到某曲）」+ 决策 2「先发布再 settlement」：
    // t1 pending 失败后，续做的 t2 在 50 ms 窗口内同步 commit——它不走 onSwitchOpenCompleted，
    // 必须在本轮 settle 里补发恰好一次 Committed settlement（否则 AutoSkip 等调用方永远等不到
    // 回调：设备已 close、消费线程已停，永久无声）。
    // 时序旋钮：t1 open 注入 400 ms 延迟 ⇒ 必进 pending；t1 进入 pending 后立即把全局延迟
    // 清 0（FileSource::acquire 在 job 开头只读一次延迟值，t1 job 已在睡 400 ms 不受影响），
    // 于是 t1 在 ~400 ms 失败回投后，续做的 t2 open 读到 0 延迟 ⇒ 同步 commit。
    TEST_CASE("pending failure that commits next candidate synchronously settles once after TC")
    {
        TempMediaDir temp("pendNextSync");
        const std::vector<char> tone = makeToneWavBytes(2);
        const std::string t1         = temp.file("t1.wav");
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(t1, tone));
        REQUIRE(writeBytes(temp.file("t2.wav"), tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(t1));
        REQUIRE(playlist->addTrackSync(temp.file("t2.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));
        const size_t tcBaseline = callback.snapshotIndexes().size();

        REQUIRE(std::remove(t1.c_str()) == 0);
        ScopedOpenDelay delay(400);
        REQUIRE(playlist->skipToNextPlayable() == true); // t1：pending
        REQUIRE(playlist->switchPending() == true);
        // t1 已确定进入 pending（上方两条 REQUIRE 守死），此刻清延迟让后续 t2 走同步窗口。
        FileSource::setOpenDelayForTest(0);

        const bool settled
            = waitFor([&callback]() { return callback.settlementCount() >= 1; }, 2500);
        CHECK_MESSAGE(settled, "t1 pending 失败后续做 t2 同步 commit，却完全没有 settlement");
        CHECK(playlist->switchPending() == false);
        CHECK(callback.openFailureCount() == 1);
        CHECK(callback.openFailureIndexes.front() == 1);
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Committed);
        CHECK(callback.settlementOrigins.front() == SwitchOrigin::AutoSkip);
        const std::vector<int> idx = callback.snapshotIndexes();
        REQUIRE(idx.size() == tcBaseline + 1);
        CHECK(idx.back() == 2);
        // 次序与 onSwitchOpenCompleted 的正常 commit 一致：先 publishSelection（TC）后 settlement。
        CHECK(callback.lastTcSettlementCount() == 0);
        PlaybackTaskPtr task = playlist->currentTask();
        REQUIRE(task != nullptr);
        CHECK(task->trackUid == playlist->trackUidForTest(2));
        // 稳定后仍只有一次 settlement（不多发、不补发 Failed）。
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CHECK(callback.settlementCount() == 1);
    }

    // 同上，覆盖 Random 洗牌袋续做分支（settlePendingFailure 的 randomBag 支路经
    // tryRandomCandidates → tryCandidates，同样会在同步 commit 时绕过 onSwitchOpenCompleted）。
    TEST_CASE("random bag continuation committing synchronously also settles once after TC")
    {
        TempMediaDir temp("pendRandSync");
        const std::vector<char> tone = makeToneWavBytes(2);
        const std::string t1         = temp.file("t1.wav");
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(t1, tone));
        REQUIRE(writeBytes(temp.file("t2.wav"), tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(t1));
        REQUIRE(playlist->addTrackSync(temp.file("t2.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));
        playlist->setPlaybackMode(MusicPlaybackMode::Random);
        // 洗牌注入器按 uid 升序排：袋排除当前 uid0 后固定为 [uid1(t1), uid2(t2)]。
        // 无捕获 lambda，playlist 析构后也不会留下引用捕获。
        playlist->setShuffleForTest(
            [](std::vector<uint64_t> &uids) { std::sort(uids.begin(), uids.end()); });
        const size_t tcBaseline = callback.snapshotIndexes().size();

        REQUIRE(std::remove(t1.c_str()) == 0);
        ScopedOpenDelay delay(400);
        REQUIRE(playlist->skipToNextPlayable() == true); // 首牌 t1：pending，标 randomBag
        REQUIRE(playlist->switchPending() == true);
        FileSource::setOpenDelayForTest(0);

        const bool settled
            = waitFor([&callback]() { return callback.settlementCount() >= 1; }, 2500);
        CHECK_MESSAGE(settled, "Random 续做 t2 同步 commit 没有补发 settlement");
        playlist->setShuffleForTest(nullptr);
        CHECK(playlist->switchPending() == false);
        CHECK(callback.openFailureCount() == 1);
        CHECK(callback.openFailureIndexes.front() == 1);
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Committed);
        CHECK(callback.settlementOrigins.front() == SwitchOrigin::AutoSkip);
        const std::vector<int> idx = callback.snapshotIndexes();
        REQUIRE(idx.size() == tcBaseline + 1);
        CHECK(idx.back() == 2);
        CHECK(callback.lastTcSettlementCount() == 0);
    }

    // ADR 0020 决策 3：被新意图顶替的旧 pending 静默作废（不发 settlement），且新意图若
    // 在 50 ms 内同步 commit，`switchPending()` 必须归 false（不能因镜像漏清而永久卡 true，
    // 否则播放器 play() 永远只记 m_pendingPlayIntent 不执行）。
    // 时序确定性：控制队列先被一个 300 ms 任务占住 ⇒ s1 的 IO 在 ~150 ms 完成并把回投任务
    // 排在阻塞任务之后；阻塞任务尾部（t≈300 ms，s1 已回投未执行）清延迟并同步 setCurrentIndex(2)，
    // 必然顶替 s1 且同步 commit t2。随后排空队列让 s1 的晚到回投也被守卫丢弃处理完。
    TEST_CASE("superseding pending with synchronous commit keeps switchPending false")
    {
        TempMediaDir temp("pendSupSyncC");
        const std::vector<char> tone = makeToneWavBytes(2);
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(temp.file("t1.wav"), tone));
        REQUIRE(writeBytes(temp.file("t2.wav"), tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t1.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t2.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));
        drainControlQueue(workQueue);
        const size_t tcBaseline = callback.snapshotIndexes().size();

        auto syncAccepted  = std::make_shared<std::atomic<int>>(-1);
        auto pendingInside = std::make_shared<std::atomic<int>>(-1);
        // 阻塞任务先于 nextSync() 入队，因此必排在 t1 晚到的回投任务之前；
        // 它睡 300 ms 时 t1（150 ms 延迟）早已完成 open 并把回投压在队列里。
        auto bodyDone      = std::make_shared<std::atomic<bool>>(false);
        workQueue.asyncRunTask([bodyDone, syncAccepted, pendingInside, playlist]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            FileSource::setOpenDelayForTest(0);
            const bool accepted = playlist->setCurrentIndexSync(2);
            syncAccepted->store(accepted ? 1 : 0, std::memory_order_release);
            pendingInside->store(playlist->switchPending() ? 1 : 0, std::memory_order_release);
            bodyDone->store(true, std::memory_order_release);
        });

        ScopedOpenDelay delay(150);
        REQUIRE(playlist->nextSync() == true); // t1：pending（在 300 ms 阻塞窗口内）
        REQUIRE(playlist->switchPending() == true);
        REQUIRE(waitFor([&bodyDone]() { return bodyDone->load(); }, 3000, 10));
        drainControlQueue(workQueue); // 让被顶替的 s1 晚到回投先跑完

        CHECK(syncAccepted->load() == 1); // 前置条件：t2 确实走了同步 commit（非再次 pending）
        CHECK_MESSAGE(pendingInside->load() == 0, "同步 commit 后 switchPending 镜像未归 false");
        CHECK_MESSAGE(playlist->switchPending() == false,
                      "晚到回投被丢弃后 switchPending 仍卡 true（play() 将永久只记意图）");
        CHECK(callback.settlementCount() == 0); // 被顶替者静默、同步 commit 无 settlement
        const std::vector<int> idx = callback.snapshotIndexes();
        REQUIRE(idx.size() == tcBaseline + 1);
        CHECK(idx.back() == 2);
        PlaybackTaskPtr task = playlist->currentTask();
        REQUIRE(task != nullptr);
        CHECK(task->trackUid == playlist->trackUidForTest(2));
    }

    // 同上的镜像泄漏，覆盖「新意图同步失败」出口：beginSwitch 失败返回 Failed 时既不走
    // publishSelection（无 TC 清播放器门闩），也不会发 settlement，`switchPending()` 仍必须归
    // false。
    TEST_CASE("superseding pending with synchronous failure keeps switchPending false")
    {
        TempMediaDir temp("pendSupSyncF");
        const std::vector<char> tone = makeToneWavBytes(2);
        const std::string t2         = temp.file("t2.wav");
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(temp.file("t1.wav"), tone));
        REQUIRE(writeBytes(t2, tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t1.wav")));
        REQUIRE(playlist->addTrackSync(t2));
        REQUIRE(playlist->setCurrentIndexSync(0));
        drainControlQueue(workQueue);
        const size_t tcBaseline = callback.snapshotIndexes().size();

        auto bodyDone      = std::make_shared<std::atomic<bool>>(false);
        auto syncAccepted  = std::make_shared<std::atomic<int>>(-1);
        auto pendingInside = std::make_shared<std::atomic<int>>(-1);
        workQueue.asyncRunTask([bodyDone, syncAccepted, pendingInside, playlist, t2]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            // t2 入列后才删：s1（t1）open 的是未删的 t1，正常成功回投；新目标 t2 open 必败。
            std::remove(t2.c_str());
            FileSource::setOpenDelayForTest(0);
            const bool accepted = playlist->setCurrentIndexSync(2);
            syncAccepted->store(accepted ? 1 : 0, std::memory_order_release);
            pendingInside->store(playlist->switchPending() ? 1 : 0, std::memory_order_release);
            bodyDone->store(true, std::memory_order_release);
        });

        ScopedOpenDelay delay(150);
        REQUIRE(playlist->nextSync() == true); // t1：pending
        REQUIRE(playlist->switchPending() == true);
        REQUIRE(waitFor([&bodyDone]() { return bodyDone->load(); }, 3000, 10));
        drainControlQueue(workQueue);

        CHECK(syncAccepted->load() == 0); // 前置条件：t2 同步失败
        CHECK_MESSAGE(pendingInside->load() == 0, "同步失败后 switchPending 镜像未归 false");
        CHECK_MESSAGE(playlist->switchPending() == false, "晚到回投处理后 switchPending 仍卡 true");
        CHECK(callback.settlementCount() == 0);
        CHECK(callback.openFailureCount() == 1); // 只有 t2 的 FileOpenFailed
        CHECK(callback.snapshotIndexes().size() == tcBaseline); // t1 已作废不发布，t2 失败不发布
        PlaybackTaskPtr task = playlist->currentTask();
        REQUIRE(task != nullptr);
        CHECK(task->trackUid == playlist->trackUidForTest(0));
    }
}

TEST_SUITE("MusicPlayer Pending Switch")
{
    // ADR 0020 决策 3：等待期 play 只记「就绪后起播」意图，不作用于旧任务、
    // 不取消切换；commit 时按 _play() 既有路径起播新曲。
    TEST_CASE("play during a pending switch starts the committed track")
    {
        TempMediaDir temp("pendPlay");
        const std::vector<char> tone = makeToneWavBytes(2);
        REQUIRE(writeBytes(temp.file("first.wav"), tone));
        REQUIRE(writeBytes(temp.file("second.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        player.addMusicDir(temp.dir());
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 2; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));

        ScopedOpenDelay delay(400);
        // next 与 play 同在一条控制队列上按序执行：_next 先接受 pending（等待期
        // 最多 50 ms 占住队列），随后 play() 命中等待期 → 只记意图。
        player.next();
        player.play();

        // commit（400 ms 后）→ TC 指向新曲 → 兑现意图起播。
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 1; }, 4000));
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));
        // 意图只兑现一次：状态稳定在 Playing、无错误。
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        CHECK(player.state() == MusicPlayerState::PlayingState);
        CHECK(listener.error_count.load() == 0);
    }

    // ADR 0020 决策 2 / 契约 §4.1「音频」行：等待期旧曲继续出声（继续读旧 ring 送非零 PCM，
    // 不是每 10 ms 写 4096 B 静音），且设备队列净空只在 commit 发生、不在等待期提前发生。
    // 注入 open 延迟 600 ms：next 在 ~50 ms 转 pending，commit 在 ~600 ms 后；采样窗口取
    // next 后 120–270 ms（稳稳落在等待期内部），用「TC 尚未发出 index=1」确认尚未 commit。
    TEST_CASE(
        "pending wait keeps old track audible without silence fills and clears queue on commit")
    {
        TempMediaDir temp("pendAudible");
        const std::vector<char> tone = makeToneWavBytes(5);
        REQUIRE(writeBytes(temp.file("a_first.wav"), tone));
        REQUIRE(writeBytes(temp.file("b_second.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.addMusicDir(temp.dir());
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 2; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));
        // 稳态确认：已经在向设备送非零 PCM，且基线队列净空次数已记录。
        REQUIRE(waitFor([&fake]() { return fake->nonZeroWriteCalls() >= 5; }, 2000));

        ScopedOpenDelay delay(600); // 声明在 player 后：析构先归零延迟再析构 player
        const size_t zeroBase    = fake->zeroWriteCalls();
        const size_t nonZeroBase = fake->nonZeroWriteCalls();
        const size_t clearBase   = fake->clearQueueCalls();
        player.next();
        std::this_thread::sleep_for(
            std::chrono::milliseconds(120)); // 越过 50 ms 等待窗进入 pending
        std::this_thread::sleep_for(std::chrono::milliseconds(150)); // 采样等待期消费行为
        REQUIRE_MESSAGE(listener.last_current_index.load() == 0,
                        "采样时 t1 尚未 commit（仍应为旧曲），否则用例时序假设失效");

        CHECK_MESSAGE(fake->zeroWriteCalls() == zeroBase,
                      "pending 等待期向设备灌了静音块（ADR 0020 要求旧曲继续出声）");
        CHECK_MESSAGE(fake->nonZeroWriteCalls() > nonZeroBase,
                      "pending 等待期没有继续消费旧 ring 的 PCM（旧曲没继续出声）");
        CHECK(fake->clearQueueCalls() == clearBase); // 等待期不提前净空（不截断旧曲）

        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 1; }, 4000));
        CHECK(waitFor([&fake, clearBase]() { return fake->clearQueueCalls() > clearBase; }, 1000));
        CHECK(player.state() == MusicPlayerState::PlayingState);
        player.stop();
    }

    // ADR 0020 命令表 seek 行 / 契约 §4.1 / buffering-switching-spec §3.4：pending 等待期
    // seek 显式丢弃——不清设备队列、不改 decoder 位置、不上报 seek 目标位置；commit 后 seek 恢复。
    TEST_CASE("seek during a pending switch is dropped and recovers after commit")
    {
        TempMediaDir temp("pendSeek");
        const std::vector<char> tone = makeToneWavBytes(5);
        REQUIRE(writeBytes(temp.file("a_first.wav"), tone));
        REQUIRE(writeBytes(temp.file("b_second.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.addMusicDir(temp.dir());
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 2; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));
        std::this_thread::sleep_for(std::chrono::milliseconds(150)); // 旧曲走出一点进度

        ScopedOpenDelay delay(600);
        player.next();
        std::this_thread::sleep_for(std::chrono::milliseconds(120)); // 已进入 pending
        REQUIRE(listener.last_current_index.load() == 0);
        const size_t clearBase = fake->clearQueueCalls();

        player.setPosition(3000); // 旧曲时长 5 s，3000 ms 是合法 seek（若不丢弃必生效）
        std::this_thread::sleep_for(std::chrono::milliseconds(150)); // 给 _setPosition 充足执行时间

        CHECK_MESSAGE(fake->clearQueueCalls() == clearBase,
                      "pending 期 seek 清了设备队列（未被丢弃）");
        CHECK_MESSAGE(listener.last_position.load() < 2000,
                      "pending 期 seek 把位置改到了 3000 ms（期望仍在旧曲原位附近）");
        CHECK(listener.last_current_index.load() == 0); // 旧曲未被提前切走

        // commit 到 t1 后 seek 必须恢复生效（B 不能矫枉过正变成永久丢 seek）。
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 1; }, 4000));
        player.setPosition(1000);
        CHECK(waitFor([&listener]() { return listener.last_position.load() >= 990; }, 1500));
        player.stop();
    }

    // ADR 0020 决策 4 端到端（玩家层 C）：t0 解码截断触发 AutoSkip（recoverFromError 已
    // stop+close 设备、停消费线程）→ 首选 t1 转 pending → t1 open 失败 → 续做 t2 同步 commit。
    // 播放器必须收到 Committed(AutoSkip) settlement 并走 _play() 重开设备、重启消费线程；
    // 否则 UI 停在 Playing 而设备永远 close（永久无声）。
    TEST_CASE("auto-skip third path committing synchronously restarts audio output")
    {
        TempMediaDir temp("pendAuto3");
        // t0：声明 1 s data 但只保留 0.2 s 负载的 wav（WAVExtractor 按声明记时长、置
        // m_dataTruncated，入列正常；解码播完实际负载后报 DataTruncated → SkipTrack 自动跳轨）。
        const std::vector<char> fullT0 = makeToneWavBytes(1);
        const size_t dataBytes         = fullT0.size() - 44;
        std::vector<char> truncT0(fullT0.begin(), fullT0.begin() + 44 + dataBytes / 5);
        const std::vector<char> tone = makeToneWavBytes(2);
        const std::string t1         = temp.file("b_second.wav");
        REQUIRE(writeBytes(temp.file("a_first.wav"), truncT0));
        REQUIRE(writeBytes(t1, tone));
        REQUIRE(writeBytes(temp.file("c_third.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        // 用 addTrack 按序入列（串行 append），不依赖目录扫描顺序：
        // index 0 = 截断 t0，index 1 = 已删 t1，index 2 = 好 t2。
        player.addTrack(temp.file("a_first.wav"));
        player.addTrack(t1);
        player.addTrack(temp.file("c_third.wav"));
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 3; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));

        REQUIRE(std::remove(t1.c_str()) == 0);
        ScopedOpenDelay delay(300);
        player.play();
        // 第 1 个错误：t0 DataTruncated。此后 recover lambda 在 WorkQueue 跑 skipToNextPlayable，
        // 最多 50 ms 有界等待后 t1 进入 pending。150 ms 后清延迟，保证落在 t1 已 pending、
        // t1 open（300 ms）尚未失败、续做 t2 尚未 open 的窗口内。
        REQUIRE(waitFor([&listener]() { return listener.error_count.load() >= 1; }, 8000));
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        // 守门：清延迟前必须仍停在旧曲、尚未报 t1 的 FileOpenFailed——证明 t1 走的是
        // 「先 pending、后在途失败」而不是被 50 ms 内同步失败当场跳过（防止用例静默退化路径）。
        REQUIRE(listener.last_current_index.load() == 0);
        REQUIRE(listener.last_error_code.load() != ErrorCode::FileOpenFailed);
        FileSource::setOpenDelayForTest(0);

        // 第 2 个错误：t1 的 FileOpenFailed（t0 报的是 DataTruncated，不会与之混淆）。
        REQUIRE(waitFor(
            [&listener]() { return listener.last_error_code.load() == ErrorCode::FileOpenFailed; },
            5000));

        const bool recovered = waitFor(
            [&]() {
                return listener.last_current_index.load() == 2 && fake->isOpen()
                    && player.state() == MusicPlayerState::PlayingState;
            },
            3000);
        CHECK_MESSAGE(recovered, "AutoSkip 续做 t2 同步 commit 后设备未重开 / 未回到 Playing");
        CHECK(fake->isOpen());
        CHECK(player.state() == MusicPlayerState::PlayingState);
        CHECK(listener.last_current_index.load() == 2);
        // 不是只翻状态：消费线程确实在往已打开设备持续写 PCM。
        const size_t writesBase = fake->writeCalls();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        CHECK(fake->writeCalls() > writesBase);
        CHECK(player.state() == MusicPlayerState::PlayingState);
        player.stop();
    }
}
