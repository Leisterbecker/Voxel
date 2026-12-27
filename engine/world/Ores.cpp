// Ore deposits (D-H25). See Ores.hpp. Part of WorldGenerator, data in assets/caves.json ("ores").
//
// Finding a place: a random open point of the cell, from there to the nearest rock along the sheet. Rays inside the sheet
// then find where it meets the rock; pieces grow there, square to the rock. The rays ask the natural caves only (probeRock),
// so mines and wonders are free to cut through a deposit.
#include "core/Hash.hpp"
#include "world/Chunk.hpp"
#include "world/WorldGenerator.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace vox {

namespace {

constexpr float PI = std::numbers::pi_v<float>;
constexpr float RAY = 72.0f;    // how far from the origin the sheet is followed through the open
constexpr float STEP = 4.0f;    // along the rays
constexpr float STAIN = 16.0f;  // coloured rock beside the sheet
constexpr float EMBED = 3.0f;   // pieces start this deep in the rock
constexpr float ROOMY = 11.0f;  // least mean free distance around a deposit in a cave
constexpr int OPEN = 1;

vec2 range(const nlohmann::json& j, const char* key, vec2 def, float scale) {
    if (!j.contains(key)) return def * scale;
    return vec2(j[key][0].get<float>(), j[key][1].get<float>()) * scale;
}

void tangents(vec3 n, vec3& t, vec3& b) {
    t = glm::normalize(std::abs(n.y) < 0.9f ? glm::cross(vec3(0, 1, 0), n) : glm::cross(vec3(1, 0, 0), n));
    b = glm::cross(n, t);
}

// The part of one piece that lies in this chunk; only fills the open.
struct Brush {
    MaterialId* ws;
    vec3 lo; // chunk corner relative to the deposit
    float step;
    const MaterialRegistry& mats;

    template <class F> void draw(vec3 a, vec3 b, F&& f) const {
        const ivec3 v0 = glm::max(ivec3(glm::floor((a - lo) / step)), ivec3(0)), v1 = glm::min(ivec3(glm::floor((b - lo) / step)), ivec3(CHUNK_SIZE - 1));
        for (int z = v0.z; z <= v1.z; ++z)
            for (int y = v0.y; y <= v1.y; ++y)
                for (int x = v0.x; x <= v1.x; ++x) {
                    MaterialId& dst = ws[voxelIndex(x, y, z)];
                    if (dst != AIR && !mats.isPlant(dst)) continue;
                    if (const MaterialId m = f(lo + (vec3(x, y, z) + 0.5f) * step); m != AIR) dst = m;
                }
    }
    float thin() const { return 0.62f * step; }
};

u64 cellHash(vec3 p, u64 seed) { return hash3(static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.y)), static_cast<i64>(std::floor(p.z)), seed); }

// Coal: broken slabs of the seam that stand out of the wall like a ragged shelf, dull and shining bands across them.
void ledge(const Brush& c, const OreKind& k, vec3 at, vec3 normal, vec3 n, float size, float half, Rng rng) {
    vec3 out = normal - n * glm::dot(normal, n);
    if (glm::length(out) < 0.35f) return; // the seam runs along this face: it is bare already
    out = glm::normalize(out);
    const vec3 along = glm::cross(n, out);
    const int blocks = rng.rangeInt(2, 4);
    for (int i = 0; i < blocks; ++i) {
        const float turn = rng.range(-0.45f, 0.45f);
        const vec3 u = out * std::cos(turn) + along * std::sin(turn), v = glm::cross(n, u);
        const vec3 mid = at + along * rng.range(-0.7f, 0.7f) * size + n * (half * rng.range(-0.55f, 0.55f));
        const float reach = std::max(size * rng.range(0.35f, 0.95f), 1.5f), wide = std::max(size * rng.range(0.3f, 0.6f), c.thin()), high = std::max(half * rng.range(0.3f, 0.75f), c.thin());
        const float chip = rng.range(0.15f, 0.6f), phase = rng.range(0.0f, 3.0f);
        const vec3 box = glm::abs(u) * (reach + EMBED) + glm::abs(v) * wide + glm::abs(n) * high;
        c.draw(mid - box, mid + box, [&](vec3 p) -> MaterialId {
            const vec3 q = p - mid;
            const float a = glm::dot(q, u), b = std::abs(glm::dot(q, v)), h = glm::dot(q, n);
            if (a < -EMBED || a > reach || b > wide || std::abs(h) > high) return AIR;
            if (a / reach + chip * b / wide + 0.3f * std::abs(h) / high > 1.0f) return AIR; // broken corners
            const float band = std::fmod(std::abs(glm::dot(p, n) + phase), 3.0f);
            return band < 1.0f ? k.second : hashToFloat(cellHash(p, 0xC0A1)) < 0.05f ? k.crust : k.ore;
        });
    }
}

// Copper: a little tree of metal, forking again and again, thicker at its knots, with a green crust near the rock.
void branch(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    struct Arm {
        vec3 from, dir;
        float len, r;
        int depth;
    };
    std::vector<Arm> arms;
    const int stems = rng.rangeInt(1, 3);
    vec3 t, b;
    tangents(normal, t, b);
    for (int i = 0; i < stems; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI), lean = i == 0 ? rng.range(0.0f, 0.35f) : rng.range(0.4f, 0.9f);
        arms.push_back({at - normal * EMBED, glm::normalize(normal + (t * std::cos(a) + b * std::sin(a)) * lean), size * (i == 0 ? 0.55f : 0.4f) + EMBED, 0.72f + 0.035f * size, 0});
    }
    const float green = size * rng.range(0.2f, 0.55f);
    const u64 seed = rng.next();
    for (size_t i = 0; i < arms.size() && arms.size() < 40; ++i) {
        const Arm e = arms[i];
        const vec3 end = e.from + e.dir * e.len;
        const float r0 = std::max(e.r, c.thin()), r1 = std::max(e.r * 0.72f, c.thin()), knot = std::max(e.r, c.thin());
        const float pad = std::max(r0, knot);
        c.draw(glm::min(e.from, end) - pad, glm::max(e.from, end) + pad, [&](vec3 p) -> MaterialId {
            const float s = std::clamp(glm::dot(p - e.from, e.dir) / e.len, 0.0f, 1.0f);
            if (glm::length(p - e.from - e.dir * (s * e.len)) > glm::mix(r0, r1, s) && glm::length(p - end) > knot) return AIR;
            const float up = glm::dot(p - at, normal), roll = hashToFloat(cellHash(p, seed));
            if (up < green * (0.6f + 0.8f * roll)) return k.crust;
            return roll < 0.3f ? k.second : k.ore;
        });
        if (e.depth >= 3 || e.len < 1.6f) continue;
        const int forks = rng.rangeInt(2, 3);
        tangents(e.dir, t, b);
        const float turn = rng.range(0.0f, 2.0f * PI);
        for (int q = 0; q < forks; ++q) {
            const float a = turn + 2.0f * PI * static_cast<float>(q) / static_cast<float>(forks), lean = rng.range(0.45f, 1.0f);
            arms.push_back({end, glm::normalize(e.dir + (t * std::cos(a) + b * std::sin(a)) * lean + normal * 0.15f), (e.depth == 0 ? size * 0.42f : e.len * 0.78f) * rng.range(0.7f, 1.1f), e.r * 0.74f, e.depth + 1});
        }
    }
}

