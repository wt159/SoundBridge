#include "ExecutorShell.h"
#include <utility>

namespace sdk {

ExecutorShell::ExecutorShell(std::shared_ptr<State> state)
    : m_state(std::move(state))
{
}

void ExecutorShell::startThread(const std::function<void()> &worker)
{
    m_thread = std::thread(worker);
}

void ExecutorShell::stopThread(std::chrono::milliseconds graceMs,
                               const std::function<void()> &abandonLocked)
{
    if (m_shutdown) {
        return;
    }
    m_shutdown = true;

    std::shared_ptr<State> state = m_state;
    {
        std::lock_guard<std::mutex> lock(state->mutex);
        state->stopping = true;
        if (abandonLocked) {
            abandonLocked();
        }
    }
    state->wake.notify_all();

    if (!m_thread.joinable()) {
        return;
    }
    {
        std::unique_lock<std::mutex> lock(state->mutex);
        if (state->idle.wait_for(lock, graceMs, [&state]() { return state->exited; })) {
            m_thread.join();
            return;
        }
    }
    // 超时：线程还卡在 open() / read() 里。ADR 0020 决策 5 / ADR 0021 决策 7 明确
    // 允许 detach——它只持有 shared 与请求对象，目标对象析构后结果会被弱引用丢弃。
    m_thread.detach();
}

} // namespace sdk
