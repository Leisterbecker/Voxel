// Current of the water in caves (D-H40): brooks of the passages (D-H37) and rivers of the canyons (D-H14) lie level on their
// storey; here they get a direction and a speed. Read by the map for the look of the surface (RiverFlow), by the physics
// and by the sounds.
#include "core/Hash.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vox {

namespace {
// All water of a district drains the same way, so passages that meet agree.
vec2 drainage(dvec3 p, u64 seed) {
    const float a = 2.5f * std::numbers::pi_v<float> * valueNoise3(vec3(static_cast<float>(p.x / 9000.0), 0.5f, static_cast<float>(p.z / 9000.0)), seed ^ 0xF10Aull);
    return {std::cos(a), std::sin(a)};
}
} // namespace

std::vector<CaveForm> WorldGenerator::caveBrooksNear(dvec3 p, double reach, double height) const {
    std::vector<const CaveForm*> forms;
    formsNear(p - dvec3(reach, height, reach), p + dvec3(reach, height, reach), forms);
    std::vector<CaveForm> out;
    for (const CaveForm* f : forms)
        if (f->stream && (f->type == CaveForm::Type::Gallery || f->type == CaveForm::Type::Canyon)) out.push_back(*f);
    return out;
}

CaveFlow WorldGenerator::caveFlow(const CaveForm& c, double x, double z) const {
    CaveFlow f;
    const bool gallery = c.type == CaveForm::Type::Gallery;
    const vec2 to(static_cast<float>(c.to.x - c.origin.x), static_cast<float>(c.to.z - c.origin.z));
    const vec2 u = gallery ? to / std::max(glm::length(to), 1e-3f) : c.dir, n(-u.y, u.x);
    const vec2 q(static_cast<float>(x - c.origin.x), static_cast<float>(z - c.origin.z));
    const float at = glm::dot(q, u), side = glm::dot(q, n);
    BrookLine b, before, after;
    if (!brookLine(c, at, b)) return f;
    constexpr float D = 6.0f;
    const float run = (brookLine(c, at + D, after) ? D : 0.0f) + (brookLine(c, at - D, before) ? D : 0.0f);
    const float bend = run > 0.0f ? ((after.half > 0.0f ? after.mid : b.mid) - (before.half > 0.0f ? before.mid : b.mid)) / run : 0.0f;
    const float lean = std::sqrt(1.0f + bend * bend); // the bed runs askew to the axis
    const vec2 along = (u + n * bend) / lean;
    const float q0 = (side - b.mid) / lean;
    f.off = std::abs(q0) - b.half, f.half = b.half, f.deep = b.deep, f.level = c.origin.y + static_cast<double>(b.level);
    // The same water has to pass everywhere: fast where the bed is narrow, slow in the middle of pools. Here and there it runs over stones.
    const float usual = gallery ? 5.5f : 0.33f * c.w;
    f.rapid = glm::smoothstep(0.05f, 0.4f, valueNoise3(vec3(at * 0.021f, 0.5f, 0.5f), c.seed + 31));
    const float swift = (gallery ? caveFlow_.brook : caveFlow_.river) * std::clamp(usual / std::max(b.half, 1.0f), 0.5f, 1.4f) * (1.0f + caveFlow_.rapids * f.rapid);
    const float across = std::clamp(q0 / std::max(b.half, 1.0f), -1.0f, 1.0f);
    const float end = gallery ? 1.0f : 1.0f - glm::smoothstep(0.8f, 0.92f, std::abs(at) / c.a); // rivers come and go through the gravel at both ends
    f.v = along * (swift * end * (1.0f - 0.45f * across * across) * (glm::dot(u, drainage(c.origin, seed_)) < 0.0f ? -1.0f : 1.0f));
    return f;
}

bool WorldGenerator::brookSpot(const CaveForm& c, float at, dvec3& p, CaveFlow& f) const {
    BrookLine b;
    if (!brookLine(c, at, b)) return false;
    const vec2 to(static_cast<float>(c.to.x - c.origin.x), static_cast<float>(c.to.z - c.origin.z));
    const vec2 u = c.type == CaveForm::Type::Gallery ? to / std::max(glm::length(to), 1e-3f) : c.dir;
    p = c.origin + dvec3(u.x * at - u.y * b.mid, b.level, u.y * at + u.x * b.mid);
    f = caveFlow(c, p.x, p.z);
    return f.off < 0.0f;
}

vec2 WorldGenerator::caveCurrentAt(const std::vector<CaveForm>& brooks, dvec3 p) const {
    constexpr float FADE = 20.0f; // beside the bed, for the coarse cells of the map
    float best = 1e9f;
    vec2 v(0.0f);
    for (const CaveForm& c : brooks) {
        if (p.x < c.lo.x - FADE || p.z < c.lo.z - FADE || p.x > c.hi.x + FADE || p.z > c.hi.z + FADE) continue;
        const CaveFlow f = caveFlow(c, p.x, p.z);
        if (f.off > FADE) continue;
        if (const float far = std::max(f.off, 0.0f) + 0.5f * static_cast<float>(std::abs(f.level - p.y)); far < best)
            best = far, v = f.v * (1.0f - glm::smoothstep(0.5f * FADE, FADE, f.off));
    }
    return v;
}

vec2 WorldGenerator::caveCurrentAt(dvec3 p) const {
    std::vector<CaveForm> brooks = caveBrooksNear(p, 2.0, 2.0);
    std::erase_if(brooks, [&](const CaveForm& c) {
        const CaveFlow f = caveFlow(c, p.x, p.z);
        return f.off > 2.0f || p.y > f.level + 3.0 || p.y < f.level - f.deep - 4.0;
    });
    return caveCurrentAt(brooks, p);
}

} // namespace vox
