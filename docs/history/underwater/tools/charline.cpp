// charline x z: 80 columns along x (1 m apart) at z: bed height, sea character, how far inside it, the two strongest rocks (D-U32, D-U33).
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/charline.cpp /tmp/tools/charline
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 1, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double x0 = atof(argv[1]), z = atof(argv[2]);
    for (int i = 0; i < 80; ++i) {
        const double x = x0 + i * 1.0;
        const auto s = gen.surfaceAt(x / vs, z / vs);
        float in = 0;
        const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, gen.seaLevelVoxels() - s.height, &in);
        const auto rm = gen.rockMix(x / vs, z / vs);
        printf("%.1f h %.2f %s in %.2f rock %d %.2f %d %.2f\n", x, s.height * vs, gen.seaCharacterLabel(c).c_str(), in, rm.type[0], rm.w[0], rm.type[1], rm.w[1]);
    }
}
