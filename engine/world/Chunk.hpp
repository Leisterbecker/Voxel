#pragma once
// Cubic chunk of 32^3 voxels, split into 4^3 bricks of 8^3 voxels.
// Each brick is either uniform (a single material, often air) or dense (512 materials).
// The same layout is mirrored on the GPU, which lets the ray marcher skip empty space.
#include "core/Types.hpp"

#include <array>
#include <memory>
#include <vector>

namespace vox {

using MaterialId = u16;
using BiomeId = u16; // surface biome or micro-biome (D-G53)
constexpr MaterialId AIR = 0;

constexpr int CHUNK_SIZE = 32;
constexpr int CHUNK_VOLUME = CHUNK_SIZE * CHUNK_SIZE * CHUNK_SIZE;
constexpr int BRICK_SIZE = 8;
constexpr int BRICK_VOLUME = BRICK_SIZE * BRICK_SIZE * BRICK_SIZE;
constexpr int BRICKS_PER_AXIS = CHUNK_SIZE / BRICK_SIZE;
constexpr int BRICKS_PER_CHUNK = BRICKS_PER_AXIS * BRICKS_PER_AXIS * BRICKS_PER_AXIS;
constexpr int MAX_LEVELS = 8;

inline int voxelIndex(int x, int y, int z) { return x + y * CHUNK_SIZE + z * CHUNK_SIZE * CHUNK_SIZE; }
inline int brickIndex(int bx, int by, int bz) { return bx + by * BRICKS_PER_AXIS + bz * BRICKS_PER_AXIS * BRICKS_PER_AXIS; }
inline int inBrickIndex(int x, int y, int z) { return x + y * BRICK_SIZE + z * BRICK_SIZE * BRICK_SIZE; }

struct Brick {
    std::array<MaterialId, BRICK_VOLUME> v;
};

class Chunk {
public:
    Chunk() { uniform_.fill(AIR); }

    // Build from a flat 32^3 array (x fastest, then y, then z).
    static std::unique_ptr<Chunk> fromDense(const MaterialId* voxels);
    void toDense(MaterialId* out) const;

    MaterialId get(int x, int y, int z) const {
        const int b = brickIndex(x >> 3, y >> 3, z >> 3);
        if (const Brick* br = dense_[b].get()) return br->v[inBrickIndex(x & 7, y & 7, z & 7)];
        return uniform_[b];
    }
    void set(int x, int y, int z, MaterialId m);

    bool isBrickDense(int b) const { return dense_[b] != nullptr; }
    MaterialId brickUniform(int b) const { return uniform_[b]; }
    const Brick* brick(int b) const { return dense_[b].get(); }

    // Collapse dense bricks that became uniform. Returns true if the whole chunk is uniform.
    bool optimize();
    bool isUniform(MaterialId& material) const;
    int denseBrickCount() const;
    std::unique_ptr<Chunk> clone() const;
    bool same(const Chunk& other) const; // brick by brick (a uniform brick stored densely counts as different)

private:
    std::array<MaterialId, BRICKS_PER_CHUNK> uniform_;
    std::array<std::unique_ptr<Brick>, BRICKS_PER_CHUNK> dense_;
};

} // namespace vox
