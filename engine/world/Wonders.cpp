// Wonders (D-H17): placement and the dwarven bridge. See Wonders.hpp. Part of WorldGenerator, the gorge itself is in
// CaveForms.cpp (canyon with `deck` > 0). Lengths in voxels.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vox {
namespace {
using Plan = BridgePlan;
constexpr MaterialId KEEP = 0xFFFF; // leave what is there

constexpr float ROAD = 26.0f, EDGE = 31.0f;      // half width between the parapets, with them
constexpr float RISE = 10.0f, SLAB = 12.0f;      // the deck swells towards the middle; thickness
constexpr float RING = 13.0f, DROP = 115.0f;     // thickness of the great arch, height from its feet to its crown
constexpr float COURT_HALF = 70.0f;              // half width of a forecourt
constexpr float HALL_HALF = 34.0f, TUNNEL_HALF = 20.0f;

float sq(float x) { return x * x; }
float pmod(float x, float m) { return x - m * std::floor(x / m); }
float capsule(vec3 q, vec3 a, vec3 b) {
    const vec3 d = b - a;
    return glm::length(q - a - d * std::clamp(glm::dot(q - a, d) / glm::dot(d, d), 0.0f, 1.0f));
}

// Big squared blocks in courses, each with a shade of its own.
MaterialId masonry(vec3 p, const WonderStyle& m, u64 seed) {
    const float course = std::floor(p.y / 8.0f), shift = pmod(course, 2.0f) * 9.0f;
    const u64 h = hash3(static_cast<i64>(std::floor((p.x + shift + 0.3f) / 18.0f)), static_cast<i64>(course), static_cast<i64>(std::floor((p.z + shift + 0.3f) / 18.0f)), seed);
    if (pmod(p.y, 8.0f) < 1.0f) return m.wallDark;
    return hashToFloat(h) < 0.24f ? m.wallDark : m.wall;
}

// A row of angular runes: x along the row, y up (0..10). True on a stroke.
bool rune(float x, float y, u64 seed) {
    const float cell = std::floor(x / 9.0f), u = std::floor(x - cell * 9.0f), v = std::floor(y);
    if (u > 5.0f || v < 0.0f || v > 8.0f) return false;
    const u64 h = hash3(static_cast<i64>(cell), 0, 0, seed);
    if (u < 1.0f) return true; // stave
    if (h & 1 && u > 4.0f && v < 9.0f && (h & 2 || v > 3.0f)) return true;
    if (h & 4 && v == 8.0f - u) return true;
    if (h & 8 && v == 3.0f + u * 0.5f) return true;
    if (h & 16 && v == u) return true;
    return h & 32 && v == 4.0f;
}

// Guardian: a dwarf in armour, hands on the haft of a grounded axe. q: x to the side, y up from the floor, z to the front.
MaterialId statue(vec3 q, const WonderStyle& m, bool headless, u64 seed) {
    const float ax = std::abs(q.x);
    if (q.y < 8.0f) return ax < (q.y < 3.0f || q.y >= 6.0f ? 19.0f : 17.0f) && std::abs(q.z) < (q.y < 3.0f || q.y >= 6.0f ? 17.0f : 15.0f) ? m.trim : KEEP;
    const vec3 p = q - vec3(0.0f, 8.0f, 0.0f);
    const float y = p.y;
    if (headless && y > 51.0f + 3.0f * valueNoise3(p * 0.2f, seed)) return KEEP;
    // Axe: haft in front of the body, the double blade on the ground.
    if (y > 1.0f && y < 48.0f && glm::length(vec2(p.x, p.z - 17.0f)) < 1.8f) return y > 45.0f ? m.gold : m.armour;
    if (std::abs(p.z - 17.0f) < 1.7f && ax < 13.0f - 0.05f * sq(y - 10.0f) && std::abs(y - 10.0f) < 3.0f + 0.5f * ax) return ax > 9.5f - 0.05f * sq(y - 10.0f) ? m.gold : m.metal;
    // Hands and arms.
    const vec3 a(ax, y, p.z);
    if (glm::length(a - vec3(2.5f, y > 38.5f ? 41.0f : 36.0f, 16.0f)) < 4.4f) return m.armour;
    if (capsule(a, {13.0f, 38.0f, 11.0f}, {4.5f, 38.0f, 15.0f}) < 4.4f) return pmod(ax, 4.0f) < 1.0f ? m.metal : m.armour;
    if (capsule(a, {20.0f, 48.0f, 1.0f}, {15.0f, 37.0f, 9.0f}) < 5.0f) return m.statue;
    const float pauldron = glm::length((a - vec3(18.5f, 50.0f, 0.0f)) * vec3(1.0f, 1.15f, 0.9f));
    if (pauldron < 9.0f) return y < 46.5f ? m.metal : m.armour;
    // Beard in plaits, over the breastplate.
    if (y > 32.0f && y < 61.0f && p.z > 0.0f && p.z < 13.5f - 0.02f * sq(ax) && ax < std::min(3.0f + (y - 32.0f) * 0.33f, 9.0f)) {
        if (y < 36.0f && y > 34.0f) return m.gold;
        if (p.z > 8.0f) return pmod(p.x + 1.5f, 5.0f) < 1.0f && p.z > 12.0f - 0.02f * sq(ax) ? KEEP : m.statue;
    }
    // Head: eyes under the rim of the helmet.
    if (y > 60.0f && y < 65.0f && p.z > 0.0f) {
        if (ax < 1.6f && p.z < 12.5f && y < 64.0f) return m.statue; // nose
        if (ax > 2.8f && ax < 5.2f && y > 62.0f && y < 64.0f && p.z > 7.0f && p.z < 9.4f) return m.rune;
    }
    const float dome = glm::length((p - vec3(0.0f, 63.0f, 1.0f)) * vec3(1.0f, 0.9f, 1.0f));
    if (y >= 64.0f && y < 67.0f && dome < 11.8f) return m.metal;
    if (y >= 67.0f && dome < 10.6f) return ax < 1.5f ? m.metal : m.armour;
    if (y >= 67.0f && ax < 1.5f && glm::length(vec2(y - 63.0f, p.z - 1.0f)) < 14.5f) return m.metal; // crest
    if (y > 53.0f && y < 65.0f && ax > 7.4f && ax < 10.0f && p.z > -7.0f && p.z < 5.5f) return m.armour;
    if (glm::length((p - vec3(0.0f, 60.0f, 1.0f)) / vec3(8.4f, 9.0f, 8.4f)) < 1.0f) return m.statue;
    // Body: breastplate, belt, skirt of plates, boots.
    if (y >= 33.0f && y < 55.0f && ax < 14.5f + 0.18f * (y - 33.0f) && std::abs(p.z) < 10.5f - 0.03f * sq(std::max(y - 46.0f, 0.0f))) return pmod(y, 7.0f) < 1.0f ? m.metal : m.armour;
    if (y >= 28.0f && y < 33.0f && ax < 15.5f && std::abs(p.z) < 11.5f) return ax < 4.0f && p.z > 0.0f ? m.gold : m.metal;
    if (y >= 11.0f && y < 28.0f && ax < 17.5f - 0.12f * (y - 11.0f) && std::abs(p.z) < 11.0f) return pmod(p.x + 2.5f, 5.0f) < 1.0f && std::abs(p.z) > 9.5f ? KEEP : pmod(y - 11.0f, 6.0f) < 1.0f ? m.metal : m.statue;
    if (y < 11.0f && ax > 2.0f && ax < 13.0f && p.z > -9.0f && p.z < (y < 6.0f ? 13.0f : 7.0f)) return y > 9.0f ? m.metal : m.armour;
    return KEEP;
}

float deckTop(float t, float gap) { return std::abs(t) < gap ? std::floor(RISE * (1.0f - sq(t / gap)) + 0.5f) : 0.0f; }
// Half width of the gate's opening: straight, then stepped inwards.
float gateHalf(float y) { return y < 0.0f || y >= 64.0f ? -1.0f : y < 40.0f ? 22.0f : 22.0f - 4.0f * (1.0f + std::floor((y - 40.0f) / 6.0f)); }
float courtTop(float s) { return std::abs(s) < COURT_HALF ? 62.0f + 46.0f * std::sqrt(1.0f - sq(s / COURT_HALF)) : 62.0f; }
float hallTop(float s) { return 54.0f - 0.9f * std::max(std::abs(s) - 14.0f, 0.0f); }

// Lamp of a post or pillar: a crystal in a bronze cage. `at` relative to the middle of its foot. Some have gone out.
MaterialId lamp(vec3 at, const WonderStyle& m, bool lit) {
    const float r = std::max(std::abs(at.x), std::abs(at.z));
    if (at.y < 0.0f || at.y >= 11.0f || r >= 4.0f) return KEEP;
    if (at.y < 1.0f || at.y >= 9.0f) return at.y < 10.0f || r < 2.0f ? m.metal : KEEP;
    if (std::abs(at.x) >= 3.0f && std::abs(at.z) >= 3.0f) return m.metal;
    if (r < 2.5f) return lit ? m.lamp : m.wallDark;
    return AIR;
}

MaterialId bridge(vec3 p, const Wonder& w, const WonderStyle& m) {
    const float t = p.x, s = p.z, as = std::abs(s), at = std::abs(t), top = deckTop(t, w.gap), feet = w.gap - 10.0f;
    if (w.bite > 0.0f && p.y > top - SLAB - 3.0f) { // a piece of the edge has fallen
        const float d = glm::length(vec2(t - w.biteAt, (s - w.biteSide * (EDGE + 2.0f)) * 1.1f)) + 5.0f * valueNoise3(p * 0.16f, w.seed + 1) + 2.0f * valueNoise3(p * 0.45f, w.seed + 2);
        if (d < w.bite) return p.y < top + 40.0f && as < EDGE + 3.0f ? AIR : KEEP;
    }
    if (p.y >= top) {
        const float h = p.y - top;
        if (as >= ROAD && as < EDGE) {
            const float along = pmod(t + 26.0f, 52.0f) - 26.0f;
            if (std::abs(along) < 5.0f) { // post with a lamp
                if (h < 17.0f) return h >= 14.0f ? m.trim : masonry(p, m, w.seed);
            } else if (h < 11.0f) {
                const bool open = h >= 3.0f && h < 8.0f && pmod(along, 9.0f) >= 4.5f;
                if (!open && !(valueNoise3(vec3(t * 0.07f, 0.0f, s > 0.0f ? 5.0f : 0.0f), w.seed + 3) > 0.62f && h > 2.0f + 5.0f * valueNoise3(p * 0.4f, w.seed + 4))) return h >= 8.0f ? m.trim : m.wall;
            }
        }
        const float post = std::floor((t + 26.0f) / 52.0f);
        if (const MaterialId l = lamp({t - post * 52.0f, h - 17.0f, as - 28.5f}, m, hashToFloat(hash3(static_cast<i64>(post), s > 0.0f, 3, w.seed)) < 0.8f); l != KEEP) return l;
        return as < EDGE + 1.0f && h < 34.0f ? AIR : KEEP; // nothing hangs or grows over the road
    }
    if (p.y >= top - SLAB) {
        if (as >= EDGE + (p.y >= top - 5.0f ? 3.0f : 0.0f)) return KEEP;
        if (p.y >= top - 1.0f) return as > 22.0f && as < 24.0f ? m.trim : hashToFloat(hash3(static_cast<i64>(std::floor(t / 11.0f)), static_cast<i64>(std::floor((s + 5.0f * pmod(std::floor(t / 11.0f), 2.0f)) / 13.0f)), 1, w.seed)) < 0.3f ? m.wallDark : m.paving;
        return p.y >= top - 5.0f ? m.trim : masonry(p, m, w.seed);
    }
    // Lanterns on the piers between the small arches: they show the great arch from below.
    if (at < feet && as >= 26.0f && as < 33.0f) {
        const vec3 q(pmod(t, 60.0f) - 30.0f, p.y - (top - SLAB - 18.0f), as - 29.5f);
        if (as < 28.0f && std::abs(q.x) < 1.5f && q.y >= 9.0f && q.y < 12.0f) return m.metal;
        if (const MaterialId l = lamp(q, m, hashToFloat(hash3(static_cast<i64>(std::floor(t / 60.0f)), s > 0.0f, 4, w.seed)) < 0.85f); l != KEEP && l != AIR) return l;
    }
    if (at < feet) {
        const float x = t / feet, root = std::sqrt(1.0f - x * x), under = RISE - SLAB - RING - DROP * (1.0f - root);
        const float thick = RING * std::min(1.0f / std::max(root, 0.2f), 3.0f); // square to the arch
        if (p.y < under) return KEEP;
        if (p.y < under + thick) { // ring of alternating wedges
            if (as >= 28.0f) return KEEP;
            const float wedge = 17.0f * std::asin(std::clamp(x, -1.0f, 1.0f)), nth = std::floor(wedge);
            // Glowing stones in every third wedge: they draw the arch into the dark.
            if (as >= 27.0f && pmod(nth, 3.0f) == 1.0f && std::abs(wedge - nth - 0.5f) < 0.25f && std::abs(p.y - under - 0.5f * thick) < 2.5f) return m.rune;
            return std::abs(t) < 6.0f ? m.trim : pmod(nth, 2.0f) < 1.0f ? m.wall : m.wallDark;
        }
        if (as >= 26.0f) return KEEP;
        // Smaller arches between the ring and the deck, open from side to side.
        const float u = pmod(t, 30.0f) - 15.0f, room = top - SLAB - 4.0f - (under + thick);
        const float roof = top - SLAB - 4.0f - (10.5f - std::sqrt(std::max(sq(10.5f) - u * u, 0.0f)));
        if (room > 12.0f && std::abs(u) < 10.5f && p.y < roof) return KEEP;
        return masonry(p, m, w.seed);
    }
    // Abutments, tapering into the rock below the feet of the arch.
    const float low = RISE - SLAB - RING - DROP;
    if (at < w.gap + 26.0f && as < 28.0f + 0.05f * -p.y && p.y > low - 40.0f && at > feet + std::max(low - p.y, 0.0f) * 0.7f) return masonry(p, m, w.seed);
    return KEEP;
}

// Forecourt and what lies behind it. t = distance from the edge of the gorge, `gate`: the side with the gate.
MaterialId court(vec3 p, float t, bool gate, const Wonder& w, const WonderStyle& m) {
    const float s = p.z, as = std::abs(s), y = p.y;
    const float back = Plan::COURT, inner = back + Plan::WALL;
    if (t < back) {
        const float top = courtTop(s);
        if (as >= COURT_HALF + 10.0f || y >= courtTop(as * COURT_HALF / (COURT_HALF + 10.0f)) + 10.0f || y < -SLAB) return KEEP;
        if (y < 0.0f) {
            if (y < -1.0f) return y >= -5.0f ? m.trim : masonry(p, m, w.seed);
            const float ring = std::max(std::abs(t - 36.0f), as); // squares within squares
            return pmod(ring, 16.0f) < 2.0f ? m.trim : hashToFloat(hash3(static_cast<i64>(std::floor(t / 12.0f)), static_cast<i64>(std::floor(s / 12.0f)), 2, w.seed)) < 0.3f ? m.wallDark : m.paving;
        }
        const bool rib = t < 5.0f || pmod(t, 22.0f) < 5.0f;
        if (as >= COURT_HALF - (rib ? 3.0f : 0.0f) || y >= top - (rib ? 4.0f : 0.0f)) return rib ? m.trim : masonry(p, m, w.seed);
        if (t < 1.0f && t >= -5.0f && as >= ROAD && as < COURT_HALF) { // parapet along the edge
            if (y < 11.0f) return y >= 8.0f ? m.trim : m.wall;
        }
        // Pylons at the head of the bridge.
        const vec3 q(t - 8.0f, y, as - 37.0f);
        const float half = 6.0f - 0.05f * y;
        if (std::max(std::abs(q.x), std::abs(q.z)) < (y < 5.0f ? 8.0f : half) && y < 40.0f) {
            if (q.x < -half + 1.0f && y > 8.0f && y < 36.0f && rune((y - 9.0f), q.z + 4.0f, w.seed + (s > 0.0f ? 11 : 12) + (gate ? 2 : 0))) return m.rune;
            return y < 5.0f || y >= 37.0f ? m.trim : m.wall;
        }
        if (const MaterialId l = lamp({q.x, y - 40.0f, q.z}, m, true); l != KEEP) return l;
        // Guardians before the wall, looking out over the gorge.
        const int which = (gate ? 2 : 0) + (s > 0.0f ? 1 : 0);
        if (const MaterialId v = statue({as - 47.0f, y, back - 22.0f - t}, m, (w.broken >> which) & 1, w.seed + 20 + which); v != KEEP) return v;
        // Bowls of glowing coals light them from below.
        const vec3 b(as - 47.0f, y, t - (back - 47.0f));
        if (const float rim = glm::length(vec2(b.x, b.z)); y < 15.0f && rim < 9.0f) {
            if (y < 9.0f && rim < (y < 2.0f ? 6.0f : 3.0f)) return m.trim;
            if (y >= 8.0f && rim < 5.0f + 0.6f * (y - 8.0f) + 0.5f) return y < 10.0f || rim >= 4.0f + 0.6f * (y - 8.0f) ? m.metal : y < 13.0f ? ((w.broken >> which) & 1 ? m.wallDark : m.lamp) : AIR;
        }
        // Frame of the gate, stepped forward.
        if (gate && t >= back - 5.0f) {
            const float half = gateHalf(y), wide = y < 40.0f ? 22.0f : half < 0.0f ? 0.0f : half;
            const float edge = y < 64.0f ? as - wide : std::max(y - 64.0f, as - 14.0f);
            if (as >= half && edge < 12.0f && y < 76.0f && as < 36.0f) {
                if (t >= back - 2.0f || edge < 3.0f || edge >= 9.5f) return edge < 3.0f || edge >= 9.5f ? m.trim : m.wall;
            }
            // Runes over the lintel.
            if (y >= 79.0f && y < 88.0f && as < 40.0f && t >= back - 1.0f && rune(s + 40.0f, y - 79.0f, w.seed + 15)) return m.rune;
        }
        return AIR;
    }
    const float half = gate ? HALL_HALF : TUNNEL_HALF, length = gate ? Plan::HALL : Plan::ROAD;
    if (t < inner) {
        if (as >= COURT_HALF + 10.0f || y < -SLAB || y >= 118.0f) return KEEP;
        if (y < 0.0f) return y >= -1.0f ? m.paving : masonry(p, m, w.seed);
        if (gate) {
            const float open = gateHalf(y);
            if (as < open) {
                // Two leaves of stone: one closed, one standing open into the hall.
                if (s < 0.0f && t >= back + 8.0f && t < back + 14.0f) {
                    const float e = std::min(open - as, std::min(as, y));
                    if (t < back + 9.0f && (e < 3.0f || pmod(y, 13.0f) < 2.0f)) return m.metal;
                    return t < back + 9.0f && glm::length(vec2(as - 11.0f, y - 20.0f)) < 3.5f && glm::length(vec2(as - 11.0f, y - 20.0f)) > 1.8f ? m.gold : m.trim;
                }
                return AIR;
            }
            return masonry(p, m, w.seed);
        }
        const float arch = as < 18.0f ? 22.0f + std::sqrt(sq(18.0f) - s * s) : 0.0f;
        if (y < arch) return AIR;
        return as < 23.0f && y < (as < 22.9f ? 22.0f + std::sqrt(sq(23.0f) - s * s) : 0.0f) ? m.trim : masonry(p, m, w.seed);
    }
    const float u = t - inner;
    if (u >= length) return KEEP;
    const float top = gate ? hallTop(s) : 24.0f + (as < half ? std::sqrt(sq(half) - s * s) * 0.75f : 0.0f);
    if (as >= half + 9.0f || y < -SLAB || y >= (gate ? 64.0f : 48.0f)) return KEEP;
    // Towards the end the road has crumbled into the cave.
    const float ruin = glm::smoothstep(length - 46.0f, length, u);
    const float n = valueNoise3(p * 0.09f, w.seed + 5) + 0.4f * valueNoise3(p * 0.3f, w.seed + 6);
    if (y < 0.0f) {
        if (y < -1.0f) return masonry(p, m, w.seed);
        if (n < 1.7f * ruin - 0.9f) return m.wallDark;
        return as > 14.0f && as < 16.0f ? m.trim : hashToFloat(hash3(static_cast<i64>(std::floor(u / 12.0f)), static_cast<i64>(std::floor(s / 14.0f)), 3, w.seed)) < 0.3f ? m.wallDark : m.paving;
    }
    if (as >= half || y >= top) return ruin > 0.0f && n < 1.8f * ruin - 1.0f ? (y >= 1.0f && (as < half + 5.0f && y < top + 5.0f) ? AIR : KEEP) : gate && std::abs(pmod(u, 44.0f) - 22.0f) < 4.0f ? m.trim : masonry(p, m, w.seed);
    if (gate) {
        // Swung leaf of the gate.
        if (s >= 23.0f && s < 28.0f && u >= -4.0f && u < 22.0f && y < 58.0f && u < 22.0f - 4.0f * std::max(0.0f, 1.0f + std::floor((y - 40.0f) / 6.0f))) return pmod(y, 13.0f) < 2.0f && s < 24.0f ? m.metal : m.trim;
        const float row = std::floor(u / 44.0f);
        const vec3 q(pmod(u, 44.0f) - 22.0f, y, as - 25.0f);
        const float r = std::max(std::abs(q.x), std::abs(q.z)), cap = hallTop(as) - y;
        const bool fallen = ruin > 0.35f && hashToFloat(hash3(static_cast<i64>(row), s > 0.0f, 7, w.seed)) < 0.6f && y > 14.0f + 8.0f * n;
        if (!fallen && r < (y < 5.0f || cap < 5.0f ? 7.0f : y < 7.0f || cap < 8.0f ? 6.0f : 5.0f)) {
            if (r > 4.0f && y >= 26.0f && y < 28.0f) return m.metal;
            return y < 5.0f || cap < 5.0f ? m.trim : m.wall;
        }
        // Rib from pillar to pillar.
        if (std::abs(q.x) < 4.0f && y >= top - 3.0f) return m.trim;
        if (const MaterialId l = lamp({q.x, y - 17.0f, as - 16.5f}, m, hashToFloat(hash3(static_cast<i64>(row), s > 0.0f, 8, w.seed)) < 0.7f); l != KEEP && u < length - 30.0f) return l;
        if (std::abs(q.x) < 1.5f && as >= 16.0f && as < 21.0f && y >= 15.0f && y < 17.0f && u < length - 30.0f) return m.metal; // its bracket
    }
    // Rubble.
    const float heap = 22.0f * ruin * (0.35f + n) * (1.0f - std::exp(-sq(s - 3.0f) / 220.0f));
    if (y < heap - 2.0f) return n > 0.2f ? m.wallDark : m.wall;
    return AIR;
}
} // namespace

