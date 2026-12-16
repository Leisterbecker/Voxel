#pragma once
// Profiler window (F5): frame graph with stacked CPU phases and GPU time, CPU scopes, GPU passes, job queue
// per category with worker load, chunk generation per LOD level and memory. `profile` prints the same as text.
#include "core/JobSystem.hpp"
#include "core/Profiler.hpp"
#include "render/GpuWorld.hpp"
#include "render/Renderer.hpp"
#include "world/World.hpp"

#include <chrono>
#include <string>
#include <vector>

namespace game {

using namespace vox;

struct ProfilerContext {
    const JobSystem* jobs = nullptr;
    const World* world = nullptr;
    const GpuWorld* gpu = nullptr;
    const Renderer* renderer = nullptr;
};

class ProfilerView {
public:
    bool open = false;
    void draw(const ProfilerContext& ctx);
    // Text summary of the last `frames` frames (console `profile`).
    static void logSummary(const ProfilerContext& ctx, int frames);

private:
    void sampleRates(const ProfilerContext& ctx);
    void drawGraph(const std::vector<prof::FrameRecord>& frames);

    int windowFrames_ = 300;
    float targetFps_ = 60.0f;
    // Job and worker rates, sampled twice per second.
    std::chrono::steady_clock::time_point lastSample_{};
    std::vector<unsigned long long> lastCompleted_;
    std::vector<double> lastBusy_;
    std::vector<double> jobRate_;    // completed per second, per category
    std::vector<double> workerLoad_; // 0..1 per worker
    World::MemoryStats memory_;
};

} // namespace game
