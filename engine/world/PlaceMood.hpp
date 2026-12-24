#pragma once
// Mood of a place (D-W32): what the ground around the observer adds to the weather. Mist over bogs and shores, humid air
// under a closed canopy that shows the shafts of the low sun, dew on the grass in the morning, fireflies in damp woods
// and along the water on warm summer nights. Everything follows from the site (moisture, canopy, water), the sun and
// the weather state; no weather field of its own.
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"
#include "world/ValleyFog.hpp"

#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <future>
#include <vector>

namespace vox {

class PlaceMood {
public:
    static constexpr int FLIES = 40; // drawn at once

    struct Params {
        float mist = 1.0f, shafts = 1.0f, dew = 1.0f, fireflies = 1.0f, mushrooms = 1.0f; // strength, 0 = off
        float mistDensity = 0.06f;   // extinction (1/m) near the ground
        float mistFalloff = 0.9f;    // 1/m above its surface
        float mistDepth = 2.0f;      // m
        float canopyHaze = 0.007f;   // extra haze (1/m) in a humid forest
        void load(const nlohmann::json& j);
    } params;

    // What the world knows about a place.
    struct Place {
        float ground = 0.0f;   // m
        float moisture = 0.5f; // 0..1
        float canopy = 0.0f;   // 0..1 closed crowns
        float meadow = 0.0f;   // 0..1 open grassland (D-W37)
        float habitat = 0.0f;  // 0..1 for fireflies
    };
    using PlaceFn = std::function<Place(double x, double z)>;
    // Wet ground, where mist forms: wetness 0..1 and altitude (m) of the ground or water.
    struct Wet {
        float wet = 0.0f, ground = 0.0f;
        u8 water = 0; // open water: 1 = inland, 2 = sea (Waves::Water, D-W40)
    };
    using WetFn = std::function<Wet(double x, double z)>;
    // Open water of the same map, for the waves; its corner (world xz, m) tells a new map from the old one.
    bool waterMap(dvec2& corner, std::vector<u8>& water) const;
    static constexpr float MIST_CELL = 32.0f; // m, map of 2 km
    using SubmitFn = std::function<void(std::function<void()>)>;

    // Follows the observer (world xz, m); reads the places around in the background.
    void update(dvec2 observer, float dt, const PlaceFn& place, const WetFn& wet, const SubmitFn& submit);
    void reset(); // new terrain; waits for a running job (it reads the old one)
    bool settled() const { return valid_ && !pending_.valid() && mistValid_ && !mistPending_.valid(); }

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

    // Surface of the mist (`strength` 0..1 from mist()) around the observer, over the region's fog with the surface
    // `regionTop(xz)`, which is thinner by `sink` meters of the mist's falloff. False without wet ground.
    bool mistSurface(float strength, const std::function<float(dvec2)>& regionTop, float sink);
    const FogSurface& mistMap() const { return mistSurface_; }
    float mistTopAt(dvec2 xz) const; // m, after mistSurface()
    float wetShare() const { return wetShare_; }
    float wetAt(dvec2 xz) const; // 0..1, nearest place

    // Glow of the mushrooms on rotting wood (D-W33): 0..1 of the materials' nightGlow.
    float mushrooms(const AtmosphereState& s, const Air& a) const;

    // Fireflies at time `t` (s): xyz world m (double), w: light 0..1. Nearest FLIES around `eye`.
    struct Fly {
        dvec3 pos{0.0};
        float light = 0.0f;
    };
    void flies(dvec3 eye, double t, float strength, std::vector<Fly>& out) const;

    float moisture() const { return moisture_; } // smoothed, here
    float canopy() const { return canopy_; }
    float meadow() const { return meadow_; }
    size_t homes() const { return map_.homes.size(); }

private:
    struct Home {
        dvec3 pos{0.0}; // ground, m
        float rank = 0.0f; // 0..1: flies while the strength is above it
        u64 seed = 0;
    };
    struct Map {
        dvec2 center{0.0};
        float moisture = 0.5f, canopy = 0.0f, meadow = 0.0f;
        std::vector<Home> homes;
    };
    static Map read(dvec2 center, const PlaceFn& place);

    struct WetMap {
        dvec2 corner{0.0};
        std::vector<Wet> cells;
        float share = 0.0f;
    };
    static WetMap readWet(dvec2 observer, const WetFn& wet);
    WetMap wet_;
    std::future<WetMap> mistPending_;
    bool mistValid_ = false;
    float wetShare_ = 0.0f;
    std::array<float, FogSurface::SIZE * FogSurface::SIZE> mistTop_{};
    FogSurface mistSurface_;

    Map map_;
    std::future<Map> pending_;
    bool valid_ = false;
    float moisture_ = 0.5f, canopy_ = 0.0f, meadow_ = 0.0f;
};

} // namespace vox