namespace dwarf {
MaterialId masonry(vec3 p, const WonderStyle& m, u64 seed) { return vox::masonry(p, m, seed); }
bool rune(float x, float y, u64 seed) { return vox::rune(x, y, seed); }
MaterialId statue(vec3 q, const WonderStyle& m, bool headless, u64 seed) { return vox::statue(q, m, headless, seed); }
MaterialId lamp(vec3 at, const WonderStyle& m, bool lit) { return vox::lamp(at, m, lit); }
} // namespace dwarf

HandStyle loadHandStyle(const nlohmann::json& s, const MaterialRegistry& mats) {
    auto id = [&](const char* n) { return mats.id(s.at(n).get<std::string>()); };
    auto flower = [&](size_t i) { return mats.id(s.at("flowers").at(i).get<std::string>()); };
    return {id("stone"), id("dark"), id("vein"), id("nail"), id("moss"), id("ring"), id("rune"), id("paving"), id("soil"), id("turf"), id("water"), id("fern"), id("fernDark"),
            {flower(0), flower(1), flower(2)}, id("bark"), id("leaf"), id("leafLight"), id("leafDark"), id("fruit"), id("vine"), id("vineLeaf"), id("vineLeafLight"), id("light"), s.value("weight", 1.0f)};
}

void WorldGenerator::loadWonders(const nlohmann::json& j) {
    WonderSettings& w = wonders_;
    const float v = 1.0f / voxelSize_;
    w.cell = j.at("cellSize").get<double>() * v, w.chance = j.value("chance", 0.5f);
    const auto& b = j.at("bridge");
    w.label = b.value("label", "Zwergenbruecke"), w.damaged = b.value("damaged", w.damaged), w.sky = b.value("sky", w.sky);
    w.depth = vec2(b.at("depth")[0].get<float>(), b.at("depth")[1].get<float>()) * v;
    w.gap = vec2(b.at("gap")[0].get<float>(), b.at("gap")[1].get<float>()) * v * 0.5f;
    w.length = vec2(b.at("length")[0].get<float>(), b.at("length")[1].get<float>()) * v * 0.5f;
    w.deck = vec2(b.at("below")[0].get<float>(), b.at("below")[1].get<float>()) * v;
    for (const auto& s : b.at("styles")) {
        auto id = [&](const char* n) { return mats_.id(s.at(n).get<std::string>()); };
        w.styles.push_back({id("wall"), id("wallDark"), id("trim"), id("paving"), id("statue"), id("armour"), id("metal"), id("gold"), id("lamp"), id("rune"), s.value("weight", 1.0f)});
    }
    for (const auto& n : b.at("names")[0]) w.first.push_back(n.get<std::string>());
    for (const auto& n : b.at("names")[1]) w.second.push_back(n.get<std::string>());
    if (w.styles.empty() || w.first.empty() || w.second.empty()) throw std::runtime_error("caves.json wonders: styles or names missing");
    if (const auto it = j.find("rootHeart"); it != j.end()) { // D-H18
        const auto& h = *it;
        w.root.share = h.at("share").get<float>(), w.root.label = h.value("label", "Wurzelherz");
        w.root.depth = vec2(h.at("depth")[0].get<float>(), h.at("depth")[1].get<float>()) * v;
        w.root.radius = vec2(h.at("radius")[0].get<float>(), h.at("radius")[1].get<float>()) * v;
        for (const auto& s : h.at("styles")) {
            auto id = [&](const char* n) { return mats_.id(s.at(n).get<std::string>()); };
            w.root.styles.push_back({id("bark"), id("barkDark"), id("wood"), id("woodDark"), id("moss"), id("hair"), id("sap"), id("sapFall"), s.value("weight", 1.0f)});
        }
        for (const auto& n : h.at("names")[0]) w.root.first.push_back(n.get<std::string>());
        for (const auto& n : h.at("names")[1]) w.root.second.push_back(n.get<std::string>());
        if (w.root.styles.empty() || w.root.first.empty() || w.root.second.empty()) throw std::runtime_error("caves.json wonders.rootHeart: styles or names missing");
    }
    if (const auto it = j.find("mirrorLake"); it != j.end()) { // D-H19
        const auto& h = *it;
        auto range = [&](const char* n) { return vec2(h.at(n)[0].get<float>(), h.at(n)[1].get<float>()) * v; };
        w.lake.share = h.at("share").get<float>(), w.lake.label = h.value("label", "Spiegelsee");
        w.lake.depth = range("depth"), w.lake.radius = range("radius"), w.lake.height = range("height");
        for (const auto& s : h.at("styles")) {
            auto id = [&](const char* n) { return mats_.id(s.at(n).get<std::string>()); };
            w.lake.styles.push_back({id("water"), id("shore"), id("bed"), id("rock"), id("turf"), id("stone"), id("bark"), id("barkDark"), id("leaf"), id("leafDim"), id("petal"), s.value("weight", 1.0f)});
        }
        for (const auto& n : h.at("names")[0]) w.lake.first.push_back(n.get<std::string>());
        for (const auto& n : h.at("names")[1]) w.lake.second.push_back(n.get<std::string>());
        if (w.lake.styles.empty() || w.lake.first.empty() || w.lake.second.empty()) throw std::runtime_error("caves.json wonders.mirrorLake: styles or names missing");
    }
    if (const auto it = j.find("titanHand"); it != j.end()) { // D-H20
        const auto& h = *it;
        auto range = [&](const char* n) { return vec2(h.at(n)[0].get<float>(), h.at(n)[1].get<float>()) * v; };
        w.hand.share = h.at("share").get<float>(), w.hand.label = h.value("label", "Titanenhand");
        w.hand.depth = range("depth"), w.hand.radius = range("radius"), w.hand.height = range("height");
        for (const auto& s : h.at("styles")) w.hand.styles.push_back(loadHandStyle(s, mats_));
        for (const auto& n : h.at("names")[0]) w.hand.first.push_back(n.get<std::string>());
        for (const auto& n : h.at("names")[1]) w.hand.second.push_back(n.get<std::string>());
        if (w.hand.styles.empty() || w.hand.first.empty() || w.hand.second.empty()) throw std::runtime_error("caves.json wonders.titanHand: styles or names missing");
    }
    if (const auto it = j.find("forge"); it != j.end() && belt_.enabled) { // D-H33
        const auto& h = *it;
        auto range = [&](const char* n) { return vec2(h.at(n)[0].get<float>(), h.at(n)[1].get<float>()) * v; };
        w.forge.share = h.at("share").get<float>(), w.forge.label = h.value("label", "Zwergenschmiede"), w.forge.roof = h.at("roof").get<float>() * v;
        w.forge.radius = range("radius"), w.forge.height = range("height");
        for (const auto& s : h.at("styles")) w.forge.styles.push_back(loadForgeStyle(s, mats_));
        for (const auto& n : h.at("names")[0]) w.forge.first.push_back(n.get<std::string>());
        for (const auto& n : h.at("names")[1]) w.forge.second.push_back(n.get<std::string>());
        if (w.forge.styles.empty() || w.forge.first.empty() || w.forge.second.empty()) throw std::runtime_error("caves.json wonders.forge: styles or names missing");
    }
    if (w.cell < 4.0 * (std::max({w.length.y, w.root.radius.y, w.lake.radius.y, w.hand.radius.y, w.forge.radius.y}) + 500.0)) throw std::runtime_error("caves.json wonders: cellSize too small");
}

