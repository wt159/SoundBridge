#include "SwitchOpenExecutor.h"

namespace sdk {

SwitchOpenExecutor::SwitchOpenExecutor()
    : ExecutorShell(std::make_shared<Shared>())
{
    std::shared_ptr<Shared> shared = std::static_pointer_cast<Shared>(m_state);
    startThread([shared]() {
        for (;;) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock<std::mutex> lock(shared->mutex);
                shared->wake.wait(lock, [&shared]() {
                    return shared->stopping || !shared->jobs.empty();
                });
                if (shared->stopping && shared->jobs.empty()) {
                    shared->exited = true;
                    shared->idle.notify_all();
                    return;
                }
                job = shared->jobs.front();
                shared->jobs.pop_front();
            }
            if (job->fn) {
                job->fn();
            }
            {
                // 与 runBounded 的等待配对：done=true 之后，job 写入的结果对
                // 唤醒方可见（互斥量提供 happens-before）。
                std::lock_guard<std::mutex> lock(job->mutex);
                job->finished = true;
            }
            job->done.notify_all();
        }
    });
}

SwitchOpenExecutor::~SwitchOpenExecutor()
{
    shutdown(std::chrono::milliseconds(200));
}

SwitchOpenExecutor::WaitResult SwitchOpenExecutor::runBounded(std::chrono::milliseconds waitMs,
                                                              const std::function<void()> &job)
{
    std::shared_ptr<Shared> shared = std::static_pointer_cast<Shared>(m_state);
    std::shared_ptr<Job> request   = std::make_shared<Job>();
    request->fn                    = job;
    {
        std::lock_guard<std::mutex> lock(shared->mutex);
        if (shared->stopping) {
            return WaitResult::Stopped;
        }
        shared->jobs.push_back(request);
    }
    shared->wake.notify_one();

    std::unique_lock<std::mutex> lock(request->mutex);
    if (request->done.wait_for(lock, waitMs, [&request]() { return request->finished; })) {
        return WaitResult::Completed;
    }
    return WaitResult::TimedOut;
}

void SwitchOpenExecutor::shutdown(std::chrono::milliseconds graceMs)
{
    std::shared_ptr<Shared> shared = std::static_pointer_cast<Shared>(m_state);
    stopThread(graceMs, [&shared]() {
        // 尚未执行的请求：本执行器不会再跑它们，把等待方（若有）立刻放行。
        while (!shared->jobs.empty()) {
            std::shared_ptr<Job> abandoned = shared->jobs.front();
            shared->jobs.pop_front();
            std::lock_guard<std::mutex> jobLock(abandoned->mutex);
            abandoned->finished = true;
            abandoned->done.notify_all();
        }
    });
}

} // namespace sdk
