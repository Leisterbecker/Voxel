#pragma once
// Water stage (D-W51): rivers and lakes rise after long rain and snowmelt and fall in a drought. One number, the stage (m
// above the normal level), moves them all; what it means at a place comes from the drainage: `Hydrology` knows for every
// spot of a valley which water it belongs to. The ground, biomes and plants stay as they are.
#include "core/Types.hpp"

#include <algorithm>

namespace vox {

// The water a chunk was made with, all in m above the normal levels: rivers and what is left of their last flood (D-W51), the
// sea and the line its last storm surge reached (D-W55).
struct WaterState {
    float stage = 0.0f, mark = 0.0f;
    float sea = 0.0f, seaMark = 0.0f;
};

struct WaterStage {
    static constexpr float LOW = -0.9f, HIGH = 2.0f; // m: the stage never leaves this range
    static constexpr float SURGE = 4.5f;             // m: the highest storm surge (D-W55)
    static constexpr float EBB = -1.8f;              // m: the lowest tide (D-W56)
    static constexpr float SURGE_REACH = 650.0f;     // m: so far it runs into level land at most

    float base = -1e30f; // voxels: level of the water this place belongs to, without a stage; -inf = none near
    float dip = 0.0f;    // m the ground water beside a bank stays below it while the bank holds
    float gain = 0.0f, low = 0.0f; // share of a rise and of a fall that arrives here, 0..1
    bool own = false;    // in the bed of that water: its surface itself moves
    // Storm surge (D-W55), m above the sea: from this height on the sea arrives here (the lowest way over dunes and banks), and
    // how much of it is lost on the way inland. 0 in the sea itself.
    float seaSill = 99.0f, seaLoss = 0.0f;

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
    // Surface with a sea (its level in voxels) that stands `rise` m higher.
    float seaSurface(float sea, float rise, float voxelSize) const {
        return sea + (rise - seaLoss - 2.0f * std::max(seaSill - rise, 0.0f)) / voxelSize; // dives into the ground at its edge
    }
    // Low tide (D-W56): the sea falls by -`rise` m, and all water near its level with it, less and less further up. A function of
    // the level alone, so waters that meet still meet; a river sinks into its channel, a brook seeps away on the beach.
    static float ebb(float level, float sea, float rise, float voxelSize) {
        return rise < 0.0f ? level + rise / voxelSize * std::clamp(1.0f + (level - sea) * voxelSize / (2.0f * rise), 0.0f, 1.0f) : level;
    }
    float surface(float water, float ground, const WaterState& now, float sea, float voxelSize) const {
        const float s = surface(water, ground, now.stage, voxelSize);
        if (now.sea <= 0.0f) return ebb(s, sea, now.sea, voxelSize);
        if (water <= sea && ground < sea) return std::max(s, sea + now.sea / voxelSize); // the sea itself, up to the foot of a cliff
        if (seaSill > SURGE + 1.0f) return s;
        const float in = seaSurface(sea, now.sea, voxelSize);
        return in > std::max(s, ground) ? in : s;
    }
};

} // namespace vox