std::vector<std::pair<std::string, std::string>> WorldGenerator::wonderKinds() const {
    if (wonders_.cell <= 0.0) return {};
    std::vector<std::pair<std::string, std::string>> out{{"dwarf_bridge", wonders_.label}};
    if (wonders_.root.share > 0.0f) out.push_back({"root_heart", wonders_.root.label});
    if (wonders_.lake.share > 0.0f) out.push_back({"mirror_lake", wonders_.lake.label});
    if (wonders_.hand.share > 0.0f) out.push_back({"titan_hand", wonders_.hand.label});
    if (caveShrines_.cell > 0.0) out.push_back({"cave_shrine", caveShrines_.label});
    if (wonders_.forge.share > 0.0f) out.push_back({"dwarf_forge", wonders_.forge.label});
    return out;
}

// Sound, dry rock all around: enough of it above, one side of the lava belt, no lake, not beside the chasm or a cold window.
bool WorldGenerator::wonderGround(const Wonder& w, int& biome) const {
    if (chasms_.near(w.origin.x, w.origin.z, 6000.0)) return false;
    std::vector<const CaveForm*> windows;
    windowsNear(w.lo, w.hi, windows);
    const int side = beltSide(w.origin);
    if (!windows.empty() || side == 0) return false;
    CaveRegion cand[MAX_REGION_CANDIDATES];
    for (int i = 0; i < 75; ++i) {
        const dvec3 p = glm::mix(w.lo, w.hi, dvec3(i % 5, i / 25, i / 5 % 5) / dvec3(4.0, 2.0, 4.0));
        const Composed c = compose(sampleRaw(p.x, p.z), p.x, p.z, false);
        const float d = c.rawHeight - static_cast<float>(p.y);
        if (d < formRoof_ + 60.0f || beltSide(p) != side) return false;
        const CavePick k = cavePick(cand, regionCandidates(p, p, cand, MAX_REGION_CANDIDATES), p, nUgA_.point3D(p.x, p.y, p.z), nUgB_.point3D(p.x, p.y, p.z), nUgC_.point3D(p.x, p.y, p.z), d, c.biome);
        if (p.y <= k.liquidY) return false;
        if (i == 37) biome = k.biome;
    }
    return true;
}

