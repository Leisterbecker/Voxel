// chunkhash : hash of generated chunks at fixed places on all levels. Same output = same world. Used with
// planet.enabled = false to show that changes to the planet world leave the old world untouched (run it from a folder
// with its own assets/, once per source tree).
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <future>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main() {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const dvec2 places[] = {{0, 0}, {-531, -387}, {3000, 1200}, {-5200, 8100}, {12000, -9000}, {-20000, -3000}};
    std::vector<std::future<u64>> jobs;
    for (const dvec2 p : places)
        for (int level = 0; level < 6; ++level)
            jobs.push_back(std::async([&gen, p, level] {
                u64 h = 1469598103934665603ull;
                const i64 cx = i64(p.x * 10) >> (5 + level), cz = i64(p.y * 10) >> (5 + level), cy = i64(gen.surfaceAt(p.x * 10, p.y * 10).height) >> (5 + level);
                for (int z = -2; z < 2; ++z) for (int x = -2; x < 2; ++x) for (int y = -3; y < 2; ++y) {
                    const auto c = gen.generate(level, i64vec3(cx + x, cy + y, cz + z));
                    for (int k = 0; k < 32; ++k) for (int j = 0; j < 32; ++j) for (int i = 0; i < 32; ++i) h = (h ^ (c.chunk ? c.chunk->get(i, j, k) : c.uniform)) * 1099511628211ull;
                }
                return h;
            }));
    int n = 0;
    for (auto& j : jobs) printf("%d.%d %016llx\n", n / 6, n % 6, (unsigned long long)j.get()), ++n;
}
