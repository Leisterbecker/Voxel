// rocks out.ppm cx cz radiusKm px : rock provinces (D-G32) around (cx, cz) (m) with planet height as shade; prints the
// share of each rock and the nearest core positions per planet height band
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Planet.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <cstdio>
#include <map>
#include <nlohmann/json.hpp>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, 6);
    const double cx = atof(argv[2]), cz = atof(argv[3]), R = atof(argv[4]) * 1000; const int px = atoi(argv[5]);
    const LandscapeMap* rm = gen.rocks();
    FILE* f = fopen(argv[1], "wb"); fprintf(f, "P6 %d %d 255\n", px, px);
    std::map<int, double> share; double land = 0;
    struct Best { double d = 1e30, x = 0, z = 0; float e = 0; };
    std::map<std::pair<int, int>, Best> best;
    for (int j = 0; j < px; ++j)
        for (int i = 0; i < px; ++i) {
            const double x = cx - R + (i + 0.5) * 2 * R / px, z = cz - R + (j + 0.5) * 2 * R / px;
            const LandMix m = gen.rockMix(x / vs, z / vs);
            const dvec2 p = gen.planetPosition(x / vs, z / vs);
            const float e = gen.planet()->elevationAt(p.x, p.y);
            vec3 c(0);
            for (int k = 0; k < m.n; ++k) c += m.w[k] * rm->type(m.type[k]).mapColor;
            c *= 0.55f + std::min(e, 3000.0f) / 3000.0f * 0.45f;
            if (e < 0) c = vec3(0.15f, 0.3f, 0.6f);
            unsigned char rgb[3] = {(unsigned char)(c.r * 255), (unsigned char)(c.g * 255), (unsigned char)(c.b * 255)};
            fwrite(rgb, 1, 3, f);
            if (e >= 0) {
                land += 1; for (int k = 0; k < m.n; ++k) share[m.type[k]] += m.w[k];
                const int band = e < 350 ? 0 : e < 900 ? 1 : e < 1800 ? 2 : 3;
                const double d = std::hypot(x, z);
                Best& b = best[{m.type[0], band}];
                if (m.n != 1 || d >= b.d) continue;
                bool core = true; // the same rock 4 km around
                for (int k = 0; k < 4 && core; ++k) {
                    const LandMix q = gen.rockMix((x + (k == 0 ? 4000 : k == 1 ? -4000 : 0)) / vs, (z + (k == 2 ? 4000 : k == 3 ? -4000 : 0)) / vs);
                    core = q.n && q.type[0] == m.type[0];
                }
                if (core) b = {d, x, z, e};
            }
        }
    fclose(f);
    for (auto& [t, s] : share) {
        printf("%-10s %5.1f %%", rm->type(t).name.c_str(), 100.0 * s / land);
        for (int b = 0; b < 4; ++b) if (auto it = best.find({t, b}); it != best.end() && it->second.d < 1e29)
            printf("  | %.0f,%.0f (%.0f m, %.0f km)", it->second.x, it->second.z, it->second.e, it->second.d / 1000);
        printf("\n");
    }
}
