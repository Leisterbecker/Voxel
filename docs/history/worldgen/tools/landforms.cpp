// landforms x z radius [...] : volcanoes and maars (D-G33) and the strongest drumlin swarm / rock city spots within `radius` m, no hydrology
#include <array>
#include <atomic>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unordered_map>
#include <vector>
#define private public // volcanoesNear, rockCity
#include "world/WorldGenerator.hpp"
#undef private
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <cstdio>
#include <nlohmann/json.hpp>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    for (int a = 1; a + 2 < argc; a += 3) {
        const double x = atof(argv[a]) * 10, z = atof(argv[a + 1]) * 10, r = atof(argv[a + 2]) * 10;
        for (const auto& [p, maar] : gen.volcanoesNear(x - r, z - r, x + r, z + r)) {
            const auto& v = gen.volcano(i64(std::floor(p.x / gen.landforms_.volcanoCell)), i64(std::floor(p.z / gen.landforms_.volcanoCell)));
            printf("%s %.0f %.0f base %.0f radius %.0f %s %.0f crater %.0f\n", maar ? "maar" : "cone", p.x / 10, p.z / 10, v.base / 10, v.radius / 10,
                   maar ? "depth" : "height", (maar ? v.depth : v.height) / 10, v.crater / 10);
        }
        int n = 0;
        for (double j = z - r; j < z + r && n < 12; j += 1500)
            for (double i = x - r; i < x + r && n < 12; i += 1500) {
                const auto k = gen.rockRelief(gen.rockMix(i, j));
                if (k.city > 0.9f && gen.rockCity(i, j, 1.0f) > 180) printf("city %.0f %.0f\n", i / 10, j / 10), ++n;
            }
        n = 0;
        const auto& p = gen.landforms_;
        for (double j = z - r; j < z + r && n < 8; j += 9000)
            for (double i = x - r; i < x + r && n < 8; i += 9000) {
                const float d = gen.vnoise(i, j, p.swarmScale, 0xD201) + 0.3f * gen.vnoise(i, j, p.swarmScale * 0.3f, 0xD202) - gen.shareThreshold(p.swarmShare);
                if (gen.rockRelief(gen.rockMix(i, j)).drumlins > 0.9f && d > 0.25f) printf("drumlins %.0f %.0f\n", i / 10, j / 10), ++n;
            }
    }
}
