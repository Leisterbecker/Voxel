#include "core/Paths.hpp"
#include "world/WorldGenerator.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <nlohmann/json.hpp>
using namespace vox;
// Text pictures of the water at a place: from above at height y, and two cuts (# ground, ~ water, " plant, . air).
//   waterslice <sea rise in m> <x> <y> <z> <half width in voxels> <step>     half width 0: list the columns and materials along x
// Build with docs/history/worldgen/tools/build.sh.
int main(int c, char** a) {
    auto load = [](const char* n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); };
    MaterialRegistry mats; mats.loadFromJson(load("materials.json"));
    auto sj = load("structures.json");
    StructureLibrary st; st.load(sj, mats, 1, 0.1f);
    WorldGenerator gen(load("worldgen.json"), load("biomes.json"), load("caves.json"), load("underwater.json"), mats, st, 0.1f, 1);
    gen.setSeaRise(atof(a[1]));
    const int x0 = int(atof(a[2]) * 10), y0 = int(atof(a[3]) * 10), z0 = int(atof(a[4]) * 10), R = atoi(a[5]), s = atoi(a[6]);
    std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> m;
    auto at = [&](i64 x, i64 y, i64 z) { auto k = std::make_tuple(x >> 5, y >> 5, z >> 5); auto i = m.find(k); if (i == m.end()) i = m.emplace(k, gen.generate(0, i64vec3(x >> 5, y >> 5, z >> 5))).first;
        const auto& r = i->second; const MaterialId v = r.chunk ? r.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : r.uniform; return v == AIR ? '.' : mats.isWater(v) ? '~' : mats.isPlant(v) ? '"' : '#'; };
    if (R == 0) { // column list along x
        for (int i = -s; i <= s; ++i) { const auto k = gen.climateAt(x0 + i, z0); printf("%d h %.1f w %.1f kind %d |", i, k.height * 0.1, k.water * 0.1, k.waterKind);
            for (int y = -6; y < 40; y += 1) { at(x0 + i, y0 + y, z0); const auto& r = m[std::make_tuple((x0 + i) >> 5, (y0 + y) >> 5, z0 >> 5)]; const MaterialId v = r.chunk ? r.chunk->get((x0 + i) & 31, (y0 + y) & 31, z0 & 31) : r.uniform; if (y < 3 || y > 28) printf(" %s", v == AIR ? "." : mats.get(v).name.c_str()); }
            puts(""); }
        return 0;
    }
    printf("TOP (x right, z down) at y=%.1f\n", y0 * 0.1);
    for (int j = -R; j <= R; j += s) { for (int i = -R; i <= R; i += s) putchar(at(x0 + i, y0, z0 + j)); putchar('\n'); }
    printf("SIDE along x\n");
    for (int y = 60; y >= -60; y -= 2) { for (int i = -R; i <= R; i += s) putchar(at(x0 + i, y0 + y, z0)); putchar('\n'); }
    printf("SIDE along z\n");
    for (int y = 60; y >= -60; y -= 2) { for (int i = -R; i <= R; i += s) putchar(at(x0, y0 + y, z0 + i)); putchar('\n'); }
}
