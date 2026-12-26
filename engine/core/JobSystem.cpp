#include "core/JobSystem.hpp"

#include "core/Profiler.hpp"

#include <algorithm>
#include <cstring>
#include <string>

namespace vox {

JobSystem::JobSystem(unsigned threadCount) {
    if (threadCount == 0) {
        const unsigned hw = std::max(2u, std::thread::hardware_concurrency());
        threadCount = std::max(1u, hw - 1); // leave one core for the main thread
    }
    backgroundLimit_ = std::max(1u, threadCount / 3);
    busyNs_ = std::make_unique<std::atomic<unsigned long long>[]>(threadCount);
    for (unsigned i = 0; i < threadCount; ++i) busyNs_[i] = 0;
    workers_.reserve(threadCount);
    for (unsigned i = 0; i < threadCount; ++i) workers_.emplace_back([this, i] { workerLoop(i); });
}

JobSystem::~JobSystem() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    cv_.notify_all();
    for (auto& t : workers_) t.join();
}

int JobSystem::category(const char* name) {
    const int n = categoryCount_.load();
    for (int i = 0; i < n; ++i)
        if (categories_[i].name.load() == name || std::strcmp(categories_[i].name.load(), name) == 0) return i;
    std::lock_guard lock(categoryMutex_);
    const int m = categoryCount_.load();
    for (int i = n; i < m; ++i)
        if (std::strcmp(categories_[i].name.load(), name) == 0) return i;
    if (m >= MAX_CATEGORIES) return MAX_CATEGORIES - 1;
    categories_[m].scope = prof::registerScope(name);
    categories_[m].name = name;
    categoryCount_ = m + 1;
    return m;
}

void JobSystem::submit(float priority, std::function<void()> job, const char* categoryName) {
    const int c = category(categoryName);
    categories_[c].queued++;
    {
        std::lock_guard lock(mutex_);
        queue_.push(Job{priority, counter_++, std::move(job), c});
    }
    cv_.notify_one();
}

size_t JobSystem::pending() const {
    std::lock_guard lock(mutex_);
    return queue_.size() + parked_.size() + running_.load();
}

void JobSystem::setBackground(const char* name) { categories_[category(name)].background = true; }

void JobSystem::setBackgroundLimit(unsigned n) {
    {
        std::lock_guard lock(mutex_);
        backgroundLimit_ = std::max(1u, n);
        for (unsigned free = backgroundLimit_ > backgroundRunning_ ? backgroundLimit_ - backgroundRunning_ : 0;
             free > 0 && !parked_.empty(); --free) {
            queue_.push(std::move(const_cast<Job&>(parked_.top())));
            parked_.pop();
        }
    }
    cv_.notify_all();
}

std::vector<JobSystem::CategoryStats> JobSystem::categoryStats() const {
    std::vector<CategoryStats> out;
    for (int i = 0; i < categoryCount_.load(); ++i) {
        const Category& c = categories_[i];
        out.push_back({c.name.load(), c.queued.load(), c.running.load(), c.completed.load(), c.totalNs.load() * 1e-6,
                       c.maxNs.load() * 1e-6});
    }
    return out;
}

std::vector<double> JobSystem::workerBusyMs() const {
    std::vector<double> out;
    for (size_t i = 0; i < workers_.size(); ++i) out.push_back(busyNs_[i].load() * 1e-6);
    return out;
}

void JobSystem::workerLoop(unsigned index) {
    const std::string threadName = "Worker " + std::to_string(index + 1);
    static std::array<std::string, 64> names; // stable storage for the trace/Tracy thread names
    if (index < names.size()) {
        names[index] = threadName;
        prof::setThreadName(names[index].c_str());
    }
    for (;;) {
        Job job;
        bool background = false;
        {
            std::unique_lock lock(mutex_);
            for (;;) {
                cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
                if (stop_) return;
                job = std::move(const_cast<Job&>(queue_.top()));
                queue_.pop();
                background = categories_[job.category].background.load(std::memory_order_relaxed);
                if (!background) break;
                if (backgroundRunning_ < backgroundLimit_) {
                    backgroundRunning_++;
                    break;
                }
                parked_.push(std::move(job)); // back when a running background job finishes
            }
            running_++;
        }
        Category& c = categories_[job.category];
        c.queued--;
        c.running++;
        const unsigned long long start = prof::nowNs();
        {
#ifdef VOX_TRACY
            ZoneScopedN("Job");
            ZoneName(c.name.load(), std::strlen(c.name.load()));
#endif
            prof::Scope scope(c.scope);
            job.fn();
        }
        const unsigned long long ns = prof::nowNs() - start;
        busyNs_[index] += ns;
        c.totalNs += ns;
        unsigned long long prev = c.maxNs.load();
        while (ns > prev && !c.maxNs.compare_exchange_weak(prev, ns)) {
        }
        c.running--;
        c.completed++;
        if (background) {
            bool woke = false;
            {
                std::lock_guard lock(mutex_);
                backgroundRunning_--;
                if (!parked_.empty()) {
                    queue_.push(std::move(const_cast<Job&>(parked_.top())));
                    parked_.pop();
                    woke = true;
                }
            }
            if (woke) cv_.notify_one();
        }
        running_--;
    }
}

} // namespace vox
