// karstscan x z sizeKm stepKm: coastal sea on karst rock (D-U20) – planet elevation below 0, coast within 20 km, the rock
// map's rock there; counts per rock and the first hits per karst rock. No hydrology: seconds.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/karstscan.cpp /tmp/tools/karstscan
#include "core/Paths.hpp"
#include "world/Landscape.hpp"
#include "world/Materials.hpp"
#include "world/Planet.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <cstdio>
#include <cstdlib>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 5) { printf("karstscan x z sizeKm stepKm\n"); return 1; }
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double cx = atof(argv[1]), cz = atof(argv[2]), half = atof(argv[3]) * 500.0, step = atof(argv[4]) * 1000.0;
    std::map<std::string, int> count;
    std::map<std::string, int> shown;
    int none = 0;
    for (double z = cz - half; z <= cz + half; z += step)
        for (double x = cx - half; x <= cx + half; x += step) {
            const dvec2 p = gen.planetPosition(x / vs, z / vs);
            if (gen.planet()->elevationAt(p.x, p.y) >= 0.0f) continue;
            const float coast = gen.planet()->coastDistanceKm(p.x, p.y);
            if (coast > 20.0f) continue;
            const int r = gen.rockTypeAt(x / vs, z / vs);
            if (r < 0) { ++none; continue; }
            const std::string n = gen.rocks()->type(r).name;
            ++count[n];
            if ((n == "limestone" || n == "chalk" || n == "dolomite") && shown[n]++ < 4)
                printf("%s %.0f %.0f coast %.1f km temp %.1f planet %.0f m\n", n.c_str(), x, z, coast, gen.seaTemperature(x / vs, z / vs),
                       gen.planet()->elevationAt(p.x, p.y));
        }
    for (auto& [n, c] : count) printf("%-12s %d\n", n.c_str(), c);
    printf("no rock %d\n", none);
}
