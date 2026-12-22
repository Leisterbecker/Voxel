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
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, 6);
    auto fs = gen.waterfallsNear(dvec3(atof(argv[1]) / vs, 0, atof(argv[2]) / vs), atof(argv[3]) / vs);
    int hist[6] = {0};
    for (auto& f : fs) { int b = std::min(5, int(f.drop * vs / 3)); hist[b]++; if (f.drop * vs >= atof(argc > 4 ? argv[4] : "100")) printf("fall %.1f %.1f %.1f drop %.1f width %.1f dir %.2f %.2f\n", f.lip.x * vs, f.lip.y * vs, f.lip.z * vs, f.drop * vs, f.width * vs, f.dir.x, f.dir.y); }
    printf("total %zu  0-3:%d 3-6:%d 6-9:%d 9-12:%d 12-15:%d 15+:%d\n", fs.size(), hist[0], hist[1], hist[2], hist[3], hist[4], hist[5]);
}
