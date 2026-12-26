#pragma once
// What the weather does to a body (D-W44): heat lost to cold, wind and water, heat gained from sun, fires and work,
// rain that soaks the clothes. Pure bookkeeping without a world: the caller says what the air is like at the body,
// this keeps the body's temperature and wetness and tells how badly it suffers. What follows from that (health,
// speed, food, the picture) belongs to the player and is not decided here. Plan: docs/ideas/ueberleben.md.
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

class BodyClimate {
public:
    struct Params {
        float speed = 12.0f;          // so many times faster than a real body; the game's days are short too
        float clothing = 1.0f;        // clo worn without anything else: shirt, trousers, light jacket
        float sunHeat = 9.0f;         // °C a high sun adds to the felt temperature
        float soakSeconds = 90.0f;    // s in heavy rain until soaked to the skin
        float drySeconds = 420.0f;    // s to dry in mild, still air
        float shiver = 140.0f;        // W/m² of shivering, at most
        float sweat = 380.0f;         // W/m² sweating carries off in dry air, at most
        vec2 cold{36.0f, 33.0f};      // °C of the body: begins to suffer, freezes to death
        vec2 hot{38.0f, 41.0f};       // °C: begins to suffer, heat stroke
        void load(const nlohmann::json& j);
    } params;

    struct Surroundings {
        float air = 15.0f;       // °C at the body
        float humidity = 0.6f;   // 0..1
        float wind = 0.0f;       // m/s that reaches the body
        float sun = 0.0f;        // 0..1 of a high, clear sun on the body
        float rain = 0.0f;       // 0..1 that reaches the body; snow soaks far less
        float snow = 0.0f;
        float submerged = 0.0f;  // 0..1 of the body in water
        float water = 12.0f;     // °C of that water
        float radiant = 0.0f;    // °C fires and lava add
        float speed = 0.0f;      // m/s it walks, runs or swims: work warms
        float clothing = 0.0f;   // clo on top of params.clothing
        float waterproof = 0.0f; // 0..1 of the rain the clothes keep off
        float fed = 1.0f;        // 0..1: shivering needs food
        float watered = 1.0f;    // 0..1: sweating needs water
    };

    // `dt` real seconds.
    void update(float dt, const Surroundings& s);
    void reset() { core_ = 37.0f; wet_ = 0.0f; balance_ = 0.0f; felt_ = 20.0f; sweating_ = shivering_ = 0.0f; }

    void soak(float wetness) { wet_ = wetness < 0.0f ? 0.0f : wetness > 1.0f ? 1.0f : wetness; }

    float core() const { return core_; }           // °C of the body, 37 = healthy
    float wetness() const { return wet_; }         // 0..1 of the clothes
    float felt() const { return felt_; }           // °C on the skin: air, wind, sun, fire, wet clothes
    float balance() const { return balance_; }     // W/m²: > 0 warms up, < 0 cools down
    float sweating() const { return sweating_; }   // 0..1: thirst
    float shivering() const { return shivering_; } // 0..1: hunger, unsteady hands
    float cold() const; // 0 = fine .. 1 = freezes to death
    float hot() const;  // 0 = fine .. 1 = heat stroke
    const char* label() const; // German, for the display

private:
    float core_ = 37.0f, wet_ = 0.0f, balance_ = 0.0f, felt_ = 20.0f, sweating_ = 0.0f, shivering_ = 0.0f;
};

} // namespace vox
