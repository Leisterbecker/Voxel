// ventfind x z radiusM: gas vents of the methane seeps (D-U31) around a point, as rendering reads them (seepVentsNear),
// with depth and character of the floor at each vent.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/ventfind.cpp /tmp/tools/ventfind
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 4) { printf("ventfind x z radiusM\n"); return 1; }
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double x = atof(argv[1]) / vs, z = atof(argv[2]) / vs, r = atof(argv[3]) / vs;
    std::vector<WorldGenerator::SeepVent> v;
    const auto t0 = std::chrono::steady_clock::now();
    gen.seepVentsNear(dvec2(x, z), r, v); // first call builds the hydrology tiles around
    const double first = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    v.clear();
    const auto t1 = std::chrono::steady_clock::now();
    gen.seepVentsNear(dvec2(x + 3.0 / vs, z), r, v);
    v.clear();
    gen.seepVentsNear(dvec2(x, z), r, v);
    const double ms = 0.5 * std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    printf("first call %.0f ms (tiles)\n", first);
    printf("%zu vents within %.0f m (%.1f ms)\n", v.size(), r * vs, ms);
    for (const auto& s : v) {
        const int c = gen.seaCharacter(s.at.x, s.at.z, 0.0f, gen.seaLevelVoxels() - static_cast<float>(s.at.y));
        printf("  %.1f %.1f bed %.1f m  %.1f/s  %s\n", s.at.x * vs, s.at.z * vs, s.at.y * vs, s.rate, c >= 0 ? gen.seaCharacterLabel(c).c_str() : "-");
    }
    return 0;
}
