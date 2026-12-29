// Hot cave functions of WorldGenerator (Caves.cpp), inline so chunk generation (WorldGenerator.cpp) and point
// queries (Caves.cpp) compile them into their loops (a call per voxel costs ~20 % on cave chunks). Regions and depth
// layers: D-H2.
#pragma once

#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"

#include <algorithm>
#include <cmath>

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

inline constexpr float LAVA_FREEBOARD = 4.0f; // banks of lava lakes reach this far above the level (voxels, D-H10)

// Depth on the scale of the layers: stretched so that the lava belt and all below it follow beltAt (D-H9).
inline float WorldGenerator::layerDepth(float d, vec2 belt) const {
    if (!belt_.enabled || d <= belt_.fixed) return d;
    const float top = caveLayers_[belt_.layer].top, crust = caveLayers_[belt_.crust].top;
    if (d < belt.x) return belt_.fixed + (d - belt_.fixed) * (top - belt_.fixed) / (belt.x - belt_.fixed);
    if (d < belt.x + belt.y) return top + (d - belt.x) * (crust - top) / belt.y;
    return crust + d - belt.x - belt.y;
}

// Cave shape at a (warped) depth below the surface: the layer's values, blended over `layerBlend_` at boundaries.
inline WorldGenerator::CaveShape WorldGenerator::caveShape(float d) const {
    const int n = static_cast<int>(caveLayers_.size());
    int l = 0;
    while (l + 1 < n && d >= caveLayers_[l + 1].top) ++l;
    auto of = [&](int i) {
        const CaveLayer& c = caveLayers_[i];
        return CaveShape{l, c.threshold, c.tunnel, c.large};
    };
    CaveShape s = of(l);
    const float h = layerBlend_ * 0.5f;
    if ((l == 0 || d >= caveLayers_[l].top + h) && (l + 1 >= n || d <= caveLayers_[l + 1].top - h)) {
        if (s.large > 0.0f) s.largeNorm = caveLayers_[l].largeNorm;
        return s;
    }
    int other = -1;
    float t = 0.0f;
    if (l > 0 && d < caveLayers_[l].top + h) {
        other = l - 1;
        t = 1.0f - caves_detail::smoothstep(caveLayers_[l].top - h, caveLayers_[l].top + h, d);
    } else if (l + 1 < n && d > caveLayers_[l + 1].top - h) {
        other = l + 1;
        t = caves_detail::smoothstep(caveLayers_[l + 1].top - h, caveLayers_[l + 1].top + h, d);
    }
    if (other >= 0) {
        const CaveShape o = of(other);
        s.threshold = glm::mix(s.threshold, o.threshold, t);
        s.tunnel = glm::mix(s.tunnel, o.tunnel, t);
        s.large = glm::mix(s.large, o.large, t);
    }
    if (s.large > 0.0f) s.largeNorm = 1.0f / std::sqrt((1.0f - s.large) * (1.0f - s.large) + s.large * s.large);
    return s;
}

inline const WorldGenerator::CaveRegion& WorldGenerator::nearestRegion(const CaveRegion* cand, int n, dvec3 p, vec3 warp) const {
    const dvec3 q = (p + dvec3(warp) * static_cast<double>(regionWarp_)) / regionSize_;
    int best = 0;
    double bestD = 1e300;
    for (int i = 0; i < n; ++i) {
        const dvec3 d = cand[i].q - q;
        const double d2 = glm::dot(d, d);
        if (d2 < bestD || (d2 == bestD && cand[i].hash < cand[best].hash)) {
            bestD = d2;
            best = i;
        }
    }
    return cand[best];
}

