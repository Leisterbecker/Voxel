#include "world/Chunk.hpp"

#include <algorithm>

namespace vox {

std::unique_ptr<Chunk> Chunk::fromDense(const MaterialId* voxels) {
    auto chunk = std::make_unique<Chunk>();
    for (int bz = 0; bz < BRICKS_PER_AXIS; ++bz)
        for (int by = 0; by < BRICKS_PER_AXIS; ++by)
            for (int bx = 0; bx < BRICKS_PER_AXIS; ++bx) {
                const int b = brickIndex(bx, by, bz);
                const MaterialId first = voxels[voxelIndex(bx * 8, by * 8, bz * 8)];
                bool uniform = true;
                for (int z = 0; z < 8 && uniform; ++z)
                    for (int y = 0; y < 8 && uniform; ++y) {
                        const MaterialId* row = voxels + voxelIndex(bx * 8, by * 8 + y, bz * 8 + z);
                        for (int x = 0; x < 8; ++x)
                            if (row[x] != first) {
                                uniform = false;
                                break;
                            }
                    }
                if (uniform) {
                    chunk->uniform_[b] = first;
                    continue;
                }
                auto brick = std::make_unique<Brick>();
                for (int z = 0; z < 8; ++z)
                    for (int y = 0; y < 8; ++y) {
                        const MaterialId* row = voxels + voxelIndex(bx * 8, by * 8 + y, bz * 8 + z);
                        std::copy(row, row + 8, brick->v.data() + inBrickIndex(0, y, z));
                    }
                chunk->dense_[b] = std::move(brick);
            }
    return chunk;
}

void Chunk::toDense(MaterialId* out) const {
    for (int z = 0; z < CHUNK_SIZE; ++z)
        for (int y = 0; y < CHUNK_SIZE; ++y)
            for (int x = 0; x < CHUNK_SIZE; ++x) out[voxelIndex(x, y, z)] = get(x, y, z);
}

void Chunk::set(int x, int y, int z, MaterialId m) {
    const int b = brickIndex(x >> 3, y >> 3, z >> 3);
    Brick* br = dense_[b].get();
    if (!br) {
        if (uniform_[b] == m) return;
        auto fresh = std::make_unique<Brick>();
        fresh->v.fill(uniform_[b]);
        br = fresh.get();
        dense_[b] = std::move(fresh);
    }
    br->v[inBrickIndex(x & 7, y & 7, z & 7)] = m;
}

bool Chunk::optimize() {
    for (int b = 0; b < BRICKS_PER_CHUNK; ++b) {
        if (!dense_[b]) continue;
        const auto& v = dense_[b]->v;
        if (std::all_of(v.begin(), v.end(), [&](MaterialId m) { return m == v[0]; })) {
            uniform_[b] = v[0];
            dense_[b].reset();
        }
    }
    MaterialId m;
    return isUniform(m);
}

bool Chunk::isUniform(MaterialId& material) const {
    for (int b = 0; b < BRICKS_PER_CHUNK; ++b)
        if (dense_[b] || uniform_[b] != uniform_[0]) return false;
    material = uniform_[0];
    return true;
}

int Chunk::denseBrickCount() const {
    int n = 0;
    for (const auto& d : dense_) n += d ? 1 : 0;
    return n;
}

std::unique_ptr<Chunk> Chunk::clone() const {
    auto c = std::make_unique<Chunk>();
    c->uniform_ = uniform_;
    for (int b = 0; b < BRICKS_PER_CHUNK; ++b)
        if (dense_[b]) c->dense_[b] = std::make_unique<Brick>(*dense_[b]);
    return c;
}

bool Chunk::same(const Chunk& o) const {
    for (int b = 0; b < BRICKS_PER_CHUNK; ++b) {
        if (!dense_[b] != !o.dense_[b]) return false;
        if (dense_[b] ? dense_[b]->v != o.dense_[b]->v : uniform_[b] != o.uniform_[b]) return false;
    }
    return true;
}

} // namespace vox