// Tin: squat four-sided crystals with blunt pyramids, crowded together on a knob of quartz.
void stub(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    vec3 t, b;
    tangents(normal, t, b);
    const float base = size * rng.range(0.55f, 0.8f), low = std::max(0.3f * base, c.thin());
    const u64 seed = rng.next();
    c.draw(at - base, at + base, [&](vec3 p) -> MaterialId { // the knob
        const vec3 q = p - at;
        const float h = glm::dot(q, normal), d = glm::length(q - normal * h);
        const float edge = base * (0.8f + 0.35f * valueNoise3(p * 0.45f, seed));
        if (h < -EMBED || (d * d) / (edge * edge) + (h > 0.0f ? h * h / (low * low) : 0.0f) > 1.0f) return AIR;
        return k.crust;
    });
    const int count = rng.rangeInt(3, 7);
    for (int i = 0; i < count; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI), away = i == 0 ? 0.0f : rng.range(0.35f, 0.8f) * base, tilt = i == 0 ? rng.range(0.0f, 0.3f) : rng.range(0.2f, 0.8f);
        const vec3 side = t * std::cos(a) + b * std::sin(a), axis = glm::normalize(normal + side * tilt), foot = at + side * away;
        const float len = size * (i == 0 ? 1.0f : rng.range(0.45f, 0.8f)), r = std::max(len * rng.range(0.24f, 0.36f), c.thin());
        vec3 u, v;
        tangents(axis, u, v);
        const float spin = rng.range(0.0f, 0.5f * PI);
        const vec3 e = u * std::cos(spin) + v * std::sin(spin), f = glm::cross(axis, e);
        const vec3 from = foot - axis * EMBED, tip = foot + axis * len;
        c.draw(glm::min(from, tip) - 1.5f * r, glm::max(from, tip) + 1.5f * r, [&](vec3 p) -> MaterialId {
            const vec3 q = p - foot;
            const float h = glm::dot(q, axis), x = std::abs(glm::dot(q, e)), y = std::abs(glm::dot(q, f));
            if (h < -EMBED || h > len || std::max(x, y) > std::max(r * std::min(1.0f, (len - h) / (1.1f * r)), h < len - 1.0f ? 0.8f * c.thin() : 0.0f)) return AIR;
            return x > y ? k.second : k.ore; // facets catch the light differently
        });
    }
}

// Iron: kidney ore, smooth bulbs that swell out of the rock over one another, dark and shining where they have burst.
void knob(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    vec3 t, b;
    tangents(normal, t, b);
    const int count = rng.rangeInt(4, 9);
    const u64 seed = rng.next();
    for (int i = 0; i < count; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI), away = i == 0 ? 0.0f : rng.range(0.4f, 1.0f) * size;
        const float r = std::max(size * (i == 0 ? 0.62f : rng.range(0.24f, 0.5f)), 1.2f * c.thin());
        const vec3 mid = at + (t * std::cos(a) + b * std::sin(a)) * away + normal * (r * rng.range(0.0f, 0.5f)) - vec3(0.0f, 0.15f * away, 0.0f);
        const bool burst = rng.chance(0.4f);
        const vec3 cut = glm::normalize(normal + (t * rng.range(-1.0f, 1.0f) + b * rng.range(-1.0f, 1.0f)) * 0.7f);
        const float top = burst ? 0.62f * r : r;
        c.draw(mid - r, mid + r, [&](vec3 p) -> MaterialId {
            const vec3 q = p - mid;
            const float d = glm::length(q);
            if (d > r || glm::dot(q, cut) > top) return AIR;
            if (burst && glm::dot(q, cut) > top - 1.2f * c.step && d < r - 0.9f * c.step) return k.second; // the dark inside
            return hashToFloat(cellHash(p, seed)) < 0.16f + 0.3f * std::max(-q.y / r, 0.0f) ? k.crust : k.ore;
        });
    }
}

// Lead: cubes grown into one another, square to the voxels (turned ones would be lumps), their corners cut into steps.
void cube(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    // The axis next to the way out of the rock.
    const vec3 m = glm::abs(normal);
    const vec3 lean = m.y >= m.x && m.y >= m.z ? vec3(0, glm::sign(normal.y), 0) : m.x >= m.z ? vec3(glm::sign(normal.x), 0, 0) : vec3(0, 0, glm::sign(normal.z));
    const vec3 e = lean.y != 0.0f ? vec3(1, 0, 0) : vec3(0, 1, 0), f = glm::cross(lean, e);
    const u64 seed = rng.next();
    const float base = 0.75f * size;
    c.draw(at - base, at + base, [&](vec3 p) -> MaterialId { // pale crust they sit on
        const vec3 q = p - at;
        const float h = glm::dot(q, normal), d = glm::length(q - normal * h);
        return h > -EMBED && h < 0.9f * c.step && d < base * (0.75f + 0.4f * valueNoise3(p * 0.4f, seed)) ? k.crust : AIR;
    });
    const int count = rng.rangeInt(2, 5);
    for (int i = 0; i < count; ++i) {
        const float half = std::max((i == 0 ? 0.5f : rng.range(0.18f, 0.36f)) * size, 1.3f * c.thin());
        const vec3 mid = glm::floor(at + normal * (half * rng.range(0.45f, 0.95f)) + (i == 0 ? vec3(0.0f) : e * rng.range(-0.8f, 0.8f) * size + f * rng.range(-0.8f, 0.8f) * size)) + 0.5f;
        const vec3 corner(rng.chance(0.5f) ? 1.0f : -1.0f, rng.chance(0.5f) ? 1.0f : -1.0f, 1.0f);
        const float tread = std::max(half * 0.42f, c.step);
        const float shine = i == 0 ? rng.range(0.05f, 0.25f) : rng.range(0.1f, 0.9f); // some cubes are brighter
        const bool stepped = half > 1.8f * c.step && rng.chance(0.65f);
        c.draw(mid - half, mid + half, [&](vec3 p) -> MaterialId {
            const vec3 q(glm::dot(p - mid, e), glm::dot(p - mid, f), glm::dot(p - mid, lean));
            const vec3 m = glm::abs(q);
            if (std::max({m.x, m.y, m.z}) > half) return AIR;
            if (stepped) { // a corner missing, step by step
                const vec3 in = glm::floor((half - q * corner) / tread);
                if (in.x + in.y + in.z < 2.0f) return AIR;
            }
            return hashToFloat(cellHash(p, seed)) < shine ? k.second : k.ore;
        });
    }
}

