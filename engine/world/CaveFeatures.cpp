// Cave features (D-H4): dripstone, columns, curtains, terraces, rubble, crystals, basalt columns, giant mushrooms, roots
// and ferns. Part of WorldGenerator, data per underground biome in assets/caves.json ("features").
//
// Features stand on anchors of a world-wide jittered grid (two grids: small ones every ~1.2 m, large ones every
// ~3.6 m), not on voxels of a chunk. A chunk evaluates every anchor column within reach, finds floors and ceilings there
// with the exact cave noise, and draws the part of each shape that lies inside it. So shapes cross chunk borders without
// seams and can be metres tall. They only ever fill air; chunks without cave air skip all of this.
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
constexpr float EMBED = 10.0f; // shapes continue this far into the rock behind their anchor (uneven floors, slopes)

struct Canvas {
    MaterialId* ws;
    vec3 lo;   // chunk corner relative to the feature's anchor (voxels)
    int step;

    // Calls f(p) for every voxel of the chunk inside [a, b] (relative to the anchor); f returns AIR to leave it.
    template <class F> void draw(vec3 a, vec3 b, F&& f) const {
        const float s = static_cast<float>(step);
        const ivec3 v0 = glm::max(ivec3(glm::floor((a - lo) / s)), ivec3(0));
        const ivec3 v1 = glm::min(ivec3(glm::floor((b - lo) / s)), ivec3(CHUNK_SIZE - 1));
        for (int z = v0.z; z <= v1.z; ++z)
            for (int y = v0.y; y <= v1.y; ++y)
                for (int x = v0.x; x <= v1.x; ++x) {
                    MaterialId& dst = ws[voxelIndex(x, y, z)];
                    if (dst != AIR) continue;
                    dst = f(lo + (vec3(x, y, z) + 0.5f) * s);
                }
    }
    // Thinnest radius that still catches a voxel centre at this level.
    float thin() const { return 0.62f * static_cast<float>(step); }
};

using Mats = std::array<MaterialId, 3>;

// Cone-like dripstone from `base` along y (dir = -1 hangs, +1 stands). `style` 0 smooth, 1 ringed, 2 stacked plates.
void spike(const Canvas& c, vec3 base, float dir, float len, float r0, float power, int style, vec2 lean, const Mats& m, Rng rng) {
    const float phase = rng.range(0.0f, 6.0f), period = rng.range(3.0f, 7.0f), band = rng.range(4.0f, 9.0f);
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
        return m[1] != AIR && static_cast<i64>(std::floor((h + phase) / band)) % 2 != 0 ? m[1] : m[0];
    });
}

