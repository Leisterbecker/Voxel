// Mirror lakes (D-H19): lists them around a place and checks some in real chunks: is the basin tight, does a walker get from
// the tree over the stepping stones to the shore and out of both passages with dry feet.
// Usage: lakewonder x z radius_m [how many to walk = 2] [shots.json]   -> scene with camera spots for cavepreview / --scene
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <deque>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static u64 key(i64vec3 c) { return hash3(c.x, c.y, c.z, 77); }
int main(int argc, char** argv) {
    if (argc < 4) return 1;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double X = atof(argv[1]) * 10, Z = atof(argv[2]) * 10, R = atof(argv[3]) * 10;
    const size_t walk = argc > 4 ? atoi(argv[4]) : 2;
    double t0 = now();
    std::vector<WonderInfo> all;
    gen.wondersNear(dvec3(X, 0, Z), R, all);
    const size_t cells = all.size();
    std::erase_if(all, [](const WonderInfo& w) { return w.wonder->kind != Wonder::Kind::MirrorLake; });
    std::sort(all.begin(), all.end(), [&](auto& a, auto& b) { return glm::length(dvec2(a.position.x - X, a.position.z - Z)) < glm::length(dvec2(b.position.x - X, b.position.z - Z)); });
    printf("%zu mirror lakes among %zu wonders in %.0f km2, found in %.1f s\n", all.size(), cells, 4 * R * R * 1e-8, now() - t0);
    nlohmann::json shots = nlohmann::json::array();
    for (size_t i = 0; i < all.size(); ++i) {
        const Wonder& w = *all[i].wonder;
        const CaveForm& f = *w.form;
        printf("%2zu  %-26s at %.0f,%.1f,%.0f  along %.0f,%.0f  hall %.0f m across, %.0f m high, style %d, %zu limbs, %zu clusters, %s, biome %d\n", i, w.label.c_str(), w.origin.x * 0.1, w.origin.y * 0.1, w.origin.z * 0.1, w.along.x, w.along.y, f.a * 0.2, f.h * 0.1, w.style, w.roots.size(), w.leaves.size(), f.sky->label.c_str(), gen.undergroundBiomeAt(w.origin));
        if (i >= walk) continue;
        auto world = [&](vec3 q) { return w.origin + dvec3(q.x * w.along.x - q.z * w.along.y, q.y, q.x * w.along.y + q.z * w.along.x); };
        const dvec3 a = world({-f.a - 180, -70, -1.08f * f.a}), b = world({f.a + 180, 200, 1.08f * f.a});
        const i64vec3 lo = floorDiv(i64vec3(glm::floor(glm::min(a, b))), i64(32)), hi = floorDiv(i64vec3(glm::floor(glm::max(a, b))), i64(32));
        std::vector<i64vec3> list;
        for (i64 z = lo.z; z <= hi.z; ++z) for (i64 y = lo.y; y <= hi.y; ++y) for (i64 x = lo.x; x <= hi.x; ++x) list.push_back({x, y, z});
        std::unordered_map<u64, WorldGenerator::Result> chunks;
        std::mutex mu; std::atomic<size_t> next{0};
        t0 = now();
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < list.size();) { auto r = gen.generate(0, list[k]); std::lock_guard l(mu); chunks.emplace(key(list[k]), std::move(r)); } });
        for (auto& t : pool) t.join();
        const double made = now() - t0;
        auto at = [&](i64 x, i64 y, i64 z) -> MaterialId {
            const i64vec3 c(x >> 5, y >> 5, z >> 5);
            auto it = chunks.find(key(c));
            if (it == chunks.end()) it = chunks.emplace(key(c), gen.generate(0, c)).first;
            return it->second.chunk ? it->second.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : it->second.uniform;
        };
        auto solid = [&](i64 x, i64 y, i64 z) { const MaterialId v = at(x, y, z); return v != AIR && !mats.isPlant(v) && !mats.isLiquid(v); };
        // Body 6 x 18 x 6 on a raster of 2, steps up 6, down 10.
        auto stand = [&](i64 x, i64 z, i64 y, int tall = 18) -> i64 {
            i64 g = -1000000;
            for (i64 h = y + 6; h >= y - 10 && g == -1000000; --h)
                for (int u = -3; u < 3 && g == -1000000; ++u) for (int v = -3; v < 3; ++v) if (solid(x + u, h - 1, z + v)) { g = h; break; }
            if (g == -1000000) return g;
            for (i64 h = g; h < std::max(g, y) + tall; ++h) for (int u = -3; u < 3; ++u) for (int v = -3; v < 3; ++v) if (solid(x + u, h, z + v)) return -1000000;
            return g;
        };
        // Tight basin: no water beside or above air. And from the island over the stones to the shore and out of both passages.
        size_t leaks = 0, water = 0, sunk = 0;
        dvec3 leak(0.0), above(0.0);
        for (const i64vec3& c : list) for (int z = 0; z < 32; ++z) for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
            const i64vec3 p = c * i64(32) + i64vec3(x, y, z);
            if (!mats.isWater(at(p.x, p.y, p.z))) continue;
            if (const vec3 q = w.local(dvec3(p)); std::hypot(q.x, q.z) > f.a || q.y > f.h) continue; // caves with water of their own
            if (p.y >= i64(w.origin.y + MirrorPlan::LEVEL)) { ++sunk, above = dvec3(p); continue; } // small pools of the cave
            ++water;
            if (at(p.x + 1, p.y, p.z) == AIR || at(p.x - 1, p.y, p.z) == AIR || at(p.x, p.y, p.z + 1) == AIR || at(p.x, p.y, p.z - 1) == AIR || at(p.x, p.y - 1, p.z) == AIR) ++leaks, leak = dvec3(p);
        }
        printf("    %zu water voxels, %zu leaks, %zu above the level", water, leaks, sunk);
        if (leaks) { const vec3 q = w.local(leak); printf(" (last leak %.0f,%.0f,%.0f)", q.x, q.y, q.z); }
        if (sunk) { const vec3 q = w.local(above); printf(" (above: %.0f,%.0f,%.0f)", q.x, q.y, q.z); }
        printf("\n");
        std::deque<i64vec3> open;
        std::unordered_set<u64> seen;
        const dvec3 s = mirrorLakeSpot(w, 1.0f) + dvec3(0, 12, 0);
        for (int k = 0; k < 60 && open.empty(); ++k) {
            const i64 x = i64(s.x + 0.5 * k * std::cos(k * 2.4)), z = i64(s.z + 0.5 * k * std::sin(k * 2.4)), y = stand(x, z, i64(s.y));
            if (y != -1000000) open.push_back({x, y, z}), seen.insert(key({x, y / 6, z}));
        }
        const bool started = !open.empty();
        float low = 1e6f, east = 0, west = 0; size_t n = 0;
        while (!open.empty() && n < 900000 && (east < f.a + 130 || -west < f.a + 130)) {
            const i64vec3 p = open.front(); open.pop_front(); ++n;
            const vec3 q = w.local(dvec3(p));
            low = std::min(low, q.y), east = std::max(east, q.x), west = std::min(west, q.x);
            if (std::abs(q.x) > f.a + 170 || std::abs(q.z) > f.a + 40) continue;
            for (const ivec2 d : {ivec2(2, 0), ivec2(-2, 0), ivec2(0, 2), ivec2(0, -2)}) {
                const i64 y = stand(p.x + d.x, p.z + d.y, p.y);
                if (y == -1000000 || y < i64(w.origin.y) - 4) continue; // dry feet
                if (seen.insert(key({p.x + d.x, y / 6, p.z + d.y})).second) open.push_back({p.x + d.x, y, p.z + d.y});
            }
        }
        printf("    %zu chunks in %.1f s (4 threads); from the island, dry: %s, lowest %.0f, passages %.0f and %.0f of %.0f, %zu cells\n", list.size(), made, !started ? "NO START" : east >= f.a + 130 && -west >= f.a + 130 ? "ok" : "BLOCKED", low, east, -west, f.a + 130, n);
        auto away = [&](const dvec3& from, float limit) {
            std::deque<i64vec3> q; std::unordered_set<u64> been; double far = 0; size_t m = 0;
            for (int k = 0; k < 60 && q.empty(); ++k) {
                const i64 x = i64(from.x + 0.5 * k * std::cos(k * 2.4)), z = i64(from.z + 0.5 * k * std::sin(k * 2.4)), y = stand(x, z, i64(from.y), 13); // crouched
                if (y != -1000000) q.push_back({x, y, z});
            }
            if (q.empty()) return -1.0;
            const i64vec3 first = q.front();
            while (!q.empty() && m < 60000 && far < 700) {
                const i64vec3 p = q.back(); q.pop_back(); ++m;
                const vec3 l = w.local(dvec3(p));
                if (std::abs(l.z) < 45.0f && (limit > 0 ? l.x < limit : l.x > limit)) continue; // not back through the hall
                far = std::max(far, glm::length(dvec3(p) - from));
                for (const ivec2 d : {ivec2(2, 0), ivec2(-2, 0), ivec2(0, 2), ivec2(0, -2)}) {
                    const i64 h = stand(p.x + d.x, p.z + d.y, p.y, 13);
                    if (h != -1000000 && been.insert(key({p.x + d.x, h / 6, p.z + d.y})).second) q.push_back({p.x + d.x, h, p.z + d.y});
                }
            }
            printf("    end: start %.0f m from the port, %zu cells\n", glm::length(dvec3(first) - from) * 0.1, m);
            return far * 0.1;
        };
        printf("    leads on for %.0f m and %.0f m (70 = far enough)\n", away(f.port, f.a + 110), away(f.to, -f.a - 110));
        auto shot = [&](const char* name, dvec3 e, dvec3 target) {
            const dvec3 d = target - e;
            const double yaw = std::atan2(d.x, -d.z) * 57.29578, pitch = std::atan2(d.y, std::hypot(d.x, d.z)) * 57.29578;
            shots.push_back({{"name", std::to_string(i) + "_" + name}, {"pos", {e.x * 0.1, e.y * 0.1 - 1.65, e.z * 0.1}}, {"look", {yaw, pitch}}, {"fly", true}, {"hour", 12}});
        };
        const dvec3 up(0, 17, 0);
        auto edge = [&](float angle, float past) { // eye just above the shoreline
            float d = f.w, in = 0.0f;
            for (int k = 0; k < 20; ++k) mirrorLakeFloor(f, {d * std::cos(angle), 0, d * std::sin(angle)}, in), d += in - past;
            return vec3(d * std::cos(angle), 0, d * std::sin(angle));
        };
        shot("eingang", world(edge(3.1416f, -35) + vec3(0, 17, 0)), world({0, 60, 0}));
        shot("ufer", world(edge(2.2f, -3) + vec3(0, 14, 0)), world({0, 45, 0}));
        shot("steine", mirrorLakeSpot(w, 0.12f) + up, world({0, 60, 0}));
        shot("insel", world({-105, 14, 50}), world({0, 75, 0}));
        shot("unter_dem_baum", world({40, 29, 26}), world({-60, 90, -60}));
        shot("spiegel", world(edge(-0.7f, 4) + vec3(0, 3, 0)), world({0, 20, 0}));
        shot("oben", world({-0.6f * f.a, 170, -0.45f * f.a}), world({0, 20, 0}));
    }
    if (argc > 5) std::ofstream(argv[5]) << nlohmann::json{{"shots", shots}}.dump(1) << "\n";
}