// Biome of a region in a layer: weighted pick by the region's hash; near the surface the surface biome shifts weights.
// Down to the lava belt the climate above decides which biomes there are at all (D-H8).
inline int WorldGenerator::regionBiome(const CaveRegion& region, int layer, int surfaceBiome, int depthStep) const {
    const int root = akinBiome(surfaceBiome);
    const float depthM = static_cast<float>(depthStep);
    auto weight = [&](const UndergroundBiome& u) {
        float w = u.layerWeight[layer];
        if (layer < belt_.layer || !belt_.enabled) w *= u.climate[region.climate];
        if (region.window) w *= u.window;
        else if (u.windowOnly) w = 0.0f;
        if (u.liquid != AIR) w = region.lavaOk ? w * region.lavaFactor : 0.0f; // D-H10
        if (w > 0.0f && depthStep >= 0 && depthM < u.affinityDepth && !u.surfaceAffinity.empty())
            if (auto it = u.surfaceAffinity.find(root); it != u.surfaceAffinity.end())
                w *= 1.0f + it->second * (1.0f - depthM / u.affinityDepth);
        return w;
    };
    float total = 0.0f;
    for (const UndergroundBiome& u : underground_) total += weight(u);
    float r = hashToFloat(region.hash) * total;
    int last = 0;
    for (size_t i = 0; i < underground_.size(); ++i) {
        const float w = weight(underground_[i]);
        if (w <= 0.0f) continue;
        last = static_cast<int>(i);
        if (r < w) return last;
        r -= w;
    }
    return last;
}

inline WorldGenerator::CavePick WorldGenerator::cavePick(const CaveRegion* cand, int n, dvec3 p, float ua, float ub, float uc,
                                                         float depth, int surfaceBiome, const CaveNoise* memo) const {
    const float depthM = depth * voxelSize_;
    CavePick k;
    k.shape = caveShape(layerDepth(depthM, depthM > belt_.fixed ? beltAt(p.x, p.z) : vec2(0.0f)) + uc * layerWarp_);
    const vec3 warp(ua, 0.5f * uc, ub);
    const CaveRegion& r = nearestRegion(cand, n, p, warp);
    k = pickIn(k, r, depthM, surfaceBiome, memo);
    if (p.y < k.liquidY + LAVA_FREEBOARD) k.shape.closed = lavaBank(cand, n, r, (p + dvec3(warp) * static_cast<double>(regionWarp_)) / regionSize_, p);
    return k;
}

inline WorldGenerator::CavePick WorldGenerator::pickIn(CavePick k, const CaveRegion& r, float depthM, int surfaceBiome,
                                                       const CaveNoise* memo) const {
    const int step = affinityDepthStep(depthM);
    if (memo) {
        const u64 key = static_cast<u64>(&r - memo->regions.data()) | static_cast<u64>(k.shape.layer) << 8 |
                        static_cast<u64>(surfaceBiome) << 16 | static_cast<u64>(static_cast<u32>(step)) << 32;
        if (key != memo->memoKey) {
            memo->memoKey = key;
            memo->memoBiome = regionBiome(r, k.shape.layer, surfaceBiome, step);
        }
        k.biome = memo->memoBiome;
    } else {
        k.biome = regionBiome(r, k.shape.layer, surfaceBiome, step);
    }
    const UndergroundBiome& u = underground_[k.biome];
    if (u.liquid != AIR) {
        if (r.pool != pools_.water || r.pool == AIR) k.liquidY = r.lavaY, k.liquid = u.liquid;
    } else if (r.pool != AIR && r.pool == pools_.water) k.liquidY = r.lavaY, k.liquid = r.pool, k.frozen = pools_.frozen[static_cast<size_t>(k.biome)] != 0, k.look = r.look;
    return k;
}

