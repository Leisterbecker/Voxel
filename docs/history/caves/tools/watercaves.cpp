// Water entrances (D-H3): lists them around (x, z) with their basins and checks that no water leaks. A leak is a water
// voxel of the entrance with air beside or below it (falling water and the outside stream do not count).
// Usage: watercaves [x z radius m = 0 0 1500] [max entrances to check = 24]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const double X = argc > 2 ? atof(argv[1]) : 0, Z = argc > 2 ? atof(argv[2]) : 0, Rm = argc > 3 ? atof(argv[3]) : 1500;
    const size_t maxCheck = argc > 4 ? atoi(argv[4]) : 24;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<const CaveEntrance*> es;
    gen.caveEntrancesNear(dvec3(X * 10, 0, Z * 10), Rm * 10, es);
    std::erase_if(es, [](const CaveEntrance* e) { return e->basins.empty(); });
    printf("search %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::map<std::string, int> kinds;
    for (auto* e : es) kinds[e->name]++;
    for (auto& [k, n] : kinds) printf("%-18s %d\n", k.c_str(), n);
    std::sort(es.begin(), es.end(), [&](auto* a, auto* b) { return glm::length(a->origin - dvec3(X * 10, a->origin.y, Z * 10)) < glm::length(b->origin - dvec3(X * 10, b->origin.y, Z * 10)); });
    if (argc > 5) { // camera spots for screenshots of kind argv[5]: outside, below the first fall, at the cave lake
        for (auto* e : es) {
            if (e->name != argv[5]) continue;
            auto spot = [&](const char* what, dvec3 p, vec2 d, double pitch) {
                printf("%-10s [%.2f, %.2f, %.2f] look [%.0f, %.0f]\n", what, p.x * .1, p.y * .1, p.z * .1, std::atan2(d.x, -d.y) * 57.2958, pitch);
            };
            const auto& c0 = e->basins[0].parts[0];
            const vec2 d = glm::normalize(vec2(c0.b.x - c0.a.x, c0.b.z - c0.a.z));
            printf("%s, %zu basins\n", e->name.c_str(), e->basins.size());
            spot("outside", e->origin + dvec3(-d.x * 90, 35, -d.y * 90), d, -12);
            for (size_t i = 1; i < e->basins.size(); ++i) {
                const auto& b = e->basins[i];
                if (b.level < -1e29f) continue;
                const vec3 q = b.parts.back().b;
                const vec2 back = e->basins[i - 1].lip ? e->basins[i - 1].lipPos - vec2(q.x, q.z) : -d;
                spot(b.lip ? "fall" : "lake", e->origin + dvec3(q.x, b.level + 2, q.z), glm::normalize(back), 8);
            }
            if (e->basins.size() < 3) {
                const vec3 c = e->basins[0].parts.back().b;
                spot("opening", e->origin + dvec3(c0.a.x - d.x * 50, c0.a.y + 8, c0.a.z - d.y * 50), d, -4);
                spot("chamber", e->origin + dvec3(c.x + d.x * 25, 8, c.z + d.y * 25), -d, -8);
            }
        }
        return 0;
    }
    if (es.size() > maxCheck) es.resize(maxCheck);
    std::vector<std::string> lines(es.size());
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        for (size_t i; (i = next++) < es.size();) {
            const CaveEntrance& e = *es[i];
            std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> cache;
            auto at = [&](i64 x, i64 y, i64 z) {
                const std::tuple k{x >> 5, y >> 5, z >> 5};
                auto it = cache.find(k);
                if (it == cache.end()) it = cache.emplace(k, gen.generate(0, {x >> 5, y >> 5, z >> 5})).first;
                return it->second.chunk ? it->second.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : it->second.uniform;
            };
            int water = 0, leaks = 0, top1 = 0; i64 lx = 0, ly = 0, lz = 0;
            const MaterialId W0 = mats.id("water"), W1 = mats.id("water_flow"), W2 = mats.id("water_warm"); // still, flowing, never freezing
            auto wet = [&](MaterialId m) { return m == W0 || m == W1 || m == W2; };
            for (i64 z = i64(e.lo.z); z <= i64(e.hi.z); ++z) for (i64 x = i64(e.lo.x); x <= i64(e.hi.x); ++x) {
                WorldGenerator::SurfaceInfo s; bool haveS = false;
                const i64 top = std::min(i64(e.hi.y), i64(e.origin.y) + 1);
                for (i64 y = i64(e.lo.y); y <= top; ++y) {
                    if (!wet(at(x, y, z))) continue;
                    if (y > e.origin.y - 40) { // the stream or lake outside
                        if (!haveS) s = gen.surfaceAt(x + 0.5, z + 0.5), haveS = true;
                        if (s.water > s.height && y + 1 > s.height) continue;
                    }
                    ++water;
                    if (at(x + 1, y, z) == AIR || at(x - 1, y, z) == AIR || at(x, y, z + 1) == AIR || at(x, y, z - 1) == AIR || at(x, y - 1, z) == AIR) {
                        if (y > e.origin.y - 10) { ++top1; continue; } // where it meets the stream (levels differ by a voxel)
                        if (!leaks) lx = x, ly = y, lz = z;
                        ++leaks;
                    }
                }
            }
            char buf[400]; int n = snprintf(buf, sizeof buf, "%-16s --pos %.1f,%.1f,%.1f water %d m3, leaks %d, at the mouth %d", e.name.c_str(), e.origin.x * .1, e.origin.y * .1, e.origin.z * .1, water / 1000, leaks, top1);
            if (leaks) n += snprintf(buf + n, sizeof buf - n, " (first %.1f,%.1f,%.1f)", lx * .1, ly * .1, lz * .1);
            n += snprintf(buf + n, sizeof buf - n, "  levels");
            for (auto& b : e.basins) if (n < 360) n += b.level > -1e29f ? snprintf(buf + n, sizeof buf - n, " %.1f", b.level * .1) : snprintf(buf + n, sizeof buf - n, " dry");
            lines[i] = buf;
        }
    });
    for (auto& t : pool) t.join();
    for (auto& l : lines) printf("%s\n", l.c_str());
}
