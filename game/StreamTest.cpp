#include "StreamTest.hpp"

#include "core/JobSystem.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <format>
#include <thread>
#include <unordered_map>

namespace game {

using namespace vox;

namespace {

nlohmann::json loadAsset(const std::string& name) {
    return nlohmann::json::parse(paths::readText(paths::asset(name)), nullptr, true, true);
}

// GPU memory bookkeeping with the same budget rules as GpuWorld, without a device.
class CountingSink : public ChunkGpuSink {
public:
    CountingSink(size_t brickCapacity, u32 recordCapacity) : brickCap_(brickCapacity), recordCap_(recordCapacity) {}
    u32 uploadChunk(const Chunk& chunk) override {
        const size_t dense = static_cast<size_t>(chunk.denseBrickCount());
        if (records_.size() >= recordCap_ || bricks_ + dense > brickCap_) {
            failures++;
            return INVALID;
        }
        const u32 id = next_++;
        records_[id] = dense;
        bricks_ += dense;
        peakBricks = std::max(peakBricks, bricks_);
        return id;
    }
    void freeChunk(u32 record) override {
        auto it = records_.find(record);
        if (it == records_.end()) return;
        bricks_ -= it->second;
        records_.erase(it);
    }
    void uploadGrid(int, const std::vector<u32>&, i64vec3) override {}
    size_t bricks() const { return bricks_; }
    size_t peakBricks = 0;
    size_t failures = 0;

private:
    size_t brickCap_;
    u32 recordCap_;
    std::unordered_map<u32, size_t> records_;
    size_t bricks_ = 0;
    u32 next_ = 0;
};

} // namespace

int runStreamTest(const LaunchOptions& options) {
    nlohmann::json settings = loadAsset("settings.json");
    if (!options.settingsOverride.empty())
        settings.merge_patch(nlohmann::json::parse(paths::readText(options.settingsOverride), nullptr, true, true));
    const float voxelSize = settings.value("voxelSize", 0.1f);
    const auto& ws = settings.at("world");
    WorldSettings worldSettings;
    worldSettings.levels = ws.value("levels", 6);
    worldSettings.grid = ivec3(ws.at("grid")[0].get<int>(), ws.at("grid")[1].get<int>(), ws.at("grid")[2].get<int>());
    worldSettings.hysteresis = ws.value("hysteresis", 2);
    const auto& rs = settings.at("renderer");

    MaterialRegistry materials;
    materials.loadFromJson(loadAsset("materials.json"));
    StructureLibrary structures;
    structures.load(loadAsset("structures.json"), materials, worldSettings.levels, voxelSize);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), materials, structures, voxelSize,
                       worldSettings.levels);
    JobSystem jobs(settings.value("workerThreads", 0));
    const size_t brickCapacity = static_cast<size_t>(rs.value("brickBudgetMB", 2048)) * 1024; // 1 KB per brick
    CountingSink sink(brickCapacity, rs.value("chunkRecords", 65536u));
    World world(worldSettings, gen, materials, jobs, sink);
    log::info("Stream test: {} worker threads, budget {} MB", jobs.threadCount(), brickCapacity / 1024);

    const double eye = 1.62 / voxelSize;
    dvec3 pos = options.position ? *options.position / static_cast<double>(voxelSize) : gen.findSpawn();
    auto groundCamera = [&](dvec3 p) {
        p.y = gen.surfaceAt(p.x, p.z).height + eye;
        return p;
    };
    const bool fly = options.fly;
    world.prepareGround(pos);
    if (!fly) pos = groundCamera(pos);
    const dvec3 velocity = (options.move ? *options.move : dvec3(4.3, 0, 0)) / static_cast<double>(voxelSize);

    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    for (;;) {
        world.update(pos);
        const World::Stats st = world.stats();
        if (st.committedLevels == worldSettings.levels && st.pendingJobs == 0) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    log::info("Initial load: {:.2f} s, {:.0f} MB bricks", std::chrono::duration<double>(clock::now() - t0).count(),
              sink.bricks() / 1024.0);

    // Margin of the visible LOD region inside each level's committed box (chunks; < 0: region leaves the box).
    const int L = worldSettings.levels;
    const double marginChunks = worldSettings.hysteresis + 1.0;
    std::vector<int> commits(L, 0), outside(L, 0);
    std::vector<size_t> hiddenFar(L, 0), hiddenNear(L, 0), worstFar(L, 0), worstNear(L, 0);
    size_t samples = 0;
    std::vector<double> worstMargin(L, 1e9);
    std::vector<i64vec3> lastBox(L);
    for (int l = 0; l < L; ++l) lastBox[l] = world.levelView(l).gridMin;
    int frames = 0;
    size_t maxWaiting = 0;
    const double dt = 1.0 / 60.0;
    const auto start = clock::now();
    double nextReport = 1.0;
    double updateSumMs = 0, updateMaxMs = 0, secondMaxMs = 0; // main-thread cost of World::update
    u64 lastGenerated = world.stats().chunksGenerated;
    for (double t = 0.0; t < options.streamTest; t += dt) {
        pos += velocity * dt;
        if (!fly) pos = groundCamera(pos);
        const auto u0 = clock::now();
        world.update(pos);
        const double updateMs = std::chrono::duration<double, std::milli>(clock::now() - u0).count();
        updateSumMs += updateMs, updateMaxMs = std::max(updateMaxMs, updateMs), secondMaxMs = std::max(secondMaxMs, updateMs);
        frames++;
        const World::Stats st = world.stats();
        maxWaiting = std::max(maxWaiting, st.waitingForGpu);
        for (int l = 0; l < L; ++l) {
            const World::LevelView lv = world.levelView(l);
            if (lv.gridMin != lastBox[l]) {
                commits[l]++;
                lastBox[l] = lv.gridMin;
            }
            const double chunkVoxels = static_cast<double>(CHUNK_SIZE << l);
            const dvec3 c = pos / chunkVoxels;
            const dvec3 lo = dvec3(lv.gridMin), hi = lo + dvec3(worldSettings.grid);
            const double rx = worldSettings.grid.x * 0.5 - marginChunks, ry = worldSettings.grid.y * 0.5 - marginChunks;
            const double m = std::min({c.x - lo.x - rx, hi.x - c.x - rx, c.z - lo.z - rx, hi.z - c.z - rx,
                                       (c.y - lo.y - ry) * (rx / std::max(ry, 1.0)), (hi.y - c.y - ry) * (rx / std::max(ry, 1.0))});
            worstMargin[l] = std::min(worstMargin[l], m);
            if (m < 0.0) outside[l]++;
        }
        if (frames % 15 == 0) {
            samples++;
            for (int l = 0; l < L - 1; ++l) {
                const double rxz = (std::min(worldSettings.grid.x, worldSettings.grid.z) * 0.5 - marginChunks) * (CHUNK_SIZE << l);
                const double ry = std::max(worldSettings.grid.y * 0.5 - marginChunks, 1.0) * (CHUNK_SIZE << l);
                const size_t all = world.notShownInRegion(l, pos, rxz, ry);
                const size_t nearOnes = world.notShownInRegion(l, pos, rxz, ry, 0.5);
                hiddenFar[l] += all;
                hiddenNear[l] += nearOnes;
                worstFar[l] = std::max(worstFar[l], all);
                worstNear[l] = std::max(worstNear[l], nearOnes);
            }
        }
        if (t >= nextReport) {
            nextReport += 1.0;
            std::string line;
            for (int l = 0; l < L; ++l) line += std::format(" L{}:{}c/{:+.1f}", l, commits[l], worstMargin[l]);
            log::info("t={:4.1f}s jobs={:6} (chunks queued {:5}, running {:3}) generated {:4}/s update max {:5.1f} ms "
                      "gpuWaiting={:5} bricks={:5.0f}MB |{}",
                      t, st.pendingJobs, st.queuedChunks, st.chunkJobs, st.chunksGenerated - lastGenerated, secondMaxMs,
                      st.waitingForGpu, sink.bricks() / 1024.0, line);
            lastGenerated = st.chunksGenerated;
            secondMaxMs = 0;
        }
        // Real time: the generator gets as much wall-clock time as in the game.
        std::this_thread::sleep_until(start + std::chrono::duration_cast<clock::duration>(std::chrono::duration<double>(t + dt)));
    }
    log::info("Frames {}, max chunks waiting for GPU memory {}, upload failures {}, peak {:.0f} MB", frames, maxWaiting,
              sink.failures, sink.peakBricks / 1024.0);
    log::info("World::update on the main thread: avg {:.2f} ms, max {:.1f} ms", updateSumMs / std::max(frames, 1),
              updateMaxMs);
    for (int l = 0; l < L; ++l)
        log::info("  level {}: {} commits, region outside box {:.0f}% (margin {:+.1f}), chunks shown coarser: "
                  "avg {:.1f} / max {} in region, avg {:.1f} / max {} in inner half",
                  l, commits[l], 100.0 * outside[l] / std::max(frames, 1), worstMargin[l],
                  static_cast<double>(hiddenFar[l]) / std::max<size_t>(samples, 1), worstFar[l],
                  static_cast<double>(hiddenNear[l]) / std::max<size_t>(samples, 1), worstNear[l]);
    return 0;
}

} // namespace game
