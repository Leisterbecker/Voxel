#pragma once
// Water stage (D-W51): rivers and lakes rise after long rain and snowmelt and fall in a drought. One number, the stage (m
// above the normal level), moves them all; what it means at a place comes from the drainage: `Hydrology` knows for every
// spot of a valley which water it belongs to. The ground, biomes and plants stay as they are.
#include "core/Types.hpp"

#include <algorithm>

namespace vox {

struct WaterStage {
    static constexpr float LOW = -0.9f, HIGH = 2.0f; // m: the stage never leaves this range

    float base = -1e30f; // voxels: level of the water this place belongs to, without a stage; -inf = none near
    float dip = 0.0f;    // m the ground water beside a bank stays below it while the bank holds
    float gain = 0.0f, low = 0.0f; // share of a rise and of a fall that arrives here, 0..1
    bool own = false;    // in the bed of that water: its surface itself moves

    // m by which the water moves here.
    float moves(float stage) const { return stage > 0.0f ? gain * stage : low * stage; }
    // Surface (voxels) at a place with this ground whose normal water is `water` (-inf or below the ground: dry).
    float surface(float water, float ground, float stage, float voxelSize) const {
        if (stage == 0.0f || base < -1e29f) return water;
        const float rise = moves(stage);
        if (own) return base + rise / voxelSize;
        if (rise <= 0.0f) return water;
        // Beside the bed the ground is raised to a low bank (Hydrology). Until the water runs over it nothing stands behind.
        const float t = std::clamp((rise - 0.35f) / 0.35f, 0.0f, 1.0f);
        const float level = base + (rise - dip * (1.0f - t * t * (3.0f - 2.0f * t))) / voxelSize;
        return level > ground ? std::max(level, water) : water;
    }
};

} // namespace vox
