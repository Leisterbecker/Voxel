#pragma once
// Bridge from the weather (AtmosphereState, D-W1) to the audio system's EnvironmentProvider (docs/SOUND.md):
// wind, gusts, precipitation, thunder and fog for wind noise, waves, rain sounds and air absorption.
#include "audio/AudioTypes.hpp"
#include "render/Sky.hpp"
#include "world/Atmosphere.hpp"

namespace game {

// Pure mapping, `altitude` and `fogTop` in world meters (fog thins out above the ground fog layer); the temperature
// refers to `datum` (m), the altitude the weather's climate holds at (D-W19).
vox::audio::EnvironmentState environmentFromWeather(const vox::AtmosphereState& w, float hour, float altitude, float fogTop,
                                                    float datum = 0.0f);

class WeatherEnvironment final : public vox::audio::EnvironmentProvider {
public:
    // References stay owned by Game; `fogTop` is the surface of the ground fog at the player (world meters).
    WeatherEnvironment(const vox::WeatherController& weather, const float& hour, const float& fogTop, const float& voxelSize)
        : weather_(weather), hour_(hour), fogTop_(fogTop), voxelSize_(voxelSize) {}
    vox::audio::EnvironmentState environmentAt(vox::dvec3 position, double time) const override;
    // Once per frame with the sky's latest strike (render::Sky::strike(), D-W6): its count and place give the
    // thunder (EnvironmentState::lightningCount, distance and direction from the listener).
    void onLightning(const vox::LightningStrike& strike) { strike_ = strike; }
    // The wind field (D-W7, owned by Sky): environmentAt() then reports the local wind with its gusts.
    void setWindField(const vox::WindField* wind) { wind_ = wind; }
    // The sky (owns the wind field): wind as above, plus the blowing snow's strength and wind thresholds (D-W34) so the
    // drift is heard where it is seen (D-S8).
    void setSky(const vox::Sky* sky) {
        sky_ = sky;
        wind_ = sky ? &sky->wind() : nullptr;
    }
    // Altitude (m) the weather's temperature refers to (D-W19, the simulation's climate datum).
    void setAltitudeDatum(float meters) { datum_ = meters; }

    // An avalanche (D-W50): its roar 0..1 from `front`, a crack at `start` each time a slab breaks (world m).
    void setAvalanche(float roar, vox::dvec3 front, vox::dvec3 start, bool cracking) {
        avalancheRoar_ = roar;
        avalancheFront_ = front;
        if (cracking && !avalancheCracking_) ++avalancheCracks_, avalancheStart_ = start;
        avalancheCracking_ = cracking;
    }

private:
    float avalancheRoar_ = 0.0f;
    vox::dvec3 avalancheFront_{0.0}, avalancheStart_{0.0};
    vox::u32 avalancheCracks_ = 0;
    bool avalancheCracking_ = false;
    const vox::WindField* wind_ = nullptr;
    const vox::Sky* sky_ = nullptr;
    float datum_ = 0.0f;
    vox::LightningStrike strike_;
    const vox::WeatherController& weather_;
    const float& hour_;
    const float& fogTop_;
    const float& voxelSize_;
};

} // namespace game
