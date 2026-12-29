#include "world/Tide.hpp"

#include "world/Planet.hpp"
#include "world/WaterStage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vox {

namespace {
constexpr double TAU = 2.0 * std::numbers::pi;
}

void Tides::Params::load(const nlohmann::json& j) {
    const auto pair = [&](const char* key, vec2& v) {
        if (j.contains(key)) v = vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>());
    };
    strength = std::clamp(j.value("strength", strength), 0.0f, 2.0f);
    pair("range", range);
    shift = std::clamp(j.value("shift", shift), -1.0f, 1.0f);
    neap = std::clamp(j.value("neap", neap), 0.0f, 1.0f);
    lagHours = j.value("lagHours", lagHours);
    pair("inlandKm", inlandKm);
}

void Tides::setPlanet(const PlanetMap* planet, dvec2 origin, double north) {
    planet_ = planet && planet->enabled() ? planet : nullptr;
    origin_ = origin, north_ = north;
}

dvec2 Tides::share(dvec2 world) const { return dvec2(origin_.x + world.x, origin_.y + world.y * north_) / (planet_->width() * planet_->cellMeters()); }

float Tides::range(dvec2 world) const {
    if (!planet_ || params.strength <= 0.0f) return 0.0f;
    const float land = -planet_->coastDistanceKm(origin_.x + world.x, origin_.y + world.y * north_);
    const float t = std::clamp((params.inlandKm.y - land) / std::max(params.inlandKm.y - params.inlandKm.x, 0.1f), 0.0f, 1.0f);
    if (t <= 0.0f) return 0.0f;
    // Waves around the planet, so that it closes without a seam: some coasts have hardly any tide, others a big one.
    const dvec2 p = share(world);
    const double w = 0.5 + 0.5 * std::sin(TAU * (4.0 * p.x - 3.0 * p.y) + 2.0 * std::sin(TAU * (3.0 * p.y + 2.0 * p.x)));
    return params.strength * t * t * (3.0f - 2.0f * t) * glm::mix(params.range.x, params.range.y, static_cast<float>(w));
}

float Tides::at(dvec2 world, float hour, float moon) const {
    const float r = range(world);
    if (r <= 0.0f) return 0.0f;
    const dvec2 p = share(world);
    const double lag = params.lagHours * (0.5 + 0.5 * std::sin(TAU * (3.0 * p.x + p.y) + 1.3 * std::sin(TAU * (2.0 * p.y - p.x))));
    // Two hills of water: under the moon and on the far side.
    const double angle = TAU * ((hour - 12.0 - lag) / 24.0 - moon);
    const float spring = params.neap + (1.0f - params.neap) * static_cast<float>(0.5 + 0.5 * std::cos(2.0 * TAU * moon));
    return std::clamp(r * spring * (static_cast<float>(std::cos(2.0 * angle)) - params.shift), WaterStage::EBB, WaterStage::SURGE);
}

} // namespace vox