// Root heart (D-H18) in a cell without a bridge. It lies below a wood if there is one.
std::unique_ptr<WorldGenerator::WonderSite> WorldGenerator::buildRootHeart(i64 cx, i64 cz) const {
    const auto& set = wonders_.root;
    Rng rng(hash3(cx, 0x38, cz, static_cast<u64>(seed_) ^ 0x3172ull));
    if (!rng.chance(set.share)) return nullptr;
    for (int attempt = 0; attempt < 20; ++attempt) {
        auto site = std::make_unique<WonderSite>();
        Wonder& w = site->wonder;
        CaveForm& f = site->form;
        w.kind = Wonder::Kind::RootHeart, w.seed = rng.next() >> 8;
        const dvec2 at = glm::floor((dvec2(static_cast<double>(cx), static_cast<double>(cz)) + dvec2(rng.range(0.25f, 0.75f), rng.range(0.25f, 0.75f))) * wonders_.cell);
        w.along = rng.chance(0.5f) ? vec2(1, 0) : vec2(0, 1);
        f.type = CaveForm::Type::RootHall, f.label = &set.label, f.wonder = true;
        f.a = std::floor(rng.range(set.radius.x, set.radius.y));
        w.heart = std::floor(rng.range(200.0f, 222.0f)), f.h = w.heart + std::floor(rng.range(185.0f, 215.0f));
        const float depth = rng.range(set.depth.x, set.depth.y);
        const Composed c = compose(sampleRaw(at.x, at.y), at.x, at.y, false);
        if (attempt < 14 && !surfaceBiome(c.biome).canopy) continue;
        w.origin = f.origin = dvec3(at.x, std::floor(c.rawHeight - depth), at.y);
        f.dir = w.along;
        for (float& k : f.k) k = rng.uniform();
        f.seed = rng.next() >> 8;
        const double end = f.a + 150.0;
        const dvec3 dir(w.along.x, 0.0, w.along.y);
        f.port = w.origin + dir * end + dvec3(0, 5, 0), f.to = w.origin - dir * end + dvec3(0, 5, 0);
        const double far = 1.12 * f.a;
        const dvec3 reach(w.along.x > 0 ? end + 60.0 : far, 0.0, w.along.x > 0 ? far : end + 60.0);
        w.lo = f.lo = w.origin - reach - dvec3(0, 45, 0), w.hi = f.hi = w.origin + reach + dvec3(0, f.h + 50.0f, 0);
        int biome = 0;
        if (!wonderGround(w, biome)) continue;
        float total = 0.0f;
        for (const RootStyle& s : set.styles) total += s.weight;
        float roll = rng.uniform() * total;
        for (size_t i = 0; i < set.styles.size(); ++i) {
            w.style = static_cast<int>(i);
            if ((roll -= set.styles[i].weight) < 0.0f) break;
        }
        auto part = [&](const std::vector<std::string>& v) { return v[std::min(static_cast<size_t>(rng.uniform() * static_cast<float>(v.size())), v.size() - 1)]; };
        const std::string a = part(set.first);
        w.label = set.label + " " + a + part(set.second);
        layRootHeart(w, f);
        w.form = &f;
        return site;
    }
    return nullptr;
}

