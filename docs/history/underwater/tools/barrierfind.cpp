// barrierfind x0 z0 sizeKm stepM (D-U16): places 2-9 km off a warm coast where a barrier reef crest lies within 3 m of the surface
// (compared with a world without reefs). Build like canyonmap.cpp.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    auto uwOff = L("underwater.json"); uwOff["sea"]["reefs"]["enabled"] = false;
    WorldGenerator off(L("worldgen.json"), L("biomes.json"), L("caves.json"), uwOff, mats, st, vs, 6);
    const double x0 = atof(argv[1]), z0 = atof(argv[2]), size = atof(argv[3]) * 1000, step = atof(argv[4]);
    int n = 0;
    for (double z = z0 - size / 2; z <= z0 + size / 2 && n < 10; z += step)
        for (double x = x0 - size / 2; x <= x0 + size / 2 && n < 10; x += step) {
            const dvec2 p = gen.planetPosition(x / vs, z / vs);
            const float D = gen.planet()->coastDistanceKm(p.x, p.y);
            if (D < 2.0f || D > 9.5f || gen.seaTemperature(x / vs, z / vs) < 23.0f) continue;
            const auto s = gen.surfaceAt(x / vs, z / vs);
            const float depth = (gen.seaLevelVoxels() - s.height) * vs;
            const float raw = (off.seaLevelVoxels() - off.surfaceAt(x / vs, z / vs).height) * vs;
            if (depth > 0.5f && depth < 3.0f && raw > depth + 5.0f) { printf("%.0f %.0f depth %.1f (without reef %.1f) coast %.1f km\n", x, z, depth, raw, D); ++n; }
        }
    printf("found %d\n", n);
}
