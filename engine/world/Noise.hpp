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
    // Seamless noise on a torus of `periodX` x `periodZ` meters (planet map, D-G17): the plane is wrapped into 4D
    // (two circles), so the field repeats without a seam. `count` points at meters (x[i], z[i]). Needs a noise with
    // "base": "simplex" (OpenSimplex2 ignores the fourth axis in this FastNoise2 version).
    void torus2D(float* out, int count, const double* x, const double* z, double periodX, double periodZ) const;
    float point3D(double x, double y, double z) const;

private:
    FastNoise::SmartNode<> node_;
    float scale_ = 1.0f; // frequency * voxelSize: noise units per voxel
    double frequency_ = 0.01; // noise units per meter
    int seed_ = 0;
};

} // namespace vox
