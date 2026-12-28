// Portal shrines in the caves (D-H32). `shrinecheck [n = 16]`: how many cells of the planet have one; for n of them: is there
// really a place for it, do name and partner fit. `shrinecheck near x z [shots.json]`: the nearest one in real chunks: is the way out of the
// gate free, do walkers reach both passages from it, do the stones here lie on something, camera spots.
// `shrinecheck stones x z radius_m depth_m|=height_m [x z …]`: loose stones around a place (makes the chunks of a box there first).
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
#include <cstring>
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
    setvbuf(stdout, nullptr, _IOLBF, 0);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    std::unordered_map<u64, WorldGenerator::Result> chunks;
    std::mutex mu;
    auto make = [&](dvec3 a, dvec3 b) {
        const i64vec3 lo = floorDiv(i64vec3(glm::floor(a)), i64(32)), hi = floorDiv(i64vec3(glm::floor(b)), i64(32));
        std::vector<i64vec3> list;
        for (i64 z = lo.z; z <= hi.z; ++z) for (i64 y = lo.y; y <= hi.y; ++y) for (i64 x = lo.x; x <= hi.x; ++x) list.push_back({x, y, z});
        std::atomic<size_t> next{0};
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < list.size();) { auto r = gen.generate(0, list[k]); std::lock_guard l(mu); chunks[key(list[k])] = std::move(r); } });
        for (auto& t : pool) t.join();
        return list.size();
    };
    auto at = [&](i64 x, i64 y, i64 z) -> MaterialId {
        const i64vec3 c(x >> 5, y >> 5, z >> 5);
        auto it = chunks.find(key(c));
        if (it == chunks.end()) it = chunks.emplace(key(c), gen.generate(0, c)).first;
        return it->second.chunk ? it->second.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : it->second.uniform;
    };
    auto solid = [&](i64 x, i64 y, i64 z) { const MaterialId v = at(x, y, z); return v != AIR && !mats.isPlant(v) && !mats.isLiquid(v); };
    std::unordered_set<u64> told;
    auto stones = [&](dvec3 c, double r) {
        std::vector<WorldGenerator::PortalStone> s;
        gen.caveStonesNear(c, r, s);
        std::erase_if(s, [&](const auto& i) { return !told.insert(i.id).second; });
        for (const auto& i : s) {
            const i64vec3 p(glm::floor(i.pos + dvec3(0, 0.01, 0)));
            printf("  stone at %.1f,%.1f,%.1f -> %s: %s, %s\n", i.pos.x * 0.1, i.pos.y * 0.1, i.pos.z * 0.1, i.target.c_str(), at(p.x, p.y, p.z) == AIR || mats.isPlant(at(p.x, p.y, p.z)) ? "free" : "INSIDE", solid(p.x, p.y - 1, p.z) ? "lies" : "FLOATS");
            if (at(p.x, p.y, p.z) != AIR) // what is there: free height above the ground, rows along z
                for (int dz = -16; dz <= 16; dz += 4) {
                    printf("    ");
                    for (int dx = -16; dx <= 16; dx += 4) {
                        int h = 12;
                        while (h > -12 && !solid(p.x + dx, p.y + h - 1, p.z + dz)) --h;
                        printf(" %3d", h);
                    }
                    printf("%s\n", dz ? "" : (" " + mats.get(at(p.x, p.y, p.z)).name).c_str());
                }
        }
        return s.size();
    };
    if (argc < 4) { // [cells to look at closely = 16]
        // Which cells have one costs nothing; the ground there is looked at for a sample (seconds each: hydrology).
        const size_t sample = argc > 1 ? atoi(argv[1]) : 16;
        std::vector<std::string> names;
        const auto caves = loadAsset("caves.json")["shrines"];
        for (const auto& b : caves["names"][1]) for (const auto& a : caves["names"][0])
            if (const std::string n = caves["prefix"].get<std::string>() + a.get<std::string>() + b.get<std::string>(); gen.isCaveShrine(n)) names.push_back(n);
        printf("%zu of 400 cells have land for a shrine\n", names.size());
        std::atomic<size_t> next{0};
        std::atomic<int> none{0}, odd{0};
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
            for (size_t k; (k = next++) < std::min(sample, names.size());) {
                const std::string& n = names[(k * 37) % names.size()];
                const double t = now();
                const auto s = gen.caveShrineByName(n);
                std::lock_guard l(mu);
                if (!s) { ++none; printf("  %-32s NONE (%.1f s)\n", n.c_str(), now() - t); continue; }
                printf("  %-32s %-8s at %.0f,%.1f,%.0f m, %d sockets, partner %s (%.1f s)\n", n.c_str(), s->style.c_str(), s->pos.x * 0.1, s->pos.y * 0.1, s->pos.z * 0.1, s->sockets, s->link.c_str(), now() - t);
                fflush(stdout);
                if (s->name != n || !gen.isCaveShrine(s->link)) ++odd;
            }
        });
        for (auto& t : pool) t.join();
        printf("%d without a shrine, %d with a wrong name or partner\n", none.load(), odd.load());
        return 0;
    }
    if (!strcmp(argv[1], "stones")) for (int g = 2; g + 3 < argc; g += 4) {
        const dvec3 c(atof(argv[g]) * 10, 0, atof(argv[g + 1]) * 10);
        const double r = atof(argv[g + 2]) * 10, depth = atof(argv[g + 3]) * 10;
        const double y = argv[g + 3][0] == '=' ? atof(argv[g + 3] + 1) * 10 : gen.surfaceAt(c.x, c.z).height - depth;
        const dvec3 m(c.x, y, c.z);
        size_t n = 0;
        if (r < 1200) { make(m - r, m + r); for (double z = -r; z <= r; z += 200) for (double yy = -r; yy <= r; yy += 200) for (double x = -r; x <= r; x += 200) n += stones(m + dvec3(x, yy, z), 200); }
        else n = stones(m, r);
        printf("%zu stones around %.0f, %.0f\n", n, c.x * 0.1, c.z * 0.1);
        chunks.clear();
    }
    if (!strcmp(argv[1], "stones")) return 0;
    const dvec3 c(atof(argv[2]) * 10, 0, atof(argv[3]) * 10);
    std::vector<WorldGenerator::PortalShrine> all;
    gen.caveShrinesNear(c, 1.5e5, all); // 15 km
    if (all.empty()) return printf("none\n"), 1;
    const auto& s = *std::min_element(all.begin(), all.end(), [&](auto& a, auto& b) { return glm::length(a.pos - c) < glm::length(b.pos - c); });
    std::vector<WonderInfo> ws;
    gen.wondersNear(s.pos, 100, ws);
    const Wonder& w = *ws.at(0).wonder;
    const float a = w.form->a;
    auto world = [&](vec3 q) { return w.origin + dvec3(q.x * w.along.x - q.z * w.along.y, q.y, q.x * w.along.y + q.z * w.along.x); };
    const dvec3 p = world({-a - 180, -40, -1.08f * a}), q = world({a + 180, w.form->h + 20, 1.08f * a});
    double t0 = now();
    const size_t n = make(glm::min(p, q), glm::max(p, q));
    printf("%s (%s) at %.1f,%.1f,%.1f m, yaw %.0f, %d sockets, partner %s, hall %.0f m across, %.0f m high, %zu chunks in %.1f s\n", s.name.c_str(), s.style.c_str(), s.pos.x * 0.1, s.pos.y * 0.1, s.pos.z * 0.1, s.yaw * 57.3, s.sockets, s.link.c_str(), a * 0.2, w.form->h * 0.1, n, now() - t0);
    stones(s.pos, 400);
    for (const dvec3& k : s.socketPos) { const i64vec3 i(glm::floor(k + dvec3(0, 0.01, 0))); printf("  socket: %s, %s\n", solid(i.x, i.y, i.z) ? "FILLED" : "free", solid(i.x, i.y - 1, i.z) ? "stands" : "FLOATS"); }
    size_t odd = 0; // nothing may hang in the air of the hall between the gate and the ring
    for (int y = 48; y < 86; y += 2) for (int z = -90; z <= 90; z += 2) for (int x = -90; x <= 90; x += 2) {
        if (std::hypot(double(x), double(z)) > 0.55 * a || std::pow(std::hypot(double(x), double(z)) / (0.6 * a), 2) + std::pow(y / (0.8 * w.form->h), 2) > 1 || std::abs(x) < 14) continue; // the gate stands at x = 0
        const i64vec3 i(glm::floor(world({x, y, z})));
        odd += solid(i.x, i.y, i.z);
    }
    printf("  voxels hanging in the hall: %zu\n", odd);
    // Body 6 x 18 x 6, steps up 6, down 10.
    auto stand = [&](i64 x, i64 z, i64 y) -> i64 {
        i64 g = -1000000;
        for (i64 h = y + 6; h >= y - 10 && g == -1000000; --h)
            for (int u = -3; u < 3 && g == -1000000; ++u) for (int v = -3; v < 3; ++v) if (solid(x + u, h - 1, z + v)) { g = h; break; }
        if (g == -1000000) return g;
        for (i64 h = g; h < std::max(g, y) + 18; ++h) for (int u = -3; u < 3; ++u) for (int v = -3; v < 3; ++v) if (solid(x + u, h, z + v)) return -1000000;
        return g;
    };
    const i64vec3 e(glm::floor(s.exit));
    const i64 ey = stand(e.x, e.z, e.y);
    printf("  exit: feet %lld, floor %lld (%s)\n", (long long)e.y, (long long)ey, ey == -1000000 ? "BLOCKED" : "free");
    std::deque<i64vec3> open{{e.x, ey, e.z}}; std::unordered_set<u64> seen;
    float east = 0, west = 0, gate = 1e9; size_t cells = 0; bool stone = false;
    while (!open.empty() && cells < 900000) {
        const i64vec3 o = open.front(); open.pop_front(); ++cells;
        const vec3 l = w.local(dvec3(o));
        east = std::max(east, l.x), west = std::min(west, l.x), gate = std::min(gate, std::hypot(l.x, l.z)), stone |= std::hypot(l.x, l.z - 0.6f * a) < 26;
        if (std::abs(l.x) > a + 170 || std::abs(l.z) > a + 40) continue;
        for (const ivec2 d : {ivec2(2, 0), ivec2(-2, 0), ivec2(0, 2), ivec2(0, -2)}) {
            const i64 y = stand(o.x + d.x, o.z + d.y, o.y);
            if (y != -1000000 && seen.insert(key({o.x + d.x, y / 6, o.z + d.y})).second) open.push_back({o.x + d.x, y, o.z + d.y});
        }
    }
    printf("  on foot from the exit: into the gate within %.1f m, stone table %s, passages %.0f and %.0f of %.0f\n", gate * 0.1, stone ? "reached" : "NOT REACHED", west, east, a + 150);
    if (argc > 4) {
        nlohmann::json shots = nlohmann::json::array();
        auto shot = [&](const char* name, vec3 from, vec3 to) {
            const dvec3 e = world(from), d = world(to) - e;
            shots.push_back({{"name", s.style + "_" + name}, {"pos", {e.x * 0.1, e.y * 0.1 - 1.65, e.z * 0.1}}, {"look", {std::atan2(d.x, -d.z) * 57.29578, std::atan2(d.y, std::hypot(d.x, d.z)) * 57.29578}}, {"fly", true}, {"hour", 12}});
        };
        shot("halle", {-0.82f * a, 20, -30}, {0, 52, 0});
        shot("tor", {-105, 24, -22}, {0, 38, 0});
        shot("tisch", {-30, 26, 0.3f * a}, {0, 9, 0.6f * a});
        shot("hinten", {0.6f * a, 45, -0.45f * a}, {0, 50, 0});
        shot("ring", {-60, 20, -70}, {0, 104, 0});
        std::ofstream(argv[4]) << nlohmann::json{{"shots", shots}}.dump(1) << "\n";
    }
}
