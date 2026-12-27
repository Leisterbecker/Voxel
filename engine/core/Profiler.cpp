#include "core/Profiler.hpp"

#include "core/Log.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>

#ifdef VOX_TRACY
#include <tracy/TracyC.h>
#endif

namespace vox::prof {

namespace {

const Clock::time_point g_epoch = Clock::now();

struct Registry {
    std::mutex mutex;
    std::array<const char*, MAX_SCOPES> scopes{};
    std::atomic<int> scopeCount{0};
    std::array<const char*, MAX_COUNTERS> counters{};
    std::atomic<int> counterCount{0};
    std::array<const char*, MAX_GPU_PASSES> gpuPasses{};
    int gpuPassCount = 0;
};
Registry& registry() {
    static Registry r;
    return r;
}

struct Event {
    const char* name;
    u64 start, dur;
};
struct CounterSample {
    u64 ts;
    int id; // >= 0 counter, -1 frame ms, -2 gpu ms
    float value;
};
struct ThreadBuffer {
    u32 tid = 0;
    std::string name;
    std::mutex mutex;
    std::vector<Event> events;
};

struct Trace {
    std::mutex mutex; // guards buffers list and file state
    std::vector<std::unique_ptr<ThreadBuffer>> buffers;
    std::atomic<bool> active{false};
    u64 startNs = 0, endNs = 0;
    std::filesystem::path file;
    std::vector<CounterSample> counters; // main thread only
    std::filesystem::path finished;
    std::atomic<bool> writing{false}; // the file is written on its own thread (the main thread does not wait)
    std::thread writer;
    ~Trace() {
        if (writer.joinable()) writer.join();
    }
};
Trace& trace() {
    static Trace t;
    return t;
}

ThreadBuffer& threadBuffer() {
    thread_local ThreadBuffer* buffer = [] {
        Trace& t = trace();
        std::lock_guard lock(t.mutex);
        auto b = std::make_unique<ThreadBuffer>();
        b->tid = static_cast<u32>(t.buffers.size() + 1);
        b->name = "Thread " + std::to_string(b->tid);
        t.buffers.push_back(std::move(b));
        return t.buffers.back().get();
    }();
    return *buffer;
}

std::atomic<std::thread::id> g_mainThread{};

struct FrameState {
    std::mutex mutex; // history access
    FrameRecord current;
    u64 frameStart = 0;
    u64 index = 0;
    std::vector<FrameRecord> ring = std::vector<FrameRecord>(HISTORY);
    size_t head = 0, size = 0;
    bool paused = false;
};
FrameState& frames() {
    static FrameState f;
    return f;
}

int registerName(const char** names, std::atomic<int>& count, int max, const char* name) {
    Registry& r = registry();
    std::lock_guard lock(r.mutex);
    const int n = count.load();
    for (int i = 0; i < n; ++i)
        if (std::strcmp(names[i], name) == 0) return i;
    if (n >= max) return max - 1; // overflow shares the last slot
    names[n] = name;
    count.store(n + 1);
    return n;
}

// What a finished trace writes, taken out of the live buffers in one short step on the main thread.
struct TraceSnapshot {
    struct Thread {
        u32 tid;
        std::string name;
        std::vector<Event> events;
    };
    std::vector<Thread> threads;
    std::vector<CounterSample> counters;
    u64 startNs = 0, endNs = 0;
    std::filesystem::path file;
};

TraceSnapshot takeTrace(Trace& t) {
    TraceSnapshot snap;
    for (const auto& b : t.buffers) {
        std::lock_guard lock(b->mutex);
        snap.threads.push_back({b->tid, b->name, {}});
        snap.threads.back().events.swap(b->events);
    }
    snap.counters.swap(t.counters);
    snap.startNs = t.startNs, snap.endNs = t.endNs, snap.file = t.file;
    return snap;
}

void writeTrace(const TraceSnapshot& t) {
    std::string out = "{\"displayTimeUnit\":\"ms\",\"traceEvents\":[\n";
    bool first = true;
    auto add = [&](const std::string& e) {
        if (!first) out += ",\n";
        out += e;
        first = false;
    };
    size_t events = 0;
    for (const auto& b : t.threads) {
        add(std::format(R"({{"name":"thread_name","ph":"M","pid":1,"tid":{},"args":{{"name":"{}"}}}})", b.tid, b.name));
        for (const Event& e : b.events) {
            add(std::format(R"({{"name":"{}","ph":"X","pid":1,"tid":{},"ts":{:.3f},"dur":{:.3f}}})", e.name, b.tid,
                            (e.start - t.startNs) / 1000.0, e.dur / 1000.0));
            ++events;
        }
    }
    for (const CounterSample& c : t.counters) {
        const char* name = c.id == -1 ? "Frame ms" : c.id == -2 ? "GPU ms" : counterName(c.id);
        add(std::format(R"({{"name":"{}","ph":"C","pid":1,"ts":{:.3f},"args":{{"value":{:.3f}}}}})", name,
                        (c.ts - t.startNs) / 1000.0, c.value));
    }
    out += "\n]}\n";
    std::error_code ec;
    if (t.file.has_parent_path()) std::filesystem::create_directories(t.file.parent_path(), ec);
    std::ofstream(t.file) << out;
    log::info("Trace gespeichert: {} ({} Ereignisse, {:.1f} s) - anzeigen in ui.perfetto.dev oder chrome://tracing",
              t.file.string(), events, (t.endNs - t.startNs) / 1e9);
}

} // namespace

u64 nowNs() { return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - g_epoch).count()); }

