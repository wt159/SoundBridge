#include "../fixtures/SyntheticWav.hpp"
#include "../fixtures/TempMediaDir.hpp"
#include <IAudioDevice.h>
#include <MusicPlayer.h>
#include <atomic>
#include <chrono>
#include <doctest/doctest.h>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

// 纯内存假音频设备：只维护开关状态，不触碰 SDL 音频后端，消除真实设备时序噪声。
class FakeDev : public IAudioDevice {
public:
    std::vector<AudDevPair> getDeviceList() override { return {}; }
    int getDeviceSpec(AudioSpec &spec) override
    {
        spec.sampleRate     = 44100;
        spec.numChannel     = 2;
        spec.bytesPerSample = 2;
        spec.bitsPerSample  = 16;
        spec.format         = AudioFormatS16;
        spec.durationMs     = 0;
        return 0;
    }
    int selectDevice(uint64_t) override { return 0; }
    int open() override
    {
        m_open.store(true);
        return 0;
    }
    int close() override
    {
        m_open.store(false);
        return 0;
    }
    bool isOpen() const override { return m_open.load(); }
    int start() override { return m_open.load() ? 0 : -1; }
    int stop() override { return 0; }
    int write(const void *, size_t) override { return 0; }
    size_t getQueuedBytes() const override { return 0; }
    void clearQueue() override { }

private:
    std::atomic<bool> m_open { false };
};

// 互斥锁保护的状态序列记录器：供工作队列线程回调与测试线程读取并发使用。
class StateListener : public sdk::MusicPlayerListener {
public:
    std::atomic<bool> sawPlaying { false };

    void onMusicPlayerStateChanged(sdk::MusicPlayerState state) override
    {
        std::lock_guard<std::mutex> lock(m_mtx);
        m_states.push_back(static_cast<int>(state));
        if (state == sdk::MusicPlayerState::PlayingState) {
            sawPlaying.store(true);
        }
    }
    void onMusicPlayerListCurrentIndexChanged(int) override { }
    void onMusicPlayerDurationChanged(uint64_t) override { }
    void onMusicPlayerPositionChanged(uint64_t) override { }
    void onMusicPlayerMusicListChanged(std::list<sdk::MusicIndex>) override { }
    void onMusicPlayerError(sdk::ErrorCode, const std::string &, int, const std::string &,
                            const std::string &) override
    {
    }

    std::vector<int> states() const
    {
        std::lock_guard<std::mutex> lock(m_mtx);
        return m_states;
    }

private:
    mutable std::mutex m_mtx;
    std::vector<int> m_states;
};

// 有界条件轮询（1ms 步长，达成即返回）；只用于前置就绪，不做析构后静默窗 sleep 采样。
template <typename F> bool waitUntil(F &&pred, int timeoutMs)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return pred();
}

} // namespace

TEST_SUITE("MusicPlayer Teardown Serial")
{
    TEST_CASE("destruction after pause/play bursts closes device and avoids adjacent state repeats")
    {
        std::string logDir = "./log";
        TempMediaDir temp("t04teardown");
        const std::string wavPath = temp.write("one.wav", makeToneWavBytes(1));
        REQUIRE_FALSE(wavPath.empty());

        for (int r = 0; r < 50; ++r) {
            CAPTURE(r);
            // listener 与 dev 在外层声明，保证后于内层 player 析构。
            StateListener listener;
            std::shared_ptr<FakeDev> dev = std::make_shared<FakeDev>();
            // 能红变异：~Impl → stopConsumerThread() 移到 shutdown() 前（M1 TSan）
            {
                sdk::MusicPlayer player(&listener, logDir);
                REQUIRE(player.setAudioDeviceForTest(dev));
                player.addMusicDir(temp.dir());
                REQUIRE(waitUntil([&]() { return player.getMusicCount() >= 1; }, 5000));
                player.play();
                REQUIRE(waitUntil([&]() { return listener.sawPlaying.load(); }, 5000));
                for (int k = 0; k < 20; ++k) {
                    if (k % 2 == 0) {
                        player.pause();
                    } else {
                        player.play();
                    }
                }
                // 不等 Stopped 直接离开内层作用域同步析构，死锁由 CTest TIMEOUT 180 兜底。
            }
            // 能红变异：Impl::_releaseAudio → m_audioDev->close() 改 m_audioDev->stop()（M2）
            CHECK_FALSE(dev->isOpen());

            const std::vector<int> seq = listener.states();
            bool noAdjacentDup         = true;
            for (size_t i = 1; i < seq.size(); ++i) {
                if (seq[i] == seq[i - 1]) {
                    noAdjacentDup = false;
                    break;
                }
            }
            // 能红变异：Impl::updatePlayState → m_lastReportedState == state 改 !=（M3）
            CHECK(noAdjacentDup);
        }
    }
}
