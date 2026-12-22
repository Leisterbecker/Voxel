// places x z radius [kind,...]: POIs of the given kinds near a point, with biome and ground heights around (pad check)
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <cstring>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f; const int levels = 6;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    const double x = atof(argv[1]), z = atof(argv[2]), r = atof(argv[3]);
    const char* kinds = argc > 4 ? argv[4] : "";
    int n = 0;
    for (auto& p : gen.pointsOfInterest(dvec3(x / vs, 0, z / vs), r / vs)) {
        if (*kinds && !strstr(kinds, p.kind.c_str())) continue;
        const double px = p.position.x, pz = p.position.z;
        auto s = gen.surfaceAt(px, pz);
        auto si = gen.siteAt(px, pz);
        printf("%-14s %8.1f %6.1f %8.1f  biome=%-12s ground=%.1f age=%.2f moist=%.2f wd=%.0f ring:", p.kind.c_str(), px * vs, p.position.y * vs, pz * vs,
               gen.biomeName(s.biome).c_str(), s.height * vs, si.age, si.moisture, si.waterDist);
        for (double rr : {5.0, 9.0, 14.0}) {
            float lo = 1e9, hi = -1e9;
            for (int k = 0; k < 8; ++k) {
                auto q = gen.surfaceAt(px + std::cos(k * 0.785) * rr / vs, pz + std::sin(k * 0.785) * rr / vs);
                lo = std::min(lo, q.height); hi = std::max(hi, q.height);
            }
            printf(" r%.0f[%.1f..%.1f]", rr, lo * vs, hi * vs);
        }
        printf("\n");
        if (++n > 40) break;
    }
}
