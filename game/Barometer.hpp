#pragma once
// The weather glass (D-W53): a barometer one builds from wood and sand. A bulb of glass with a spout, half full of dyed
// water: the lower the pressure of the air, the higher the water stands in the spout. Looking at it opens a small menu
// with the pressure, its trend and what the coming day will bring, roughly. Rules: assets/survival.json -> "barometer".
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <utility>
#include <vector>

namespace game {

struct BarometerRules {
    std::vector<std::pair<std::string, int>> cost; // item, count
    std::string stand = "barometer";
    std::vector<std::string> glasses; // models by the level in the spout, high pressure (low water) first
    float glassHeight = 0.98f;        // m of the glass above the foot
    vox::vec2 range{995.0f, 1028.0f};  // hPa of the highest and lowest level
    void load(const nlohmann::json& j);
    int level(float pressure) const; // index into `glasses`
};

struct Barometer { // component
    vox::u32 id = 0;
    float yaw = 0.0f;
};

} // namespace game
