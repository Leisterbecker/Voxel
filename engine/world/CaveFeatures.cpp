// Cave features (D-H4, D-H5, D-H22): dripstone, columns, curtains, terraces, rubble, crystals, basalt columns, giant mushrooms,
// roots, ferns; on walls bracket fungi, flowstone, vines, cushions, webs; in rooms with a story bones, geodes, pools ...
// Part of WorldGenerator, data per underground biome and room in assets/caves.json ("features", "centre").
//
// Features stand on anchors of a world-wide jittered grid (two grids: small ones every ~1.2 m, large ones every
// ~3.6 m), not on voxels of a chunk. A chunk evaluates every anchor column within reach, finds floors and ceilings there
// with the exact cave noise, and draws the part of each shape that lies inside it. So shapes cross chunk borders without
// seams and can be metres tall. They only ever fill air; chunks without cave air skip all of this. Walls are found by
// looking around from heights of the same columns. Each room (D-H5) can have one centrepiece of up to ~11 m reach.
//
// Shapes are distance tests at voxel centres, evaluated at the voxel size of the level: coarser levels see the same forms.
#include "world/CavesInline.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vox {

namespace {
constexpr float PI = std::numbers::pi_v<float>;
// Distance from an anchor column within which it looks for walls (voxels), per grid; wall shapes reach this much less.
constexpr float WALL_REACH[2] = {9.0f, 24.0f};
constexpr float EMBED = 10.0f; // shapes continue this far into the rock behind their anchor (uneven floors, slopes)
// Wide shapes stand on slopes and ledges: the wider, the deeper their foot.
float foot(float size) { return std::clamp(0.5f * size, EMBED, 28.0f); }

struct Canvas {
    MaterialId* ws;
    vec3 lo;   // chunk corner relative to the feature's anchor (voxels)
    int step;
    MaterialId wet = AIR; // may also grow into this liquid (lake beds, D-H14)

    // Calls f(p) for every voxel of the chunk inside [a, b] (relative to the anchor); f returns AIR to leave it.
    template <class F> void draw(vec3 a, vec3 b, F&& f) const {
        const float s = static_cast<float>(step);
        const ivec3 v0 = glm::max(ivec3(glm::floor((a - lo) / s)), ivec3(0));
        const ivec3 v1 = glm::min(ivec3(glm::floor((b - lo) / s)), ivec3(CHUNK_SIZE - 1));
        for (int z = v0.z; z <= v1.z; ++z)
            for (int y = v0.y; y <= v1.y; ++y)
                for (int x = v0.x; x <= v1.x; ++x) {
                    MaterialId& dst = ws[voxelIndex(x, y, z)];
                    if (dst != AIR && (wet == AIR || dst != wet)) continue;
                    if (const MaterialId m = f(lo + (vec3(x, y, z) + 0.5f) * s); m != AIR) dst = m;
                }
    }
    // Thinnest radius that still catches a voxel centre at this level.
    float thin() const { return 0.62f * static_cast<float>(step); }
};

using Mats = std::array<MaterialId, 3>;

// How the second colour runs through a column or spike: rings, stains running down, clouds, or hardly at all.
struct Grain {
    int style;
    float band, phase;
    u64 seed;
    explicit Grain(Rng& rng) : style(rng.rangeInt(0, 4)), band(rng.range(4.0f, 11.0f)), phase(rng.range(0.0f, 6.0f)), seed(rng.next()) {}
    MaterialId at(const Mats& m, vec3 p) const {
        if (m[1] == AIR) return m[0];
        switch (style) {
        case 0: return static_cast<i64>(std::floor((p.y + phase + 0.8f * std::atan2(p.z, p.x)) / band)) % 2 != 0 ? m[1] : m[0];
        case 1:
        case 2: return valueNoise3(vec3(p.x * 0.45f, p.y * 0.05f, p.z * 0.45f), seed) > 0.12f ? m[1] : m[0];
        case 3: return valueNoise3(p * 0.16f, seed) > 0.1f ? m[1] : m[0];
        default: return valueNoise3(p * 0.3f, seed) > 0.55f ? m[1] : m[0];
        }
    }
};

// Cone-like dripstone from `base` along y (dir = -1 hangs, +1 stands). `style` 0 smooth, 1 ringed, 2 stacked plates.
void spike(const Canvas& c, vec3 base, float dir, float len, float r0, float power, int style, vec2 lean, const Mats& m, Rng rng) {
    const float phase = rng.range(0.0f, 6.0f), period = rng.range(3.0f, 7.0f);
    const Grain grain(rng);
    const float R = r0 * 1.45f + 1.0f + glm::length(lean);
    const vec3 a = base + vec3(-R, dir > 0 ? -EMBED : -len, -R), b = base + vec3(R, dir > 0 ? len : EMBED, R);
    c.draw(a, b, [&](vec3 p) -> MaterialId {
        const vec3 q = p - base;
        const float h = q.y * dir;
        if (h > len) return AIR;
        const float t = std::max(h, 0.0f) / len;
        float r = r0 * std::pow(1.0f - t, power);
        if (style == 1) r *= 1.0f + 0.13f * std::sin(h * 2.0f * PI / period + phase);
        if (style == 2) {
            const float f = h / period + phase;
            r *= 0.8f + 0.5f * (f - std::floor(f));
        }
        const vec2 d = vec2(q.x, q.z) - lean * (t * t);
        if (glm::length(d) > std::max(r, c.thin())) return AIR;
        return grain.at(m, q);
    });
}

// Floor to ceiling, narrow in the middle, with rings and colour bands.
void pillar(const Canvas& c, float gap, float r0, const Mats& m, Rng rng) {
    const float waist = rng.range(0.35f, 0.75f), period = rng.range(4.0f, 14.0f), phase = rng.range(0.0f, 6.0f);
    const float bulge = rng.range(0.03f, 0.16f), flutes = std::floor(rng.range(4.0f, 9.0f)), flute = rng.range(0.04f, 0.14f);
    const vec2 lean(rng.range(-1.5f, 1.5f), rng.range(-1.5f, 1.5f));
    const Grain grain(rng);
    const float R = r0 * 1.35f + 3.0f;
    c.draw(vec3(-R, -EMBED, -R), vec3(R, gap + EMBED, R), [&](vec3 p) -> MaterialId {
        const float t = std::clamp(p.y / gap, 0.0f, 1.0f);
        const float k = std::pow(std::abs(2.0f * t - 1.0f), 2.2f);
        const float r = r0 * (waist + (1.0f - waist) * k) * (1.0f + bulge * std::sin(p.y * 2.0f * PI / period + phase));
        // Fluted like water-worn stone.
        const float a = std::atan2(p.z, p.x);
        const vec2 d = vec2(p.x, p.z) - lean * std::sin(t * PI);
        if (glm::length(d) > r * (1.0f + flute * std::sin(a * flutes + phase))) return AIR;
        return grain.at(m, p);
    });
}

// Wavy sheet hanging from the ceiling, banded like bacon.
void curtain(const Canvas& c, float len, float depth, const Mats& m, Rng rng) {
    const float a = rng.range(0.0f, PI), amp = rng.range(1.0f, 3.5f), f = rng.range(0.18f, 0.4f), phase = rng.range(0.0f, 6.0f);
    const vec2 u(std::cos(a), std::sin(a));
    const float R = len * 0.5f + amp + 1.0f, half = std::max(0.75f, c.thin());
    c.draw(vec3(-R, -depth, -R), vec3(R, EMBED, R), [&](vec3 p) -> MaterialId {
        const float along = p.x * u.x + p.z * u.y, side = -p.x * u.y + p.z * u.x;
        const float e = 2.0f * along / len;
        if (std::abs(e) > 1.0f) return AIR;
        const float hang = depth * (1.0f - e * e) * (0.75f + 0.25f * std::sin(along * f * 1.7f + phase));
        if (-p.y > hang || std::abs(side - amp * std::sin(along * f + phase)) > half) return AIR;
        return m[1] != AIR && static_cast<i64>(std::floor((hang + p.y) / 2.5f)) % 3 == 1 ? m[1] : m[0];
    });
}

// Bunch of soda straws: hollow in nature, one voxel thin here.
void straws(const Canvas& c, float radius, float len, const Mats& m, u64 seed) {
    const float s = static_cast<float>(c.step);
    c.draw(vec3(-radius, -len, -radius), vec3(radius, EMBED, radius), [&](vec3 p) -> MaterialId {
        const float d = glm::length(vec2(p.x, p.z)) / radius;
        if (d > 1.0f) return AIR;
        const u64 h = hash2(static_cast<i64>(std::floor(p.x / s)), static_cast<i64>(std::floor(p.z / s)), seed);
        if (hashToFloat(h) > 0.16f * (1.0f - 0.6f * d)) return AIR;
        return -p.y < len * (1.0f - 0.6f * d) * (0.25f + 0.75f * hashToFloat(hashCombine(h, 1))) ? m[0] : AIR;
    });
}

// Flowstone cascade: a low mound of round steps with light rims.
void terrace(const Canvas& c, float radius, float height, const Mats& m, u64 seed) {
    const float tread = std::max(2.0f, static_cast<float>(c.step));
    c.draw(vec3(-radius * 1.3f, -foot(radius), -radius * 1.3f), vec3(radius * 1.3f, height, radius * 1.3f), [&](vec3 p) -> MaterialId {
        const float d = glm::length(vec2(p.x, p.z)) / radius * (1.0f + 0.28f * valueNoise3(vec3(p.x, 0.0f, p.z) * 0.14f, seed));
        const float h = height * (1.0f - d * d);
        const float top = std::floor(h / tread) * tread;
        if (d > 1.0f || p.y > top) return AIR;
        const bool rim = h - top < 0.45f * tread && top - p.y < static_cast<float>(c.step);
        return rim && m[1] != AIR ? m[1] : m[0];
    });
}

// Fallen blocks: rotated, slightly rounded boxes of very different size.
void rubble(const Canvas& c, float size, int count, float spread, const Mats& m, Rng rng) {
    for (int i = 0; i < count; ++i) {
        const float s = size * (i == 0 ? 1.0f : rng.range(0.2f, 0.7f));
        const vec3 half = vec3(rng.range(0.6f, 1.0f), rng.range(0.4f, 0.8f), rng.range(0.6f, 1.0f)) * s;
        const float a = rng.range(0.0f, PI), tilt = rng.range(-0.5f, 0.5f), ca = std::cos(a), sa = std::sin(a);
        const float ct = std::cos(tilt), st = std::sin(tilt);
        const vec2 at = i == 0 ? vec2(0.0f) : vec2(rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f)) * spread;
        const vec3 o(at.x, half.y * 0.45f, at.y);
        const float R = glm::length(half) + 1.0f;
        const MaterialId mat = m[1] != AIR && rng.chance(0.4f) ? m[1] : m[0];
        c.draw(o - R, o + R, [&](vec3 p) -> MaterialId {
            vec3 q = p - o;
            q = vec3(q.x * ca + q.z * sa, q.y, -q.x * sa + q.z * ca);
            q = vec3(q.x * ct + q.y * st, -q.x * st + q.y * ct, q.z);
            const vec3 e = glm::abs(q) / half;
            const vec3 e2 = e * e;
            return glm::dot(e2, e2) < 1.0f ? mat : AIR; // superellipsoid, between a box and a ball
        });
    }
}

// Hexagonal prisms with pointed ends, growing out of a surface with normal n.
void crystals(const Canvas& c, vec3 n, float len, int count, const Mats& m, Rng rng) {
    for (int i = 0; i < count; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI), tilt = i == 0 ? rng.range(0.0f, 0.35f) : rng.range(0.25f, 1.05f);
        const vec3 t0 = glm::normalize(glm::cross(n, std::abs(n.x) < 0.8f ? vec3(1, 0, 0) : vec3(0, 0, 1))), t1 = glm::cross(n, t0);
        const vec3 axis = (t0 * std::cos(a) + t1 * std::sin(a)) * std::sin(tilt) + n * std::cos(tilt);
        const float l = len * (i == 0 ? 1.0f : rng.range(0.35f, 0.85f)), r = std::max(l * rng.range(0.07f, 0.14f), c.thin());
        const vec3 u = glm::normalize(glm::cross(axis, vec3(0.31f, 0.17f, 0.93f))), v = glm::cross(axis, u);
        const vec3 foot = axis * -3.0f, tip = axis * l;
        const bool swap = m[1] != AIR && rng.chance(0.35f);
        const MaterialId mat = swap ? m[1] : m[0], facet = swap || m[1] == AIR ? m[0] : m[1];
        c.draw(glm::min(foot, tip) - r * 1.2f, glm::max(foot, tip) + r * 1.2f, [&](vec3 p) -> MaterialId {
            const float h = glm::dot(p, axis);
            if (h < -3.0f || h > l) return AIR;
            const float x = glm::dot(p, u), y = glm::dot(p, v);
            const float f0 = std::abs(x), f1 = std::abs(0.5f * x + 0.866f * y), f2 = std::abs(0.5f * x - 0.866f * y);
            const float hex = std::max({f0, f1, f2});
            if (hex > std::max(r * std::min(1.0f, (l - h) / (2.2f * r)), h < l - 1.0f ? c.thin() * 0.8f : 0.0f)) return AIR;
            return f1 > f0 && f1 > f2 ? facet : mat; // one pair of faces in the second colour
        });
    }
}