inline bool WorldGenerator::caveCarved(float cheese, float cheeseLarge, float tunnelA, float tunnelB, float depth,
                                       const CaveShape& shape, const UndergroundBiome& u, vec2 form) const {
    if (depth <= caveMinDepth_ || form.y > 0.0f || shape.closed) return false;
    if (form.x > std::max(0.0f, 0.3f * (caveMinDepth_ + caveFade_ - depth))) return true; // forms keep a roof below the surface
    const float fade = caves_detail::smoothstep(caveMinDepth_, caveMinDepth_ + caveFade_, depth);
    const float c = shape.large > 0.0f ? glm::mix(cheese, cheeseLarge, shape.large) * shape.largeNorm : cheese;
    const bool cheeseCave = c > cheeseThreshold_ + shape.threshold - u.caveBias + (1.0f - fade) * 0.4f;
    const float tw = tunnelWidth_ * shape.tunnel;
    const bool tunnel = tunnelA * tunnelA + tunnelB * tunnelB < tw * tw * fade;
    if (cheeseCave || tunnel || form.x <= -22.0f) return cheeseCave || tunnel;
    // Close to a form the two melt together: both as distances (the slope of the noises is about 1/150 per voxel).
    const float noise = 150.0f * std::max(c - (cheeseThreshold_ + shape.threshold - u.caveBias + (1.0f - fade) * 0.4f),
                                          tw * std::sqrt(fade) - std::sqrt(tunnelA * tunnelA + tunnelB * tunnelB));
    const float near = 1.0f - std::abs(noise - form.x) / 22.0f;
    return near > 0.0f && std::max(noise, form.x) + 5.5f * near * near > 0.0f && fade >= 1.0f;
}

inline void WorldGenerator::prepareCaveColumn(const CaveNoise& c, int x, int z) const {
    constexpr int CN = CaveNoise::CN, UN = CaveNoise::UN;
    c.colX = x;
    c.colZ = z;
    if (c.deep) c.belt = beltAt(static_cast<double>(c.origin.x) + (x + 0.5) * c.step, static_cast<double>(c.origin.z) + (z + 0.5) * c.step);
    auto column = [](const float* g, int n, float fx, float fz, float* out) {
        const int ix = std::min(static_cast<int>(fx), n - 2), iz = std::min(static_cast<int>(fz), n - 2);
        const float tx = fx - ix, tz = fz - iz;
        for (int y = 0; y < n; ++y) {
            const float* r = g + ix + y * n + iz * n * n;
            out[y] = glm::mix(glm::mix(r[0], r[1], tx), glm::mix(r[n * n], r[n * n + 1], tx), tz);
        }
    };
    const float fx = (x + 0.5f) / 2.0f, fz = (z + 0.5f) / 2.0f, gx = (x + 0.5f) / 8.0f, gz = (z + 0.5f) / 8.0f;
    column(c.cheese.data(), CN, fx, fz, c.colCheese.data());
    column(c.tunA.data(), CN, fx, fz, c.colTunA.data());
    column(c.tunB.data(), CN, fx, fz, c.colTunB.data());
    if (c.large) column(c.cheeseLarge.data(), CN, fx, fz, c.colLarge.data());
    if (c.forms) column(c.formAir.data(), CN, fx, fz, c.colAir.data()), column(c.formSolid.data(), CN, fx, fz, c.colSolid.data());
    column(c.ugA.data(), UN, gx, gz, c.colUgA.data());
    column(c.ugB.data(), UN, gx, gz, c.colUgB.data());
    column(c.ugC.data(), UN, gx, gz, c.colUgC.data());
}

