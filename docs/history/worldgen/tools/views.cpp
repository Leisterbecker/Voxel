// views x z radius kind[,kind...] [n [near]] : camera poses with a free view of the places of a kind (D-G36), as JSON: {"kind_i": {"pos": [...], "look": [...]}}. Rays through level-1 chunks.
#include <algorithm>
#include <array>
#include <atomic>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unordered_map>
#include <thread>
#include <vector>
#define private public // poi, poiDefs_
#include "world/WorldGenerator.hpp"
#undef private
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <cstdio>
#include <nlohmann/json.hpp>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double x = atof(argv[1]) * 10, z = atof(argv[2]) * 10, r = atof(argv[3]) * 10;
    const int want = argc > 5 ? atoi(argv[5]) : 3;
    const double near = argc > 6 ? atof(argv[6]) * 10 : 60.0; // m: least distance
    int done = 0, all = 0;
    std::unordered_map<u64, WorldGenerator::Result> chunks;
    const auto solid = [&](dvec3 p) { // level-1 voxel at a level-0 position
        const i64vec3 v(i64(std::floor(p.x)) >> 1, i64(std::floor(p.y)) >> 1, i64(std::floor(p.z)) >> 1), c(v.x >> 5, v.y >> 5, v.z >> 5);
        const u64 key = hash3(c.x, c.y, c.z, 1);
        auto it = chunks.find(key);
        if (it == chunks.end()) it = chunks.emplace(key, gen.generate(1, c)).first;
        const MaterialId m = it->second.chunk ? it->second.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : it->second.uniform;
        return m != AIR && !(mats.isPlant(m) && false);
    };
    for (size_t t = 0; t < gen.poiDefs_.size(); ++t) {
        const auto& d = gen.poiDefs_[t];
        if (("," + std::string(argv[4]) + ",").find("," + d.kind + ",") == std::string::npos) continue;
        done = 0;
        const i64 x0 = i64(std::floor((x - r) / d.cellSize)), x1 = i64(std::floor((x + r) / d.cellSize)), z0 = i64(std::floor((z - r) / d.cellSize)), z1 = i64(std::floor((z + r) / d.cellSize));
        for (i64 cz = z0; cz <= z1 && done < want; ++cz)
            for (i64 cx = x0; cx <= x1 && done < want; ++cx) {
                const auto& p = gen.poi(int(t), cx, cz);
                if (!p.valid || std::abs(p.center.x - x) > r || std::abs(p.center.z - z) > r) continue;
                // Target points on the members; camera rings around them.
                double reach = 0; dvec3 mid(0.0);
                for (const auto& m : p.members) mid += dvec3(m.anchor.x, m.anchor.y, m.anchor.z) / double(p.members.size());
                for (const auto& m : p.members) reach = std::max(reach, glm::length(dvec2(m.anchor.x - mid.x, m.anchor.z - mid.z)) + gen.structures_.get(m.structure).radiusMeters * 7.0);
                Rng rng(7);
                std::vector<dvec3> targets;
                for (int tries = 0; tries < 4000 && targets.size() < 40; ++tries) {
                    const auto& m = p.members[rng.next() % p.members.size()];
                    const double q = gen.structures_.get(m.structure).radiusMeters * 10.0;
                    dvec3 g(m.anchor.x + rng.range(-1, 1) * q, m.anchor.y + 90.0, m.anchor.z + rng.range(-1, 1) * q);
                    if (gen.footprintDistance(m, g.x, g.z) >= 1.0f || solid(g)) continue;
                    while (g.y > m.anchor.y + 4.0 && !solid(g)) g.y -= 2.0; // its visible top
                    if (g.y > m.anchor.y + 4.0) targets.push_back(g + dvec3(0, 2, 0));
                }
                if (targets.size() < 8) continue;
                double best = -1; dvec3 cam(0.0);
                for (int a = 0; a < 20; ++a)
                    for (const double f : {1.5, 2.1, 2.9})
                        for (const double h : {22.0, 60.0, 120.0}) {
                            const double ang = a * 0.314159, dist = std::max(reach * f, near * f);
                            dvec3 c(mid.x + std::cos(ang) * dist, 0, mid.z + std::sin(ang) * dist);
                            c.y = std::max<double>(gen.surfaceAt(c.x, c.z).height, gen.surfaceAt(c.x, c.z).water) + h;
                            bool open = true;
                            const dvec3 dir = glm::normalize(mid - c), side(-dir.z, 0, dir.x);
                            for (int k = 0; k < 30 && open; ++k) open = !solid(c + dir * (k % 6 * 6.0) + side * ((k % 5 - 2) * 5.0) + dvec3(0, (k / 6 - 2) * 4.0, 0));
                            if (!open) continue;
                            int seen = 0;
                            for (const dvec3& g : targets) {
                                const double len = glm::length(g - c);
                                bool hit = false;
                                for (double s = 0; s < len - 8 && !hit; s += 1.7) hit = solid(c + (g - c) * (s / len));
                                seen += !hit;
                            }
                            const double score = seen / double(targets.size()) - (h > 100 ? 0.12 : h > 50 ? 0.04 : 0.0) - f * 0.03;
                            if (score > best) best = score, cam = c;
                        }
                if (best < 0) continue;
                const dvec3 to = mid + dvec3(0, std::min(reach * 0.25, 30.0), 0) - cam;
                printf("%s\"%s_%d\": {\"pos\": [%.1f, %.1f, %.1f], \"look\": [%.1f, %.1f], \"seen\": %.2f, \"rot\": %d}\n", all++ ? "," : "{", d.kind.c_str(), done, cam.x / 10, cam.y / 10, cam.z / 10,
                       std::atan2(to.x, -to.z) * 57.29578, std::atan2(to.y, std::hypot(to.x, to.z)) * 57.29578, best, p.members[0].rotation);
                ++done;
            }
    }
    printf("}\n");
}
