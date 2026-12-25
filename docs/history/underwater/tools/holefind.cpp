// holefind x z sizeKm [profile]: blue holes (D-U18) in a square around (x, z) m; with "profile" a cut through the first
// hole (bed depth along +x every 2 m) to check rim, funnel, wall and mound.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/holefind.cpp /tmp/tools/holefind
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <string>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 4) { printf("holefind x z sizeKm [profile]\n"); return 1; }
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double x = atof(argv[1]), z = atof(argv[2]), half = atof(argv[3]) * 500.0;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<WorldGenerator::BlueHole> holes;
    gen.blueHolesNear(dvec2(x / vs, z / vs), half / vs, holes);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    for (const auto& h : holes) {
        const double hx = h.center.x * vs, hz = h.center.z * vs;
        printf("%.0f %.0f  r %.0f m  rim %.1f m  floor %.0f m  temp %.1f  %s\n", hx, hz, h.radius * vs, h.rimDepth * vs, h.floorDepth * vs,
               gen.seaTemperature(h.center.x, h.center.z), gen.seaCharacterLabel(gen.seaCharacter(h.center.x, h.center.z, 0, h.floorDepth)).c_str());
    }
    printf("%zu holes, %.1f s\n", holes.size(), secs);
    if (argc > 4 && !holes.empty()) {
        const auto& h = holes[0];
        for (double d = -1.6 * h.radius * vs; d <= 1.6 * h.radius * vs; d += 2.0) {
            const auto s = gen.surfaceAt(h.center.x + d / vs, h.center.z);
            printf("%7.1f  bed %7.1f m  %s\n", d, (s.height - gen.seaLevelVoxels()) * vs,
                   gen.seaCharacterLabel(gen.seaCharacter(h.center.x + d / vs, h.center.z, 0, gen.seaLevelVoxels() - s.height)).c_str());
        }
    }
}
