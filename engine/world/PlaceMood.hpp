#pragma once
// Mood of a place (D-W32): what the ground around the observer adds to the weather. Mist over bogs and shores, humid air
// under a closed canopy that shows the shafts of the low sun, dew on the grass in the morning, fireflies in damp woods
// and along the water on warm summer nights. Everything follows from the site (moisture, canopy, water), the sun and
// the weather state; no weather field of its own.
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"

#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <future>
#include <vector>

namespace vox {

class PlaceMood {
public:
    static constexpr int FLIES = 40; // drawn at once

    struct Params {
        float mist = 1.0f, shafts = 1.0f, dew = 1.0f, fireflies = 1.0f; // strength, 0 = off
        float mistDensity = 0.02f;   // extinction (1/m) near the ground
        float mistFalloff = 0.45f;   // 1/m above its surface
        float mistDepth = 1.4f;      // m
        float canopyHaze = 0.01f;    // extra haze (1/m) in a humid forest
        void load(const nlohmann::json& j);
    } params;

    // What the world knows about a place.
    struct Place {
        float ground = 0.0f;   // m
        float moisture = 0.5f; // 0..1
        float canopy = 0.0f;   // 0..1 closed crowns
        float habitat = 0.0f;  // 0..1 for fireflies
    };
    using PlaceFn = std::function<Place(double x, double z)>;
    using SubmitFn = std::function<void(std::function<void()>)>;

    // Follows the observer (world xz, m); reads the places around in the background.
    void update(dvec2 observer, float dt, const PlaceFn& place, const SubmitFn& submit);
    void reset(); // new terrain; waits for a running job (it reads the old one)
    bool settled() const { return valid_ && !pending_.valid(); }

    // Sun and air for the strengths below.
    struct Air {
        float sunElevation = 45.0f; // degrees
        bool morning = false;       // the sun rises
        float temperature = 15.0f;  // deg C at the ground
        float summer = 1.0f;        // 0..1: season in which fireflies fly
    };
    float mist(const AtmosphereState& s, const Air& a) const;      // 0..1 over fully wet ground
    float haze(const AtmosphereState& s, const Air& a) const;      // 1/m, here
    float dew(const AtmosphereState& s, const Air& a) const;       // 0..1, here
    float fireflies(const AtmosphereState& s, const Air& a) const; // 0..1 where they live

    // Fireflies at time `t` (s): xyz world m (double), w: light 0..1. Nearest FLIES around `eye`.
    struct Fly {
        dvec3 pos{0.0};
        float light = 0.0f;
    };
    void flies(dvec3 eye, double t, float strength, std::vector<Fly>& out) const;

    float moisture() const { return moisture_; } // smoothed, here
    float canopy() const { return canopy_; }
    size_t homes() const { return map_.homes.size(); }

private:
    struct Home {
        dvec3 pos{0.0}; // ground, m
        float rank = 0.0f; // 0..1: flies while the strength is above it
        u64 seed = 0;
    };
    struct Map {
        dvec2 center{0.0};
        float moisture = 0.5f, canopy = 0.0f;
        std::vector<Home> homes;
    };
    static Map read(dvec2 center, const PlaceFn& place);

    Map map_;
    std::future<Map> pending_;
    bool valid_ = false;
    float moisture_ = 0.5f, canopy_ = 0.0f;
};

} // namespace vox
