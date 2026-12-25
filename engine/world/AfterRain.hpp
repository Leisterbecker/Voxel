#pragma once
// After the rain (D-W39): crowns and roofs hold water that drips for a while, the ground dries patch by patch, the soil
// under crowns stays damp for hours, and wet ground steams where the sun hits it. Pure bookkeeping on the CPU; where
// drops fall and what steams, the shader reads from the precipitation map (shaders/afterrain.glsl).
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

class AfterRain {
public:
    struct Params {
        float drops = 1.0f, steam = 1.0f, drying = 1.0f; // strength, 0 = off
        float soakHours = 0.15f;                         // of full rain until crowns and roofs run over
        float dripHours = 1.2f;                          // until they have dripped dry (calm, mild)
        float dampHours = 5.0f;                          // the ground under crowns stays damp
        vec2 steamSun{6.0f, 22.0f};                      // elevation of the sun (degrees): begins, full
        void load(const nlohmann::json& j);
    } params;

    // `dtHours`: game hours, `dt`: seconds, `temperature`: °C at the ground.
    void update(float dt, float dtHours, const AtmosphereState& s, float sunElevation, float temperature, float windSpeed);
    // Sets the stored water by hand (console, pictures).
    void set(float water, float damp);

    float dripping() const { return params.drops * water_ * thaw_; } // 0..1 drops from crowns and eaves
    float drying() const { return params.drying > 0.0f ? drying_ : 0.0f; } // 0..1: the ground dries in patches instead of evenly
    float damp() const { return params.drying * damp_; }             // 0..1 wetness of the ground under crowns
    float steam() const { return params.steam * steam_; }            // 0..1 over wet ground in the sun

private:
    float water_ = 0.0f, damp_ = 0.0f, drying_ = 0.0f, steam_ = 0.0f, thaw_ = 1.0f;
    float wetness_ = -1.0f; // of the last update
};

} // namespace vox
