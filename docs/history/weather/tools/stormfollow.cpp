// A loaded world follows the storms (D-W58): none, a storm, its stages of regrowth, a second one, cleared away. Its chunks against freshly made
// ones, and what the player built or cut (before the storm and after it, on a fallen tree) must outlast it all. Exit code 1 if not.
// Build with docs/history/worldgen/tools/build.sh.   stormfollow <x> <z> [force] [windDir]
#include "core/JobSystem.hpp"
#include "core/Paths.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <thread>

using namespace vox;

struct Sink : ChunkGpuSink {
    u32 next = 0;
    u32 uploadChunk(const Chunk&) override { return next++; }
    void freeChunk(u32) override {}
    void uploadGrid(int, const std::vector<u32>&, i64vec3) override {}
};

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const double x = std::atof(argv[1]) * 10, z = std::atof(argv[2]) * 10;
    const float force = argc > 3 ? std::atof(argv[3]) : 0.6f, dir = glm::radians(argc > 4 ? static_cast<float>(std::atof(argv[4])) : 90.0f);
    auto load = [](const char* n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); };
    MaterialRegistry mats;
    mats.loadFromJson(load("materials.json"));
    StructureLibrary structures;
    structures.load(load("structures.json"), mats, 6, 0.1f);
    const auto make = [&] { return std::make_unique<WorldGenerator>(load("worldgen.json"), load("biomes.json"), load("caves.json"), load("underwater.json"), mats, structures, 0.1f, 6); };
    const auto gen = make(), other = make();
    JobSystem jobs(0);
    Sink sink;
    WorldSettings ws;
    ws.levels = 2, ws.grid = ivec3(18, 8, 18);
    World world(ws, *gen, mats, jobs, sink);
    const dvec3 cam(x, gen->surfaceAt(x, z).height + 16, z);
    const MaterialId stone = mats.id("stone");
    size_t wrong = 0;
    const auto settle = [&] {
        do {
            world.update(cam);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        } while (world.stats().pendingJobs || world.stats().chunkJobs || world.stats().staleChunks);
    };
    settle();
    struct Work { const char* name; dvec3 at; MaterialId is; std::vector<char> own{}; }; // own: voxels that took its material when it was made
    const auto ball = [](int k) { return ivec3(k % 7 - 3, k / 7 % 7 - 3, k / 49 - 3); };
    std::vector<Work> works;
    const auto put = [&](const char* name, dvec3 at, MaterialId m) {
        world.editSphere(at, 5.0f, m); // stone fills only what is free
        if (world.voxel(i64vec3(glm::floor(at))) != m) return;
        works.push_back({name, at, m});
        for (int k = 0; k < 343; ++k) works.back().own.push_back(world.voxel(i64vec3(glm::floor(at)) + i64vec3(ball(k))) == m);
    };
    const auto step = [&](const char* name, std::vector<StormBlow> blows) {
        auto to = std::make_shared<StormDamage>();
        static u32 version = 0;
        static const StormDamage NONE;
        to->version = ++version, to->blows = std::move(blows);
        const auto had = gen->storm();
        std::array<double, WorldGenerator::STORM_LEVELS> reach;
        for (int l = 0; l < WorldGenerator::STORM_LEVELS; ++l) reach[l] = 13.0 * (CHUNK_SIZE << l);
        const auto t0 = std::chrono::steady_clock::now();
        const auto lists = gen->stormChanges(had ? *had : NONE, *to, dvec2(x, z), reach);
        const double sought = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const u64 before = world.stats().chunksGenerated;
        gen->setStorm(to), other->setStorm(to);
        for (int l = 0; l < 2; ++l) world.remake(l, lists[l], to->version);
        settle();
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        size_t differ = 0, lost = 0, all = 0;
        for (int l = 0; l < 2; ++l) {
            std::vector<i64vec3> keys;
            for (i64 k = 0; k < ws.grid.z; ++k)
                for (i64 j = 0; j < ws.grid.y; ++j)
                    for (i64 i = 0; i < ws.grid.x; ++i) {
                        const i64vec3 key = world.levelView(l).gridMin + i64vec3(i, j, k);
                        const bool worked = std::any_of(works.begin(), works.end(), [&](const Work& w) { return glm::length((dvec3(key) + 0.5) * double(CHUNK_SIZE << l) - w.at) < 0.9 * (CHUNK_SIZE << l) + 6.0; });
                        if (l == 0 && !worked) keys.push_back(key); // level 1 is only visible through the sink
                    }
            std::atomic<size_t> bad{0}, next{0};
            std::vector<std::thread> pool;
            for (int t = 0; t < 4; ++t)
                pool.emplace_back([&] {
                    for (size_t n; (n = next++) < keys.size();) {
                        const auto r = other->generate(0, keys[n]);
                        MaterialId u;
                        bool loaded;
                        const Chunk* c = world.chunk0(keys[n], u, loaded);
                        bool no = !loaded;
                        for (int q = 0; q < CHUNK_VOLUME && !no; ++q)
                            no = (c ? c->get(q % 32, q / 32 % 32, q / 1024) : u) != (r.chunk ? r.chunk->get(q % 32, q / 32 % 32, q / 1024) : r.uniform);
                        bad += no;
                    }
                });
            for (auto& t : pool) t.join();
            differ += bad, all += keys.size();
        }
        for (const Work& w : works) {
            size_t gone = 0;
            for (int k = 0; k < 343; ++k) {
                const ivec3 d = ball(k);
                if (w.own[static_cast<size_t>(k)] && glm::dot(vec3(d), vec3(d)) < 12.0f) gone += world.voxel(i64vec3(glm::floor(w.at)) + i64vec3(d)) != w.is;
            }
            // Air that was no work, only empty, may fill again when a tree is put back.
            if (gone) std::printf("FOLLOW   %s at %.1f %.1f %.1f: %zu voxels changed, now %s\n", w.name, w.at.x * 0.1, w.at.y * 0.1, w.at.z * 0.1, gone, mats.get(world.voxel(i64vec3(glm::floor(w.at)))).name.c_str());
            if (w.is != AIR) lost += gone;
        }
        wrong += differ + lost;
        std::printf("FOLLOW %-12s %.2f s (list %.2f s), %zu chunks made again, %zu of %zu differ, %zu voxels of the player lost%s\n", name, s, sought,
                    static_cast<size_t>(world.stats().chunksGenerated - before), differ, all, lost, differ + lost ? "  WRONG" : "");
        std::fflush(stdout);
    };
    const auto blow = [&](u32 storm, float f, int age, bool guarded) {
        StormBlow b;
        b.storm = storm, b.center = dvec2(x, z), b.reach = 1e6f, b.force = f, b.angle = std::atan2(-std::cos(dir), std::sin(dir)), b.age = age;
        if (guarded) {
            auto g = std::make_shared<std::unordered_set<u64>>();
            for (const auto& [key, m] : world.modifiedChunks()) g->insert(StormBlow::guardKey(key.x, key.z));
            b.guards = g;
        }
        return b;
    };
    for (int k = 0; k < 12 && works.empty(); ++k) put("hut", cam + dvec3(40.0 * std::cos(k * 0.52), 6, 40.0 * std::sin(k * 0.52)), stone); // before any storm
    const StormBlow a = blow(1, force, 0, true);
    step("storm", {a});
    const auto lying = gen->stormWrecksNear(cam, 260.0);
    std::printf("FOLLOW   %zu wrecks near\n", lying.size());
    for (const auto& w : lying)
        for (const auto& [name, at, m, own] : {Work{"cut", glm::mix(w.at, w.top, 0.4) + dvec3(0, 3, 0), AIR}, Work{"wall", w.top + dvec3(0, 4, 0), stone}})
            if (std::none_of(works.begin(), works.end(), [&, at = at](const Work& o) { return glm::length(o.at - at) < 14.0; }) && glm::length(at - cam) < 230.0) put(name, at, m);
    std::printf("FOLLOW   %zu works of the player\n", works.size());
    StormBlow a1 = a, a2 = a;
    a1.age = 1, a2.age = 2;
    step("withered", {a1});
    const auto grownUp = [&](int age) { // the forest grows back around what was built (D-W62)
        StormBlow g = a;
        auto built = std::make_shared<std::unordered_set<u64>>();
        for (const auto& [key, m] : world.modifiedChunks()) built->insert(StormBlow::guardKey(key.x, key.z));
        g.age = age, g.built = built;
        return g;
    };
    step("seedlings", {grownUp(4)});
    step("young trees", {grownUp(7)});
    step("last stage", {grownUp(StormBlow::OLDEST)});
    const StormBlow b = blow(2, 0.9f, 0, true);
    step("second storm", {a2, b});
    step("cleared", {});
    return wrong ? 1 : 0;
}
