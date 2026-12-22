// Ground height ring around a point: probe x z [radius...]
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdlib>
#include <cstdio>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    nlohmann::json settings = loadAsset("settings.json");
    const float vs = 0.1f; const int levels = 6;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    const double x = atof(argv[1]), z = atof(argv[2]);
    auto s0 = gen.surfaceAt(x / vs, z / vs);
    printf("center h=%.1f biome=%s\n", s0.height * vs, gen.biomeName(s0.biome).c_str());
    for (int i = 3; i < argc; ++i) {
        const double r = atof(argv[i]);
        printf("r=%5.0f:", r);
        for (int k = 0; k < 8; ++k) { // 0 = north (-z), clockwise
            const double a = k * M_PI / 4;
            auto s = gen.surfaceAt((x + std::sin(a) * r) / vs, (z - std::cos(a) * r) / vs);
            printf(" %s%.0f", k == 0 ? "N" : k == 2 ? "E" : k == 4 ? "S" : k == 6 ? "W" : "", s.height * vs);
        }
        printf("\n");
    }
    for (auto& p : gen.pointsOfInterest(dvec3(x / vs, 0, z / vs), (getenv("POIR") ? atof(getenv("POIR")) : 150.0) / vs))
        printf("poi %s at %.1f %.1f %.1f\n", p.kind.c_str(), p.position.x * vs, p.position.y * vs, p.position.z * vs);
}
