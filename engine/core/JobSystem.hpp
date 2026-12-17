#pragma once
// Minimal priority thread pool. Lower priority value = runs earlier.
// Jobs carry a category (string literal) for statistics and traces (profiler window, `profile`).
#include <array>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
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

    void submit(float priority, std::function<void()> job, const char* category = "Job");
    size_t pending() const;
    unsigned threadCount() const { return static_cast<unsigned>(workers_.size()); }

    struct CategoryStats {
        const char* name;
        unsigned long long queued, running, completed;
        double totalMs, maxMs; // execution time since start
    };
    std::vector<CategoryStats> categoryStats() const;
    std::vector<double> workerBusyMs() const; // cumulative busy time per worker

private:
    static constexpr int MAX_CATEGORIES = 16;
    struct Category {
        std::atomic<const char*> name{nullptr};
        int scope = 0;
        std::atomic<unsigned long long> queued{0}, running{0}, completed{0}, totalNs{0}, maxNs{0};
    };
    int category(const char* name);

    struct Job {
        float priority;
        unsigned long long order;
        std::function<void()> fn;
        int category = 0;
        bool operator<(const Job& o) const {
            if (priority != o.priority) return priority > o.priority; // min-heap
            return order > o.order;
        }
    };
    void workerLoop(unsigned index);

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::priority_queue<Job> queue_;
    std::vector<std::thread> workers_;
    unsigned long long counter_ = 0;
    std::atomic<size_t> running_{0};
    std::array<Category, MAX_CATEGORIES> categories_;
    std::atomic<int> categoryCount_{0};
    std::mutex categoryMutex_;
    std::unique_ptr<std::atomic<unsigned long long>[]> busyNs_;
    bool stop_ = false;
};

} // namespace vox
