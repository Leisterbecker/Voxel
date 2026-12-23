#pragma once
// The land around a far place as a height field, for the view through a portal (D-R24): a fine grid of the real terrain
// near the place (ground, water, colors, woods) and a coarse one of the broad terrain behind it. Pure CPU function of the
// generator; takes a second or two, so it runs in a job.
#include "core/Types.hpp"

#include <vector>

namespace vox {

class WorldGenerator;

struct FarView {
    static constexpr int NEAR = 160, FAR = 128;             // cells along an edge; must match portal.glsl
    static constexpr float NEAR_CELL = 4.0f, FAR_CELL = 96.0f; // m
    enum class Kind { Land, Cave, Water }; // Cave: under the ground, Water: under water; no view of the land there

    dvec3 place{0.0};      // m: the place, all heights are relative to its altitude
    Kind kind = Kind::Land;
    vec2 nearCorner{0.0f}; // m, relative to the place: cell (0, 0) of the grids
    vec2 farCorner{0.0f};
    vec3 landColor{0.2f};  // mean color of the ground nearby (linear), for the far grid
    float temperature = 10.0f; // deg C at the place, mean of this time of the year
    float snowLine = 1e6f; // m above the place: snow lies above it at this time of the year
    // Two words per cell: height (float bits, m, water surface on water), color (sRGB-like rgb8 of the linear color's square
    // root; a: height of the woods in dm, 255 = water). First the near grid, then the far one.
    std::vector<u32> cells;

    // `place` in level-0 voxels (ground at the portal), `yearPhase` 0 = midwinter.
    static FarView build(const WorldGenerator& gen, dvec3 place, float yearPhase);
};

} // namespace vox