// Mirror lake (D-H19) in a cell without a bridge and without a root heart.
std::unique_ptr<WorldGenerator::WonderSite> WorldGenerator::buildMirrorLake(i64 cx, i64 cz) const {
    const auto& set = wonders_.lake;
    Rng rng(hash3(cx, 0x39, cz, static_cast<u64>(seed_) ^ 0x3173ull));
    if (!rng.chance(set.share)) return nullptr;
    for (int attempt = 0; attempt < 20; ++attempt) {
        auto site = std::make_unique<WonderSite>();
        Wonder& w = site->wonder;
        CaveForm& f = site->form;
        w.kind = Wonder::Kind::MirrorLake, w.seed = rng.next() >> 8;
        const dvec2 at = glm::floor((dvec2(static_cast<double>(cx), static_cast<double>(cz)) + dvec2(rng.range(0.25f, 0.75f), rng.range(0.25f, 0.75f))) * wonders_.cell);
        w.along = rng.chance(0.5f) ? vec2(1, 0) : vec2(0, 1);
        f.type = CaveForm::Type::LakeHall, f.label = &set.label, f.wonder = true;
        f.a = std::floor(rng.range(set.radius.x, set.radius.y)), f.w = f.a - std::floor(rng.range(105.0f, 125.0f)), f.h = std::floor(rng.range(set.height.x, set.height.y));
        const float depth = rng.range(set.depth.x, set.depth.y);
        // The water lies on the raster of all levels.
        w.origin = f.origin = dvec3(at.x, 4.0 * std::floor((compose(sampleRaw(at.x, at.y), at.x, at.y, false).rawHeight - depth) / 4.0), at.y);
        f.dir = w.along;
        for (float& k : f.k) k = rng.uniform();
        f.seed = rng.next() >> 8;
        const double end = f.a + 150.0, far = 1.12 * f.a;
        const dvec3 dir(w.along.x, 0.0, w.along.y);
        f.port = w.origin + dir * end + dvec3(0, 5, 0), f.to = w.origin - dir * end + dvec3(0, 5, 0);
        const dvec3 reach(w.along.x > 0 ? end + 60.0 : far, 0.0, w.along.x > 0 ? far : end + 60.0);
        w.lo = f.lo = w.origin - reach - dvec3(0, MirrorPlan::DEEP + 32.0f, 0), w.hi = f.hi = w.origin + reach + dvec3(0, f.h + 50.0f, 0);
        int biome = 0;
        if (!wonderGround(w, biome) || (pools_.enabled && pools_.frozen[static_cast<size_t>(biome)] != 0)) continue; // open water only
        if (!(f.sky = pickSky(biome, rng))) continue; // its light is what the water shows
        float total = 0.0f;
        for (const LakeStyle& s : set.styles) total += s.weight;
        float roll = rng.uniform() * total;
        for (size_t i = 0; i < set.styles.size(); ++i) {
            w.style = static_cast<int>(i);
            if ((roll -= set.styles[i].weight) < 0.0f) break;
        }
        auto part = [&](const std::vector<std::string>& v) { return v[std::min(static_cast<size_t>(rng.uniform() * static_cast<float>(v.size())), v.size() - 1)]; };
        const std::string a = part(set.first);
        w.label = set.label + " " + a + part(set.second);
        w.form = &f;
        layMirrorLake(w, f);
        return site;
    }
    return nullptr;
}

