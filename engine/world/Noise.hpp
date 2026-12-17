#pragma once
// Thin wrapper around FastNoise2 node trees, configured from JSON.
//
// A noise entry in worldgen.json looks like
//   { "type": "fbm", "frequency": 0.002, "octaves": 5, "gain": 0.5, "lacunarity": 2.0,
//     "warp": { "amplitude": 40, "frequency": 0.004 } }
// or { "encoded": "<string from FastNoise2 NoiseTool>", "frequency": 0.002 }.
// Frequencies are in 1/meters; sample positions are given in level-0 voxel coords.
#include "core/Types.hpp"

#include <FastNoise/FastNoise.h>
#include <nlohmann/json_fwd.hpp>

namespace vox {

class NoiseField {
public:
    NoiseField() = default;
    NoiseField(const nlohmann::json& def, int seed, float voxelSize);

    // Grid of nx*nz samples at voxel coords (x0 + i*step, z0 + j*step). x0, z0 must be multiples of step.
    void grid2D(float* out, i64 x0, i64 z0, int nx, int nz, int step) const;
    // Grid of n^3 samples at (x0 + i*step, ...). Output index: x + y*n + z*n*n.
    void grid3D(float* out, i64 x0, i64 y0, i64 z0, int n, int step) const;
    // `count` arbitrary points (voxel coords).
    void positions3D(float* out, int count, const double* x, const double* y, const double* z) const;
    float point2D(double x, double z) const;
    float point3D(double x, double y, double z) const;

private:
    FastNoise::SmartNode<> node_;
    float scale_ = 1.0f; // frequency * voxelSize: noise units per voxel
    int seed_ = 0;
};

} // namespace vox
