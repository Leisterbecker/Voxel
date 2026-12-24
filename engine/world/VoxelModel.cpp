#include "world/VoxelModel.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vox {

VoxelModel::VoxelModel(ivec3 size, ivec3 anchor, const std::vector<MaterialId>& dense)
    : size_(size), anchor_(anchor) {
    bdims_ = (size + 7) / 8;
    brickIdx_.assign(static_cast<size_t>(bdims_.x) * bdims_.y * bdims_.z, -1);
    for (int bz = 0; bz < bdims_.z; ++bz)
        for (int by = 0; by < bdims_.y; ++by)
            for (int bx = 0; bx < bdims_.x; ++bx) {
                Brick brick;
                brick.v.fill(AIR);
                bool any = false;
                for (int z = 0; z < 8; ++z)
                    for (int y = 0; y < 8; ++y)
                        for (int x = 0; x < 8; ++x) {
                            const ivec3 p(bx * 8 + x, by * 8 + y, bz * 8 + z);
                            if (p.x >= size.x || p.y >= size.y || p.z >= size.z) continue;
                            const MaterialId m = dense[p.x + static_cast<size_t>(p.y) * size.x +
                                                       static_cast<size_t>(p.z) * size.x * size.y];
                            if (m != AIR) {
                                brick.v[inBrickIndex(x, y, z)] = m;
                                any = true;
                            }
                        }
                if (any) {
                    brickIdx_[bx + by * bdims_.x + bz * bdims_.x * bdims_.y] = static_cast<int>(bricks_.size());
                    bricks_.push_back(brick);
                }
            }
}

VoxelModel VoxelModel::withIcicles(MaterialId icicle, int length, float share, u64 seed) const {
    constexpr int CLEARANCE = 4; // voxels of air an eave needs below it
    const ivec3 n = size_;
    std::vector<MaterialId> d(static_cast<size_t>(n.x) * n.y * n.z, AIR);
    std::vector<int> top(static_cast<size_t>(n.x) * n.z, -1); // highest voxel per column
    for (int z = 0; z < n.z; ++z)
        for (int y = 0; y < n.y; ++y)
            for (int x = 0; x < n.x; ++x)
                if (const MaterialId m = get(x, y, z); m != AIR) {
                    d[x + static_cast<size_t>(y) * n.x + static_cast<size_t>(z) * n.x * n.y] = m;
                    top[x + static_cast<size_t>(z) * n.x] = y;
                }
    size_t added = 0;
    for (int z = 0; z < n.z; ++z)
        for (int x = 0; x < n.x; ++x) {
            if (hashToFloat(hash2(x, z, seed)) >= share) continue;
            // The lowest neighbor column decides which undersides are open to the sky.
            int low = 1 << 30;
            for (const ivec2 o : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)}) {
                const ivec2 q(x + o.x, z + o.y);
                low = std::min(low, q.x < 0 || q.y < 0 || q.x >= n.x || q.y >= n.z ? -1 : top[q.x + static_cast<size_t>(q.y) * n.x]);
            }
            for (int y = top[x + static_cast<size_t>(z) * n.x]; y > CLEARANCE; --y) {
                if (low > y - CLEARANCE) break; // everything further down lies behind the neighbor as well
                if (get(x, y, z) == AIR || get(x, y - 1, z) != AIR) continue;
                int free = 1;
                while (free < length && y - 1 - free >= 0 && get(x, y - 1 - free, z) == AIR) ++free;
                if (free < CLEARANCE) continue;
                for (int k = 1; k <= free; ++k)
                    d[x + static_cast<size_t>(y - k) * n.x + static_cast<size_t>(z) * n.x * n.y] = icicle;
                ++added;
            }
        }
    return added > 0 ? VoxelModel(size_, anchor_, d) : *this;
}

VoxelModel VoxelModel::downsample(int keep) const {
    const ivec3 ns = glm::max((size_ + 1) / 2, ivec3(1));
    std::vector<MaterialId> dense(static_cast<size_t>(ns.x) * ns.y * ns.z, AIR);
    for (int z = 0; z < ns.z; ++z)
        for (int y = 0; y < ns.y; ++y)
            for (int x = 0; x < ns.x; ++x) {
                std::array<MaterialId, 8> mats{};
                int count = 0;
                for (int i = 0; i < 8; ++i) {
                    const MaterialId m = get(x * 2 + (i & 1), y * 2 + ((i >> 1) & 1), z * 2 + (i >> 2));
                    if (m != AIR) mats[count++] = m;
                }
                if (count < keep) continue;
                MaterialId best = mats[0];
                int bestN = 0;
                for (int i = 0; i < count; ++i) {
                    const int n = static_cast<int>(std::count(mats.begin(), mats.begin() + count, mats[i]));
                    if (n > bestN) {
                        bestN = n;
                        best = mats[i];
                    }
                }
                dense[x + static_cast<size_t>(y) * ns.x + static_cast<size_t>(z) * ns.x * ns.y] = best;
            }
    return VoxelModel(ns, anchor_ / 2, dense);
}

ModelBuilder::ModelBuilder(ivec3 minCorner, ivec3 maxCorner, float scale)
    : min_(minCorner), max_(maxCorner), scale_(scale) {
    vmin_ = ivec3(glm::floor(vec3(min_) * scale_));
    vmax_ = ivec3(glm::ceil(vec3(max_) * scale_));
    dims_ = vmax_ - vmin_;
    data_.assign(static_cast<size_t>(dims_.x) * dims_.y * dims_.z, AIR);
}

