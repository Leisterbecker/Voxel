#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), mats, st, vs, 6);
    auto ss = gen.springsNear(dvec3(atof(argv[1]) / vs, 0, atof(argv[2]) / vs), atof(argv[3]) / vs);
    for (auto& s : ss) {
        auto si = gen.surfaceAt(s.center.x, s.center.z);
        printf("spring %.1f %.1f %.1f r %.1f depth %.1f biome %s\n", s.center.x * vs, s.center.y * vs, s.center.z * vs, s.radius * vs, s.depth * vs, gen.biomeName(si.biome).c_str());
    }
    printf("total %zu\n", ss.size());
}