// Cluster of six-sided basalt columns of different height, dark joints between them.
void basalt(const Canvas& c, float radius, float height, const Mats& m, u64 seed) {
    const float size = 2.6f + 1.6f * hashToFloat(seed), turn = hashToFloat(hashCombine(seed, 1)) * PI;
    const float ca = std::cos(turn), sa = std::sin(turn);
    c.draw(vec3(-radius, -foot(radius), -radius), vec3(radius, height, radius), [&](vec3 p) -> MaterialId {
        const vec2 q(p.x * ca + p.z * sa, -p.x * sa + p.z * ca);
        // Axial hexagon coordinates, rounded to the nearest cell.
        const float fq = (0.57735f * q.x - 0.33333f * q.y) / size, fr = 0.66667f * q.y / size, fs = -fq - fr;
        float rq = std::round(fq), rr = std::round(fr);
        const float rs = std::round(fs), dq = std::abs(rq - fq), dr = std::abs(rr - fr), ds = std::abs(rs - fs);
        if (dq > dr && dq > ds) rq = -rr - rs;
        else if (dr > ds) rr = -rq - rs;
        const vec2 centre(size * 1.73205f * (rq + rr * 0.5f), size * 1.5f * rr);
        const float d = glm::length(centre) / radius;
        if (d > 1.0f) return AIR;
        const u64 h = hash2(static_cast<i64>(rq), static_cast<i64>(rr), seed);
        const float top = height * (1.0f - 0.75f * d * d) * (0.45f + 0.55f * hashToFloat(h));
        if (p.y > top) return AIR;
        const vec2 e = glm::abs(q - centre);
        const float edge = size * 0.866f - std::max(e.x, 0.5f * e.x + 0.866f * e.y);
        return m[1] != AIR && edge < 0.55f && c.step == 1 ? m[1] : m[0];
    });
}

// Mushrooms from ankle to tree height. Shapes: dome, bell, funnel, broad plate. m = cap, stem, spots/gills.
void mushrooms(const Canvas& c, float size, int count, const Mats& m, Rng rng) {
    const int form = rng.rangeInt(0, 3);
    for (int i = 0; i < count; ++i) {
        const float h = size * (i == 0 ? 1.0f : rng.range(0.25f, 0.7f));
        const vec2 at = i == 0 ? vec2(0.0f) : vec2(rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f)) * size * 0.45f;
        const vec2 lean = vec2(rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f)) * h * 0.14f;
        const float R = std::max(h * (form == 1 ? rng.range(0.2f, 0.3f) : form == 3 ? rng.range(0.45f, 0.62f) : rng.range(0.32f, 0.45f)), 1.6f);
        const float thick = form == 1 ? R * 1.5f : form == 3 ? R * 0.28f : R * 0.62f, rs = std::max(h * 0.055f, c.thin());
        const u64 spots = rng.next();
        const vec3 base(at.x, 0.0f, at.y);
        c.draw(base + vec3(-R - std::abs(lean.x) - 1, -EMBED, -R - std::abs(lean.y) - 1),
               base + vec3(R + std::abs(lean.x) + 1, h + thick + 1, R + std::abs(lean.y) + 1), [&](vec3 p) -> MaterialId {
            const vec3 q = p - base;
            const float t = std::clamp(q.y / h, 0.0f, 1.0f);
            const vec2 axis = lean * t * t;
            const float d = glm::length(vec2(q.x, q.z) - axis);
            // Cap: distance from the axis e = 0..1, upper surface and underside above the stem's top.
            const float e = glm::length(vec2(q.x, q.z) - lean) / R;
            if (e <= 1.0f) {
                float up, low;
                if (form == 2) up = thick * (0.25f + 0.75f * e * e), low = up - std::max(1.2f, thick * 0.45f * (1.0f - 0.5f * e));  // funnel
                else {
                    const float dome = std::sqrt(1.0f - e * e);
                    up = thick * (form == 1 ? std::pow(1.0f - e, 0.6f) : dome) + 0.4f, low = std::min(up - 1.1f, form == 1 ? -thick * 0.1f * e : thick * 0.18f * dome);
                }
                const float y = q.y - h;
                if (y <= up && y > low) {
                    if (y - low < static_cast<float>(c.step) && e > 0.25f) return m[2] != AIR ? m[2] : m[1]; // gills
                    const i64 cell = std::max<i64>(2, static_cast<i64>(R * 0.35f));
                    const u64 s = hash3(floorDiv(static_cast<i64>(std::floor(q.x)), cell), floorDiv(static_cast<i64>(std::floor(q.y)), cell), floorDiv(static_cast<i64>(std::floor(q.z)), cell), spots);
                    return m[2] != AIR && form != 2 && up - y < 1.2f * c.step && hashToFloat(s) < 0.2f ? m[2] : m[0];
                }
            }
            return q.y <= h && d <= rs * (1.35f - 0.5f * t + 0.6f * std::max(0.0f, 0.15f - t)) ? m[1] : AIR;
        });
    }
}

// Hanging roots: meandering strands that split, down to single voxels.
void roots(const Canvas& c, float len, int count, const Mats& m, Rng rng) {
    struct Strand {
        vec3 at;
        float len, r, ax, az, fx, fz, px, pz;
        vec2 drift;
    };
    std::array<Strand, 24> s;
    int n = 0;
    auto add = [&](vec3 at, float l, float r) {
        if (n >= static_cast<int>(s.size())) return;
        const float amp = 0.05f * l;
        s[n++] = {at, l, r, rng.range(0.3f, 1.0f) * amp, rng.range(0.3f, 1.0f) * amp, rng.range(0.08f, 0.2f), rng.range(0.08f, 0.2f),
                  rng.range(0.0f, 6.0f), rng.range(0.0f, 6.0f), vec2(rng.range(-0.25f, 0.25f), rng.range(-0.25f, 0.25f))};
    };
    auto pos = [](const Strand& q, float h) {
        return vec2(q.at.x + q.ax * (std::sin(h * q.fx + q.px) - std::sin(q.px)) + q.drift.x * h,
                    q.at.z + q.az * (std::sin(h * q.fz + q.pz) - std::sin(q.pz)) + q.drift.y * h);
    };
    for (int i = 0; i < count; ++i)
        add(vec3(rng.range(-1.0f, 1.0f) * len * 0.2f, 0.0f, rng.range(-1.0f, 1.0f) * len * 0.2f), len * rng.range(0.5f, 1.0f), len * rng.range(0.02f, 0.05f));
    const int first = n;
    for (int i = 0; i < first; ++i)
        for (int k = rng.rangeInt(1, 3); k > 0; --k) {
            const float h = s[i].len * rng.range(0.2f, 0.7f);
            const vec2 p = pos(s[i], h);
            add(vec3(p.x, s[i].at.y - h, p.y), (s[i].len - h) * rng.range(0.5f, 1.1f), s[i].r * 0.55f);
        }
    for (int i = 0; i < n; ++i) {
        const Strand& q = s[i];
        const float R = 2.0f * std::max(q.ax, q.az) + 0.25f * q.len + q.r + 1.0f, top = i < first ? EMBED : 1.0f;
        c.draw(q.at + vec3(-R, -q.len, -R), q.at + vec3(R, top, R), [&](vec3 p) -> MaterialId {
            const float h = std::max(q.at.y - p.y, 0.0f);
            const float r = std::max(q.r * (1.0f - h / q.len), c.thin());
            if (h > q.len || glm::length(vec2(p.x, p.z) - pos(q, h)) > r) return AIR;
            return m[1] != AIR && h > q.len * 0.8f && i % 3 == 0 ? m[1] : m[0];
        });
    }
}

// Rosette of arching fronds.
void fern(const Canvas& c, float size, const Mats& m, Rng rng) {
    const int fronds = rng.rangeInt(5, 9);
    const float turn = rng.range(0.0f, 2.0f * PI), rise = rng.range(0.55f, 0.95f);
    c.draw(vec3(-size, -4.0f, -size), vec3(size, size, size), [&](vec3 p) -> MaterialId {
        const float d = glm::length(vec2(p.x, p.z)), t = d / size;
        if (t > 1.0f) return AIR;
        const float a = (std::atan2(p.z, p.x) + turn) / (2.0f * PI) * fronds, off = (a - std::round(a)) / fronds * 2.0f * PI;
        const float arch = size * rise * std::sin(t * 2.5f) * (0.8f + 0.2f * hashToFloat(hash2(static_cast<i64>(std::round(a)), 3, 17)));
        if (std::abs(p.y - arch) > 0.6f * static_cast<float>(c.step) + (t < 0.15f ? 2.0f : 0.0f)) return AIR;
        const float side = std::abs(off) * d, width = 0.6f + 0.24f * size * std::sin(std::min(t * 1.25f, 1.0f) * PI);
        if (side > width || (side > 0.9f && static_cast<int>(d) % 2 == 0)) return AIR; // leaflets with gaps
        return m[1] != AIR && t > 0.7f ? m[1] : m[0];
    });
}

// Horizontal part of a wall's normal.
vec3 level(vec3 n) { return glm::normalize(vec3(n.x, 0.0f, n.z)); }

// Unit vectors along a surface: t horizontal, b the other tangent (roughly up for walls).
void tangents(vec3 n, vec3& t, vec3& b) {
    t = std::abs(n.y) > 0.9f ? vec3(1, 0, 0) : glm::normalize(vec3(-n.z, 0.0f, n.x));
    b = glm::normalize(glm::cross(t, n));
    if (b.y < 0.0f) b = -b;
}

void capsule(const Canvas& c, vec3 a, vec3 b, float ra, float rb, MaterialId m) {
    ra = std::max(ra, c.thin()), rb = std::max(rb, c.thin());
    const vec3 ab = b - a;
    const float R = std::max(ra, rb), l2 = std::max(glm::dot(ab, ab), 1e-4f);
    c.draw(glm::min(a, b) - R, glm::max(a, b) + R, [&](vec3 p) -> MaterialId {
        const float t = std::clamp(glm::dot(p - a, ab) / l2, 0.0f, 1.0f), r = glm::mix(ra, rb, t);
        const vec3 d = p - (a + ab * t);
        return glm::dot(d, d) <= r * r ? m : AIR;
    });
}

// Bracket fungi: tiers of half-discs on a wall. m = top, rim and rings, underside.
void shelves(const Canvas& c, vec3 n, float size, const Mats& m, Rng rng) {
    vec3 t, b;
    tangents(n, t, b);
    const int count = rng.rangeInt(2, 6);
    const float drift = rng.range(-0.5f, 0.5f);
    float y = 0.0f;
    for (int i = 0; i < count; ++i) {
        const float r = std::max(size * (i == 0 ? 1.0f : rng.range(0.35f, 0.85f)), 1.5f), thick = std::max(r * rng.range(0.16f, 0.26f), c.thin() * 1.7f);
        const vec3 o = t * (y * drift + rng.range(-0.35f, 0.35f) * size) + vec3(0, y, 0) - n * (r * 0.2f);
        const float wave = rng.range(3.0f, 7.0f), phase = rng.range(0.0f, 6.0f);
        c.draw(o - vec3(r * 1.1f, thick, r * 1.1f), o + vec3(r * 1.1f, thick, r * 1.1f), [&](vec3 p) -> MaterialId {
            const vec3 q = p - o;
            const float e = glm::length(vec2(q.x, q.z)) / (r * (1.0f + 0.07f * std::sin(std::atan2(q.z, q.x) * wave + phase)));
            if (e > 1.0f) return AIR;
            const float up = thick * 0.5f * (1.0f - 0.7f * e * e), low = -thick * 0.5f * (1.0f - e);
            if (q.y > up || q.y < low - 0.5f * c.step) return AIR;
            if (m[2] != AIR && q.y < low + 0.5f * c.step && e < 0.9f) return m[2];
            return m[1] != AIR && (e > 0.84f || (e > 0.45f && e < 0.58f)) ? m[1] : m[0];
        });
        y += (rng.chance(0.75f) ? 1.0f : -1.6f) * (thick + size * rng.range(0.25f, 0.5f));
        if (std::abs(y) > size * 2.2f) break;
    }
}

// Flowstone running down a wall like a frozen waterfall: ribs along the fall line, thin at the top, swelling and
// splitting into tongues towards the bottom.
void flow(const Canvas& c, vec3 n, float len, const Mats& m, Rng rng) {
    vec3 t, b;
    tangents(n, t, b);
    const float half = len * rng.range(0.2f, 0.42f), thick = std::max(len * rng.range(0.05f, 0.1f), 1.3f);
    const float rib = rng.range(0.5f, 0.95f), phase = rng.range(0.0f, 6.0f), ring = rng.range(5.0f, 11.0f);
    const vec3 R = glm::min(vec3(len * 0.72f), glm::abs(t) * half * 1.2f + glm::abs(b) * (len * 0.5f) + glm::abs(n) * EMBED + thick * 1.6f);
    c.draw(-R, R, [&](vec3 p) -> MaterialId {
        const float x = glm::dot(p, t), y = glm::dot(p, b), d = glm::dot(p, n), h = 0.5f - y / len; // h: 0 top .. 1 bottom
        if (d < -EMBED || h < 0.0f) return AIR;
        const float bend = x + 0.09f * len * std::sin(y * 0.09f + phase);
        const float s = bend / (half * (0.5f + 0.5f * h));
        const float ribs = std::sin(bend * rib + phase);
        const float end = 0.78f + 0.2f * std::sin(bend * rib * 0.5f + 2.0f * phase) - 0.25f * s * s; // tongues of different length
        if (std::abs(s) > 1.0f || h > end) return AIR;
        const float u = h / end, along = std::sin(PI * std::pow(u, 1.5f)) * 0.9f + 0.25f * (1.0f - u);
        const float body = thick * std::sqrt(1.0f - s * s) * along * (1.0f + 0.35f * ribs + 0.15f * std::sin(y * 2.0f * PI / ring + phase));
        if (d > std::max(body, 0.4f * c.step)) return AIR;
        return m[2] != AIR && ribs < -0.8f ? m[2] : m[1] != AIR && ribs > 0.55f ? m[1] : m[0];
    });
}

// Hanging moss (D-H12): a ragged curtain of single strands, long in the middle of its clumps. m = strand, second tone, tip.
void beard(const Canvas& c, float radius, float len, const Mats& m, u64 seed) {
    const float s = static_cast<float>(c.step);
    c.draw(vec3(-radius, -len, -radius), vec3(radius, EMBED, radius), [&](vec3 p) -> MaterialId {
        const float d = glm::length(vec2(p.x, p.z)) / radius;
        if (d > 1.0f) return AIR;
        const float clump = 0.5f + 0.5f * valueNoise3(vec3(p.x * 0.23f, 0.5f, p.z * 0.23f), seed);
        const u64 h = hash2(static_cast<i64>(std::floor(p.x / s)), static_cast<i64>(std::floor(p.z / s)), seed);
        const float full = clump * (1.0f - 0.7f * d * d), reach = len * full * (0.35f + 0.65f * hashToFloat(hashCombine(h, 1)));
        if (hashToFloat(h) > 0.12f + 0.4f * full || -p.y > reach) return AIR;
        if (m[2] != AIR && -p.y > reach - s && hashToFloat(hashCombine(h, 3)) < 0.3f) return m[2];
        return m[1] != AIR && hashToFloat(hashCombine(h, 2)) < 0.35f ? m[1] : m[0];
    });
}