// Sulphur: sprays of sharp needles, fanning out of a crumbly crust.
void needle(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    vec3 t, b;
    tangents(normal, t, b);
    const u64 seed = rng.next();
    const float base = 0.28f * size;
    c.draw(at - base, at + base, [&](vec3 p) -> MaterialId {
        const vec3 q = p - at;
        const float h = glm::dot(q, normal), d = glm::length(q - normal * h) / (base * (0.7f + 0.5f * valueNoise3(p * 0.5f, seed)));
        return h > -EMBED && d < 1.0f && h < 0.3f * base * (1.0f - d * d) + 0.4f * c.step ? k.crust : AIR;
    });
    const int count = rng.rangeInt(5, 10);
    for (int i = 0; i < count; ++i) {
        const float a = 2.39996f * static_cast<float>(i) + rng.range(-0.4f, 0.4f), lean = 1.25f * std::sqrt(static_cast<float>(i) / static_cast<float>(count));
        const vec3 side = t * std::cos(a) + b * std::sin(a), axis = glm::normalize(normal + side * lean);
        const vec3 foot = at + side * (0.3f * base * lean);
        const float len = size * rng.range(0.55f, 1.0f) * (1.0f - 0.3f * lean), r = std::max(0.055f * size, 0.9f * c.thin());
        const vec3 from = foot - axis * EMBED, tip = foot + axis * len;
        c.draw(glm::min(from, tip) - r, glm::max(from, tip) + r, [&](vec3 p) -> MaterialId {
            const vec3 q = p - foot;
            const float h = glm::dot(q, axis);
            if (h < -EMBED || h > len || glm::length(q - axis * h) > std::max(r * (1.15f - h / len), 0.8f * c.thin())) return AIR;
            return h > 0.75f * len || hashToFloat(cellHash(p, seed)) < 0.08f ? k.second : k.ore; // pale tips
        });
    }
}

// Silver: wires that curl out of the rock like shavings, tarnished black in places.
void wire(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    vec3 t, b;
    tangents(normal, t, b);
    const u64 seed = rng.next();
    const int count = rng.rangeInt(2, 4);
    constexpr int PARTS = 12;
    for (int i = 0; i < count; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI);
        const vec3 side = t * std::cos(a) + b * std::sin(a);
        vec3 p = at + side * (rng.range(0.0f, 0.3f) * size) - normal * EMBED, dir = glm::normalize(normal + side * rng.range(0.1f, 0.6f));
        const vec3 axis = glm::normalize(glm::cross(normal, side) + normal * rng.range(-0.35f, 0.35f));
        const float len = 1.7f * size * rng.range(0.6f, 1.0f), part = len / static_cast<float>(PARTS), r = std::max((i == 0 ? 0.12f : 0.09f) * size, 1.3f * c.thin());
        const float curl = rng.range(0.4f, 0.65f);
        const int dark = rng.rangeInt(0, 4);
        for (int s = 0; s < PARTS; ++s) {
            const float along = static_cast<float>(s) / static_cast<float>(PARTS);
            const vec3 from = p, end = p + dir * (part + (s == 0 ? EMBED : 0.0f));
            c.draw(glm::min(from, end) - r, glm::max(from, end) + r, [&](vec3 q) -> MaterialId {
                const vec3 d = end - from;
                const float h = std::clamp(glm::dot(q - from, d) / glm::dot(d, d), 0.0f, 1.0f);
                if (glm::length(q - from - d * h) > std::max(r * (1.0f - 0.3f * along), 1.15f * c.thin())) return AIR;
                return s < dark || hashToFloat(cellHash(q, seed)) < 0.05f ? k.second : k.ore; // tarnish near the rock
            });
            p = end;
            const float turn = curl * (0.3f + 1.1f * along); // tighter towards the tip
            dir = glm::normalize(dir * std::cos(turn) + glm::cross(axis, dir) * std::sin(turn) + axis * (glm::dot(axis, dir) * (1.0f - std::cos(turn))));
        }
    }
}

// Gold: a hump of quartz with nuggets in it and thin leaves of metal standing out.
void flake(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    vec3 t, b;
    tangents(normal, t, b);
    const u64 seed = rng.next();
    const float wide = 0.62f * size, high = std::max(0.42f * size, c.thin());
    c.draw(at - wide * 1.2f, at + wide * 1.2f, [&](vec3 p) -> MaterialId {
        const vec3 q = p - at;
        const float h = glm::dot(q, normal), d = glm::length(q - normal * h) / (wide * (0.75f + 0.45f * valueNoise3(p * 0.35f, seed)));
        if (h < -EMBED || d * d + (h > 0.0f ? h * h / (high * high) : 0.0f) > 1.0f) return AIR;
        return valueNoise3(p * 0.55f, seed + 1) > 0.42f ? k.ore : k.crust; // nuggets
    });
    const int count = rng.rangeInt(3, 6);
    for (int i = 0; i < count; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI);
        const vec3 side = t * std::cos(a) + b * std::sin(a), foot = at + side * (rng.range(0.0f, 0.5f) * wide);
        const vec3 up = glm::normalize(normal + side * rng.range(0.0f, 0.8f));
        const vec3 flat = glm::normalize(glm::cross(up, side + b * rng.range(-0.6f, 0.6f) + t * 0.05f)), face = glm::cross(up, flat);
        const float len = size * rng.range(0.55f, 1.0f), broad = std::max(len * rng.range(0.3f, 0.5f), 1.3f * c.thin()), wave = rng.range(0.0f, 2.0f * PI);
        const float pad = len + broad;
        c.draw(foot - pad, foot + pad, [&](vec3 p) -> MaterialId {
            const vec3 q = p - foot;
            const float h = glm::dot(q, up), x = std::abs(glm::dot(q, flat)), y = glm::dot(q, face);
            if (h < -EMBED || h > len) return AIR;
            const float s = std::max(h, 0.0f) / len, bent = 0.12f * len * std::sin(2.5f * s + wave) - 0.12f * len * std::sin(wave);
            if (std::abs(y - bent) > 0.9f * c.thin() || x > broad * (0.45f + 1.5f * s * (1.0f - s)) * (0.8f + 0.4f * hashToFloat(cellHash(vec3(std::floor(h * 0.6f), 0.0f, 0.0f), seed + static_cast<u64>(i))))) return AIR;
            return hashToFloat(cellHash(p, seed)) < 0.25f ? k.second : k.ore;
        });
    }
}