int registerScope(const char* name) {
    Registry& r = registry();
    return registerName(r.scopes.data(), r.scopeCount, MAX_SCOPES, name);
}
const char* scopeName(int id) { return registry().scopes[id]; }
int scopeCount() { return registry().scopeCount.load(); }

int registerCounter(const char* name) {
    Registry& r = registry();
    return registerName(r.counters.data(), r.counterCount, MAX_COUNTERS, name);
}
const char* counterName(int id) { return registry().counters[id]; }
int counterCount() { return registry().counterCount.load(); }

void setThreadName(const char* name) {
    ThreadBuffer& b = threadBuffer();
    std::lock_guard lock(b.mutex);
    b.name = name;
#ifdef VOX_TRACY
    tracy::SetThreadName(name);
#endif
}

bool isMainThread() { return std::this_thread::get_id() == g_mainThread.load(); }

Scope::~Scope() {
    const u64 end = nowNs();
    const u64 dur = end - start_;
    if (isMainThread()) frames().current.scopeMs[id_] += static_cast<float>(dur * 1e-6);
    if (trace().active.load(std::memory_order_relaxed)) {
        ThreadBuffer& b = threadBuffer();
        std::lock_guard lock(b.mutex);
        b.events.push_back({scopeName(id_), start_, dur});
    }
}

void beginFrame() {
    if (g_mainThread.load() == std::thread::id()) {
        g_mainThread = std::this_thread::get_id();
        setThreadName("Main");
    }
    FrameState& f = frames();
    f.current = FrameRecord{};
    f.current.index = f.index;
    f.frameStart = nowNs();
}

void endFrame() {
    FrameState& f = frames();
    const u64 now = nowNs();
    f.current.frameMs = static_cast<float>((now - f.frameStart) * 1e-6);
    Trace& t = trace();
    if (t.active.load()) {
        std::lock_guard lock(t.mutex);
        t.counters.push_back({now, -1, f.current.frameMs});
        t.counters.push_back({now, -2, f.current.gpuMs});
        for (int i = 0; i < counterCount(); ++i) t.counters.push_back({now, i, f.current.counters[i]});
        {
            ThreadBuffer& b = threadBuffer();
            std::lock_guard bl(b.mutex);
            b.events.push_back({"Frame", f.frameStart, now - f.frameStart});
        }
        if (now >= t.endNs) {
            // Formatting a trace takes seconds; before, the main thread did it and the game stood still (D-T11).
            t.active = false;
            t.writing = true;
            if (t.writer.joinable()) t.writer.join();
            t.writer = std::thread([&t, snap = takeTrace(t)] {
                writeTrace(snap);
                std::lock_guard lock(t.mutex);
                t.finished = snap.file;
                t.writing = false;
            });
        }
    }
    {
        std::lock_guard lock(f.mutex);
        if (!f.paused) {
            f.ring[f.head] = f.current;
            f.head = (f.head + 1) % HISTORY;
            f.size = std::min<size_t>(f.size + 1, HISTORY);
        }
    }
    f.index++;
#ifdef VOX_TRACY
    FrameMark;
    for (int i = 0; i < counterCount(); ++i) TracyPlot(counterName(i), static_cast<double>(f.current.counters[i]));
#endif
}

