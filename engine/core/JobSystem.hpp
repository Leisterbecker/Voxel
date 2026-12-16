#pragma once
// Minimal priority thread pool. Lower priority value = runs earlier.
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

namespace vox {

class JobSystem {
public:
    explicit JobSystem(unsigned threadCount = 0);
    ~JobSystem();
    JobSystem(const JobSystem&) = delete;
    JobSystem& operator=(const JobSystem&) = delete;

    void submit(float priority, std::function<void()> job);
    size_t pending() const;
    unsigned threadCount() const { return static_cast<unsigned>(workers_.size()); }

private:
    struct Job {
        float priority;
        unsigned long long order;
        std::function<void()> fn;
        bool operator<(const Job& o) const {
            if (priority != o.priority) return priority > o.priority; // min-heap
            return order > o.order;
        }
    };
    void workerLoop();

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::priority_queue<Job> queue_;
    std::vector<std::thread> workers_;
    unsigned long long counter_ = 0;
    std::atomic<size_t> running_{0};
    bool stop_ = false;
};

} // namespace vox
