// Lakes and rivers underground (D-H14): settings. The water itself uses the machinery of the lava lakes (D-H10): regions
// of a block share a level (regionCandidates), banks of rock hold it where a dry region follows (lavaBank), falls come out
// of the ceiling (buildLavaFall), rivers run in the bed of a canyon (CaveForms.cpp, riverAt).
#include "world/WorldGenerator.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <stdexcept>

namespace vox {

void WorldGenerator::loadCaveWater(const nlohmann::json& j) {
    CaveWater& w = pools_;
    const float v = 1.0f / voxelSize_;
    w.enabled = j.value("enabled", true);
    w.block = std::max<i64>(j.value("block", 3), 1);
    w.share = j.value("share", w.share), w.chance = j.value("chance", w.chance);
    w.climate.fill(1.0f);
    static const char* names[PlanetMap::CLIMATE_CLASSES] = {"ice", "tundra", "boreal", "continental", "oceanic", "subtropics", "steppe", "desert", "savanna", "rainforest"};
    for (const auto& [name, f] : j.at("climate").items()) {
        const auto it = std::find(std::begin(names), std::end(names), name);
        if (it == std::end(names)) throw std::runtime_error("caves.json water: unknown climate " + name);
        w.climate[static_cast<size_t>(it - std::begin(names))] = f.get<float>();
    }
    w.depth = j.value("depth", 60.0f) * v, w.aboveBelt = j.value("aboveBelt", 100.0f) * v;
    w.frozen = j.value("frozen", w.frozen);
    w.rivers = j.value("rivers", w.rivers), w.falls = j.value("falls", w.falls);
    w.water = mats_.id(j.value("material", std::string("water_warm"))), w.ice = mats_.id(j.value("ice", std::string("ice_deep")));
    w.fall = mats_.id("waterfall"), w.foam = mats_.id("water_foam");
    for (size_t i = 0; i < 4; ++i) w.bed[i] = mats_.id(j.at("bed").at(i).get<std::string>());
    for (const auto& f : j.value("features", nlohmann::json::array())) {
        const bool large = f.value("large", false);
        CaveFeature c = loadCaveFeature(f, large ? 56.0f : 20.0f);
        c.inWater = true;
        w.features[large ? 1 : 0].push_back(std::move(c));
    }
    if (!w.enabled) w.water = AIR;
}

} // namespace vox
