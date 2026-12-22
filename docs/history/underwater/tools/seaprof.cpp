// Build like uwhash.cpp; run from the repo root.
// Sea profile east of the start: ground, water, biome along lines, plus a depth histogram over a box.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
#include <map>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    for (double z : {-3000.0, 0.0, 700.0, 3000.0}) {
        printf("z=%.0f:", z);
        for (double x = 6000; x <= 24000; x += 500) { auto s = gen.surfaceAt(x / vs, z / vs); printf(" %.0f:%.0f/%s", x / 1000, s.height * vs, gen.biomeName(s.biome).substr(0, 5).c_str()); }
        printf("\n");
    }
    std::map<int, int> h; std::map<std::string, int> bio;
    for (double z = -10000; z <= 10000; z += 250) for (double x = 7000; x <= 30000; x += 250) {
        auto s = gen.surfaceAt(x / vs, z / vs);
        const float d = (gen.seaLevelVoxels() - s.height) * vs;
        if (d <= 0) continue;
        int b = d < 3 ? 3 : d < 10 ? 10 : d < 30 ? 30 : d < 60 ? 60 : d < 120 ? 120 : d < 200 ? 200 : d < 400 ? 400 : 999;
        h[b]++; bio[gen.biomeName(s.biome)]++;
    }
    for (auto& [k, v] : h) printf("<%d m: %d  ", k, v); printf("\n");
    for (auto& [k, v] : bio) printf("%s %d  ", k.c_str(), v); printf("\n");
}