inline MaterialId WorldGenerator::carveCave(const CaveNoise& c, int x, int y, int z, float depth, float wy, int surfaceBiome,
                                            MaterialId m, u8* ug) const {
    constexpr int CN = CaveNoise::CN, UN = CaveNoise::UN;
    // Lattices interpolated in x/z by prepareCaveColumn; here only in y.
    const float fy = (y + 0.5f) / 2.0f, gx = (x + 0.5f) / 8.0f, gy = (y + 0.5f) / 8.0f, gz = (z + 0.5f) / 8.0f;
    const int jy = std::min(static_cast<int>(fy), CN - 2), ky = std::min(static_cast<int>(gy), UN - 2);
    const float ty = fy - jy, sy = gy - ky;
    auto lerpY = [](const float* col, int i, float t) { return glm::mix(col[i], col[i + 1], t); };
    const float ua = lerpY(c.colUgA.data(), ky, sy), ub = lerpY(c.colUgB.data(), ky, sy), uc = lerpY(c.colUgC.data(), ky, sy);
    // Region: the lattice corners' owner if all eight agree (almost everywhere), else the nearest of their owners
    // (slivers of a third region between the corners are ignored, like other sub-lattice detail).
    const int ix = std::min(static_cast<int>(gx), UN - 2), iy = std::min(static_cast<int>(gy), UN - 2),
              iz = std::min(static_cast<int>(gz), UN - 2);
    const int i0 = ix + iy * UN + iz * UN * UN;
    auto corner = [&](int k) { return c.regionAt[i0 + (k & 1) + ((k >> 1) & 1) * UN + (k >> 2) * UN * UN]; };
    const u8 owner = c.cellOwner[ix + iy * (UN - 1) + iz * (UN - 1) * (UN - 1)];
    const CaveRegion* region = &c.regions[owner != 0xFF ? owner : corner(0)];
    if (owner == 0xFF) {
        CaveRegion local[8];
        for (int k = 0; k < 8; ++k) local[k] = c.regions[corner(k)];
        const dvec3 p = dvec3(c.origin) + (dvec3(x, y, z) + 0.5) * static_cast<double>(c.step);
        const int best = static_cast<int>(&nearestRegion(local, 8, p, vec3(ua, 0.5f * uc, ub)) - local);
        region = &c.regions[corner(best)];
    }
    const float depthM = depth * voxelSize_;
    CavePick k;
    k.shape = caveShape(layerDepth(depthM, c.belt) + uc * layerWarp_);
    k = pickIn(k, *region, depthM, surfaceBiome, &c);
    ug[voxelIndex(x, y, z)] = static_cast<u8>(k.biome);
    const UndergroundBiome& ubiome = underground_[k.biome];
    const float ch = lerpY(c.colCheese.data(), jy, ty);
    const float cl = c.large ? lerpY(c.colLarge.data(), jy, ty) : 0.0f;
    const float ta = lerpY(c.colTunA.data(), jy, ty), tb = lerpY(c.colTunB.data(), jy, ty);
    const vec2 form = c.forms ? vec2(lerpY(c.colAir.data(), jy, ty), lerpY(c.colSolid.data(), jy, ty)) : vec2(-24.0f);
    if (caveCarved(ch, cl, ta, tb, depth, k.shape, ubiome, form)) {
        if (wy < k.liquidY + LAVA_FREEBOARD || c.streamCount > 0) {
            const dvec3 p = dvec3(c.origin) + (dvec3(x, y, z) + 0.5) * static_cast<double>(c.step);
            for (int i = 0; i < c.streamCount; ++i) // brook of a passage (D-H37)
                if (c.streams[i]->type == CaveForm::Type::Gallery && lavaStream(*c.streams[i], p) > 0.0f) return pools_.water;
            if (c.linkCount > 0)
                if (const int passage = lakePassage(c.links.data(), static_cast<size_t>(c.linkCount), k, p); passage != 0) return passage > 0 ? AIR : m;
            if (wy < k.liquidY + LAVA_FREEBOARD && lavaBank(c.regions.data(), c.regionCount, *region, (p + dvec3(ua, 0.5f * uc, ub) * static_cast<double>(regionWarp_)) / regionSize_, p)) return m;
            for (int i = 0; i < c.streamCount; ++i)
                if (lavaStream(*c.streams[i], p) > 0.0f) return c.streams[i]->type != CaveForm::Type::LavaTube ? pools_.water : lavaDefault_;
        }
        m = AIR;
        if (k.liquid != AIR && wy < k.liquidY) m = k.frozen && wy >= k.liquidY - 3.0f ? pools_.ice : k.liquid;
    }
    return m;
}

} // namespace vox
