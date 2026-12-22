// Can one walk the winding path of the chasm (D-H11) from the rim to the sea? Follows it in 1-m steps through the real
// level-0 voxels: some spot on its width must be reachable from the last step (up to 0.6 m up or down, 1.9 m headroom).
// Usage: chasmpath [site = 0] [from = 5 m] [to = 3900 m]
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <map>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    const nlohmann::json caves = loadAsset("caves.json");
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), caves, loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const Chasms& ch = gen.chasms();
    const auto& s = ch.sites().at(argc > 1 ? atoi(argv[1]) : 0);
    const double pitch = caves["chasm"]["pathPitch"].get<double>() * 10, from = (argc > 2 ? atof(argv[2]) : 5) * 10, to = (argc > 3 ? atof(argv[3]) : 3900) * 10;
    const double perTurn = 6.2831853 * s.radius / 10; // steps of about 1 m
    const int steps = int((to - from) / pitch * perTurn), W = 8;
    struct Row { float floor[8]; }; // height of the floor per 0.5 m from the wall, -1e9 = none
    std::vector<Row> rows(steps);
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> cache;
        for (int block; (block = next++) * 64 < steps;) {
            cache.clear();
            auto at = [&](i64 x, i64 y, i64 z) {
                auto [it, fresh] = cache.try_emplace({x >> 5, y >> 5, z >> 5});
                if (fresh) it->second = gen.generate(0, {x >> 5, y >> 5, z >> 5});
                const auto& r = it->second;
                return r.chunk ? r.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : r.uniform;
            };
            for (int i = block * 64; i < std::min(steps, block * 64 + 64); ++i) {
                const double depth = from + pitch * i / perTurn, turn = 6.2831853 * (depth / pitch + hashToFloat(s.seed));
                const dvec2 dir(std::cos(turn), std::sin(turn));
                const double r = ch.pathRadius(s, float(depth), float(std::fmod(turn, 6.2831853)));
                for (int k = 0; k < W; ++k) {
                    const dvec3 p = s.center + dvec3(dir.x * (r - 4 - 5 * k), -depth, dir.y * (r - 4 - 5 * k));
                    const i64 x = i64(std::floor(p.x)), z = i64(std::floor(p.z)), y0 = i64(std::floor(p.y));
                    rows[i].floor[k] = -1e9f;
                    int open = 0;
                    for (i64 y = y0 + 30; y > y0 - 22; --y) {
                        const MaterialId m = at(x, y, z);
                        if (mats.isSolid(m) && !mats.isPlant(m)) { if (open >= 19) { rows[i].floor[k] = float(y + 1 - s.center.y); break; } open = 0; }
                        else ++open;
                    }
                }
            }
        }
    });
    for (auto& t : pool) t.join();
    std::vector<char> ok(W, 1);
    int breaks = 0;
    double last = from;
    for (int i = 1; i < steps; ++i) {
        std::vector<char> n(W, 0);
        for (int turn = 0; turn < 2; ++turn) // along, then across
            for (int k = 0; k < W; ++k)
                for (int q = std::max(0, k - 1); q <= std::min(W - 1, k + 1); ++q) {
                    const float a = turn ? rows[i].floor[q] : rows[i - 1].floor[q], b = rows[i].floor[k];
                    if ((turn ? n[q] : ok[q]) && a > -1e8f && b > -1e8f && std::abs(a - b) <= 6.0f) n[k] = 1;
                }
        bool any = false;
        for (char c : n) any = any || c;
        if (!any) {
            const double depth = from + pitch * i / perTurn, turn = 6.2831853 * (depth / pitch + hashToFloat(s.seed));
            if (++breaks <= 40) {
                printf("break at %.0f m depth (%.0f m after the last), direction %.0f deg, floors", depth * 0.1, (depth - last) / pitch * perTurn, std::fmod(turn, 6.2831853) * 57.3);
                for (int k = 0; k < W; ++k) printf(" %s", rows[i].floor[k] > -1e8f ? std::to_string(int(rows[i].floor[k] + depth)).c_str() : "-");
                puts("");
                if (depth - last > 0.004 * pitch) { // what is there: the column 1.4 m from the wall, from 3 m above the path to 2 m below
                    const double r = ch.pathRadius(s, float(depth), float(std::fmod(turn, 6.2831853))) - 14;
                    const i64vec3 p(glm::floor(s.center + dvec3(std::cos(turn) * r, -depth, std::sin(turn) * r)));
                    std::string was;
                    printf("    air %.0f at the floor, wall %.0f here, %.0f 3 m deeper;", ch.air(s, vec3(std::cos(turn) * r, -depth - 8, std::sin(turn) * r)), r + 14, ch.pathRadius(s, float(depth) + 30, float(std::fmod(turn, 6.2831853))));
                    for (i64 y = p.y + 30; y > p.y - 20; --y) {
                        const auto res = gen.generate(0, {p.x >> 5, y >> 5, p.z >> 5});
                        const std::string m = mats.get(res.chunk ? res.chunk->get(int(p.x & 31), int(y & 31), int(p.z & 31)) : res.uniform).name;
                        if (m != was) printf(" %+d:%s", int(y - p.y), (was = m).c_str());
                    }
                    puts("");
                }
            }
            last = depth;
            std::fill(n.begin(), n.end(), 1);
        }
        ok = n;
    }
    printf("%s: path of %.1f km from %.0f to %.0f m depth, %d breaks\n", s.name.c_str(), steps * 0.001, from * 0.1, to * 0.1, breaks);
    return breaks > 0;
}