// Tungsten: heavy flat blades with slanting ends, crossing one another, and between them small crystals that glow by themselves.
void blade(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    vec3 t, b;
    tangents(normal, t, b);
    const u64 seed = rng.next();
    const int count = rng.rangeInt(3, 5);
    for (int i = 0; i < count; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI);
        const vec3 side = t * std::cos(a) + b * std::sin(a), up = glm::normalize(normal + side * (i == 0 ? rng.range(0.0f, 0.3f) : rng.range(0.3f, 1.0f)));
        const vec3 flat = glm::normalize(glm::cross(up, side)), face = glm::cross(up, flat), foot = at + side * (0.18f * size * static_cast<float>(i > 0));
        const float len = size * (i == 0 ? 1.0f : rng.range(0.5f, 0.85f)), broad = std::max(0.17f * len, 1.6f * c.thin()), thick = std::max(0.06f * len, 0.95f * c.thin()), slant = rng.range(-1.1f, 1.1f);
        const float pad = broad + thick;
        const vec3 from = foot - up * EMBED, tip = foot + up * len;
        c.draw(glm::min(from, tip) - pad, glm::max(from, tip) + pad, [&](vec3 p) -> MaterialId {
            const vec3 q = p - foot;
            const float h = glm::dot(q, up), x = glm::dot(q, flat), y = std::abs(glm::dot(q, face));
            if (h < -EMBED || h > len - broad + slant * x || std::abs(x) > broad || y > thick) return AIR;
            return std::abs(x) > broad - 0.8f * c.step ? k.crust : k.ore; // paler edges
        });
    }
    for (int i = rng.rangeInt(2, 4); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), r = std::max(size * rng.range(0.09f, 0.17f), 1.1f * c.thin());
        const vec3 mid = at + (t * std::cos(a) + b * std::sin(a)) * (size * rng.range(0.2f, 0.5f)) + normal * (0.4f * r);
        c.draw(mid - 1.8f * r, mid + 1.8f * r, [&](vec3 p) -> MaterialId { // double pyramids
            const vec3 q = glm::abs(p - mid);
            return q.x + q.z + 0.7f * q.y < 1.35f * r ? k.second : AIR;
        });
    }
}

// Obsidian: sharp plates of black glass standing in a fan, their cutting edges pale where the light comes through.
void shard(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    vec3 t, b;
    tangents(normal, t, b);
    const u64 seed = rng.next();
    const float base = 0.42f * size;
    c.draw(at - base, at + base, [&](vec3 p) -> MaterialId { // the pale crust they broke out of
        const vec3 q = p - at;
        const float h = glm::dot(q, normal), d = glm::length(q - normal * h) / (base * (0.65f + 0.5f * valueNoise3(p * 0.4f, seed)));
        return h > -EMBED && d < 1.0f && h < 0.25f * base * (1.0f - d * d) + 0.4f * c.step ? k.crust : AIR;
    });
    const float turn = rng.range(0.0f, 2.0f * PI);
    const vec3 row = t * std::cos(turn) + b * std::sin(turn), broadside = glm::cross(normal, row);
    const int count = rng.rangeInt(2, 5);
    for (int i = 0; i < count; ++i) { // side by side like the pages of an open book
        const float s = count > 1 ? 2.0f * static_cast<float>(i) / static_cast<float>(count - 1) - 1.0f : 0.0f;
        const vec3 up = glm::normalize(normal + row * (0.85f * s + rng.range(-0.15f, 0.15f)) + broadside * rng.range(-0.3f, 0.3f));
        const vec3 flat = glm::normalize(glm::cross(up, row + broadside * rng.range(-0.35f, 0.35f))), face = glm::cross(up, flat);
        const vec3 foot = at + row * (0.3f * size * s);
        const float len = size * rng.range(0.6f, 1.0f) * (1.0f - 0.25f * std::abs(s)), broad = std::max(len * rng.range(0.34f, 0.5f), 2.2f * c.thin()), thick = std::max(0.045f * len, 0.9f * c.thin());
        const float lean = rng.range(-0.8f, 0.8f) * broad; // where the point is
        const vec3 from = foot - up * EMBED, tip = foot + up * len;
        const float pad = 1.9f * broad + thick;
        c.draw(glm::min(from, tip) - pad, glm::max(from, tip) + pad, [&](vec3 p) -> MaterialId {
            const vec3 q = p - foot;
            const float h = glm::dot(q, up), y = std::abs(glm::dot(q, face));
            if (h < -EMBED || h > len || y > thick) return AIR;
            const float along = std::max(h, 0.0f) / len, x = glm::dot(q, flat) - lean * along;
            const float wide = std::max(broad * std::sqrt(1.0f - along), 0.7f * c.thin());
            if (std::abs(x) > wide) return AIR;
            return x * lean > 0.0f && std::abs(x) > wide - 0.9f * c.step ? k.second : k.ore;
        });
    }
}

