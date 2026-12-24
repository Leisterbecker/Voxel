#pragma once
// Drawing helpers for ruins shared by RuinModels.cpp (D-G35) and LargeRuinModels.cpp (D-G40): broken wall profiles,
// pointed openings, straight walls, wild meadow on the free ground of a plan.
#include "world/GeneratorKit.hpp"

namespace vox::generators::kit {

inline ivec3 fl(vec3 p) { return ivec3(glm::floor(p)); }
inline float smooth01(float t) { return t = glm::clamp(t, 0.0f, 1.0f), t * t * (3.0f - 2.0f * t); }

inline WallStyle fieldStones(const Masonry& ms, Ctx& c) {
    WallStyle ws;
    ws.stones[0] = ms.main, ws.stones[1] = ms.dark, ws.stones[2] = ms.light;
    ws.moss = c.mat("moss", "moss");
    ws.vine = c.mat("vine", "vine");
    ws.mossAmount = 0.45f, ws.vineChance = 0.08f;
    return ws;
}

// Height profile of a broken wall: long stretches at full height, collapsed ones between, steps of whole courses.
inline float broken(float t, float lo, float hi, float scale, u64 seed) {
    const float n = 0.5f + 0.75f * valueNoise3(vec3(t / scale, 0.5f, 0.5f), seed) + 0.12f * valueNoise3(vec3(t * 0.21f, 7.5f, 0.5f), seed);
    return std::floor(glm::mix(lo, hi, smooth01((n - 0.12f) / 0.7f)) / 3.0f) * 3.0f + (hashToFloat(hash2(static_cast<i64>(std::floor(t / 5.0f)), 3, seed)) < 0.4f ? 1.0f : 0.0f);
}

inline bool pointedArch(float u, float y, float half, float y0, float spring) {
    if (y < y0 || std::abs(u) > half) return false;
    if (y <= spring) return true;
    const float a = std::abs(u) + half;
    return a * a + (y - spring) * (y - spring) < 4.0f * half * half;
}

// Straight masonry wall between two points of the ground plan. top(t) = height at t units from `a`, open(t, y) = gap.
template <class Top, class Open>
void wallRun(ModelBuilder& b, vec2 a, vec2 e, float half, int bottom, const Masonry& ms, Top&& top, Open&& open) {
    const float len = glm::length(e - a);
    const vec2 d = (e - a) / len, n(-d.y, d.x);
    const ivec2 lo(glm::floor(glm::min(a, e) - half - 1.0f)), hi(glm::ceil(glm::max(a, e) + half + 1.0f));
    for (int z = lo.y; z <= hi.y; ++z)
        for (int x = lo.x; x <= hi.x; ++x) {
            const vec2 p = vec2(x + 0.5f, z + 0.5f) - a;
            const float t = glm::dot(p, d), s = glm::dot(p, n);
            if (std::abs(s) > half || t < -half || t > len + half) continue;
            const int h = static_cast<int>(top(t));
            for (int y = bottom; y < h; ++y)
                if (y < 0 || !open(t, static_cast<float>(y) + 0.5f)) b.set({x, y, z}, ms.at(static_cast<int>(std::floor(t)), y, static_cast<int>(s + half)));
        }
}
inline constexpr auto closed = [](float, float) { return false; };

// Grass, herbs and flowers in drifts on free ground of the plan.
template <class Free> void meadow(ModelBuilder& b, Rng& rng, Ctx& c, ivec2 lo, ivec2 hi, int count, u64 seed, Free&& free) {
    const MaterialId blades[3] = {c.mats.id("grass_blade"), c.mats.id("grass_blade_dark"), c.mats.id("grass_blade_light")};
    const MaterialId blooms[4] = {c.mats.id("flower_white"), c.mats.id("flower_yellow"), c.mats.id("flower_purple"), c.mats.id("fireweed")};
    for (int i = 0; i < count; ++i) {
        const ivec3 p(rng.rangeInt(lo.x, hi.x), 0, rng.rangeInt(lo.y, hi.y));
        const float drift = valueNoise3(vec3(p) * 0.045f, seed);
        if (drift < -0.25f || b.get(p) != AIR || b.get(p - ivec3(0, 1, 0)) != AIR || !free(p)) continue;
        const int h = rng.rangeInt(2, drift > 0.35f ? 7 : 4);
        const MaterialId m = blades[rng.next() % 3];
        for (int y = 0; y < h; ++y) b.set(p + ivec3(0, y, 0), m);
        if (h > 3 && rng.chance(0.3f)) b.set(p + ivec3(0, h, 0), blooms[static_cast<int>(hash3(fdiv(p.x, 24), 0, fdiv(p.z, 24), seed) % 4)]);
    }
}

} // namespace vox::generators::kit