// Lianas (D-H12): long leafy strands from the ceiling, some slung from one hold to the next. m = stem, leaf, bud.
void lianas(const Canvas& c, float len, const Mats& m, Rng rng) {
    const int count = rng.rangeInt(3, 6);
    std::array<vec3, 6> hold;
    auto dress = [&](vec3 off, float along, float side, u64 seed) -> MaterialId { // stem and leaves around the axis
        const float d = glm::length(off);
        if (d <= c.thin()) return m[0];
        if (m[1] == AIR || d > 2.0f + 0.5f * c.step) return AIR;
        const u64 k = hash3(static_cast<i64>(std::floor(along / 2.0f)), side > 0.0f, off.y > 0.0f, seed);
        if (hashToFloat(k) > 0.3f) return AIR;
        return m[2] != AIR && hashToFloat(hashCombine(k, 1)) < 0.14f ? m[2] : m[1];
    };
    for (int i = 0; i < count; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI), o = std::sqrt(rng.uniform()) * 0.42f * len;
        hold[i] = vec3(std::cos(a) * o, 0.0f, std::sin(a) * o);
        const float l = len * rng.range(0.45f, 1.0f), amp = rng.range(0.5f, 1.8f), f = rng.range(0.06f, 0.16f), ph = rng.range(0.0f, 6.0f), R = amp * 2.0f + 3.5f;
        const u64 seed = rng.next();
        const vec3 q = hold[i];
        c.draw(q + vec3(-R, -l, -R), q + vec3(R, EMBED, R), [&](vec3 p) -> MaterialId {
            const float h = q.y - p.y;
            const vec3 axis(q.x + amp * (std::sin(h * f + ph) - std::sin(ph)), p.y, q.z + amp * (std::sin(h * f * 0.8f + 2.0f * ph) - std::sin(2.0f * ph)));
            return dress(p - axis, h, p.x - axis.x, seed);
        });
        if (i == 0 || !rng.chance(0.65f)) continue;
        // Slung over to an earlier hold.
        const vec3 e = hold[rng.rangeInt(0, i - 1)], way = e - q;
        const float span = glm::length(way), sag = std::min(rng.range(0.25f, 0.6f) * span + 2.0f, 0.8f * len);
        if (span < 4.0f) continue;
        const u64 seed2 = rng.next();
        c.draw(glm::min(q, e) - vec3(3.0f, sag + 3.0f, 3.0f), glm::max(q, e) + vec3(3.0f, EMBED, 3.0f), [&](vec3 p) -> MaterialId {
            const float t = std::clamp(glm::dot(p - q, way) / (span * span), 0.0f, 1.0f);
            const vec3 axis = q + way * t - vec3(0.0f, sag * 4.0f * t * (1.0f - t), 0.0f);
            const float steep = std::abs(sag * 4.0f * (1.0f - 2.0f * t)) / span; // distance to the curve, not only straight down
            vec3 off = p - axis;
            off.y /= std::sqrt(1.0f + steep * steep);
            return dress(off, t * span, off.x * way.z - off.z * way.x, seed2);
        });
    }
}

// Climbing or trailing plants on a wall: strands with leaves, buds or blossoms at some leaves. m = stem, leaf, bud.
void vines(const Canvas& c, vec3 n, float len, const Mats& m, Rng rng) {
    vec3 t, b;
    tangents(n, t, b);
    const int count = rng.rangeInt(3, 7);
    for (int i = 0; i < count; ++i) {
        const float l = len * rng.range(0.4f, 1.0f), off = rng.range(-0.4f, 0.4f) * len, out = rng.range(0.4f, 2.6f);
        const float amp = rng.range(0.8f, 2.6f), f = rng.range(0.1f, 0.25f), phase = rng.range(0.0f, 6.0f), start = rng.range(0.0f, 0.25f) * len;
        const u64 seed = rng.next();
        const vec3 o = t * off + n * out + vec3(0, start, 0);
        const float R = amp + 4.0f;
        c.draw(o + vec3(-R, -l, -R), o + vec3(R, 1.0f, R), [&](vec3 p) -> MaterialId {
            const vec3 q = p - o;
            const float h = -q.y;
            const vec2 axis = vec2(t.x, t.z) * (amp * std::sin(h * f + phase)) + vec2(n.x, n.z) * (0.6f * amp * std::sin(h * f * 1.7f + phase));
            const float d = glm::length(vec2(q.x, q.z) - axis);
            if (d <= c.thin()) return m[0];
            if (m[1] == AIR || d > 2.6f + 0.5f * c.step) return AIR;
            const u64 k = hash3(static_cast<i64>(std::floor(h / 2.0f)), q.x > axis.x, q.z > axis.y, seed);
            if (hashToFloat(k) > 0.42f) return AIR;
            return m[2] != AIR && hashToFloat(hashCombine(k, 1)) < 0.16f ? m[2] : m[1];
        });
    }
}

// Low soft growth on any surface: moss cushions, slime, spore mats, frost. m = body, tips, dots.
void cushion(const Canvas& c, vec3 n, float size, const Mats& m, u64 seed) {
    const float thick = std::max(size * (0.12f + (std::abs(n.y) > 0.8f ? 0.2f : 0.1f) * hashToFloat(seed)), 1.3f);
    c.draw(vec3(-size), vec3(size), [&](vec3 p) -> MaterialId {
        const float h = glm::dot(p, n);
        const vec3 flat = p - n * h;
        const float d = glm::length(flat) / size * (1.4f + 0.45f * valueNoise3(flat * (3.0f / size + 0.06f), seed)); // ragged outline
        if (d > 1.0f || h < -2.5f - 2.0f * d) return AIR; // shallow: a pad, no curtain down the edge of a ledge
        const float s = static_cast<float>(c.step);
        const u64 k = hash3(static_cast<i64>(std::floor(p.x / s)), std::abs(n.y) > 0.7f ? 0 : static_cast<i64>(std::floor(p.y / s)), static_cast<i64>(std::floor(p.z / s)), seed);
        const float top = thick * (1.0f - d * d) * (0.65f + 0.35f * valueNoise3(flat * 0.35f, seed + 1)) + 0.9f * hashToFloat(k);
        if (h > top) return AIR;
        if (m[2] != AIR && h > top - 1.2f * s && hashToFloat(hashCombine(k, 1)) < 0.07f) return m[2];
        return m[1] != AIR && h > top * 0.6f && hashToFloat(hashCombine(k, 2)) < 0.4f ? m[1] : m[0];
    });
}

// Spider web across a corner between wall and ceiling, with a few wrapped bundles. m = thread, bundle.
void web(const Canvas& c, vec3 n, float size, const Mats& m, Rng rng) {
    const float turn = rng.range(-0.7f, 0.7f), tilt = rng.range(-0.35f, 0.35f);
    vec3 t, b;
    tangents(n, t, b);
    const vec3 u = glm::normalize(n * std::cos(turn) + t * std::sin(turn));
    const vec3 v = glm::normalize(vec3(0, 1, 0) + glm::cross(u, vec3(0, 1, 0)) * tilt), w = glm::normalize(glm::cross(u, v));
    const vec3 o = u * (size * 0.42f);
    const int spokes = rng.rangeInt(9, 14);
    const float gap = rng.range(2.6f, 4.0f), phase = rng.range(0.0f, 1.0f), half = 0.55f * static_cast<float>(c.step);
    c.draw(o - size, o + size, [&](vec3 p) -> MaterialId {
        const vec3 q = p - o;
        const float x = glm::dot(q, u), y = glm::dot(q, v), r = std::sqrt(x * x + y * y);
        if (r > size) return AIR;
        if (std::abs(glm::dot(q, w) - 0.06f * r * r / size) > half) return AIR;
        const float a = (std::atan2(y, x) / (2.0f * PI) + phase) * spokes, off = std::abs(a - std::round(a)) / spokes * 2.0f * PI * r;
        if (off < half) return m[0];
        const float sag = r + 1.4f * (1.0f - 4.0f * (a - std::round(a)) * (a - std::round(a))); // threads hang between the spokes
        const float k = sag / gap;
        return r < size * 0.86f && std::abs(k - std::round(k)) * gap < half * 0.8f ? m[0] : AIR;
    });
    for (int i = rng.rangeInt(0, 3); i > 0 && m[1] != AIR; --i) {
        const vec3 at = o + u * rng.range(-0.5f, 0.5f) * size + v * rng.range(-0.6f, 0.3f) * size;
        const float r = std::max(size * rng.range(0.05f, 0.09f), 1.2f);
        capsule(c, at, at - vec3(0, r * 2.4f, 0), r, r * 0.7f, m[1]);
    }
}

// Glowworm threads: fine silk with shining drops. m = thread, drop.
void glowworms(const Canvas& c, float radius, float len, const Mats& m, u64 seed) {
    const float s = static_cast<float>(c.step);
    c.draw(vec3(-radius, -len, -radius), vec3(radius, EMBED, radius), [&](vec3 p) -> MaterialId {
        if (p.x * p.x + p.z * p.z > radius * radius) return AIR;
        const u64 h = hash2(static_cast<i64>(std::floor(p.x / s)), static_cast<i64>(std::floor(p.z / s)), seed);
        if (hashToFloat(h) > 0.04f) return AIR;
        const float l = len * (0.2f + 0.8f * hashToFloat(hashCombine(h, 1))), y = -p.y;
        if (y > l) return AIR;
        return y > l - s || (static_cast<i64>(std::floor(y / s)) % 4 == 3 && hashToFloat(hash3(static_cast<i64>(h), static_cast<i64>(std::floor(y / s)), 0, 7)) < 0.55f) ? m[1] : m[0];
    });
}

// Loose bones and a skull. m = bone, darker bone.
void bones(const Canvas& c, float size, const Mats& m, Rng rng) {
    for (int i = rng.rangeInt(3, 8); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), l = size * rng.range(0.25f, 0.6f), r = std::max(size * 0.04f, 0.6f);
        const vec3 o(rng.range(-0.8f, 0.8f) * size, rng.range(0.4f, 1.2f), rng.range(-0.8f, 0.8f) * size);
        const vec3 e = o + vec3(std::cos(a) * l, rng.range(0.0f, 0.3f) * l, std::sin(a) * l);
        const MaterialId mat = m[1] != AIR && rng.chance(0.35f) ? m[1] : m[0];
        capsule(c, o, e, r, r, mat);
        capsule(c, o, o, r * 1.7f, r * 1.7f, mat), capsule(c, e, e, r * 1.7f, r * 1.7f, mat);
    }
    if (size < 5.0f || !rng.chance(0.5f)) return;
    const float r = size * 0.2f, a = rng.range(0.0f, 2.0f * PI);
    const vec3 f(std::cos(a), 0.0f, std::sin(a)), side(-f.z, 0.0f, f.x), o(0.0f, r * 0.8f, 0.0f);
    c.draw(o - r * 1.6f, o + r * 1.6f, [&](vec3 p) -> MaterialId {
        const vec3 q = p - o;
        const float x = glm::dot(q, f), z = glm::dot(q, side);
        const bool skull = glm::length(vec3(x * 0.85f, q.y, z)) < r || (x > 0 && x < r * 1.5f && std::abs(z) < r * 0.55f && q.y < r * 0.05f && q.y > -r * 0.8f);
        const bool eye = x > r * 0.45f && std::abs(std::abs(z) - r * 0.42f) < r * 0.27f && std::abs(q.y - r * 0.1f) < r * 0.27f;
        return skull && !eye ? m[0] : AIR;
    });
}

// Skeleton of a giant, half sunk into the ground: spine on arched ribs, skull in front. `len` = whole length.
void skeleton(const Canvas& c, float len, const Mats& m, Rng rng) {
    const float a = rng.range(0.0f, 2.0f * PI), arch = len * rng.range(0.17f, 0.23f), bend = rng.range(-0.25f, 0.25f) * len;
    const vec3 f(std::cos(a), 0.0f, std::sin(a)), side(-f.z, 0.0f, f.x);
    const float r = std::max(len * 0.017f, 0.9f);
    auto spine = [&](float s) { // s = -0.5 (tail) .. 0.5 (neck)
        return f * (s * len) + side * (bend * s * s) + vec3(0.0f, arch * (0.35f + 0.65f * std::cos(s * 2.6f)), 0.0f);
    };
    constexpr int SEG = 14;
    for (int i = 0; i < SEG; ++i) {
        const float s0 = -0.5f + 0.86f * static_cast<float>(i) / SEG, s1 = -0.5f + 0.86f * static_cast<float>(i + 1) / SEG;
        const vec3 p0 = spine(s0), p1 = spine(s1);
        capsule(c, p0, p1, r * 0.9f, r * 0.9f, m[0]);
        capsule(c, p0, p0 + vec3(0, r * 2.2f, 0), r * 0.9f, r * 0.5f, m[1] != AIR ? m[1] : m[0]);
        if (i < 3 || i > 11) continue;
        if (rng.chance(0.12f)) continue; // lost ribs
        const float w = arch * (0.62f + 0.38f * std::sin(static_cast<float>(i - 3) / 8.0f * PI)), broken = rng.chance(0.25f) ? rng.range(0.35f, 0.7f) : 1.0f;
        for (int k = -1; k <= 1; k += 2) {
            vec3 last = p0;
            for (int j = 1; j <= 6; ++j) {
                const float u = static_cast<float>(j) / 6.0f;
                if (k > 0 && u > broken) break;
                const vec3 at = p0 + side * (static_cast<float>(k) * w * std::sin(u * PI * 0.62f)) - vec3(0.0f, (p0.y + 4.0f) * (1.0f - std::cos(u * PI * 0.5f)), 0.0f) + f * (-0.03f * len * u);
                capsule(c, last, at, r * (1.0f - 0.4f * u), r * (0.9f - 0.4f * u), m[0]);
                last = at;
            }
        }
    }
    const vec3 neck = spine(0.36f), head = f * (len * 0.45f) + side * (bend * 0.2f) + vec3(0.0f, len * 0.055f, 0.0f);
    capsule(c, neck, head, r, r, m[0]);
    const float hr = len * 0.062f;
    c.draw(head - hr * 2.6f, head + hr * 2.6f, [&](vec3 p) -> MaterialId {
        const vec3 q = p - head;
        const float x = glm::dot(q, f) / hr, z = std::abs(glm::dot(q, side)) / hr, y = q.y / hr;
        const float taper = 1.0f - 0.28f * std::max(x, 0.0f);
        const bool bone = (x > -1.0f && x < 2.2f && z < taper && y < 0.85f * taper && y > -0.15f && (x > 0.0f || x * x + z * z < 1.1f)) || // cranium and snout
                          (x > -0.4f && x < 2.0f && z < taper * 0.95f && z > taper * 0.5f && y > -0.75f && y < -0.45f);            // jaw
        const bool eye = x > 0.1f && x < 0.75f && z > 0.35f && z < 0.8f && y > 0.15f;
        const bool nose = x > 1.7f && z < 0.25f && y > 0.1f;
        const bool tooth = x > 0.6f && x < 2.1f && z < taper && z > taper * 0.72f && y <= -0.15f && y > -0.45f && std::fmod(x * 4.0f, 1.0f) < 0.5f;
        return (bone && !eye && !nose) || tooth ? m[0] : AIR;
    });
}

