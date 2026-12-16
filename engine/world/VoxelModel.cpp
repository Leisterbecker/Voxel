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

VoxelModel VoxelModel::downsample() const {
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
                if (count < 3) continue;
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

ModelBuilder::ModelBuilder(ivec3 minCorner, ivec3 maxCorner) : min_(minCorner), max_(maxCorner) {
    dims_ = max_ - min_;
    data_.assign(static_cast<size_t>(dims_.x) * dims_.y * dims_.z, AIR);
}

void ModelBuilder::box(ivec3 a, ivec3 b, MaterialId m, bool onlyAir) {
    const ivec3 lo = glm::max(glm::min(a, b), min_);
    const ivec3 hi = glm::min(glm::max(a, b), max_ - 1);
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y)
            for (int x = lo.x; x <= hi.x; ++x) {
                if (onlyAir) setIfAir({x, y, z}, m);
                else set({x, y, z}, m);
            }
}

void ModelBuilder::blob(vec3 c, vec3 r, MaterialId m, float noiseAmp, float noiseFreq, u64 seed,
                        bool onlyAir, float holeChance, MaterialId alt, float altFreq) {
    const vec3 ext = r * (1.0f + noiseAmp);
    const ivec3 lo = glm::max(ivec3(glm::floor(c - ext)), min_);
    const ivec3 hi = glm::min(ivec3(glm::ceil(c + ext)), max_ - 1);
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y)
            for (int x = lo.x; x <= hi.x; ++x) {
                const vec3 p = vec3(x, y, z) + 0.5f;
                const vec3 d = (p - c) / r;
                float dist = glm::length(d);
                if (noiseAmp > 0.0f) dist -= noiseAmp * valueNoise3(p * noiseFreq, seed);
                if (dist > 1.0f) continue;
                const u64 h = hash3(x, y, z, seed ^ 0xB10Bull);
                if (holeChance > 0.0f && hashToFloat(h) < holeChance * dist) continue;
                MaterialId mat = m;
                if (alt != AIR && valueNoise3(p * altFreq, seed + 7) > 0.15f) mat = alt;
                if (onlyAir) setIfAir({x, y, z}, mat);
                else set({x, y, z}, mat);
            }
}

void ModelBuilder::capsule(vec3 a, vec3 b, float ra, float rb, MaterialId m, bool onlyAir) {
    const float rmax = std::max(ra, rb);
    const ivec3 lo = glm::max(ivec3(glm::floor(glm::min(a, b) - rmax)), min_);
    const ivec3 hi = glm::min(ivec3(glm::ceil(glm::max(a, b) + rmax)), max_ - 1);
    const vec3 ab = b - a;
    const float len2 = std::max(glm::dot(ab, ab), 1e-6f);
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y)
            for (int x = lo.x; x <= hi.x; ++x) {
                const vec3 p = vec3(x, y, z) + 0.5f;
                const float t = glm::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
                const float r = ra + (rb - ra) * t;
                if (glm::length(p - (a + ab * t)) > r) continue;
                if (onlyAir) setIfAir({x, y, z}, m);
                else set({x, y, z}, m);
            }
}

VoxelModel ModelBuilder::build() const {
    ivec3 lo(INT32_MAX), hi(INT32_MIN);
    for (int z = min_.z; z < max_.z; ++z)
        for (int y = min_.y; y < max_.y; ++y)
            for (int x = min_.x; x < max_.x; ++x)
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
