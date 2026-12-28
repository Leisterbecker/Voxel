// volcfind [km] [stepM]: shelf spots of the volcanic ground (D-U32) within km of the start, nearest first: scans planet cells
// over basalt by the coast, then samples the sea floor there for the character "Vulkangrund". Also counts its share of
// the scanned shelf and the time per seaCharacter call.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/volcfind.cpp /tmp/tools/volcfind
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
    int shown = 0, total = 0, volc = 0;
    double ms = 0;
    for (const Hit& c : cand) {
        if (shown >= 8) break;
        int here = 0;
        double bx = 0, bz = 0, bd = 0;
        for (double dz = -1500; dz <= 1500; dz += 100)
            for (double dx = -1500; dx <= 1500; dx += 100) {
                const double x = c.x + dx, z = c.z + dz;
                const auto s = gen.surfaceAt(x / vs, z / vs);
                const float depth = gen.seaLevelVoxels() - s.height;
                if (depth < 2 / vs || s.water > gen.seaLevelVoxels() + 1) continue;
                ++total;
                const auto t0 = std::chrono::steady_clock::now();
                const int ch = gen.seaCharacter(x / vs, z / vs, 0.0f, depth);
                ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
                if (ch >= 0 && gen.seaCharacterLabel(ch) == "Vulkangrund") {
                    ++volc, ++here;
                    if (depth * vs > 6 && depth * vs < 25 && bd == 0) bx = x, bz = z, bd = depth * vs;
                }
            }
        if (here) {
            printf("cell %.0f %.0f (%.0f km): %d volcanic samples", c.x, c.z, c.d / 1000, here);
            if (bd > 0) printf(", spot %.0f %.0f bed %.1f m", bx, bz, bd);
            printf("\n");
            ++shown;
        }
    }
    printf("volcanic ground %d of %d sea samples (%.0f %%), %.3f ms per seaCharacter\n", volc, total, total ? 100.0 * volc / total : 0.0, total ? ms / total : 0.0);
}
