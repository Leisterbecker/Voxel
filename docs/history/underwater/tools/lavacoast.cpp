// lavacoast [km] [stepM]: basalt coasts with young lava on the land (D-U35), nearest first: scans planet cells over basalt by the
// coast (as volcfind.cpp), samples a 3-km box every 100 m and prints cells whose land is at least 10 % young-lava biomes
// (name with "lava", not lava_old), with the volcanic sea there. Up to 8.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/lavacoast.cpp /tmp/tools/lavacoast
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Planet.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    const double km = argc > 1 ? atof(argv[1]) : 800, step = argc > 2 ? atof(argv[2]) : 4000;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    int basalt = -1;
    for (int i = 0; i < gen.rocks()->typeCount(); ++i) if (gen.rocks()->type(i).name == "basalt") basalt = i;
    struct Hit { double x, z, d; };
    std::vector<Hit> cand;
    for (double z = -km * 1000; z <= km * 1000; z += step)
        for (double x = -km * 1000; x <= km * 1000; x += step) {
            const dvec2 p = gen.planetPosition(x / vs, z / vs);
            const float e = gen.planet()->elevationAt(p.x, p.y);
            if (e > -5 || e < -200 || gen.planet()->coastDistanceKm(p.x, p.y) > 15) continue;
            if (gen.rockTypeAt(x / vs, z / vs) != basalt) continue;
            cand.push_back({x, z, std::sqrt(x * x + z * z)});
        }
    std::sort(cand.begin(), cand.end(), [](const Hit& a, const Hit& b) { return a.d < b.d; });
    printf("%zu basalt shelf cells within %.0f km\n", cand.size(), km);
    int shown = 0;
    for (const Hit& c : cand) {
        if (shown >= 8) break;
        int land = 0, young = 0, volc = 0;
        for (double dz = -1500; dz <= 1500; dz += 100)
            for (double dx = -1500; dx <= 1500; dx += 100) {
                const double x = c.x + dx, z = c.z + dz;
                const auto s = gen.surfaceAt(x / vs, z / vs);
                if (s.height >= gen.seaLevelVoxels()) {
                    ++land;
                    const std::string& n = gen.biomeName(s.biome);
                    if (n.find("lava") != std::string::npos && n != "lava_old") ++young;
                    continue;
                }
                const int ch = gen.seaCharacter(x / vs, z / vs, 0.0f, gen.seaLevelVoxels() - s.height);
                if (ch >= 0 && gen.seaCharacterLabel(ch) == "Vulkangrund") ++volc;
            }
        if (land > 50 && young * 10 >= land && volc > 50) {
            printf("cell %.0f %.0f (%.0f km): land %d, young lava %.0f %%, volcanic sea %d\n", c.x, c.z, c.d / 1000, land, 100.0 * young / land, volc);
            ++shown;
        }
    }
}
