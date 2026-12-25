#pragma once
// Sandstorms (D-W42): in hot, dry country a strong wind now and then raises a wall of dust. It is seen from
// kilometers away, rolls over the observer, leaves a few meters of sight for some minutes and then thins out into a
// yellowish haze. Where it is moist or green nothing of this happens. Drawn by shaders/sandstorm.glsl.
#include "core/Hash.hpp"
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"
#include "world/Heat.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

class SandStorm {
public:
    struct Params {
        float strength = 1.0f;     // density of the dust, 0 = off
        float drift = 1.0f;        // sand running over the ground in strong wind, 0 = off
        float perDay = 0.4f;       // storms per day where it is hottest and driest
        vec2 aridity{0.85f, 0.4f}; // annual rain / dry limit (20 T + 200 mm): begins, full
        vec2 temperature{14.0f, 24.0f}; // °C: begins, full
        float speed = 18.0f;       // m/s of the front
        float distance = 4500.0f;  // m: where a storm is born
        float length = 3600.0f, width = 14000.0f, height = 750.0f; // m
        float ground = 0.09f, groundHeight = 8.0f; // extinction 1/m at the ground, its scale height (m)
        float body = 0.0042f;      // extinction 1/m up to the full height
        float wind = 17.0f;        // m/s in the storm
        float rest = 0.12f;        // share of `body` that stays in the air behind the storm
        float settle = 150.0f;     // s: that dust falls to a third
        void load(const nlohmann::json& j);
    } params;

    struct Place { // around the observer
        float hour = 12.0f;
        float temperature = 15.0f;   // °C at the ground
        float meanTemperature = 9.0f, precipitation = 800.0f; // climate: °C, mm per year
        bool simulated = false;      // the weather runs by itself: storms may come
    };
    using SoilFn = Heat::SoilFn;

    // `gameHours` that passed; `windDir` in degrees as in AtmosphereState.
    void update(float dt, float gameHours, const AtmosphereState& s, const Place& place, dvec2 observer, const SoilFn& soil);
    // A storm whose front is `distance` m away (negative: it passed so long ago); `hold` stops it there.
    void spawn(dvec2 observer, float windDir, float distance, bool hold);
    void end() { alive_ = hold_ = false; rest_ = 0.0f; }
    void reset();

    bool alive() const { return alive_; }
    float past() const { return past_; }      // m the front is past the observer, < 0: still that far away
    float inside() const { return inside_; }  // 0..1 the observer stands in dense dust
    float perDay() const { return rate_; }    // storms per day here and now (without the daily course)
    float loose() const { return loose_; }    // 0..1 loose soil around
    float dryness() const { return dry_; }    // 0..1
    // The gale of the storm at the observer; the rest of the weather keeps its course.
    void apply(AtmosphereState& s) const;

    // For the shader (render/Sky.cpp).
    struct Look {
        float strength = 0.0f; // 0 = no storm in the air
        float past = 0.0f, side = 0.0f; // m: position of the observer relative to the front and to its middle
        vec2 axis{0.0f, 1.0f};
        float ground = 0.0f;   // m: altitude the dust stands on
        float rest = 0.0f;     // 0..1 of `body` behind the storm
        float above = 0.0f;    // optical depth straight up from the observer
        float drift = 0.0f;    // 0..: loose sand for the streaks on the ground
        float time = 0.0f;     // s
        vec3 color{0.45f, 0.36f, 0.25f};
    };
    const Look& look() const { return look_; }

private:
    bool alive_ = false, hold_ = false;
    dvec2 front_{0.0}; // m: a point of the front
    vec2 axis_{0.0f, 1.0f};
    float windDir_ = 0.0f;
    float past_ = 0.0f, inside_ = 0.0f, gale_ = 0.0f, rest_ = 0.0f;
    float loose_ = 0.0f, dry_ = 0.0f, rate_ = 0.0f, pause_ = 6.0f; // pause_: game hours without a new storm
    vec3 color_{0.45f, 0.36f, 0.25f};
    bool sampled_ = false;
    u32 sample_ = 0;
    float sampleClock_ = 0.0f;
    Look look_;
    Rng rng_{0x5A4Dull};
};

} // namespace vox
