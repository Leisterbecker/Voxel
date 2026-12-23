#pragma once
// Summer heat (D-W38): on hot, sunny, calm days the ground heats the air above it. It shimmers over open, dry ground,
// haze veils the distance, and around midday dust devils spin over bare or parched soil. Everything follows from the
// weather and the place, so it comes by itself in hot climates and stays away from cool ones.
#include "core/Hash.hpp"
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"

#include <nlohmann/json_fwd.hpp>

#include <functional>

namespace vox {

class Heat {
public:
    struct Params {
        float shimmer = 1.0f, haze = 1.0f, devils = 1.0f; // strength, 0 = off
        vec2 temperature{27.0f, 35.0f};                   // °C in the shade: begins, full
        vec2 wind{7.0f, 2.5f};                            // m/s: the layer is blown away, undisturbed
        float hazeGain = 1.2f;                            // so much more haze at full heat
        float devilsPerMinute = 1.5f;                     // at full heat over bare ground
        vec2 devilRadius{0.5f, 1.3f}, devilHeight{5.0f, 14.0f}; // m
        vec2 devilLife{20.0f, 55.0f};                     // s
        void load(const nlohmann::json& j);
    } params;

    struct Place { // around the observer
        float sunElevation = 45.0f; // degrees
        float temperature = 15.0f;  // °C at the ground
        float moisture = 0.5f, canopy = 0.0f; // 0..1
    };
    // Ground under a dust devil.
    struct Soil {
        float height = 0.0f; // m
        float dust = 0.0f;   // 0..1: how much loose, dry soil lies open (0 on water, in woods, on wet grass)
        vec3 color{0.45f, 0.36f, 0.25f}; // linear
    };
    using SoilFn = std::function<Soil(dvec2 xz)>;

    struct Devil {
        bool alive = false;
        dvec3 foot{0.0}; // world m
        float radius = 0.8f, height = 8.0f, strength = 0.0f; // m, m, 0..1
        float spin = 0.0f;  // rad
        float seed = 0.0f;
        vec3 color{0.45f, 0.36f, 0.25f};
    };

    void update(float dt, const AtmosphereState& s, const Place& place, dvec2 observer, vec2 wind, const SoilFn& soil);
    float strength() const { return heat_; }    // 0..1 heat of the air near the ground in the region
    float shimmer() const { return shimmer_; }  // 0..1 at the observer
    float haze() const { return 1.0f + params.haze * params.hazeGain * heat_; } // factor on the haze
    const Devil& devil() const { return devil_; }
    // A devil at a place, for tests: `hold` keeps it there at full strength.
    void spawn(dvec2 xz, bool hold, const SoilFn& soil);
    void reset() { devil_ = {}; hold_ = false; }

private:
    float heat_ = 0.0f, shimmer_ = 0.0f;
    Devil devil_;
    dvec2 drift_{0.0}; // m/s
    float age_ = 0.0f, life_ = 30.0f, dust_ = 0.0f;
    bool hold_ = false;
    Rng rng_{0xD057ull};
};

} // namespace vox
