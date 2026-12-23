// Lakes and rivers underground (D-H14): settings. The water itself uses the machinery of the lava lakes (D-H10): regions
// of a block share a level (regionCandidates), banks of rock hold it where a dry region follows (lavaBank), falls come out
// of the ceiling (buildLavaFall), rivers run in the bed of a canyon (CaveForms.cpp, riverAt).
#include "world/WorldGenerator.hpp"

#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vox {

namespace {
constexpr float ISLAND = 9.0f; // voxels: height of the islands in a lake
}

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
    w.deep = j.value("deep", 5.0f) * v, w.vary = j.value("vary", 4.0f) * v, w.islands = j.value("islands", w.islands);
    w.frozen.assign(underground_.size(), 0);
    for (const auto& name : j.value("frozen", nlohmann::json::array())) {
        const auto it = std::find_if(underground_.begin(), underground_.end(), [&](const UndergroundBiome& b) { return b.name == name.get<std::string>(); });
        if (it == underground_.end()) throw std::runtime_error("caves.json water: unknown underground biome " + name.get<std::string>());
        w.frozen[static_cast<size_t>(it - underground_.begin())] = 1;
    }
    w.rivers = j.value("rivers", w.rivers), w.falls = j.value("falls", w.falls);
    w.water = mats_.id(j.value("material", std::string("water_warm"))), w.ice = mats_.id(j.value("ice", std::string("ice_deep")));
    w.fall = mats_.id("waterfall"), w.foam = mats_.id("water_foam");
    for (const auto& l : j.at("looks")) {
        CaveWater::Look& look = w.looks.emplace_back();
        look.weight = l.value("weight", 1.0f);
        for (size_t i = 0; i < 4; ++i) look.bed[i] = mats_.id(l.at("bed").at(i).get<std::string>());
        for (const auto& f : l.at("features")) {
            const bool large = f.value("large", false);
            CaveFeature c = loadCaveFeature(f, large ? 56.0f : 20.0f);
            c.inWater = true;
            look.features[large ? 1 : 0].push_back(std::move(c));
        }
    }
    if (w.looks.empty() || w.looks.size() > 255) throw std::runtime_error("caves.json water: looks missing");
    if (!w.enabled) w.water = AIR;
}

// Rock below the ground of a lake with the given level: rolling, with shoals and a few low islands. Without it lakes would
// be tens of meters deep: black, empty, and all the caves below them full of water.
bool WorldGenerator::lakeGround(float level, dvec3 p) const {
    const CaveWater& w = pools_;
    const float below = level - static_cast<float>(p.y);
    if (below < -ISLAND) return false;
    if (below > w.deep + w.vary + 8.0f) return true;
    const i64vec3 at = i64vec3(glm::floor(p)) & i64vec3(0xFFFFF);
    const vec3 v(static_cast<float>(at.x), 0.0f, static_cast<float>(at.z)), u(v.x, static_cast<float>(at.y), v.z);
    const float rough = valueNoise3(u * 0.06f, 0x3A82);
    float deep = w.deep + w.vary * valueNoise3(v * 0.011f, 0x3A81) + 8.0f * rough;
    const float shoal = valueNoise3(v * 0.019f, 0x3A83) + 0.12f * rough - (1.0f - w.islands);
    if (shoal > 0.0f) deep -= 210.0f * shoal * std::min(1.0f, 0.35f + 4.0f * shoal);
    // Tops round off towards the height of an island, which differs from place to place.
    const float top = -ISLAND * (0.55f + 0.45f * valueNoise3(v * 0.05f, 0x3A84)), ease = 14.0f;
    if (deep < top + ease) deep = top + ease * std::exp((deep - top - ease) / ease);
    return below > deep;
}

u8 WorldGenerator::lakeLook(u64 hash) const {
    float total = 0.0f;
    for (const auto& l : pools_.looks) total += l.weight;
    float roll = hashToFloat(hash) * total;
    for (size_t i = 0; i < pools_.looks.size(); ++i)
        if ((roll -= pools_.looks[i].weight) < 0.0f) return static_cast<u8>(i);
    return 0;
}

} // namespace vox
