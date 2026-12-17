#include "WeatherEnvironment.hpp"

#include "core/Hash.hpp"

#include <algorithm>
#include <cmath>

namespace game {

vox::audio::EnvironmentState environmentFromWeather(const vox::AtmosphereState& w, float hour, float altitude, float fogTop) {
    vox::audio::EnvironmentState e;
    e.hour = hour;
    e.windSpeed = std::max(w.windSpeed, 0.0f);
    const float d = glm::radians(w.windDir); // 0 = north (-z), 90 = east (+x), direction the wind blows to
    e.windDirection = vox::vec3(std::sin(d), 0.0f, -std::cos(d));
    e.gustiness = std::clamp(w.windGust, 0.0f, 1.0f);
    e.precipitation = std::clamp(std::max(w.rain, w.snow), 0.0f, 1.0f);
    e.snow = w.snow > w.rain;
    e.thunder = std::clamp(w.storm, 0.0f, 1.0f);
    // Fog as the share of light lost over 100 m at the listener's height (haze alone stays small, dense fog ~1).
    const float fogProfile = std::min(1.0f, std::exp(-w.fogFalloff * (altitude - fogTop)));
    const float haze = w.hazeDensity * std::min(1.0f, std::exp(-w.hazeFalloff * altitude));
    e.fog = std::clamp(1.0f - std::exp(-(w.fogDensity * fogProfile + haze) * 100.0f), 0.0f, 1.0f);
    // The weather has no temperature yet: keep the neutral default, below freezing while it snows.
    if (w.snow > 0.05f) e.temperature = std::min(e.temperature, -2.0f);
    e.wetness = w.wetness;
    e.snowCover = w.snowCover;
    return e;
}

vox::audio::EnvironmentState WeatherEnvironment::environmentAt(vox::dvec3 position, double /*time*/) const {
    const float altitude = static_cast<float>(position.y) * voxelSize_;
    const vox::AtmosphereState& w = weather_.state();
    vox::audio::EnvironmentState e = environmentFromWeather(w, hour_, altitude, fogBase_ + w.fogTop);
    e.lightningCount = lightningCount_;
    e.lightningDistance = lightningDistance_;
    return e;
}

void WeatherEnvironment::onLightning(float flash) {
    if (flash > 0.8f && !flashHigh_) {
        // The sky does not place its strikes yet: distance from a deterministic hash, 300 m .. 8 km, near ones rarer.
        const float u = vox::hashToFloat(vox::splitmix64(++lightningCount_ * 0x9E37ull));
        lightningDistance_ = 300.0f + 7700.0f * std::sqrt(u);
    }
    flashHigh_ = flash > 0.5f;
}

} // namespace game
