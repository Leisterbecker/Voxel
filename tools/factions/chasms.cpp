// chasms : prints the two chasms (D-H11) as planet cells "i j name" for the factions maps.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main() {
    const float vs = 0.1f; const int levels = 6;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    const PlanetMap* pm = gen.planet();
    for (const auto& s : gen.chasms().sites()) {
        const dvec2 p = gen.planetPosition(s.center.x, s.center.z);
        double i = std::fmod(p.x / pm->cellMeters() + pm->width(), pm->width()), j = std::fmod(p.y / pm->cellMeters() + pm->height(), pm->height());
        std::printf("%d %d %s\n", (int)i, (int)j, s.name.c_str());
    }
}
