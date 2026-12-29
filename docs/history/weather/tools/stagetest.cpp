// High and low water (D-W51) without a GPU.
//   stagetest find x z radius            : places (m) by a river where a flood of 1.5 m covers most ground
//   stagetest check x z[,x z ...] [stage ...] : makes the level-0 chunks around a place at each stage; counts water that stands open to the
//                                          air at its side or below (must stay what it is at stage 0), flooded ground, time per chunk
//   stagetest follow x z                 : a loaded world follows the stage up, down and back; its chunks against freshly made ones,
//                                          and a pit and a block of the player must outlast it
//   seafind | seacheck | seafollow      : the same with a storm surge (D-W55): the numbers are m the sea stands above its level
// Exit code 1 if something is wrong. Build with docs/history/worldgen/tools/build.sh.
#include "core/JobSystem.hpp"
#include "core/Paths.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <nlohmann/json.hpp>
#include <sstream>
#include <thread>

using namespace vox;

struct Sink : ChunkGpuSink {
    u32 next = 0;
    u32 uploadChunk(const Chunk&) override { return next++; }
    void freeChunk(u32) override {}
    void uploadGrid(int, const std::vector<u32>&, i64vec3) override {}
};
static void parallel(size_t n, const std::function<void(size_t)>& f) {
    std::vector<std::thread> pool;
    std::atomic<size_t> next{0};
    for (unsigned t = 0; t < std::thread::hardware_concurrency(); ++t)
        pool.emplace_back([&] {
            for (size_t i; (i = next++) < n;) f(i);
        });
    for (auto& t : pool) t.join();
}

