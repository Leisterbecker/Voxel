// nearest cx cz maxKm : nearest core (weight 1, >= 1.5 km inside) of every landscape type
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cmath>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f; const int levels = 6;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    const double cx = atof(argv[1]), cz = atof(argv[2]), R = atof(argv[3]) * 1000;
    const LandscapeMap* lm = gen.landscapes();
    std::vector<bool> found(lm->typeCount());
    for (double d = 0; d <= R; d += 250)
        for (int k = 0, n = std::max(1, (int)(d * 6.283 / 250)); k < n; ++k) {
            const double a = k * 6.283 / n, x = cx + std::cos(a) * d, z = cz + std::sin(a) * d;
            LandMix m = gen.landscapeAt(x / vs, z / vs);
            if (m.n != 1 || found[m.type[0]]) continue;
            bool core = true;
            for (int q = 0; q < 8 && core; ++q) { LandMix o = gen.landscapeAt((x + 1500 * std::cos(q * 0.785)) / vs, (z + 1500 * std::sin(q * 0.785)) / vs); core = o.n == 1 && o.type[0] == m.type[0]; }
            if (!core) continue;
            found[m.type[0]] = true;
            printf("%-18s %8.0f %8.0f  (%.1f km)\n", lm->type(m.type[0]).name.c_str(), x, z, d / 1000);
        }
}
