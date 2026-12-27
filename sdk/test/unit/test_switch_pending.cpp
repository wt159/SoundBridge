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
#include <condition_variable>
#include <cstdio>
#include <doctest/doctest.h>
#include <future>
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
    void onPendingSwitchSettled(const SwitchSettlementInfo &info) override
    {
        std::lock_guard<std::mutex> lock(mutex);
        settlements.push_back(info.settlement);
        settlementOrigins.push_back(info.origin);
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
    int stop() override
    {
        // 一次性阻塞门闩（仅测试用）：让下一次 stop() 占住调用它的控制队列线程，
        // 直到测试线程显式 releaseStopBlock()。后续 stop() 直接放行。
        std::unique_lock<std::mutex> lock(m_blockMutex);
        if (m_blockArmed) {
            m_blockArmed   = false;
            m_blockEntered = true;
            m_blockCv.notify_all();
            m_blockCv.wait(lock, [this]() { return m_blockRelease; });
        }
        return 0;
    }

    void armOneShotStopBlock()
    {
        std::lock_guard<std::mutex> lock(m_blockMutex);
        m_blockArmed   = true;
        m_blockEntered = false;
        m_blockRelease = false;
    }
    bool waitStopEntered(int timeoutMs)
    {
        std::unique_lock<std::mutex> lock(m_blockMutex);
        return m_blockCv.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                                  [this]() { return m_blockEntered; });
    }
    void releaseStopBlock()
    {
        std::lock_guard<std::mutex> lock(m_blockMutex);
        m_blockRelease = true;
        m_blockCv.notify_all();
    }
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
    std::mutex m_blockMutex;
    std::condition_variable m_blockCv;
    bool m_blockArmed   = false;
    bool m_blockEntered = false;
    bool m_blockRelease = false;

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

// 测试专用的 open 门控数据源：把切歌 open 阶段的 acquire() 精确卡在门闩上，
// 用条件变量同步替代固定 open 延迟与盲睡，不碰任何生产成员。
class OpenGateDataSource : public DataSource {
public:
    explicit OpenGateDataSource(const std::shared_ptr<DataSource> &inner)
        : m_inner(inner)
        , m_state(std::make_shared<GateState>())
    {
    }

    sdk_utils::status_t initCheck() const override { return m_inner->initCheck(); }
    ssize_t readAt(off64_t offset, void *data, size_t size) override
    {
        return m_inner->readAt(offset, data, size);
    }
    sdk_utils::status_t getSize(off64_t *size) override { return m_inner->getSize(size); }
    uint32_t flags() override { return m_inner->flags(); }

    sdk_utils::status_t acquire() override
    {
        std::shared_ptr<GateState> st = m_state;
        {
            std::unique_lock<std::mutex> lock(st->mutex);
            st->entered = true;
            st->cv.notify_all();
            st->cv.wait_for(lock, std::chrono::milliseconds(5000), [&st]() { return st->opened; });
        }
        return m_inner->acquire();
    }

    void release() override
    {
        m_inner->release();
        std::lock_guard<std::mutex> lock(m_state->mutex);
        m_state->released = true;
        m_state->cv.notify_all();
    }

    void awaitEntered()
    {
        std::shared_ptr<GateState> st = m_state;
        std::unique_lock<std::mutex> lock(st->mutex);
        st->cv.wait_for(lock, std::chrono::milliseconds(3000), [&st]() { return st->entered; });
    }

    void openGate()
    {
        std::lock_guard<std::mutex> lock(m_state->mutex);
        m_state->opened = true;
        m_state->cv.notify_all();
    }

    void awaitReleased()
    {
        std::shared_ptr<GateState> st = m_state;
        std::unique_lock<std::mutex> lock(st->mutex);
        st->cv.wait_for(lock, std::chrono::milliseconds(3000), [&st]() { return st->released; });
    }

    std::shared_ptr<DataSource> innerSource() const { return m_inner; }

private:
    struct GateState {
        std::mutex mutex;
        std::condition_variable cv;
        bool opened   = false;
        bool entered  = false;
        bool released = false;
    };

    std::shared_ptr<DataSource> m_inner;
    std::shared_ptr<GateState> m_state;
};

std::shared_ptr<OpenGateDataSource> attachOpenGate(MusicPlayList &playlist, size_t index)
{
    std::shared_ptr<MusicProperties> entry = playlist.trackRefForTest(index).lock();
    if (entry == nullptr) {
        return nullptr;
    }
    std::shared_ptr<DataSource> base         = entry->processProperties.source;
    std::shared_ptr<OpenGateDataSource> prev = std::dynamic_pointer_cast<OpenGateDataSource>(base);
    while (prev != nullptr) {
        base = prev->innerSource();
        prev = std::dynamic_pointer_cast<OpenGateDataSource>(base);
    }
    std::shared_ptr<OpenGateDataSource> gate = std::make_shared<OpenGateDataSource>(base);
    entry->processProperties.source          = gate;
    return gate;
}