// Sand dune: long windward side, steep lee side, ripples across. m = sand, darker ripples, grains on the crest.
void dune(const Canvas& c, float size, float height, const Mats& m, u64 seed) {
    const float ang = 2.0f * PI * hashToFloat(seed), s = static_cast<float>(c.step);
    const vec2 wind(std::cos(ang), std::sin(ang));
    c.draw(vec3(-size, -EMBED, -size), vec3(size, height, size), [&](vec3 p) -> MaterialId {
        const float u = (p.x * wind.x + p.z * wind.y) / size, v = (p.z * wind.x - p.x * wind.y) / size;
        const float bend = u + 0.35f * v * v + 0.12f * valueNoise3(vec3(p.x, 0.0f, p.z) * (3.0f / size), seed + 1); // horns point downwind
        const float d = std::sqrt(bend * bend + v * v);
        if (d > 1.0f) return AIR;
        const float side = 1.0f - v * v, crest = 0.25f;
        const float top = height * side * (bend < crest ? caves_detail::smoothstep(-1.0f, crest, bend) : std::max(1.0f - (bend - crest) / 0.45f, 0.0f));
        if (p.y > top || top < 0.7f || p.y < -3.0f - 5.0f * top / height) return AIR; // shallow at the rim: no cliff on a slope
        const float ripple = std::sin(bend * size * 0.9f + 1.5f * valueNoise3(vec3(p.x, 0.0f, p.z) * 0.12f, seed + 2));
        if (m[2] != AIR && std::abs(bend - crest) < 1.5f * s / size) return m[2];
        return m[1] != AIR && p.y > top - 1.6f * s && ripple > 0.45f ? m[1] : m[0];
    });
}

// Clutch of eggs on any surface: upright ovals leaning on each other. m = shell, spots, one that glows from within.
void eggs(const Canvas& c, vec3 n, float size, const Mats& m, Rng rng) {
    const vec3 t = glm::normalize(glm::cross(n, std::abs(n.y) < 0.8f ? vec3(0, 1, 0) : vec3(1, 0, 0))), b = glm::cross(n, t);
    const int count = rng.rangeInt(5, 13);
    for (int i = 0; i < count; ++i) {
        const float a = static_cast<float>(i) * 2.4f + rng.range(-0.3f, 0.3f), far = size * std::sqrt((static_cast<float>(i) + 0.3f) / static_cast<float>(count));
        const float r = std::max(size * rng.range(0.15f, 0.25f), c.thin()), l = r * rng.range(1.25f, 1.6f);
        const vec3 o = (t * std::cos(a) + b * std::sin(a)) * far + n * (l * 0.55f);
        const vec3 axis = glm::normalize(n + (t * std::cos(a) + b * std::sin(a)) * rng.range(0.0f, 0.4f));
        const MaterialId shell = m[2] != AIR && rng.chance(0.22f) ? m[2] : m[0];
        const u64 seed = rng.next();
        c.draw(o - l, o + l, [&](vec3 p) -> MaterialId {
            const vec3 q = p - o;
            const float h = glm::dot(q, axis), taper = 1.0f + 0.25f * h / l; // the lower end is the blunt one
            const float d = glm::length(q - axis * h) * taper / r;
            if (d * d + h * h / (l * l) > 1.0f) return AIR;
            return m[1] != AIR && valueNoise3(q * 0.7f, seed) > 0.42f ? m[1] : shell;
        });
    }
}

// Honeycomb on a wall or ceiling: a ragged slab of six-sided cells, open, capped or filled with something that glows.
// m = wax, filling, glowing larva.
void comb(const Canvas& c, vec3 n, float size, const Mats& m, u64 seed) {
    const vec3 t = glm::normalize(glm::cross(n, std::abs(n.y) < 0.8f ? vec3(0, 1, 0) : vec3(1, 0, 0))), b = glm::cross(n, t);
    const float s = static_cast<float>(c.step), cell = 3.4f + 1.6f * hashToFloat(seed), thick = std::clamp(size * 0.16f, 3.0f, 9.0f);
    c.draw(vec3(-size * 1.1f), vec3(size * 1.1f), [&](vec3 p) -> MaterialId {
        const float h = glm::dot(p, n), x = glm::dot(p, t), y = glm::dot(p, b);
        const float d = std::sqrt(x * x + y * y) / size + 0.3f * valueNoise3(vec3(x, y, 0.0f) * (2.5f / size), seed + 1);
        if (d > 0.8f || h < -EMBED * 0.6f) return AIR;
        const float top = thick * (1.0f - 0.7f * d * d);
        if (h > top) return AIR;
        // Nearest centre of a hexagonal lattice: the better one of two shifted rectangular ones.
        const vec2 q(x / cell, y / cell), r(1.0f, 1.7320508f);
        const vec2 ca = glm::floor(q / r) + 0.5f, cb = glm::floor((q - r * 0.5f) / r) + 0.5f;
        const vec2 da = q - ca * r, db = q - r * 0.5f - cb * r;
        const bool first = glm::dot(da, da) < glm::dot(db, db);
        const vec2 e = glm::abs(first ? da : db);
        const float edge = std::max(e.x, 0.5f * e.x + 0.8660254f * e.y); // 0 centre .. 0.5 wall
        if (h < top - thick * 0.7f || edge > 0.5f - 0.55f * std::max(s, 1.0f) / cell || s > 2.0f) return m[0];
        const vec2 id = first ? ca : cb;
        const float roll = hashToFloat(hash3(static_cast<i64>(std::floor(id.x * 2.0f)), static_cast<i64>(std::floor(id.y * 2.0f)), first ? 0 : 1, seed));
        if (roll < 0.14f && m[2] != AIR) return h < top - 1.0f ? m[2] : AIR;
        if (roll < 0.45f && m[1] != AIR) return m[1];
        return AIR;
    });
}

// Tuft of blades or bristles. m = blade, tip.
void tuft(const Canvas& c, float height, const Mats& m, u64 seed) {
    const float s = static_cast<float>(c.step), radius = std::max(height * 0.6f, 1.5f);
    c.draw(vec3(-radius, -4.0f, -radius), vec3(radius, height, radius), [&](vec3 p) -> MaterialId {
        const float d = glm::length(vec2(p.x, p.z)) / radius;
        if (d > 1.0f) return AIR;
        const float h = std::max(p.y, 0.0f), k = 1.0f + 0.5f * (h / height); // blades lean outwards
        const u64 b = hash2(static_cast<i64>(std::floor(p.x / (k * s))), static_cast<i64>(std::floor(p.z / (k * s))), seed);
        if (hashToFloat(b) > 0.45f - 0.2f * d) return AIR;
        const float top = height * (1.0f - 0.55f * d) * (0.45f + 0.55f * hashToFloat(hashCombine(b, 1)));
        if (p.y > top) return AIR;
        return m[1] != AIR && p.y > top - std::max(1.0f * s, top * 0.18f) ? m[1] : m[0];
    });
}

// Plants with shining bulbs: nodding on curved stems (floor) or strung on threads (ceiling). m = bulb, stem, calyx.
void lanterns(const Canvas& c, float dir, float len, const Mats& m, Rng rng) {
    const int count = rng.rangeInt(1, 5);
    for (int i = 0; i < count; ++i) {
        const float l = len * (i == 0 ? 1.0f : rng.range(0.45f, 0.9f)), a = rng.range(0.0f, 2.0f * PI), rb = std::max(l * rng.range(0.07f, 0.12f), 1.1f);
        const vec3 out(std::cos(a), 0.0f, std::sin(a)), o = out * (i == 0 ? 0.0f : l * 0.12f);
        if (dir > 0.0f) {
            vec3 last = o - vec3(0, 3, 0);
            for (int j = 1; j <= 6; ++j) { // rises, then bows over
                const float u = static_cast<float>(j) / 6.0f;
                const vec3 at = o + out * (l * 0.4f * u * u) + vec3(0.0f, l * 0.88f * std::sin(u * 2.0f), 0.0f);
                capsule(c, last, at, 0.6f + l * 0.012f, 0.6f, m[1]);
                last = at;
            }
            const vec3 bulb = last - vec3(0.0f, rb * 1.3f, 0.0f);
            capsule(c, last, last - vec3(0.0f, rb * 0.5f, 0.0f), rb * 0.5f, rb * 0.8f, m[2] != AIR ? m[2] : m[1]);
            capsule(c, bulb, bulb - vec3(0.0f, rb * 0.6f, 0.0f), rb, rb * 0.65f, m[0]);
        } else {
            capsule(c, o + vec3(0, EMBED * 0.5f, 0), o - vec3(0, l - rb, 0), 0.6f, 0.6f, m[1]);
            for (int j = 0, n = rng.rangeInt(1, 4); j < n; ++j) {
                const vec3 at = o - vec3(0.0f, (l - rb) * (1.0f - 0.24f * static_cast<float>(j)), 0.0f) + (j ? vec3(rng.range(-1.0f, 1.0f), 0.0f, rng.range(-1.0f, 1.0f)) * rb : vec3(0.0f));
                const float r = rb * (j ? rng.range(0.55f, 0.8f) : 1.0f);
                if (m[2] != AIR) capsule(c, at + vec3(0, r, 0), at + vec3(0, r, 0), r * 0.6f, r * 0.6f, m[2]);
                capsule(c, at, at - vec3(0, r * 0.5f, 0), r, r * 0.7f, m[0]);
            }
        }
    }
}

// Chimneys with an open mouth: smokers, sulphur vents, spatter cones. m = body, crust, filling of the mouth.
void vents(const Canvas& c, float height, const Mats& m, Rng rng) {
    const int count = rng.rangeInt(1, 4);
    for (int i = 0; i < count; ++i) {
        const float h = height * (i == 0 ? 1.0f : rng.range(0.3f, 0.7f)), foot = std::max(h * rng.range(0.32f, 0.5f), 2.5f), mouth = std::max(foot * rng.range(0.36f, 0.5f), 1.8f);
        const vec3 o = i == 0 ? vec3(0.0f) : vec3(rng.range(-1.0f, 1.0f), 0.0f, rng.range(-1.0f, 1.0f)) * height * 0.5f;
        const u64 seed = rng.next();
        c.draw(o + vec3(-foot * 1.3f, -EMBED, -foot * 1.3f), o + vec3(foot * 1.3f, h, foot * 1.3f), [&](vec3 p) -> MaterialId {
            const vec3 q = p - o;
            const float t = std::clamp(q.y / h, 0.0f, 1.0f), rough = 1.0f + 0.22f * valueNoise3(q * 0.3f, seed);
            const float r = (mouth + (foot - mouth) * std::pow(1.0f - t, 1.7f)) * rough, d = glm::length(vec2(q.x, q.z));
            if (d > r) return AIR;
            const float hole = (mouth - std::max(1.0f, mouth * 0.35f)) * rough;
            if (d < hole && q.y > h * 0.72f) return q.y < h * 0.86f && m[2] != AIR ? m[2] : AIR;
            return m[1] != AIR && (q.y > h * 0.88f || valueNoise3(vec3(q.x, q.y * 0.25f, q.z) * 0.5f, seed + 1) > 0.25f) ? m[1] : m[0];
        });
    }
}

// Broken-open geode: a round shell with an agate rim and crystals growing inwards. m = shell, rim, crystals.
void geode(const Canvas& c, vec3 n, float r, const Mats& m, Rng rng) {
    const vec3 open = glm::normalize(n + vec3(rng.range(-0.5f, 0.5f), rng.range(0.0f, 0.4f), rng.range(-0.5f, 0.5f)));
    const vec3 o = n * (r * 0.45f);
    constexpr int DIRS = 48;
    std::array<vec3, DIRS> dirs;
    std::array<float, DIRS> len;
    const float spin = rng.range(0.0f, 6.0f);
    for (int i = 0; i < DIRS; ++i) {
        const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / DIRS, q = std::sqrt(1.0f - y * y), a = 2.39996f * static_cast<float>(i) + spin;
        dirs[i] = vec3(q * std::cos(a), y, q * std::sin(a)), len[i] = rng.range(0.18f, 0.55f);
    }
    const u64 seed = rng.next();
    c.draw(o - r * 1.12f, o + r * 1.12f, [&](vec3 p) -> MaterialId {
        const vec3 q = p - o;
        const float d = std::max(glm::length(q), 0.01f), cut = glm::dot(q, open) / r;
        const float e = d / (r * (1.0f + 0.1f * valueNoise3(q * (3.0f / r), seed)));
        if (e > 1.0f || cut > 0.42f + 0.12f * valueNoise3(q * (5.0f / r), seed + 1)) return AIR;
        if (e > 0.87f) return m[0];
        if (e > 0.76f) return m[1] != AIR ? m[1] : m[0];
        int best = 0;
        float dot = -2.0f;
        for (int i = 0; i < DIRS; ++i)
            if (const float k = glm::dot(q, dirs[i]); k > dot) dot = k, best = i;
        const float along = (0.76f - e) / len[best]; // 0 at the rim .. 1 at the tip
        if (along > 1.0f) return AIR;
        const float side = std::sqrt(std::max(d * d - dot * dot, 0.0f)) / r;
        return side < 0.15f * (1.0f - along) + 0.4f * c.step / r ? m[2] : AIR;
    });
}