// Titan's hand (D-H20) in a cell without any of the others.
std::unique_ptr<WorldGenerator::WonderSite> WorldGenerator::buildTitanHand(i64 cx, i64 cz) const {
    const auto& set = wonders_.hand;
    Rng rng(hash3(cx, 0x3A, cz, static_cast<u64>(seed_) ^ 0x3174ull));
    if (!rng.chance(set.share)) return nullptr;
    for (int attempt = 0; attempt < 40; ++attempt) {
        auto site = std::make_unique<WonderSite>();
        Wonder& w = site->wonder;
        CaveForm& f = site->form;
        w.kind = Wonder::Kind::TitanHand, w.seed = rng.next() >> 8;
        const dvec2 at = glm::floor((dvec2(static_cast<double>(cx), static_cast<double>(cz)) + dvec2(rng.range(0.25f, 0.75f), rng.range(0.25f, 0.75f))) * wonders_.cell);
        w.along = rng.chance(0.5f) ? vec2(1, 0) : vec2(0, 1);
        f.type = CaveForm::Type::RootHall, f.label = &set.label, f.wonder = true;
        f.a = std::floor(rng.range(set.radius.x, set.radius.y)), f.h = std::floor(rng.range(set.height.x, set.height.y));
        const float depth = rng.range(set.depth.x, set.depth.y);
        w.origin = f.origin = dvec3(at.x, 4.0 * std::floor((compose(sampleRaw(at.x, at.y), at.x, at.y, false).rawHeight - depth) / 4.0), at.y);
        f.dir = w.along;
        for (float& k : f.k) k = rng.uniform();
        f.seed = rng.next() >> 8;
        const double end = f.a + 150.0, far = 1.12 * f.a;
        const dvec3 dir(w.along.x, 0.0, w.along.y);
        f.port = w.origin + dir * end + dvec3(0, 5, 0), f.to = w.origin - dir * end + dvec3(0, 5, 0);
        const dvec3 reach(w.along.x > 0 ? end + 60.0 : far, 0.0, w.along.x > 0 ? far : end + 60.0);
        w.lo = f.lo = w.origin - reach - dvec3(0, 45, 0), w.hi = f.hi = w.origin + reach + dvec3(0, f.h + 50.0f, 0);
        int biome = 0;
        if (!wonderGround(w, biome) || (pools_.enabled && pools_.frozen[static_cast<size_t>(biome)] != 0)) continue; // no garden in the ice
        if (!(f.sky = pickSky(biome, rng))) continue; // light for the garden
        float total = 0.0f;
        for (const HandStyle& s : set.styles) total += s.weight;
        float roll = hashToFloat(hash3(cx, 0x3B, cz, static_cast<u64>(seed_))) * total;
        for (size_t i = 0; i < set.styles.size(); ++i) {
            w.style = static_cast<int>(i);
            if ((roll -= set.styles[i].weight) < 0.0f) break;
        }
        auto part = [&](const std::vector<std::string>& v) { return v[std::min(static_cast<size_t>(rng.uniform() * static_cast<float>(v.size())), v.size() - 1)]; };
        const std::string a = part(set.first);
        w.label = set.label + " " + a + part(set.second);
        w.form = &f;
        layTitanHand(w, f);
        return site;
    }
    return nullptr;
}

// Dwarven forge (D-H33): in the lava belt, one at most per cell, below whatever else the cell has. Its hall stays clear of the
// natural lakes of lava: it brings one of its own.
std::unique_ptr<WorldGenerator::WonderSite> WorldGenerator::buildForge(i64 cx, i64 cz) const {
    const auto& set = wonders_.forge;
    Rng rng(hash3(cx, 0x3C, cz, static_cast<u64>(seed_) ^ 0x3175ull));
    if (!rng.chance(set.share)) return nullptr;
    const Wonder* above = wonderOf(cx, cz);
    for (int attempt = 0; attempt < 40; ++attempt) {
        auto site = std::make_unique<WonderSite>();
        Wonder& w = site->wonder;
        CaveForm& f = site->form;
        w.kind = Wonder::Kind::Forge, w.seed = rng.next() >> 8;
        const dvec2 at = glm::floor((dvec2(static_cast<double>(cx), static_cast<double>(cz)) + dvec2(rng.range(0.25f, 0.75f), rng.range(0.25f, 0.75f))) * wonders_.cell);
        w.along = rng.chance(0.5f) ? vec2(1, 0) : vec2(0, 1);
        f.type = CaveForm::Type::ForgeHall, f.label = &set.label, f.wonder = true;
        f.a = std::floor(rng.range(set.radius.x, set.radius.y)), f.h = std::floor(rng.range(set.height.x, set.height.y));
        const vec2 belt = beltAt(at.x, at.y) / voxelSize_;
        const float depth = std::max(belt.x + rng.range(0.15f, 0.6f) * belt.y, set.roof + f.h);
        w.origin = f.origin = dvec3(at.x, 4.0 * std::floor((compose(sampleRaw(at.x, at.y), at.x, at.y, false).rawHeight - depth) / 4.0), at.y);
        f.dir = w.along;
        for (float& k : f.k) k = rng.uniform();
        f.seed = rng.next() >> 8;
        const double end = f.a + 150.0, far = 1.12 * f.a;
        const dvec3 dir(w.along.x, 0.0, w.along.y);
        f.port = w.origin + dir * end + dvec3(0, 5, 0), f.to = w.origin - dir * end + dvec3(0, 5, 0);
        const dvec3 reach(w.along.x > 0 ? end + 60.0 : far, 0.0, w.along.x > 0 ? far : end + 60.0);
        w.lo = f.lo = w.origin - reach - dvec3(0, ForgePlan::DEEP - ForgePlan::LEVEL + 20.0f, 0), w.hi = f.hi = w.origin + reach + dvec3(0, f.h + 50.0f, 0);
        if (above && above->lo.y < w.hi.y + 200.0) continue;
        int biome = 0;
        if (beltSide(w.origin) != -1 || !wonderGround(w, biome) || (pools_.enabled && pools_.frozen[static_cast<size_t>(biome)] != 0)) continue;
        float total = 0.0f;
        for (const ForgeStyle& s : set.styles) total += s.dwarf.weight;
        float roll = rng.uniform() * total;
        for (size_t i = 0; i < set.styles.size(); ++i) {
            w.style = static_cast<int>(i);
            if ((roll -= set.styles[i].dwarf.weight) < 0.0f) break;
        }
        auto part = [&](const std::vector<std::string>& v) { return v[std::min(static_cast<size_t>(rng.uniform() * static_cast<float>(v.size())), v.size() - 1)]; };
        const std::string a = part(set.first);
        w.label = set.label + " " + a + part(set.second);
        w.form = &f;
        layForge(w);
        return site;
    }
    return nullptr;
}

