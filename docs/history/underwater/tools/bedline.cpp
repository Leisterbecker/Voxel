// bedline x z dx dz n [step]: n columns from (x, z) in m along (dx, dz), `step` m apart (default 0.1): bed height (m),
// sea character, channel zone (D-U34). Shows whether ripples and channels have a clean shape (no column noise).
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/bedline.cpp /tmp/tools/bedline
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 6) { fprintf(stderr, "bedline x z dx dz n [step]\n"); return 1; }
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 1, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double x0 = atof(argv[1]), z0 = atof(argv[2]);
    double dx = atof(argv[3]), dz = atof(argv[4]);
    const double len = std::sqrt(dx * dx + dz * dz); dx /= len, dz /= len;
    const int n = atoi(argv[5]);
    const double step = argc > 6 ? atof(argv[6]) : 0.1;
    for (int i = 0; i < n; ++i) {
        const double x = x0 + i * step * dx, z = z0 + i * step * dz;
        const auto s = gen.surfaceAt(x / vs, z / vs);
        const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, gen.seaLevelVoxels() - s.height);
        printf("%8.1f %8.1f h %7.2f %s\n", x, z, s.height * vs, c >= 0 ? gen.seaCharacterLabel(c).c_str() : "-");
    }
}
