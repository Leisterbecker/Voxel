#pragma once
// Lightweight built-in profiler.
//
//  * VOX_PROFILE_SCOPE("Name") times a scope. On the main thread the times are summed per frame into a
//    history ring (shown as graphs/tables in the profiler window). While a trace is recorded, scopes of
//    all threads are also stored as events and written as Chrome trace JSON (ui.perfetto.dev).
//  * Counters (bricks used, pending jobs, ...) and GPU pass times are stored per frame next to the scopes.
//  * With the CMake option VOX_TRACY the same macros also feed the Tracy profiler.
// Names must be string literals (or otherwise live for the whole program).
#include "core/Types.hpp"

#include <array>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

#ifdef VOX_TRACY
#include <tracy/Tracy.hpp>
#define VOX_TRACY_ZONE(name) ZoneScopedN(name)
#else
#define VOX_TRACY_ZONE(name)
#endif

#define VOX_PROF_CONCAT2(a, b) a##b
#define VOX_PROF_CONCAT(a, b) VOX_PROF_CONCAT2(a, b)
#define VOX_PROFILE_SCOPE(name)                                                                                        \
    VOX_TRACY_ZONE(name);                                                                                              \
    static const int VOX_PROF_CONCAT(voxProfId, __LINE__) = ::vox::prof::registerScope(name);                          \
    ::vox::prof::Scope VOX_PROF_CONCAT(voxProfScope, __LINE__)(VOX_PROF_CONCAT(voxProfId, __LINE__))

namespace vox::prof {

constexpr int MAX_SCOPES = 48;
constexpr int MAX_COUNTERS = 24;
constexpr int MAX_GPU_PASSES = 8;
constexpr int HISTORY = 600; // frames

using Clock = std::chrono::steady_clock;
u64 nowNs(); // since program start

int registerScope(const char* name);
const char* scopeName(int id);
int scopeCount();
int registerCounter(const char* name);
const char* counterName(int id);
int counterCount();

void setThreadName(const char* name); // for traces and Tracy
bool isMainThread();

class Scope {
public:
    explicit Scope(int id) : id_(id), start_(nowNs()) {}
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;

private:
    int id_;
    u64 start_;
};

// One frame of the history. Scope times are inclusive (nested scopes are also counted in their parent).
struct FrameRecord {
    u64 index = 0;
    float frameMs = 0;  // main loop iteration, wall time
    float gpuMs = 0;    // sum of GPU passes
    std::array<float, MAX_SCOPES> scopeMs{};
    std::array<float, MAX_GPU_PASSES> gpuPassMs{};
    std::array<float, MAX_COUNTERS> counters{};
};

// Main thread: marks frame boundaries (also Tracy's FrameMark).
void beginFrame();
void endFrame();
// Values of the current frame.
void counter(int id, double value);
void gpuPasses(const std::vector<std::pair<const char*, float>>& passes); // from the renderer (previous frames)
int gpuPassCount();
const char* gpuPassName(int i);

// Tracy GPU zones from the renderer's timestamp queries (D-T6). Without VOX_TRACY both are no-ops and the
// renderer skips the calibration. gpuTimelineStart: a timestamp the GPU wrote just now (aligns GPU and CPU clocks),
// period in ns per tick. gpuTimeline: ticks[count + 1], pass i runs from ticks[i] to ticks[i + 1]; names must stay
// valid (string literals); all passes are nested in one zone per frame.
#ifdef VOX_TRACY
inline constexpr bool TRACY_BUILT = true;
#else
inline constexpr bool TRACY_BUILT = false;
#endif
void gpuTimelineStart(int64_t gpuTicks, float periodNs);
void gpuTimeline(const uint64_t* ticks, const char* const* names, int count);

// History, oldest first (up to HISTORY frames). Paused history keeps its content.
std::vector<FrameRecord> history(int maxFrames = HISTORY);
void setPaused(bool paused);
bool paused();
u64 frameIndex();

struct Summary {
    int frames = 0;
    double frameAvg = 0, frameP50 = 0, frameP95 = 0, frameP99 = 0, frameMax = 0, gpuAvg = 0;
    std::vector<std::pair<std::string, double>> scopesAvg, scopesMax, gpuPassesAvg, countersAvg, countersMax;
};
Summary summarize(const std::vector<FrameRecord>& frames);

// Trace recording (all threads). Returns false if a trace is already running.
bool startTrace(double seconds, std::filesystem::path file);
bool tracing();
// Called by endFrame; writes the file when the time is over. Returns the written file once.
std::filesystem::path pollTraceFinished();

} // namespace vox::prof
