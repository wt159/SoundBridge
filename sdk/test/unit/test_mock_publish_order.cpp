// mock 发布序判据（#336）：标量不得超前于序列。
//
// 背景：#334 的 CI 假红（REQUIRE( 488 > 500 )）根因是判据「用原子做谓词、用序列快照取值」，
// 而 mock 的回调是「先发布标量、后入列序列」，两者之间存在窗口。本判据把该窗口变成可判定的：
// 主线程先持住 mock 的 mutex，辅助线程再调回调 —— 生产者必然被挡在锁上；此刻若标量已发布
// 而序列里没有对应项，就是「超前」，判红。
//
// 两种实现的可判定性：
//   旧序（标量先）：生产者 store 之后才阻塞在锁上 ⇒ 等 50 ms 后标量必已发布 ⇒ 判红；
//   新序（入列先）：生产者一开始就阻塞在锁上 ⇒ 标量必未发布 ⇒ 判绿。
// 只依赖「辅助线程已跑到锁上」，不依赖真实音频、不依赖调度精度。
#include "../mocks/PlayerMocks.hpp"
#include <atomic>
#include <chrono>
#include <doctest/doctest.h>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

// 生产者就位后等这么久再断言：跨平台「线程启动 + 两条指令」的抖动远小于此；
// 若真机抖动超过它，说明判据本身也该重新评估，而不是靠加大数值掩盖。
const int kSettleMs = 50;