// Mithril: slender spires, one tall between smaller ones, with a thread of light winding up around each.
void spire(const Brush& c, const OreKind& k, vec3 at, vec3 normal, float size, Rng rng) {
    vec3 t, b;
    tangents(normal, t, b);
    const u64 seed = rng.next();
    const int count = rng.rangeInt(3, 6);
    for (int i = 0; i < count; ++i) {
        const float a = 2.39996f * static_cast<float>(i) + rng.range(-0.5f, 0.5f);
        const vec3 side = t * std::cos(a) + b * std::sin(a), axis = glm::normalize(normal + side * (i == 0 ? rng.range(0.0f, 0.15f) : rng.range(0.2f, 0.65f)));
        const vec3 foot = at + side * (i == 0 ? 0.0f : 0.12f * size);
        const float len = size * (i == 0 ? 1.0f : rng.range(0.3f, 0.7f)), r = std::max(0.055f * len, 1.25f * c.thin());
        vec3 u, v;
        tangents(axis, u, v);
        const float pitch = 2.0f * PI / std::max(5.5f * r, 6.0f), phase = rng.range(0.0f, 2.0f * PI);
        const vec3 from = foot - axis * EMBED, tip = foot + axis * len;
        c.draw(glm::min(from, tip) - 1.5f * r, glm::max(from, tip) + 1.5f * r, [&](vec3 p) -> MaterialId {
            const vec3 q = p - foot;
            const float h = glm::dot(q, axis), x = glm::dot(q, u), y = glm::dot(q, v);
            if (h < -EMBED || h > len) return AIR;
            const float along = std::max(h, 0.0f) / len;
            const float wide = std::max(r * (1.35f - 0.5f * along) * std::min(1.0f, 2.6f * (1.0f - along)), 0.75f * c.thin());
            if (std::max(std::abs(x) + 0.5f * std::abs(y), std::abs(y) + 0.5f * std::abs(x)) > 1.12f * wide) return AIR;
            if (along > 0.93f || (std::cos(std::atan2(y, x) - h * pitch + phase) > 0.8f && x * x + y * y > 0.3f * wide * wide)) return k.second;
            return hashToFloat(cellHash(p, seed)) < 0.6f * (1.0f - 5.0f * along) ? k.crust : k.ore; // dark at the foot
        });
    }
}

} // namespace

float OreDeposit::bend(vec3 p) const {
    vec3 q = p - n * glm::dot(p, n); // the same for all sheets
    return 2.2f * valueNoise3(q * 0.045f, seed + 1) + 0.8f * valueNoise3(q * 0.16f, seed + 2);
}

void WorldGenerator::loadOres(const nlohmann::json& j) {
    const float m = 1.0f / voxelSize_;
    OreSettings& s = ores_;
    s.chance = j.value("chance", s.chance);
    s.outcropChance = j.value("outcropChance", s.outcropChance);
    s.outcropSlope = j.value("outcropSlope", s.outcropSlope);
    for (const auto& o : j.at("kinds")) {
        OreKind k;
        k.name = o.at("name").get<std::string>(), k.label = o.value("label", k.name);
        const std::string form = o.at("form").get<std::string>();
        k.form = form == "ledge" ? OreKind::Form::Ledge : form == "branch" ? OreKind::Form::Branch : form == "stub" ? OreKind::Form::Stub : form == "knob" ? OreKind::Form::Knob : form == "cube" ? OreKind::Form::Cube : form == "needle" ? OreKind::Form::Needle : form == "wire" ? OreKind::Form::Wire : form == "flake" ? OreKind::Form::Flake : form == "blade" ? OreKind::Form::Blade : form == "shard" ? OreKind::Form::Shard : form == "spire" ? OreKind::Form::Spire : throw std::runtime_error("ores: unknown form " + form);
        auto id = [&](const char* key) { return mats_.id(o.at(key).get<std::string>()); };
        k.ore = id("ore"), k.second = id("second"), k.crust = id("crust"), k.gangue = id("gangue"), k.stain = id("stain");
        k.share = o.value("share", k.share), k.stainShare = o.value("stainShare", k.stainShare);
        k.weight = o.value("weight", k.weight), k.outcrop = o.value("outcrop", k.weight), k.elsewhere = o.value("elsewhere", k.elsewhere);
        k.depth = range(o, "depth", {0.0f, 1e6f}, m);
        k.radius = range(o, "radius", {4.0f, 8.0f}, m), k.thick = range(o, "thick", {0.2f, 0.4f}, m), k.size = range(o, "size", {0.4f, 0.9f}, m);
        k.dip = range(o, "dip", {0.0f, 0.3f}, 1.0f), k.sheets = ivec2(range(o, "sheets", {1.0f, 1.0f}, 1.0f));
        k.heat = range(o, "heat", {0.0f, 0.0f}, 1.0f);
        k.room = o.value("room", 0.0f) * m;
        k.under = range(o, "under", {0.0f, 0.0f}, 1.0f);
        k.gap = o.value("gap", 1.2f) * m, k.spacing = o.value("spacing", 0.5f) * m;
        for (const auto& r : o.value("rocks", std::vector<std::string>{})) {
            int found = -1;
            if (rockMap_) for (size_t i = 0; i < rocks_.size(); ++i) if (rockMap_->type(static_cast<int>(i)).name == r) found = static_cast<int>(i);
            if (rockMap_ && found < 0) throw std::runtime_error("ores: unknown rock " + r);
            if (found >= 0) k.rocks.push_back(static_cast<u8>(found));
        }
        s.kinds.push_back(std::move(k));
    }
    const auto& c = j.at("cell");
    s.cell = dvec3(c[0].get<double>(), c[1].get<double>(), c[0].get<double>()) * static_cast<double>(m);
    s.outcropCell = j.value("outcropCell", 0.0) * m;
}

// Kind for this rock and depth, -1 = none: the weights are shares, what they leave of 1 stays barren.
int WorldGenerator::pickOre(double x, double z, float depth, bool outcrop, float roll) const {
    const int rock = rockTypeAt(x, z);
    float total = 0.0f;
    std::array<float, 32> w{};
    const size_t n = std::min(ores_.kinds.size(), w.size());
    for (size_t i = 0; i < n; ++i) {
        const OreKind& k = ores_.kinds[i];
        w[i] = outcrop ? k.outcrop : k.weight;
        if (std::find(k.rocks.begin(), k.rocks.end(), static_cast<u8>(rock)) == k.rocks.end()) w[i] *= k.elsewhere;
        if (!outcrop) {
            const float soft = 0.25f * (k.depth.y - k.depth.x);
            if (k.under.y > 0.0f && belt_.enabled) {
                const vec2 belt = beltAt(x, z);
                w[i] *= std::clamp((depth * voxelSize_ - belt.x - belt.y - k.under.x) / (k.under.y - k.under.x), 0.0f, 1.0f);
            } else w[i] *= std::clamp(1.0f + (depth - k.depth.x) / soft, 0.0f, 1.0f) * std::clamp(1.0f + (k.depth.y - depth) / soft, 0.0f, 1.0f);
            if (k.heat.y > 0.0f && belt_.enabled) { // metres left above the lava; nothing below the belt
                const vec2 belt = beltAt(x, z);
                const float above = std::max(belt.x - depth * voxelSize_, 4.0f * (depth * voxelSize_ - belt.x - belt.y));
                w[i] = std::max(w[i], k.weight * std::clamp((k.heat.y - above) / (k.heat.y - k.heat.x), 0.0f, 1.0f));
            }
        }
        total += w[i];
    }
    roll *= std::max(total, 1.0f);
    for (size_t i = 0; i < n; ++i) {
        if (roll < w[i]) return static_cast<int>(i);
        roll -= w[i];
    }
    return -1;
}