// Sinter basins with standing water: rims hold the water at one level each, lower basins hug the upper ones. Solid
// below, so nothing leaks whatever the floor does. m = rim, liquid, bed.
void pools(const Canvas& c, float size, int count, const Mats& m, Rng rng) {
    const float turn = rng.range(0.0f, 2.0f * PI), wall = std::max(1.5f, 1.5f * static_cast<float>(c.step));
    float level = static_cast<float>(count - 1) * rng.range(2.5f, 4.0f) + std::max(3.0f, size * 0.12f);
    vec2 at(0.0f);
    for (int i = 0; i < count; ++i) {
        const float r = size * (i == 0 ? 1.0f : rng.range(0.5f, 0.85f)) / (count > 1 ? 1.9f : 1.0f);
        const float rim = std::round(level), depth = std::max(2.0f, r * 0.22f);
        c.draw(vec3(at.x - r * 1.35f, -foot(size), at.y - r * 1.35f), vec3(at.x + r * 1.35f, rim, at.y + r * 1.35f), [&](vec3 p) -> MaterialId {
            const vec2 q = vec2(p.x, p.z) - at;
            const float a = std::atan2(q.y, q.x), d = glm::length(q);
            const float edge = r * (1.0f + 0.13f * std::sin(a * 3.0f + turn) + 0.07f * std::sin(a * 7.0f + 2.0f * turn));
            const float skirt = std::min((rim - p.y) * 0.35f, r * 0.2f); // the outside spreads towards the foot
            if (d > edge + skirt) return AIR;
            if (d > edge - wall) return m[0];
            const float in = 1.0f - d / (edge - wall);
            if (p.y > rim - static_cast<float>(c.step)) return AIR; // water stands one voxel below the rim
            const float bed = rim - 1.0f - depth * std::min(1.0f, 0.35f + 2.0f * in);
            if (p.y > bed) return m[1];
            return m[2] != AIR ? m[2] : m[0];
        });
        const float a = turn + rng.range(-0.9f, 0.9f);
        at += vec2(std::cos(a), std::sin(a)) * r * 1.25f;
        level = std::max(2.0f, level - rng.range(2.0f, 4.5f));
    }
}

// Desert rose, sulphur rose, shard bush: thin round plates through one middle, bright at their rims. m = plate, rim, core.
void rose(const Canvas& c, vec3 n, float size, const Mats& m, Rng rng) {
    constexpr int MAX = 13;
    std::array<vec3, MAX> axis, mid;
    std::array<float, MAX> rad;
    const int count = std::clamp(static_cast<int>(7.0f + size * 0.12f) + rng.rangeInt(0, 2), 6, MAX);
    const vec3 o = n * (size * 0.3f);
    for (int i = 0; i < count; ++i) {
        const float y = rng.range(-1.0f, 1.0f), a = 2.39996f * static_cast<float>(i) + rng.range(-0.4f, 0.4f), q = std::sqrt(1.0f - y * y);
        axis[i] = vec3(q * std::cos(a), y, q * std::sin(a));
        rad[i] = size * (i == 0 ? 0.75f : rng.range(0.4f, 0.75f));
        mid[i] = vec3(rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f)) * (size * 0.12f);
    }
    const float half = std::max(size * 0.045f, c.thin()), core = size * 0.24f;
    c.draw(o - size * 0.96f, o + size * 0.96f, [&](vec3 p) -> MaterialId {
        const vec3 q = p - o;
        if (m[2] != AIR && glm::dot(q, q) < core * core) return m[2];
        MaterialId hit = AIR;
        for (int i = 0; i < count; ++i) {
            const vec3 d = q - mid[i];
            const float h = glm::dot(d, axis[i]), r2 = (glm::dot(d, d) - h * h) / (rad[i] * rad[i]);
            if (r2 > 1.0f || std::abs(h) > std::max(half * (1.25f - 0.6f * r2), c.thin())) continue;
            if (r2 < 0.72f || m[1] == AIR) return m[0];
            hit = m[1];
        }
        return hit;
    });
}

// Curls of fibrous gypsum or ice pressed out of the rock ("ram's horns"): bundles that bend over and roll up.
// m = fibre, second fibre.
void curls(const Canvas& c, vec3 n, float size, const Mats& m, Rng rng) {
    vec3 t, b;
    tangents(n, t, b);
    for (int i = rng.rangeInt(3, 6); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), l = size * rng.range(0.55f, 1.0f), r = l * rng.range(0.08f, 0.13f);
        const vec3 side = t * std::cos(a) + b * std::sin(a), drift = glm::cross(n, side) * rng.range(-0.02f, 0.02f) * l;
        const float turns = rng.range(3.5f, 8.0f); // radians rolled up
        constexpr int SEG = 16;
        vec3 at = side * rng.range(0.0f, 0.3f) * size - n * 2.0f;
        float angle = 0.0f;
        const MaterialId mat = m[1] != AIR && rng.chance(0.4f) ? m[1] : m[0];
        for (int j = 0; j < SEG; ++j) {
            const float u = static_cast<float>(j) / SEG, step = l * 0.13f * (1.0f - 0.8f * u);
            const vec3 next = at + (n * std::cos(angle) + side * std::sin(angle)) * step + drift;
            capsule(c, at, next, r * (1.0f - 0.55f * u), r * (1.0f - 0.55f * (u + 1.0f / SEG)), mat);
            at = next, angle += turns / SEG * (0.5f + u);
        }
    }
}

// Blisters: hollow shells, most of them burst open. m = shell, broken rim and inside, what lies in them.
void bubbles(const Canvas& c, vec3 n, float size, const Mats& m, Rng rng) {
    vec3 t, b;
    tangents(n, t, b);
    for (int i = 0, count = rng.rangeInt(1, 5); i < count; ++i) {
        const float r = std::max(size * (i == 0 ? 1.0f : rng.range(0.25f, 0.6f)), 1.8f), a = rng.range(0.0f, 2.0f * PI);
        const vec3 o = (t * std::cos(a) + b * std::sin(a)) * (i == 0 ? 0.0f : std::min(size * 1.6f - r, size + r * 0.65f)) + n * (r * rng.range(0.05f, 0.4f));
        const vec3 open = glm::normalize(n + (t * rng.range(-1.0f, 1.0f) + b * rng.range(-1.0f, 1.0f)) * 0.8f);
        const float wall = std::max(r * 0.09f, 1.05f * static_cast<float>(c.step)), cut = rng.chance(0.25f) ? 2.0f : rng.range(0.25f, 0.75f), low = n.y > 0.5f ? EMBED : 3.0f;
        const u64 seed = rng.next();
        c.draw(o - vec3(r) - glm::abs(n) * low, o + vec3(r), [&](vec3 p) -> MaterialId {
            const vec3 q = p - o;
            const float h = glm::dot(q, n), d = h < 0.0f ? glm::length(q - n * h) : glm::length(q);
            if (d > r || h < -low) return AIR;
            const float edge = glm::dot(q, open) / r + 0.22f * valueNoise3(q * (4.0f / r), seed);
            if (edge > cut) return AIR;
            if (d < r - wall) return h < -0.25f * r || (m[2] != AIR && h < 0.0f) ? (m[2] != AIR ? m[2] : m[0]) : AIR;
            return m[1] != AIR && (edge > cut - 0.14f || valueNoise3(q * 0.3f, seed + 1) > 0.45f) ? m[1] : m[0];
        });
    }
}

// Ropy lava: a low tongue wrinkled into bent ropes. m = crust, shaded furrows, glow in the deepest cracks.
void ropes(const Canvas& c, float size, float height, const Mats& m, u64 seed) {
    const float ang = 2.0f * PI * hashToFloat(seed), wave = std::clamp(size * 0.11f, 2.6f, 5.0f), s = static_cast<float>(c.step);
    const vec2 along(std::cos(ang), std::sin(ang));
    c.draw(vec3(-size, -EMBED, -size), vec3(size, height + 2.0f, size), [&](vec3 p) -> MaterialId {
        const float u = (p.x * along.x + p.z * along.y) / size, v = (p.z * along.x - p.x * along.y) / size;
        const vec3 flat = vec3(p.x, 0.0f, p.z);
        const float d = std::sqrt(u * u + 1.7f * v * v) * (1.0f + 0.25f * valueNoise3(flat * (3.0f / size), seed + 1));
        if (d > 1.0f || p.y < -EMBED) return AIR;
        // The ropes bow downstream where the flow was fastest.
        const float rope = std::sin((u * size + 2.6f * v * v * size + 2.0f * valueNoise3(flat * 0.1f, seed + 2)) * 2.0f * PI / wave);
        const float top = height * std::sqrt(1.0f - d) + 1.1f * rope;
        if (p.y > top) return AIR;
        if (p.y < top - 1.4f * s || rope > -0.45f) return m[0];
        return m[2] != AIR && valueNoise3(flat * 0.14f, seed + 3) > 0.05f ? m[2] : m[1] != AIR ? m[1] : m[0];
    });
}

// Bare dead tree: charred, frozen or turned to stone. m = wood, cracks (embers, ice), broken ends.
void snag(const Canvas& c, float height, const Mats& m, Rng rng) {
    const float r0 = std::max(height * rng.range(0.055f, 0.085f), 0.9f), bend = rng.range(-0.1f, 0.1f) * height, turn = rng.range(0.0f, 2.0f * PI);
    const vec3 lean(std::cos(turn), 0.0f, std::sin(turn));
    const u64 seed = rng.next();
    auto trunk = [&](float u) { return lean * (bend * u * u) + vec3(0.0f, u * height * 0.9f, 0.0f); };
    const float R = r0 * 2.2f + std::abs(bend) + 1.0f;
    c.draw(vec3(-R, -EMBED, -R), vec3(R, height, R), [&](vec3 p) -> MaterialId {
        const float u = std::clamp(p.y / (height * 0.9f), 0.0f, 1.0f), a = std::atan2(p.z, p.x);
        const vec3 q = p - trunk(u);
        const float d = glm::length(vec2(q.x, q.z));
        const float flare = 1.0f + 0.9f * std::pow(1.0f - std::min(u * 5.0f, 1.0f), 2.0f) * (0.6f + 0.4f * std::sin(a * 5.0f + turn));
        const float r = std::max(r0 * (1.0f - 0.6f * u) * flare, c.thin());
        if (d > r || p.y > height * (0.9f + 0.08f * valueNoise3(vec3(p.x, 0.0f, p.z) * 0.8f, seed))) return AIR; // splintered top
        if (m[2] != AIR && u >= 1.0f) return m[2];
        return m[1] != AIR && d > r - 1.5f && valueNoise3(vec3(p.x * 0.55f, p.y * 0.13f, p.z * 0.55f), seed + 1) > 0.42f ? m[1] : m[0];
    });
    for (int i = 0, n = rng.rangeInt(4, 9); i < n; ++i) {
        const float u = rng.range(0.3f, 0.95f), a = 2.4f * static_cast<float>(i) + turn, l = height * rng.range(0.14f, 0.36f) * (1.25f - u * 0.6f), r = r0 * (0.5f - 0.25f * u);
        const vec3 out(std::cos(a), 0.0f, std::sin(a)), from = trunk(u);
        const vec3 elbow = from + out * (l * 0.55f) + vec3(0.0f, l * rng.range(0.0f, 0.3f), 0.0f), end = elbow + out * (l * 0.3f) + vec3(0.0f, l * rng.range(0.2f, 0.55f), 0.0f);
        capsule(c, from, elbow, r, r * 0.7f, m[0]);
        capsule(c, elbow, end, r * 0.7f, r * 0.35f, m[0]);
        const vec3 fork = elbow + glm::cross(out, vec3(0, 1, 0)) * (rng.chance(0.5f) ? 0.3f * l : -0.3f * l) + out * (0.2f * l) + vec3(0.0f, 0.1f * l, 0.0f);
        capsule(c, elbow, fork, r * 0.5f, r * 0.3f, m[2] != AIR ? m[2] : m[0]);
    }
}

// Hoar feathers: flat blades with slanting barbs, spread like a fan. m = shaft and barbs, tips.
void feathers(const Canvas& c, vec3 n, float size, const Mats& m, Rng rng) {
    vec3 t, b;
    tangents(n, t, b);
    for (int i = 0, count = rng.rangeInt(4, 9); i < count; ++i) {
        const float a = 2.39996f * static_cast<float>(i) + rng.range(-0.3f, 0.3f), tilt = i == 0 ? rng.range(0.0f, 0.3f) : rng.range(0.3f, 1.15f), l = size * (i == 0 ? 1.0f : rng.range(0.5f, 0.95f));
        const vec3 out = t * std::cos(a) + b * std::sin(a), axis = n * std::cos(tilt) + out * std::sin(tilt);
        const vec3 wide = glm::normalize(glm::cross(axis, i % 2 ? out + b * 0.3f : n + out * 0.7f)), face = glm::cross(axis, wide);
        const float w = l * rng.range(0.16f, 0.26f), pitch = std::max(3.0f, l * 0.11f), half = std::max(0.62f, 0.6f * static_cast<float>(c.step));
        const vec3 tip = axis * l, reach = glm::abs(wide) * w + glm::abs(face) * half + 1.0f;
        c.draw(glm::min(axis * -2.5f, tip) - reach, glm::max(axis * -2.5f, tip) + reach, [&](vec3 p) -> MaterialId {
            const float h = glm::dot(p, axis), x = std::abs(glm::dot(p, wide));
            if (h < -2.5f || h > l || std::abs(glm::dot(p, face)) > half) return AIR;
            const float u = std::max(h, 0.0f) / l;
            if (x < std::max(0.03f * l * (1.0f - u), c.thin())) return u > 0.8f && m[1] != AIR ? m[1] : m[0];
            const float edge = w * std::sin(PI * std::pow(u, 0.6f));
            const float barb = (h - x) / pitch;
            if (x > edge || (c.step == 1 && barb - std::floor(barb) > 0.55f)) return AIR;
            return m[1] != AIR && x > edge * 0.7f ? m[1] : m[0];
        });
    }
}

