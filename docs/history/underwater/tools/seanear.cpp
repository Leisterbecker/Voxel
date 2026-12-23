// Sea spots around a world position (meters): per sea character up to 3 spots with a depth window, and the share of
// the scanned sea in the window. Args: x z radius dMin dMax [step]. Build like uwhash.cpp; run from the repo root.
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
    const double cx = atof(argv[1]), cz = atof(argv[2]), r = atof(argv[3]);
    const float dMin = atof(argv[4]), dMax = atof(argv[5]);
    const double step = argc > 6 ? atof(argv[6]) : 50.0;
    std::map<int, int> n, all;
    int sea = 0, win = 0, land = 0;
    for (double z = cz - r; z <= cz + r; z += step) for (double x = cx - r; x <= cx + r; x += step) {
        auto s = gen.surfaceAt(x / vs, z / vs);
        const float d = (gen.seaLevelVoxels() - s.height) * vs;
        if (d <= 0) { ++land; continue; }
        ++sea;
        if (d < dMin || d > dMax) continue;
        ++win;
        const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, d / vs);
        ++all[c];
        if (n[c]++ >= 3) continue;
        printf("char %d spot %.1f %.1f depth %.1f\n", c, x, z, d);
    }
    printf("land %d sea %d in window %d\n", land, sea, win);
    for (auto [c, k] : all) printf("  char %d: %d\n", c, k);
}