void WorldGenerator::buildOre(i64vec3 cell, bool outcrop, OreDeposit& out) const {
    Rng rng(hash3(cell.x, cell.y, cell.z, static_cast<u64>(seed_) ^ (outcrop ? 0x0A7C0ull : 0x04Eull)));
    if (!rng.chance(outcrop ? ores_.outcropChance : ores_.chance)) return;
    RockProbe probe;
    std::vector<dvec3> pts;
    std::vector<vec3> around;
    for (int i = 0; i < 18; ++i) { // spiral over the sphere
        const float y = 1.0f - 2.0f * (static_cast<float>(i) + 0.5f) / 18.0f, a = 2.39996f * static_cast<float>(i), r = std::sqrt(1.0f - y * y);
        around.push_back({r * std::cos(a), y, r * std::sin(a)});
    }
    double raster = 0.0; // deep below the ground its exact height does not matter
    auto open = [&](size_t i) { return outcrop ? probe.what[i] == 3 || probe.what[i] == OPEN : probe.what[i] == OPEN; };

    // An open point: in a cave, or in front of the steepest place of the cell.
    dvec3 start(0.0);
    float depth = 0.0f, room = 0.0f;
    if (outcrop) {
        float steepest = ores_.outcropSlope;
        bool found = false;
        for (int i = 0; i < 40; ++i) {
            const double x = (static_cast<double>(cell.x) + rng.uniform()) * ores_.outcropCell, z = (static_cast<double>(cell.z) + rng.uniform()) * ores_.outcropCell;
            const Composed c = compose(sampleRaw(x, z), x, z, false), e = compose(sampleRaw(x + 10.0, z), x + 10.0, z, false), s = compose(sampleRaw(x, z + 10.0), x, z + 10.0, false);
            const float slope = glm::length(vec2(e.rawHeight - c.rawHeight, s.rawHeight - c.rawHeight)) * 0.1f;
            if (slope < steepest || c.rawHeight < std::max(c.water, seaLevel_) + 12.0f) continue;
            steepest = slope, found = true;
            start = dvec3(x, static_cast<double>(c.rawHeight) + 6.0, z);
        }
        if (!found) return;
        if (!chasms_.sites().empty() && chasms_.rimDistance(start.x, start.z) < 600.0f) return;
        if (!pointsOfInterest(start, 250.0).empty()) return; // somebody built here
    } else {
        for (int i = 0; i < 40; ++i) pts.push_back((dvec3(cell) + dvec3(rng.uniform(), rng.uniform(), rng.uniform())) * ores_.cell);
        probeRock(pts, probe, raster);
        std::vector<std::pair<dvec3, float>> places;
        for (size_t i = 0; i < pts.size() && places.size() < 5; ++i)
            if (open(i) && probe.cover[i] > 25.0f) places.push_back({pts[i], probe.cover[i]});
        if (places.empty()) return;
        // The roomiest of them: nobody sees a vein in a crack.
        constexpr std::array<float, 5> far{6.0f, 12.0f, 20.0f, 32.0f, 48.0f};
        pts.clear();
        for (const auto& [at, cover] : places)
            for (const vec3 v : around)
                for (const float f : far) pts.push_back(at + dvec3(v * f));
        probeRock(pts, probe, places.front().second > 300.0f ? 32.0 : 0.0);
        float widest = ROOMY;
        size_t i = 0;
        for (const auto& [at, cover] : places) {
            float mean = 0.0f;
            for (size_t q = 0; q < around.size(); ++q, i += far.size())
                for (size_t f = 0; f < far.size() && open(i + f); ++f) mean += (far[f] - (f ? far[f - 1] : 0.0f)) / static_cast<float>(around.size());
            if (mean > widest) widest = mean, start = at, depth = cover;
        }
        if (widest <= ROOMY) return;
        room = widest;
        raster = depth > 300.0f ? 32.0 : 0.0;
        if (!chasms_.sites().empty() && chasms_.rimDistance(start.x, start.z) < 900.0f) return;
    }
    const int kind = pickOre(start.x, start.z, depth, outcrop, rng.uniform());
    if (kind < 0) return;
    const OreKind& k = ores_.kinds[static_cast<size_t>(kind)];
    if (!outcrop && room < k.room) return;
    OreDeposit d;
    d.kind = kind, d.outcrop = outcrop, d.seed = rng.next() >> 8;
    d.radius = rng.range(k.radius.x, k.radius.y), d.thick = rng.range(k.thick.x, k.thick.y), d.sheets = rng.rangeInt(k.sheets.x, k.sheets.y);
    const float dip = rng.range(k.dip.x, k.dip.y) * 0.5f * PI, strike = rng.range(0.0f, 2.0f * PI);
    d.n = vec3(std::cos(strike) * std::sin(dip), std::cos(dip), std::sin(strike) * std::sin(dip));
    vec3 t, b;
    tangents(d.n, t, b);

    // Along rays to the first rock; `hits` holds the last open point's distance, < 0 = none.
    struct Ray {
        vec3 from, dir;
        float hit = -1.0f;
        int sheet = 0;
    };
    std::vector<Ray> rays;
    auto cast = [&](dvec3 from, float range) {
        const int steps = static_cast<int>(range / STEP);
        pts.clear();
        for (const Ray& r : rays)
            for (int i = 0; i <= steps; ++i) pts.push_back(from + dvec3(r.from + r.dir * (STEP * static_cast<float>(i))));
        probeRock(pts, probe, raster);
        for (size_t q = 0; q < rays.size(); ++q) {
            const size_t first = q * static_cast<size_t>(steps + 1);
            if (!open(first)) continue;
            for (int i = 1; i <= steps; ++i) {
                if (open(first + static_cast<size_t>(i))) continue;
                if (probe.what[first + static_cast<size_t>(i)] == 0) rays[q].hit = STEP * static_cast<float>(i - 1);
                break; // rock, or water
            }
        }
        for (float h = 0.5f * STEP; h >= 0.5f; h *= 0.5f) { // closer
            pts.clear();
            for (const Ray& r : rays)
                if (r.hit >= 0.0f) pts.push_back(from + dvec3(r.from + r.dir * (r.hit + h)));
            if (pts.empty()) return;
            probeRock(pts, probe, raster);
            size_t i = 0;
            for (Ray& r : rays)
                if (r.hit >= 0.0f && open(i++)) r.hit += h;
        }
    };
    for (int i = 0; i < 8; ++i) {
        const float a = strike + 0.25f * PI * static_cast<float>(i);
        rays.push_back({vec3(0.0f), t * std::cos(a) + b * std::sin(a)});
    }
    cast(start, outcrop ? 80.0f : 240.0f);
    const Ray* best = nullptr;
    for (const Ray& r : rays)
        if (r.hit >= 0.0f && (!best || r.hit < best->hit)) best = &r;
    if (!best) return;
    const float walk = std::max(best->hit - 9.0f, 0.0f);
    d.origin = glm::floor(start + dvec3(best->dir * walk));
    d.front = best->dir * -std::min(walk, std::max(32.0f, 1.6f * k.size.y)), d.wall = best->dir * std::min(best->hit, 9.0f);

    // Where the sheets meet the rock around that point.
    rays.clear();
    const float middle = 0.5f * static_cast<float>(d.sheets - 1);
    const int fan = 260;
    for (int i = 0; i < fan; ++i) {
        const float a = 2.0f * PI * (static_cast<float>(i) + rng.uniform()) / static_cast<float>(fan);
        const int sheet = rng.rangeInt(0, d.sheets - 1);
        rays.push_back({d.n * ((static_cast<float>(sheet) - middle) * k.gap + rng.range(-0.8f, 0.8f) * d.thick), t * std::cos(a) + b * std::sin(a), -1.0f, sheet});
    }
    cast(d.origin, std::min(d.radius, RAY));
    for (const Ray& r : rays) {
        if (r.hit < 0.0f) continue;
        const vec3 at = r.from + r.dir * r.hit;
        if (glm::length(at) > 0.92f * d.radius) continue;
        OreDeposit::Piece p;
        p.at = at, p.sheet = r.sheet, p.seed = rng.next();
        p.size = glm::mix(k.size.x, k.size.y, std::pow(rng.uniform(), 1.7f)) * (1.0f - 0.35f * glm::length(at) / d.radius);
        bool crowded = false;
        for (const auto& q : d.pieces) crowded = crowded || glm::length(q.at - at) < k.spacing * (0.6f + 0.4f * (q.size + p.size) / k.size.y);
        if (!crowded) d.pieces.push_back(p);
    }
    if (d.pieces.size() < 5) return;
    // Out of the rock: the mean direction of the open around each piece.
    pts.clear();
    for (const auto& p : d.pieces)
        for (const vec3 v : around) pts.push_back(d.origin + dvec3(p.at + v * 4.5f));
    probeRock(pts, probe, raster);
    for (size_t i = 0; i < d.pieces.size(); ++i) {
        vec3 sum(0.0f);
        for (size_t q = 0; q < around.size(); ++q)
            if (open(i * around.size() + q)) sum += around[q];
        d.pieces[i].normal = glm::length(sum) > 0.5f ? glm::normalize(sum) : glm::normalize(-d.pieces[i].at);
    }
    d.reach = d.radius + k.margin(), d.rest = d.bend(vec3(0.0f));
    d.lo = d.origin - dvec3(d.reach), d.hi = d.origin + dvec3(d.reach);
    out = std::move(d);
}