const Wonder* WorldGenerator::forgeOf(i64 cx, i64 cz) const {
    if (wonders_.forge.share <= 0.0f) return nullptr;
    const u64 key = hash3(cx, 0x3D, cz, 0x3171);
    {
        std::lock_guard lock(wonderMutex_);
        if (auto it = wonderCache_.find(key); it != wonderCache_.end()) return it->second ? &it->second->wonder : nullptr;
    }
    auto site = buildForge(cx, cz);
    std::lock_guard lock(wonderMutex_);
    const auto& kept = wonderCache_.emplace(key, std::move(site)).first->second;
    return kept ? &kept->wonder : nullptr;
}

// The wonder of a cell, null = none. Asks for nothing that asks for forms: those make room for it.
const Wonder* WorldGenerator::wonderOf(i64 cx, i64 cz) const {
    const u64 key = hash3(cx, 0x36, cz, 0x3171);
    {
        std::lock_guard lock(wonderMutex_);
        if (auto it = wonderCache_.find(key); it != wonderCache_.end()) return it->second ? &it->second->wonder : nullptr;
    }
    auto build = [&]() -> std::unique_ptr<WonderSite> {
        if (auto shrine = shrineHallOf(cx, cz)) return shrine; // D-H32
        Rng rng(hash3(cx, 0x37, cz, static_cast<u64>(seed_) ^ 0x3170ull));
        if (!rng.chance(wonders_.chance)) {
            auto heart = buildRootHeart(cx, cz);
            if (heart) return heart;
            auto lake = buildMirrorLake(cx, cz);
            return lake ? std::move(lake) : buildTitanHand(cx, cz);
        }
        for (int attempt = 0; attempt < 14; ++attempt) {
            auto site = std::make_unique<WonderSite>();
            Wonder& w = site->wonder;
            CaveForm& f = site->form;
            w.seed = rng.next() >> 8;
            const dvec2 at = glm::floor((dvec2(static_cast<double>(cx), static_cast<double>(cz)) + dvec2(rng.range(0.25f, 0.75f), rng.range(0.25f, 0.75f))) * wonders_.cell);
            w.gap = std::floor(rng.range(wonders_.gap.x, wonders_.gap.y));
            const int turn = static_cast<int>(rng.uniform() * 3.999f);
            w.along = turn == 0 ? vec2(1, 0) : turn == 1 ? vec2(-1, 0) : turn == 2 ? vec2(0, 1) : vec2(0, -1);
            const float deck = std::floor(rng.range(wonders_.deck.x, wonders_.deck.y)), length = rng.range(wonders_.length.x, wonders_.length.y);
            const float depth = rng.range(wonders_.depth.x, wonders_.depth.y);
            const float ground = compose(sampleRaw(at.x, at.y), at.x, at.y, false).rawHeight;
            w.origin = dvec3(at.x, std::floor(ground - depth), at.y);
            // Gorge: its long axis (form x) is the z of the bridge's frame.
            f.type = CaveForm::Type::Canyon;
            f.label = &wonders_.label;
            f.origin = w.origin - dvec3(0.0, deck, 0.0);
            f.a = length, f.w = w.gap, f.deck = deck, f.h = deck + rng.range(200.0f, 260.0f);
            f.dir = {-w.along.y, w.along.x}; // formAt: z across = (-dir.y, dir.x) = -along
            for (float& k : f.k) k = rng.uniform();
            f.seed = rng.next() >> 8;
            const float ends = w.gap + Plan::COURT + Plan::WALL + Plan::ROOM;
            f.port = w.origin + dvec3(w.along.x, 0.0, w.along.y) * static_cast<double>(ends + Plan::HALL) + dvec3(0.0, 5.0, 0.0);
            f.to = w.origin - dvec3(w.along.x, 0.0, w.along.y) * static_cast<double>(ends + Plan::ROAD) + dvec3(0.0, 5.0, 0.0);
            const double across = ends + Plan::HALL + 60.0, far = length + 30.0;
            const dvec3 reach(std::abs(w.along.x) * across + std::abs(w.along.y) * far, 0.0, std::abs(w.along.y) * across + std::abs(w.along.x) * far);
            w.lo = f.lo = f.origin - reach - dvec3(0.0, 60.0, 0.0);
            w.hi = f.hi = f.origin + reach + dvec3(0.0, f.h + 30.0, 0.0);
            f.wonder = true;
            // Sound, dry ground: rock above, one side of the lava belt, no lake, not beside the chasm or a cold window.
            if (chasms_.near(w.origin.x, w.origin.z, 6000.0)) continue;
            std::vector<const CaveForm*> windows;
            windowsNear(w.lo, w.hi, windows);
            if (!windows.empty()) continue;
            const int side = beltSide(w.origin);
            bool ok = side != 0;
            int biome = 0;
            CaveRegion cand[MAX_REGION_CANDIDATES];
            for (int i = 0; i < 75 && ok; ++i) {
                const dvec3 p = glm::mix(w.lo, w.hi, dvec3(i % 5, i / 25, i / 5 % 5) / dvec3(4.0, 2.0, 4.0));
                const Composed c = compose(sampleRaw(p.x, p.z), p.x, p.z, false);
                const float d = c.rawHeight - static_cast<float>(p.y);
                if (d < formRoof_ + 60.0f || beltSide(p) != side) { ok = false; break; }
                const CavePick k = cavePick(cand, regionCandidates(p, p, cand, MAX_REGION_CANDIDATES), p, nUgA_.point3D(p.x, p.y, p.z), nUgB_.point3D(p.x, p.y, p.z), nUgC_.point3D(p.x, p.y, p.z), d, c.biome);
                ok = p.y > k.liquidY;
                if (i == 37) biome = k.biome;
                if (i == 37 && pools_.enabled && ok) { // river, by the rules of the other canyons (D-H14)
                    const RegionColumn col = regionColumn(static_cast<i64>(std::floor(p.x / regionSize_.x)), static_cast<i64>(std::floor(p.z / regionSize_.z)));
                    const bool high = !belt_.enabled || f.origin.y > col.beltTop + 0.5 * pools_.aboveBelt;
                    f.stream = high && !col.dry && !(col.climate & 0x80) && pools_.frozen[static_cast<size_t>(k.biome)] == 0 && hashToFloat(hashCombine(w.seed, 0x71E4)) < 0.8f;
                }
            }
            if (!ok) continue;
            Rng skyRng(hashCombine(w.seed, 0x5C1E)); // numbers of its own: name and state do not depend on it
            if (skyRng.chance(wonders_.sky)) f.sky = pickSky(biome, skyRng); // dwarves build where there is light to see it
            float total = 0.0f;
            for (const WonderStyle& s : wonders_.styles) total += s.weight;
            float roll = rng.uniform() * total;
            for (size_t i = 0; i < wonders_.styles.size(); ++i) {
                w.style = static_cast<int>(i);
                if ((roll -= wonders_.styles[i].weight) < 0.0f) break;
            }
            if (rng.chance(wonders_.damaged)) {
                w.bite = rng.range(19.0f, 27.0f), w.biteAt = rng.range(-0.6f, 0.6f) * w.gap, w.biteSide = rng.chance(0.5f) ? 1.0f : -1.0f;
                w.broken = 1u << static_cast<int>(rng.uniform() * 3.999f);
            }
            auto part = [&](const std::vector<std::string>& v) { return v[std::min(static_cast<size_t>(rng.uniform() * static_cast<float>(v.size())), v.size() - 1)]; };
            const std::string a = part(wonders_.first);
            w.label = wonders_.label + " " + a + part(wonders_.second);
            w.form = &f;
            return site;
        }
        return nullptr;
    };
    auto site = build();
    std::lock_guard lock(wonderMutex_);
    const auto& kept = wonderCache_.emplace(key, std::move(site)).first->second;
    return kept ? &kept->wonder : nullptr;
}

