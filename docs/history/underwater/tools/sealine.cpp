// Depth profile along a line (world meters): x0 z0 x1 z1 step. Prints distance, depth below sea level (negative =
// land) and sea character. Build like uwhash.cpp; run from the repo root.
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
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double x0 = atof(argv[1]), z0 = atof(argv[2]), x1 = atof(argv[3]), z1 = atof(argv[4]), step = atof(argv[5]);
    const double len = std::hypot(x1 - x0, z1 - z0);
    printf("sea temperature %.1f C\n", gen.seaTemperature(x0 / vs, z0 / vs));
    for (double t = 0; t <= len; t += step) {
        const double x = x0 + (x1 - x0) * t / len, z = z0 + (z1 - z0) * t / len;
        auto s = gen.surfaceAt(x / vs, z / vs);
        const float d = (gen.seaLevelVoxels() - s.height) * vs;
        const int c = d > 0 ? gen.seaCharacter(x / vs, z / vs, 0.0f, d / vs) : -1;
        printf("%7.1f  %8.1f %8.1f  depth %6.2f  %s\n", t, x, z, d, c >= 0 ? gen.seaCharacterLabel(c).c_str() : "-");
    }
}
