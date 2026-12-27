#include "WeatherEnvironment.hpp"


#include <algorithm>
#include <cmath>

namespace game {

vox::audio::EnvironmentState environmentFromWeather(const vox::AtmosphereState& w, float hour, float altitude, float fogTop,
                                                    float datum) {
    vox::audio::EnvironmentState e;
    e.hour = hour;
    e.windSpeed = std::max(w.windSpeed, 0.0f);
    const float d = glm::radians(w.windDir); // 0 = north (-z), 90 = east (+x), direction the wind blows to
    e.windDirection = vox::vec3(std::sin(d), 0.0f, -std::cos(d));
    e.gustiness = std::clamp(w.windGust, 0.0f, 1.0f);
    e.precipitation = std::clamp(std::max(w.rain, w.snow), 0.0f, 1.0f);
    e.snow = w.snow > w.rain;
    e.hail = std::clamp(w.hail, 0.0f, 1.0f);
    e.thunder = std::clamp(w.storm, 0.0f, 1.0f);
    // Fog as the share of light lost over 100 m at the listener's height (haze alone stays small, dense fog ~1).
    const float fogProfile = std::min(1.0f, std::exp(-w.fogFalloff * (altitude - fogTop)));
    const float haze = w.hazeDensity * std::min(1.0f, std::exp(-w.hazeFalloff * (altitude - datum)));
    e.fog = std::clamp(1.0f - std::exp(-(w.fogDensity * fogProfile + haze) * 100.0f), 0.0f, 1.0f);
    // Temperature at the listener's altitude (D-W9; datum value minus the lapse rate, D-W19).
    e.temperature = w.temperature - w.lapseRate * (altitude - datum);
    e.wetness = w.wetness;
    e.snowCover = w.snowCover;
    e.snowDepth = std::max(w.snowDepth, 0.0f);
    e.hailCover = std::clamp(w.hailCover, 0.0f, 1.0f);
    // Loose snow (D-W34, as Sky::update): some depth, dry and cold; the strength of the blowing snow comes from the sky.
    auto smooth = [](float a, float b, float x) {
        const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };
    e.snowLoose = smooth(0.02f, 0.08f, e.snowDepth) * smooth(0.5f, -2.0f, e.temperature);
    return e;
}

vox::audio::EnvironmentState WeatherEnvironment::environmentAt(vox::dvec3 position, double /*time*/) const {
    const float altitude = static_cast<float>(position.y) * voxelSize_;
    const vox::AtmosphereState& w = weather_.state();
    vox::audio::EnvironmentState e = environmentFromWeather(w, hour_, altitude, fogTop_, datum_);
    if (sky_) {
        e.snowLoose *= std::clamp(sky_->snowDriftStrength, 0.0f, 1.0f);
        e.snowDriftWind = sky_->snowDriftWind();
    }
    if (wind_) {
        // Local wind with its travelling gusts (same function as grass, leaves and particles on the GPU).
        e.localWind = wind_->at(position * static_cast<double>(voxelSize_));
        e.hasLocalWind = true;
        e.windSpeed = glm::length(wind_->localMean(position * static_cast<double>(voxelSize_))); // ridge, lee, valley (D-W34)
    }
    e.avalanche = avalancheRoar_;
    e.avalancheCracks = avalancheCracks_;
    e.avalancheFront = avalancheFront_ / static_cast<double>(voxelSize_);
    e.avalancheStart = avalancheStart_ / static_cast<double>(voxelSize_);
    // The strike's place (D-W6): distance from this position (the channel's lower part), direction horizontal.
    e.lightningCount = strike_.count;
    if (strike_.count > 0) {
        const vox::dvec3 listener = position * static_cast<double>(voxelSize_);
        vox::dvec3 d = strike_.position - listener;
        // The loudest part of the channel is above the foot; right beside it the foot itself cracks first (D-W35).
        d.y = std::max(d.y + std::min(300.0, 0.6 * glm::length(vox::dvec2(d.x, d.z))), 0.0);
        e.lightningDistance = static_cast<float>(glm::length(d));
        const vox::vec2 h(static_cast<float>(d.x), static_cast<float>(d.z));
        if (glm::length(h) > 1e-3f) e.lightningDirection = vox::vec3(h.x, 0.0f, h.y) / glm::length(h);
    }
    return e;
}

} // namespace game
