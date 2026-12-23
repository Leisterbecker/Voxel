// Build like uwhash.cpp; run from the repo root.
// Sea spots east of the start: per sea character the first spot with a depth window, scanning along z lines.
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
    const float dMin = atof(argv[1]), dMax = atof(argv[2]);
    std::map<int, int> n;
    for (double z = -4000; z <= 4000; z += 40) for (double x = 8000; x <= 12000; x += 4) {
        auto s = gen.surfaceAt(x / vs, z / vs);
        const float d = (gen.seaLevelVoxels() - s.height) * vs;
        if (d < dMin || d > dMax) continue;
        const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, d / vs);
        if (n[c]++ >= 2) continue;
        printf("char %d spot %.1f %.1f depth %.1f\n", c, x, z, d);
        x += 400;
    }
}