void WorldGenerator::wondersNear(dvec3 lo, dvec3 hi, std::vector<const Wonder*>& out) const {
    out.clear();
    if (wonders_.cell <= 0.0) return;
    // A wonder keeps to its own cell: its middle lies in the inner half, see loadWonders.
    for (i64 cz = static_cast<i64>(std::floor(lo.z / wonders_.cell)); cz <= static_cast<i64>(std::floor(hi.z / wonders_.cell)); ++cz)
        for (i64 cx = static_cast<i64>(std::floor(lo.x / wonders_.cell)); cx <= static_cast<i64>(std::floor(hi.x / wonders_.cell)); ++cx)
            for (const Wonder* w : {wonderOf(cx, cz), forgeOf(cx, cz)}) if (w && glm::all(glm::lessThanEqual(w->lo, hi)) && glm::all(glm::greaterThanEqual(w->hi, lo))) out.push_back(w);
}

void WorldGenerator::wondersNear(dvec3 center, double radius, std::vector<WonderInfo>& out) const {
    std::vector<const Wonder*> found;
    wondersNear(center - dvec3(radius, 1e7, radius), center + dvec3(radius, 1e7, radius), found);
    for (const Wonder* w : found) { // halls: in the passage, where the hall opens
        const double back = w->kind == Wonder::Kind::Bridge ? w->gap + 26.0f : w->form->a + 6.0f;
        out.push_back({w->origin, w->origin - dvec3(w->along.x, 0.0, w->along.y) * back + dvec3(0.0, w->kind == Wonder::Kind::Bridge ? 0.0 : 6.0, 0.0), w->label, w});
    }
}

std::string WorldGenerator::wonderLabelAt(dvec3 p) const {
    std::vector<const Wonder*> near;
    wondersNear(p, p, near);
    for (const Wonder* w : near) {
        const vec3 q = w->local(p);
        if (w->kind != Wonder::Kind::Bridge) { // all the halls have the same outline
            if (rootHeartInside(*w, q)) return w->label;
            continue;
        }
        const float t = std::abs(q.x) - w->gap, s = std::abs(q.z);
        const float end = Plan::COURT + Plan::WALL + (q.x > 0.0f ? Plan::HALL : Plan::ROAD);
        if (q.y > -160.0f && q.y < 120.0f && (t < 0.0f ? s < 60.0f : t < Plan::COURT + Plan::WALL ? s < 82.0f : t < end && s < 45.0f)) return w->label;
    }
    return {};
}

void WorldGenerator::drawWonders(MaterialId* ws, int level, i64vec3 origin) const {
    constexpr int N = CHUNK_SIZE;
    const float step = static_cast<float>(1 << level), size = N * step;
    thread_local std::vector<const Wonder*> near;
    wondersNear(dvec3(origin), dvec3(origin) + dvec3(size), near);
    for (const Wonder* w : near) {
        if (w->kind == Wonder::Kind::RootHeart) {
            drawRootHeart(ws, level, origin, *w, wonders_.root.styles[static_cast<size_t>(w->style)], mats_);
            continue;
        }
        if (w->kind == Wonder::Kind::MirrorLake) {
            drawMirrorLake(ws, level, origin, *w, wonders_.lake.styles[static_cast<size_t>(w->style)], mats_);
            continue;
        }
        if (w->kind == Wonder::Kind::TitanHand) {
            drawTitanHand(ws, level, origin, *w, wonders_.hand.styles[static_cast<size_t>(w->style)], mats_);
            continue;
        }
        if (w->kind == Wonder::Kind::Forge) {
            drawForge(ws, level, origin, *w, wonders_.forge.styles[static_cast<size_t>(w->style)], mats_);
            continue;
        }
        if (w->kind == Wonder::Kind::Shrine) {
            drawShrineHall(ws, level, origin, *w, caveShrines_.styles[static_cast<size_t>(w->style)], mats_);
            const i64vec3 originL = floorDiv(origin, static_cast<i64>(1) << level);
            for (const Wonder::Stamp& s : w->stamps) {
                Placement p;
                p.structure = s.structure, p.variant = s.variant, p.rotation = s.rotation, p.anchor = s.anchor;
                stamp(ws, level, originL, p);
            }
            continue;
        }
        const WonderStyle& m = wonders_.styles[static_cast<size_t>(w->style)];
        // Part of the chunk in the frame of the bridge (turned by a multiple of 90 degrees).
        const vec3 a = w->local(dvec3(origin)), b = w->local(dvec3(origin) + dvec3(size)), lo = glm::min(a, b), hi = glm::max(a, b);
        const float end = w->gap + Plan::COURT + Plan::WALL;
        if (hi.x < -end - Plan::ROAD || lo.x > end + Plan::HALL || hi.y < -170.0f || lo.y > 120.0f || hi.z < -82.0f || lo.z > 82.0f) continue;
        for (int z = 0; z < N; ++z)
            for (int y = 0; y < N; ++y)
                for (int x = 0; x < N; ++x) {
                    const vec3 p = w->local(dvec3(origin) + (dvec3(x, y, z) + 0.5) * static_cast<double>(step));
                    if (std::abs(p.z) > 82.0f || p.y > 120.0f || p.y < -170.0f) continue;
                    const float t = std::abs(p.x) - w->gap;
                    MaterialId v = KEEP;
                    if (t < 0.0f || p.y < -SLAB) v = bridge(p, *w, m);
                    if (v == KEEP && t >= -6.0f) {
                        v = court(p, t, p.x > 0.0f, *w, m);
                        if (v == AIR && t < 0.0f) v = KEEP;
                    }
                    if (v != KEEP) ws[voxelIndex(x, y, z)] = v;
                }
    }
}

} // namespace vox
