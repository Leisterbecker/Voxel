#pragma once
// Tornadoes and waterspouts (D-W43). In a severe thunderstorm a funnel very rarely comes down from the cloud, whirls up
// dust and leaves and travels on; over the sea and large lakes thin, pale waterspouts hang below showers. The wind
// turns around them (WindField::vortex) and bends grass and trees; over land they fell the forest in a lane (StormWatch::whirl, D-W60). Drawn by shaders/tornado.glsl.
#include "core/Hash.hpp"
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"
#include "world/Wind.hpp"

#include <nlohmann/json_fwd.hpp>

#include <functional>

namespace vox {

class Tornado {
public:
    struct Params {
        float strength = 1.0f;           // 0 = none
        float perStormHour = 0.08f;      // tornadoes per game hour of a severe thunderstorm in warm, open country
        float spoutsPerHour = 0.12f;     // waterspouts per game hour of showers over warm water
        vec2 temperature{14.0f, 24.0f};  // °C at the ground: begins, full
        vec2 radius{14.0f, 38.0f};        // m of the funnel at the ground
        vec2 spoutRadius{5.0f, 9.0f};
        float wind = 45.0f, spoutWind = 22.0f; // m/s at the funnel's edge
        float reach = 700.0f;            // m: up to there the wind turns with it
        vec2 distance{900.0f, 2200.0f};  // m from the observer where it comes down
        vec2 passing{130.0f, 700.0f};    // m: how close its path leads past the observer
        vec2 life{150.0f, 330.0f};       // s on the ground
        float form = 35.0f, fade = 30.0f; // s: the funnel comes down, thins out
        void load(const nlohmann::json& j);
    } params;

    struct Ground {
        float height = 0.0f; // m, the water's surface over water
        bool water = false;  // sea or lake, no river
        float dust = 0.0f;   // 0..1 loose soil
        float open = 1.0f;   // 0..1, 0 = closed forest
        vec3 color{0.45f, 0.36f, 0.25f};
    };
    using GroundFn = std::function<Ground(dvec2 xz)>;
    struct Place { // around the observer
        float temperature = 15.0f; // °C at the ground
        float cloudBase = 1000.0f; // m, world altitude
        float latitude = 50.0f;    // degrees: they turn the other way round south of the equator
        bool simulated = false;    // the weather runs by itself: some may come
    };

    // `gameHours` that passed, `wind` the region's mean wind (m/s, xz).
    void update(float dt, float gameHours, const AtmosphereState& s, const Place& place, dvec2 observer, vec2 wind, const GroundFn& ground);
    // One at a place for tests: `hold` keeps it there, fully grown.
    void spawn(dvec2 xz, vec2 velocity, bool hold, const Place& place, const GroundFn& ground);
    void end() { alive_ = hold_ = false; strength_ = look_.strength = look_.reach = 0.0f; }
    void reset() { end(); }

    bool alive() const { return alive_; }
    WindField::Vortex vortex() const; // strength 0 while there is none

    struct Look {
        float strength = 0.0f;      // 0..1, 0 = none
        dvec3 foot{0.0};            // world m
        float radius = 15.0f, top = 90.0f; // m at the ground and below the cloud
        float reach = 0.0f;         // 0..1 how far the funnel has come down
        float spin = 0.0f;          // rad, negative turning
        vec2 lean{0.0f};            // m: the top is this far ahead of the foot
        float water = 0.0f;         // 0 over land .. 1 over water
        float dust = 0.0f;          // what it whirls up: loose soil 0..1
        float rope = 0.0f;          // m the thinning funnel swings out
        vec3 color{0.45f, 0.36f, 0.25f};
    };
    const Look& look() const { return look_; }

private:
    bool alive_ = false, hold_ = false, spout_ = false;
    vec2 velocity_{0.0f};
    float age_ = 0.0f, life_ = 200.0f, strength_ = 0.0f, sign_ = 1.0f, size_ = 15.0f;
    float pause_ = 0.0f; // game hours without a new one
    float wander_ = 0.0f;
    Look look_;
    Rng rng_{0x70A4ull};
};

} // namespace vox