// Earth pyramids: soft pillars, each spared by the slab that still lies on top. m = pillar, bands, slab.
void hoodoos(const Canvas& c, float height, const Mats& m, Rng rng) {
    for (int i = 0, count = rng.rangeInt(1, 5); i < count; ++i) {
        const float h = height * (i == 0 ? 1.0f : rng.range(0.35f, 0.8f)), r = std::max(h * rng.range(0.1f, 0.16f), 1.2f), a = 2.4f * static_cast<float>(i) + rng.range(-0.5f, 0.5f);
        const vec3 o = i == 0 ? vec3(0.0f) : vec3(std::cos(a), 0.0f, std::sin(a)) * (height * rng.range(0.25f, 0.42f));
        const float slab = std::max(h * 0.1f, 1.5f), lid = r * rng.range(1.15f, 1.7f), band = rng.range(4.0f, 9.0f);
        const vec2 slope(rng.range(-0.18f, 0.18f), rng.range(-0.18f, 0.18f));
        const u64 seed = rng.next();
        const float R = std::max(lid * 1.25f, r * 2.1f);
        c.draw(o + vec3(-R, -EMBED, -R), o + vec3(R, h, R), [&](vec3 p) -> MaterialId {
            const vec3 q = p - o;
            const float u = std::clamp(q.y / h, 0.0f, 1.0f), d = glm::length(vec2(q.x, q.z));
            const float y = q.y - (h - slab) - (q.x * slope.x + q.z * slope.y);
            if (y > 0.0f) return y < slab * 0.8f && d < lid * (1.0f + 0.22f * valueNoise3(q * (2.5f / lid), seed)) ? (m[2] != AIR ? m[2] : m[0]) : AIR;
            const float gully = 0.12f * std::sin(std::atan2(q.z, q.x) * 7.0f + valueNoise3(q * 0.1f, seed + 1) * 3.0f);
            const float run = r * (0.55f + 1.35f * std::pow(1.0f - u, 1.8f)) * (1.0f + gully * (1.0f - u) + 0.1f * valueNoise3(q * 0.25f, seed + 2));
            if (d > std::max(run, c.thin())) return AIR;
            const float layer = (q.y + 2.0f * valueNoise3(vec3(q.x, 0.0f, q.z) * 0.08f, seed + 3)) / band;
            return m[1] != AIR && layer - std::floor(layer) < 0.28f ? m[1] : m[0];
        });
    }
}
} // namespace

CaveFeature WorldGenerator::loadCaveFeature(const nlohmann::json& f, float maxReach) const {
    using T = CaveFeature::Type;
    constexpr auto FLOOR = CaveFeature::FLOOR, CEILING = CaveFeature::CEILING, WALL = CaveFeature::WALL;
    // Name, shape, the surfaces it can stand on (the first is the default) and its reach relative to its size.
    struct Kind {
        const char* name;
        T type;
        std::vector<CaveFeature::Surface> on;
        float reach;
    };
    static const Kind kinds[] = {{"stalactite", T::Stalactite, {CEILING}, 1.1f}, {"stalagmite", T::Stalagmite, {FLOOR}, 1.1f},
                                 {"column", T::Column, {FLOOR}, 0.9f},           {"curtain", T::Curtain, {CEILING}, 1.1f},
                                 {"straws", T::Straws, {CEILING}, 1.1f},         {"terrace", T::Terrace, {FLOOR}, 1.3f},
                                 {"rubble", T::Rubble, {FLOOR}, 3.3f},           {"crystals", T::Crystals, {FLOOR, CEILING, WALL}, 1.1f},
                                 {"basalt", T::Basalt, {FLOOR}, 1.1f},           {"mushrooms", T::Mushrooms, {FLOOR}, 1.7f},
                                 {"roots", T::Roots, {CEILING}, 1.1f},           {"fern", T::Fern, {FLOOR}, 1.1f},
                                 {"shelf", T::Shelf, {WALL}, 2.6f},              {"flow", T::Flow, {WALL}, 0.75f},
                                 {"vines", T::Vines, {WALL}, 1.1f},              {"cushion", T::Cushion, {FLOOR, CEILING, WALL}, 1.1f},
                                 {"web", T::Web, {WALL}, 1.5f},                  {"glowworms", T::Glowworms, {CEILING}, 1.1f},
                                 {"bones", T::Bones, {FLOOR}, 1.6f},             {"skeleton", T::Skeleton, {FLOOR}, 0.75f},
                                 {"tuft", T::Tuft, {FLOOR}, 1.1f},               {"lantern", T::Lantern, {FLOOR, CEILING}, 1.1f},
                                 {"vent", T::Vent, {FLOOR}, 1.2f},               {"geode", T::Geode, {FLOOR, WALL}, 1.7f},
                                 {"pool", T::Pool, {FLOOR}, 2.0f},               {"dune", T::Dune, {FLOOR}, 1.1f},
                                 {"eggs", T::Eggs, {FLOOR, CEILING, WALL}, 1.5f}, {"comb", T::Comb, {WALL, CEILING}, 1.2f},
                                 {"beard", T::Beard, {CEILING}, 1.1f},           {"lianas", T::Lianas, {CEILING}, 1.1f},
                                 {"rose", T::Rose, {FLOOR, CEILING, WALL}, 1.3f}, {"curl", T::Curl, {FLOOR, CEILING, WALL}, 1.1f},
                                 {"bubble", T::Bubble, {FLOOR, CEILING, WALL}, 1.65f}, {"ropes", T::Ropes, {FLOOR}, 1.1f},
                                 {"snag", T::Snag, {FLOOR}, 1.0f},               {"feather", T::Feather, {FLOOR, CEILING, WALL}, 1.1f},
                                 {"hoodoo", T::Hoodoo, {FLOOR}, 1.0f}};
    CaveFeature c;
    const std::string type = f.at("type").get<std::string>();
    const auto* k = std::find_if(std::begin(kinds), std::end(kinds), [&](const Kind& e) { return type == e.name; });
    if (k == std::end(kinds)) throw std::runtime_error("Unknown cave feature: " + type);
    c.type = k->type;
    c.surface = k->on.front();
    if (f.contains("on")) {
        const std::string on = f["on"].get<std::string>();
        c.surface = on == "floor" ? FLOOR : on == "ceiling" ? CEILING : WALL;
        if (std::find(k->on.begin(), k->on.end(), c.surface) == k->on.end() || (c.surface == WALL && on != "wall"))
            throw std::runtime_error("Cave feature " + type + " cannot grow on " + on);
    }
    const auto& m = f.at("materials");
    for (size_t i = 0; i < m.size() && i < 3; ++i) c.materials[i] = m[i].is_null() ? AIR : mats_.id(m[i].get<std::string>());
    c.size = vec2(f.at("size")[0].get<float>(), f.at("size")[1].get<float>()) / voxelSize_;
    c.chance = f.value("chance", 1.0f);
    // Shapes must stay within the reach of their grid (placeCaveFeatures), or chunk borders would cut them; walls are
    // up to WALL_REACH away from their anchor.
    if (c.surface == WALL) maxReach -= WALL_REACH[maxReach > 30.0f ? 1 : 0];
    if (c.size.y * k->reach > maxReach) throw std::runtime_error("Cave feature larger than the reach of its grid: " + type);
    return c;
}

float WorldGenerator::supportedSize(const CaveFeature& f, float size, dvec3 at, const CavePick& k, float depth,
                                    const std::vector<const CaveForm*>& forms) const {
    using T = CaveFeature::Type;
    if (f.surface != CaveFeature::FLOOR) return size;
    const float wide = f.type == T::Basalt || f.type == T::Terrace || f.type == T::Pool ? 0.85f : f.type == T::Dune || f.type == T::Ropes ? 0.75f : f.type == T::Vent || f.type == T::Cushion || f.type == T::Bubble ? 0.5f : f.type == T::Hoodoo ? 0.4f : f.type == T::Skeleton ? 0.3f : 0.0f;
    if (wide == 0.0f) return size;
    if (f.type == T::Pool) { // entrances are carved afterwards and could cut a rim open (D-H3)
        std::vector<const CaveEntrance*> es;
        const double r = 2.0 * size;
        entrancesNear(at.x - r, at.z - r, at.x + r, at.z + r, es);
        for (const CaveEntrance* e : es)
            if (at.y + r > e->lo.y && at.y - r < e->hi.y) return 0.0f;
    }
    std::array<double, 8> px, py, pz;
    std::array<float, 8> pc, pl{}, pa, pb;
    for (float part : {1.0f, 0.6f, 0.36f}) {
        const float r = size * part;
        if (r < 4.0f) break;
        const float deep = f.type == T::Vent || f.type == T::Skeleton || f.type == T::Bubble || f.type == T::Hoodoo || f.type == T::Ropes ? EMBED : f.type == T::Cushion || f.type == T::Dune ? 5.0f : foot(r);
        for (int q = 0; q < 8; ++q) {
            const float a = static_cast<float>(q) * 0.25f * PI;
            px[q] = at.x + std::cos(a) * r * wide, py[q] = at.y - static_cast<double>(deep) + 1.0, pz[q] = at.z + std::sin(a) * r * wide;
        }
        nCheese_.positions3D(pc.data(), 8, px.data(), py.data(), pz.data());
        nTunnelA_.positions3D(pa.data(), 8, px.data(), py.data(), pz.data());
        nTunnelB_.positions3D(pb.data(), 8, px.data(), py.data(), pz.data());
        if (k.shape.large > 0.0f) nCheeseLarge_.positions3D(pl.data(), 8, px.data(), py.data(), pz.data());
        int rock = 0;
        for (int q = 0; q < 8; ++q)
            rock += !caveCarved(pc[q], pl[q], pa[q], pb[q], depth, k.shape, underground_[k.biome], formField(forms.data(), forms.size(), dvec3(px[q], py[q], pz[q])));
        if (rock >= 7) return r;
    }
    return size < 4.0f ? size : 0.0f;
}

// Middle of a room (D-H5): the tallest free space near the room's centre and what stands (or hangs) there.
WorldGenerator::RoomPiece WorldGenerator::buildRoomPiece(int grid, const CaveRegion& cell) const {
    RoomPiece best;
    const dvec3 cellSize = roomSize_[grid];
    const dvec3 centre = cell.q * cellSize;
    Rng rng(hashCombine(cell.hash, 0xCE27));
    constexpr int TRIES = 6;
    const int n = static_cast<int>(cellSize.y * 1.5 / 2.0);
    std::vector<double> xs(n), ys(n), zs(n);
    std::vector<float> ch(n), cl(n), ta(n), tb(n), ua(n), ub(n), uc(n);
    std::vector<u8> air(n), biome(n);
    float bestRoom = 14.0f;
    int bestBiome = -1;
    dvec3 floorAt{0.0}, ceilingAt{0.0};
    CavePick bestPick;
    std::vector<const CaveForm*> forms;
    formsNear(centre - cellSize - 110.0, centre + cellSize + 110.0, forms);
    float bestDepth = 0.0f;
    auto owns = [&](dvec3 p) { // is this floor still in the room?
        CaveRegion rooms[MAX_REGION_CANDIDATES];
        return nearestRoom(grid, rooms, roomCandidates(grid, p, p, rooms, MAX_REGION_CANDIDATES), p).hash == cell.hash;
    };
    for (int t = 0; t < TRIES; ++t) {
        const double spread = cellSize.x * 0.22;
        const double x = std::floor(centre.x + (t ? rng.range(-1.0f, 1.0f) * spread : 0.0)) + 0.5, z = std::floor(centre.z + (t ? rng.range(-1.0f, 1.0f) * spread : 0.0)) + 0.5;
        const double y0 = std::floor(centre.y / 2.0) * 2.0 - n;
        for (int i = 0; i < n; ++i) xs[i] = x, zs[i] = z, ys[i] = y0 + 2.0 * i;
        const Composed c = compose(sampleRaw(x, z), x, z, false);
        if (y0 > c.rawHeight - caveMinDepth_) continue;
        nCheese_.positions3D(ch.data(), n, xs.data(), ys.data(), zs.data());
        nCheeseLarge_.positions3D(cl.data(), n, xs.data(), ys.data(), zs.data());
        nTunnelA_.positions3D(ta.data(), n, xs.data(), ys.data(), zs.data());
        nTunnelB_.positions3D(tb.data(), n, xs.data(), ys.data(), zs.data());
        nUgA_.positions3D(ua.data(), n, xs.data(), ys.data(), zs.data());
        nUgB_.positions3D(ub.data(), n, xs.data(), ys.data(), zs.data());
        nUgC_.positions3D(uc.data(), n, xs.data(), ys.data(), zs.data());
        CaveRegion cand[MAX_REGION_CANDIDATES];
        const int nc = regionCandidates(dvec3(x, y0, z), dvec3(x, y0 + 2.0 * n, z), cand, MAX_REGION_CANDIDATES);
        for (int i = 0; i < n; ++i) {
            const float depth = c.rawHeight - static_cast<float>(ys[i]);
            air[i] = 0;
            if (depth <= caveMinDepth_) continue;
            const CavePick k = cavePick(cand, nc, dvec3(x, ys[i], z), ua[i], ub[i], uc[i], depth, c.biome);
            biome[i] = static_cast<u8>(k.biome);
            const UndergroundBiome& u = underground_[k.biome];
            if (const int passage = lakePassage(forms.data(), forms.size(), k, dvec3(x, ys[i], z)); passage != 0) air[i] = passage > 0 ? 1 : 0;
            else if (caveCarved(ch[i], cl[i], ta[i], tb[i], depth, k.shape, u, formField(forms.data(), forms.size(), dvec3(x, ys[i], z)))) air[i] = (k.liquid != AIR && ys[i] < k.liquidY) || inLavaStream(forms, dvec3(x, ys[i], z)) ? 2 : 1;
        }
        for (int i = 1, from = -1; i < n; ++i) {
            if (air[i] == 1 && air[i - 1] == 0) from = i;
            if (air[i] == 1 || from < 0) continue;
            const float room = 2.0f * static_cast<float>(i - from);
            if (air[i] == 0 && room > bestRoom && underground_[biome[from]].roomGrid == grid && owns(dvec3(x, ys[from], z))) {
                bestRoom = room, bestBiome = biome[from];
                floorAt = dvec3(x, ys[from] - 1.0, z), ceilingAt = dvec3(x, ys[i] - 1.0, z);
                bestDepth = c.rawHeight - static_cast<float>(ys[from]);
                bestPick = cavePick(cand, nc, dvec3(x, ys[from], z), ua[from], ub[from], uc[from], bestDepth, c.biome);
            }
            from = -1;
        }
    }
    if (bestBiome < 0) return best;
    const CaveRoom& r = roomOf(underground_[bestBiome], cell.hash);
    float roll = rng.uniform();
    for (const CaveFeature& f : r.centre) {
        if (roll >= f.chance) {
            roll -= f.chance;
            continue;
        }
        const bool hang = f.surface == CaveFeature::CEILING;
        const float size = supportedSize(f, rng.range(f.size.x, f.size.y), floorAt, bestPick, bestDepth, forms);
        if (inNarrows(forms.data(), forms.size(), hang ? ceilingAt : floorAt, true)) break; // not in the way of a passage (D-H38)
        if (size > 0.0f) best = {&f, hang ? ceilingAt : floorAt, vec3(0.0f, hang ? -1.0f : 1.0f, 0.0f), size, bestRoom, true, rng.next()};
        break;
    }
    return best;
}

