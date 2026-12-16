#include "core/JobSystem.hpp"

#include <algorithm>

namespace vox {

JobSystem::JobSystem(unsigned threadCount) {
    if (threadCount == 0) {
        const unsigned hw = std::max(2u, std::thread::hardware_concurrency());
        threadCount = std::max(1u, hw - 1); // leave one core for the main thread
    }
    workers_.reserve(threadCount);
    for (unsigned i = 0; i < threadCount; ++i) workers_.emplace_back([this] { workerLoop(); });
}

JobSystem::~JobSystem() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    for (auto& t : workers_) t.join();
}

void JobSystem::submit(float priority, std::function<void()> job) {
    {
        std::lock_guard lock(mutex_);
        queue_.push(Job{priority, counter_++, std::move(job)});
    }
    cv_.notify_one();
}

size_t JobSystem::pending() const {
    std::lock_guard lock(mutex_);
    return queue_.size() + running_.load();
}

void JobSystem::workerLoop() {
    for (;;) {
        Job job;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
            if (stop_) return;
            job = std::move(const_cast<Job&>(queue_.top()));
            queue_.pop();
            running_++;
        }
        job.fn();
        running_--;
    }
}

} // namespace vox
