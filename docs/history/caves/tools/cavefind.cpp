// Finds a standing spot per (depth layer, underground biome) down to `maxDepth` m: level-0 chunks on a coarse grid
// around (x, z), best spot = floor with the most headroom in a chunk with much air. Prints --pos for screenshots.
// Usage: cavefind [x z] [maxDepth m = 450] [grid half-size in chunks*4 = 6]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <map>
#include <tuple>
#include <cmath>
#include <mutex>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const double cxm = argc > 2 ? atof(argv[1]) : 0.0, czm = argc > 2 ? atof(argv[2]) : 0.0;
    const double maxDepth = argc > 3 ? atof(argv[3]) : 450.0;
    const int half = argc > 4 ? atoi(argv[4]) : 6;
    nlohmann::json settings = loadAsset("settings.json");
    const float vs = settings.value("voxelSize", 0.1f);
    const int levels = settings["world"].value("levels", 6);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    struct Best { int score = 0, air = 0; dvec3 pos; float depth = 0; };
    std::map<std::pair<int, int>, Best> best;
    std::mutex m;
    const i64 ccx = i64(std::floor(cxm / vs / CHUNK_SIZE)), ccz = i64(std::floor(czm / vs / CHUNK_SIZE));
    std::vector<std::future<void>> jobs;
    for (int dz = -half; dz <= half; dz += 2)
        jobs.push_back(std::async(std::launch::async, [&, dz] {
            for (int dx = -half; dx <= half; dx += 2) {
                const i64 cx = ccx + dx * 4, cz = ccz + dz * 4;
                const float surface = gen.surfaceAt((cx + 0.5) * CHUNK_SIZE, (cz + 0.5) * CHUNK_SIZE).height;
                const i64 top = i64(std::floor(surface / CHUNK_SIZE)) - 2;
                const i64 bottom = i64(std::floor((surface - maxDepth / vs) / CHUNK_SIZE));
                for (i64 cy = top; cy > bottom; cy -= 2) {
                    auto r = gen.generate(0, {cx, cy, cz});
                    if (!r.chunk) continue;
                    int air = 0, bestScore = 0; dvec3 pos;
                    for (int z = 1; z < CHUNK_SIZE - 1; ++z)
                        for (int y = 1; y < CHUNK_SIZE - 1; ++y)
                            for (int x = 1; x < CHUNK_SIZE - 1; ++x) {
                                if (r.chunk->get(x, y, z) != AIR) continue;
                                ++air;
                                const MaterialId below = r.chunk->get(x, y - 1, z);
                                if (below == AIR || !mats.isSolid(below)) continue;
                                int head = 0;
                                while (y + head < CHUNK_SIZE && r.chunk->get(x, y + head, z) == AIR) ++head;
                                const int score = head * 4 - std::abs(x - 16) - std::abs(z - 16);
                                if (head >= 22 && score > bestScore) { bestScore = score; pos = dvec3(cx * CHUNK_SIZE + x + 0.5, cy * CHUNK_SIZE + y, cz * CHUNK_SIZE + z + 0.5); }
                            }
                    if (!bestScore || air < 3000) continue;
                    const int b = gen.undergroundBiomeAt(pos + dvec3(0, -2, 0)), l = gen.caveLayerAt(pos);
                    if (b < 0 || l < 0) continue;
                    std::lock_guard lock(m);
                    Best& e = best[{l, b}];
                    if (air > e.air) e = {bestScore, air, pos, float((surface - pos.y) * vs)};
                }
            }
        }));
    for (auto& j : jobs) j.get();
    // Most open view from eye height: yaw (0 = -z, 90 = +x) with the longest free ray, up to 40 m.
    std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> cache;
    auto solid = [&](dvec3 p) {
        const i64vec3 v(i64(std::floor(p.x)), i64(std::floor(p.y)), i64(std::floor(p.z)));
        const i64vec3 c(v.x >> 5, v.y >> 5, v.z >> 5);
        auto it = cache.find({c.x, c.y, c.z});
        if (it == cache.end()) it = cache.emplace(std::tuple{c.x, c.y, c.z}, gen.generate(0, c)).first;
        const auto& r = it->second;
        const MaterialId mat = r.chunk ? r.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : r.uniform;
        return mat != AIR && mats.isSolid(mat);
    };
    for (auto& [k, e] : best) {
        int bestYaw = 0; double bestLen = -1;
        for (int yaw = 0; yaw < 360; yaw += 15) {
            const double a = yaw * 3.14159265 / 180.0;
            const dvec3 d(std::sin(a), -0.1, -std::cos(a));
            double len = 0;
            for (; len < 400; len += 2) if (solid(e.pos + dvec3(0, 16, 0) + d * len)) break;
            if (len > bestLen) { bestLen = len; bestYaw = yaw; }
        }
        printf("%-14s %-16s air=%5d depth=%5.0f m  view=%3.0f m  --pos %.2f,%.2f,%.2f --look %d,-6\n", gen.caveLayers()[k.first].name.c_str(),
               gen.undergroundBiomeInfo(k.second).name.c_str(), e.air, e.depth, bestLen * vs, e.pos.x * vs, e.pos.y * vs, e.pos.z * vs, bestYaw);
    }
}