// 排空栅栏：外层 syncRunTask 执行时前序投递已在堆里；内层 asyncRunTask 的投递时刻
// 晚于前序入队时刻，单工作线程必先跑完前序任务再跑内层任务兑现 promise。
void drainPostedCallbacks(WorkQueue &workQueue)
{
    std::shared_ptr<std::promise<void>> done = std::make_shared<std::promise<void>>();
    std::future<void> fut                    = done->get_future();
    workQueue.syncRunTask(
        [&workQueue, done]() { workQueue.asyncRunTask([done]() { done->set_value(); }); });
    fut.wait();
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
    // 能红变异：cancelPendingSwitch 的 Kind::Cancel → Kind::PlayOverrideEvent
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

        std::shared_ptr<OpenGateDataSource> gate = attachOpenGate(*playlist, 1);
        CHECK(playlist->nextSync() == true);
        CHECK(playlist->switchPending() == true);
        gate->awaitEntered();
        playlist->stopCurrentTask();
        CHECK(playlist->switchPending() == false);
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Cancelled);
        CHECK(callback.settlementOrigins.front() == SwitchOrigin::User);

        // 门控源 open 返回后，晚到的结果不得再建任务、不得发布 TC。
        gate->openGate();
        gate->awaitReleased();
        drainPostedCallbacks(workQueue);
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
    // 能红变异：cancelPendingSwitch 的 Kind::Cancel → Kind::PlayOverrideEvent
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

        std::shared_ptr<OpenGateDataSource> gate = attachOpenGate(*playlist, 1);
        CHECK(playlist->nextSync() == true);
        CHECK(playlist->switchPending() == true);
        gate->awaitEntered();
        CHECK(playlist->removeTrackSync(1) == PlaylistEditOutcome::RemovedOther);
        CHECK(playlist->switchPending() == false);
        REQUIRE(callback.settlementCount() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Cancelled);

        gate->openGate();
        gate->awaitReleased();
        drainPostedCallbacks(workQueue);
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
    // 能红变异：CommitFinished 的 transitionTo(Phase::Idle) → transitionTo(Phase::Pending)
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
        bool add0    = false;
        bool add1    = false;
        bool add2    = false;
        bool initSel = false;
        workQueue.syncRunTask([&]() { add0 = playlist->addTrackSync(temp.file("t0.wav")); });
        workQueue.syncRunTask([&]() { add1 = playlist->addTrackSync(temp.file("t1.wav")); });
        workQueue.syncRunTask([&]() { add2 = playlist->addTrackSync(temp.file("t2.wav")); });
        workQueue.syncRunTask([&]() { initSel = playlist->setCurrentIndexSync(0); });
        REQUIRE(add0 == true);
        REQUIRE(add1 == true);
        REQUIRE(add2 == true);
        REQUIRE(initSel == true);
        drainControlQueue(workQueue);
        const size_t tcBaseline = callback.snapshotIndexes().size();

        auto syncAccepted                        = std::make_shared<std::atomic<int>>(-1);
        auto pendingInside                       = std::make_shared<std::atomic<int>>(-1);
        auto bodyDone                            = std::make_shared<std::atomic<bool>>(false);
        std::shared_ptr<OpenGateDataSource> gate = attachOpenGate(*playlist, 1);
        bool nextOk                              = false;
        workQueue.syncRunTask([&]() { nextOk = playlist->nextSync(); });
        REQUIRE(nextOk == true); // t1：pending（门控源卡住 open，50 ms 超窗）
        REQUIRE(playlist->switchPending() == true);
        gate->awaitEntered();
        // 先占住串行 workQueue 并固定更早的时间戳，再在门闩 release() 回执后于队列线程跑 t2，
        // 保证 t2 同步 commit 先于 t1 晚到回投 C 执行，且 t1 串行 open 执行器已完全空闲。
        workQueue.asyncRunTask([playlist, gate, syncAccepted, pendingInside, bodyDone]() {
            gate->awaitReleased();
            const bool accepted = playlist->setCurrentIndexSync(2);
            syncAccepted->store(accepted ? 1 : 0, std::memory_order_release);
            pendingInside->store(playlist->switchPending() ? 1 : 0, std::memory_order_release);
            bodyDone->store(true, std::memory_order_release);
        });
        gate->openGate();
        REQUIRE(waitFor([&bodyDone]() { return bodyDone->load(); }, 3000, 10));
        drainPostedCallbacks(workQueue); // 让被顶替的 s1 晚到回投先跑完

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
    // 能红变异：reportPlaybackOpenFailure 的 m_callback != nullptr → false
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
        bool add0    = false;
        bool add1    = false;
        bool add2    = false;
        bool initSel = false;
        workQueue.syncRunTask([&]() { add0 = playlist->addTrackSync(temp.file("t0.wav")); });
        workQueue.syncRunTask([&]() { add1 = playlist->addTrackSync(temp.file("t1.wav")); });
        workQueue.syncRunTask([&]() { add2 = playlist->addTrackSync(t2); });
        workQueue.syncRunTask([&]() { initSel = playlist->setCurrentIndexSync(0); });
        REQUIRE(add0 == true);
        REQUIRE(add1 == true);
        REQUIRE(add2 == true);
        REQUIRE(initSel == true);
        drainControlQueue(workQueue);
        const size_t tcBaseline = callback.snapshotIndexes().size();

        auto bodyDone                            = std::make_shared<std::atomic<bool>>(false);
        auto syncAccepted                        = std::make_shared<std::atomic<int>>(-1);
        auto pendingInside                       = std::make_shared<std::atomic<int>>(-1);
        std::shared_ptr<OpenGateDataSource> gate = attachOpenGate(*playlist, 1);
        bool nextOk                              = false;
        workQueue.syncRunTask([&]() { nextOk = playlist->nextSync(); });
        REQUIRE(nextOk == true); // t1：pending（门控源卡住 open）
        REQUIRE(playlist->switchPending() == true);
        gate->awaitEntered();
        workQueue.asyncRunTask([bodyDone, syncAccepted, pendingInside, playlist, gate, t2]() {
            gate->awaitReleased();
            // t2 入列后才删：s1（t1）open 的是未删的 t1，正常成功回投；新目标 t2 open 必败。
            std::remove(t2.c_str());
            const bool accepted = playlist->setCurrentIndexSync(2);
            syncAccepted->store(accepted ? 1 : 0, std::memory_order_release);
            pendingInside->store(playlist->switchPending() ? 1 : 0, std::memory_order_release);
            bodyDone->store(true, std::memory_order_release);
        });
        gate->openGate();
        REQUIRE(waitFor([&bodyDone]() { return bodyDone->load(); }, 3000, 10));
        drainPostedCallbacks(workQueue);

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

    // 候选 04 Q4：pending 剩余候选按 uid 记账而非冻结下标。等待期删除排在候选前面的
    // 非当前、非目标条目触发 compaction 后，续做仍命中原下一个候选 uid，而不是漂移
    // 到新下标上的另一条曲目。
    // 能红变异：settlePendingFailure 改回按 m_musicListProperties 下标取候选 ⇒
    // 本例提交的会是 cand3 而非 cand2（task->trackUid != expectedUid）判红。
    // 能红变异：nextCandidateOrExhausted 的 ++m_cursor → m_cursor += 2
    TEST_CASE("pending failure continuation resolves candidates by uid across compaction")
    {
        TempMediaDir temp("pendUidOrder");
        const std::vector<char> tone = makeToneWavBytes(2);
        const std::string x0Path     = temp.file("x0_lead.wav");
        const std::string curPath    = temp.file("cur_now.wav");
        const std::string c1Path     = temp.file("c1_pend.wav");
        const std::string c2Path     = temp.file("c2_next.wav");
        const std::string c3Path     = temp.file("c3_decoy.wav");
        REQUIRE(writeBytes(x0Path, tone));
        REQUIRE(writeBytes(curPath, tone));
        REQUIRE(writeBytes(c1Path, tone));
        REQUIRE(writeBytes(c2Path, tone));
        REQUIRE(writeBytes(c3Path, tone));

        SwitchRecordingCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        playlist->setPlaybackMode(MusicPlaybackMode::Sequential);
        bool add0    = false;
        bool add1    = false;
        bool add2    = false;
        bool add3    = false;
        bool add4    = false;
        bool initSel = false;
        workQueue.syncRunTask([&]() { add0 = playlist->addTrackSync(x0Path); });
        workQueue.syncRunTask([&]() { add1 = playlist->addTrackSync(curPath); });
        workQueue.syncRunTask([&]() { add2 = playlist->addTrackSync(c1Path); });
        workQueue.syncRunTask([&]() { add3 = playlist->addTrackSync(c2Path); });
        workQueue.syncRunTask([&]() { add4 = playlist->addTrackSync(c3Path); });
        workQueue.syncRunTask([&]() { initSel = playlist->setCurrentIndexSync(1); });
        REQUIRE(add0 == true); // index 0：稍后在等待期从列表删掉的前导非当前项
        REQUIRE(add1 == true); // index 1：当前曲目
        REQUIRE(add2 == true); // index 2：首选 pending 候选（磁盘删文件使其 open 失败）
        REQUIRE(add3 == true); // index 3：期望续做命中的候选（原 uid）
        REQUIRE(add4 == true); // index 4：下标漂移后的诱饵候选
        REQUIRE(initSel == true);
        REQUIRE(playlist->switchPending() == false);

        // 记录期望目标与诱饵的 uid（删除前快照，杜绝下标歧义）。
        const uint64_t expectedUid = playlist->trackUidForTest(3);
        const uint64_t decoyUid    = playlist->trackUidForTest(4);
        REQUIRE(expectedUid != 0);
        REQUIRE(decoyUid != 0);
        REQUIRE(expectedUid != decoyUid);

        // 只删磁盘文件（不从列表移除）：cand1 留在列表里，门闩放开后 open 失败转续做。
        REQUIRE(std::remove(c1Path.c_str()) == 0);
        std::shared_ptr<OpenGateDataSource> gate = attachOpenGate(*playlist, 2);
        bool skipOk                              = false;
        workQueue.syncRunTask([&]() { skipOk = playlist->skipToNextPlayable(); });
        REQUIRE(skipOk == true); // cand1 50 ms 有界等待超窗 → pending
        REQUIRE(playlist->switchPending() == true);
        REQUIRE(callback.settlementCount() == 0);
        gate->awaitEntered();

        // 等待期删 index 0 的 x0（非当前、非 pending 目标 ⇒ 不取消 pending，只触发 compaction）。
        PlaylistEditOutcome rmOut = PlaylistEditOutcome::Dropped;
        workQueue.syncRunTask([&]() { rmOut = playlist->removeTrackSync(0); });
        REQUIRE(rmOut == PlaylistEditOutcome::RemovedOther);
        REQUIRE(playlist->switchPending() == true);
        // 现在剩 [cur(0), cand1(1), cand2(2), cand3(3)]：冻结下标序的下一个下标 3 落在 cand3 上。
        // 放开 c1 门闩让 c1 真实 open 失败并回投；续做候选未设延迟，走同步快路径。
        gate->openGate();

        REQUIRE(waitFor([&callback]() { return callback.settlementCount() >= 1; }, 3000));
        drainControlQueue(workQueue);
        drainPostedCallbacks(workQueue);
        CHECK(playlist->switchPending() == false);
        REQUIRE(callback.settlements.size() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Committed);
        CHECK(callback.openFailureCount() == 1); // 只有 cand1 报 FileOpenFailed
        PlaybackTaskPtr task = playlist->currentTask();
        REQUIRE(task != nullptr);
        CHECK_MESSAGE(task->trackUid != decoyUid,
                      "续做跳到了 compaction 后下标漂移到的诱饵 cand3（Q4 下标游标缺陷）");
        CHECK_MESSAGE(task->trackUid == expectedUid,
                      "pending 续做未按 uid 命中原候选序列中的下一个候选 cand2");
        workQueue.syncRunTask([playlist]() { playlist->stopCurrentTask(); });
    }

    // 候选 04 Q5：cancelPendingSwitch 公开可调用、幂等且尊重 notify 参数——
    // pending 中第一次 notify=true 调用发恰好一次 Cancelled、清 switchPending；第二次与非
    // pending 调用零新增 settlement；notify=false 静默作废不发 Cancelled 但晚到结果仍被丢弃。
    // 能红变异：cancelPendingSwitch 的 Kind::Cancel → Kind::PlayOverrideEvent
    TEST_CASE("cancelPendingSwitch is public, idempotent and honors notify flag")
    {
        TempMediaDir temp("pendCancelPub");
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
        const size_t tcBase = callback.snapshotIndexes().size();

        // 1) notify=true：恰好一次 Cancelled，幂等第二次零新增 settlement。
        {
            std::shared_ptr<OpenGateDataSource> gate = attachOpenGate(*playlist, 1);
            REQUIRE(playlist->nextSync() == true);
            REQUIRE(playlist->switchPending() == true);
            gate->awaitEntered();
            playlist->cancelPendingSwitch();
            CHECK(playlist->switchPending() == false);
            REQUIRE(callback.settlementCount() == 1);
            CHECK(callback.settlements.back() == SwitchSettlement::Cancelled);
            playlist->cancelPendingSwitch();
            CHECK(callback.settlementCount() == 1);
            gate->openGate();
            gate->awaitReleased();
            drainPostedCallbacks(workQueue);
        }
        drainControlQueue(workQueue);
        CHECK(callback.settlementCount() == 1);
        CHECK(callback.snapshotIndexes().size() == tcBase);
        CHECK(playlist->switchPending() == false);

        // 2) notify=false：零新增 settlement，但代际递增使晚到 IO 结果被丢弃。
        {
            std::shared_ptr<OpenGateDataSource> gate = attachOpenGate(*playlist, 1);
            REQUIRE(playlist->nextSync() == true);
            REQUIRE(playlist->switchPending() == true);
            gate->awaitEntered();
            playlist->cancelPendingSwitch(false);
            CHECK(playlist->switchPending() == false);
            CHECK(callback.settlementCount() == 1);
            gate->openGate();
            gate->awaitReleased();
            drainPostedCallbacks(workQueue);
        }
        drainControlQueue(workQueue);
        CHECK(callback.settlementCount() == 1);
        CHECK(callback.snapshotIndexes().size() == tcBase);
        playlist->stopCurrentTask();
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

    // 候选 04 Q2：User pending 等待期用户「先 play 后 pause」，最后一次操作 pause 必须胜——
    // commit 不得因残留的 Play 意图擅自 _play()，保持 PausedState 且消费拍不再写设备。
    // FIFO 保证：pause 任务在 t≈120 ms 入队，早于 ~500 ms 才到达控制队列的 open 完成回投。
    TEST_CASE("play then pause during pending commit keeps Paused without auto-play")
    {
        TempMediaDir temp("pendPlayPause");
        const std::vector<char> tone = makeToneWavBytes(2);
        REQUIRE(writeBytes(temp.file("a_first.wav"), tone));
        REQUIRE(writeBytes(temp.file("b_second.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.addTrack(temp.file("a_first.wav"));
        player.addTrack(temp.file("b_second.wav"));
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 2; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));
        REQUIRE(waitFor([&fake]() { return fake->nonZeroWriteCalls() >= 5; }, 2000));

        ScopedOpenDelay delay(500);
        const int tcBase = listener.index_change_count.load();
        player.next();
        std::this_thread::sleep_for(std::chrono::milliseconds(120)); // 进入 pending 窗口
        REQUIRE(listener.last_current_index.load() == 0);
        player.play();
        std::this_thread::sleep_for(std::chrono::milliseconds(2)); // 保证 WorkQueue 时间戳严格递增
        player.pause();
        // 前置守门：pause 已在 commit 前生效（落在等待期内的 Paused）。
        REQUIRE(waitForState(player, MusicPlayerState::PausedState, 1500));

        REQUIRE(waitFor(
            [&listener, tcBase]() { return listener.index_change_count.load() > tcBase; }, 3000));
        CHECK(listener.last_current_index.load() == 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(250)); // 给任何误起播留出发酵时间
        CHECK_MESSAGE(player.state() == MusicPlayerState::PausedState,
                      "pending 期先 play 后 pause，commit 仍因残留 play 意图擅自起播");
        const size_t writesAtCommit = fake->writeCalls();
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CHECK(fake->writeCalls() == writesAtCommit); // 消费线程确已停止
        player.stop();
    }

    // 保护性判据（护栏，防止 Q2 矫枉过正）：pending 期「先 pause 后 play」最后一次操作是 play，
    // commit 必须兑现起播新曲并持续送 PCM。
    TEST_CASE("pause then play during pending commit plays committed track")
    {
        TempMediaDir temp("pendPausePlay");
        const std::vector<char> tone = makeToneWavBytes(2);
        REQUIRE(writeBytes(temp.file("a_first.wav"), tone));
        REQUIRE(writeBytes(temp.file("b_second.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.addTrack(temp.file("a_first.wav"));
        player.addTrack(temp.file("b_second.wav"));
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 2; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));

        ScopedOpenDelay delay(500);
        const int tcBase = listener.index_change_count.load();
        player.next();
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        REQUIRE(listener.last_current_index.load() == 0);
        player.pause();
        std::this_thread::sleep_for(std::chrono::milliseconds(2)); // 保证 WorkQueue 时间戳严格递增
        player.play();

        REQUIRE(waitFor(
            [&listener, tcBase]() { return listener.index_change_count.load() > tcBase; }, 3000));
        CHECK(listener.last_current_index.load() == 1);
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState, 1500));
        const size_t base = fake->writeCalls();
        CHECK(waitFor([&fake, base]() { return fake->writeCalls() > base; }, 1500));
        CHECK(fake->isOpen());
        player.stop();
    }

    // 候选 04 Q2：Playing 删当前曲触发 SeatReplacement pending（旧实现会自动预写 play 意图），
    // 用户随后在等待期按 pause：commit 必须保持 Paused，不得擅自恢复播放。
    TEST_CASE("seat replacement pending pause before commit does not auto-play")
    {
        TempMediaDir temp("pendSeatPause");
        const std::vector<char> tone = makeToneWavBytes(2);
        REQUIRE(writeBytes(temp.file("a_first.wav"), tone));
        REQUIRE(writeBytes(temp.file("b_second.wav"), tone));
        REQUIRE(writeBytes(temp.file("c_third.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.addTrack(temp.file("a_first.wav"));
        player.addTrack(temp.file("b_second.wav"));
        player.addTrack(temp.file("c_third.wav"));
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 3; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));
        REQUIRE(waitFor([&fake]() { return fake->nonZeroWriteCalls() >= 5; }, 2000));

        ScopedOpenDelay delay(500);
        const int tcBase = listener.index_change_count.load();
        player.removeTrack(
            0); // 删当前曲 → 补位重开 t1 进入 pending（旧曲 t0 的 m_currentPlayback 仍在）
        std::this_thread::sleep_for(std::chrono::milliseconds(120)); // 越过 50 ms 有界等待
        player.pause();
        REQUIRE(waitForState(player, MusicPlayerState::PausedState, 1500));

        REQUIRE(waitFor(
            [&listener, tcBase]() { return listener.index_change_count.load() > tcBase; }, 3000));
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        CHECK_MESSAGE(player.state() == MusicPlayerState::PausedState,
                      "补位 pending 期用户已 pause，commit 仍按预写 play 意图 / 原状态擅自起播");
        const size_t writesAtCommit = fake->writeCalls();
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CHECK(fake->writeCalls() == writesAtCommit);
        player.stop();
    }

    // 候选 04 Q2：AutoSkip（t0 DataTruncated 触发）pending 等待期用户按 pause：
    // 旧实现 Committed 时因 origin == AutoSkip 恒 _play() 强行起播；修复后 override==Pause 不起播，
    // 设备保持 close（AutoSkip 错误路径已关设备，未重开）。
    TEST_CASE("auto-skip pending pause before commit does not auto-play")
    {
        TempMediaDir temp("pendAutoPause");
        const std::vector<char> fullT0 = makeToneWavBytes(1);
        const size_t dataBytes         = fullT0.size() - 44;
        std::vector<char> truncT0(fullT0.begin(), fullT0.begin() + 44 + dataBytes / 5);
        const std::vector<char> tone = makeToneWavBytes(2);
        REQUIRE(writeBytes(temp.file("a_first.wav"), truncT0));
        REQUIRE(writeBytes(temp.file("b_second.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.addTrack(temp.file("a_first.wav"));
        player.addTrack(temp.file("b_second.wav"));
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 2; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));

        ScopedOpenDelay delay(500); // 声明在 player 后：析构先归零延迟再析构 player
        player.play();
        REQUIRE(waitFor([&listener]() { return listener.error_count.load() >= 1; }, 8000));
        std::this_thread::sleep_for(
            std::chrono::milliseconds(150)); // skipToNextPlayable 50 ms 等待完成
        // 守门：t1 已接受 pending、尚未 commit。
        REQUIRE(listener.last_current_index.load() == 0);
        const int tcBase = listener.index_change_count.load();
        player.pause();
        REQUIRE(waitForState(player, MusicPlayerState::PausedState, 1500));

        REQUIRE(waitFor(
            [&listener, tcBase]() { return listener.index_change_count.load() > tcBase; }, 3000));
        CHECK(listener.last_current_index.load() == 1); // t1 正常 commit、TC 已发布
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        CHECK_MESSAGE(
            player.state() == MusicPlayerState::PausedState,
            "AutoSkip pending 期用户按了 pause，commit 仍因 origin==AutoSkip 强行 _play()");
        CHECK_MESSAGE(!fake->isOpen(),
                      "AutoSkip pending pause 后设备被擅自重新 open（说明触发了 _play）");
        player.stop();
    }

    // 候选 04 Q3：play() 无条件入队、在控制队列内判 pending。pending 期用测试设备 stop 门闩
    // 占住队列，连续投递 stop → play 后放行：修复后队列顺序执行完 stop（取消 pending、落
    // Stopped）再执行 play 任务 → 正常起播当前曲；
    // 旧实现 UI 线程直接看到 switchPending()==true 只写 m_pendingPlayIntent 不入队，
    // 随后排在前面的 stop 把它清掉 ⇒ play 被吞、永久停在 Stopped。
    TEST_CASE("stop then play queued during pending runs in order and plays current track")
    {
        TempMediaDir temp("pendStopPlay");
        const std::vector<char> tone
            = makeToneWavBytes(10); // 长音源：观测窗口内不触发 EOS 自动前进
        REQUIRE(writeBytes(temp.file("a_first.wav"), tone));
        REQUIRE(writeBytes(temp.file("b_second.wav"), tone));
        REQUIRE(writeBytes(temp.file("c_third.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.addTrack(temp.file("a_first.wav"));
        player.addTrack(temp.file("b_second.wav"));
        player.addTrack(temp.file("c_third.wav"));
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 3; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));
        REQUIRE(waitFor([&fake]() { return fake->nonZeroWriteCalls() >= 5; }, 2000));

        ScopedOpenDelay delay(600);
        player.next(); // pending 到 t1
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        REQUIRE(listener.last_current_index.load() == 0);

        // RAII 释放保护：声明在 fake 之后、player 之后（栈展开时先于 player 析构执行），
        // 确保门闩挂起期间任何 REQUIRE 失败抛异常都先放行队列线程，再析构 player join 队列，
        // 杜绝断言失败路径死锁至 ctest TIMEOUT。releaseStopBlock 幂等，正常路径重复调无副作用。
        struct StopBlockReleaseGuard {
            std::shared_ptr<PendingSwitchFakeDevice> dev;
            ~StopBlockReleaseGuard() { dev->releaseStopBlock(); }
        } stopBlockGuard { fake };

        // 用测试设备的一次性 stop 门闩把控制队列确定性地挡在 _pause 里（不清 pending、
        // 不动 switchPending），确保随后的 stop 已入队未执行、而 UI 线程的 play() 看到的
        // switchPending() 必为 true——不靠线程竞态。
        fake->armOneShotStopBlock();
        player.pause();
        const bool entered = fake->waitStopEntered(2000);
        if (!entered) {
            fake->releaseStopBlock();
        }
        REQUIRE(entered);
        REQUIRE(listener.last_current_index.load() == 0); // pending 仍在途

        // 队列仍被门闩挡住：相邻两条命令间隔 2 ms，确保 WorkQueue 按 runTimePointUs 排堆时
        // pause → stop → play 的时间戳严格递增（priority_queue 同 key 不保序）。
        const size_t openBase = fake->openCalls();
        player.stop(); // 已入队、排在被门闩挡住的 _pause 之后
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        player.play(); // Q3：也入队、排在 _stop 之后；旧实现则在 UI 线程看到 pending=true 只记意图
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
        fake->releaseStopBlock();

        // 判据不取「state==Playing」裸值（放行瞬间 _pause 未落 Paused 时旧值就是 Playing，
        // 会 TOCTOU 假阳性），而取「_stop 关闭后设备被重新 open（openCalls 越过基线）且处于
        // Playing」： 只有排在 _stop 之后的 play 任务真正执行 _play() 才能同时满足。
        CHECK_MESSAGE(
            waitFor(
                [&]() {
                    return fake->openCalls() > openBase
                        && player.state() == MusicPlayerState::PlayingState;
                },
                4000),
            "pending 期先 stop 再 play：play 被旧 pending 状态吞掉，stop 后未重开设备起播");
        CHECK(listener.last_current_index.load() == 0); // pending 已被取消，仍是当前曲 t0
        CHECK(fake->isOpen());
        const size_t base = fake->writeCalls();
        CHECK(waitFor([&fake, base]() { return fake->writeCalls() > base; }, 2000));
        player.stop();
    }

    // 候选 04 Q14-1：仅当 override==Play（用户显式 play 意图）在 commit 兑现时先清失败集再
    // _play()。 链路：bad 先因 open 失败进失败集并恢复好文件 → cur 切 targ（截断曲）pending 期按
    // play → targ commit（兑现 Play 应已清失败集）→ targ 解码 DataTruncated 触发 AutoSkip（候选序
    // [bad, cur]）： 失败集已清则重试并命中恢复后的 bad（index 0）；失败集未清则跳过 bad 落到
    // cur（index 1）。
    TEST_CASE("pending play override clears failed tracks when commit fulfills play")
    {
        TempMediaDir temp("pendClearFail");
        const std::vector<char> tone  = makeToneWavBytes(2);
        const std::vector<char> fullT = makeToneWavBytes(1);
        const size_t dataBytes        = fullT.size() - 44;
        std::vector<char> truncTarg(fullT.begin(), fullT.begin() + 44 + dataBytes / 5);
        const std::string badPath  = temp.file("a_bad.wav");
        const std::string curPath  = temp.file("b_cur.wav");
        const std::string targPath = temp.file("c_targ.wav");
        REQUIRE(writeBytes(badPath, tone));
        REQUIRE(writeBytes(curPath, tone));
        REQUIRE(writeBytes(targPath, truncTarg));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.addTrack(badPath); // index 0：bad（先制造失败记账，再恢复好文件）
        player.addTrack(curPath); // index 1：cur（初始当前曲，也是 bad 之后的兜底候选）
        player.addTrack(
            targPath); // index 2：targ（截断曲，pending 目标，commit 后播一会儿报 DataTruncated）
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 3; }, 5000));
        // 首曲 addTrack 已自动登记 index 0 为当前项；显式切到 index 1（cur）并等 TC 落地。
        player.setCurrentIndex(1);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 1; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));
        REQUIRE(waitFor([&fake]() { return fake->nonZeroWriteCalls() >= 5; }, 2000));

        // 第一步：删掉磁盘上的 bad 并 User 切到它 → open 失败 → markTrackFailed(bad)。
        REQUIRE(std::remove(badPath.c_str()) == 0);
        player.setCurrentIndex(0);
        REQUIRE(waitFor(
            [&listener]() {
                return listener.error_count.load() >= 1
                    && listener.last_error_code.load() == ErrorCode::FileOpenFailed;
            },
            3000));
        REQUIRE(listener.last_current_index.load() == 1); // 切失败不改当前曲，仍在 cur
        // 恢复 bad 为好文件：它现在物理可播，只是仍记在会话失败集里。
        REQUIRE(writeBytes(badPath, tone));

        // 第二步：cur next → targ（延迟 500 ms）pending；等待期按 play → commit 到 targ（index
        // 2）。
        ScopedOpenDelay delay(500); // 声明在 player 后
        const int tcBeforeNext = listener.index_change_count.load();
        player.next();
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        REQUIRE(listener.last_current_index.load() == 1); // 尚在 targ pending 窗口内
        player.play();
        REQUIRE(
            waitFor([&listener,
                     tcBeforeNext]() { return listener.index_change_count.load() > tcBeforeNext; },
                    3000));
        REQUIRE(listener.last_current_index.load() == 2); // targ 已 commit

        // 第三步：清掉全局 open 延迟（targ 的 open 已完成），让随后的 AutoSkip 候选走同步快路径。
        FileSource::setOpenDelayForTest(0);
        // targ 是 1 s 声明 / 0.2 s 负载的截断 wav，解码到尾报 DataTruncated → AutoSkip 先试 bad
        // 再试 cur。
        REQUIRE(waitFor(
            [&listener, tcBeforeNext]() {
                return listener.index_change_count.load() >= tcBeforeNext + 2;
            },
            8000));
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        CHECK_MESSAGE(
            listener.last_current_index.load() == 0,
            "override==Play 的 commit 未清除失败集：AutoSkip 跳过了已恢复的 bad（落到 cur）");
        player.stop();
    }

    // 保护性判据（Q5 护栏）：pending 期连续两次 stop 幂等取消（只一次取消语义、状态无重复抖动），
    // 晚到的 IO open 结果零 TC、零起播、零设备写入复活。
    TEST_CASE("stop during pending is idempotent and drops late open result")
    {
        TempMediaDir temp("pendStopIdem");
        const std::vector<char> tone = makeToneWavBytes(2);
        REQUIRE(writeBytes(temp.file("a_first.wav"), tone));
        REQUIRE(writeBytes(temp.file("b_second.wav"), tone));

        MockMusicPlayerListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.addTrack(temp.file("a_first.wav"));
        player.addTrack(temp.file("b_second.wav"));
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 2; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));
        REQUIRE(waitFor([&fake]() { return fake->nonZeroWriteCalls() >= 5; }, 2000));

        ScopedOpenDelay delay(500);
        player.next();
        std::this_thread::sleep_for(std::chrono::milliseconds(120)); // t1 pending 窗口内
        REQUIRE(listener.last_current_index.load() == 0);
        const int tcBase = listener.index_change_count.load();
        player.stop();
        player.stop(); // 幂等第二次
        REQUIRE(waitForState(player, MusicPlayerState::StoppedState, 1500));
        const size_t writesAfterStop = fake->writeCalls();

        // 等到原 t1 open（500 ms）早已结束并回投过之后：晚到结果不得复活任务或起播。
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        CHECK(player.state() == MusicPlayerState::StoppedState);
        CHECK(listener.last_current_index.load() == 0);
        CHECK(listener.index_change_count.load() == tcBase);
        CHECK(fake->writeCalls() == writesAfterStop);
    }

    // 在 onMusicPlayerError 回调内（recoverFromError 投递队列之前）同步注入 AutoSkip
    // 候选的 open 延迟，零跨线程时序竞态（仅供下方 override 不跨会话残留判据使用）。
    struct AutoSkipDelayListener : public MockMusicPlayerListener {
        std::atomic<uint32_t> delayOnErrorMs { 0 };
        void onMusicPlayerError(sdk::ErrorCode code, const std::string &detail, int index,
                                const std::string &path, const std::string &traceId) override
        {
            MockMusicPlayerListener::onMusicPlayerError(code, detail, index, path, traceId);
            const uint32_t ms = delayOnErrorMs.load(std::memory_order_acquire);
            if (ms > 0) {
                FileSource::setOpenDelayForTest(ms);
            }
        }
    };

    // 候选 04 Q2 生命周期边界（复核收口）：跨新意图顶替继承 override **仅当**新会话仍处 pending。
    // 若旧 pending 期已登记 Pause 覆盖，随后新切歌意图顶替旧 pending 且在 50 ms 窗口内
    // **同步 commit**（无 settlement 回调消费 override），则旧会话已非 pending 终结——
    // override 必须立即清零，不得跨「非 pending 区间」残留到后续不相干的 AutoSkip pending，
    // 否则后续 AutoSkip 默认起播会被陈旧 Pause 压住（TC 已切新曲但设备不重开、不出声）。
    TEST_CASE("sync-commit replacement of pending does not leak pause override to next auto-skip")
    {
        TempMediaDir temp("pendSyncReplace");
        const std::vector<char> tone  = makeToneWavBytes(2);
        const std::vector<char> fullT = makeToneWavBytes(1);
        const size_t dataBytes        = fullT.size() - 44;
        std::vector<char> truncT2(fullT.begin(), fullT.begin() + 44 + dataBytes / 5);
        REQUIRE(writeBytes(temp.file("t0.wav"), tone)); // index 0：初始当前曲（长音持续播）
        REQUIRE(writeBytes(temp.file("t1.wav"), tone)); // index 1：pending A 的慢 open 目标
        REQUIRE(
            writeBytes(temp.file("t2.wav"), truncT2)); // index 2：第二次同步 commit 目标（截断）
        REQUIRE(writeBytes(temp.file("t3.wav"), tone)); // index 3：后续 AutoSkip 首候选（好音）

        AutoSkipDelayListener listener;
        std::string logDir = "./log";
        MusicPlayer player(&listener, logDir);
        auto fake = std::make_shared<PendingSwitchFakeDevice>();
        REQUIRE(player.setAudioDeviceForTest(fake));
        player.setPlaybackMode(MusicPlaybackMode::Sequential);
        player.addTrack(temp.file("t0.wav"));
        player.addTrack(temp.file("t1.wav"));
        player.addTrack(temp.file("t2.wav"));
        player.addTrack(temp.file("t3.wav"));
        REQUIRE(waitFor([&player]() { return player.getMusicCount() == 4; }, 5000));
        player.setCurrentIndex(0);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 0; }, 2000));
        player.play();
        REQUIRE(waitForState(player, MusicPlayerState::PlayingState));
        REQUIRE(waitFor([&fake]() { return fake->nonZeroWriteCalls() >= 5; }, 2000));

        // 阶段 1：t0 → t1（open 延迟 800 ms）进入 pending A；100 ms 时清全局延迟（t1 的
        // job 已把 800 ms 读入栈局部变量，仍睡到 ~800 ms 完成），随后 pause 登记 Pause 覆盖。
        ScopedOpenDelay delay(800);
        const auto tBegin = std::chrono::steady_clock::now();
        player.next();
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        REQUIRE(listener.last_current_index.load() == 0); // pending A 在途、未 commit
        FileSource::setOpenDelayForTest(0);
        player.pause();
        REQUIRE(waitForState(player, MusicPlayerState::PausedState, 500));

        // 阶段 2：在 t≈778 ms（旧 open 预计 ~803 ms 完成前的中心窗口内）点选 index 2：
        // beginSwitch 在 ~778 ms 进入 50 ms 有界等待，旧 job 在 ~803 ms 完成释放串行 IO
        // 执行器，t2 job 随即以 0 延迟打开（几 ms 内完成）→ 落在同一窗口内同步 commit t2，
        // 顶替并终结 pending A 而不产生任何 settlement。
        std::this_thread::sleep_until(tBegin + std::chrono::milliseconds(778));
        player.setCurrentIndex(2);
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 2; }, 2000));
        // t2 已同步 commit；用户此前是 Paused，t2 尚未起播。
        REQUIRE(player.state() == MusicPlayerState::PausedState);

        // 阶段 3：起播 t2 使其 DataTruncated 触发 AutoSkip；listener 在 onError 回调里把
        // 候选 open 延迟设为 400 ms，使 AutoSkip 首选候选 t3（index 3）进入 pending B。
        listener.delayOnErrorMs.store(400, std::memory_order_release);
        player.play();
        REQUIRE(waitFor([&listener]() { return listener.error_count.load() >= 1; }, 5000));
        REQUIRE(waitFor([&fake]() { return !fake->isOpen(); }, 2000)); // 解码错误路径已关设备
        // 记录基线：t3 的 400 ms open 尚未完成，pending B 远未 commit。
        const size_t openBaseB   = fake->openCalls();
        const size_t writesBaseB = fake->writeCalls();

        // t3 commit 后：pending B 期间用户未再按 play/pause，合法覆盖应为 None（旧会话的
        // Pause 已随阶段 2 非 pending 终结清零）→ AutoSkip 默认重开设备并 _play() 起播 t3。
        REQUIRE(waitFor([&listener]() { return listener.last_current_index.load() == 3; }, 5000));
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        CHECK_MESSAGE(
            fake->openCalls() > openBaseB,
            "旧 pending 的 Pause 覆盖跨同步 commit 残留，压住后续 AutoSkip commit 的设备重开");
        CHECK_MESSAGE(fake->isOpen(),
                      "后续 AutoSkip pending（override 应为 None）commit 后设备未打开");
        CHECK(waitFor([&fake, writesBaseB]() { return fake->writeCalls() > writesBaseB; }, 1500));
        player.stop();
    }
}

