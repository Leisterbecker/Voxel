// Catacombs (D-H21): lists them, walks through them from the nave with the player's body, writes camera spots.
// Usage: catacheck out.json [x z = 0 0 m] [radius m = 4000] [walk only these, e.g. 0,2, "" = the first 4] [spots of these, "" = the first 2]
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
#include <deque>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static u64 key(i64vec3 c) { return hash3(c.x, c.y, c.z, 1); }
int main(int argc, char** argv) {
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, radius = (argc > 4 ? atof(argv[4]) : 4000) * 10;
    auto chosen = [&](int arg, size_t i, size_t first) { const std::string s = argc > arg ? argv[arg] : ""; return s.empty() ? i < first : ("," + s + ",").find("," + std::to_string(i) + ",") != std::string::npos; };
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    using P = Catacomb::Part;
    double t0 = now();
    std::atomic<size_t> chapels{0}, block{0};
    std::vector<CatacombInfo> all;
    std::mutex found;
    std::vector<dvec2> blocks;
    for (double z = Z - radius + 10000; z < Z + radius; z += 20000) for (double x = X - radius + 10000; x < X + radius; x += 20000) blocks.push_back({x, z});
    auto threads = [](auto&& f) { std::vector<std::thread> t; for (int i = 0; i < 4; ++i) t.emplace_back(f); for (auto& e : t) e.join(); };
    threads([&] {
        for (size_t k; (k = block++) < blocks.size();) {
            const dvec2 c = blocks[k];
            auto inside = [&](double x, double z) { return x - c.x >= -10000 && x - c.x < 10000 && z - c.y >= -10000 && z - c.y < 10000; };
            for (const auto& p : gen.pointsOfInterest({c.x, 0, c.y}, 14200)) chapels += p.kind == "chapel_ruin" && inside(p.position.x, p.position.z);
            std::vector<CatacombInfo> some;
            gen.catacombsNear(dvec3(c.x, 0, c.y), 14200, some);
            std::lock_guard l(found);
            for (auto& m : some) if (inside(m.entry.x, m.entry.z)) all.push_back(std::move(m));
        }
    });
    auto far = [&](const CatacombInfo& a) { return glm::length(dvec2(a.entry.x - X, a.entry.z - Z)); };
    std::sort(all.begin(), all.end(), [&](auto& a, auto& b) { return far(a) < far(b); });
    printf("%zu chapels, %zu catacombs, found in %.1f s\n", chapels.load(), all.size(), now() - t0);
    nlohmann::json shots = nlohmann::json::array();
    for (size_t i = 0; i < all.size(); ++i) {
        const Catacomb& c = *all[i].catacomb;
        float metres = 0; int rooms[8] = {};
        for (const P& p : c.parts) if (p.type == P::Type::Room) ++rooms[int(p.use)]; else metres += p.len * 0.1f;
        printf("%2zu at %.0f,%.1f,%.0f  %.0f m deep, %.0f m of ways, tombs %d, ossuary %d, founder %d, crypt %d, into caves %d\n", i, c.origin.x * 0.1, c.origin.y * 0.1, c.origin.z * 0.1, c.depth * 0.1, metres, rooms[4], rooms[5], rooms[6], rooms[7], c.breakthroughs);
        const bool walk = chosen(5, i, 4), show = chosen(6, i, 2);
        if (!walk && !show) continue;
        std::vector<i64vec3> list;
        std::unordered_map<u64, bool> seen;
        for (const P& p : c.parts) {
            const dvec3 a = c.world(p.lo), b = c.world(p.hi);
            const i64vec3 lo = floorDiv(i64vec3(glm::floor(glm::min(a, b))), i64(32)), hi = floorDiv(i64vec3(glm::floor(glm::max(a, b))), i64(32));
            for (i64 z = lo.z; z <= hi.z; ++z) for (i64 y = lo.y; y <= hi.y; ++y) for (i64 x = lo.x; x <= hi.x; ++x) if (seen.emplace(key({x, y, z}), true).second) list.push_back({x, y, z});
        }
        std::unordered_map<u64, WorldGenerator::Result> chunks;
        std::mutex mu; std::atomic<size_t> next{0};
        t0 = now();
        threads([&] { for (size_t k; (k = next++) < list.size();) { auto r = gen.generate(0, list[k]); std::lock_guard l(mu); chunks.emplace(key(list[k]), std::move(r)); } });
        const double made = now() - t0;
        auto at = [&](i64 x, i64 y, i64 z) -> MaterialId {
            const i64vec3 q(x >> 5, y >> 5, z >> 5);
            auto it = chunks.find(key(q));
            if (it == chunks.end()) it = chunks.emplace(key(q), gen.generate(0, q)).first;
            return it->second.chunk ? it->second.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : it->second.uniform;
        };
        auto solid = [&](i64 x, i64 y, i64 z) { const MaterialId v = at(x, y, z); return v != AIR && !mats.isPlant(v) && !mats.isLiquid(v); };
        // Body of 6 x 18 x 6 voxels on a raster of 2, steps up 5, down 10.
        constexpr i64 NONE = -1000000000;
        auto stand = [&](i64 x, i64 z, i64 y) -> i64 {
            i64 f = NONE;
            for (i64 h = y + 5; h >= y - 10 && f == NONE; --h) for (int a = -3; a < 3 && f == NONE; ++a) for (int b = -3; b < 3; ++b) if (solid(x + a, h - 1, z + b)) { f = h; break; }
            if (f == NONE) return f;
            for (i64 h = f; h < std::max(f, y) + 18; ++h) for (int a = -3; a < 3; ++a) for (int b = -3; b < 3; ++b) if (solid(x + a, h, z + b)) return NONE;
            return f;
        };
        std::unordered_map<u64, std::vector<i64>> cells;
        if (walk) {
            const dvec3 door = c.world({0, 0, -75}); // before the portal
            i64vec3 s(i64(std::floor(door.x)) & ~1ll, 0, i64(std::floor(door.z)) & ~1ll);
            s.y = stand(s.x, s.z, i64(c.origin.y) + 3);
            if (s.y == NONE) { printf("   no place before the portal\n"); continue; }
            std::deque<i64vec3> open{s};
            cells[key({s.x, 0, s.z})].push_back(s.y);
            size_t n = 0, cave = 0; double farthest = 0;
            const P* rough = nullptr;
            for (const P& p : c.parts) if (p.type == P::Type::Rough) rough = &p;
            while (!open.empty() && n < 1500000) {
                const i64vec3 p = open.front(); open.pop_front(); ++n;
                const vec3 l = c.local(dvec3(p) + dvec3(0, 4, 0));
                if (rough && gen.catacombAir(c, dvec3(p) + dvec3(0, 4, 0)) < -10 && l.y < -30) ++cave, farthest = std::max(farthest, double(glm::length(l - rough->b)));
                for (const ivec2 d : {ivec2(2, 0), ivec2(-2, 0), ivec2(0, 2), ivec2(0, -2)}) {
                    const i64 x = p.x + d.x, z = p.z + d.y, y = stand(x, z, p.y);
                    if (y == NONE) continue;
                    const dvec3 q(x, y + 4, z);
                    const vec3 r = c.local(q);
                    if (r.y > -30 ? glm::length(vec2(r.x, r.z)) > 90 : gen.catacombAir(c, q) < -8 && !(rough && glm::length(r - rough->b) < 300)) continue;
                    auto& v = cells[key({x, 0, z})];
                    bool known = false; for (i64 h : v) known = known || std::abs(h - y) < 5;
                    if (!known) v.push_back(y), open.push_back({x, y, z});
                }
            }
            int total = 0, got = 0; std::string missing;
            for (size_t k = 0; k < c.parts.size(); ++k) {
                const P& p = c.parts[k];
                int m = 0, ok = 0;
                for (float t = p.type == P::Type::Room ? -p.len + 6 : 4; t < p.len - 4; t += 8) {
                    ++m;
                    const vec3 q = p.a + (p.type == P::Type::Room ? vec3(p.u.x, 0, p.u.y) * t + vec3(-p.u.y, 0, p.u.x) * (p.use == P::Use::Ossuary ? 9.f : p.use == P::Use::Tomb ? 10.f : 0.8f * p.half) : (p.b - p.a) * (t / p.len));
                    const dvec3 w = c.world(q);
                    bool hit = false;
                    for (int a = -4; a <= 4 && !hit; ++a) for (int b = -4; b <= 4 && !hit; ++b)
                        if (auto it = cells.find(key({(i64(std::floor(w.x)) & ~1ll) + 2 * a, 0, (i64(std::floor(w.z)) & ~1ll) + 2 * b})); it != cells.end()) for (i64 h : it->second) hit = hit || std::abs(double(h) - w.y) < (p.type == P::Type::Rough ? 12 : 9);
                    ok += hit;
                }
                total += m, got += ok;
                if (ok < m) missing += " #" + std::to_string(k) + " t" + std::to_string(int(p.type)) + "u" + std::to_string(int(p.use)) + "(" + std::to_string(ok) + "/" + std::to_string(m) + ")";
            }
            if (total && missing.starts_with(" #0")) // plan of the nave: a = walked, digits = height of the lowest obstacle (dm), _ = lower ground
                for (int z = 70; z >= -90; z -= 3) {
                    printf("      ");
                    for (int x = -48; x <= 60; x += 2) {
                        const dvec3 w = c.world({x, 0, z});
                        const i64 X0 = i64(std::floor(w.x)) & ~1ll, Z0 = i64(std::floor(w.z)) & ~1ll, Y0 = i64(c.origin.y);
                        int low = 0; while (low < 18 && !solid(X0, Y0 + low, Z0)) ++low;
                        putchar(cells.count(key({X0, 0, Z0})) ? 'a' : low < 10 ? char('0' + low) : low < 18 ? '+' : solid(X0, Y0 - 1, Z0) ? '.' : '_');
                    }
                    printf("\n");
                }
            // Liquid beside the ways that would have to run out.
            size_t wet = 0;
            for (const i64vec3& q : list) {
                const auto& r = chunks.at(key(q));
                if (!r.chunk) continue;
                for (int z = 0; z < 32; ++z) for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x)
{
                    if (!mats.isLiquid(r.chunk->get(x, y, z))) continue;
                    const i64vec3 l = q * i64(32) + i64vec3(x, y, z);
                    if (gen.catacombAir(c, dvec3(l) + 0.5) > -6) wet += at(l.x + 1, l.y, l.z) == AIR || at(l.x - 1, l.y, l.z) == AIR || at(l.x, l.y, l.z + 1) == AIR || at(l.x, l.y, l.z - 1) == AIR || at(l.x, l.y - 1, l.z) == AIR;
                }
            }
            std::string label = gen.catacombLabelAt(c.world(c.parts[1].a + vec3(0, 5, 0)));
            std::vector<CatacombInfo> dummy;
            printf("   %zu chunks in %.1f s; on foot %d of %d places%s%s; leaks %zu; beyond the breach %zu places, up to %.0f m; label %s\n", list.size(), made, got, total, missing.empty() ? "" : "; missing", missing.c_str(), wet, cave, farthest * 0.1, label.c_str());
        }
        if (!show) continue;
        int n = 0;
        for (const auto& s : c.spots) {
            dvec3 e = c.world(s.at), e0 = e;
            i64 y = NONE;
            for (int k = 0; k < 49 && y == NONE; ++k) {
                static const int shift[7] = {0, 3, -3, 6, -6, 9, -9};
                e = e0 + dvec3(shift[k % 7], 0, shift[k / 7]);
                y = stand(i64(std::floor(e.x)), i64(std::floor(e.z)), i64(std::floor(e.y)) + 1);
            }
            if (y == NONE) { printf("   no room at %s\n", s.label.c_str()); continue; }
            const dvec3 look = c.world({s.look.x, 0, s.look.y}) - c.origin;
            shots.push_back({{"name", std::to_string(i) + "_" + std::to_string(n++) + "_" + s.label.substr(0, s.label.find(' '))}, {"pos", {e.x * 0.1, y * 0.1 + 0.05, e.z * 0.1}}, {"look", {std::round(std::atan2(look.x, -look.z) * 57.29578), -8}}});
        }
    }
    std::ofstream(argv[1]) << nlohmann::json{{"shots", shots}}.dump(1);
}
