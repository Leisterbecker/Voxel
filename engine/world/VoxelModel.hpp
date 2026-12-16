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

    // Half resolution copy (used for coarser levels of detail).
    VoxelModel downsample() const;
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
class ModelBuilder {
public:
    ModelBuilder(ivec3 minCorner, ivec3 maxCorner);

    void set(ivec3 p, MaterialId m) {
        if (inside(p)) data_[index(p)] = m;
    }
    void setIfAir(ivec3 p, MaterialId m) {
        if (inside(p) && data_[index(p)] == AIR) data_[index(p)] = m;
    }
    MaterialId get(ivec3 p) const { return inside(p) ? data_[index(p)] : AIR; }
    bool inside(ivec3 p) const {
        return p.x >= min_.x && p.y >= min_.y && p.z >= min_.z && p.x < max_.x && p.y < max_.y && p.z < max_.z;
    }
    ivec3 minCorner() const { return min_; }
    ivec3 maxCorner() const { return max_; }

    void box(ivec3 a, ivec3 b, MaterialId m, bool onlyAir = false); // inclusive corners
    // Organic blob: ellipsoid whose surface is displaced by value noise.
    void blob(vec3 center, vec3 radius, MaterialId m, float noiseAmp, float noiseFreq, u64 seed,
              bool onlyAir = true, float holeChance = 0.0f, MaterialId alt = AIR, float altFreq = 0.0f);
    void capsule(vec3 a, vec3 b, float ra, float rb, MaterialId m, bool onlyAir = false);

    VoxelModel build() const; // crops to content, anchor stays at (0,0,0) in builder space

private:
    size_t index(ivec3 p) const {
        const ivec3 q = p - min_;
        return static_cast<size_t>(q.x) + static_cast<size_t>(q.y) * dims_.x +
               static_cast<size_t>(q.z) * dims_.x * dims_.y;
    }
    ivec3 min_, max_, dims_;
    std::vector<MaterialId> data_;
};

// Smooth 3D value noise in [-1, 1] (cheap, deterministic; for shapes and textures).
float valueNoise3(vec3 p, u64 seed);

} // namespace vox
