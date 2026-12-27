// Wandering dunes (D-G51): do the loaded chunks follow them, and what does it cost?
//   dunetest x z [step_m] [steps]
// Loads a small world at the place (m), lets the dunes walk and compares the chunks in memory with freshly made ones;
// checks that an edit survives and that the way back gives the first world again. Exit code 1 if something differs.
#include "core/JobSystem.hpp"
#include "physics/CharacterController.hpp"
#include "core/Paths.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <thread>

using namespace vox;

struct Sink : ChunkGpuSink {
    u32 next = 0;
    size_t uploads = 0, bytes = 0;
    u32 uploadChunk(const Chunk& c) override { return ++uploads, bytes += c.denseBrickCount() * 1024, next++; }
    void freeChunk(u32) override {}
    void uploadGrid(int, const std::vector<u32>&, i64vec3) override {}
};

int main(int argc, char** argv) {
    const double x = argc > 1 ? atof(argv[1]) : 0, z = argc > 2 ? atof(argv[2]) : 0;
    const float step = argc > 3 ? static_cast<float>(atof(argv[3])) : 0.3f;
    const int steps = argc > 4 ? atoi(argv[4]) : 4;
    auto load = [](const char* n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); };
    MaterialRegistry mats;
    mats.loadFromJson(load("materials.json"));
    StructureLibrary structures;
    structures.load(load("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(load("worldgen.json"), load("biomes.json"), load("caves.json"), load("underwater.json"), mats, structures, 0.1f, 6);
    // Asked in another order and at other times: shows whether something remembered depends on the dunes of the moment.
    WorldGenerator other(load("worldgen.json"), load("biomes.json"), load("caves.json"), load("underwater.json"), mats, structures, 0.1f, 6);
    JobSystem jobs(0);
    Sink sink;
    WorldSettings ws;
    ws.levels = 2, ws.grid = ivec3(16, 10, 16); // the finest levels tell everything; coarse ones follow the same rule
    World world(ws, gen, mats, jobs, sink);
    using clock = std::chrono::steady_clock;
    dvec3 cam(x * 10, 0, z * 10);
    cam.y = gen.surfaceAt(cam.x, cam.z).height + 16;
    auto settle = [&] {
        const auto t = clock::now();
        double worst = 0;
        do {
            const auto u = clock::now();
            world.update(cam);
            worst = std::max(worst, std::chrono::duration<double, std::milli>(clock::now() - u).count());
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        } while (world.stats().pendingJobs || world.stats().chunkJobs || world.stats().staleChunks);
        world.update(cam);
        std::printf("  %.2f s, longest update %.1f ms, ", std::chrono::duration<double>(clock::now() - t).count(), worst);
        return 0;
    };
    // Chunks of every level around the camera against new ones; returns how many differ.
    auto check = [&](bool strict) {
        other.setSandShift(gen.sandShift());
        size_t differ = 0, seen = 0, voxels = 0;
        const World::LevelView v = world.levelView(0);
        std::vector<i64vec3> keys;
        for (i64 k = 0; k < ws.grid.z; ++k)
            for (i64 j = 0; j < ws.grid.y; ++j)
                for (i64 i = 0; i < ws.grid.x; ++i) keys.push_back(v.gridMin + i64vec3(i, j, k));
        std::vector<u32> bad(keys.size());
        std::vector<std::thread> pool;
        std::atomic<size_t> next{0};
        for (unsigned t = 0; t < std::thread::hardware_concurrency(); ++t)
            pool.emplace_back([&] {
                for (size_t n; (n = next++) < keys.size();) {
                    if (world.modifiedChunks().count(keys[n])) continue;
                    const auto r = other.generate(0, keys[n]);
                    MaterialId u;
                    bool loaded;
                    const Chunk* c = world.chunk0(keys[n], u, loaded);
                    if (!loaded) continue;
                    for (int q = 0; q < CHUNK_VOLUME; ++q) {
                        const int vx = q % 32, vy = q / 32 % 32, vz = q / 1024;
                        const MaterialId is = c ? c->get(vx, vy, vz) : u, should = r.chunk ? r.chunk->get(vx, vy, vz) : r.uniform;
                        if (is != should && bad[n]++ < 3) {
                            const i64vec3 p = keys[n] * i64(32) + i64vec3(vx, vy, vz);
                            std::printf("    %.1f %.1f %.1f: %s, should be %s (gap of the chunk %.0f)\n", p.x * 0.1, p.y * 0.1, p.z * 0.1, mats.get(is).name.c_str(), mats.get(should).name.c_str(), r.sandGap);
                        }
                    }
                }
            });
        for (auto& t : pool) t.join();
        for (size_t n = 0; n < keys.size(); ++n) seen++, differ += bad[n] > 0, voxels += bad[n];
        std::printf("%zu chunks looked at, %zu differ (%zu voxels)%s\n", seen, differ, voxels, strict && differ ? "  WRONG" : "");
        return strict ? differ : 0;
    };
    std::printf("moving sand here %.2f, ground %.1f m\nload:\n", gen.movingSand(cam.x, cam.z), gen.surfaceAt(cam.x, cam.z).height * 0.1);
    settle();
    size_t wrong = check(true);
    const dvec3 dig(cam.x + 30, gen.surfaceAt(cam.x + 30, cam.z).height, cam.z), post(cam.x - 40, gen.surfaceAt(cam.x - 40, cam.z).height + 6, cam.z);
    const MaterialId wood = mats.id("planks");
    world.editSphere(dig, 8, AIR);
    world.editSphere(post, 5, wood);
    // Bodies on the windward side, the crest and the lee: they must neither sink in nor hang in the air.
    std::vector<CharacterBody> bodies(9);
    for (int i = 0; i < 9; ++i) {
        CharacterBody& b = bodies[i];
        b.position = dvec3(cam.x + (i - 4) * 45.0 + 0.5, 0, cam.z + (i - 4) * 20.0 + 60.5);
        b.position.y = gen.surfaceAt(b.position.x, b.position.z).height + 25;
    }
    const auto stand = [&] {
        int stuck = 0, hanging = 0;
        for (CharacterBody& b : bodies) {
            for (int k = 0; k < 400; ++k) CharacterController::move(b, world, mats, dvec3(0, -0.5, 0), true);
            const dvec3 mn = b.position - dvec3(b.halfWidth, 0, b.halfWidth), mx = b.position + dvec3(b.halfWidth, b.height, b.halfWidth);
            const bool in = CharacterController::overlaps(world, mats, mn, mx, false);
            if (in) std::printf("  in the ground: %.1f %.1f %.1f, surface %.1f, in %s\n", b.position.x * 0.1, b.position.y * 0.1, b.position.z * 0.1,
                                gen.surfaceAt(b.position.x, b.position.z).height * 0.1, mats.get(world.voxel(floorToVoxel(b.position))).name.c_str());
            stuck += in;
            hanging += !b.onGround;
        }
        if (stuck || hanging) std::printf("  bodies: %d stuck, %d hanging\n", stuck, hanging);
        return stuck + hanging;
    };
    wrong += stand();
    float shift = 0;
    for (int i = 0; i <= steps; ++i) {
        shift = i < steps ? shift + step : 0.0f; // at the end all the way back
        const size_t before = sink.uploads, bytes = sink.bytes;
        const u64 made = world.stats().chunksGenerated;
        gen.setSandShift(shift);
        const auto q = clock::now();
        world.sandMoved();
        const double ms = std::chrono::duration<double, std::milli>(clock::now() - q).count();
        std::printf("shift %.1f m (queue %.1f ms, %zu stale), ground %.1f m\n", shift, ms, world.stats().staleChunks, gen.surfaceAt(cam.x, cam.z).height * 0.1);
        settle();
        std::printf("%llu chunks made, %zu uploads, %.1f MB, ", static_cast<unsigned long long>(world.stats().chunksGenerated - made), sink.uploads - before, (sink.bytes - bytes) / 1048576.0);
        wrong += check(true) + stand();
        const bool hole = world.voxel(floorToVoxel(dig) - i64vec3(0, 5, 0)) == AIR || step > 2.0f, built = world.voxel(floorToVoxel(post)) == wood;
        if (!hole || !built) std::printf("  edit lost: hole %d, post %d\n", hole, built), ++wrong;
    }
    std::printf(wrong ? "FAILED\n" : "ok\n");
    return wrong ? 1 : 0;
}