void counter(int id, double value) { frames().current.counters[id] = static_cast<float>(value); }

void gpuPasses(const std::vector<std::pair<const char*, float>>& passes) {
    Registry& r = registry();
    FrameRecord& cur = frames().current;
    cur.gpuMs = 0;
    for (const auto& [name, ms] : passes) {
        int id = -1;
        for (int i = 0; i < r.gpuPassCount; ++i)
            if (std::strcmp(r.gpuPasses[i], name) == 0) id = i;
        if (id < 0 && r.gpuPassCount < MAX_GPU_PASSES) {
            id = r.gpuPassCount++;
            r.gpuPasses[id] = name;
        }
        if (id < 0) continue;
        cur.gpuPassMs[id] = ms;
        cur.gpuMs += ms;
    }
}
int gpuPassCount() { return registry().gpuPassCount; }
const char* gpuPassName(int i) { return registry().gpuPasses[i]; }

#ifdef VOX_TRACY
namespace {
// One GPU context for the renderer's queue, fed from timestamps that were already read back (no Tracy queries
// in the command buffers). Only used by the render thread; the context is bound to it.
struct GpuTimeline {
    bool ready = false;
    uint8_t context = 0;
    uint16_t nextQuery = 0;
    std::deque<___tracy_source_location_data> locations; // stable addresses for Tracy
    std::vector<std::pair<const char*, const ___tracy_source_location_data*>> byName;

    const ___tracy_source_location_data* location(const char* name) {
        for (const auto& [n, loc] : byName)
            if (n == name) return loc;
        locations.push_back({name, name, "GPU", 0, 0});
        byName.emplace_back(name, &locations.back());
        return &locations.back();
    }
};
GpuTimeline& gpuTimelineState() {
    static GpuTimeline t;
    return t;
}
} // namespace

void gpuTimelineStart(int64_t gpuTicks, float periodNs) {
    GpuTimeline& t = gpuTimelineState();
    if (t.ready) return;
    t.context = static_cast<uint8_t>(tracy::GetGpuCtxCounter().fetch_add(1, std::memory_order_relaxed));
    // Bound to this thread (like OpenGL): zone ends carry no thread id in the C API.
    ___tracy_emit_gpu_new_context_serial({gpuTicks, periodNs, t.context, 0, uint8_t(tracy::GpuContextType::Vulkan)});
    static constexpr char NAME[] = "GPU (Renderer)";
    ___tracy_emit_gpu_context_name_serial({t.context, NAME, uint16_t(sizeof(NAME) - 1)});
    t.ready = true;
}

