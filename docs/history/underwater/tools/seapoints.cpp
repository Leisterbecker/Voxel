// Checks camera points of the sea scenes (D-U5, D-U6) after terrain changes: per line "name x y z" (meters, feet) of a
// file, the bed height, water depth, sea character and whether the feet are in the water above the bed.
// Args: points.txt. Build like uwhash.cpp; run from the repo root.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <fstream>
#include <sstream>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    std::ifstream f(argv[1]);
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream is(line);
        std::string name; double x, y, z;
        if (!(is >> name >> x >> y >> z)) continue;
        const auto s = gen.surfaceAt(x / vs, z / vs);
        const float ground = s.height * vs, sea = gen.seaLevelVoxels() * vs;
        const int c = ground < sea ? gen.seaCharacter(x / vs, z / vs, 0.0f, (sea - ground) / vs) : -1;
        printf("%-28s Grund %7.1f  Tiefe %6.1f  Fuesse %6.1f  %-18s %s\n", name.c_str(), ground, sea - ground, y,
               c >= 0 ? gen.seaCharacterLabel(c).c_str() : "(Land/See)", y < ground ? "UNTER DEM GRUND" : "");
    }
}
