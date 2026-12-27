// estuarytime x z sizeM: seaCharacter over a grid of sea columns with and without river mouths (D-U23), the second
// generator reads sea.estuaries.enabled = false. Reports microseconds per call and how many columns turned brackish.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/estuarytime.cpp /tmp/tools/estuarytime
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 4) return 1;
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    auto uw = L("underwater.json");
    WorldGenerator on(L("worldgen.json"), L("biomes.json"), L("caves.json"), uw, mats, st, vs, 6);
    uw["sea"]["estuaries"]["enabled"] = false;
    WorldGenerator off(L("worldgen.json"), L("biomes.json"), L("caves.json"), uw, mats, st, vs, 6);
    const double x0 = atof(argv[1]), z0 = atof(argv[2]), size = atof(argv[3]);
    struct P { double x, z; float d; };
    std::vector<P> pts;
    for (double z = z0 - size / 2; z < z0 + size / 2; z += 4)
        for (double x = x0 - size / 2; x < x0 + size / 2; x += 4) {
            const auto s = on.surfaceAt(x / vs, z / vs); // also warms the hydrology tiles for both
            off.surfaceAt(x / vs, z / vs);
            const float d = on.seaLevelVoxels() - s.height;
            if (d > 0) pts.push_back({x / vs, z / vs, d});
        }
    for (int pass = 0; pass < 2; ++pass) {
        const WorldGenerator& g = pass ? off : on;
        int brack = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (int rep = 0; rep < 5; ++rep)
            for (const P& p : pts) brack += g.seaCharacterLabel(g.seaCharacter(p.x, p.z, 0.0f, p.d)).rfind("Brack", 0) == 0;
        const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / (5.0 * pts.size());
        printf("%s: %zu sea columns, %.2f us per seaCharacter, brackish %d\n", pass ? "off" : "on ", pts.size(), us, brack / 5);
    }
}