int main(int argc, char** argv) {
    if (argc < 4) return 2;
    // "check x z,x z,x z stage stage": several places share the slow start
    std::vector<dvec2> places;
    std::vector<float> list;
    {
        std::string all;
        for (int i = 2; i < argc; ++i) all += std::string(argv[i]) + " ";
        const size_t last = all.rfind(',');
        std::string head = last == std::string::npos ? "" : all.substr(0, last), tail = last == std::string::npos ? all : all.substr(last + 1);
        std::replace(head.begin(), head.end(), ',', ' ');
        std::istringstream a(head), b(tail);
        double px, pz;
        while (a >> px >> pz) places.push_back({px * 10, pz * 10});
        if (b >> px >> pz) places.push_back({px * 10, pz * 10});
        for (float v; b >> v;) list.push_back(v);
    }
    std::string mode = argv[1];
    const bool sea = mode.rfind("sea", 0) == 0;
    if (sea) mode = mode.substr(3);
    const auto state = [&](float v) { return sea ? WaterState{0.0f, 0.0f, v, 0.0f} : WaterState{v, 0.0f, 0.0f, 0.0f}; };
    const double x = places.back().x, z = places.back().y;
    auto load = [](const char* n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); };
    MaterialRegistry mats;
    mats.loadFromJson(load("materials.json"));
    StructureLibrary structures;
    structures.load(load("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(load("worldgen.json"), load("biomes.json"), load("caves.json"), load("underwater.json"), mats, structures, 0.1f, 6);
    if (mode == "find") {
        const double r = (list.empty() ? 1000.0 : list[0]) * 10, step = 160;
        const int n = static_cast<int>(2 * r / step);
        std::vector<int> wet(static_cast<size_t>(n) * n);
        std::vector<vec4> info(wet.size());
        parallel(wet.size(), [&](size_t k) {
            const double px = x - r + (k % n) * step, pz = z - r + (k / n) * step;
            const auto c = gen.climateAt(px, pz);
            const WaterStage s = gen.waterStageAt(px, pz);
            const float up = s.surface(c.water, c.height, state(1.5f), gen.seaLevelVoxels(), 0.1f);
            wet[k] = c.water <= c.height && up > c.height;
            info[k] = vec4(c.height * 0.1f, c.water * 0.1f, s.gain, c.waterKind);
        });
        std::vector<std::pair<int, size_t>> best;
        for (int j = 5; j < n - 5; ++j)
            for (int i = 5; i < n - 5; ++i) {
                int sum = 0;
                bool river = false;
                for (int b = -4; b <= 4; ++b)
                    for (int a = -4; a <= 4; ++a) sum += wet[i + a + (j + b) * n], river |= info[i + a + (j + b) * n].w == 1.0f;
                if ((river || sea) && sum > 6) best.push_back({sum, i + static_cast<size_t>(j) * n});
            }
        std::sort(best.rbegin(), best.rend());
        std::vector<dvec2> shown;
        for (const auto& [sum, k] : best) {
            const dvec2 p((x - r + (k % n) * step) * 0.1, (z - r + (k / n) * step) * 0.1);
            if (std::any_of(shown.begin(), shown.end(), [&](dvec2 q) { return glm::length(q - p) < 150.0; })) continue;
            shown.push_back(p);
            printf("FOUND %.0f %.1f %.0f : %d of 81 cells flood, gain %.2f\n", p.x, info[k].x, p.y, sum, info[k].z);
            if (shown.size() >= 12) break;
        }
        int all = 0;
        for (int w : wet) all += w;
        printf("FOUND flooded at +1.5 m: %.2f %% of the ground\n", 100.0 * all / wet.size());
        return 0;
    }
    if (mode == "check") {
        int wrong = 0;
        for (const dvec2 place : places) {
        const i64vec3 mid(static_cast<i64>(std::floor(place.x / 32)), static_cast<i64>(std::floor((sea ? gen.seaLevelVoxels() + 20.0f : gen.climateAt(place.x, place.y).height) / 32)), static_cast<i64>(std::floor(place.y / 32)));
        printf("PLACE %.0f %.0f\n", place.x * 0.1, place.y * 0.1);
        constexpr int R = 9, H = 3;
        const int side = 2 * R + 1, high = 2 * H + 1;
        std::vector<float> stages{0.0f};
        stages.insert(stages.end(), list.begin(), list.end());
        size_t normal = 0, normalWater = 0;
        for (float stage : stages) {
            sea ? gen.setSeaRise(stage) : gen.setWaterStage(stage);
            std::vector<WorldGenerator::Result> r(static_cast<size_t>(side) * side * high);
            const auto t0 = std::chrono::steady_clock::now();
            parallel(r.size(), [&](size_t k) { r[k] = gen.generate(0, mid + i64vec3(static_cast<int>(k % side) - R, static_cast<int>(k / side / side) - H, static_cast<int>(k / side % side) - R)); });
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            const auto at = [&](int vx, int vy, int vz) {
                const auto& c = r[static_cast<size_t>(vx >> 5) + static_cast<size_t>(vz >> 5) * side + static_cast<size_t>(vy >> 5) * side * side];
                return c.chunk ? c.chunk->get(vx & 31, vy & 31, vz & 31) : c.uniform;
            };
            size_t water = 0, open = 0;
            std::map<int, int> steps;
            std::vector<ivec3> shown;
            for (int vz = 1; vz < side * 32 - 1; ++vz)
                for (int vx = 1; vx < side * 32 - 1; ++vx)
                    for (int vy = 1; vy < high * 32 - 1; ++vy) {
                        if (!mats.isWater(at(vx, vy, vz))) continue;
                        ++water;
                        const bool below = at(vx, vy - 1, vz) == AIR;
                        int side_ = 0;
                        for (const ivec2 d : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)}) side_ += at(vx + d.x, vy, vz + d.y) == AIR;
                        // Next door the surface may lie a little lower, as in rapids: a wall has two voxels of water above it.
                        if (below || (side_ && vy < high * 32 - 3 && mats.isWater(at(vx, vy + 1, vz)) && mats.isWater(at(vx, vy + 2, vz)))) {
                            ++open;
                            if (shown.size() < 4 && stage != 0.0f) shown.push_back({vx, vy, vz});
                        }
                    }
            size_t moves = 0;
            for (const auto& c : r) moves += c.waterMoves || c.seaMoves;
            if (stage == 0.0f) normal = open, normalWater = water;
            const bool bad = open > normal + 60; // where two waters of different height meet in a flood a few steps are left
            wrong += bad;
            printf("CHECK stage %+.1f m: water %.0f m3 (%+.0f), walls of water %zu%s, chunks %zu, %zu with water that moves, %.1f ms each\n", stage, water * 0.001, (static_cast<double>(water) - static_cast<double>(normalWater)) * 0.001, open,
                   bad ? "  WRONG" : "", r.size(), moves, ms * std::thread::hardware_concurrency() / static_cast<double>(r.size()));
            if (bad)
                for (ivec3 v : shown) {
                    const i64vec3 p = (mid - i64vec3(R, H, R)) * i64(32) + i64vec3(v);
                    const WaterStage s = gen.waterStageAt(static_cast<double>(p.x), static_cast<double>(p.z));
                    printf("   at %.1f %.1f %.1f: level %.1f gain %.2f dip %.2f %s, sea from %.2f m, less %.2f m\n", p.x * 0.1, p.y * 0.1, p.z * 0.1, s.base * 0.1f, s.gain, s.dip, s.own ? "bed" : "land", s.seaSill, s.seaLoss);
                }
        }
        }
        return wrong ? 1 : 0;
    }
    // follow
    const float ground = gen.climateAt(x, z).height;
    WorldGenerator other(load("worldgen.json"), load("biomes.json"), load("caves.json"), load("underwater.json"), mats, structures, 0.1f, 6);
    JobSystem jobs(0);
    Sink sink;
    WorldSettings ws;
    ws.levels = 2, ws.grid = ivec3(16, 8, 16);
    World world(ws, gen, mats, jobs, sink);
    const dvec3 cam(x, ground + 16, z);
    size_t wrong = 0;
    world.update(cam);
    // Work of the player on ground that a flood reaches: a pit and a block of stone.
    dvec3 pit(0.0);
    for (double r = 0; r < 200 && pit.y == 0.0; r += 5)
        for (double a = 0; a < 6.28 && pit.y == 0.0; a += 0.4) {
            const double px = x + std::cos(a) * r, pz = z + std::sin(a) * r;
            const auto c = gen.climateAt(px, pz);
            if (c.water > c.height || gen.climateAt(px + 25, pz).water > c.height + 25) continue;
            if (const float up = gen.waterStageAt(px, pz).surface(c.water, c.height, state(1.2f), gen.seaLevelVoxels(), 0.1f); up > c.height + 4) pit = {px, c.height, pz};
        }
    std::vector<i64vec3> touched;
    size_t pitVoxels = 0, blockVoxels = 0;
    const auto work = [&](size_t& air, size_t& wet, size_t& block) {
        air = wet = block = 0;
        for (int dz = -5; dz <= 5; ++dz)
            for (int dy = -5; dy <= 5; ++dy)
                for (int dx = -5; dx <= 5; ++dx) {
                    if (dx * dx + dy * dy + dz * dz > 20) continue;
                    const MaterialId a = world.voxel(i64vec3(glm::floor(pit)) + i64vec3(dx, dy - 5, dz)), b = world.voxel(i64vec3(glm::floor(pit)) + i64vec3(dx + 25, dy + 12, dz));
                    air += a == AIR, wet += mats.isWater(a), block += b == mats.id("stone");
                }
    };
    for (float stage : {0.0f, 0.4f, 1.2f, 1.3f, sea ? 3.0f : -0.6f, sea ? -1.5f : -0.3f, 0.0f}) {
        for (WorldGenerator* g : {&gen, &other}) sea ? g->setSeaRise(stage) : g->setWaterStage(stage);
        const auto t0 = std::chrono::steady_clock::now();
        const u64 before = world.stats().chunksGenerated;
        world.waterMoved();
        do {
            world.update(cam);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        } while (world.stats().pendingJobs || world.stats().chunkJobs || world.stats().staleChunks);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (touched.empty() && pit.y > 0.0) { // once all is loaded
            world.editSphere(pit - dvec3(0, 5, 0), 6.0f, AIR), world.editSphere(pit + dvec3(25, 12, 0), 6.0f, mats.id("stone"));
            for (const auto& [key, m] : world.modifiedChunks()) touched.push_back(key);
            size_t wet;
            work(pitVoxels, wet, blockVoxels);
            printf("FOLLOW pit at %.1f %.1f %.1f: %zu voxels of air, %zu of stone, %zu chunks\n", pit.x * 0.1, pit.y * 0.1, pit.z * 0.1, pitVoxels, blockVoxels, touched.size());
        }
        size_t air, wet, block;
        work(air, wet, block);
        if (pit.y > 0.0) {
            const bool lost = air + wet != pitVoxels || block != blockVoxels || (stage > 1.1f && wet == 0);
            wrong += lost;
            printf("FOLLOW   the pit holds %zu air, %zu water, the block %zu stone%s\n", air, wet, block, lost ? "  WRONG" : "");
        }
        std::vector<i64vec3> keys;
        for (i64 k = 0; k < ws.grid.z; ++k)
            for (i64 j = 0; j < ws.grid.y; ++j)
                for (i64 i = 0; i < ws.grid.x; ++i) keys.push_back(world.levelView(0).gridMin + i64vec3(i, j, k));
        std::atomic<size_t> differ{0};
        parallel(keys.size(), [&](size_t n) {
            if (std::find(touched.begin(), touched.end(), keys[n]) != touched.end()) return;
            const auto r = other.generate(0, keys[n]);
            MaterialId u;
            bool loaded;
            const Chunk* c = world.chunk0(keys[n], u, loaded);
            bool bad = !loaded;
            for (int q = 0; q < CHUNK_VOLUME && !bad; ++q)
                bad = (c ? c->get(q % 32, q / 32 % 32, q / 1024) : u) != (r.chunk ? r.chunk->get(q % 32, q / 32 % 32, q / 1024) : r.uniform);
            differ += bad;
        });
        wrong += differ;
        printf("FOLLOW stage %+.1f m: %.2f s, %zu chunks made again, %zu of %zu differ%s\n", stage, s, static_cast<size_t>(world.stats().chunksGenerated - before), differ.load(), keys.size(), differ ? "  WRONG" : "");
    }
    return wrong ? 1 : 0;
}
