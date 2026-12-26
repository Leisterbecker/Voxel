#pragma once
// Ice on the sea (D-W45). Salt water freezes at about -1.8 deg C, and the sea keeps the warmth of summer for weeks: so it
// freezes long after the lakes and only where the winter is cold and long. The state follows the air at sea level: the
// water cools down, a skin of ice forms, thickens with the square root of the frost sum; in spring it thins and breaks up
// into floes until open water is left. SeaIceField carries the state around the observer; whether a place lies on a floe
// is a pure function of the voxel column (twin of shaders/seaice.glsl), so bodies stand exactly on what one sees.
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

struct SeaIceParams {
    float freezeAt = -1.8f;      // deg C
    float waterLagDays = 45.0f;  // the upper layer of the sea follows the air (real days)
    float growth = 0.026f;       // m per sqrt(deg C day)
    float melt = 0.0045f;        // m per deg C day
    float maxIce = 3.0f;         // m
    float breakUp = 1.5f;        // share of floes left ~ (ice left)^breakUp
    float closing = 60.0f;       // deg C days of frost until open leads have closed
    float stormWind = 11.0f, stormOpening = 0.05f; // m/s from which leads open, share per real day at twice that
    float carry = 0.10f;         // m that carries a person
    float floeSize = 150.0f;     // m of the largest floes
    void load(const nlohmann::json& j);
};

struct SeaIceState {
    float water = 5.0f; // deg C of the upper layer
    float ice = 0.0f;   // m
    float open = 1.0f;  // 0 = closed sheet .. 1 = only water between the last floes

    // `air`: deg C at sea level, `days`: real days.
    void step(const SeaIceParams& p, float air, float wind, float days);
    // Thickness (m); below 0 how far the water is from freezing, so the edge of the ice can be found between two places.
    float level(const SeaIceParams& p) const { return ice > 0.0f ? ice : -0.04f * glm::max(water - p.freezeAt, 0.0f); }
    // After some years of the mean seasons only (`phase` 0 = midwinter), without weather.
    static SeaIceState season(const SeaIceParams& p, float mean, float amplitude, float phase);
};

struct SeaIceField {
    float level = -1.0f, open = 0.0f;         // at `ref`
    vec2 levelAcross{0.0f}, openAcross{0.0f}; // change per m along x and z
    dvec2 ref{0.0};                           // world xz (m)
    float carry = 0.10f, floeSize = 150.0f;
    float seaLevel = 0.0f; // m
    bool operator==(const SeaIceField&) const = default;

    // Flowing water at this altitude (m, of the voxel or its top) is the sea or a river mouth, not a river.
    bool isSea(double altitude) const { return altitude > seaLevel - 0.35 && altitude < seaLevel + 0.15; }
    bool any(double reach) const { return level + (glm::abs(levelAcross.x) + glm::abs(levelAcross.y)) * static_cast<float>(reach) > -0.05f; }
    float thickness(dvec2 xz) const; // m
    float openAt(dvec2 xz) const;    // 0..1
    struct Floe {
        float edge = 1e9f; // m a voxel column lies inside its floe, below 0 between the floes
        float seam = 1e9f; // m to the nearest seam that has not opened yet
        float tone = 0.0f; // 0..1, its own shade
    };
    // Plates of `floeSize` break into smaller ones as the sheet opens, some early, some late: so large floes lie
    // among smaller ones and rubble.
    Floe floe(i64vec2 column, double voxelSize) const;
    // Ice that carries under this column?
    bool carries(i64vec2 column, double voxelSize) const;
};

} // namespace vox
