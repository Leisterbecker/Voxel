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
    // References stay owned by Game; `fogBase` is the valley floor the ground fog sits on (world meters).
    WeatherEnvironment(const vox::WeatherController& weather, const float& hour, const float& fogBase, const float& voxelSize)
        : weather_(weather), hour_(hour), fogBase_(fogBase), voxelSize_(voxelSize) {}
    vox::audio::EnvironmentState environmentAt(vox::dvec3 position, double time) const override;
    // Once per frame with the sky's latest strike (render::Sky::strike(), D-W6): its count and place give the
    // thunder (EnvironmentState::lightningCount, distance and direction from the listener).
    void onLightning(const vox::LightningStrike& strike) { strike_ = strike; }
    // The wind field (D-W7, owned by Sky): environmentAt() then reports the local wind with its gusts.
    void setWindField(const vox::WindField* wind) { wind_ = wind; }
    // Altitude (m) the weather's temperature refers to (D-W19, the simulation's climate datum).
    void setAltitudeDatum(float meters) { datum_ = meters; }

private:
    const vox::WindField* wind_ = nullptr;
    float datum_ = 0.0f;
    vox::LightningStrike strike_;
    const vox::WeatherController& weather_;
    const float& hour_;
    const float& fogBase_;
    const float& voxelSize_;
};

} // namespace game
