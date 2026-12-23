#include "ScanExecutor.h"
#include <utility>

namespace sdk {

ScanExecutor::ScanExecutor()
    : ExecutorShell(std::make_shared<Shared>())
{
    std::shared_ptr<Shared> shared = std::static_pointer_cast<Shared>(m_state);
    startThread([shared]() {
        for (;;) {
            Job job;
            {
                std::unique_lock<std::mutex> lock(shared->mutex);
                shared->wake.wait(lock,
                                  [&shared]() { return shared->stopping || shared->hasPending; });
                // 停止优先于待执行作业：调用方在 shutdown 前已把请求置为 cancelled，
                // 未开始的作业再跑一遍只会白读盘。
                if (shared->stopping) {
                    shared->exited = true;
                    shared->idle.notify_all();
                    return;
                }
                job                = std::move(shared->pending);
                shared->pending    = Job();
                shared->hasPending = false;
            }
            if (job) {
                job();
            }
        }
    });
}

ScanExecutor::~ScanExecutor()
{
    shutdown(std::chrono::milliseconds(200));
}

void ScanExecutor::submit(const Job &job)
{
    std::shared_ptr<Shared> shared = std::static_pointer_cast<Shared>(m_state);
    std::lock_guard<std::mutex> lock(shared->mutex);
    if (shared->stopping) {
        return;
    }
    // 深度为 1：尚未开始的旧作业被替换。正在执行的那一份不在队列里，由调用方
    // 通过请求的 cancelled 位作废（ADR 0021 决策 6）。
    shared->pending    = job;
    shared->hasPending = true;
    shared->wake.notify_one();
}

void ScanExecutor::shutdown(std::chrono::milliseconds graceMs)
{
    std::shared_ptr<Shared> shared = std::static_pointer_cast<Shared>(m_state);
    stopThread(graceMs, [&shared]() {
        shared->pending    = Job();
        shared->hasPending = false;
    });
}

} // namespace sdk
