#pragma once
// Site conditions (D-G5): what a plant "sees" at a spot. Derived per column from climate, hydrology and terrain, so
// vegetation can follow natural causes (alders by streams, pines on sand, ferns on shady north slopes) instead of
// fixed biome densities. Everything is a pure function of the position (WorldGenerator::siteAt).
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

enum class Soil : u8 { Loam, Sand, Rock, Peat, Count };
const char* soilName(Soil s); // "loam", "sand", "rock", "peat"

struct SiteInfo {
    float moisture = 0.5f;  // 0 dry .. 1 waterlogged: climate, nearness to water, drainage, aspect, soil
    float sand = 0.0f;      // 0..1 sandy soil (sand plains, river terraces)
    float rock = 0.0f;      // 0..1 shallow, rocky soil (steep slopes)
    float peat = 0.0f;      // 0..1 peat (silted-up wet basins)
    float north = 0.0f;     // -1 south-facing .. 1 north-facing (0 on flat ground); north is -z
    float slope = 0.0f;     // coarse terrain gradient (rise per horizontal distance, ~16 m baseline)
    float flow = 0.0f;      // 0..1 drainage: ridges 0, hollows and valley floors towards 1
    float waterDist = 1e9f; // m to the nearest stream, river or lake (1e9 beyond ~100 m)
    float aboveWater = 1e9f; // m above the nearest water surface (river/lake/sea level)
    Soil soil = Soil::Loam;  // dominant soil
    float scree = 0.0f;      // 0..1 foot of a steep slope (D-G8)
    float edge = 0.0f;       // 0..1 closeness to a border between forest and open land (D-G8); only computed where a
                             // rule asks for it (WorldGenerator::edgeAt), else 0
    float position = 0.0f;   // place on the hill (D-G50): 1 crest, about 0 on the slope and in the plain, -1 foot, hollow
    float age = 0.5f;        // 0..1 stand age (D-G9): young growth after a disturbance .. old-growth forest
};

// Preference of a structure (or a ground patch) for a site: soft windows on site values. JSON:
//   "site": { "moisture": [0.6, 1.0], "sand": [0.5, 1], "north": [-1, -0.2], "waterDist": [0, 25], "scree": [0.4, 1],
//             "edge": [0.3, 1],
//             "inside": 2.0, "outside": 0.1 }
// Each window is [lo, hi] or [lo, hi, soft] (soft edge width; default 0.12, waterDist 8 m). The density factor is
// mix(outside, inside, w) with w the smallest window membership. Missing keys don't restrict.
struct SiteRule {
    bool active = false;
    vec3 moisture{-1, 2, 0.12f}, sand{-1, 2, 0.12f}, rock{-1, 2, 0.12f}, peat{-1, 2, 0.12f}, north{-2, 2, 0.12f};
    vec3 waterDist{-1, 1e12f, 8.0f};
    vec3 scree{-1, 2, 0.12f}, edge{-1, 2, 0.12f}, age{-1, 2, 0.12f}, position{-2, 2, 0.12f};
    bool usesEdge = false; // the edge value is costly: only computed for rules that have an "edge" window
    float inside = 1.0f, outside = 0.15f;

    void parse(const nlohmann::json& j); // the "site" object
    float membership(const SiteInfo& s) const; // 0..1
    float factor(const SiteInfo& s) const { return active ? outside + (inside - outside) * membership(s) : 1.0f; }
};

} // namespace vox
