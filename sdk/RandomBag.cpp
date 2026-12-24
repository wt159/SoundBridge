#include "RandomBag.h"
#include <algorithm>
#include <utility>

namespace sdk {

RandomBag::RandomBag()
    : m_bag()
    , m_cursor(0)
    , m_built(false)
    , m_builtMode(MusicPlaybackMode::Sequential)
    , m_builtGeneration(0)
    , m_engine(std::random_device {}())
    , m_shuffleMutex()
    , m_shuffle()
{
}

bool RandomBag::pickNext(const std::vector<uint64_t> &allUids, uint64_t currentUid,
                         MusicPlaybackMode mode, uint64_t generation, bool allowReshuffle,
                         uint64_t &uid)
{
    if (mode != MusicPlaybackMode::Random) {
        return false;
    }
    if (!ensureValid(mode, generation)) {
        rebuild(allUids, currentUid, mode, generation); // 首次调用即建袋（决策 1）
    }
    // 单条判定必须早于重洗：否则「建袋（洗 1 次）→ 撞空 → 重洗（洗第 2 次）」会在
    // 首次前进里连洗两次。
    const bool singleTrack = (allUids.size() == 1 && currentUid != 0);
    if (m_cursor >= m_bag.size()) {
        if (singleTrack) {
            uid = currentUid; // 决策 13：显式退化，不重洗
            return true;
        }
        if (!allowReshuffle) {
            return false; // 一次前进至多重洗一次：失败链在袋空处终止
        }
        rebuild(allUids, currentUid, mode, generation);
        if (m_cursor >= m_bag.size()) {
            return false;
        }
    }
    uid = m_bag.at(m_cursor);
    ++m_cursor;
    return true;
}

void RandomBag::remove(uint64_t uid, MusicPlaybackMode mode, uint64_t generation)
{
    if (!ensureValid(mode, generation)) {
        return;
    }
    for (size_t i = m_cursor; i < m_bag.size(); ++i) {
        if (m_bag.at(i) == uid) {
            m_bag.erase(m_bag.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
    }
}

void RandomBag::clear()
{
    m_bag.clear();
    m_cursor = 0;
    m_built  = false;
}

void RandomBag::setShuffle(std::function<void(std::vector<uint64_t> &)> fn)
{
    std::lock_guard<std::mutex> lock(m_shuffleMutex);
    m_shuffle = std::move(fn);
}

bool RandomBag::built(MusicPlaybackMode mode, uint64_t generation) const
{
    return ensureValid(mode, generation);
}

std::vector<uint64_t> RandomBag::remaining(MusicPlaybackMode mode, uint64_t generation) const
{
    if (!ensureValid(mode, generation)) {
        return std::vector<uint64_t>();
    }
    std::lock_guard<std::mutex> lock(m_shuffleMutex);
    if (m_cursor >= m_bag.size()) {
        return std::vector<uint64_t>();
    }
    return std::vector<uint64_t>(m_bag.begin() + static_cast<std::ptrdiff_t>(m_cursor),
                                 m_bag.end());
}

bool RandomBag::ensureValid(MusicPlaybackMode mode, uint64_t generation) const
{
    if (!m_built) {
        return false;
    }
    if (m_builtMode != mode || m_builtGeneration != generation) {
        m_built  = false;
        m_cursor = 0;
        m_bag.clear();
        return false;
    }
    return true;
}

void RandomBag::rebuild(const std::vector<uint64_t> &allUids, uint64_t currentUid,
                        MusicPlaybackMode mode, uint64_t generation)
{
    m_bag.clear();
    m_cursor = 0;
    m_bag.reserve(allUids.size());
    for (uint64_t entryUid : allUids) {
        if (entryUid == currentUid) {
            continue;
        }
        m_bag.push_back(entryUid);
    }
    // std::function 不可原子化：互斥量下拷贝注入器，解锁后再调用（决策 D2）。
    std::function<void(std::vector<uint64_t> &)> injector;
    {
        std::lock_guard<std::mutex> lock(m_shuffleMutex);
        injector = m_shuffle;
    }
    if (injector) {
        injector(m_bag);
    } else {
        std::shuffle(m_bag.begin(), m_bag.end(), m_engine);
    }
    m_built           = true;
    // 记录模式快照与代次快照（决策 5/7）：两者任一失配即视为失效。
    m_builtMode       = mode;
    m_builtGeneration = generation;
}

} // namespace sdk
