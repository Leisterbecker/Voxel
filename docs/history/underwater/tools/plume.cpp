// plume x0 z0 sizeM stepM: ASCII depth map of estuary plumes (D-U25): 1/4/7/B/D = brackish sea with ground < 2/5/8/12/more m,
// . other sea, # land, ~ water above the ground on land.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/plume.cpp /tmp/tools/plume
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double x0 = atof(argv[1]), z0 = atof(argv[2]), size = atof(argv[3]), step = atof(argv[4]);
    for (double z = z0 - size / 2; z <= z0 + size / 2; z += step) {
        for (double x = x0 - size / 2; x <= x0 + size / 2; x += step) {
            const auto s = gen.surfaceAt(x / vs, z / vs);
            const float depth = (gen.seaLevelVoxels() - s.height) * vs;
            if (depth <= 0) { putchar(s.water > s.height + 1 ? '~' : '#'); continue; }
            const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, depth / vs);
            if (c >= 0 && gen.seaCharacterLabel(c).rfind("Brack", 0) == 0) putchar(depth < 2 ? '1' : depth < 5 ? '4' : depth < 8 ? '7' : depth < 12 ? 'B' : 'D');
            else putchar('.');
        }
        printf("  z=%.0f\n", z);
    }
}
