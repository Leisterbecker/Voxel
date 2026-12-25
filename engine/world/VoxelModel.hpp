#pragma once
// Sparse voxel model (trees, houses, ruins, imported MagicaVoxel files).
// Stored as 8^3 bricks; only bricks containing voxels use memory.
// Models are baked once at startup, then stamped into chunks during generation.
#include "core/Hash.hpp"
#include "core/Types.hpp"
#include "world/Chunk.hpp"

#include <vector>

namespace vox {

class VoxelModel {
public:
    VoxelModel() = default;
    VoxelModel(ivec3 size, ivec3 anchor, const std::vector<MaterialId>& dense);

    ivec3 size() const { return size_; }
    ivec3 anchor() const { return anchor_; } // model coords of the placement point
    MaterialId get(int x, int y, int z) const {
        if (x < 0 || y < 0 || z < 0 || x >= size_.x || y >= size_.y || z >= size_.z) return AIR;
        const int bi = brickIdx_[(x >> 3) + (y >> 3) * bdims_.x + (z >> 3) * bdims_.x * bdims_.y];
        if (bi < 0) return AIR;
        return bricks_[bi].v[inBrickIndex(x & 7, y & 7, z & 7)];
    }
    // True if the 8^3 brick at brick coords (bx,by,bz) contains no voxels.
    bool brickEmpty(int bx, int by, int bz) const {
        if (bx < 0 || by < 0 || bz < 0 || bx >= bdims_.x || by >= bdims_.y || bz >= bdims_.z) return true;
        return brickIdx_[bx + by * bdims_.x + bz * bdims_.x * bdims_.y] < 0;
    }

    // Adds places for icicles (D-W26): columns of `icicle` hanging from the undersides of eaves and overhangs that are
    // open to the sky on one side, up to `length` voxels down, in a `share` of the columns.
    VoxelModel withIcicles(MaterialId icicle, int length, float share, u64 seed) const;

    // Half resolution copy (used for coarser levels of detail).
    // A coarse voxel is filled from `keep` of its 8 cells on; 2 saves thin leaves (palm fronds, D-G42).
    VoxelModel downsample(int keep = 3) const;
    size_t memoryBytes() const { return bricks_.size() * sizeof(Brick) + brickIdx_.size() * 4; }
    bool empty() const { return bricks_.empty(); }

private:
    ivec3 size_{0};
    ivec3 anchor_{0};
    ivec3 bdims_{0};
    std::vector<int> brickIdx_;
    std::vector<Brick> bricks_;
};

// Dense scratch grid with drawing helpers, used by procedural model generators.
// Coordinates are relative to the anchor (0,0,0) = placement point on the ground.
//
// Generators draw in *design units* of 0.1 m (decimeters), independent of the world's voxel size. The builder
// rasterizes at the real voxel size: `scale` = actual voxels per design unit (0.1 m / voxelSize). Primitives
// (box, blob, capsule) are rasterized per actual voxel, so curved shapes get finer with smaller voxels;
// set/get address whole design cells (a design cell covers scale^3 voxels).
class ModelBuilder {
public:
    ModelBuilder(ivec3 minCorner, ivec3 maxCorner, float scale = 1.0f);

    float scale() const { return scale_; }

    void set(ivec3 p, MaterialId m) { fillCell(p, m, false); }
    void setIfAir(ivec3 p, MaterialId m) { fillCell(p, m, true); }
    MaterialId get(ivec3 p) const {
        const ivec3 v = ivec3(glm::floor((vec3(p) + 0.5f) * scale_));
        return insideV(v) ? data_[index(v)] : AIR;
    }
    ivec3 minCorner() const { return min_; }
    ivec3 maxCorner() const { return max_; }

    void box(ivec3 a, ivec3 b, MaterialId m, bool onlyAir = false); // inclusive corners
    // Organic blob: ellipsoid whose surface is displaced by value noise.
    void blob(vec3 center, vec3 radius, MaterialId m, float noiseAmp, float noiseFreq, u64 seed,
              bool onlyAir = true, float holeChance = 0.0f, MaterialId alt = AIR, float altFreq = 0.0f,
              float cutBelow = -2.0f); // cutBelow: drop voxels with normalized (y - c.y) / r.y below this
    void capsule(vec3 a, vec3 b, float ra, float rb, MaterialId m, bool onlyAir = false);

    // Generic per-voxel fill over the design-space box [lo, hi]: f(designPos) returns a material or AIR (skip).
    template <class F> void field(vec3 lo, vec3 hi, F&& f, bool onlyAir = false) {
        const ivec3 vlo = glm::max(toVoxLo(lo), vmin_), vhi = glm::min(toVoxLo(hi), vmax_ - 1);
        for (int z = vlo.z; z <= vhi.z; ++z)
            for (int y = vlo.y; y <= vhi.y; ++y)
                for (int x = vlo.x; x <= vhi.x; ++x) {
                    const MaterialId m = f((vec3(x, y, z) + 0.5f) / scale_);
                    if (m != AIR) put({x, y, z}, m, onlyAir);
                }
    }

    // Per-voxel edit over the design-space box [lo, hi]: f(designPos, material) returns the new material (AIR carves).
    template <class F> void edit(vec3 lo, vec3 hi, F&& f) {
        const ivec3 vlo = glm::max(toVoxLo(lo), vmin_), vhi = glm::min(toVoxLo(hi), vmax_ - 1);
        for (int z = vlo.z; z <= vhi.z; ++z)
            for (int y = vlo.y; y <= vhi.y; ++y)
                for (int x = vlo.x; x <= vhi.x; ++x) {
                    MaterialId& d = data_[index({x, y, z})];
                    d = f((vec3(x, y, z) + 0.5f) / scale_, d);
                }
    }

    // Removes every voxel on the positive side of the plane dot(p, n) > d (design units).
    void cutPlane(vec3 n, float d) {
        for (int z = vmin_.z; z < vmax_.z; ++z)
            for (int y = vmin_.y; y < vmax_.y; ++y)
                for (int x = vmin_.x; x < vmax_.x; ++x)
                    if (glm::dot((vec3(x, y, z) + 0.5f) / scale_, n) > d) data_[index({x, y, z})] = AIR;
    }

    VoxelModel build() const; // crops to content, anchor stays at (0,0,0) in builder space

private:
    void fillCell(ivec3 p, MaterialId m, bool onlyAir);
    void put(ivec3 v, MaterialId m, bool onlyAir) {
        if (!insideV(v)) return;
        MaterialId& d = data_[index(v)];
        if (!onlyAir || d == AIR) d = m;
    }
    bool insideV(ivec3 v) const {
        return v.x >= vmin_.x && v.y >= vmin_.y && v.z >= vmin_.z && v.x < vmax_.x && v.y < vmax_.y && v.z < vmax_.z;
    }
    // Actual voxel range covering design coordinates [lo, hi) (lo inclusive, hi exclusive).
    ivec3 toVoxLo(vec3 d) const { return ivec3(glm::floor(d * scale_)); }
    size_t index(ivec3 v) const {
        const ivec3 q = v - vmin_;
        return static_cast<size_t>(q.x) + static_cast<size_t>(q.y) * dims_.x +
               static_cast<size_t>(q.z) * dims_.x * dims_.y;
    }
    ivec3 min_, max_;   // design units
    ivec3 vmin_, vmax_; // actual voxels
    ivec3 dims_;
    float scale_;
    std::vector<MaterialId> data_;
};

// Smooth 3D value noise in [-1, 1] (cheap, deterministic; for shapes and textures).
float valueNoise3(vec3 p, u64 seed);

} // namespace vox
