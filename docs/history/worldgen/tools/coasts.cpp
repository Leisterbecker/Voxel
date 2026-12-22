// coasts [radius km = 400] : nearest coast of each rock province (D-G34), and depth profiles off the shore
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
#define private public // coastForm
#include "world/WorldGenerator.hpp"
#undef private
#include "core/Paths.hpp"
#include "world/Landscape.hpp"
#include "world/Planet.hpp"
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
    const double R = (argc > 1 ? atof(argv[1]) : 400) * 1000;
    std::map<int, std::array<double, 4>> best; // rock -> distance, x, z, count
    for (double z = -R; z < R; z += 1000)
        for (double x = -R; x < R; x += 1000) {
            const dvec2 p = gen.planetPosition(x * 10, z * 10);
            if (std::abs(gen.planet()->coastDistanceKm(p.x, p.y)) > 0.7f) continue;
            const LandMix m = gen.rockMix(x * 10, z * 10);
            if (m.n != 1) continue;
            const double d = std::hypot(x, z);
            auto [it, fresh] = best.try_emplace(m.type[0], std::array<double, 4>{1e30, 0, 0, 0});
            it->second[3] += 1;
            if (d < it->second[0]) it->second = {d, x, z, it->second[3]};
        }
    for (const auto& [t, b] : best) printf("coast %-10s %8.0f %8.0f  (%.0f km, %.0f spots)\n", gen.rocks()->type(t).name.c_str(), b[1], b[2], b[0] / 1000, b[3]);
    for (const dvec2 at : {dvec2(9200, 700), dvec2(13000, 40000)}) {
        printf("east of %.0f,%.0f:", at.x, at.y);
        for (double d : {-500., 0., 250., 500., 1000., 2000., 4000., 8000., 15000., 30000., 45000., 60000.}) printf(" %.0fm:%.0f", d, gen.terrainAt((at.x + d) * 10, at.y * 10) * 0.1);
        printf("\n");
    }
}