// 持锁 → 起生产者 → 等它跑到锁上 → 仍持锁执行断言。
// 断言 lambda 只能读裸字段/裸容器：加载器会自锁，这里不能调。
void checkScalarDoesNotLead(std::mutex &mutex, const std::function<void()> &fire,
                            const std::function<void()> &assertOrder)
{
    std::atomic<bool> started { false };
    std::thread producer;
    {
        std::lock_guard<std::mutex> hold(mutex);
        producer = std::thread([&started, &fire]() {
            started.store(true);
            fire();
        });
        // CHECK 不是 fatal，不会在持锁期间抛异常（否则 joinable 的 thread 析构会 terminate）。
        for (int i = 0; i < 200 && !started.load(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        CHECK_MESSAGE(started.load(), "辅助线程未在 200 ms 内启动，本判据不成立");
        std::this_thread::sleep_for(std::chrono::milliseconds(kSettleMs));
        assertOrder();
    }
    producer.join();
}

bool containsValue(const std::vector<uint64_t> &values, uint64_t want)
{
    for (size_t i = 0; i < values.size(); ++i) {
        if (values[i] == want) {
            return true;
        }
    }
    return false;
}

bool containsEvent(const std::vector<std::string> &events, const char *want)
{
    for (size_t i = 0; i < events.size(); ++i) {
        if (events[i] == want) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_SUITE("Mock Publish Order")
{
    TEST_CASE("the position scalar never runs ahead of the recorded sequence")
    {
        MockPlayerCallbacks callbacks;
        checkScalarDoesNotLead(
            callbacks.mutex, [&callbacks]() { callbacks.onPositionChanged(1234); },
            [&callbacks]() {
                const bool recorded = containsValue(callbacks.position_values, 1234);
                CHECK_MESSAGE(!(callbacks.last_position.load() == 1234 && !recorded),
                              "标量超前于序列：last_position 已发布，position_values 里还没有");
            });
        // 收工后单线程读，确认回调确实落到了两处（防「线程没跑」造成的假绿）。
        CHECK(callbacks.last_position.load() == 1234);
        REQUIRE(callbacks.position_values.size() == 1);
        CHECK(callbacks.position_values.back() == 1234);
    }

    TEST_CASE("the state scalar never runs ahead of the recorded sequence")
    {
        MockPlayerCallbacks callbacks;
        checkScalarDoesNotLead(
            callbacks.mutex,
            [&callbacks]() { callbacks.onStateChanged(soundbridge::PlayerState::Playing); },
            [&callbacks]() {
                const bool recorded = !callbacks.state_sequence.empty();
                CHECK_MESSAGE(!(callbacks.last_state.load() == soundbridge::PlayerState::Playing
                                && !recorded),
                              "标量超前于序列：last_state 已发布，state_sequence 还是空的");
            });
        REQUIRE(callbacks.state_sequence.size() == 1);
        CHECK(callbacks.state_sequence.back() == soundbridge::PlayerState::Playing);
    }

    TEST_CASE("the track scalar never runs ahead of the recorded event")
    {
        MockPlayerCallbacks callbacks;
        checkScalarDoesNotLead(
            callbacks.mutex, [&callbacks]() { callbacks.onTrackChanged(7); },
            [&callbacks]() {
                const bool recorded = containsEvent(callbacks.event_sequence, "track");
                CHECK_MESSAGE(
                    !(callbacks.last_track_index.load() == 7 && !recorded),
                    "标量超前于事件：last_track_index 已发布，event_sequence 里还没有 track");
            });
        REQUIRE(callbacks.event_sequence.size() == 1);
        CHECK(callbacks.last_track_index.load() == 7);
    }

    TEST_CASE("the duration scalar never runs ahead of the recorded event")
    {
        MockPlayerCallbacks callbacks;
        checkScalarDoesNotLead(
            callbacks.mutex, [&callbacks]() { callbacks.onDurationChanged(2000); },
            [&callbacks]() {
                const bool recorded = containsEvent(callbacks.event_sequence, "duration");
                CHECK_MESSAGE(
                    !(callbacks.last_duration.load() == 2000 && !recorded),
                    "标量超前于事件：last_duration 已发布，event_sequence 里还没有 duration");
            });
        REQUIRE(callbacks.event_sequence.size() == 1);
        CHECK(callbacks.last_duration.load() == 2000);
    }

    TEST_CASE("the legacy listener state scalar never runs ahead of the recorded event")
    {
        MockMusicPlayerListener listener;
        checkScalarDoesNotLead(
            listener.mutex,
            [&listener]() {
                listener.onMusicPlayerStateChanged(sdk::MusicPlayerState::PlayingState);
            },
            [&listener]() {
                const bool recorded = containsEvent(listener.event_sequence, "state");
                CHECK_MESSAGE(!(listener.last_state.load() == sdk::MusicPlayerState::PlayingState
                                && !recorded),
                              "标量超前于事件：last_state 已发布，event_sequence 里还没有 state");
            });
        REQUIRE(listener.event_sequence.size() == 1);
        CHECK(listener.last_state.load() == sdk::MusicPlayerState::PlayingState);
    }

    TEST_CASE("the legacy listener index scalar never runs ahead of the recorded event")
    {
        MockMusicPlayerListener listener;
        checkScalarDoesNotLead(
            listener.mutex, [&listener]() { listener.onMusicPlayerListCurrentIndexChanged(7); },
            [&listener]() {
                const bool recorded = containsEvent(listener.event_sequence, "track");
                CHECK_MESSAGE(
                    !(listener.last_current_index.load() == 7 && !recorded),
                    "标量超前于事件：last_current_index 已发布，event_sequence 里还没有 track");
            });
        REQUIRE(listener.event_sequence.size() == 1);
        CHECK(listener.last_current_index.load() == 7);
    }

    TEST_CASE("the legacy listener duration scalar never runs ahead of the recorded event")
    {
        MockMusicPlayerListener listener;
        checkScalarDoesNotLead(
            listener.mutex, [&listener]() { listener.onMusicPlayerDurationChanged(2000); },
            [&listener]() {
                const bool recorded = containsEvent(listener.event_sequence, "duration");
                CHECK_MESSAGE(
                    !(listener.last_duration.load() == 2000 && !recorded),
                    "标量超前于事件：last_duration 已发布，event_sequence 里还没有 duration");
            });
        REQUIRE(listener.event_sequence.size() == 1);
        CHECK(listener.last_duration.load() == 2000);
    }

    TEST_CASE("the legacy listener position scalar never runs ahead of the recorded event")
    {
        MockMusicPlayerListener listener;
        checkScalarDoesNotLead(
            listener.mutex, [&listener]() { listener.onMusicPlayerPositionChanged(1234); },
            [&listener]() {
                const bool recorded = containsEvent(listener.event_sequence, "position");
                CHECK_MESSAGE(
                    !(listener.last_position.load() == 1234 && !recorded),
                    "标量超前于事件：last_position 已发布，event_sequence 里还没有 position");
            });
        REQUIRE(listener.event_sequence.size() == 1);
        CHECK(listener.last_position.load() == 1234);
    }

    TEST_CASE("the state counter never runs ahead of the recorded sequence")
    {
        // 计数器也是标量，而且被当成等待谓词用（等 `state_change_count > baseline` 再读序列）。
        MockPlayerCallbacks callbacks;
        checkScalarDoesNotLead(
            callbacks.mutex,
            [&callbacks]() { callbacks.onStateChanged(soundbridge::PlayerState::Playing); },
            [&callbacks]() {
                const bool recorded = !callbacks.state_sequence.empty();
                CHECK_MESSAGE(!(callbacks.state_change_count.load() > 0 && !recorded),
                              "计数超前于序列：state_change_count 已增加，state_sequence 还是空的");
            });
        REQUIRE(callbacks.state_sequence.size() == 1);
        CHECK(callbacks.state_change_count.load() == 1);
    }

    TEST_CASE("the legacy listener index counter never runs ahead of the recorded event")
    {
        MockMusicPlayerListener listener;
        checkScalarDoesNotLead(
            listener.mutex, [&listener]() { listener.onMusicPlayerListCurrentIndexChanged(7); },
            [&listener]() {
                const bool recorded = containsEvent(listener.event_sequence, "track");
                CHECK_MESSAGE(
                    !(listener.index_change_count.load() > 0 && !recorded),
                    "计数超前于事件：index_change_count 已增加，event_sequence 里还没有 track");
            });
        REQUIRE(listener.event_sequence.size() == 1);
        CHECK(listener.index_change_count.load() == 1);
    }
}