// Floor to ceiling, narrow in the middle, with rings and colour bands.
void pillar(const Canvas& c, float gap, float r0, const Mats& m, Rng rng) {
    const float waist = rng.range(0.35f, 0.75f), period = rng.range(4.0f, 9.0f), phase = rng.range(0.0f, 6.0f), band = rng.range(5.0f, 11.0f);
    const vec2 lean(rng.range(-1.5f, 1.5f), rng.range(-1.5f, 1.5f));
    const float R = r0 * 1.35f + 3.0f;
    c.draw(vec3(-R, -EMBED, -R), vec3(R, gap + EMBED, R), [&](vec3 p) -> MaterialId {
        const float t = std::clamp(p.y / gap, 0.0f, 1.0f);
        const float k = std::pow(std::abs(2.0f * t - 1.0f), 2.2f);
        const float r = r0 * (waist + (1.0f - waist) * k) * (1.0f + 0.14f * std::sin(p.y * 2.0f * PI / period + phase));
        // Fluted like water-worn stone.
        const float a = std::atan2(p.z, p.x);
        const vec2 d = vec2(p.x, p.z) - lean * std::sin(t * PI);
        if (glm::length(d) > r * (1.0f + 0.08f * std::sin(a * 5.0f + phase))) return AIR;
        return m[1] != AIR && static_cast<i64>(std::floor((p.y + phase + a) / band)) % 2 != 0 ? m[1] : m[0];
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
    c.draw(vec3(-radius * 1.3f, -EMBED, -radius * 1.3f), vec3(radius * 1.3f, height, radius * 1.3f), [&](vec3 p) -> MaterialId {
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

// Hexagonal prisms with pointed ends, growing out of floor (dir = 1) or ceiling (-1).
void crystals(const Canvas& c, float dir, float len, int count, const Mats& m, Rng rng) {
    for (int i = 0; i < count; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI), tilt = i == 0 ? rng.range(0.0f, 0.35f) : rng.range(0.25f, 1.05f);
        const vec3 axis(std::cos(a) * std::sin(tilt), dir * std::cos(tilt), std::sin(a) * std::sin(tilt));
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
    c.draw(vec3(-radius, -EMBED, -radius), vec3(radius, height, radius), [&](vec3 p) -> MaterialId {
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
} // namespace

void WorldGenerator::loadCaveFeatures(const nlohmann::json& list, UndergroundBiome& u) const {
    using T = CaveFeature::Type;
    static const std::pair<const char*, T> kinds[] = {
        {"stalactite", T::Stalactite}, {"stalagmite", T::Stalagmite}, {"column", T::Column},       {"curtain", T::Curtain},
        {"straws", T::Straws},         {"terrace", T::Terrace},       {"rubble", T::Rubble},       {"crystals", T::Crystals},
        {"crystalsCeiling", T::CrystalsCeiling},                      {"basalt", T::Basalt},       {"mushrooms", T::Mushrooms},
        {"roots", T::Roots},           {"fern", T::Fern}};
    for (const auto& f : list) {
        CaveFeature c;
        const std::string type = f.at("type").get<std::string>();
        const auto* k = std::find_if(std::begin(kinds), std::end(kinds), [&](const auto& e) { return type == e.first; });
        if (k == std::end(kinds)) throw std::runtime_error("Unknown cave feature: " + type);
        c.type = k->second;
        const auto& m = f.at("materials");
        for (size_t i = 0; i < m.size() && i < 3; ++i) c.materials[i] = m[i].is_null() ? AIR : mats_.id(m[i].get<std::string>());
        c.size = vec2(f.at("size")[0].get<float>(), f.at("size")[1].get<float>()) / voxelSize_;
        c.chance = f.at("chance").get<float>();
        const bool ceiling = c.type == T::Stalactite || c.type == T::Curtain || c.type == T::Straws || c.type == T::Roots || c.type == T::CrystalsCeiling;
        const bool large = f.value("large", false);
        // Reach of the shape relative to its size; must stay within the reach of its grid (placeCaveFeatures).
        const float reach = c.type == T::Rubble ? 3.3f : c.type == T::Mushrooms ? 1.7f : c.type == T::Terrace ? 1.3f : 1.1f;
        if (c.type != T::Column && c.size.y * reach > (large ? 56.0f : 20.0f))
            throw std::runtime_error("Cave feature larger than the reach of its grid: " + type);
        u.features[large ? 1 : 0][ceiling ? 1 : 0].push_back(c);
    }
}

void WorldGenerator::placeCaveFeatures(MaterialId* ws, int level, i64vec3 origin) const {
    const int step = 1 << level, extent = CHUNK_SIZE * step;
    const float m = 1.0f / voxelSize_;
    // Grids: anchor spacing, how far a shape can reach from its anchor, and how high a gap a column can bridge.
    struct Grid {
        i64 cell;
        int reach, gap;
    };
    const Grid grids[2] = {{static_cast<i64>(1.3f * m), 20, 0}, {static_cast<i64>(3.6f * m), 56, 45}};
    thread_local std::vector<double> xs, ys, zs;
    thread_local std::vector<float> ch, cl, ta, tb, ua, ub, uc;
    thread_local std::vector<u8> air, biome;
    for (int g = level <= 1 ? 0 : 1; g < 2; ++g) {
        const Grid& grid = grids[g];
        // Sample heights on a global raster of 2 voxels, so every chunk finds the same floors.
        const i64 y0 = floorDiv(origin.y - grid.reach - 4, static_cast<i64>(2)) * 2;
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
                for (int i = 0; i < n; ++i) {
                    const float depth = c.rawHeight - static_cast<float>(ys[i]);
                    air[i] = 0;
                    if (depth <= caveMinDepth_) continue;
                    const CavePick k = cavePick(cand, nc, dvec3(x, ys[i], z), ua[i], ub[i], uc[i], depth, c.biome);
                    biome[i] = static_cast<u8>(k.biome);
                    if (caveCarved(ch[i], large ? cl[i] : 0.0f, ta[i], tb[i], depth, k.shape, underground_[k.biome]))
                        air[i] = static_cast<float>(ys[i]) < k.liquidY && underground_[k.biome].liquid != AIR ? 2 : 1;
                }
                for (int i = 1; i < n; ++i) {
                    const bool floor = air[i] == 1 && air[i - 1] == 0, ceiling = air[i] == 0 && air[i - 1] == 1;
                    if (!floor && !ceiling) continue;
                    const double y = floor ? ys[i] - 1.0 : ys[i - 1] + 1.0;
                    if (y < origin.y - grid.reach || y > origin.y + extent + grid.reach) continue;
                    const auto& list = underground_[biome[floor ? i : i - 1]].features[g][ceiling ? 1 : 0];
                    if (list.empty()) continue;
                    const u64 h = hashCombine(cellHash, static_cast<u64>(static_cast<i64>(y)));
                    float roll = hashToFloat(hashCombine(h, 3));
                    const CaveFeature* f = nullptr;
                    for (const CaveFeature& e : list) {
                        if (roll < e.chance) {
                            f = &e;
                            break;
                        }
                        roll -= e.chance;
                    }
                    if (!f) continue;
                    // Free height at the anchor (voxels, capped): shapes never grow through the other side.
                    int free = 0;
                    if (floor) while (i + free < n && air[i + free] == 1) ++free;
                    else while (i - 1 - free >= 0 && air[i - 1 - free] == 1) ++free;
                    const bool closed = floor ? i + free < n : i - 1 - free >= 0;
                    const float room = 2.0f * static_cast<float>(free);
                    Rng rng(h);
                    const float u = rng.uniform();
                    const float size = glm::mix(f->size.x, f->size.y, u * u); // small ones are common, big ones rare
                    const Canvas canvas{ws, vec3(dvec3(origin) - dvec3(x, y, z)), step};
                    drawCaveFeature(canvas.ws, canvas.lo, canvas.step, *f, size, room, closed, rng.next());
                }
            }
    }
}

void WorldGenerator::drawCaveFeature(MaterialId* ws, vec3 lo, int step, const CaveFeature& f, float size, float room, bool closed, u64 seed) const {
    using T = CaveFeature::Type;
    const Canvas c{ws, lo, step};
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
        if (closed && room > 6.0f && room <= 48.0f) pillar(c, room, std::max(size * 0.5f, room * 0.06f), m, rng);
        break;
    case T::Curtain: curtain(c, size, std::min(size * rng.range(0.4f, 0.8f), room * 0.7f), m, rng); break;
    case T::Straws: straws(c, std::min(size, 14.0f), std::min(size * rng.range(0.6f, 1.2f), room * 0.6f), m, seed); break;
    case T::Terrace: terrace(c, size, std::min(size * rng.range(0.25f, 0.45f), room * 0.5f), m, seed); break;
    case T::Rubble: rubble(c, size, rng.rangeInt(2, 7), size * 2.2f, m, rng); break;
    case T::Crystals:
    case T::CrystalsCeiling: crystals(c, f.type == T::Crystals ? 1.0f : -1.0f, std::min(size, room * 0.8f), rng.rangeInt(3, 8), m, rng); break;
    case T::Basalt: basalt(c, std::max(size * rng.range(0.6f, 1.0f), 6.0f), std::min(size, room * 0.75f), m, seed); break;
    case T::Mushrooms: {
        const float h = std::min(size, room * 0.62f);
        if (h >= 2.0f) mushrooms(c, h, rng.rangeInt(1, 4), m, rng);
        break;
    }
    case T::Roots: roots(c, std::min(size, room * 0.9f), rng.rangeInt(2, 5), m, rng); break;
    case T::Fern: fern(c, std::min(size, room * 0.8f), m, rng); break;
    }
}

} // namespace vox