namespace {

// Q15 重入安全判据专用回调：在收到外层 pending commit 的 TC（index==1）时，同步重入调用
// setCurrentIndexSync(2) 切到 t2（窗口内同步 commit，零新 ForTest 钩子）。
class ReentrantTcCallback : public SwitchRecordingCallback {
public:
    std::weak_ptr<MusicPlayList> list;
    std::atomic<bool> fired { false };
    std::atomic<bool> pendingFlagAtOuterTc { true };
    std::atomic<bool> reentrantAccepted { false };

    void putMusicPlayListCurBuf(MusicPropertiesPtr property) override
    {
        if (property == nullptr) {
            return;
        }
        const int index                         = static_cast<int>(property->index);
        std::shared_ptr<MusicPlayList> playlist = list.lock();
        const bool pendingNow = (playlist != nullptr) && playlist->switchPending();
        // 基类在自己的短锁内记录 TC 与 settlement 基线后释放锁；重入切歌必须在锁外执行，
        // 否则同线程再次进入 TC 会被非递归 mutex 自锁。
        SwitchRecordingCallback::putMusicPlayListCurBuf(property);
        if (index == 1 && !fired.exchange(true)) {
            pendingFlagAtOuterTc.store(pendingNow, std::memory_order_release);
            FileSource::setOpenDelayForTest(0);
            if (playlist != nullptr) {
                reentrantAccepted.store(playlist->setCurrentIndexSync(2),
                                        std::memory_order_release);
            }
        }
    }
};

} // namespace

