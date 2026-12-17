#pragma once
// Bridge from the weather (AtmosphereState, D-W1) to the audio system's EnvironmentProvider (docs/SOUND.md):
// wind, gusts, precipitation, thunder and fog for wind noise, waves, rain sounds and air absorption.
#include "audio/AudioTypes.hpp"
#include "world/Atmosphere.hpp"

namespace game {

// Pure mapping, `altitude` and `fogTop` in world meters (fog thins out above the ground fog layer).
vox::audio::EnvironmentState environmentFromWeather(const vox::AtmosphereState& w, float hour, float altitude, float fogTop);

class WeatherEnvironment final : public vox::audio::EnvironmentProvider {
public:
    // References stay owned by Game; `fogBase` is the valley floor the ground fog sits on (world meters).
    WeatherEnvironment(const vox::WeatherController& weather, const float& hour, const float& fogBase, const float& voxelSize)
        : weather_(weather), hour_(hour), fogBase_(fogBase), voxelSize_(voxelSize) {}
    vox::audio::EnvironmentState environmentAt(vox::dvec3 position, double time) const override;

private:
    const vox::WeatherController& weather_;
    const float& hour_;
    const float& fogBase_;
    const float& voxelSize_;
};

} // namespace game
