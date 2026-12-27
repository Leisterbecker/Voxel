#pragma once
// Ice on open water and hoarfrost (D-W25): both depend on the air temperature of the last days and so on the altitude.
// The weather simulation integrates them in the altitude bands of the phenology; the renderer draws them
// (frostAt / iceThickness in shaders/atmosphere.glsl) and the physics lets bodies walk on ice that is thick enough.
#include "core/Types.hpp"
#include "world/Materials.hpp"
#include "world/Phenology.hpp"
#include "world/SeaIce.hpp"

#include <algorithm>

namespace vox {

struct FrostProfile {
    static constexpr int SIZE = PhenologyProfile::SIZE;
    float ice[SIZE] = {};   // m of ice on still water
    float frost[SIZE] = {}; // 0..1 hoarfrost
    float icicles[SIZE] = {}; // 0..1 length of icicles (D-W26)
    float base = 0.0f, step = 150.0f; // altitude (m) of band 0 and between bands
    // Flowing water freezes later and thinner; ice carries a person from `carry` m on.
    float flowShare = 0.6f, flowDelay = 0.08f, carry = 0.06f;
    SeaIceField sea;       // the sea freezes on its own terms (D-W45)
    float seaHere = 0.0f;  // m of ice on the sea around the observer, averaged over floes and open water

    void fill(float iceMeters, float frostAmount, float icicleAmount) {
        std::fill(std::begin(ice), std::end(ice), iceMeters);
        std::fill(std::begin(frost), std::end(frost), frostAmount);
        std::fill(std::begin(icicles), std::end(icicles), icicleAmount);
    }
    float at(const float (&v)[SIZE], float altitude) const {
        const float c = std::clamp((altitude - base) / step, 0.0f, static_cast<float>(SIZE - 1));
        const int i = std::min(static_cast<int>(c), SIZE - 2);
        return v[i] + (v[i + 1] - v[i]) * (c - static_cast<float>(i));
    }
    float flowing(float still) const { return std::max(still * flowShare - flowDelay, 0.0f); }
    // Ice (m) on water of a material (MaterialDef flags) at an altitude; 0 for warm water (springs, caves) and lava.
    float iceOn(u32 flags, float altitude) const {
        if ((flags & (MAT_FREEZES | MAT_FLOWS)) == 0) return 0.0f;
        if ((flags & MAT_FLOWS) != 0 && sea.isSea(altitude)) return seaHere;
        const float still = at(ice, altitude);
        return (flags & MAT_FLOWS) != 0 ? flowing(still) : still;
    }
    bool carries(u32 flags, float altitude) const {
        return (flags & (MAT_FREEZES | MAT_FLOWS)) != 0 && iceOn(flags, altitude) >= carry;
    }
};

} // namespace vox
