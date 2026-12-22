#pragma once

#include "NonCopyable.hpp"
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace sdk {

// 两类后台 IO 执行器（切歌重开 SwitchOpenExecutor、目录扫描 ScanExecutor）共用的
// 线程生命周期外壳：启动一条专用线程、停止时持锁丢弃尚未执行的作业、唤醒并至多
// 等 graceMs，超时即 detach（ADR 0020 决策 5 / ADR 0021 决策 7）。
//
// 队列形态与作业语义不在外壳里：两类执行器各有自己的排队方式，且不复用同一实例
// （ADR 0021 决策 4）。派生类的 Shared 状态继承 State，worker 循环仍由派生类给出。
class ExecutorShell : NonCopyable {
public:
    struct State {
        std::mutex mutex;
        std::condition_variable wake;
        std::condition_variable idle;
        bool stopping = false;
        bool exited   = false;
    };

protected:
    explicit ExecutorShell(std::shared_ptr<State> state);
    ~ExecutorShell() = default;

    // 派生类成员就绪后调用：在一条新线程上执行 worker。
    void startThread(const std::function<void()> &worker);

    // 停止并回收线程（幂等）：置 stopping，持 state.mutex 调用 abandonLocked 丢弃
    // 尚未执行的作业（可空），唤醒线程，至多等 graceMs；超时 detach（见类注释）。
    void stopThread(std::chrono::milliseconds graceMs,
                    const std::function<void()> &abandonLocked);

    std::shared_ptr<State> m_state;

private:
    std::thread m_thread;
    bool m_shutdown = false;
};

} // namespace sdk
