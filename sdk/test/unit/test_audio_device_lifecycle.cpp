#include <AudioCommon.hpp>
#include <AudioDevice.h>
#include <doctest/doctest.h>
#include <vector>

// 判据纪律（doc/test-integrity-spec.md §5）：
// - 每例至少一个**能红**的断言；只调用不判的用例等于没有判据。
// - 设备的可用性由分支表达，不用裸 return 静默跳过：不可用时仍要判失败值的形态。
// - 弱判（公开返回值不携带信息，只能观测 isOpen()）在用例名后标 `// weak:`。

TEST_SUITE("AudioDevice Lifecycle")
{
    TEST_CASE("default construction initializes")
    {
        AudioDevice device;
        // getDeviceSpec() 恒返回 0 且回填构造时的默认规格（AudioDevice::getDeviceSpec →
        // Impl::getAudioSpec）， 所以「返回 0」不构成判据；要判的是回填的内容（先例见
        // test_audio_device.cpp 的 "Default audio spec values"）。
        AudioSpec spec;
        CHECK(device.getDeviceSpec(spec) == 0);
        CHECK(spec.sampleRate == 44100);
        CHECK(spec.numChannel == 2);
        CHECK(spec.format == AudioFormatS16);
        CHECK(!device.isOpen());
    }

    TEST_CASE("open succeeds")
    {
        AudioDevice device;
        const int ret = device.open();
        if (ret == 0) {
            CHECK(device.isOpen());
            CHECK(device.close() == 0);
            CHECK(!device.isOpen());
        } else {
            // 无可用声卡（headless / dummy 驱动缺失）：失败值必须是 -1，且不得留下
            // 「半开」状态——这两条在任何环境下都成立，所以本例不需要跳过。
            CHECK_MESSAGE(ret == -1, "open 的失败返回值应为 -1，实际 " << ret);
            CHECK(!device.isOpen());
        }
    }

    TEST_CASE("open twice returns error or handles gracefully")
    {
        AudioDevice device;
        const int ret1 = device.open();
        if (ret1 != 0) {
            CHECK_MESSAGE(ret1 == -1, "open 的失败返回值应为 -1，实际 " << ret1);
            return;
        }
        CHECK(device.isOpen());
        // 重复 open 必须被拒（AudioDevice::Impl::open 的 m_isOpen 检查）：放行会覆盖 m_deviceID，
        // 先前那个 SDL 句柄再也没人关得掉。
        CHECK_MESSAGE(device.open() == -1, "重复 open 必须返回 -1");
        CHECK(device.isOpen()); // 被拒的那次不得把已有设备关掉
        device.close();
        CHECK(!device.isOpen());
    }

    TEST_CASE("close without open is safe") // weak:
    {
        AudioDevice device;
        // 未 open 时 close() 走「设备未打开」的早退分支，恒返回 0，可观测的只剩
        // isOpen() 仍为 false。分辨力接近 0，只能保证「不崩且不误置状态」。
        CHECK(device.close() == 0);
        CHECK(!device.isOpen());
    }

    TEST_CASE("start without open is safe")
    {
        AudioDevice device;
        // 未 open 才是失败（AudioDevice::Impl::start 的 m_isOpen 检查）；与「播放中重复 play()」的
        // 幂等成功必须区分开，否则 AudioDeviceStartFailed 会被误报。
        CHECK_MESSAGE(device.start() == -1, "未 open 时 start 必须返回 -1");
        CHECK(!device.isOpen());
    }

    TEST_CASE("stop without start is safe") // weak:
    {
        AudioDevice device;
        const int ret = device.open();
        if (ret != 0) {
            CHECK_MESSAGE(ret == -1, "open 的失败返回值应为 -1，实际 " << ret);
            return;
        }
        // 未 start 时 stop() 同样早退、恒返回 0；只能判它没有把设备关掉。
        CHECK(device.stop() == 0);
        CHECK(device.isOpen());
        device.close();
    }

    TEST_CASE("full lifecycle: open -> start -> stop -> close")
    {
        AudioDevice device;
        const int ret = device.open();
        if (ret != 0) {
            CHECK_MESSAGE(ret == -1, "open 的失败返回值应为 -1，实际 " << ret);
            return;
        }
        CHECK(device.isOpen());
        CHECK(device.start() == 0);
        // 重复 start 是幂等成功，不是失败（AudioDevice::Impl::start 的 m_isStart 早退）：
        // _play() 在播放中重复调用会走到这里，报错会污染错误计数。
        CHECK_MESSAGE(device.start() == 0, "重复 start 必须幂等成功");
        CHECK(device.stop() == 0);
        CHECK(device.isOpen()); // stop 只暂停，不关闭
        device.close();
        CHECK(!device.isOpen());
    }

    // weak: 旧实现同样保留 isOpen()/start() 语义（差异仅在误报 ERROR 日志）；
    // 只能断早退分支不破坏状态机与随后可重开，日志面人工核对（#644 D3）。
    TEST_CASE("repeated stop and close are idempotent and device can reopen") // weak:
    {
        AudioDevice device;
        // 未 open 时 stop()/close() 走静默早退：不误报错误、不改变状态机。
        CHECK(device.stop() == 0);
        CHECK(device.close() == 0);
        CHECK(!device.isOpen());
        CHECK(device.start() == -1);

        const int ret = device.open();
        if (ret != 0) {
            CHECK_MESSAGE(ret == -1, "open 的失败返回值应为 -1，实际 " << ret);
            return;
        }
        CHECK(device.isOpen());
        CHECK(device.start() == 0);
        // 重复 stop 只暂停一次、不关闭设备；重复 close 幂等且不改已关闭状态。
        CHECK(device.stop() == 0);
        CHECK(device.stop() == 0);
        CHECK(device.isOpen());
        CHECK(device.close() == 0);
        CHECK(device.close() == 0);
        CHECK(!device.isOpen());
        CHECK(device.start() == -1);

        // 早退分支不得破坏状态：随后仍可重新 open()+start()。
        REQUIRE(device.open() == 0);
        CHECK(device.isOpen());
        CHECK(device.start() == 0);
        device.stop();
        device.close();
        CHECK(!device.isOpen());
    }
}

