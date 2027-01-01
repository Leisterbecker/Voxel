#pragma once
// Light in the air of caves (D-H39): the emissive boxes near the camera poured into a coarse grid of cells. The shader
// glow.comp spreads it through the open air on the GPU, volumetric.comp shows it in the haze.

#include "core/Types.hpp"
#include "render/GpuWorld.hpp"

#include <vector>

namespace vox {

struct CaveGlow {
    // Must match caveair.glsl.
    static constexpr int X = 80, Y = 40, Z = 80, CELLS = X * Y * Z;
    static constexpr int CELL = 16; // level-0 voxels

    // Lowest cell of the window around the camera (absolute voxels).
    static i64vec3 window(const dvec3& eye);
    // Emission per cell (RGB9E5, toroidal by absolute cell) of the boxes in the window.
    static void pour(const std::vector<GpuWorld::LightBox>& lights, const std::vector<GpuMaterial>& materials, const i64vec3& lo, u32* out);
};

} // namespace vox