void WorldGenerator::roomPiecesNear(i64vec3 origin, int extent, std::vector<RoomPiece>& out) const {
    out.clear();
    constexpr double REACH = 112.0;
    const dvec3 lo(origin), hi = lo + dvec3(extent);
    for (int grid = 0; grid < 2; ++grid) {
        const dvec3 size = roomSize_[grid], r = dvec3(REACH) + size * dvec3(0.22, 0.8, 0.22); // how far buildRoomPiece looks
        const double jit = 0.5 * roomJitter_;
        const i64vec3 c0(glm::floor((lo - r) / size - 0.5 - jit)), c1(glm::floor((hi + r) / size - 0.5 + jit));
        for (i64 cz = c0.z; cz <= c1.z; ++cz)
            for (i64 cy = c0.y; cy <= c1.y; ++cy)
                for (i64 cx = c0.x; cx <= c1.x; ++cx) {
                    const CaveRegion cell = cellPoint({cx, cy, cz}, roomJitter_, roomSeed(grid));
                    const dvec3 centre = cell.q * size;
                    if (glm::any(glm::lessThan(centre, lo - r)) || glm::any(glm::greaterThan(centre, hi + r))) continue;
                    RoomPiece p;
                    bool known = false;
                    {
                        std::lock_guard lock(roomMutex_);
                        if (auto it = roomPieces_.find(cell.hash); it != roomPieces_.end()) p = it->second, known = true;
                    }
                    if (!known) {
                        p = buildRoomPiece(grid, cell);
                        std::lock_guard lock(roomMutex_);
                        roomPieces_.emplace(cell.hash, p);
                    }
                    if (p.f && glm::all(glm::greaterThan(p.pos, lo - REACH)) && glm::all(glm::lessThan(p.pos, hi + REACH))) out.push_back(p);
                }
    }
}

void WorldGenerator::caveSightsNear(dvec3 center, double r, std::vector<CaveSight>& out) const {
    out.clear();
    std::vector<RoomPiece> pieces;
    const i64 e = static_cast<i64>(2.0 * r);
    roomPiecesNear(i64vec3(glm::floor(center - r)), static_cast<int>(e), pieces);
    for (const RoomPiece& p : pieces) {
        const dvec3 at = p.pos + dvec3(p.normal) * 3.0;
        const int b = undergroundBiomeAt(at);
        const CaveRoom* room = caveRoomAt(at);
        if (b >= 0 && room) out.push_back({p.pos, underground_[b].name, room, p.size, p.normal.y < 0.0f});
    }
}

void WorldGenerator::placeCaveFeatures(MaterialId* ws, int level, i64vec3 origin) const {
    const int step = 1 << level, extent = CHUNK_SIZE * step;
    const float m = 1.0f / voxelSize_;
    thread_local std::vector<RoomPiece> pieces;
    roomPiecesNear(origin, extent, pieces);
    for (const RoomPiece& p : pieces) drawCaveFeature(ws, vec3(dvec3(origin) - p.pos), step, *p.f, p.normal, p.size, p.room, p.closed, p.seed);

    drawLavaFalls(ws, level, origin);
    thread_local std::vector<const CavePlace*> places; // traces (D-H13); nothing large grows into them
    drawCavePlaces(ws, level, origin, places);
    auto occupied = [&](dvec3 p, float margin) {
        for (const CavePlace* q : places) {
            if (std::abs(p.y - q->pos.y) > 30.0) continue;
            if (glm::length(dvec2(p.x - q->pos.x, p.z - q->pos.z)) < q->kind->radius + margin) return true;
            if (q->state == CavePlaceKind::FLOODED && glm::length(dvec2(p.x - q->pos.x, p.z - q->pos.z)) < 1.25f * q->reach + 4.0f + margin) return true; // its rim
            for (const CavePlace::Item& i : q->items)
                if (glm::length(dvec2(p.x - static_cast<double>(i.at.anchor.x), p.z - static_cast<double>(i.at.anchor.z))) < 1.5f * i.radius + 2.0f + margin) return true;
        }
        return false;
    };
    thread_local std::vector<const CaveForm*> forms;
    formsNear(dvec3(origin) - 84.0, dvec3(origin) + dvec3(extent) + dvec3(84.0, 108.0, 84.0), forms);
    // Grids: anchor spacing, how far a shape can reach from its anchor, and how high a gap a column can bridge.
    struct Grid {
        i64 cell;
        int reach, gap;
    };
    const Grid grids[2] = {{static_cast<i64>(1.3f * m), 20, 0}, {static_cast<i64>(3.6f * m), 56, 45}};
    thread_local std::vector<double> xs, ys, zs;
    thread_local std::vector<float> ch, cl, ta, tb, ua, ub, uc;
    thread_local std::vector<u8> air, biome;
    CaveRegion rooms[2][MAX_REGION_CANDIDATES];
    int roomCount[2] = {0, 0};
    // Room of an anchor: which features grow there, how dense, and how often large ones occur.
    struct Mood {
        const CaveRoom* room;
        float density, sizePower;
    };
    auto moodAt = [&](dvec3 p, int b) {
        const int grid = underground_[b].roomGrid;
        if (roomCount[grid] == 0)
            roomCount[grid] = roomCandidates(grid, dvec3(origin) - 60.0, dvec3(origin) + dvec3(extent + 60.0), rooms[grid], MAX_REGION_CANDIDATES);
        const u64 h = nearestRoom(grid, rooms[grid], roomCount[grid], p).hash;
        const CaveRoom& r = roomOf(underground_[b], h);
        return Mood{&r, glm::mix(r.density.x, r.density.y, hashToFloat(hashCombine(h, 0xDE5))), 1.3f + 1.6f * hashToFloat(hashCombine(h, 0x512E))};
    };
    auto pickFeature = [](const std::vector<CaveFeature>& list, float roll) -> const CaveFeature* {
        for (const CaveFeature& e : list) {
            if (roll < e.chance) return &e;
            roll -= e.chance;
        }
        return nullptr;
    };
    auto formOf = [&](dvec3 p) { return forms.empty() ? vec2(-24.0f) : formField(forms.data(), forms.size(), p); };
    for (int g = level <= 1 ? 0 : 1; g < 2; ++g) {
        const Grid& grid = grids[g];
        // Sample heights on a global raster of 2 voxels, so every chunk finds the same floors.
        const i64 y0 = floorDiv(origin.y - grid.reach - grid.gap - 4, static_cast<i64>(2)) * 2; // columns reach further up
        const i64 y1 = origin.y + extent + grid.reach + grid.gap + 4;
        const int n = static_cast<int>((y1 - y0) / 2) + 1;
        for (auto* v : {&xs, &ys, &zs}) v->resize(n);
        for (auto* v : {&ch, &cl, &ta, &tb, &ua, &ub, &uc}) v->resize(n);
        air.resize(n), biome.resize(n);
        for (int i = 0; i < n; ++i) ys[i] = static_cast<double>(y0 + 2 * i);
        const i64 cx0 = floorDiv(origin.x - grid.reach, grid.cell), cx1 = floorDiv(origin.x + extent + grid.reach, grid.cell);
        const i64 cz0 = floorDiv(origin.z - grid.reach, grid.cell), cz1 = floorDiv(origin.z + extent + grid.reach, grid.cell);
        for (i64 cz = cz0; cz <= cz1; ++cz)
            for (i64 cx = cx0; cx <= cx1; ++cx) {
                const u64 cellHash = hash3(cx, g, cz, static_cast<u64>(seed_) ^ 0xFEA7ull);
                const double x = static_cast<double>(cx * grid.cell) + hashToFloat(hashCombine(cellHash, 1)) * static_cast<double>(grid.cell);
                const double z = static_cast<double>(cz * grid.cell) + hashToFloat(hashCombine(cellHash, 2)) * static_cast<double>(grid.cell);
                if (x < origin.x - grid.reach || x > origin.x + extent + grid.reach || z < origin.z - grid.reach || z > origin.z + extent + grid.reach) continue;
                const Composed c = compose(sampleRaw(x, z), x, z, false);
                if (static_cast<double>(y0) > c.rawHeight - caveMinDepth_) continue;
                std::fill(xs.begin(), xs.end(), x);
                std::fill(zs.begin(), zs.end(), z);
                nCheese_.positions3D(ch.data(), n, xs.data(), ys.data(), zs.data());
                nTunnelA_.positions3D(ta.data(), n, xs.data(), ys.data(), zs.data());
                nTunnelB_.positions3D(tb.data(), n, xs.data(), ys.data(), zs.data());
                nUgA_.positions3D(ua.data(), n, xs.data(), ys.data(), zs.data());
                nUgB_.positions3D(ub.data(), n, xs.data(), ys.data(), zs.data());
                nUgC_.positions3D(uc.data(), n, xs.data(), ys.data(), zs.data());
                const bool large = (c.rawHeight - static_cast<float>(y0)) * voxelSize_ + layerWarp_ * 1.1f >= largeFromM_;
                if (large) nCheeseLarge_.positions3D(cl.data(), n, xs.data(), ys.data(), zs.data());
                CaveRegion cand[MAX_REGION_CANDIDATES];
                const int nc = regionCandidates(dvec3(x, static_cast<double>(y0), z), dvec3(x, static_cast<double>(y1), z), cand, MAX_REGION_CANDIDATES);
                bool any = false;
                for (int i = 0; i < n; ++i) {
                    const float depth = c.rawHeight - static_cast<float>(ys[i]);
                    air[i] = 0;
                    if (depth <= caveMinDepth_) continue;
                    const CavePick k = cavePick(cand, nc, dvec3(x, ys[i], z), ua[i], ub[i], uc[i], depth, c.biome);
                    biome[i] = static_cast<u8>(k.biome);
                    if (const int passage = lakePassage(forms.data(), forms.size(), k, dvec3(x, ys[i], z)); passage != 0) {
                        air[i] = passage > 0 ? 1 : 0, any = any || passage > 0;
                        continue;
                    }
                    if (caveCarved(ch[i], large ? cl[i] : 0.0f, ta[i], tb[i], depth, k.shape, underground_[k.biome], formOf(dvec3(x, ys[i], z)))) {
                        air[i] = (static_cast<float>(ys[i]) < k.liquidY && k.liquid != AIR) || inLavaStream(forms, dvec3(x, ys[i], z)) ? 2 : 1;
                        any = true;
                    }
                }
                if (!any) continue;
                auto draw = [&](const CaveFeature& f, dvec3 at, vec3 normal, float room, bool closed, float sizePower, u64 h, int i) {
                    if (inNarrows(forms.data(), forms.size(), at, g == 1)) return; // bare rock, and nothing in the way (D-H38)
                    Rng rng(h);
                    float size = glm::mix(f.size.x, f.size.y, std::pow(rng.uniform(), sizePower)); // small ones are common, big ones rare
                    if (f.surface == CaveFeature::FLOOR) {
                        const float depth = c.rawHeight - static_cast<float>(ys[i]);
                        size = supportedSize(f, size, at, cavePick(cand, nc, dvec3(x, ys[i], z), ua[i], ub[i], uc[i], depth, c.biome), depth, forms);
                        if (size <= 0.0f) return;
                    }
                    drawCaveFeature(ws, vec3(dvec3(origin) - at), step, f, normal, size, room, closed, rng.next());
                };
                for (int i = 1; i < n; ++i) {
                    if (air[i] == 2 && air[i - 1] == 0 && pools_.enabled) { // lake bed
                        const double y = ys[i] - 1.0;
                        const u64 h = hashCombine(cellHash, 0x3A7Eull + static_cast<u64>(static_cast<i64>(y)));
                        if (y > origin.y + extent + grid.reach) continue;
                        const CavePick k = cavePick(cand, nc, dvec3(x, ys[i], z), ua[i], ub[i], uc[i], c.rawHeight - static_cast<float>(ys[i]), c.biome);
                        if (k.liquid != pools_.water) continue;
                        const CaveFeature* f = pickFeature(pools_.looks[k.look].features[g], hashToFloat(hashCombine(h, 3)));
                        if (!f || (y < origin.y - grid.reach && f->type != CaveFeature::Type::Column)) continue;
                        int free = 0;
                        while (i + free < n && air[i + free] == 2) ++free;
                        if (f->type == CaveFeature::Type::Column) { // through the water up to the ceiling
                            while (i + free < n && air[i + free] != 0) ++free;
                            draw(*f, dvec3(x, y, z), vec3(0, 1, 0), 2.0f * static_cast<float>(free), i + free < n && 2 * free <= grid.reach + grid.gap, 1.6f, h, i);
                        } else
                            draw(*f, dvec3(x, y, z), vec3(0, 1, 0), 2.0f * static_cast<float>(free) + 6.0f, false, 1.6f, h, i);
                        continue;
                    }
                    const bool floor = air[i] == 1 && air[i - 1] == 0, ceiling = air[i] == 0 && air[i - 1] == 1;
                    if (!floor && !ceiling) continue;
                    const double y = floor ? ys[i] - 1.0 : ys[i - 1] + 1.0;
                    if (y < origin.y - grid.reach - grid.gap || y > origin.y + extent + grid.reach) continue;
                    const Mood mood = moodAt(dvec3(x, y, z), biome[floor ? i : i - 1]);
                    const u64 h = hashCombine(cellHash, static_cast<u64>(static_cast<i64>(y)));
                    const CaveFeature* f = ceiling ? skyGrowth(forms, g, dvec3(x, y, z), hashToFloat(hashCombine(h, 0x5C1E))) : nullptr;
                    const float power = f ? 1.0f : mood.sizePower; // a sky is bold
                    if (!f) f = pickFeature(mood.room->features[g][ceiling ? 1 : 0], hashToFloat(hashCombine(h, 3)) / mood.density);
                    if (!f || (y < origin.y - grid.reach && f->type != CaveFeature::Type::Column)) continue;
                    // Free height at the anchor (voxels, capped): shapes never grow through the other side.
                    int free = 0;
                    if (floor) while (i + free < n && air[i + free] == 1) ++free;
                    else while (i - 1 - free >= 0 && air[i - 1 - free] == 1) ++free;
                    const bool closed = (floor ? i + free < n : i - 1 - free >= 0) && 2 * free <= grid.reach + grid.gap;
                    if (!places.empty() && floor && occupied(dvec3(x, y, z), g == 0 ? 0.0f : 14.0f)) continue;
                    draw(*f, dvec3(x, y, z), vec3(0.0f, ceiling ? -1.0f : 1.0f, 0.0f), 2.0f * static_cast<float>(free), closed, power, h, i);
                }
                // Walls: one jittered height per block of the column; if it is in the open, look around for the rock.
                const i64 tall = g == 0 ? 14 : 30;
                for (i64 by = floorDiv(origin.y - grid.reach, tall); by <= floorDiv(origin.y + extent + grid.reach, tall); ++by) {
                    const u64 h = hashCombine(cellHash, 0x3A11ull + static_cast<u64>(by) * 2);
                    const i64 wy = by * tall + static_cast<i64>(hashToFloat(hashCombine(h, 1)) * static_cast<float>(tall));
                    if (wy < origin.y - grid.reach || wy > origin.y + extent + grid.reach) continue;
                    const i64 raster = floorDiv(wy, static_cast<i64>(2)) * 2;
                    const int i = static_cast<int>((raster - y0) / 2);
                    if (i < 1 || i + 1 >= n || air[i] != 1 || air[i - 1] != 1 || air[i + 1] != 1) continue;
                    const dvec3 a(x, static_cast<double>(raster), z);
                    const Mood mood = moodAt(a, biome[i]);
                    const CaveFeature* f = pickFeature(mood.room->features[g][2], hashToFloat(hashCombine(h, 3)) / mood.density);
                    if (!f) continue;
                    const float depth = c.rawHeight - static_cast<float>(raster);
                    const CavePick k = cavePick(cand, nc, a, ua[i], ub[i], uc[i], depth, c.biome);
                    // Rock at these offsets? Shape, layer and biome are taken from the anchor (the same for every chunk).
                    std::array<double, 8> px, py, pz;
                    std::array<float, 8> pc, pl{}, pa, pb;
                    std::array<bool, 8> rock;
                    std::array<vec2, 8> pf;
                    auto probe = [&] {
                        nCheese_.positions3D(pc.data(), 8, px.data(), py.data(), pz.data());
                        nTunnelA_.positions3D(pa.data(), 8, px.data(), py.data(), pz.data());
                        nTunnelB_.positions3D(pb.data(), 8, px.data(), py.data(), pz.data());
                        if (k.shape.large > 0.0f) nCheeseLarge_.positions3D(pl.data(), 8, px.data(), py.data(), pz.data());
                        for (int q = 0; q < 8; ++q) {
                            pf[q] = formOf(dvec3(px[q], py[q], pz[q]));
                            rock[q] = !caveCarved(pc[q], pl[q], pa[q], pb[q], depth, k.shape, underground_[k.biome], pf[q]);
                        }
                    };
                    py.fill(a.y);
                    const float reach = WALL_REACH[g];
                    for (int q = 0; q < 8; ++q) {
                        const float ang = static_cast<float>(q) * 0.25f * PI;
                        px[q] = x + std::cos(ang) * reach, pz[q] = z + std::sin(ang) * reach;
                    }
                    probe();
                    vec2 towards(0.0f);
                    for (int q = 0; q < 8; ++q)
                        if (rock[q]) towards += vec2(px[q] - x, pz[q] - z) / reach;
                    if (glm::length(towards) < 0.35f) continue; // open space, or a tube with rock all around
                    towards = glm::normalize(towards);
                    for (int q = 0; q < 8; ++q) px[q] = x + towards.x * reach * (q + 1) / 8.0f, pz[q] = z + towards.y * reach * (q + 1) / 8.0f;
                    probe();
                    int hit = 0;
                    while (hit < 8 && !rock[hit]) ++hit;
                    if (hit == 8) continue;
                    int down = 0;
                    while (i - 1 - down >= 0 && air[i - 1 - down] == 1) ++down;
                    const float d = reach * (static_cast<float>(hit) + 0.5f) / 8.0f;
                    const dvec3 at = a + dvec3(towards.x * d, 0.0, towards.y * d);
                    // Slope of the wall from the field that forms it there (cavern or tunnel), 3 voxels to each side.
                    for (int q = 0; q < 8; ++q) px[q] = at.x, py[q] = at.y, pz[q] = at.z;
                    for (int q = 0; q < 6; ++q) (q < 2 ? px : q < 4 ? py : pz)[q] += q & 1 ? 3.0 : -3.0;
                    probe();
                    auto cavern = [&](int q) { return k.shape.large > 0.0f ? glm::mix(pc[q], pl[q], k.shape.large) * k.shape.largeNorm : pc[q]; };
                    auto tunnel = [&](int q) { return -(pa[q] * pa[q] + pb[q] * pb[q]); };
                    const float tw = tunnelWidth_ * k.shape.tunnel;
                    const float open = cavern(6) - (cheeseThreshold_ + k.shape.threshold - underground_[k.biome].caveBias);
                    vec3 normal = std::abs(open) * tw * tw < std::abs(tunnel(6) + tw * tw) * 0.15f
                                      ? vec3(cavern(1) - cavern(0), cavern(3) - cavern(2), cavern(5) - cavern(4))
                                      : vec3(tunnel(1) - tunnel(0), tunnel(3) - tunnel(2), tunnel(5) - tunnel(4));
                    if (std::abs(pf[6].x) < 5.0f || std::abs(pf[6].y) < 5.0f) { // wall of a placed form, or of something solid in it
                        const bool solid = std::abs(pf[6].y) < std::abs(pf[6].x);
                        auto d = [&](int q) { return solid ? -pf[q].y : pf[q].x; };
                        normal = vec3(d(1) - d(0), d(3) - d(2), d(5) - d(4));
                    }
                    normal = glm::dot(normal, normal) > 1e-12f ? glm::normalize(normal) : vec3(-towards.x, 0.0f, -towards.y);
                    if (std::abs(normal.y) > 0.8f) continue; // that is a floor or a ceiling
                    if (!places.empty() && occupied(at, 12.0f)) continue;
                    draw(*f, at, normal, 2.0f * static_cast<float>(down), i - 1 - down >= 0, mood.sizePower, h, i);
                }
            }
    }
}

