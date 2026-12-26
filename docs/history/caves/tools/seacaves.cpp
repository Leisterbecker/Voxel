// Caves of the sea (D-H23): lists them around a place and checks some in real chunks: is water tight against air, how much
// of the site can be swum to from its mouth, how many shapes grow there.
// With 0 to check it measures instead what a chunk costs with and without them.
// Usage: seacaves x z radius_m [how many to check = 1] [shots.json] [kind 0 hole, 1 grotto, 2 cliff, 3 pit, 4 smugglers, -1 all]
//        -> scene with camera spots for cavepreview / --scene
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
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char** argv) {
    if (argc < 4) return 1;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, 0.1f, 6);
    const double X = atof(argv[1]) * 10, Z = atof(argv[2]) * 10, R = atof(argv[3]) * 10;
    const size_t check = argc > 4 ? atoi(argv[4]) : 1;
    const int kind = argc > 6 ? atoi(argv[6]) : -1;
    double t0 = now();
    if (R > 15000) { // work the cells out in parallel
        std::atomic<int> next{0};
        const int n = int(2 * R / 20000) + 1;
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (int k; (k = next++) < n * n;) { std::vector<SeaCaveInfo> o; gen.seaCavesNear(dvec3(X - R + (k % n) * 20000.0, 0, Z - R + (k / n) * 20000.0), 10.0, o); } });
        for (auto& t : pool) t.join();
    }
    std::vector<SeaCaveInfo> all;
    gen.seaCavesNear(dvec3(X, 0, Z), R, all);
    if (kind >= 0) std::erase_if(all, [&](const SeaCaveInfo& i) { return kind == 4 ? !i.cave->hideout : int(i.cave->kind) != kind; });
    std::sort(all.begin(), all.end(), [&](auto& a, auto& b) { return glm::length(dvec2(a.entry.x - X, a.entry.z - Z)) < glm::length(dvec2(b.entry.x - X, b.entry.z - Z)); });
    printf("%zu sea caves in %.0f km2, found in %.1f s\n", all.size(), 4 * R * R * 1e-8, now() - t0);
    nlohmann::json shots = nlohmann::json::array();
    for (size_t i = 0; i < all.size(); ++i) {
        const SeaCave& c = *all[i].cave;
        int halls = 0, domes = 0; float low = 0;
        for (const auto& p : c.parts) halls += p.type == SeaCave::Part::Type::Hall, domes += p.dome, low = std::min(low, p.a.y);
        printf("%2zu %-26s at %.0f,%.1f,%.0f  %zu parts, %d halls, %d domes, down to %.0f m, %zu shapes, %zu finds, %zu relics%s\n", i, all[i].label.c_str(), all[i].entry.x * .1, all[i].entry.y * .1, all[i].entry.z * .1, c.parts.size(), halls, domes, low * .1, c.growth.size(), c.finds.size(), c.relics.size(), c.hideout ? ", HIDEOUT" : "");
        std::map<std::string, int> looks;
        for (const auto& s : c.spots) if (const auto b = s.label.find(' '); b != std::string::npos) ++looks[s.label.substr(b + 1)];
        for (const auto& [name, count] : looks) printf("     %dx %s", count, name.c_str());
        printf("\n");
        if (i >= check) continue;
        for (size_t k = 0; k < c.spots.size(); ++k) {
            const auto& s = c.spots[k];
            const dvec3 w = c.origin + dvec3(s.at);
            const float yaw = std::atan2(s.look.x, -s.look.z) * 57.2958f, pitch = std::atan2(s.look.y, std::hypot(s.look.x, s.look.z)) * 57.2958f;
            printf("     %-32s --pos %.1f,%.1f,%.1f --look %.0f,%.0f\n", s.label.c_str(), w.x * .1, w.y * .1 - 1.6, w.z * .1, yaw, pitch);
            shots.push_back({{"name", std::to_string(i) + "_" + std::to_string(k) + "_" + s.label.substr(0, s.label.find(' ')) + (s.label.find(' ') == std::string::npos ? "" : "_" + s.label.substr(s.label.find(' ') + 1))}, {"pos", {w.x * .1, w.y * .1 - 1.65, w.z * .1}}, {"look", {yaw, pitch}}});
        }
        if (argc > 5) std::ofstream(argv[5]) << nlohmann::json{{"shots", shots}}.dump(1); // before the slow part
        const i64vec3 lo = floorDiv(i64vec3(glm::floor(c.lo)), i64(32)), hi = floorDiv(i64vec3(glm::floor(c.hi)), i64(32));
        const i64vec3 n = hi - lo + i64(1);
        std::vector<i64> todo; // chunks a part reaches
        for (i64 k = 0; k < n.x * n.y * n.z; ++k) {
            const vec3 a(dvec3((lo + i64vec3(k % n.x, k / n.x % n.y, k / n.x / n.y)) * i64(32)) - c.origin);
            for (const auto& p : c.parts) if (glm::all(glm::lessThan(a, p.hi)) && glm::all(glm::greaterThan(a + 32.0f, p.lo))) { todo.push_back(k); break; }
        }
        std::vector<i64> slot(size_t(n.x * n.y * n.z), -1); // where a chunk is kept
        for (size_t k = 0; k < todo.size(); ++k) slot[size_t(todo[k])] = i64(k);
        std::vector<u8> cls(todo.size() * 32768); // 0 solid, 1 water, 2 air, 3 plant, 4 other liquid
        std::atomic<i64> next{0};
        std::atomic<i64> busy{0};
        t0 = now();
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
            for (i64 k; (k = next++) < i64(todo.size());) {
                const double a = now();
                auto r = gen.generate(0, lo + i64vec3(todo[k] % n.x, todo[k] / n.x % n.y, todo[k] / n.x / n.y));
                busy += i64((now() - a) * 1e6);
                u8* o = &cls[size_t(k) * 32768];
                for (int v = 0; v < 32768; ++v) {
                    const MaterialId m = r.chunk ? r.chunk->get(v & 31, v >> 10 & 31, v >> 5 & 31) : r.uniform;
                    o[v] = m == AIR ? 2 : mats.isWater(m) ? 1 : mats.isLiquid(m) ? 4 : mats.isPlant(m) ? 3 : 0;
                }
            }
        });
        for (auto& t : pool) t.join();
        const i64vec3 size = n * i64(32), base = lo * i64(32);
        auto at = [&](i64vec3 p) -> u8 {
            if (glm::any(glm::lessThan(p, i64vec3(0))) || glm::any(glm::greaterThanEqual(p, size))) return 0;
            const i64 k = slot[size_t((p.x >> 5) + n.x * ((p.y >> 5) + n.y * (p.z >> 5)))];
            return k < 0 ? 0 : cls[size_t(k) * 32768 + size_t((p.x & 31) | (p.z & 31) << 5 | (p.y & 31) << 10)];
        };
        size_t leaks = 0, old = 0, water = 0; i64vec3 where(0);
        std::vector<std::pair<i64vec3, i64vec3>> found;
        for (size_t v = 0; v < cls.size(); ++v) {
            if (cls[v] != 1) continue;
            const i64 k = todo[v / 32768];
            const i64vec3 p = i64vec3(k % n.x, k / n.x % n.y, k / n.x / n.y) * i64(32) + i64vec3(v & 31, v >> 10 & 31, v >> 5 & 31);
            ++water;
            for (const i64vec3 d : {i64vec3(1, 0, 0), i64vec3(-1, 0, 0), i64vec3(0, 0, 1), i64vec3(0, 0, -1), i64vec3(0, -1, 0)})
                if (at(p + d) == 2) { found.push_back({p + base, d}); break; }
        }
        // Natural caves leak here and there on their own: only what the sea caves add counts.
        if (!found.empty()) {
            auto bare = L("caves.json"); bare.erase("seaCaves");
            WorldGenerator without(L("worldgen.json"), L("biomes.json"), bare, L("underwater.json"), mats, st, 0.1f, 6);
            struct Key { bool operator()(const i64vec3& a, const i64vec3& b) const { return std::tie(a.x, a.y, a.z) < std::tie(b.x, b.y, b.z); } };
            std::map<i64vec3, WorldGenerator::Result, Key> chunks;
            for (const auto& [w, d] : found) for (const i64vec3 q : {w, w + d}) chunks[floorDiv(q, i64(32))];
            std::vector<std::pair<const i64vec3, WorldGenerator::Result>*> list;
            for (auto& e : chunks) list.push_back(&e);
            std::atomic<size_t> at2{0};
            std::vector<std::thread> more;
            for (int t = 0; t < 4; ++t) more.emplace_back([&] { for (size_t k; (k = at2++) < list.size();) list[k]->second = without.generate(0, list[k]->first); });
            for (auto& t : more) t.join();
            auto was = [&](i64vec3 q) { const auto& g = chunks[floorDiv(q, i64(32))]; return g.chunk ? g.chunk->get(int(q.x & 31), int(q.y & 31), int(q.z & 31)) : g.uniform; };
            for (const auto& [w, d] : found) {
                if (mats.isWater(was(w)) && was(w + d) == AIR) ++old;
                else if (!leaks++) where = w;
            }
        }
        // Swim from the mouth, with a body of 6 x 10 x 6 tested on a raster of 4.
        const i64vec3 g(size / i64(4));
        std::vector<u8> seen(size_t(g.x * g.y * g.z));
        auto free = [&](i64vec3 q) { for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) for (int e = -1; e <= 1; ++e) if (at(q * i64(4) + i64vec3(a * 3, b * 4, e * 3)) == 0) return false; return true; };
        std::vector<i64vec3> stack;
        // From every mouth: the chunks between them (the shaft of a blue hole) are not looked at.
        auto start = [&](vec3 m) {
            const i64vec3 m0 = (i64vec3(glm::floor(c.origin + dvec3(m))) - base) / i64(4);
            for (int a = -5; a <= 5; ++a) for (int b = -5; b <= 5; ++b) for (int e = -5; e <= 5; ++e) stack.push_back(m0 + i64vec3(a, b, e));
        };
        start(c.mouth);
        for (const auto& p : c.parts) if (p.mouth && p.type == SeaCave::Part::Type::Tube) start(p.a);
        while (!stack.empty()) {
            const i64vec3 q = stack.back(); stack.pop_back();
            if (glm::any(glm::lessThan(q, i64vec3(0))) || glm::any(glm::greaterThanEqual(q, g))) continue;
            u8& s = seen[size_t(q.x + g.x * (q.y + g.y * q.z))];
            if (s || !free(q)) continue;
            s = 1;
            for (const i64vec3 d : {i64vec3(1, 0, 0), i64vec3(-1, 0, 0), i64vec3(0, 0, 1), i64vec3(0, 0, -1), i64vec3(0, -1, 0), i64vec3(0, 1, 0)}) stack.push_back(q + d);
        }
        int reached = 0;
        for (const auto& p : c.parts) if (p.type == SeaCave::Part::Type::Hall) {
            const i64vec3 q = (i64vec3(glm::floor(c.origin + dvec3(p.a))) - base) / i64(4);
            bool ok = false;
            for (int a = -6; a <= 6 && !ok; ++a) for (int b = -6; b <= 6 && !ok; ++b) for (int e = -6; e <= 6 && !ok; ++e) { const i64vec3 r = q + i64vec3(a, b, e); ok = glm::all(glm::greaterThanEqual(r, i64vec3(0))) && glm::all(glm::lessThan(r, g)) && seen[size_t(r.x + g.x * (r.y + g.y * r.z))]; }
            reached += ok;
            if (!ok) printf("     not reached: hall at %.1f,%.1f,%.1f\n", (c.origin.x + p.a.x) * .1, (c.origin.y + p.a.y) * .1, (c.origin.z + p.a.z) * .1);
        }
        if (c.hideout) { // smugglers (D-H24): the way from the sea to the hollow between the boulders
            auto near = [&](vec3 m) {
                const i64vec3 q = (i64vec3(glm::floor(c.origin + dvec3(m))) - base) / i64(4);
                for (int a = -2; a <= 2; ++a) for (int b = -2; b <= 2; ++b) for (int e = -2; e <= 2; ++e) { const i64vec3 r = q + i64vec3(a, b, e); if (glm::all(glm::greaterThanEqual(r, i64vec3(0))) && glm::all(glm::lessThan(r, g)) && seen[size_t(r.x + g.x * (r.y + g.y * r.z))]) return true; }
                return false;
            };
            const auto& h = *c.hideout;
            const vec3 e = c.origin + dvec3(h.exit), o(h.exitU.x, 0, h.exitU.y);
            printf("     hideout: exit at %.1f,%.1f,%.1f, %zu props, shore %s, exit %s, outside %s\n", e.x * .1, e.y * .1, e.z * .1, h.props.size(), near(h.place(h.edge + 8, h.pier, 20)) ? "reached" : "NOT REACHED", near(h.exit + 13.0f * o + vec3(0, 10, 0)) ? "reached" : "NOT REACHED", near(h.exit + 34.0f * o + vec3(0, 10, 0)) ? "reached" : "NOT REACHED");
        }
        printf("     %lld chunks in %.1f s (%.2f ms each), %zu water voxels, %zu beside air (first %lld,%lld,%lld; %zu more without sea caves), %d of %d halls reached\n", (long long)todo.size(), now() - t0, double(busy) / 1000.0 / double(todo.size()), water, leaks, (long long)where.x, (long long)where.y, (long long)where.z, old, reached, halls);
    }
    if (!all.empty() && check == 0 && argc > 4) { // cost: chunks of the first one with and without sea caves
        nlohmann::json none = L("caves.json");
        none.erase("seaCaves");
        WorldGenerator plain(L("worldgen.json"), L("biomes.json"), none, L("underwater.json"), mats, st, 0.1f, 6);
        const SeaCave& c = *all[0].cave;
        double ms[2][3] = {};
        int count = 0;
        for (size_t k = 0; k < c.parts.size() && k < 60; ++k) {
            const i64vec3 at = floorDiv(i64vec3(glm::floor(c.origin + dvec3(c.parts[k].b))), i64(32));
            ++count;
            for (int warm = 0; warm < 2; ++warm) // the second time the columns are cached
                for (int g = 0; g < 2; ++g) { t0 = now(); (g ? gen : plain).generate(0, at); ms[g][warm] += (now() - t0) * 1000; }
        }
        printf("cost per chunk (ms, columns cached): %.2f without, %.2f with sea caves (%d chunks)\n", ms[0][1] / count, ms[1][1] / count, count);
    }
}
