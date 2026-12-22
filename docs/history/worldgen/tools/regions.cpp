// regions out.ppm cx cz radiusKm px : landscape types around (cx, cz) (m), one pixel = 2*radius/px
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <map>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f; const int levels = 6;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    const double cx = atof(argv[2]), cz = atof(argv[3]), R = atof(argv[4]) * 1000; const int px = atoi(argv[5]);
    const LandscapeMap* lm = gen.landscapes();
    FILE* f = fopen(argv[1], "wb"); fprintf(f, "P6 %d %d 255\n", px, px);
    std::vector<LandMix> row(px), prev(px);
    std::map<int, double> share;
    for (int j = 0; j < px; ++j) {
        for (int i = 0; i < px; ++i) {
            const double x = cx - R + (i + 0.5) * 2 * R / px, z = cz - R + (j + 0.5) * 2 * R / px;
            LandMix m = gen.landscapeAt(x / vs, z / vs); row[i] = m;
            const dvec2 p = gen.planetPosition(x / vs, z / vs);
            const float e = gen.planet()->elevationAt(p.x, p.y);
            vec3 c(0);
            for (int k = 0; k < m.n; ++k) c += m.w[k] * lm->type(m.type[k]).mapColor, share[m.type[k]] += m.w[k];
            if (e < 0) c = vec3(0.15f, 0.3f, 0.6f);
            bool border = (i > 0 && row[i-1].region != m.region && row[i-1].type[0] != m.type[0]) || (j > 0 && prev[i].region != m.region && prev[i].type[0] != m.type[0]);
            if (border) c *= 0.4f;
            unsigned char rgb[3] = {(unsigned char)(c.r * 255), (unsigned char)(c.g * 255), (unsigned char)(c.b * 255)};
            fwrite(rgb, 1, 3, f);
        }
        prev = row;
    }
    fclose(f);
    for (auto& [t, s] : share) printf("%-20s %5.1f %%\n", lm->type(t).name.c_str(), 100.0 * s / px / px);
}
