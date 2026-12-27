// wallfind x z sizeKm stepM: steep sea bed (slope > 1) between 200 and 1200 m depth in a box (canyon walls, D-U24):
// how many steep columns take which sea character, and the first few that are coral walls (with the yaw that looks
// uphill at the wall, 0 = north, 90 = east).
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/wallfind.cpp /tmp/tools/wallfind
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 5) return 1;
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double x0 = atof(argv[1]), z0 = atof(argv[2]), size = atof(argv[3]) * 1000, step = atof(argv[4]);
    std::map<std::string, int> count;
    int shown = 0;
    for (double z = z0 - size / 2; z <= z0 + size / 2; z += step)
        for (double x = x0 - size / 2; x <= x0 + size / 2; x += step) {
            const float h = gen.surfaceAt(x / vs, z / vs).height;
            const float depth = (gen.seaLevelVoxels() - h) * vs;
            if (depth < 200 || depth > 1200) continue;
            const float hx = gen.surfaceAt((x + 2) / vs, z / vs).height, hz = gen.surfaceAt(x / vs, (z + 2) / vs).height;
            const float slope = std::hypot(hx - h, hz - h) * vs / 2.0f;
            if (slope < 1.0f) continue;
            const std::string c = gen.seaCharacterLabel(gen.seaCharacter(x / vs, z / vs, slope, depth / vs));
            ++count[c];
            if (c.find("Kaltwasser") != std::string::npos && shown < 8)
                printf("%.0f %.0f depth %.0f slope %.1f look-uphill yaw %.0f %s\n", x, z, depth, slope, std::fmod(std::atan2(hx - h, -(hz - h)) * 57.2958 + 360.0, 360.0), c.c_str()), ++shown;
        }
    for (auto& [c, n] : count) printf("%6d  %s\n", n, c.c_str());
}
