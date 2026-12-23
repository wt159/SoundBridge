#pragma once
#include <AudioCommon.hpp>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

/**
 * @brief 音频输出设备的抽象接口。
 * @details 生产路径的唯一实现是 AudioDevice；测试侧用装饰器替身包住它，按脚本注入失败。
 *          决策见 doc/buffering-switching-spec.md §7.2 与 docs/adr/0011。
 *
 * 接口覆盖 AudioDevice 的全部公开实例方法。设备枚举与选择也在接口内（方法签名保留），
 * 但 2026-12-17 #584 裁决为**显式不支持**：getDeviceList() 恒返回空表、selectDevice()
 * 恒返回 -1（将来实现另立票）；替身仍原样转发内层，不承担设备表保真责任。静态测试钩子不进本接口。
 */
class IAudioDevice {
public:
    using AudDevPair = std::pair<uint64_t, std::string>;

    virtual ~IAudioDevice() = default;

    virtual std::vector<AudDevPair> getDeviceList() = 0;
    virtual int getDeviceSpec(AudioSpec &spec)      = 0;
    virtual int selectDevice(uint64_t id)           = 0;
    virtual int open()                              = 0;
    virtual int close()                             = 0;
    virtual bool isOpen() const                     = 0;
    // 返回真实结果：未 open 返回 -1；重复 start 是**幂等成功**（返回 0）——
    // `_play()` 在「播放中重复 play()」时会再次调用 start()，把它当失败会误报
    // AudioDeviceStartFailed（实现见 AudioDevice.cpp:148-154）。
    virtual int start()                             = 0;
    virtual int stop()                              = 0;
    // Push mode：成功返回 0，失败返回负数（沿用 SDL_QueueAudio 的返回值语义）。
    virtual int write(const void *data, size_t len) = 0;
    virtual size_t getQueuedBytes() const           = 0;
    virtual void clearQueue()                       = 0;
};
