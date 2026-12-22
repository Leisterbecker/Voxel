// nodes x z [radius] ... : nodes (m, radius) and water levels of the cave entrances whose origin lies within `radius` m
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
#define private public // entrancesNear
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
        std::vector<const CaveEntrance*> es; gen.entrancesNear(x - r, z - r, x + r, z + r, es);
        for (const CaveEntrance* e : es) {
            if (std::hypot(e->origin.x - x, e->origin.z - z) > r) continue;
            printf("%s origin %.1f,%.1f,%.1f\n", e->name.c_str(), e->origin.x / 10, e->origin.y / 10, e->origin.z / 10);
            for (const auto& n : e->nodes) printf("   %.1f,%.1f,%.1f r %.1f\n", (e->origin.x + n.x) / 10, (e->origin.y + n.y) / 10, (e->origin.z + n.z) / 10, n.w / 10);
            for (const auto& b : e->basins)
                for (const auto& c : b.parts)
                    printf("   basin level %.1f: %.1f,%.1f,%.1f r %.1f -> %.1f,%.1f,%.1f r %.1f\n", b.level < -1e29f ? -999.0 : (e->origin.y + b.level) / 10,
                           (e->origin.x + c.a.x) / 10, (e->origin.y + c.a.y) / 10, (e->origin.z + c.a.z) / 10, c.ra / 10,
                           (e->origin.x + c.b.x) / 10, (e->origin.y + c.b.y) / 10, (e->origin.z + c.b.z) / 10, c.rb / 10);
        }
    }
}
