// Timing: surfaceAt over a grid with and without reefs (after warming the hydrology tiles).
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    auto uwOff = L("underwater.json"); uwOff["sea"]["reefs"]["enabled"] = false;
    auto uwOn = L("underwater.json"); uwOn["sea"]["reefs"]["barrier"]["share"] = 1.5; uwOn["sea"]["reefs"]["atolls"]["share"] = 1.5;
    WorldGenerator on(L("worldgen.json"), L("biomes.json"), L("caves.json"), uwOn, mats, st, vs, 6);
    WorldGenerator off(L("worldgen.json"), L("biomes.json"), L("caves.json"), uwOff, mats, st, vs, 6);
    const double cx = atof(argv[1]), cz = atof(argv[2]), size = atof(argv[3]);
    for (auto* g : {&on, &off}) for (double z = cz - size / 2; z < cz + size / 2; z += 100) for (double x = cx - size / 2; x < cx + size / 2; x += 100) g->surfaceAt(x / vs, z / vs);
    for (auto* g : {&on, &off, &on}) {
        const auto t0 = std::chrono::steady_clock::now();
        double sum = 0; int n = 0;
        for (double z = cz - size / 2; z < cz + size / 2; z += 7.3) for (double x = cx - size / 2; x < cx + size / 2; x += 7.3) { sum += g->surfaceAt(x / vs, z / vs).height; ++n; }
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        printf("%s: %d columns, %.2f us/column (sum %.0f)\n", g == &on ? "reefs" : "off", n, ms * 1000 / n, sum);
    }
}
