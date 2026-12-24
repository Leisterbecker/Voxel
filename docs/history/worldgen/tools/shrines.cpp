// shrines [plan] | shrines check part parts | shrines test|pos|front name...
// The net of portal shrines on land (D-G39): `plan` prints every shrine and the statistics, `check` builds the real
// places of every parts-th shrine and tests them (stands, floor under the gate, free exit, stone reachable on its table),
// `test` does so for the named ones, `front` prints the ground before the steps,
// `pos` prints the camera pose in front of a shrine and of the find spot near it.
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const auto plan = gen.portalShrinePlan();
    std::map<std::string, const WorldGenerator::PortalShrinePlanInfo*> by;
    for (const auto& p : plan) by[p.name] = &p;
    const auto km = [](dvec2 a, dvec2 b) { dvec2 d = glm::abs(a - b) / 10000.0; d = glm::min(d, dvec2(5000.0) - d); return glm::length(d); };
    const std::string mode = argc > 1 ? argv[1] : "plan";
    if (mode == "plan") {
        std::map<std::string, int> styles;
        std::vector<double> nearest, link, stone;
        for (const auto& p : plan) {
            ++styles[p.style];
            double n = 1e9;
            for (const auto& q : plan) if (&q != &p) n = std::min(n, km(p.at, q.at));
            nearest.push_back(n);
            if (!p.link.empty()) link.push_back(km(p.at, by[p.link]->at));
            if (!p.stoneFor.empty()) stone.push_back(km(p.at, by[p.stoneFor]->at));
            printf("%-26s %-10s %8.0f %8.0f km  link %-26s %5.0f  stone for %-26s %5.0f%s\n", p.name.c_str(), p.style.c_str(), p.at.x / 10000, p.at.y / 10000, p.link.c_str(),
                   p.link.empty() ? 0.0 : km(p.at, by[p.link]->at), p.stoneFor.c_str(), p.stoneFor.empty() ? 0.0 : km(p.at, by[p.stoneFor]->at), p.primal ? "  PRIMAL" : "");
        }
        const auto say = [](const char* what, std::vector<double>& v) { std::sort(v.begin(), v.end()); if (!v.empty()) printf("%s: n %zu, min %.0f, median %.0f, 90%% %.0f, max %.0f km\n", what, v.size(), v[0], v[v.size() / 2], v[v.size() * 9 / 10], v.back()); };
        printf("%zu shrines:", plan.size());
        for (const auto& [k, v] : styles) printf(" %s %d", k.c_str(), v);
        printf("\n"); say("nearest neighbour", nearest); say("partner", link); say("stone leads", stone);
        return 0;
    }
    if (mode == "front") { // ground along the way out of a shrine: rows = meters in front, columns = -3..3 m aside
        for (int i = 2; i < argc; ++i) {
            const auto s = gen.portalShrineByName(argv[i]);
            if (!s) continue;
            const dvec2 f(std::sin(s->yaw), -std::cos(s->yaw)), r(std::cos(s->yaw), std::sin(s->yaw));
            printf("%s\n", argv[i]);
            for (int m = 0; m <= 16; ++m) {
                printf("%3d m:", m);
                for (int a = -3; a <= 3; ++a) {
                    const dvec2 q = dvec2(s->pos.x, s->pos.z) + f * (m * 10.0) + r * (a * 10.0);
                    i64vec3 v(static_cast<i64>(q.x), static_cast<i64>(s->pos.y) + 25, static_cast<i64>(q.y));
                    MaterialId id = AIR;
                    for (int k = 0; k < 70; ++k, --v.y) {
                        const auto g = gen.generate(0, i64vec3(v.x >> 5, v.y >> 5, v.z >> 5));
                        id = g.chunk ? g.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : g.uniform;
                        if (id != AIR && !mats.isPlant(id)) break;
                    }
                    printf(" %4lld %-14.14s", static_cast<long long>(v.y + 1) - static_cast<long long>(s->pos.y), mats.get(id).name.c_str());
                }
                printf("\n");
            }
        }
        return 0;
    }
    if (mode == "pos") {
        for (int i = 2; i < argc; ++i) {
            const auto s = gen.portalShrineByName(argv[i]);
            if (!s) { printf("%s: none\n", argv[i]); continue; }
            const dvec2 f(std::sin(s->yaw), -std::cos(s->yaw)), r(std::cos(s->yaw), std::sin(s->yaw));
            const dvec2 e = dvec2(s->pos.x, s->pos.z) + f * 150.0 + r * 75.0;
            const auto g = gen.surfaceAt(e.x, e.y);
            printf("%s: --pos %.1f,%.1f,%.1f --look %.0f,-4  pos %.1f %.1f %.1f yaw %.0f sockets %d link %s\n", s->name.c_str(), e.x / 10, std::max<double>(g.height, g.water) / 10 + 0.3, e.y / 10,
                   glm::degrees(std::atan2(s->pos.x - e.x, -(s->pos.z - e.y))), s->pos.x / 10, s->pos.y / 10, s->pos.z / 10, glm::degrees(s->yaw), s->sockets, s->link.c_str());
            std::vector<WorldGenerator::PortalStone> stones; gen.portalStonesNear(s->pos, 25000, stones);
            for (const auto& t : stones) printf("  stone for %s at %.1f %.1f %.1f, %.0f m away\n", t.target.c_str(), t.pos.x / 10, t.pos.y / 10, t.pos.z / 10, glm::length(t.pos - s->pos) / 10);
        }
        return 0;
    }
    std::vector<const WorldGenerator::PortalShrinePlanInfo*> todo;
    if (mode == "test") for (int i = 2; i < argc; ++i) if (by.count(argv[i])) todo.push_back(by[argv[i]]);
    const size_t part = mode == "test" ? plan.size() : atoi(argv[2]), parts = mode == "test" ? 1 : atoi(argv[3]);
    for (size_t i = part; i < plan.size(); i += parts) todo.push_back(&plan[i]);
    std::vector<std::string> notes(todo.size());
    std::atomic<size_t> next{0}, good{0}, stones{0}, wantStones{0};
    const auto voxel = [&](i64vec3 p) {
        const i64vec3 c(p.x >> 5, p.y >> 5, p.z >> 5);
        thread_local i64vec3 lastAt(INT64_MAX);
        thread_local WorldGenerator::Result r;
        if (c != lastAt) r = gen.generate(0, c), lastAt = c;
        return r.chunk ? r.chunk->get(int(p.x & 31), int(p.y & 31), int(p.z & 31)) : r.uniform;
    };
    std::vector<std::thread> pool;
    for (int k = 0; k < 4; ++k) pool.emplace_back([&] {
        for (size_t i; (i = next++) < todo.size();) {
            const auto s = gen.portalShrineByName(todo[i]->name);
            std::string& n = notes[i];
            if (!s) { char b[80]; snprintf(b, sizeof b, " NO PLACE [%s %.0f %.0f]", todo[i]->style.c_str(), todo[i]->at.x / 10, todo[i]->at.y / 10); n = b; continue; }
            const i64vec3 p(glm::floor(s->pos));
            for (int d = 2; d < 20; d += 4) if (voxel(p + i64vec3(0, d, 0)) != AIR && !mats.isPlant(voxel(p + i64vec3(0, d, 0)))) n += " gate blocked:" + mats.get(voxel(p + i64vec3(0, d, 0))).name;
            if (voxel(p - i64vec3(0, 1, 0)) == AIR) n += " no floor";
            const i64vec3 e(glm::floor(s->exit));
            for (int d = 0; d < 18; d += 3) { const MaterialId m = voxel(e + i64vec3(0, d, 0)); if (m != AIR && !mats.isPlant(m)) n += " exit blocked:" + mats.get(m).name; }
            int drop = 0; while (drop < 40 && (voxel(e - i64vec3(0, drop, 0)) == AIR || mats.isPlant(voxel(e - i64vec3(0, drop, 0))))) ++drop;
            if (drop > 12) n += " exit " + std::to_string(drop) + " high (" + std::to_string(int(s->exit.y - s->pos.y)) + " from floor, compose " + std::to_string(int(gen.surfaceAt(s->exit.x, s->exit.z).height - s->pos.y)) + ")";
            for (const dvec3& q : s->socketPos) if (voxel(i64vec3(glm::floor(q)) - i64vec3(0, 1, 0)) == AIR || voxel(i64vec3(glm::floor(q))) != AIR) n += " socket:" + mats.get(voxel(i64vec3(glm::floor(q)) - i64vec3(0, 1, 0))).name + "/" + mats.get(voxel(i64vec3(glm::floor(q)))).name;
            if (!todo[i]->stoneFor.empty()) {
                ++wantStones;
                std::vector<WorldGenerator::PortalStone> t; gen.portalStonesNear(s->pos, 30000, t);
                if (t.empty()) n += " NO STONE";
                else if (voxel(i64vec3(glm::floor(t[0].pos)) - i64vec3(0, 1, 0)) == AIR || (voxel(i64vec3(glm::floor(t[0].pos))) != AIR && !mats.isPlant(voxel(i64vec3(glm::floor(t[0].pos)))))) n += " stone table:" + mats.get(voxel(i64vec3(glm::floor(t[0].pos)) - i64vec3(0, 1, 0))).name + "/" + mats.get(voxel(i64vec3(glm::floor(t[0].pos)))).name;
                else ++stones;
            }
            if (n.empty()) ++good;
            char b[200]; snprintf(b, sizeof b, " [%s %.0f %.0f %.0f]", s->style.c_str(), s->pos.x / 10, s->pos.y / 10, s->pos.z / 10); if (!n.empty()) n += b;
        }
    });
    for (auto& t : pool) t.join();
    for (size_t i = 0; i < todo.size(); ++i) if (!notes[i].empty()) printf("%s:%s\n", todo[i]->name.c_str(), notes[i].c_str());
    printf("%zu of %zu fine, stones %zu of %zu\n", good.load(), todo.size(), stones.load(), wantStones.load());
}
