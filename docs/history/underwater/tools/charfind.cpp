// charfind label x0 z0 sizeKm stepM: grid search for a sea or lake character (label as in underwater.json), up to 12 hits.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/charfind.cpp /tmp/tools/charfind
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const std::string want = argv[1];
    const double x0 = atof(argv[2]), z0 = atof(argv[3]), size = atof(argv[4]) * 1000, step = atof(argv[5]);
    int found = 0;
    for (double z = z0 - size / 2; z <= z0 + size / 2 && found < 12; z += step)
        for (double x = x0 - size / 2; x <= x0 + size / 2 && found < 12; x += step) {
            const auto s = gen.surfaceAt(x / vs, z / vs);
            const float depth = gen.seaLevelVoxels() - s.height;
            if (s.water > s.height + 10 && s.water > gen.seaLevelVoxels() + 10) { // lake (or river) above sea level
                const int lc = gen.lakeCharacter(x / vs, z / vs, s.water, s.biome);
                if (lc >= 0 && gen.lakeCharacterLabel(lc) == want) {
                    printf("%.0f %.0f lake ground %.1f water %.1f\n", x, z, s.height * vs, s.water * vs);
                    ++found;
                }
                continue;
            }
            if (depth <= 0) continue;
            float inside = 0;
            const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, depth, &inside);
            if (c >= 0 && gen.seaCharacterLabel(c) == want && inside > 0.9f) {
                printf("%.0f %.0f depth %.1f temp %.1f inside %.2f\n", x, z, depth * vs, gen.seaTemperature(x / vs, z / vs), inside);
                ++found;
            }
        }
    printf("found %d\n", found);
}