void WorldGenerator::oresNear(dvec3 lo, dvec3 hi, std::vector<const OreDeposit*>& out) const {
    out.clear();
    if (ores_.kinds.empty()) return;
    auto visit = [&](i64vec3 c, bool outcrop) {
        OreCell* cell = nullptr;
        {
            std::lock_guard lock(oreMutex_);
            auto& e = oreCells_[hash3(c.x, c.y, c.z, outcrop ? 0x0A7Cull : 0x04E5ull)];
            if (!e) e = std::make_unique<OreCell>();
            cell = e.get();
        }
        std::call_once(cell->once, [&] { buildOre(c, outcrop, cell->deposit); });
        const OreDeposit& d = cell->deposit;
        if (d.kind >= 0 && glm::all(glm::lessThanEqual(d.lo, hi)) && glm::all(glm::greaterThanEqual(d.hi, lo))) out.push_back(&d);
    };
    float reach = 0.0f;
    for (const OreKind& k : ores_.kinds) reach = std::max(reach, k.radius.y + k.margin());
    if (ores_.cell.x > 0.0) { // the origin lies up to 24 m from the point in the cell
        const i64vec3 a(glm::floor((lo - static_cast<double>(reach) - 240.0) / ores_.cell)), b(glm::floor((hi + static_cast<double>(reach) + 240.0) / ores_.cell));
        for (i64 z = a.z; z <= b.z; ++z)
            for (i64 y = a.y; y <= b.y; ++y)
                for (i64 x = a.x; x <= b.x; ++x) visit({x, y, z}, false);
    }
    if (ores_.outcropCell > 0.0) {
        const double r = static_cast<double>(reach) + 80.0;
        for (i64 z = static_cast<i64>(std::floor((lo.z - r) / ores_.outcropCell)); z <= static_cast<i64>(std::floor((hi.z + r) / ores_.outcropCell)); ++z)
            for (i64 x = static_cast<i64>(std::floor((lo.x - r) / ores_.outcropCell)); x <= static_cast<i64>(std::floor((hi.x + r) / ores_.outcropCell)); ++x) visit({x, 0, z}, true);
    }
}

void WorldGenerator::oresNear(dvec3 center, dvec3 radius, std::vector<OreInfo>& out) const {
    std::vector<const OreDeposit*> found;
    oresNear(center - radius, center + radius, found);
    out.clear();
    for (const OreDeposit* d : found) {
        const Composed c = compose(sampleRaw(d->origin.x, d->origin.z), d->origin.x, d->origin.z, false);
        out.push_back({d->origin + dvec3(d->front), d->wall - d->front, d->kind, ores_.kinds[static_cast<size_t>(d->kind)].label, d->outcrop, static_cast<int>(d->pieces.size()), c.rawHeight - static_cast<float>(d->origin.y)});
    }
}

std::vector<std::pair<std::string, std::string>> WorldGenerator::oreKinds() const {
    std::vector<std::pair<std::string, std::string>> out;
    for (const OreKind& k : ores_.kinds) out.push_back({"ore_" + k.name, k.label});
    return out;
}

double WorldGenerator::oreHeight(int kind, double x, double z) const {
    const OreKind& k = ores_.kinds.at(static_cast<size_t>(kind));
    if (!belt_.enabled || (k.under.y <= 0.0f && k.heat.y <= 0.0f)) return std::numeric_limits<double>::quiet_NaN();
    const vec2 belt = beltAt(x, z);
    const float depth = k.under.y > 0.0f ? belt.x + belt.y + k.under.y + 60.0f : belt.x + 0.5f * belt.y;
    return static_cast<double>(surfaceAt(x, z).height - depth / voxelSize_);
}

