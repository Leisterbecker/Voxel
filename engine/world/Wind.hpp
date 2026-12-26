#pragma once
// Wind field (D-W7): the weather's mean wind (AtmosphereState: direction, speed, gustiness) plus gusts that travel
// with the wind across the landscape and slowly change shape, and a slight veering of the direction inside gusts.
// The same function exists on the GPU (`windAt` in shaders/weather.glsl), fed by Sky's atmosphere uniforms, so
// grass, leaves, particles and sound can all follow the same gust.
//
// Values are the free wind at about 10 m above open ground (m/s). Consumers scale it for height and shelter
// (grass near the ground sees less, a forest floor almost nothing).
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"
#include "world/TerrainWind.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

struct WindSettings {
    float gustScale = 35.0f;   // m, size of a gust
    float gustEvolve = 0.12f;  // 1/s, how fast gusts change shape while they travel
    float gustAdvect = 1.0f;   // gusts travel with this share of the mean wind speed
    float veer = 0.35f;        // rad, direction change inside gusts at full gustiness
};

class WindField {
public:
    void load(const nlohmann::json& windJson); // assets/atmosphere.json "wind"
    // Advances the gust pattern (integrated, so changes of the weather never make it jump).
    void update(float dt, const AtmosphereState& weather);

    // Wind velocity (m/s, horizontal: y = 0) at a world position (meters). `gustShift` (m) moves only the gust pattern.
    vec3 at(dvec3 worldMeters, dvec3 gustShift = dvec3(0.0)) const;
    vec2 mean() const { return mean_; } // of the region
    // Mean wind at a place: the region's wind bent by the terrain (D-W34).
    vec2 localMean(dvec3 worldMeters) const {
        const dvec2 xz(worldMeters.x, worldMeters.z);
        return terrain.at(xz, mean_) + vortex.at(xz);
    }
    // Wind turning around a tornado or waterspout (D-W43), `twisterWind` in weather.glsl.
    struct Vortex {
        dvec2 center{0.0};
        float speed = 0.0f; // m/s at `radius`, > 0: counterclockwise seen from above; 0 = none
        float radius = 10.0f, reach = 500.0f; // m
        vec2 at(dvec2 xz) const;
    } vortex;
    TerrainWind terrain;
    float gustiness() const { return gustiness_; }

    // Uniform values for the shaders (render/Sky.cpp → weather.glsl).
    vec4 uniformMean() const { return vec4(mean_, gustiness_, settings_.gustScale); }
    vec4 uniformGusts() const;

private:
    WindSettings settings_;
    vec2 mean_{0.0f};
    float gustiness_ = 0.0f;
    dvec2 offset_{0.0}; // gust pattern drift (m), wrapped
    float phase_ = 0.0f;
};

// Value noise identical to valueNoise3 in shaders/common.glsl (same hash), range -1..1.
float gpuValueNoise3(vec3 p);

} // namespace vox