void gpuTimeline(const uint64_t* ticks, const char* const* names, int count) {
    GpuTimeline& t = gpuTimelineState();
    if (!t.ready || count <= 0) return;
#ifdef TRACY_ON_DEMAND
    if (!___tracy_connected()) return; // a frame is sent completely or not at all
#endif
    static constexpr const char* FRAME = "GPU-Bild";
    // Each query id belongs to one zone edge; times are sent in chronological order (Tracy detects wrap-arounds
    // by jumps backwards).
    const auto begin = [&](const char* name, uint64_t tick) {
        const uint16_t q = t.nextQuery++;
        ___tracy_emit_gpu_zone_begin_serial({reinterpret_cast<uint64_t>(t.location(name)), q, t.context});
        ___tracy_emit_gpu_time_serial({static_cast<int64_t>(tick), q, t.context});
    };
    const auto end = [&](uint64_t tick) {
        const uint16_t q = t.nextQuery++;
        ___tracy_emit_gpu_zone_end_serial({q, t.context});
        ___tracy_emit_gpu_time_serial({static_cast<int64_t>(tick), q, t.context});
    };
    begin(FRAME, ticks[0]);
    for (int i = 0; i < count; ++i) {
        begin(names[i], ticks[i]);
        end(ticks[i + 1]);
    }
    end(ticks[count]);
}
#else
void gpuTimelineStart(int64_t, float) {}
void gpuTimeline(const uint64_t*, const char* const*, int) {}
#endif

std::vector<FrameRecord> history(int maxFrames) {
    FrameState& f = frames();
    std::lock_guard lock(f.mutex);
    const size_t n = std::min<size_t>(f.size, static_cast<size_t>(std::max(0, maxFrames)));
    std::vector<FrameRecord> out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) out.push_back(f.ring[(f.head + HISTORY - n + i) % HISTORY]);
    return out;
}

void setPaused(bool p) {
    std::lock_guard lock(frames().mutex);
    frames().paused = p;
}
bool paused() { return frames().paused; }
u64 frameIndex() { return frames().index; }

Summary summarize(const std::vector<FrameRecord>& frames) {
    Summary s;
    s.frames = static_cast<int>(frames.size());
    if (frames.empty()) return s;
    std::vector<double> ft;
    for (const auto& f : frames) ft.push_back(f.frameMs);
    std::sort(ft.begin(), ft.end());
    auto pct = [&](double p) { return ft[std::min(ft.size() - 1, static_cast<size_t>(std::ceil(p * ft.size())) - 1)]; };
    double sum = 0, gpu = 0;
    for (const auto& f : frames) sum += f.frameMs, gpu += f.gpuMs;
    const double n = static_cast<double>(frames.size());
    s.frameAvg = sum / n;
    s.frameP50 = pct(0.5), s.frameP95 = pct(0.95), s.frameP99 = pct(0.99), s.frameMax = ft.back();
    s.gpuAvg = gpu / n;
    for (int i = 0; i < scopeCount(); ++i) {
        double a = 0, m = 0;
        for (const auto& f : frames) a += f.scopeMs[i], m = std::max<double>(m, f.scopeMs[i]);
        s.scopesAvg.emplace_back(scopeName(i), a / n);
        s.scopesMax.emplace_back(scopeName(i), m);
    }
    for (int i = 0; i < gpuPassCount(); ++i) {
        double a = 0;
        for (const auto& f : frames) a += f.gpuPassMs[i];
        s.gpuPassesAvg.emplace_back(gpuPassName(i), a / n);
    }
    for (int i = 0; i < counterCount(); ++i) {
        double a = 0, m = 0;
        for (const auto& f : frames) a += f.counters[i], m = std::max<double>(m, f.counters[i]);
        s.countersAvg.emplace_back(counterName(i), a / n);
        s.countersMax.emplace_back(counterName(i), m);
    }
    return s;
}

bool startTrace(double seconds, std::filesystem::path file) {
    Trace& t = trace();
    std::lock_guard lock(t.mutex);
    if (t.active || t.writing) return false;
    if (t.writer.joinable()) t.writer.join();
    for (const auto& b : t.buffers) {
        std::lock_guard bl(b->mutex);
        b->events.clear();
    }
    t.counters.clear();
    t.startNs = nowNs();
    t.endNs = t.startNs + static_cast<u64>(seconds * 1e9);
    t.file = std::move(file);
    t.finished.clear();
    t.active = true;
    return true;
}

bool tracing() { return trace().active.load() || trace().writing.load(); }

std::filesystem::path pollTraceFinished() {
    Trace& t = trace();
    std::lock_guard lock(t.mutex);
    auto f = t.finished;
    t.finished.clear();
    return f;
}

} // namespace vox::prof
