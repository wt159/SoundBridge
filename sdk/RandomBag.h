#pragma once

#include "PlaybackMode.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <random>
#include <vector>

namespace sdk {

// Random 洗牌袋（ADR 0022）：Random 模式下的「本轮未提供 uid」剩余集。
// 袋即全部状态（不存已抽出历史）：元素是 uid、保序；[0, cursor) 是已消耗前缀，
// 永不参与删除 / 移动。全部读写只在唯一工作线程；模式与模式代次由调用方按次传入
// （setPlaybackMode 不过队列，袋不改原子），建袋时记快照，失配即视为失效并真正丢弃。
class RandomBag {
public:
    RandomBag();
    RandomBag(const RandomBag &)            = delete;
    RandomBag &operator=(const RandomBag &) = delete;

    // 取下一张牌（决策 1-4/13）：mode != Random 直接 false（不建不丢）；未建或快照失配时
    // 用 allUids（当前列表序，排除 currentUid）重建；单条列表显式退化返回 currentUid，
    // 不再二次重洗；袋空且 allowReshuffle 时内联重洗一次并取第 1 条，否则 false。
    bool pickNext(const std::vector<uint64_t> &allUids, uint64_t currentUid, MusicPlaybackMode mode,
                  uint64_t generation, bool allowReshuffle, uint64_t &uid);

    // 按 uid 幂等剔除（决策 6/9）：只搜 [cursor, end)，已消耗前缀不参与，游标不移动。
    void remove(uint64_t uid, MusicPlaybackMode mode, uint64_t generation);

    // 清空（决策 12）：清袋、游标归零、未建。模式 / 代次快照留着无害，下次重建覆写。
    void clear();

    // 仅供测试（ADR 0022 D2/D3）：洗牌注入器与袋的三态观测面。
    // 传 nullptr / 空 function 即复位，默认走 std::shuffle；只在测试设、测完归零。
    void setShuffle(std::function<void(std::vector<uint64_t> &)> fn);
    // 未建 / 已建（含已抽空）。快照 / 代次失配时按「丢弃」处理并真正落地。
    bool built(MusicPlaybackMode mode, uint64_t generation) const;
    // 剩余条目（[cursor, end) 的拷贝，保序）；未建时为空。互斥量下拷贝，不返回内部引用。
    std::vector<uint64_t> remaining(MusicPlaybackMode mode, uint64_t generation) const;

private:
    // 失效校验（决策 5/7）：快照或代次不一致即真正丢弃（清空 + 游标归零 + 未建）。
    bool ensureValid(MusicPlaybackMode mode, uint64_t generation) const;
    // 重建 / 重洗（决策 1/4/8）：集合 = allUids 减去 currentUid，按传入顺序填袋后洗牌。
    void rebuild(const std::vector<uint64_t> &allUids, uint64_t currentUid, MusicPlaybackMode mode,
                 uint64_t generation);

    // 袋状态加 mutable：const 观测面在快照失配时必须真正丢弃（只在访问器返回 false 会让
    // 「切出再切回仍是未建」不成立）。
    mutable std::vector<uint64_t> m_bag;
    mutable size_t m_cursor;
    mutable bool m_built;
    mutable MusicPlaybackMode m_builtMode;
    mutable uint64_t m_builtGeneration;
    std::mt19937 m_engine;
    // 洗牌注入器（决策 D2）：互斥量只保护「取用注入器」与「拷贝观测值」，不保护袋本身。
    mutable std::mutex m_shuffleMutex;
    std::function<void(std::vector<uint64_t> &)> m_shuffle;
};

} // namespace sdk
