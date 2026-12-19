// Hot cave functions of WorldGenerator (Caves.cpp), inline so chunk generation (WorldGenerator.cpp) and point
// queries (Caves.cpp) compile them into their loops (a call per voxel costs ~20 % on cave chunks).
#pragma once

#include "world/WorldGenerator.hpp"

#include <algorithm>

namespace vox {

namespace caves_detail {
inline float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
inline float lerp3(const float* g, int n, float fx, float fy, float fz) {
    const int ix = std::min(static_cast<int>(fx), n - 2), iy = std::min(static_cast<int>(fy), n - 2),
              iz = std::min(static_cast<int>(fz), n - 2);
    const float tx = fx - ix, ty = fy - iy, tz = fz - iz;
    auto at = [&](int x, int y, int z) { return g[x + y * n + z * n * n]; };
    const float a = glm::mix(at(ix, iy, iz), at(ix + 1, iy, iz), tx);
    const float b = glm::mix(at(ix, iy + 1, iz), at(ix + 1, iy + 1, iz), tx);
    const float c = glm::mix(at(ix, iy, iz + 1), at(ix + 1, iy, iz + 1), tx);
    const float d = glm::mix(at(ix, iy + 1, iz + 1), at(ix + 1, iy + 1, iz + 1), tx);
    return glm::mix(glm::mix(a, b, ty), glm::mix(c, d, ty), tz);
}
} // namespace caves_detail

inline int WorldGenerator::undergroundBiome(float a, float b, float depth, int surfaceBiome) const {
    int best = 0;
    float bestScore = -1e30f;
    for (size_t i = 0; i < underground_.size(); ++i) {
        const UndergroundBiome& u = underground_[i];
        if (depth < u.minDepth || depth > u.maxDepth) continue;
        float score = -((a - u.center.x) * (a - u.center.x) + (b - u.center.y) * (b - u.center.y));
        if (auto it = u.surfaceAffinity.find(rootBiome(surfaceBiome)); it != u.surfaceAffinity.end())
            score += it->second * std::max(0.0f, 1.0f - depth / u.affinityDepth);
        if (score > bestScore) {
            bestScore = score;
            best = static_cast<int>(i);
        }
    }
    return best;
}

inline bool WorldGenerator::caveCarved(float cheese, float tunnelA, float tunnelB, float depth, const UndergroundBiome& u) const {
    if (depth <= caveMinDepth_) return false;
    const float fade = caves_detail::smoothstep(caveMinDepth_, caveMinDepth_ + caveFade_, depth);
    const bool cheeseCave = cheese > cheeseThreshold_ - u.caveBias + (1.0f - fade) * 0.4f;
    const bool tunnel = tunnelA * tunnelA + tunnelB * tunnelB < tunnelWidth_ * tunnelWidth_ * fade;
    return cheeseCave || tunnel;
}

inline MaterialId WorldGenerator::carveCave(const CaveNoise& c, int x, int y, int z, float depth, float wy, int surfaceBiome,
                                            MaterialId m, u8* ug) const {
    constexpr int CN = CaveNoise::CN, UN = CaveNoise::UN;
    const float fx = (x + 0.5f) / 2.0f, fy = (y + 0.5f) / 2.0f, fz = (z + 0.5f) / 2.0f;
    const float ua = caves_detail::lerp3(c.ugA.data(), UN, (x + 0.5f) / 8.0f, (y + 0.5f) / 8.0f, (z + 0.5f) / 8.0f);
    const float ub = caves_detail::lerp3(c.ugB.data(), UN, (x + 0.5f) / 8.0f, (y + 0.5f) / 8.0f, (z + 0.5f) / 8.0f);
    const int ubi = undergroundBiome(ua, ub, depth * voxelSize_, surfaceBiome);
    ug[voxelIndex(x, y, z)] = static_cast<u8>(ubi);
    const UndergroundBiome& ubiome = underground_[ubi];
    const float ch = caves_detail::lerp3(c.cheese.data(), CN, fx, fy, fz);
    const float ta = caves_detail::lerp3(c.tunA.data(), CN, fx, fy, fz);
    const float tb = caves_detail::lerp3(c.tunB.data(), CN, fx, fy, fz);
    if (caveCarved(ch, ta, tb, depth, ubiome)) {
        m = AIR;
        if (ubiome.liquid != AIR && wy * voxelSize_ < ubiome.liquidBelow) m = ubiome.liquid;
    }
    return m;
}

} // namespace vox