TEST_SUITE("AudioDevice Write Operations")
{
    TEST_CASE("write with null data returns error")
    {
        AudioDevice device;
        // 契约（doc/test-integrity-spec.md §5.3）：**未 open 时** write 一律返回 -1，
        // 与 data / len 无关。open 之后传 NULL 是未定义行为，本用例不覆盖，
        // 生产侧也不加 null 守卫——判据不得把一个未定义行为写成契约。
        CHECK(!device.isOpen());
        CHECK(device.write(nullptr, 1024) == -1);
    }

    TEST_CASE("write with zero length returns error")
    {
        AudioDevice device;
        uint8_t data[1024] = { 0 };
        // 同上：这里的 -1 来自「未 open」，不是零长度守卫。已 open 的设备上零长度
        // 会真实返回 0（SDL_QueueAudio 全有或全无），要判它得先改契约。
        CHECK(!device.isOpen());
        CHECK(device.write(data, 0) == -1);
    }

    TEST_CASE("write after open fills buffer")
    {
        AudioDevice device;
        const int ret = device.open();
        if (ret != 0) {
            CHECK_MESSAGE(ret == -1, "open 的失败返回值应为 -1，实际 " << ret);
            return;
        }
        std::vector<uint8_t> data(1024, 0x00);
        // write 返回的是 SDL_QueueAudio 的结果（0 = 成功），不携带字节数；
        // 「写进去多少」只能从 getQueuedBytes() 观测。
        CHECK_MESSAGE(device.write(data.data(), data.size()) == 0, "入队应成功");
        CHECK_MESSAGE(device.getQueuedBytes() >= data.size(),
                      "入队后队列长度应至少增长 data.size()");
        device.clearQueue();
        CHECK(device.getQueuedBytes() == 0);
        device.close();
    }
}

TEST_SUITE("AudioDevice Queue Management")
{
    TEST_CASE("getQueuedBytes returns 0 initially") // weak:
    {
        AudioDevice device;
        // 未 open 时 getQueuedBytes() 短路返回 0，这个 0 不能证明队列为空。
        // 补一次 open，判「新设备队列确实为空」——两个 0 的来源不同。
        CHECK(device.getQueuedBytes() == 0);
        const int ret = device.open();
        if (ret != 0) {
            CHECK_MESSAGE(ret == -1, "open 的失败返回值应为 -1，实际 " << ret);
            return;
        }
        CHECK_MESSAGE(device.getQueuedBytes() == 0, "新 open 的设备队列应为空");
        device.close();
    }

    TEST_CASE("clearQueue resets queue")
    {
        AudioDevice device;
        const int ret = device.open();
        if (ret != 0) {
            CHECK_MESSAGE(ret == -1, "open 的失败返回值应为 -1，实际 " << ret);
            return;
        }
        // 先真的入队再清：否则「清空后为 0」在空队列上恒真，用例不可能变红。
        std::vector<uint8_t> data(4096, 0x00);
        REQUIRE_MESSAGE(device.write(data.data(), data.size()) == 0, "入队应成功");
        REQUIRE_MESSAGE(device.getQueuedBytes() >= data.size(), "入队后队列应有数据");
        device.clearQueue();
        CHECK_MESSAGE(device.getQueuedBytes() == 0, "clearQueue 之后队列应为空");
        device.close();
    }
}
