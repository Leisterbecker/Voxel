// Profile across a seamount (D-U16): planet elevation, mean and max of a 25-km ring, soft count of higher ring points, real ground.
// atline x z (m): 1-km steps along x, ±25 km. Build like canyonmap.cpp.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static float sm(float a, float b, float x) { float t = std::clamp((x - a) / (b - a), 0.f, 1.f); return t * t * (3 - 2 * t); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const PlanetMap& pm = *gen.planet();
    const double z = atof(argv[2]);
    for (double x = atof(argv[1]) - 25000; x <= atof(argv[1]) + 25000; x += 1000) {
        const dvec2 p = gen.planetPosition(x / vs, z / vs);
        const float e = pm.elevationAt(p.x, p.y);
        float above = 0, mean = 0, mx = -1e9;
        for (int i = 0; i < 12; ++i) { const float v = pm.elevationAt(p.x + 25000 * std::cos(i * 0.5236), p.y + 25000 * std::sin(i * 0.5236)); above += sm(-150, 150, v - e); mean += v / 12; mx = std::max(mx, v); }
        const auto s = gen.surfaceAt(x / vs, z / vs);
        printf("x %.0f e %.0f mean %.0f max %.0f rise %.0f above %.2f ground %.1f\n", x, e, mean, mx, e - mean, above, s.height * vs);
    }
}
