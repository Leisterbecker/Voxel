// Dwarven bridges (D-H17): lists the wonders around a place and checks some of them in real chunks: a walker crosses the
// bridge from the cave at one end to the cave at the other, chunk borders show no cuts, water does not stand beside air.
// Usage: wondercheck x z radius_m [how many to walk = 2] [shots.json]   -> scene with camera spots for cavepreview / --scene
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
    std::erase_if(all, [](const WonderInfo& w) { return w.wonder->kind != Wonder::Kind::Bridge; }); // the others: rootcheck.cpp
    std::sort(all.begin(), all.end(), [&](auto& a, auto& b) { return glm::length(dvec2(a.position.x - X, a.position.z - Z)) < glm::length(dvec2(b.position.x - X, b.position.z - Z)); });
    printf("%zu wonders in %.0f km2, found in %.1f s\n", all.size(), 4 * R * R * 1e-8, now() - t0);
    nlohmann::json shots = nlohmann::json::array();
    for (size_t i = 0; i < all.size(); ++i) {
        const Wonder& w = *all[i].wonder;
        printf("%2zu  %-30s at %.0f,%.1f,%.0f  along %.0f,%.0f  gorge %.0f m wide, %.0f m deep, %s, style %d, %s, biome %d\n", i, w.label.c_str(), w.origin.x * 0.1, w.origin.y * 0.1, w.origin.z * 0.1, w.along.x, w.along.y,
               w.gap * 0.2, w.form->deck * 0.1, w.form->stream ? "river" : "dry", w.style, w.bite > 0 ? "damaged" : "whole", gen.undergroundBiomeAt(w.origin));
        if (i >= walk) continue;
        auto world = [&](vec3 q) { return w.origin + dvec3(q.x * w.along.x - q.z * w.along.y, q.y, q.x * w.along.y + q.z * w.along.x); };
        const float end = w.gap + BridgePlan::COURT + BridgePlan::WALL;
        const float gateEnd = end + BridgePlan::HALL, roadEnd = end + BridgePlan::ROAD;
        const dvec3 a = world({-roadEnd - 50, -170, -90}), b = world({gateEnd + 50, 125, 90});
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
        // Changes air/rock at chunk borders against the middle of the chunks, within the building.
        size_t edge[3][2] = {};
        int leaks = 0;
        for (const i64vec3& c : list) {
            for (int axis = 0; axis < 3; ++axis) for (int side = 0; side < 2; ++side) for (int u = 0; u < 32; ++u) for (int v = 0; v < 32; ++v) {
                i64vec3 q;
                q[axis] = c[axis] * 32 + (side ? 15 : 31), q[(axis + 1) % 3] = c[(axis + 1) % 3] * 32 + u, q[(axis + 2) % 3] = c[(axis + 2) % 3] * 32 + v;
                i64vec3 r = q; r[axis] += 1;
                if (r[axis] > hi[axis] * 32 + 31) continue;
                edge[axis][side] += (at(q.x, q.y, q.z) == AIR) != (at(r.x, r.y, r.z) == AIR);
            }
            const auto& r = chunks.at(key(c));
            if (r.chunk && glm::all(glm::greaterThan(c, lo)) && glm::all(glm::lessThan(c, hi)))
                for (int z = 0; z < 32; ++z) for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
                    if (mats.get(r.chunk->get(x, y, z)).name.rfind("water_warm", 0) != 0) continue;
                    const i64 X0 = c.x * 32 + x, Y0 = c.y * 32 + y, Z0 = c.z * 32 + z;
                    const bool leak = at(X0 + 1, Y0, Z0) == AIR || at(X0 - 1, Y0, Z0) == AIR || at(X0, Y0, Z0 + 1) == AIR || at(X0, Y0, Z0 - 1) == AIR || at(X0, Y0 - 1, Z0) == AIR;
                    if (leak && ++leaks == 1) { const vec3 q = w.local(dvec3(X0, Y0, Z0)); printf("    first leak at %.0f %.0f %.0f in the bridge's frame\n", q.x, q.y, q.z); }
                }
        }
        // Body 6 x 18 x 6 on a raster of 2, steps up 6, down 10.
        auto stand = [&](i64 x, i64 z, i64 y, int tall = 18) -> i64 {
            i64 f = -1000000;
            for (i64 h = y + 6; h >= y - 10 && f == -1000000; --h)
                for (int u = -3; u < 3 && f == -1000000; ++u) for (int v = -3; v < 3; ++v) if (solid(x + u, h - 1, z + v)) { f = h; break; }
            if (f == -1000000) return f;
            for (i64 h = f; h < std::max(f, y) + tall; ++h) for (int u = -3; u < 3; ++u) for (int v = -3; v < 3; ++v) if (solid(x + u, h, z + v)) return -1000000;
            return f;
        };
        // From the middle of the bridge; how far does the walk get to both sides, and does it leave the building?
        const float side = w.bite > 0 ? -w.biteSide * 12.0f : 0.0f;
        const dvec3 s = world({0, 14, side});
        std::deque<i64vec3> open;
        std::unordered_set<u64> seen;
        const i64 y0 = stand(i64(s.x), i64(s.z), i64(s.y));
        float gate = 0, road = 0; size_t cells = 0;
        if (y0 != -1000000) open.push_back({i64(s.x), y0, i64(s.z)}), seen.insert(key({i64(s.x), y0 / 6, i64(s.z)}));
        while (!open.empty() && cells < 120000 && (gate < gateEnd + 60 || -road < roadEnd + 60)) {
            const i64vec3 p = open.front(); open.pop_front(); ++cells;
            const vec3 q = w.local(dvec3(p));
            gate = std::max(gate, q.x), road = std::min(road, q.x);
            if (q.x > gateEnd + 80 || q.x < -roadEnd - 80 || std::abs(q.z) > 160 || std::abs(q.y) > 60) continue;
            for (const ivec2 d : {ivec2(2, 0), ivec2(-2, 0), ivec2(0, 2), ivec2(0, -2)}) {
                const i64 y = stand(p.x + d.x, p.z + d.y, p.y);
                if (y != -1000000 && seen.insert(key({p.x + d.x, y / 6, p.z + d.y})).second) open.push_back({p.x + d.x, y, p.z + d.y});
            }
        }
        printf("    %zu chunks in %.1f s; walk: %s, gate side %.0f of %.0f, road side %.0f of %.0f, %zu cells; leaks %d; air/rock steps at borders vs. middle x %zu/%zu y %zu/%zu z %zu/%zu\n", list.size(), made,
               y0 == -1000000 ? "NO START" : gate > gateEnd && -road > roadEnd ? "ok" : "BLOCKED", gate, gateEnd, -road, roadEnd, cells, leaks, edge[0][0], edge[0][1], edge[1][0], edge[1][1], edge[2][0], edge[2][1]);
        // Does each end lead on? Walk from its cave away from the bridge.
        auto away = [&](const dvec3& from, float limit) {
            std::deque<i64vec3> q; std::unordered_set<u64> been; double far = 0; size_t n = 0;
            for (int k = 0; k < 60 && q.empty(); ++k) { // beside whatever grows there
                const i64 x = i64(from.x + 0.5 * k * std::cos(k * 2.4)), z = i64(from.z + 0.5 * k * std::sin(k * 2.4)), y = stand(x, z, i64(from.y), 13); // crouched
                if (y != -1000000) q.push_back({x, y, z});
            }
            if (q.empty()) return -1.0;
            while (!q.empty() && n < 60000 && far < 700) {
                const i64vec3 p = q.back(); q.pop_back(); ++n; // depth first: far, soon
                const vec3 l = w.local(dvec3(p));
                if (limit > 0 ? l.x < limit : l.x > limit) continue;
                far = std::max(far, glm::length(dvec3(p) - from));
                for (const ivec2 d : {ivec2(2, 0), ivec2(-2, 0), ivec2(0, 2), ivec2(0, -2)}) {
                    const i64 h = stand(p.x + d.x, p.z + d.y, p.y, 13);
                    if (h != -1000000 && been.insert(key({p.x + d.x, h / 6, p.z + d.y})).second) q.push_back({p.x + d.x, h, p.z + d.y});
                }
            }
            return far * 0.1;
        };
        printf("    leads on for %.0f m behind the gate, %.0f m behind the road (70 = far enough)\n", away(w.form->port, gateEnd - 20), away(w.form->to, -roadEnd + 20));
        auto shot = [&](const char* name, vec3 eye, vec3 target) {
            const dvec3 e = world(eye), d = world(target) - e;
            const double yaw = std::atan2(d.x, -d.z) * 57.29578, pitch = std::atan2(d.y, std::hypot(d.x, d.z)) * 57.29578;
            shots.push_back({{"name", std::to_string(i) + "_" + name}, {"pos", {e.x * 0.1, e.y * 0.1 - 1.65, e.z * 0.1}}, {"look", {yaw, pitch}}, {"fly", true}, {"hour", 12}});
        };
        const float g = w.gap;
        shot("seite", {-0.15f * g, -5, 1.75f * g + 90}, {0, -30, 0});
        shot("bruecke", {-g - 45, 17, 5}, {g, 30, 0});
        shot("tor", {g * 0.35f, 26, -7}, {g + 88, 40, 0});
        shot("waechter", {g + 20, 17, 4}, {g + 48, 40, 47});
        shot("halle", {g + 100, 17, -6}, {g + 280, 24, 0});
        shot("unten", {-0.2f * g, -w.form->deck + 40, 330}, {0, -40, 0});
        shot("strasse", {-end - 60, 17, 0}, {0, 20, 0});
    }
    if (argc > 5) std::ofstream(argv[5]) << nlohmann::json{{"shots", shots}}.dump(1) << "\n";
}