std::string WorldGenerator::oreLabelAt(dvec3 p) const {
    std::vector<const OreDeposit*> near;
    oresNear(p, p, near);
    for (const OreDeposit* d : near)
        if (glm::length(p - d->origin) < static_cast<double>(d->radius)) return ores_.kinds[static_cast<size_t>(d->kind)].label;
    return {};
}

void WorldGenerator::drawOres(MaterialId* ws, int level, i64vec3 origin) const {
    constexpr int N = CHUNK_SIZE;
    const float w = static_cast<float>(1 << level), size = static_cast<float>(N) * w;
    thread_local std::vector<const OreDeposit*> near;
    oresNear(dvec3(origin), dvec3(origin) + dvec3(size), near);
    for (const OreDeposit* it : near) {
        const OreDeposit& d = *it;
        const OreKind& k = ores_.kinds[static_cast<size_t>(d.kind)];
        const vec3 base(dvec3(origin) - d.origin);
        const float middle = 0.5f * static_cast<float>(d.sheets - 1), side = middle * k.gap + STAIN;
        // The sheets in the rock, if they reach this chunk.
        const vec3 middleOf = base + 0.5f * size, outside = glm::max(glm::abs(middleOf) - 0.5f * size, vec3(0.0f));
        const float slab = 0.5f * size * (std::abs(d.n.x) + std::abs(d.n.y) + std::abs(d.n.z));
        const float bends = 3.0f + std::abs(d.rest), sheet = std::max(1.35f * d.thick, 0.5f * w);
        const bool here = glm::length(outside) < d.radius && std::abs(glm::dot(middleOf, d.n)) < side + bends + slab;
        for (int z = 0; here && z < N; ++z)
            for (int y = 0; y < N; ++y) {
                // Along x the sphere leaves one stretch.
                const vec2 q(base.y + (static_cast<float>(y) + 0.5f) * w, base.z + (static_cast<float>(z) + 0.5f) * w);
                const float left = d.radius * d.radius - glm::dot(q, q);
                if (left <= 0.0f) continue;
                const float half2 = std::sqrt(left);
                const int x0 = std::max(static_cast<int>(std::floor((-half2 - base.x) / w - 0.5f)), 0), x1 = std::min(static_cast<int>(std::ceil((half2 - base.x) / w - 0.5f)), N - 1);
                for (int x = x0; x <= x1; ++x) {
                    MaterialId& v = ws[voxelIndex(x, y, z)];
                    if (v == AIR) continue;
                    const vec3 p(base.x + (static_cast<float>(x) + 0.5f) * w, q.x, q.y);
                    const float across = glm::dot(p, d.n), r2 = glm::dot(p, p);
                    if (std::abs(across) > side + bends || r2 > d.radius * d.radius || mats_.isLiquid(v) || mats_.isPlant(v)) continue;
                    const float edge = 1.0f - std::sqrt(r2) / d.radius; // thins out towards the rim
                    auto offset = [&](float h) { return std::abs(h - (std::clamp(std::round(h / k.gap + middle), 0.0f, 2.0f * middle) - middle) * k.gap); };
                    const float roll = hashToFloat(cellHash(p, d.seed));
                    if (offset(across) < sheet + bends) {
                        const float h = across + d.bend(p) - d.rest;
                        const float half = std::max(d.thick * std::clamp(3.0f * edge, 0.0f, 1.0f) * (0.85f + 0.5f * valueNoise3(p * 0.09f, d.seed + 3)), edge > 0.12f ? 0.5f * w : 0.0f);
                        if (offset(h) < half) {
                            const float grain = 0.5f + 0.5f * valueNoise3(p * (k.form == OreKind::Form::Ledge ? 0.12f : 0.32f), d.seed + 4);
                            if (grain * 0.8f + roll * 0.2f > k.share) v = k.gangue;
                            else if (k.form == OreKind::Form::Ledge) v = std::fmod(std::abs(h) + 0.3f, 3.0f) < 1.0f ? k.second : k.ore;
                            else v = roll < (k.form == OreKind::Form::Wire ? 0.08f : k.form == OreKind::Form::Blade ? 0.05f : 0.35f) ? k.second : k.ore;
                            continue;
                        }
                    }
                    const float most = k.stainShare * (1.0f - offset(across) / STAIN) * std::min(2.0f * edge, 1.0f) - 0.25f * (roll - 0.5f);
                    if (most > 0.08f && 0.5f + 0.5f * valueNoise3(p * vec3(0.16f, 0.07f, 0.16f), d.seed + 5) < most) v = k.stain; // runs down the wall
                }
            }
        if (level > 2) continue;
        const Brush brush{ws, base, w, mats_};
        for (const OreDeposit::Piece& p : d.pieces) {
            const float r = 2.2f * p.size + 4.0f;
            if (glm::any(glm::lessThan(p.at + r, base)) || glm::any(glm::greaterThan(p.at - r, base + size))) continue;
            if (level == 2 && p.size < 6.0f) continue;
            const Rng rng(p.seed);
            const vec3 at = p.at - d.n * (d.bend(p.at) - d.rest);
            switch (k.form) {
            case OreKind::Form::Ledge: ledge(brush, k, at, p.normal, d.n, p.size, d.thick, rng); break;
            case OreKind::Form::Branch: branch(brush, k, p.at, p.normal, p.size, rng); break;
            case OreKind::Form::Stub: stub(brush, k, p.at, p.normal, p.size, rng); break;
            case OreKind::Form::Knob: knob(brush, k, p.at, p.normal, p.size, rng); break;
            case OreKind::Form::Cube: cube(brush, k, p.at, p.normal, p.size, rng); break;
            case OreKind::Form::Needle: needle(brush, k, p.at, p.normal, p.size, rng); break;
            case OreKind::Form::Wire: wire(brush, k, p.at, p.normal, p.size, rng); break;
            case OreKind::Form::Flake: flake(brush, k, p.at, p.normal, p.size, rng); break;
            case OreKind::Form::Blade: blade(brush, k, p.at, p.normal, p.size, rng); break;
            case OreKind::Form::Shard: shard(brush, k, p.at, p.normal, p.size, rng); break;
            case OreKind::Form::Spire: spire(brush, k, p.at, p.normal, p.size, rng); break;
            }
        }
    }
}

} // namespace vox
