// Seamount scan (D-U15) on the planet map: 4-km cells under the sea that stand above every point of a ring (km, default 20)
// around them; prints a histogram and peaks far from coasts with the real ground there.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/smscan.cpp /tmp/tools/smscan
// Run from the repo root: [WARM=1|COLD=1] smscan [ringKm]   (WARM: seas above 23 °C; COLD: below 18 °C, > 30 km off, shallow peaks)
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <map>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const PlanetMap& pm = *gen.planet();
    const double R = (argc > 1 ? atof(argv[1]) : 20.0) * 1000.0;
    const dvec2 o = gen.planetPosition(0, 0);
    std::map<int, int> hist; int n = 0; double bx = 0, bz = 0, best = 0;
    for (double z = 0; z < 5.0e6; z += 4000) for (double x = 0; x < 5.0e6; x += 4000) {
        const float e = pm.elevationAt(x, z);
        if (e > -300) continue;
        float ring = -1e9f; for (int a = 0; a < 12; ++a) ring = std::max(ring, pm.elevationAt(x + R * std::cos(a * 0.5236), z + R * std::sin(a * 0.5236)));
        const float rise = e - ring;
        if (rise < 300) continue;
        ++n; hist[int(rise / 500) * 500]++;
        if (rise > best && e < -800) { best = rise; bx = x; bz = z; }
        if (rise > 500 && e < -300 && pm.coastDistanceKm(x, z) > 15 && (getenv("WARM") ? gen.seaTemperature((x - o.x) / vs, ((z - o.y) * 0.1 / (gen.planetPosition(0, 1) - o).y) / vs) > 23.0f : getenv("COLD") ? (pm.coastDistanceKm(x, z) > 30 && gen.seaTemperature((x - o.x) / vs, ((z - o.y) * 0.1 / (gen.planetPosition(0, 1) - o).y) / vs) < 18.0f && e > -1600) : (n % 5) == 0)) {
            const dvec2 d = gen.planetPosition(0, 1) - o; const double wx = x - o.x, wz = (z - o.y) * 0.1 / d.y;
            const auto s = gen.surfaceAt(wx / vs, wz / vs);
            printf("  peak %.0f m rise %.0f at world %.0f %.0f: ground %.0f, coast %.0f km\n", e, rise, wx, wz, s.height * vs, pm.coastDistanceKm(x, z));
        }
    }
    printf("cells (4 km) under -300 m rising >300 m above the %g km ring: %d\n", R / 1000, n);
    for (auto& [k, v] : hist) printf("  rise %d+: %d\n", k, v);
    const dvec2 dd = gen.planetPosition(0, 1) - o; bz = o.y + (bz - o.y) / dd.y;
    printf("best below -800: rise %.0f at world %.0f %.0f (planet elev %.0f)\n", best, bx - o.x, bz - o.y, pm.elevationAt(bx, bz));
}