void WorldGenerator::drawCaveFeature(MaterialId* ws, vec3 lo, int step, const CaveFeature& f, vec3 normal, float size, float room, bool closed, u64 seed) const {
    using T = CaveFeature::Type;
    const Canvas c{ws, lo, step, f.inWater ? pools_.water : AIR};
    Rng rng(seed);
    const Mats& m = f.materials;
    switch (f.type) {
    case T::Stalactite:
    case T::Stalagmite: {
        // A main spike with smaller ones around it; slender or squat, smooth, ringed or stacked.
        const bool hang = f.type == T::Stalactite;
        const float dir = hang ? -1.0f : 1.0f, len = std::min(size, room * 0.8f);
        if (len < 2.0f) return;
        const int style = rng.rangeInt(0, hang ? 1 : 2);
        const float slender = rng.range(0.07f, hang ? 0.17f : 0.24f), power = rng.range(hang ? 0.7f : 0.35f, hang ? 1.5f : 0.9f);
        const int extra = rng.chance(0.6f) ? rng.rangeInt(1, 5) : 0;
        for (int i = 0; i <= extra; ++i) {
            const float l = i == 0 ? len : len * rng.range(0.2f, 0.65f), r = std::max(l * slender * rng.range(0.85f, 1.2f), 0.7f);
            const float a = rng.range(0.0f, 2.0f * PI), d = i == 0 ? 0.0f : len * rng.range(0.12f, 0.38f) + 1.5f;
            const vec2 lean = vec2(rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f)) * l * 0.05f;
            spike(c, vec3(std::cos(a) * d, 0.0f, std::sin(a) * d), dir, l, r, power, style, lean, m, Rng(rng.next()));
        }
        break;
    }
    case T::Column:
        if (closed && room > 6.0f) pillar(c, room, std::max(size * 0.5f, room * 0.06f), m, rng);
        break;
    case T::Curtain: curtain(c, size, std::min(size * rng.range(0.4f, 0.8f), room * 0.7f), m, rng); break;
    case T::Straws: straws(c, std::min(size, 14.0f), std::min(size * rng.range(0.6f, 1.2f), room * 0.6f), m, seed); break;
    case T::Terrace: terrace(c, size, std::min(size * rng.range(0.25f, 0.45f), room * 0.5f), m, seed); break;
    case T::Rubble: rubble(c, size, rng.rangeInt(2, 7), size * 2.2f, m, rng); break;
    case T::Crystals: crystals(c, normal, f.surface == CaveFeature::WALL ? size : std::min(size, room * 0.8f), rng.rangeInt(3, 8), m, rng); break;
    case T::Basalt: basalt(c, std::max(size * rng.range(0.6f, 1.0f), 6.0f), std::min(size, room * 0.75f), m, seed); break;
    case T::Mushrooms: {
        const float h = std::min(size, room * 0.62f);
        if (h >= 2.0f) mushrooms(c, h, rng.rangeInt(1, 4), m, rng);
        break;
    }
    case T::Roots: roots(c, std::min(size, room * 0.9f), rng.rangeInt(2, 5), m, rng); break;
    case T::Beard: beard(c, std::min(size * rng.range(0.5f, 1.0f), 22.0f), std::min(size, room * 0.75f), m, seed); break;
    case T::Lianas:
        if (room > 8.0f) lianas(c, std::min(size, room * 0.97f), m, rng);
        break;
    case T::Fern: fern(c, std::min(size, room * 0.8f), m, rng); break;
    case T::Shelf: shelves(c, level(normal), size, m, rng); break;
    case T::Flow: flow(c, normal, size, m, rng); break;
    case T::Vines: vines(c, level(normal), size, m, rng); break;
    case T::Cushion: cushion(c, normal, size, m, seed); break;
    case T::Web: web(c, level(normal), size, m, rng); break;
    case T::Glowworms: glowworms(c, size, std::min(size * rng.range(0.5f, 1.0f), room * 0.6f), m, seed); break;
    case T::Bones: bones(c, size, m, rng); break;
    case T::Skeleton:
        if (room > size * 0.24f) skeleton(c, size, m, rng);
        break;
    case T::Tuft: tuft(c, std::min(size, room * 0.7f), m, seed); break;
    case T::Lantern: lanterns(c, normal.y, std::min(size, room * 0.8f), m, rng); break;
    case T::Vent: vents(c, std::min(size, room * 0.8f), m, rng); break;
    case T::Geode: geode(c, normal, std::min(size, f.surface == CaveFeature::WALL ? size : room * 0.6f), m, rng); break;
    case T::Dune: dune(c, size, std::min(size * 0.3f, room * 0.5f), m, seed); break;
    case T::Eggs: eggs(c, normal, size, m, rng); break;
    case T::Comb: comb(c, normal, size, m, seed); break;
    case T::Rose: rose(c, normal, f.surface == CaveFeature::WALL ? size : std::min(size, room * 0.7f), m, rng); break;
    case T::Curl: curls(c, normal, f.surface == CaveFeature::WALL ? size : std::min(size, room * 0.8f), m, rng); break;
    case T::Bubble: bubbles(c, normal, f.surface == CaveFeature::WALL ? size : std::min(size, room * 0.6f), m, rng); break;
    case T::Ropes: ropes(c, size, std::min(std::clamp(size * 0.22f, 3.0f, 10.0f), room * 0.3f), m, seed); break;
    case T::Snag: snag(c, std::min(size, room * 0.9f), m, rng); break;
    case T::Feather: feathers(c, normal, f.surface == CaveFeature::WALL ? size : std::min(size, room * 0.8f), m, rng); break;
    case T::Hoodoo: hoodoos(c, std::min(size, room * 0.85f), m, rng); break;
    case T::Pool: pools(c, size, size > 14.0f ? rng.rangeInt(1, 3) : 1, m, rng); break;
    }
}

} // namespace vox