TEST_SUITE("MusicPlayList Pending Switch")
{
    // 候选 04 Q15（重入安全模型）：外层 pending commit 发 TC(1) 时，mock 在 TC 回调里同步
    // 重入一次切歌到 t2（同步 commit 并发 TC(2)）。外层泵必须：
    // 1) 不丢外层已经承诺的那一次 Committed settlement（靠 PublishSelection 自带 thenEmitSettlement
    //    与 info 栈快照，而不是回喂 step 被内层新会话吞掉）；
    // 2) 回调后不读写任何外层成员、不改写 m_selectMusicProperties / m_currentTask / 资源槽，
    //    因此最终当前曲目与当前任务是重入胜出的 t2，且 settlement 总数恰好 1（无重复 settlement）。
    TEST_CASE("TC callback synchronous reentrant switch keeps target and settles once")
    {
        TempMediaDir temp("pendReentrantTc");
        const std::vector<char> tone = makeToneWavBytes(1);
        REQUIRE(writeBytes(temp.file("t0.wav"), tone));
        REQUIRE(writeBytes(temp.file("t1.wav"), tone));
        REQUIRE(writeBytes(temp.file("t2.wav"), tone));

        ReentrantTcCallback callback;
        WorkQueue workQueue;
        AudioSpec devSpec = pendingTestSpec();
        std::shared_ptr<MusicPlayList> playlist
            = std::make_shared<MusicPlayList>(&callback, &workQueue, devSpec);
        callback.list = playlist;
        REQUIRE(playlist->addTrackSync(temp.file("t0.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t1.wav")));
        REQUIRE(playlist->addTrackSync(temp.file("t2.wav")));
        REQUIRE(playlist->setCurrentIndexSync(0));
        const size_t tcBaseline = callback.snapshotIndexes().size();
        REQUIRE(callback.settlementCount() == 0);

        ScopedOpenDelay delay(300);
        CHECK(playlist->nextSync() == true); // 外层切 t1 转 pending
        REQUIRE(playlist->switchPending() == true);
        FileSource::setOpenDelayForTest(0); // 内层重入切 t2 走 50 ms 窗口内同步 open

        REQUIRE(waitFor([&callback]() { return callback.settlementCount() == 1; }, 3000));
        // 余量观察窗：任何迟到的重复 TC / 重复 settlement 都会在这段窗口内暴露。
        std::this_thread::sleep_for(std::chrono::milliseconds(100));

        CHECK(callback.fired.load() == true);
        // 发布序不变量：外层发 TC(1) 时 SwitchSession 的 pending 原子标志已为 false。
        CHECK(callback.pendingFlagAtOuterTc.load() == false);
        CHECK(callback.reentrantAccepted.load() == true);

        const std::vector<int> indexes = callback.snapshotIndexes();
        REQUIRE(indexes.size() == tcBaseline + 2);
        CHECK(indexes[tcBaseline] == 1); // 外层 TC(1)
        CHECK(indexes[tcBaseline + 1] == 2); // 内层重入 TC(2) —— 之后无外层覆写 TC

        // 先 TC（两张 TC 都在 settlement 之前）后 settlement（恰一次 Committed）。
        CHECK(callback.lastTcSettlementCount() == 0);
        {
            std::lock_guard<std::mutex> lock(callback.mutex);
            CHECK(callback.settlementCountAtTc.size() == tcBaseline + 2);
            CHECK(callback.settlementCountAtTc[tcBaseline] == 0);
            CHECK(callback.settlementCountAtTc[tcBaseline + 1] == 0);
        }
        CHECK(callback.settlementCount() == 1);
        REQUIRE(callback.settlements.size() == 1);
        CHECK(callback.settlements.front() == SwitchSettlement::Committed);
        CHECK(callback.settlementOrigins.front() == SwitchOrigin::User);
        CHECK(playlist->switchPending() == false);

        PlaybackTaskPtr task = playlist->currentTask();
        REQUIRE(task != nullptr);
        CHECK(task->trackUid == playlist->trackUidForTest(2)); // 当前任务属于 t2，未被串回 t1

        // 不新增 ForTest 钩子验证 m_selectMusicProperties 也停在 t2：此时 previousSync()
        // 若从 t2(index 2) 出发应回切到 index 1；若被外层残留覆写回 t1(index 1) 则会错跳到 0。
        CHECK(playlist->previousSync() == true);
        PlaybackTaskPtr afterPrev = playlist->currentTask();
        REQUIRE(afterPrev != nullptr);
        CHECK(afterPrev->trackUid == playlist->trackUidForTest(1));
        CHECK(callback.snapshotIndexes().back() == 1);
    }
}
