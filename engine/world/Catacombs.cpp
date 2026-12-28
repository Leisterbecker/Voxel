// Catacombs (D-H21): layout, shape and fittings. See Catacombs.hpp. Part of WorldGenerator, data in assets/caves.json
// ("catacombs"). Lengths in voxels, positions in the frame of the chapel.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
#include <map>
#include <numbers>
#include <stdexcept>

namespace vox {
namespace {
using Part = Catacomb::Part;
using PT = Catacomb::Part::Type;
using Use = Catacomb::Part::Use;
using Mats = CatacombMaterials;

constexpr float GRID = 92.0f;         // distance of the crossings
constexpr float SPRING = 21.0f;       // where the vault of a gallery begins
constexpr float NICHE = 23.0f, NICHE_DEEP = 9.0f;
constexpr float SHELL = 9.0f;         // rock around the parts, closed where a cave would open it
constexpr float MARGIN = 12.0f;       // of the bounds of a part
constexpr double REACH = 1400.0;      // farthest part from the chapel
constexpr float STEP_RUN = 3.0f, STEP_RISE = 2.0f;
constexpr float OPENING = 39.0f;      // of the first flight in the floor of the nave

const vec3 WAY_LO(-5.0f, 2.0f, -76.0f), WAY_HI(5.0f, 21.0f, -30.0f); // through the portal

vec2 flat(vec3 p) { return {p.x, p.z}; }
vec3 at3(vec2 p, float y) { return {p.x, y, p.y}; }
vec2 side(vec2 u) { return {-u.y, u.x}; }
float dice(i64 a, i64 b, i64 c, u64 seed) { return hashToFloat(hash3(a, b, c, seed)); }
i64 cell(float x, float size) { return static_cast<i64>(std::floor(x / size)); }

struct Hit {
    float d = -1e6f;                    // > 0 inside
    float t = 0.0f, s = 0.0f, y = 0.0f; // along, across, above the floor
    float under = 0.0f;                 // below the ceiling
};

float ceilingOf(const Part& q, float t, float s) {
    const float x = std::min(std::abs(t) / q.len, 1.0f), z = std::min(std::abs(s) / q.half, 1.0f);
    if (q.use == Use::Crypt) { // three by three groined bays
        auto bay = [](float v) { return std::abs(1.5f * (v + 1.0f) - std::floor(1.5f * (v + 1.0f)) - 0.5f) * 2.0f; };
        const float a = bay(std::clamp(t / q.len, -0.999f, 0.999f)), b = bay(std::clamp(s / q.half, -0.999f, 0.999f));
        return q.height * (0.56f + 0.44f * std::sqrt(1.0f - std::min(a, b) * std::min(a, b)));
    }
    const float m = std::max(x, z);
    return q.height * (0.68f + 0.32f * std::sqrt(1.0f - m * m));
}

Hit hit(const Part& q, vec3 p) {
    Hit h;
    const vec2 r = flat(p) - flat(q.a);
    h.t = glm::dot(r, q.u), h.s = glm::dot(r, side(q.u));
    switch (q.type) {
    case PT::Gallery: {
        h.y = p.y - q.a.y;
        const float wall = h.y < SPRING ? q.half - std::abs(h.s) : q.half - std::hypot(h.s, h.y - SPRING);
        h.under = wall;
        h.d = std::min({wall, h.y, h.t + q.endA, q.len + q.endB - h.t});
        break;
    }
    case PT::Stairs: {
        const float line = q.a.y - std::clamp(h.t, 0.0f, q.len) * STEP_RISE / STEP_RUN;
        h.y = p.y - (h.t < 0.0f ? q.a.y : std::max(q.b.y, q.a.y - STEP_RISE * std::floor(h.t / STEP_RUN) - STEP_RISE));
        const float roof = q.use != Use::Entry ? line + q.height : h.t < OPENING ? q.a.y + 20.0f : std::min(line + q.height, q.a.y - 4.0f); // open to the nave
        h.under = roof - p.y;
        h.d = std::min({q.half - std::abs(h.s), h.y, h.under, h.t + q.endA, q.len + q.endB - h.t});
        break;
    }
    case PT::Room:
        h.y = p.y - q.a.y, h.under = ceilingOf(q, h.t, h.s) - h.y;
        h.d = std::min({q.len - std::abs(h.t), q.half - std::abs(h.s), h.under, h.y});
        break;
    case PT::Rough: {
        const float n = 2.2f * valueNoise3(p * 0.11f, q.seed), k = std::clamp(h.t / q.len, 0.0f, 1.0f);
        h.y = p.y - std::round(glm::mix(q.a.y, q.b.y, k));
        h.under = q.height - h.y + n;
        h.d = std::min({q.half + n - std::abs(h.s), h.y, h.under, h.t + q.endA, q.len + q.endB - h.t});
        break;
    }
    }
    return h;
}

// A skull seen from the front, 5 x 5.
MaterialId skull(int x, int y, const Mats& m) {
    if (y == 2 && (x == 1 || x == 3)) return m.socket;
    if (y == 0 && (x == 0 || x == 4)) return m.boneDark;
    if (y == 1 && x == 2) return m.socket;
    return m.bone;
}

// Skeleton on its back, head at +l, about 17 long; q = (across, up, along).
MaterialId skeleton(vec3 q, u64 seed, const Mats& m) {
    const float x = q.x, y = q.y, l = q.z;
    if (glm::length(vec3(x, (y - 1.8f) * 1.1f, l - 7.0f)) < 2.1f) return y > 2.5f && std::abs(std::abs(x) - 1.0f) < 0.6f && l < 7.5f ? m.socket : m.bone;
    if (y > 2.0f) return AIR;
    if (l > -0.5f && l < 5.0f) { // ribs, spine, arms
        if (std::abs(x) < 0.7f) return m.boneDark;
        if (std::abs(x) < 2.6f && static_cast<int>(std::floor(l)) % 2 == 0) return m.bone;
    }
    if (std::abs(std::abs(x) - 3.3f) < 0.6f && l > -2.0f && l < 4.5f && y < 1.0f) return m.bone;
    if (std::abs(l + 1.2f) < 0.8f && std::abs(x) < 2.3f) return m.bone; // hips
    if (std::abs(std::abs(x) - 1.4f) < 0.6f && l < -1.5f && l > -8.5f && y < 1.0f && dice(static_cast<i64>(std::floor(l)), x > 0, 3, seed) > 0.12f) return m.bone;
    return AIR;
}

struct Niche {
    bool in = false;
    MaterialId v = AIR;
};
// Burial niches in the walls of a gallery: three rows, closed by a slab, open, robbed.
Niche niche(const Part& q, const Hit& h, float w, const Mats& m) {
    Niche n;
    const float deep = std::abs(h.s) - q.half;
    if (q.niches.x > q.niches.y || deep < 0.0f || deep >= NICHE_DEEP || h.y < 0.0f || h.y > 23.0f) return n;
    const float t = h.t - q.niches.x;
    const i64 k = cell(t, NICHE), row = cell(h.y - 1.0f, 7.0f), hand = h.s > 0.0f;
    if (t < 0.0f || q.niches.x + static_cast<float>(k + 1) * NICHE > q.niches.y || row < 0 || row > 2) return n;
    const float l = t - (static_cast<float>(k) + 0.5f) * NICHE, y = h.y - 1.0f - 7.0f * static_cast<float>(row) - 1.0f;
    if (std::abs(l) > 9.5f || y < 0.0f || y >= 5.0f) return n;
    const u64 s = hash3(k, row, hand, q.seed);
    const float kind = hashToFloat(s);
    auto more = [&](u64 i) { return hashToFloat(hashCombine(s, i)); };
    if (kind < 0.06f) return n; // never cut
    n.in = true;
    if (deep < std::max(1.2f, w) && kind < 0.6f) { // slab, a third of them broken
        const float gap = kind > 0.45f ? (more(1) < 0.5f ? 1.0f : -1.0f) * l + 2.5f * valueNoise3(vec3(l * 0.4f, y * 0.4f, 0.0f), s) - 8.0f * more(2) + 4.0f : -1.0f;
        if (gap < 0.0f) {
            const float x = std::abs(l);
            const int sign = static_cast<int>(more(3) * 4.0f);
            const bool cut = sign == 0 ? (x < 0.6f && y > 0.9f) || (x < 1.6f && std::abs(y - 3.4f) < 0.6f) : sign == 1 ? std::abs(y - 2.5f) < 0.6f && x < 6.5f && dice(static_cast<i64>(std::floor(l)), 0, 0, s) < 0.75f
                           : sign == 2 ? std::abs(std::hypot(l, y - 2.5f) - 1.9f) < 0.5f : false;
            n.v = cut && w < 2.0f ? m.mark : m.slab;
            return n;
        }
    }
    const float across = deep - 0.5f * NICHE_DEEP, head = more(4) < 0.5f ? 1.0f : -1.0f;
    if (kind < 0.6f || more(5) < 0.62f) {
        if (more(6) < 0.25f) { // still in its shroud
            const float r = 1.9f + 0.5f * std::cos(l * 0.35f * head);
            if (std::abs(l) < 8.3f && std::hypot(across * 0.8f, y - 0.6f) < r) n.v = m.cloth;
        } else n.v = skeleton({across, y, l * head}, s, m);
    } else if (y < 1.0f && dice(static_cast<i64>(std::floor(l)), static_cast<i64>(std::floor(deep)), 1, s) < 0.14f) n.v = more(7) < 0.5f ? m.boneDark : m.gravel;
    if (n.v == AIR && w < 2.0f && more(8) < 0.25f && deep < 1.0f && std::abs(l) + 5.0f - y > 11.5f) n.v = m.web;
    return n;
}

// Sarcophagus, q = (across, up, along); a figure lies on that of the founder.
MaterialId sarcophagus(vec3 q, bool figure, float shift, u64 seed, const Mats& m) {
    const float x = std::abs(q.x), l = std::abs(q.z);
    if (x > 9.0f || l > 14.0f || q.y > 18.0f) return AIR;
    if (q.y < 1.0f) return x < 7.5f && l < 12.5f ? m.rock[1] : AIR;
    if (q.y < 9.0f) {
        if (x > 5.6f || l > 10.6f) return AIR;
        if (x < 3.9f && l < 8.9f && q.y > 2.0f) return q.y < 5.0f && shift != 0.0f ? skeleton({q.x, q.y - 2.0f, q.z}, seed, m) : AIR;
        const bool panel = (x > 4.6f && std::fmod(l + 1.0f, 5.0f) > 1.2f) || (l > 9.6f && x < 3.0f);
        return panel && q.y > 3.0f && q.y < 7.0f ? m.rock[0] : m.slab;
    }
    const vec2 lid(q.x - shift - 0.12f * shift * (q.z / 5.0f), q.z); // pushed aside
    if (q.y < 11.0f) return std::abs(lid.x) < 6.6f && std::abs(lid.y) < 11.6f ? (q.y < 10.0f && std::abs(lid.x) > 5.6f ? m.rock[0] : m.slab) : AIR;
    if (!figure) return q.y < 12.0f && std::abs(lid.x) < 3.6f && std::abs(lid.y) < 9.0f ? (std::abs(lid.x) < 0.7f || (std::abs(lid.y - 4.0f) < 0.7f && std::abs(lid.x) < 2.8f) ? m.mark : m.slab) : AIR;
    const vec3 f(q.x, q.y - 11.0f, q.z);
    if (glm::length(f - vec3(0, 1.8f, 8.0f)) < 2.0f) return m.statue;
    if (f.z > 9.4f && f.y < 1.0f && x < 3.6f) return m.cloth; // cushion
    if (f.z < 6.0f && f.z > -10.0f && f.y < 2.6f - 0.35f * x + (f.z < -8.5f ? 1.2f : 0.0f) && x < 3.6f - 0.06f * (6.0f - f.z)) return m.statue;
    if (f.z > -7.0f && f.z < 3.0f && x < 0.8f && f.y < 3.4f) return m.bronze; // sword on his chest
    return AIR;
}

MaterialId candle(vec2 p, float y, vec2 at, float tall, float w, const Mats& m) {
    const vec2 d = glm::abs(p - at);
    if (std::max(d.x, d.y) > std::max(0.55f, 0.5f * w) || y < 0.0f) return AIR;
    return y < tall ? m.wax : y < tall + std::max(1.0f, w) ? m.glow : AIR;
}

// What stands in a part, AIR = nothing.
MaterialId fittings(const Part& q, const Hit& h, float w, const Mats& m) {
    const float x = std::abs(h.t), z = std::abs(h.s), y = h.y;
    const i64 it = static_cast<i64>(std::floor(h.t)), is = static_cast<i64>(std::floor(h.s));
    if (q.type == PT::Gallery) {
        if (y < 1.0f && dice(it, is, 5, q.seed) < 0.012f) return dice(it, is, 6, q.seed) < 0.5f ? m.boneDark : m.rock[1];
        return AIR;
    }
    if (q.type != PT::Room) return AIR;
    const float wall = std::min(q.len - x, q.half - z);
    if (w < 2.0f && y > 8.0f && wall + h.under < 4.5f && dice(cell(h.t, 9.0f), cell(h.s, 9.0f), 7, q.seed) < 0.4f && dice(it, is, static_cast<i64>(y), q.seed) < 0.5f) return m.web;
    switch (q.use) {
    case Use::Gate: { // a grating across the way on, one leaf open
        const float at = h.t - (q.len - 2.5f);
        if (std::abs(at) < std::max(0.6f, 0.5f * w) && h.s < -2.5f && z < 8.0f) {
            const bool bar = std::fmod(z + 0.5f, 3.0f) < 1.0f || std::fmod(y + 1.0f, 9.0f) < 1.0f;
            return bar ? m.iron : AIR;
        }
        if (std::abs(h.s - 7.0f) < 0.6f && at < 0.0f && at > -10.0f && y < 21.0f) return std::fmod(-at, 3.0f) < 1.0f || std::fmod(y + 1.0f, 9.0f) < 1.0f ? m.iron : AIR;
        return AIR;
    }
    case Use::Tomb: {
        const float kind = dice(3, 1, 1, q.seed);
        if (kind < 0.45f) { // one stone chest, opened by robbers now and then
            if (const MaterialId v = sarcophagus({h.s, y, h.t}, false, dice(1, 1, 1, q.seed) < 0.5f ? (dice(2, 1, 1, q.seed) < 0.5f ? 3.4f : -3.4f) : 0.0f, q.seed, m); v != AIR) return v;
        } else if (kind < 0.75f) { // a couple side by side, the way between them
            const float s = h.s > 0.0f ? 1.0f : -1.0f;
            if (const MaterialId v = sarcophagus({(h.s - 11.0f * s) * s, y, h.t - 4.0f}, dice(4, 1, 1, q.seed) < 0.5f, 0.0f, q.seed + (h.s > 0.0f), m); v != AIR) return v;
        } else { // wooden coffins in rows, some fallen in
            const float s = h.s > 0.0f ? 1.0f : -1.0f, e = std::abs(h.t) - 9.5f;
            const i64 k = (h.s > 0.0f) * 2 + (h.t > 0.0f);
            const bool gone = dice(k, 2, 14, q.seed) < 0.4f;
            const float u = (h.s - 11.5f * s), taper = 3.6f - 0.09f * std::abs(u * s + 2.0f); // they lie across, heads to the wall
            if (std::abs(u) < 8.0f) {
                if (y < 2.0f) { if (std::abs(std::abs(u) - 6.0f) < 1.0f && std::abs(e) < 3.0f) return m.rock[1]; }
                else if (y < 8.0f && std::abs(e) < taper) {
                    const bool shell = y < 3.0f || std::abs(e) > taper - 1.1f || std::abs(u) > 6.9f;
                    if (shell) return gone && y > 4.0f + 2.5f * dice(is, k, 15, q.seed) ? AIR : m.mark;
                    if (y >= 7.0f && !gone) return std::abs(e) < 0.6f || (std::abs(u * s - 4.0f) < 0.7f && std::abs(e) < 2.2f) ? m.bronze : m.mark;
                    if (const MaterialId v = gone ? skeleton({e, y - 3.0f, u * s}, q.seed + static_cast<u64>(k), m) : AIR; v != AIR) return v;
                }
            }
        }
        if (y < 6.0f && wall > 1.0f && wall < 6.0f && z > 12.0f && x > 12.0f) { // urns in the corners
            const vec2 c(x - (q.len - 4.0f), z - (q.half - 4.0f));
            const float r = 1.1f + 1.3f * std::sin(std::clamp(y / 6.0f, 0.0f, 1.0f) * std::numbers::pi_v<float>);
            if (dice(h.t > 0, h.s > 0, 8, q.seed) < 0.6f && glm::length(c) < r) return m.bronze;
        }
        return AIR;
    }
    case Use::Founder: {
        if (y < 2.0f && x < 19.0f && z < 14.0f) return m.slab; // on a step
        if (const MaterialId v = sarcophagus({h.s, y - 2.0f, h.t}, true, 0.0f, q.seed, m); v != AIR) return v;
        for (const float a : {-1.0f, 1.0f})
            for (const float b : {-1.0f, 1.0f}) { // four candle stands
                const vec2 c(a * 16.5f, b * 11.5f);
                const vec2 r = vec2(h.t, h.s) - c;
                if (y >= 2.0f && y < 12.0f && glm::length(r) < (y < 3.0f || y > 11.0f ? 1.9f : 0.75f)) return m.bronze;
                if (const MaterialId v = candle({h.t, h.s}, y - 12.0f, c, 3.0f, w, m); v != AIR) return v;
            }
        return AIR;
    }
    case Use::Ossuary: {
        auto clad = [&](float along, float in) -> MaterialId { // bones stacked before the wall, rows of skulls; in = from the front
            const int band = static_cast<int>(y) % 10;
            const bool heads = band >= 5;
            if (in < 1.0f && !heads) return AIR;
            const float row = std::floor(y / 10.0f), u = along + (static_cast<int>(row) % 2 ? 2.5f : 0.0f);
            if (heads) {
                const i64 k = cell(u, 5.0f);
                if (dice(k, static_cast<i64>(row), 9, q.seed) < 0.05f) return in < 3.0f ? AIR : m.boneDark; // one fell out
                return skull(static_cast<int>(u - 5.0f * static_cast<float>(k)), band - 5, m);
            }
            return dice(cell(u, 2.0f), static_cast<i64>(y), 10, q.seed) < 0.35f ? m.boneDark : m.bone; // ends of long bones
        };
        const float tall = 25.0f;
        if (wall < 5.0f && y < tall) return clad(q.len - x < q.half - z ? h.s : h.t, 5.0f - wall);
        const vec2 c(x - 0.5f * q.len, z - 0.5f * q.half); // four pillars of bones
        const float e = std::max(std::abs(c.x), std::abs(c.y));
        if (e < 6.0f) return clad(std::abs(c.x) > std::abs(c.y) ? h.s : h.t, 6.0f - e);
        if (x < 6.0f && z < 6.0f) { // altar with candles, a skull on it
            if (y < 8.0f) return y >= 7.0f || std::max(x, z) < 5.0f ? m.slab : AIR;
            if (y < 13.0f && z < 2.5f && x < 2.5f) return h.t < -1.0f ? skull(static_cast<int>(h.s + 2.5f), static_cast<int>(y - 8.0f), m) : m.bone;
            for (int i = 0; i < 6; ++i) {
                const float a = static_cast<float>(i) * 1.047f + 0.5f;
                if (const MaterialId v = candle({h.t, h.s}, y - 8.0f, vec2(std::round(4.0f * std::cos(a)) + 0.5f, std::round(4.0f * std::sin(a)) + 0.5f), 1.0f + 4.0f * dice(i, 1, 11, q.seed), w, m); v != AIR) return v;
            }
        }
        return AIR;
    }
    case Use::Crypt: {
        const vec2 c(x - q.len / 3.0f, z - q.half / 3.0f); // columns
        const float r = glm::length(c), sq = std::max(std::abs(c.x), std::abs(c.y)), spring = 0.56f * q.height;
        if (y < 3.0f ? sq < 4.6f : y > spring - 5.0f ? sq < 3.4f + 0.55f * (y - spring + 5.0f) && y < spring + 4.0f : r < 3.3f) return y < 3.0f || y > spring - 5.0f ? m.slab : m.rock[2];
        const float far = q.len - h.t; // the altar stands at the end
        if (y < 2.0f && far < 24.0f && z < 14.0f) return m.slab;
        if (y < 4.0f && far < 20.0f && z < 11.0f) return m.slab;
        if (far > 7.0f && far < 16.0f && z < 9.0f && y < 13.0f) return y >= 12.0f || (z < 8.0f && far > 8.0f && far < 15.0f) ? (y < 12.0f && far > 14.0f && (z < 0.7f || (std::abs(y - 9.0f) < 0.7f && z < 2.7f)) ? m.bronze : m.slab) : AIR;
        if (y >= 13.0f && far > 7.0f && far < 16.0f)
            for (int i = 0; i < 8; ++i)
                if (const MaterialId v = candle({far, h.s}, y - 13.0f, {i % 2 ? 9.5f : 12.5f, -7.5f + 2.0f * static_cast<float>(i) + (i > 3 ? 1.0f : 0.0f)}, 2.0f + 3.0f * dice(i, 2, 12, q.seed), w, m); v != AIR) return v;
        { // the angel behind the altar
            const vec3 a(h.s, y - 2.0f, far - 3.5f);
            if (a.y >= 0.0f && a.y < 24.0f) {
                if (a.y < 3.0f ? std::max(std::abs(a.x), std::abs(a.z)) < 3.4f : a.y < 16.0f && glm::length(vec2(a.x, a.z)) < 2.9f - 0.07f * a.y) return m.statue;
                if (glm::length(a - vec3(0, 18.3f, 0.3f)) < 2.1f) return m.statue;
                const float wing = std::abs(a.x) - 1.5f;
                if (wing > 0.0f && wing < 5.5f && a.z < -0.6f && a.z > -2.2f && a.y > 7.0f + 0.5f * wing && a.y < 17.0f + 0.9f * wing) return m.statue;
            }
        }
        { // lamp that never went out, on a chain before the altar
            const vec3 l(h.t - (q.len - 27.0f), y - 19.0f, h.s);
            if (std::max({std::abs(l.x), std::abs(l.y), std::abs(l.z)}) < std::max(1.5f, 0.5f * w)) return m.glow;
            if (std::max(std::abs(l.x), std::abs(l.z)) < 2.5f && (std::abs(l.y + 2.0f) < 0.5f || std::abs(l.y - 2.0f) < 0.5f)) return m.bronze;
            if (l.y > 2.0f && std::max(std::abs(l.x), std::abs(l.z)) < std::max(0.6f, 0.5f * w)) return m.iron;
        }
        if (h.t < q.len * 0.3f && h.t > -q.len + 12.0f && z > 6.0f && z < q.half - 6.0f) { // benches
            const float b = std::fmod(h.t + 200.0f, 9.0f);
            const i64 k = cell(h.t + 200.0f, 9.0f);
            if (sq > 6.0f && dice(k, h.s > 0.0f, 13, q.seed) < 0.75f && ((b < 3.0f && y >= 3.0f && y < 4.0f) || (b < 3.0f && y < 3.0f && (z < 7.5f || z > q.half - 7.5f)))) return m.mark;
        }
        return AIR;
    }
    default: return AIR;
    }
}

// Dressed masonry: courses of 5, stones of 9, dark joints.
MaterialId masonry(float along, float y, u64 seed, const Mats& m) {
    const i64 row = cell(y, 5.0f);
    const float u = along + (row & 1 ? 4.5f : 0.0f);
    if (y - 5.0f * static_cast<float>(row) < 1.0f || u - 9.0f * std::floor(u / 9.0f) < 1.0f) return m.rock[1];
    return dice(cell(u, 9.0f), row, 20, seed) < 0.25f ? m.rock[2] : m.rock[0];
}
} // namespace

void WorldGenerator::loadCatacombs(const nlohmann::json& j) {
    const std::string kind = j.at("poi").get<std::string>();
    for (size_t t = 0; t < poiDefs_.size(); ++t)
        if (poiDefs_[t].kind == kind) catacombPoi_ = static_cast<int>(t);
    if (catacombPoi_ < 0) throw std::runtime_error("caves.json catacombs: unknown place " + kind);
    CatacombSettings& c = catacombs_;
    const float v = 1.0f / voxelSize_;
    c.chance = j.value("chance", 1.0f), c.label = j.value("label", "Katakomben");
    c.depth = vec2(j.at("depth")[0].get<float>(), j.at("depth")[1].get<float>()) * v;
    c.nodes = {j.at("nodes")[0].get<int>(), j.at("nodes")[1].get<int>()};
    const auto& names = j.at("materials");
    auto id = [&](const char* n) { return mats_.id(names.at(n).get<std::string>()); };
    c.materials = {id("bone"), id("boneDark"), id("socket"), id("slab"), id("mark"), id("cloth"), id("web"), id("dirt"), id("gravel"),
                   id("plaster"), id("paint"), id("wax"), id("glow"), id("iron"), id("bronze"), id("statue"), {}};
}

// What is at these points of the natural world, and how much rock lies above them.
void WorldGenerator::probeRock(const std::vector<dvec3>& pts, RockProbe& out, double raster) const {
    const size_t n = pts.size();
    std::vector<double> x(n), y(n), z(n);
    std::vector<float> ground(n);
    std::vector<BiomeId> top(n);
    std::vector<CaveSample> got(n);
    out.what.resize(n), out.cover.resize(n);
    dvec2 last(1e300);
    Composed c;
    thread_local std::unordered_map<u64, Composed> known;
    known.clear();
    for (size_t i = 0; i < n; ++i) {
        x[i] = pts[i].x, y[i] = pts[i].y, z[i] = pts[i].z;
        const dvec2 at = raster > 0.0 ? (glm::floor(dvec2(x[i], z[i]) / raster) + 0.5) * raster : dvec2(x[i], z[i]);
        if (at != last) {
            last = at;
            if (raster > 0.0) {
                const auto [it, fresh] = known.try_emplace(hash2(static_cast<i64>(at.x), static_cast<i64>(at.y), 0));
                if (fresh) it->second = compose(sampleRaw(at.x, at.y), at.x, at.y, false);
                c = it->second;
            } else
                c = compose(sampleRaw(at.x, at.y), at.x, at.y, false);
        }
        ground[i] = c.rawHeight, top[i] = static_cast<BiomeId>(c.biome);
        out.cover[i] = c.rawHeight - static_cast<float>(y[i]) - (std::max(c.water, seaLevel_) > c.rawHeight ? 90.0f : 0.0f);
    }
    sampleRockCaves(static_cast<int>(n), x.data(), y.data(), z.data(), ground.data(), top.data(), got.data());
    for (size_t i = 0; i < n; ++i) out.what[i] = got[i].state == CaveSample::ROCK ? 0 : got[i].state == CaveSample::AIR ? 1 : got[i].state == CaveSample::LIQUID ? 2 : 3;
}

Catacomb WorldGenerator::buildCatacomb(i64 cellX, i64 cellZ) const {
    Catacomb c;
    const Poi& place = poi(catacombPoi_, cellX, cellZ);
    if (!place.valid || place.members.empty()) return c;
    const Placement& chapel = place.members.front();
    Rng rng(hash3(chapel.anchor.x, chapel.anchor.y, chapel.anchor.z, static_cast<u64>(seed_) ^ 0x4341ull));
    if (!rng.chance(catacombs_.chance)) return c;
    if (!chasms_.sites().empty() && chasms_.rimDistance(static_cast<double>(chapel.anchor.x), static_cast<double>(chapel.anchor.z)) < 4000.0f) return c;
    c.origin = dvec3(chapel.anchor) + dvec3(0.5, 0.0, 0.5);
    c.in = std::array<vec2, 4>{vec2(0, 1), vec2(-1, 0), vec2(0, -1), vec2(1, 0)}[chapel.rotation & 3]; // the model's +z, the altar
    c.across = vec2(c.in.y, -c.in.x);
    c.seed = rng.next() >> 8;
    c.rock = rockMap_ ? rockTypeAt(c.origin.x, c.origin.z) : -1;

    RockProbe probe;
    std::vector<dvec3> pts;
    auto sound = [&](float cover) { // all of them in rock with enough of it above
        probeRock(pts, probe);
        for (size_t i = 0; i < pts.size(); ++i)
            if (probe.what[i] != 0 || probe.cover[i] < cover) return false;
        return true;
    };
    auto add = [&](vec3 p) { pts.push_back(c.world(p)); };
    auto run = [&](vec3 a, vec3 b, float half, float tall) { // points around a passage
        const float len = glm::length(b - a);
        const vec2 u = glm::normalize(flat(b) - flat(a)), v = side(u);
        const int n = std::max(static_cast<int>(len / 11.0f), 1);
        for (int i = 0; i <= n; ++i)
            for (const float s : {-half, half})
                for (const float h : {1.0f, 0.5f * tall, tall}) add(glm::mix(a, b, static_cast<float>(i) / static_cast<float>(n)) + at3(v * s, h));
    };
    auto box = [&](vec3 at, vec2 u, float len, float half, float tall) {
        for (const float t : {-1.0f, -0.33f, 0.33f, 1.0f})
            for (const float s : {-1.0f, 0.0f, 1.0f})
                for (const float h : {0.0f, 0.5f, 1.0f}) add(at + at3(u * (t * len) + side(u) * (s * half), h * tall));
    };

    // The way down: a flight across the nave before the altar, a landing outside its wall, a second flight that turns.
    const vec3 top(-19.0f, 0.0f, 37.0f);
    const float first = 50.0f; // drop of the first flight
    const vec3 foot = top + vec3(first * STEP_RUN / STEP_RISE, -first, 0.0f), landing = foot + vec3(14.0f, 0.0f, 0.0f);
    pts.clear();
    for (float t = 46.0f; t < 75.0f; t += 9.0f)
        for (const float s : {-9.0f, 9.0f}) add(top + vec3(t, -t * STEP_RISE / STEP_RUN + 23.0f, s)), add(top + vec3(t, -t * STEP_RISE / STEP_RUN - 6.0f, s));
    if (!sound(3.0f)) return c;

    struct Node {
        ivec2 at{0};
        std::vector<int> links;
        int far = 0, part = -1;
        Use use = Use::Plain;
    };
    std::vector<Node> nodes, best;
    vec2 forward(1, 0);
    vec3 base(0.0f), gate(0.0f), second(0.0f), end(0.0f);
    auto place3 = [&](const vec3& b, vec2 f, ivec2 n) { return b + at3(f * (GRID * static_cast<float>(n.x)) + side(f) * (GRID * static_cast<float>(n.y)), 0.0f); };
    const std::array<vec2, 3> ways = rng.chance(0.5f) ? std::array<vec2, 3>{vec2(0, 1), vec2(0, -1), vec2(1, 0)} : std::array<vec2, 3>{vec2(0, -1), vec2(0, 1), vec2(1, 0)};
    const int want = rng.rangeInt(catacombs_.nodes.x, catacombs_.nodes.y);
    for (int attempt = 0; attempt < 12 && static_cast<int>(best.size()) < want; ++attempt) {
        const vec2 f = ways[static_cast<size_t>(attempt % 3)];
        const float deep = STEP_RISE * std::round(rng.range(catacombs_.depth.x, catacombs_.depth.y) * (1.0f + 0.12f * static_cast<float>(attempt / 3)) / STEP_RISE), drop = deep - first;
        const vec3 s = landing + at3(f * 11.0f, 0.0f), e = s + at3(f * (drop * STEP_RUN / STEP_RISE), -drop), g = e + at3(f * 17.0f, 0.0f), b = g + at3(f * 62.0f, 0.0f);
        pts.clear();
        box(landing, f, 14.0f, 14.0f, 30.0f), run(s, e, 10.0f, 28.0f), box(g, f, 19.0f, 19.0f, 32.0f), run(g, b, 18.0f, 31.0f);
        if (!sound(9.0f)) continue;
        std::vector<Node> grown{{ivec2(0), {}, 0, -1, Use::Plain}};
        std::map<std::pair<int, int>, bool> asked;
        for (int tries = 0; tries < 90 && static_cast<int>(grown.size()) < want; ++tries) {
            const size_t from = std::min(static_cast<size_t>(rng.uniform() * static_cast<float>(grown.size())), grown.size() - 1);
            const ivec2 d = std::array<ivec2, 4>{ivec2(1, 0), ivec2(0, 1), ivec2(0, -1), ivec2(-1, 0)}[static_cast<size_t>(rng.rangeInt(0, 3))], to = grown[from].at + d;
            if (to.x < 0 || to.x > 5 || std::abs(to.y) > 3 || grown[from].links.size() >= 3) continue;
            if (std::any_of(grown.begin(), grown.end(), [&](const Node& n) { return n.at == to; })) continue;
            if (!asked.emplace(std::pair{to.x * 100 + to.y * 10 + d.x, d.y}, true).second) continue;
            pts.clear();
            run(place3(b, f, grown[from].at), place3(b, f, to), 18.0f, 31.0f);
            if (!sound(20.0f)) continue;
            grown[from].links.push_back(static_cast<int>(grown.size()));
            grown.push_back({to, {static_cast<int>(from)}, grown[from].far + 1, -1, Use::Plain});
        }
        if (grown.size() > best.size()) best = grown, forward = f, base = b, gate = g, second = s, end = e, c.depth = deep;
    }
    if (best.size() < 7) return c; // no room below this chapel
    nodes = std::move(best);

    auto push = [&](PT type, Use use, vec3 a, vec3 b, float half, float height) -> Part& {
        Part p;
        p.type = type, p.use = use, p.a = a, p.b = b, p.half = half, p.height = height, p.seed = rng.next() >> 8;
        p.len = glm::length(flat(b) - flat(a));
        if (p.len > 0.01f) p.u = (flat(b) - flat(a)) / p.len;
        c.parts.push_back(p);
        return c.parts.back();
    };
    auto room = [&](Use use, vec3 at, vec2 u, float len, float half, float height) {
        Part& p = push(PT::Room, use, at, at, half, height);
        p.len = len, p.u = u;
        return static_cast<int>(c.parts.size()) - 1;
    };
    auto spot = [&](const std::string& label, vec3 at, vec2 look) { c.spots.push_back({label, at, look}); };
    auto pos = [&](const Node& n) { return place3(base, forward, n.at); };

    push(PT::Stairs, Use::Entry, top, foot, 7.0f, 24.0f).endB = 4.0f;
    room(Use::Landing, landing, forward, 12.0f, 12.0f, 28.0f);
    {
        Part& p = push(PT::Stairs, Use::Plain, second, end, 7.0f, 25.0f);
        p.endA = 3.0f, p.endB = 4.0f;
    }
    room(Use::Gate, gate, forward, 16.0f, 16.0f, 30.0f);
    spot("Treppe im Kirchenschiff", top + vec3(-3.0f, 0.0f, 0.0f), {1, 0});
    spot("Gittertor", gate - at3(forward * 12.0f, 0.0f), forward);

    // Rooms at the dead ends, the great ones farthest from the gate. They need sound rock around them, else a smaller one.
    std::vector<int> ends;
    for (size_t i = 1; i < nodes.size(); ++i)
        if (nodes[i].links.size() == 1) ends.push_back(static_cast<int>(i));
    std::sort(ends.begin(), ends.end(), [&](int a, int b) { return nodes[static_cast<size_t>(a)].far != nodes[static_cast<size_t>(b)].far ? nodes[static_cast<size_t>(a)].far > nodes[static_cast<size_t>(b)].far : a < b; });
    struct Plan {
        Use use;
        float len, half, height;
        const char* label;
    };
    std::vector<Plan> great{{Use::Crypt, 42.0f, 33.0f, 42.0f, "Krypta"}, {Use::Ossuary, 34.0f, 30.0f, 32.0f, "Beinhaus"}, {Use::Founder, 26.0f, 23.0f, 34.0f, "Stiftergruft"}};
    for (const int i : ends) {
        Node& n = nodes[static_cast<size_t>(i)];
        const vec3 at = pos(n);
        const vec2 u = glm::normalize(flat(at) - flat(pos(nodes[static_cast<size_t>(n.links[0])])));
        for (size_t k = 0; k <= great.size(); ++k) {
            const Plan p = k < great.size() ? great[k] : Plan{Use::Tomb, 21.0f, 20.0f, 28.0f, "Grabkammer"};
            pts.clear();
            box(at, u, p.len + 5.0f, p.half + 5.0f, p.height + 5.0f);
            if (!sound(14.0f)) continue;
            n.use = p.use, n.part = room(p.use, at, u, p.len, p.half, p.height);
            spot(p.label, at - at3(u * (p.len - 6.0f), 0.0f), u);
            if (k < great.size()) great.erase(great.begin() + static_cast<std::ptrdiff_t>(k));
            break;
        }
    }
    // Galleries. Some neighbours without a room are joined to rings.
    auto gallery = [&](vec3 a, const Node* from, vec3 b, const Node* to) {
        const vec2 u = glm::normalize(flat(b) - flat(a));
        const float ra = from && from->part >= 0 ? c.parts[static_cast<size_t>(from->part)].len : 0.0f, rb = to && to->part >= 0 ? c.parts[static_cast<size_t>(to->part)].len : 0.0f;
        if (ra > 0.0f) a += at3(u * (ra - 6.0f), 0.0f); // through the wall and what is stacked before it
        if (rb > 0.0f) b -= at3(u * (rb - 6.0f), 0.0f);
        Part& p = push(PT::Gallery, Use::Plain, a, b, 7.0f, SPRING + 7.0f);
        p.endA = ra > 0.0f ? 0.0f : 7.0f, p.endB = rb > 0.0f ? 0.0f : 7.0f;
        const float lo = ra > 0.0f ? 11.0f : 19.0f, hi = p.len - (rb > 0.0f ? 11.0f : 19.0f), used = std::floor((hi - lo) / NICHE) * NICHE;
        if (used >= NICHE) p.niches = {0.5f * (lo + hi - used), 0.5f * (lo + hi + used) + 0.01f};
    };
    {
        gallery(gate + at3(forward * 10.0f, 0.0f), nullptr, pos(nodes[0]), &nodes[0]);
        Part& p = c.parts.back();
        p.endA = 0.0f, p.niches = {1.0f, -1.0f};
        const float lo = 14.0f, hi = p.len - 19.0f;
        if (hi - lo >= NICHE) p.niches = {0.5f * (lo + hi - NICHE), 0.5f * (lo + hi + NICHE) + 0.01f};
    }
    for (size_t i = 1; i < nodes.size(); ++i) {
        const Node &n = nodes[i], &from = nodes[static_cast<size_t>(n.links[0])];
        gallery(pos(from), &from, pos(n), &n);
        if (i % 4 == 1) spot("Grabgang", pos(from) + at3(c.parts.back().u * 14.0f, 0.0f), c.parts.back().u);
    }
    for (size_t i = 0; i < nodes.size(); ++i)
        for (size_t j = i + 1; j < nodes.size(); ++j) {
            const Node &a = nodes[i], &b = nodes[j];
            const ivec2 d = glm::abs(a.at - b.at);
            if (d.x + d.y != 1 || a.part >= 0 || b.part >= 0 || a.links.size() < 2 || b.links.size() < 2 || std::find(b.links.begin(), b.links.end(), static_cast<int>(i)) != b.links.end() || std::find(a.links.begin(), a.links.end(), static_cast<int>(j)) != a.links.end() || !rng.chance(0.5f)) continue;
            pts.clear();
            run(pos(a), pos(b), 18.0f, 31.0f);
            if (sound(20.0f)) gallery(pos(a), &a, pos(b), &b);
        }

    // Where the wall of a tomb is broken through towards the nearest natural cave.
    if (netSize_.x > 0.0) {
        struct Way {
            float len;
            vec3 a, b;
        };
        std::vector<Way> all;
        for (const int i : ends) {
            const Node& n = nodes[static_cast<size_t>(i)];
            if (n.use != Use::Plain && n.use != Use::Tomb) continue;
            const vec3 at = pos(n);
            const vec2 u = glm::normalize(flat(at) - flat(pos(nodes[static_cast<size_t>(n.links[0])])));
            const i64vec3 k(glm::floor(c.world(at) / netSize_));
            for (i64 z = -2; z <= 2; ++z)
                for (i64 y = -2; y <= 1; ++y)
                    for (i64 x = -2; x <= 2; ++x) {
                        const dvec3 w = netNode(k + i64vec3(x, y, z));
                        if (std::isnan(w.y)) continue;
                        const vec3 g = c.local(w);
                        const vec2 r = flat(g) - flat(at);
                        const float d = glm::length(r);
                        if (d < 70.0f || d > 1000.0f || std::abs(g.y - at.y) > 0.42f * d || glm::dot(r, u) < 0.3f * d) continue;
                        const vec3 a = at + at3(r * ((n.part >= 0 ? 17.0f : 4.0f) / d), 0.0f);
                        all.push_back({d, a, g});
                    }
        }
        std::sort(all.begin(), all.end(), [](const Way& a, const Way& b) { return a.len < b.len; });
        // One that leads on: from its end one can walk to the passages of the caves. Else a tunnel dug all the way to such a
        // passage, else a hole into some small cave.
        const auto dig = [&](const Way& w, bool whole, vec3& out) {
            const float len = glm::length(flat(w.b) - flat(w.a));
            const int n = static_cast<int>(len / 5.0f);
            pts.clear();
            for (int k = 0; k <= n; ++k)
                for (const float h : {3.0f, 16.0f}) add(glm::mix(w.a, w.b, static_cast<float>(k) / static_cast<float>(n)) + vec3(0, h, 0));
            probeRock(pts, probe);
            bool ok = true, through = false;
            float reach = len;
            for (int k = 0, open = 0; k <= n && ok && !through; ++k) {
                const size_t q = 2 * static_cast<size_t>(k);
                const vec3 at = glm::mix(w.a, w.b, static_cast<float>(k) / static_cast<float>(n)) + vec3(0, 10, 0);
                ok = probe.what[q] < 2 && probe.what[q + 1] < 2 && probe.cover[q + 1] > 20.0f;
                if (k * 5 > 40)
                    for (const Part& e : c.parts) ok = ok && hit(e, at).d < -16.0f;
                open = probe.what[q] == 1 && probe.what[q + 1] == 1 ? open + 1 : 0;
                if (whole && open > 0 && k < n - 6) return false;
                if (open >= 5 || (whole && k == n)) through = true, reach = static_cast<float>(whole ? k : k - 3) * 5.0f;
            }
            if (!ok || !through || reach > 450.0f) return false;
            // It comes out on the floor of the cave, not under its roof.
            out = glm::mix(w.a, w.b, (reach + 6.0f) / len);
            pts.clear();
            for (float d = -14.0f; d <= 90.0f; d += 2.0f) add(out - vec3(0, d, 0));
            probeRock(pts, probe);
            size_t k = 0;
            while (k < pts.size() && probe.what[k] != 1) ++k;
            while (k < pts.size() && probe.what[k] == 1) ++k;
            if (k >= pts.size() || probe.what[k] != 0) return false;
            out.y += 14.0f - 2.0f * static_cast<float>(k) + 1.0f;
            if (std::abs(out.y - w.a.y) > 0.55f * reach) return false;
            pts.clear();
            for (float x = 0.0f; x < 1.0f; x += 0.05f)
                for (const float h : {-6.0f, 3.0f, 22.0f}) add(glm::mix(w.a, out, x) + vec3(0, h, 0));
            probeRock(pts, probe);
            if (std::any_of(probe.what.begin(), probe.what.end(), [](u8 v) { return v > 1; })) return false;
            for (float x = 45.0f / reach; x < 1.0f && ok; x += 0.05f)
                for (const Part& e : c.parts) ok = ok && hit(e, glm::mix(w.a, out, x) + vec3(0, 10, 0)).d < -16.0f;
            return ok;
        };
        bool found = false;
        vec3 from(0.0f), out(0.0f);
        bool on = false; // it leads on
        for (int pass = 0; pass < 2 && !on; ++pass)
            for (size_t i = 0; i < std::min<size_t>(all.size(), 24) && !on; ++i) {
                vec3 at(0.0f);
                if (!dig(all[i], pass == 1, at)) continue;
                const CaveForm* link = nullptr;
                float e = 0.0f;
                i64vec3 owner(0);
                wayToNet(c.world(at), link, e, owner);
                on = link != nullptr;
                if (on || !found) found = true, from = all[i].a, out = at;
            }
        if (found) {
            Part& p = push(PT::Rough, Use::Plain, from, out, 7.5f, 23.0f);
            p.endA = 2.0f, p.endB = 4.0f;
            ++c.breakthroughs, c.doors.push_back(out);
            spot("Durchbruch", p.a - at3(p.u * 12.0f, 0.0f), p.u);
        }
    }

    vec3 lo = WAY_LO, hi = WAY_HI;
    for (Part& p : c.parts) {
        const bool level = std::abs(p.u.x) > 0.999f || std::abs(p.u.y) > 0.999f;
        const vec2 r = p.type == PT::Room ? glm::abs(p.u) * p.len + glm::abs(side(p.u)) * p.half : level ? glm::abs(p.u) * std::max(p.endA, p.endB) + glm::abs(side(p.u)) * p.half : vec2(p.half + 6.0f);
        p.lo = glm::min(p.a, p.b) - vec3(r.x, 0.0f, r.y) - MARGIN, p.hi = glm::max(p.a, p.b) + vec3(r.x, p.height + 2.0f, r.y) + MARGIN;
        lo = glm::min(lo, p.lo), hi = glm::max(hi, p.hi);
    }
    const dvec3 a = c.world(lo), b = c.world(hi);
    c.lo = glm::min(a, b), c.hi = glm::max(a, b);
    c.valid = true;
    return c;
}

const Catacomb& WorldGenerator::catacombOf(i64 cellX, i64 cellZ) const {
    const u64 key = hash3(cellX, 0x4341, cellZ, 0x4341ull);
    {
        std::lock_guard lock(mineMutex_);
        if (const auto it = catacombCache_.find(key); it != catacombCache_.end()) return *it->second;
    }
    auto made = std::make_unique<Catacomb>(buildCatacomb(cellX, cellZ));
    std::lock_guard lock(mineMutex_);
    return *catacombCache_.emplace(key, std::move(made)).first->second;
}

void WorldGenerator::catacombsNear(dvec3 lo, dvec3 hi, std::vector<const Catacomb*>& out) const {
    out.clear();
    if (catacombPoi_ < 0 || !land_) return;
    const double size = poiDefs_[catacombPoi_].cellSize, r = REACH + poiDefs_[catacombPoi_].reach;
    if (hi.x - lo.x > 40.0 * size) return; // maps of whole regions
    for (i64 cz = static_cast<i64>(std::floor((lo.z - r) / size)); cz <= static_cast<i64>(std::floor((hi.z + r) / size)); ++cz)
        for (i64 cx = static_cast<i64>(std::floor((lo.x - r) / size)); cx <= static_cast<i64>(std::floor((hi.x + r) / size)); ++cx) {
            if (!poiReaches(catacombPoi_, cx, cz, lo.x - REACH, lo.z - REACH, hi.x + REACH, hi.z + REACH)) continue;
            const Catacomb& c = catacombOf(cx, cz);
            if (c.valid && glm::all(glm::lessThanEqual(c.lo, hi)) && glm::all(glm::greaterThanEqual(c.hi, lo))) out.push_back(&c);
        }
}

void WorldGenerator::catacombsNear(dvec3 center, double radius, std::vector<CatacombInfo>& out) const {
    std::vector<const Catacomb*> found;
    catacombsNear(center - dvec3(radius, 1e6, radius), center + dvec3(radius, 1e6, radius), found);
    out.clear();
    for (const Catacomb* c : found) out.push_back({c->origin, catacombs_.label, c});
}

float WorldGenerator::catacombAir(const Catacomb& c, dvec3 p, const Catacomb::Part** part) const {
    const vec3 q = c.local(p);
    float best = -1e6f;
    for (const Part& e : c.parts) {
        if (glm::any(glm::lessThan(q, e.lo)) || glm::any(glm::greaterThan(q, e.hi))) continue;
        if (const float d = hit(e, q).d; d > best) {
            best = d;
            if (part) *part = &e;
        }
    }
    return best;
}

std::string WorldGenerator::catacombLabelAt(dvec3 p) const {
    std::vector<const Catacomb*> near;
    catacombsNear(p, p, near);
    for (const Catacomb* c : near) {
        const Part* e = nullptr;
        if (catacombAir(*c, p, &e) <= 0.0f || !e) continue;
        const char* what = "Grabgang";
        if (e->type == PT::Stairs) what = "Treppe";
        else if (e->type == PT::Rough) what = "Durchbruch";
        else if (e->type == PT::Room) what = std::array<const char*, 8>{"Kammer", "Treppe", "Treppenabsatz", "Gittertor", "Grabkammer", "Beinhaus", "Stiftergruft", "Krypta"}[static_cast<size_t>(e->use)];
        return std::string(what) + " (" + catacombs_.label + ")";
    }
    return {};
}

void WorldGenerator::sampleCatacombs(int count, const double* x, const double* y, const double* z, CaveSample* out) const {
    if (catacombPoi_ < 0 || count == 0) return;
    dvec3 lo(x[0], y[0], z[0]), hi = lo;
    for (int i = 1; i < count; ++i) lo = glm::min(lo, dvec3(x[i], y[i], z[i])), hi = glm::max(hi, dvec3(x[i], y[i], z[i]));
    std::vector<const Catacomb*> near;
    catacombsNear(lo, hi, near);
    for (const Catacomb* c : near)
        for (int i = 0; i < count; ++i) {
            const dvec3 p(x[i], y[i], z[i]);
            if (out[i].state == CaveSample::OPEN_AIR || out[i].state == CaveSample::OPEN_WATER || glm::any(glm::lessThan(p, c->lo)) || glm::any(glm::greaterThan(p, c->hi))) continue;
            const Part* e = nullptr;
            const float d = catacombAir(*c, p, &e);
            if (d > 0.0f) out[i].state = CaveSample::AIR;
            else if (d > -SHELL && e->type != PT::Rough) out[i].state = CaveSample::ROCK;
        }
}

void WorldGenerator::drawCatacombs(MaterialId* ws, int level, i64vec3 origin) const {
    constexpr int N = CHUNK_SIZE;
    const float w = static_cast<float>(1 << level), size = static_cast<float>(N) * w;
    thread_local std::vector<const Catacomb*> near;
    thread_local std::vector<const Part*> parts;
    catacombsNear(dvec3(origin), dvec3(origin) + dvec3(size), near);
    for (const Catacomb* cat : near) {
        const Catacomb& c = *cat;
        const vec3 e0 = c.local(dvec3(origin)), e1 = c.local(dvec3(origin) + dvec3(size)), lo = glm::min(e0, e1), hi = glm::max(e0, e1);
        parts.clear();
        for (const Part& p : c.parts)
            if (glm::all(glm::lessThan(p.lo, hi)) && glm::all(glm::greaterThan(p.hi, lo))) parts.push_back(&p);
        // The way through the portal is kept clear of ivy and fallen stones.
        if (level == 0 && glm::all(glm::lessThan(WAY_LO, hi)) && glm::all(glm::greaterThan(WAY_HI, lo)))
            for (int i = 0; i < CHUNK_VOLUME; ++i) {
                if (ws[i] == AIR) continue;
                const ivec3 q(i % N, i / N % N, i / (N * N));
                const vec3 p = c.local(dvec3(origin) + dvec3(q) + 0.5);
                if (glm::all(glm::greaterThan(p, WAY_LO)) && glm::all(glm::lessThan(p, WAY_HI))) ws[i] = AIR;
            }
        if (parts.empty()) continue;
        Mats m = catacombs_.materials;
        for (int i = 0; i < 3; ++i) m.rock[i] = c.rock >= 0 ? rocks_[static_cast<size_t>(c.rock)].stones[i] : i == 1 ? stoneDark_ : stone_;
        for (int z = 0; z < N; ++z)
            for (int y = 0; y < N; ++y)
                for (int x = 0; x < N; ++x) {
                    const vec3 p = c.local(dvec3(origin) + (dvec3(x, y, z) + 0.5) * static_cast<double>(w));
                    MaterialId& v = ws[voxelIndex(x, y, z)];
                    const Part *in = nullptr, *grave = nullptr;
                    Hit at;
                    int inside = 0;
                    MaterialId body = AIR, gate = AIR;
                    for (const Part* e : parts) {
                        if (glm::any(glm::lessThan(p, e->lo)) || glm::any(glm::greaterThan(p, e->hi))) continue;
                        const Hit h = hit(*e, p);
                        inside += h.d > 0.0f;
                        if (h.d > at.d) at = h, in = e;
                        if (e->use == Use::Gate && h.d > 0.0f) gate = fittings(*e, h, w, m); // stands where the next gallery begins
                        if (e->type == PT::Gallery && h.d <= 0.0f && !grave)
                            if (const Niche n = niche(*e, h, w, m); n.in) grave = e, body = n.v;
                    }
                    if (!in) continue;
                    const bool entry = in->use == Use::Entry;
                    if (entry && p.y >= 0.0f) { // in the nave: a kerb around the opening, the way to it is clear
                        const float over = in->a.x + OPENING;
                        const float ds = std::abs(at.s) - in->half, dt = p.x - over;
                        if (at.d > 0.0f && dt < 0.0f) v = AIR;
                        else if (p.y < 4.0f && at.t > -1.0f && ds < 2.5f && dt < 2.5f && (ds >= 0.0f || dt >= 0.0f)) v = p.y >= 3.0f ? m.slab : m.rock[0];
                        else if (p.y < 19.0f && at.t <= 0.0f && at.t > -5.0f && ds < 0.0f) v = AIR;
                        continue;
                    }
                    if (at.d > 0.0f) {
                        // Furniture stays clear of doors: where two parts meet there is none.
                        const MaterialId t = inside > 1 ? AIR : fittings(*in, at, w, m);
                        v = t != AIR ? t : gate;
                        continue;
                    }
                    if (grave) {
                        v = body;
                        continue;
                    }
                    const MaterialId was = v;
                    const bool open = was == AIR || mats_.isLiquid(was) || mats_.isPlant(was);
                    if (in->type == PT::Rough) { // broken out, only a trodden floor
                        if (at.y < 0.0f && at.y >= -std::max(2.0f, w) && at.t > 0.0f && at.t < in->len && std::abs(at.s) < in->half) v = open ? m.rock[1] : dice(x + origin.x, y + origin.y, z + origin.z, c.seed) < 0.3f ? m.gravel : m.dirt;
                        else if (open && at.d > -4.0f && (at.t < 25.0f || mats_.isLiquid(was))) v = m.rock[0];
                        continue;
                    }
                    const bool floor = at.y < 0.0f;
                    const bool built = in->type != PT::Gallery;
                    if (at.d > -std::max(floor ? 1.0f : built ? 3.0f : 1.6f, w)) {
                        const float r = dice(static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.y)), static_cast<i64>(std::floor(p.z)), c.seed);
                        if (floor && in->type == PT::Stairs) v = r < 0.12f ? m.rock[1] : m.slab;
                        else if (floor && built) { // flagstones, tombs of clerics among them
                            const vec2 g(at.t - 10.0f * std::floor(at.t / 10.0f), at.s - 7.0f * std::floor(at.s / 7.0f));
                            v = g.x < 1.0f || g.y < 1.0f ? m.rock[1] : dice(cell(at.t, 10.0f), cell(at.s, 7.0f), 30, c.seed) < 0.3f ? m.rock[2] : m.rock[0];
                        } else if (floor) v = valueNoise3(p * vec3(0.09f, 0.0f, 0.09f), c.seed + 2) + 0.6f * (r - 0.5f) > 0.2f ? m.gravel : m.dirt;
                        else if (!built) { // hewn: marks of the pick, an arch of dressed stone at the ends
                            const bool arch = at.t < 1.5f - in->endA || at.t > in->len + in->endB - 1.5f;
                            v = arch ? m.slab : valueNoise3(p * vec3(0.35f, 0.18f, 0.35f), c.seed + 3) > 0.35f ? m.rock[1] : r < 0.12f ? m.rock[2] : m.rock[0];
                        } else {
                            const float wall = std::abs(at.t) / std::max(in->len, 1.0f) > std::abs(at.s) / in->half ? at.s : at.t;
                            const bool vault = in->type == PT::Room && at.under <= 0.0f;
                            v = masonry(in->type == PT::Stairs ? at.t : wall, at.y + 100.0f, in->seed, m);
                            if (in->use == Use::Tomb || in->use == Use::Founder) { // painted plaster, much of it gone
                                if (valueNoise3(p * 0.09f, c.seed + 4) + 0.3f * valueNoise3(p * 0.3f, c.seed + 5) > -0.12f) {
                                    const float u = wall - 14.0f * std::floor(wall / 14.0f);
                                    const bool frame = !vault && ((at.y >= 5.0f && at.y < 6.0f) || (at.y >= 16.0f && at.y < 17.0f) || (u < 1.0f && at.y > 5.0f && at.y < 17.0f));
                                    const vec2 k(at.t - 7.0f * std::floor(at.t / 7.0f) - 3.5f, at.s - 7.0f * std::floor(at.s / 7.0f) - 3.5f);
                                    const bool star = vault && std::min(std::abs(k.x), std::abs(k.y)) < 0.6f && std::max(std::abs(k.x), std::abs(k.y)) < 1.6f;
                                    v = frame || star ? m.paint : m.plaster;
                                }
                            }
                        }
                        continue;
                    }
                    if (open && at.d > -SHELL && p.y < -3.0f) v = floor ? m.rock[1] : m.rock[0]; // no cave opens into it
                }
    }
}

} // namespace vox
