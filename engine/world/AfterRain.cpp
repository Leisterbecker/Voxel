#include "world/AfterRain.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

void AfterRain::Params::load(const nlohmann::json& j) {
    drops = std::clamp(j.value("drops", drops), 0.0f, 3.0f);
    steam = std::clamp(j.value("steam", steam), 0.0f, 5.0f);
    drying = std::clamp(j.value("drying", drying), 0.0f, 1.0f);
    soakHours = std::max(j.value("soakHours", soakHours), 0.01f);
    dripHours = std::max(j.value("dripHours", dripHours), 0.01f);
    dampHours = std::max(j.value("dampHours", dampHours), 0.01f);
    if (j.contains("steamSun")) steamSun = vec2(j.at("steamSun").at(0).get<float>(), j.at("steamSun").at(1).get<float>());
}

void AfterRain::set(float water, float damp) {
    water_ = std::clamp(water, 0.0f, 1.0f);
    damp_ = std::clamp(damp, 0.0f, 1.0f);
}

void AfterRain::update(float dt, float dtHours, const AtmosphereState& s, float sunElevation, float temperature, float windSpeed) {
    // Snow that melts on roofs and branches drips as well.
    const float melt = 0.5f * s.snowCover * smooth(0.5f, 5.0f, temperature);
    const float inflow = std::max(s.rain, melt);
    if (std::abs(s.wetness - wetness_) > 0.25f) { // start, another day, weather set by hand: as if it had been like this
        water_ = std::clamp(1.5f * inflow, 0.0f, 1.0f);
        damp_ = s.wetness;
        steam_ = 0.0f;
    }
    wetness_ = s.wetness;
    const float h = std::clamp(dtHours, 0.0f, 1.0f);
    // Wind shakes the water out; the last drops take longest.
    water_ += inflow * h / params.soakHours - (0.25f + water_) * (1.0f + windSpeed / 8.0f) * h / params.dripHours;
    water_ = std::clamp(water_, 0.0f, 1.0f);
    thaw_ = smooth(-1.0f, 1.0f, temperature);
    damp_ += 0.8f * water_ * h / (2.0f * params.soakHours) - h / params.dampHours;
    damp_ = std::clamp(damp_, 0.0f, 1.0f);
    drying_ = 1.0f - smooth(0.0f, 0.15f, s.rain);
    // Steam: sun on wet ground in cool or damp air; wind and hot, dry air swallow it.
    const float goal = smooth(0.08f, 0.4f, s.wetness) * smooth(params.steamSun.x, params.steamSun.y, sunElevation) *
                       (1.0f - smooth(0.55f, 0.95f, s.cloudCover * s.cloudDensity)) * (1.0f - smooth(0.05f, 0.3f, s.rain)) *
                       smooth(2.0f, 9.0f, temperature) * (1.0f - smooth(3.0f, 9.0f, windSpeed)) * (1.0f - smooth(0.1f, 0.4f, s.snowCover));
    steam_ += (goal - steam_) * (1.0f - std::exp(-std::max(dt, 0.0f) / 6.0f));
}

} // namespace vox
