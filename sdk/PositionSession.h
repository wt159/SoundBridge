#pragma once

#include <atomic>
#include <cstdint>

namespace sdk {

// 位置会话：播放位置上报不变量（归属 uid、单调基准、会话代际）的唯一持有者
// （规格 §3 / §5 / #88）。迟到 / 乱序的拒绝、seek 回退与新曲归零都只在这里表达；
// MusicPlayer 消费拍只采样位置并交给 commit()，不自己写代际 / 归属 / 基准判据。
// 消费线程取当前代际、控制线程开新会话与提交，内部用原子量，不加锁。
class PositionSession {
public:
    PositionSession()
        : m_epoch(0)
        , m_floor(0)
        , m_trackUid(0)
    {
    }

    // 开新会话（换曲 / seek / 从停机重播）：递增代际、归零单调基准，返回新代际。
    uint64_t begin()
    {
        const uint64_t next = m_epoch.fetch_add(1) + 1;
        m_floor.store(0);
        return next;
    }

    // 取当前代际：消费拍在投递上报任务前采样，供回投时识别迟到。
    uint64_t epoch() const { return m_epoch.load(); }

    // 提交一次位置；返回是否应上报（false = 迟到 / 乱序 / 不属于当前会话）。
    // resetFloor = 合法回退或新归属（seek 与换曲首报）：重设归属与基准并接受。
    // 非 reset 的样本必须与当前归属 uid 一致且不回退，否则整条丢弃。
    bool commit(uint64_t epoch, uint64_t trackUid, uint64_t positionMs, bool resetFloor)
    {
        if (epoch != m_epoch.load()) {
            return false;
        }
        if (resetFloor) {
            m_trackUid.store(trackUid);
            m_floor.store(positionMs);
            return true;
        }
        if (trackUid != m_trackUid.load()) {
            return false;
        }
        if (positionMs < m_floor.load()) {
            return false;
        }
        m_floor.store(positionMs);
        return true;
    }

private:
    std::atomic<uint64_t> m_epoch;
    std::atomic<uint64_t> m_floor;
    std::atomic<uint64_t> m_trackUid;
};

} // namespace sdk