// Fills every voxel whose center lies in the design cell p (with scale >= 1 that is a scale^3 block; with
// scale < 1 only every 1/scale-th cell owns a voxel).
void ModelBuilder::fillCell(ivec3 p, MaterialId m, bool onlyAir) {
    if (scale_ == 1.0f) {
        put(p, m, onlyAir);
        return;
    }
    const ivec3 lo = ivec3(glm::ceil(vec3(p) * scale_ - 0.5f));
    const ivec3 hi = ivec3(glm::ceil(vec3(p + 1) * scale_ - 0.5f)); // exclusive
    for (int z = lo.z; z < hi.z; ++z)
        for (int y = lo.y; y < hi.y; ++y)
            for (int x = lo.x; x < hi.x; ++x) put({x, y, z}, m, onlyAir);
}

void ModelBuilder::box(ivec3 a, ivec3 b, MaterialId m, bool onlyAir) {
    const vec3 lo = vec3(glm::min(a, b)), hi = vec3(glm::max(a, b) + 1); // design range [lo, hi)
    const ivec3 vlo = glm::max(ivec3(glm::ceil(lo * scale_ - 0.5f)), vmin_);
    const ivec3 vhi = glm::min(ivec3(glm::ceil(hi * scale_ - 0.5f)), vmax_); // exclusive
    for (int z = vlo.z; z < vhi.z; ++z)
        for (int y = vlo.y; y < vhi.y; ++y)
            for (int x = vlo.x; x < vhi.x; ++x) put({x, y, z}, m, onlyAir);
}

void ModelBuilder::blob(vec3 c, vec3 r, MaterialId m, float noiseAmp, float noiseFreq, u64 seed,
                        bool onlyAir, float holeChance, MaterialId alt, float altFreq, float cutBelow) {
    const vec3 ext = r * (1.0f + noiseAmp);
    const ivec3 lo = glm::max(toVoxLo(c - ext), vmin_);
    const ivec3 hi = glm::min(toVoxLo(c + ext), vmax_ - 1);
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y)
            for (int x = lo.x; x <= hi.x; ++x) {
                const vec3 p = (vec3(x, y, z) + 0.5f) / scale_;
                const vec3 d = (p - c) / r;
                if (d.y < cutBelow) continue;
                float dist = glm::length(d);
                if (noiseAmp > 0.0f) dist -= noiseAmp * valueNoise3(p * noiseFreq, seed);
                if (dist > 1.0f) continue;
                const u64 h = hash3(x, y, z, seed ^ 0xB10Bull);
                if (holeChance > 0.0f && hashToFloat(h) < holeChance * dist) continue;
                MaterialId mat = m;
                if (alt != AIR && valueNoise3(p * altFreq, seed + 7) > 0.15f) mat = alt;
                put({x, y, z}, mat, onlyAir);
            }
}

void ModelBuilder::capsule(vec3 a, vec3 b, float ra, float rb, MaterialId m, bool onlyAir) {
    // Keep thin twigs connected when voxels are coarser than the design unit.
    const float minR = 0.5f / scale_;
    ra = std::max(ra, minR);
    rb = std::max(rb, minR);
    const float rmax = std::max(ra, rb);
    const ivec3 lo = glm::max(toVoxLo(glm::min(a, b) - rmax), vmin_);
    const ivec3 hi = glm::min(toVoxLo(glm::max(a, b) + rmax), vmax_ - 1);
    const vec3 ab = b - a;
    const float len2 = std::max(glm::dot(ab, ab), 1e-6f);
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y)
            for (int x = lo.x; x <= hi.x; ++x) {
                const vec3 p = (vec3(x, y, z) + 0.5f) / scale_;
                const float t = glm::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
                const float r = ra + (rb - ra) * t;
                if (glm::length(p - (a + ab * t)) > r) continue;
                put({x, y, z}, m, onlyAir);
            }
}

VoxelModel ModelBuilder::build() const {
    ivec3 lo(INT32_MAX), hi(INT32_MIN);
    for (int z = vmin_.z; z < vmax_.z; ++z)
        for (int y = vmin_.y; y < vmax_.y; ++y)
            for (int x = vmin_.x; x < vmax_.x; ++x)
                if (data_[index({x, y, z})] != AIR) {
                    lo = glm::min(lo, ivec3(x, y, z));
                    hi = glm::max(hi, ivec3(x, y, z));
                }
    if (lo.x > hi.x) return {};
    const ivec3 size = hi - lo + 1;
    std::vector<MaterialId> dense(static_cast<size_t>(size.x) * size.y * size.z);
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y)
            for (int x = 0; x < size.x; ++x)
                dense[x + static_cast<size_t>(y) * size.x + static_cast<size_t>(z) * size.x * size.y] =
                    data_[index(lo + ivec3(x, y, z))];
    return VoxelModel(size, -lo, dense);
}

float valueNoise3(vec3 p, u64 seed) {
    const vec3 f = glm::floor(p);
    const vec3 t = p - f;
    const vec3 s = t * t * (3.0f - 2.0f * t);
    const i64 x0 = static_cast<i64>(f.x), y0 = static_cast<i64>(f.y), z0 = static_cast<i64>(f.z);
    auto v = [&](i64 dx, i64 dy, i64 dz) { return hashToFloat(hash3(x0 + dx, y0 + dy, z0 + dz, seed)); };
    const float a = glm::mix(v(0, 0, 0), v(1, 0, 0), s.x);
    const float b = glm::mix(v(0, 1, 0), v(1, 1, 0), s.x);
    const float c = glm::mix(v(0, 0, 1), v(1, 0, 1), s.x);
    const float d = glm::mix(v(0, 1, 1), v(1, 1, 1), s.x);
    return glm::mix(glm::mix(a, b, s.y), glm::mix(c, d, s.y), s.z) * 2.0f - 1.0f;
}

} // namespace vox
