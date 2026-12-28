// Dwarven forge at a lava lake (D-H33), a wonder in the lava belt: a face as high as a house is hewn into the back wall, lava
// pours from its mouth and runs in channels under six hearths and around the great anvil into the lake, where cranes stand on
// the quay. See Wonders.hpp; the hall with its basin is CaveForm::Type::ForgeHall. Lengths in voxels, frame: x along the road
// between the two passages, y up from the pavement, z from the face (-) to the lake (+).
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {
namespace {
constexpr MaterialId KEEP = 0xFFFF;
constexpr float LEVEL = ForgePlan::LEVEL;
constexpr float QUAY = 110.0f, FRONT = 372.0f;             // edge of the pavement at the lake; wall the face is hewn into
constexpr float DAIS = 62.0f, RING = 81.0f, CANAL = 7.0f;  // platform of the great anvil, channel around it, half width
constexpr float ROW = -210.0f, ROW_END = 300.0f;           // channel under the hearths
constexpr float HEARTH[3] = {120.0f, 200.0f, 280.0f};
constexpr float ROAD = 29.0f;
constexpr float PILLAR_X = 230.0f, PILLAR_Z = 80.0f, CRANE_X = 130.0f, CRANE_Z = 118.0f;
constexpr float FLOW = -4.0f, CANAL_BED = -10.0f;          // surface and bottom of the lava in the channels

float sq(float x) { return x * x; }
float len(float x, float y) { return std::sqrt(x * x + y * y); }
float pmod(float x, float m) { return x - m * std::floor(x / m); }
i64 cellOf(float x, float size) { return static_cast<i64>(std::floor(x / size)); }
float chance(i64 a, i64 b, i64 c, u64 seed) { return hashToFloat(hash3(a, b, c, seed)); }
float capsule(vec3 q, vec3 a, vec3 b) {
    const vec3 d = b - a;
    return glm::length(q - a - d * std::clamp(glm::dot(q - a, d) / glm::dot(d, d), 0.0f, 1.0f));
}
bool in(vec3 q, vec3 lo, vec3 hi) { return q.x >= lo.x && q.x < hi.x && q.y >= lo.y && q.y < hi.y && q.z >= lo.z && q.z < hi.z; }

float quayAt(float x) { return std::abs(std::abs(x) - CRANE_X) < 30.0f ? QUAY + 28.0f : std::abs(x) < 34.0f ? QUAY + 18.0f : QUAY; }

// Links of a chain hanging along y; r = half width of a link.
bool chain(float x, float y, float z, float r, float step) {
    if (step > 1.0f) return std::max(std::abs(x), std::abs(z)) < std::max(0.4f * r, 0.5f * step);
    const float period = 5.0f * r;
    float v = pmod(y, period);
    const bool turned = v >= 0.5f * period;
    if (turned) v -= 0.5f * period, std::swap(x, z);
    const float bar = 0.4f * r, l = 0.33f * period; // each link reaches into the next one
    const float d = std::max(std::abs(x) / r, std::abs(v - 0.25f * period) / l);
    return std::abs(z) < std::max(bar, 0.6f) && d < 1.0f && (std::abs(x) > r - 2.0f * bar || std::abs(v - 0.25f * period) > l - 2.0f * bar);
}

// Distance to the channels, < 0 inside.
float channel(float x, float z) {
    float c = std::abs(len(x, z) - RING) - CANAL;
    c = std::min(c, len(x, z + FRONT - 44.0f) - 44.0f);
    if (z < -RING) c = std::min(c, std::max(std::abs(x) - CANAL, -z - FRONT + 40.0f));
    if (z > RING) c = std::min(c, std::abs(x) - CANAL);
    return std::min(c, std::max(std::abs(z - ROW) - 6.0f, std::abs(x) - ROW_END));
}
// Slabs over the channels: > 0 = how far inside the slab.
float slabOver(float x, float z) {
    const float ax = std::abs(x);
    float b = std::min(ROAD - std::abs(z), std::min(ax - 66.0f, 98.0f - ax));                      // the road
    b = std::max(b, std::min(16.0f - ax, 11.0f - std::abs(z - 101.0f)));                           // along the quay
    b = std::max(b, std::min(16.0f - ax, 13.0f - std::abs(z + 128.0f)));                           // in front of the hearths
    b = std::max(b, std::min(16.0f - ax, 11.0f - std::abs(z + 258.0f)));                           // before the face
    return std::max(b, std::min(13.0f - std::abs(ax - 48.0f), 15.0f - std::abs(z - ROW)));         // to it, beside the great channel
}

// The face: how far it stands out of the wall. `part` = what it is made of there.
enum class Part : u8 { Wall, Skin, Beard, Helmet, Band, Eye, Dark };
float face(float x, float y, Part& part, u64 seed) {
    const float u = std::abs(x);
    part = Part::Wall;
    float d = 0.0f;
    // Pilasters and a frame of runes beside it.
    if (u > 136.0f && u < 160.0f) d = u > 139.0f && u < 157.0f ? 9.0f : 6.0f;
    if (y > 150.0f) { // helmet
        const float e = 1.0f - sq(u / 92.0f) - sq((y - 150.0f) / 96.0f);
        if (e > 0.0f && 46.0f * std::sqrt(e) > d) d = 46.0f * std::sqrt(e) + (u < 7.0f ? 9.0f : 0.0f), part = u < 7.0f || std::abs(u - 46.0f) < 3.0f ? Part::Band : Part::Helmet;
        if (y < 168.0f && u < 96.0f) d = std::max(d, 10.0f + 44.0f * std::sqrt(std::max(1.0f - sq(u / 97.0f), 0.0f))), part = Part::Band;
    } else if (y > 84.0f && u < 84.0f) {
        const float round = std::sqrt(std::max(1.0f - sq(u / 88.0f), 0.0f));
        d = 12.0f + 28.0f * round, part = Part::Skin;
        const float eye = sq((u - 34.0f) / 17.0f) + sq((y - 130.0f - 0.12f * (u - 34.0f)) / 9.0f);
        if (eye < 1.6f) d -= 15.0f * std::min(1.6f - eye, 0.8f);
        if (eye < 0.36f) d += 5.0f, part = Part::Eye;
        const float brow = y - (143.0f - 0.16f * u + 0.0016f * sq(u - 30.0f));
        if (brow > -3.0f && u > 8.0f && u < 74.0f) d += 9.0f * std::min(1.0f, (brow + 3.0f) / 3.0f), part = brow < 5.0f ? Part::Beard : Part::Skin;
        const float nose = 8.0f + 0.22f * (146.0f - y) - u;
        if (y > 104.0f && nose > 0.0f) d = std::max(d, 38.0f + std::min(0.42f * (150.0f - y), 18.0f) - (y < 109.0f ? 2.0f * (109.0f - y) : 0.0f) - 0.18f * sq(std::max(6.0f - nose, 0.0f))), part = Part::Skin;
        if (y < 124.0f && u > 40.0f) d += 5.0f * std::sin(std::min((124.0f - y) / 22.0f, 1.0f) * 1.57f) * std::min((u - 40.0f) / 10.0f, 1.0f);
    }
    // Beard from the cheeks to the ground, a moustache over the mouth. In plaits held by rings.
    const float wide = y < 60.0f ? 58.0f + 0.4f * y : 82.0f + 0.12f * (y - 60.0f), upper = u < 24.0f ? 64.0f : u < 62.0f ? 97.0f - 0.12f * (u - 24.0f) : 92.0f + 1.9f * (u - 62.0f);
    if (u < wide && y < std::min(upper, 148.0f)) {
        const float plait = pmod(u + 3.0f, 19.0f) - 9.5f, curl = std::sin(0.36f * y + 1.4f * plait * 0.33f);
        const float base = (u < 20.0f ? 24.0f : 34.0f) * std::sqrt(std::max(1.0f - sq(u / (wide + 6.0f)), 0.0f)) + 8.0f;
        d = base + 5.0f * std::sqrt(std::max(1.0f - sq(plait / 9.6f), 0.0f)) + 1.6f * curl, part = Part::Beard;
        if (std::abs(plait) > 8.4f) part = Part::Dark;
        if (u > 20.0f && std::abs(y - 26.0f - 9.0f * chance(cellOf(u + 3.0f, 19.0f), x > 0.0f, 1, seed)) < 4.0f) d += 2.5f, part = Part::Band;
    }
    const float curve = y - (101.0f - 0.0052f * sq(u)), thick = 10.0f - 0.0012f * sq(u); // both ends hang down
    if (u > 2.0f && u < 76.0f && std::abs(curve) < thick) d = std::max(d, 40.0f + 16.0f * std::sqrt(1.0f - sq(curve / thick)) - 0.004f * sq(u) + 1.3f * std::sin(0.9f * curve)), part = Part::Beard;
    return d;
}
bool mouth(float x, float y) { return sq(x / 23.0f) + sq((y - 78.0f) / (y > 78.0f ? 17.0f : 15.0f)) < 1.0f; }

MaterialId faceAt(vec3 p, const Wonder& w, const ForgeStyle& m) {
    const float z = p.z + FRONT;
    const bool open = mouth(p.x, p.y);
    if (std::abs(p.x) < 15.0f && p.y >= FLOW) { // the melt: a tongue in the mouth and the fall into the basin
        const float ragged = 13.5f + 1.5f * valueNoise3(vec3(p.x * 0.1f, p.y * 0.05f, 0.5f), w.seed + 31);
        const bool half = std::abs(p.x) < ragged;
        if (half && z >= 42.0f && z < 48.0f - 0.0004f * sq(p.y - 70.0f) && p.y < 69.0f - 0.35f * sq(std::max(z - 44.0f, 0.0f))) return m.fall;
        if (half && open && z < 43.0f && z > -44.0f && p.y < 68.0f) return m.lava;
    }
    if (open && z > -46.0f) return z < -40.0f ? m.magma : AIR;
    Part part;
    const float d = face(p.x, p.y, part, w.seed);
    if (std::abs(p.x) < 24.0f && p.y > 55.0f && p.y < 64.5f && z < 43.0f) return m.magma; // lip, glowing hot
    if (z >= d) return KEEP;
    if (z < d - 7.0f) return m.dwarf.wallDark;
    switch (part) {
    case Part::Skin: return m.dwarf.statue;
    case Part::Beard: return m.beard;
    case Part::Dark: return m.dwarf.wallDark;
    case Part::Helmet: return pmod(p.y, 24.0f) < 1.0f ? m.dwarf.metal : m.dwarf.armour;
    case Part::Band: return m.dwarf.metal;
    case Part::Eye: return m.ember;
    default: break;
    }
    if (const float u = std::abs(p.x); u > 143.0f && u < 153.0f && p.y > 12.0f && p.y < 210.0f && z >= d - 1.0f && dwarf::rune(p.y, u - 143.5f, w.seed + (p.x > 0.0f ? 41 : 42))) return m.dwarf.rune;
    return p.y < 8.0f || pmod(p.y, 60.0f) < 5.0f ? m.dwarf.trim : dwarf::masonry(p, m.dwarf, w.seed);
}

// Hearth over its channel. q.x to the side, q.z towards the smith; `out`: side of the bellows.
MaterialId hearthAt(vec3 q, float out, float roof, bool lit, const Wonder& w, const ForgeStyle& m) {
    const float ax = std::abs(q.x), y = q.y, zc = q.z + 4.0f;
    if (y < 38.0f) {
        if (y >= 34.0f) return ax < 29.0f && q.z >= -27.0f && q.z < 21.0f ? m.dwarf.trim : KEEP;
        if (ax < 26.0f && q.z >= -24.0f && q.z < 18.0f) {
            const float arch = ax < 15.0f ? 12.0f + 1.1f * std::sqrt(sq(15.0f) - sq(q.x)) : -1.0f;
            if (y >= 5.0f && y < arch && q.z > -17.0f) { // bed of coals
                const float heap = 9.0f + 2.5f * valueNoise3(vec3(q.x * 0.2f, 0.5f, q.z * 0.2f), w.seed + 51);
                if (y >= heap) return AIR;
                const float r = chance(cellOf(q.x, 2.0f), cellOf(y, 2.0f), cellOf(q.z, 2.0f), w.seed + 52);
                return lit ? (r < 0.4f ? m.ember : r < 0.75f ? m.magma : m.coal) : r < 0.5f ? m.coal : m.ash;
            }
            const float rim = ax < 19.0f ? 12.0f + 1.1f * std::sqrt(sq(19.0f) - sq(q.x)) : -1.0f;
            if (q.z >= 16.0f && y >= 5.0f && y < rim) return m.dwarf.trim;
            return y < 5.0f ? m.dwarf.trim : dwarf::masonry(q, m.dwarf, w.seed);
        }
        // Bellows: a wedge of boards and leather.
        const vec3 b(q.x * out - 28.0f, y - 14.0f, zc);
        if (b.x >= -3.0f && b.x < 6.0f && len(b.y, b.z) < 2.0f) return m.iron;
        if (b.x >= 6.0f && b.x < 32.0f) {
            const float t = (b.x - 6.0f) / 26.0f, half = 2.0f + 9.0f * t, tall = 2.0f + 6.0f * t;
            if (std::abs(b.z) < half && std::abs(b.y) < tall) return std::abs(b.y) > tall - 1.5f ? m.wood : pmod(b.x, 4.0f) < 1.0f ? m.iron : m.leather;
            if (b.y < 0.0f && b.x > 22.0f && b.x < 26.0f && std::abs(b.z) < 7.0f && std::abs(b.z) > 3.0f) return m.wood;
        }
        return KEEP;
    }
    const float t = std::min((y - 38.0f) / 42.0f, 1.0f), hx = glm::mix(26.0f, 9.0f, t), hz = glm::mix(21.0f, 9.0f, t);
    const float band = t >= 1.0f && pmod(y, 44.0f) < 4.0f ? 2.0f : 0.0f, corner = t >= 1.0f ? ax + std::abs(zc) - 13.0f - band : -1.0f;
    if (y < roof && ax < hx + band && std::abs(zc) < hz + band && corner < 0.0f) return band > 0.0f || (t < 1.0f && y < 41.0f) ? m.dwarf.metal : dwarf::masonry(q, m.dwarf, w.seed);
    return KEEP;
}

// Place of a smith, q.z = distance from the channel: anvil, trough, tools, bars.
MaterialId workplace(vec3 q, bool lit, int nth, int level, const Wonder& w, const ForgeStyle& m) {
    const float y = q.y;
    if (y >= 34.0f) return KEEP;
    if (vec3 a = q - vec3(0, 0, 54); std::abs(a.x) < 24.0f && std::abs(a.z) < 8.0f && y < 25.0f) {
        const float ax = std::abs(a.x), az = std::abs(a.z);
        if (y < 9.0f) return len(a.x, a.z) < 7.0f ? (y > 6.0f && y < 8.0f ? m.iron : m.wood) : KEEP;
        if (y < 12.0f) return ax < 8.0f && az < 5.0f ? m.iron : KEEP;
        if (y < 16.0f) return ax < 4.5f && az < 3.0f ? m.iron : KEEP;
        if (y < 22.0f) {
            if (a.x > -11.0f && a.x < 10.0f && az < 4.5f) return m.iron;
            return a.x >= 10.0f && a.x < 21.0f && len(y - 20.0f, a.z) < 4.0f * (21.0f - a.x) / 11.0f ? m.iron : KEEP;
        }
        if (y < 23.0f && az < 1.6f && a.x > -13.0f && a.x < 9.0f) return lit && a.x > -5.0f ? m.ember : m.iron; // the last piece
        return KEEP;
    }
    if (vec3 a = q - vec3(-27, 0, 50); std::abs(a.x) < 7.0f && std::abs(a.z) < 13.0f && y < 10.0f) {
        const bool wall = y < 2.0f || std::abs(a.x) >= 5.0f || std::abs(a.z) >= 11.0f;
        return wall ? m.dwarf.trim : y < 8.0f && level == 0 ? m.water : AIR;
    }
    if (vec3 a = q - vec3(28, 0, 58); std::abs(a.x) < 15.0f && std::abs(a.z) < 4.0f) { // rack of tools
        if (std::abs(a.x) >= 12.0f && std::abs(a.x) < 14.5f && std::abs(a.z) < 1.5f) return m.wood;
        if (y >= 28.0f && y < 31.0f && std::abs(a.z) < 1.5f) return m.wood;
        const float slot = std::floor((a.x + 12.0f) / 6.0f), s = pmod(a.x + 12.0f, 6.0f) - 3.0f;
        const float which = chance(static_cast<i64>(slot), nth, 3, w.seed + 53);
        if (slot >= 0.0f && slot < 4.0f && which < 0.85f && a.z >= -3.0f && a.z < 0.0f) {
            if (y >= 12.0f && y < 28.0f && std::abs(s) < 0.6f) return which < 0.6f ? m.wood : m.iron;
            if (y >= 10.0f && y < 14.0f && std::abs(s) < (which < 0.3f ? 2.6f : which < 0.6f ? 1.0f + 0.5f * (y - 10.0f) : 1.0f)) return m.iron;
        }
        return KEEP;
    }
    if (vec3 a = q - vec3(41, 0, 26); std::abs(a.x) < 12.0f && std::abs(a.z) < 13.0f && y < 12.0f) { // bars, stacked crosswise
        const float row = std::floor(y / 3.0f);
        if (pmod(row, 2.0f) > 0.0f) std::swap(a.x, a.z);
        if (std::abs(a.x) >= 11.0f || std::abs(a.z) >= 11.0f - row) return KEEP;
        const bool gap = pmod(a.z + 11.0f, 5.0f) < 1.0f || std::abs(a.x) < 0.5f;
        if (gap || chance(cellOf(a.z + 11.0f, 5.0f), a.x > 0.0f, static_cast<i64>(row), w.seed + 60 + nth) < 0.12f * row) return KEEP;
        return m.bar[static_cast<int>(chance(nth, 7, 0, w.seed) * 2.99f)];
    }
    return KEEP;
}

// The great anvil, a sword for a giant lies on it, the hammer hangs above. q from the middle of the dais, y above it.
MaterialId greatAnvil(vec3 q, float roof, float step, const Wonder& w, const ForgeStyle& m) {
    const float ax = std::abs(q.x), az = std::abs(q.z), y = q.y;
    if (y < 38.0f) {
        if (y < 8.0f && ax < 36.0f - (y > 5.0f ? 3.0f : 0.0f) && az < 18.0f - (y > 5.0f ? 3.0f : 0.0f)) return y < 5.0f ? m.dwarf.armour : m.dwarf.metal;
        if (y >= 8.0f && y < 23.0f && ax < 20.0f + 0.16f * sq(std::max(std::abs(y - 14.0f) - 2.0f, 0.0f)) && az < 9.0f + 0.05f * sq(y - 14.0f)) return m.dwarf.armour;
        if (y >= 23.0f && q.x > -42.0f && q.x < 34.0f && az < 15.0f) {
            if (az >= 14.0f && y > 25.0f && y < 36.0f && ax < 31.0f && dwarf::rune(q.x + 32.0f, y - 26.0f, w.seed + 71)) return m.dwarf.rune;
            return y >= 36.0f ? m.iron : y < 25.0f ? m.dwarf.metal : m.dwarf.armour;
        }
        return q.x >= 34.0f && q.x < 68.0f && len((y - 31.0f) * (y > 31.0f ? 1.6f : 1.0f), q.z) < 13.0f * std::sqrt((68.0f - q.x) / 34.0f) && y < 38.0f ? m.dwarf.armour : KEEP;
    }
    if (y < 44.0f && ax < 14.0f && q.z > -96.0f && q.z < 100.0f) { // blade, the point towards the lake, still hot there
        const float half = q.z < -62.0f ? 3.5f : q.z > 70.0f ? 11.0f * (100.0f - q.z) / 30.0f : 11.0f + 0.3f * std::sin(q.z * 0.2f);
        const float thick = q.z < -62.0f ? 4.0f : 4.5f - 3.5f * sq(ax / std::max(half, 1.0f)) - (ax < 2.5f ? 1.0f : 0.0f);
        if (ax < half && y - 38.0f < std::max(thick, 0.99f)) {
            const float hot = (q.z - 14.0f) / 46.0f + 0.35f * valueNoise3(q * 0.09f, w.seed + 72);
            if (hot > 0.75f) return chance(cellOf(q.x, 2.0f), cellOf(q.z, 3.0f), 4, w.seed) < 0.3f ? m.ember : m.heat;
            if (hot > 0.35f) return m.magma;
            if (hot < 0.0f && q.z > -56.0f && ax < 5.0f && dwarf::rune(q.z + 60.0f, q.x + 4.5f, w.seed + 73) && y >= 40.0f) return m.dwarf.rune;
            return ax > half - 2.5f ? m.edge : m.steel;
        }
    }
    // Chains hold its two ends.
    for (const float z : {-74.0f, 78.0f})
        if (std::abs(q.z - z) < 5.0f && y >= 34.0f && y < roof) {
            const float half = z > 0.0f ? 11.0f : 6.0f;
            if (y < 46.0f && ax < half + 1.5f && std::abs(q.z - z) < 1.5f && (y < 37.5f || ax > half - 1.5f)) return m.iron;
            const float lean = std::clamp((y - 46.0f) / 40.0f, 0.0f, 1.0f); // both strands meet above
            if (y >= 46.0f && y < 88.0f && std::abs(ax - half * (1.0f - lean)) < 1.6f && std::abs(q.z - z) < 1.2f) return m.iron;
            if (y >= 86.0f && chain(q.x, y, q.z - z, 3.0f, step)) return m.iron;
        }
    // Hammer head.
    if (y >= 96.0f && y < 140.0f && ax < 30.0f && az < 20.0f) {
        const float bevel = std::max(ax - 25.0f, 0.0f) + std::max(az - 15.0f, 0.0f) + std::max(102.0f - y, 0.0f) + std::max(y - 134.0f, 0.0f);
        if (bevel < 6.0f && ax < 28.0f && az < 18.0f) {
            if ((y > 104.0f && y < 107.0f) || (y > 127.0f && y < 130.0f)) return m.dwarf.gold;
            if (az >= 17.0f && y > 111.0f && ax < 25.0f && dwarf::rune(q.x + 25.0f, y - 112.0f, w.seed + 74)) return m.dwarf.rune;
            if (ax >= 27.0f && y > 111.0f && az < 14.0f && dwarf::rune(q.z + 14.0f, y - 112.0f, w.seed + 75)) return m.dwarf.rune;
            return y < 102.0f ? m.iron : m.dwarf.armour;
        }
    }
    return y >= 139.0f && y < roof && std::abs(ax - 18.0f) < 5.0f && std::abs(az - 10.0f) < 5.0f && chain(ax - 18.0f, y, az - 10.0f, 4.0f, step) ? m.iron : KEEP;
}

// Crane on the quay. q from the foot of its mast; one of them has lost its ladle.
MaterialId crane(vec3 q, float turn, bool ladle, float step, const ForgeStyle& m) {
    const float ax = std::abs(q.x), az = std::abs(q.z), y = q.y;
    if (y < 0.0f && ladle == false && y < -22.0f) return KEEP;
    if (y >= 0.0f && y < 134.0f && std::max(ax, az) < 10.0f) {
        if (y < 6.0f) return m.dwarf.trim;
        if (std::max(ax, az) < (y < 26.0f ? 7.0f : 5.0f)) return pmod(y, 26.0f) < 3.0f || y >= 130.0f ? m.iron : m.wood;
    }
    const float c = std::cos(turn), s = std::sin(turn), u = q.x * s + q.z * c, v = std::abs(q.x * c - q.z * s);
    if (v > 20.0f || u < -56.0f || u > 140.0f) return KEEP;
    if (y >= 110.0f && y < 119.0f && u > -52.0f && u < 124.0f && v < 4.5f) return pmod(u, 30.0f) < 2.5f || u > 120.0f ? m.iron : m.wood;
    if (y >= 90.0f && y < 112.0f && u > -52.0f && u < -32.0f && v < 9.0f) return y >= 107.0f || pmod(y, 9.0f) < 1.5f ? m.iron : m.dwarf.wallDark;
    const vec3 r(u, y, v);
    if (v < 4.0f && capsule(r, {4.0f, 58.0f, 0.0f}, {66.0f, 112.0f, 0.0f}) < 3.5f) return m.wood;
    if (v < 2.0f && (capsule(r, {0.0f, 133.0f, 0.0f}, {118.0f, 119.0f, 0.0f}) < std::max(1.1f, 0.5f * step) || capsule(r, {0.0f, 133.0f, 0.0f}, {-46.0f, 119.0f, 0.0f}) < std::max(1.1f, 0.5f * step))) return m.iron;
    const vec3 h(u - 114.0f, y, q.x * c - q.z * s);
    const float hang = ladle ? 44.0f : 58.0f;
    if (y >= hang && y < 111.0f && std::abs(h.x) < 4.0f && v < 4.0f && chain(h.x, y, h.z, 3.0f, step)) return m.iron;
    const float d = len(h.x, h.z);
    if (!ladle) return v < 1.8f && std::abs(len(h.x, y - 52.0f) - 6.0f) < 1.7f && !(h.x > 2.0f && y > 52.0f) ? m.iron : KEEP; // a bare hook
    if (y >= 22.0f && v < 2.0f && std::abs(len(h.x, y - 26.0f) - 18.0f) < 1.8f) return m.iron; // bail
    const float shell = 17.5f - 0.02f * sq(std::max(18.0f - y, 0.0f)) * 0.9f;
    if (y >= -4.0f && y < 26.0f && d < shell + (y >= 22.0f ? 1.5f : 0.0f)) {
        if (y >= 0.0f && d < shell - 3.0f) return y < 21.0f ? m.lava : AIR;
        return pmod(y, 13.0f) < 2.0f ? m.dwarf.metal : m.iron;
    }
    return KEEP;
}

// Bowls of fire: beside the face, before the guardians, at the foot of the dais. Symmetric in x.
constexpr vec2 FIRES[] = {{112.0f, -302.0f}, {334.0f, 50.0f}, {334.0f, -50.0f}, {104.0f, -56.0f}, {60.0f, 92.0f}};
MaterialId fireBowl(vec3 b, u64 seed, const ForgeStyle& m) {
    const float r = len(b.x, b.z);
    if (r >= 13.0f || b.y >= 24.0f) return KEEP;
    if (b.y < 14.0f) return r < (b.y < 3.0f ? 9.0f : b.y > 11.0f ? 6.0f : 4.0f) ? m.dwarf.trim : KEEP;
    const float wide = 6.0f + 0.9f * (b.y - 13.0f);
    if (b.y < 19.0f && r < wide) return b.y < 15.0f || r >= wide - 1.5f ? m.dwarf.metal : m.dwarf.lamp;
    return b.y >= 19.0f && r < 9.0f - 1.7f * (b.y - 19.0f) + 2.0f * valueNoise3(b * 0.4f, seed) ? (r < 5.0f ? m.dwarf.lamp : m.ember) : KEEP;
}

MaterialId heapAt(vec3 p, vec3 q, float over, float step, const Wonder& w, const ForgeStyle& m) {
    if (over < std::max(4.0f, step)) {
        const float r = chance(cellOf(p.x, 3.0f), cellOf(p.y, 3.0f), cellOf(p.z, 3.0f), w.seed + 81);
        if (r < 0.03f + 0.05f * std::max(1.0f - glm::length(vec2(q.x, q.z)) / 40.0f, 0.0f)) return m.magma;
        return r > 0.72f ? m.slagRed : r > 0.6f ? m.ash : m.slag;
    }
    return m.slag;
}
} // namespace

// Ground of the hall; `past` = how far inside the lake (> 0).
float forgeFloor(const CaveForm& f, vec3 q, float& past) {
    const float beyond = q.z - quayAt(q.x), rim = 0.9f * hallRadius(f, std::atan2(q.z, q.x)) + 7.0f * valueNoise3(vec3(q.x * 0.03f, 0.5f, q.z * 0.03f), f.seed + 3) - len(q.x, q.z);
    past = std::min(beyond, rim);
    if (past > 0.0f) return LEVEL + 0.5f - ForgePlan::DEEP * (1.0f - std::exp(-past / 30.0f));
    return beyond <= 0.0f ? 0.0f : std::min(LEVEL + 0.5f - 0.35f * past, 0.0f);
}

ForgeStyle loadForgeStyle(const nlohmann::json& s, const MaterialRegistry& mats) {
    auto id = [&](const char* n) { return mats.id(s.at(n).get<std::string>()); };
    auto bar = [&](size_t i) { return mats.id(s.at("bars").at(i).get<std::string>()); };
    return {{id("wall"), id("wallDark"), id("trim"), id("paving"), id("statue"), id("armour"), id("metal"), id("gold"), id("lamp"), id("rune"), s.value("weight", 1.0f)},
            id("beard"), id("lava"), id("fall"), id("shore"), id("magma"), id("ember"), id("heat"), id("iron"), id("steel"), id("edge"), id("coal"), id("ash"), id("slag"), id("slagRed"), id("wood"), id("leather"), id("water"),
            {bar(0), bar(1), bar(2)}};
}

void layForge(Wonder& w) {
    Rng rng(hashCombine(w.seed, 0x4F0E));
    for (int i = 0; i < 6; ++i)
        if (rng.chance(0.3f)) w.broken |= 1u << i; // hearths that have gone out
    if (rng.chance(0.7f)) w.broken |= rng.chance(0.5f) ? 64u : 128u; // the crane without a ladle
    w.turn = rng.range(-0.45f, 0.45f), w.heart = rng.range(-0.45f, 0.45f); // where the cranes point
}

dvec3 forgeSpot(const Wonder& w, vec3 q) { return w.origin + dvec3(q.x * w.along.x - q.z * w.along.y, q.y, q.x * w.along.y + q.z * w.along.x); }
dvec3 forgeStone(const Wonder& w) { return forgeSpot(w, {36.0f, 8.0f, 36.0f}); }

void drawForge(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const ForgeStyle& m, const MaterialRegistry& mats) {
    constexpr int N = CHUNK_SIZE;
    const CaveForm& f = *w.form;
    const float step = static_cast<float>(1 << level), half = 0.5f * N * step;
    const vec3 center = w.local(dvec3(origin) + dvec3(half));
    if (len(center.x, center.z) > 1.09f * f.a + 1.5f * half || center.y + half < LEVEL - ForgePlan::DEEP - 12.0f || center.y - half > f.h + 8.0f) return;
    for (int z = 0; z < N; ++z) for (int x = 0; x < N; ++x) {
        const vec3 foot = w.local(dvec3(origin) + (dvec3(x, 0, z) + 0.5) * static_cast<double>(step));
        const float px = foot.x, pz = foot.z, ax = std::abs(px), az = std::abs(pz), d = len(px, pz);
        const float R = hallRadius(f, std::atan2(pz, px));
        if (d > R + 4.0f) continue;
        float past = 0.0f;
        const float bed = forgeFloor(f, foot, past), quay = quayAt(px);
        const bool paved = pz < quay;
        // Height of the ceiling here, natural rock with its bumps; `clear`: below that nothing of the cave hangs into the hall.
        const float e = sq(sq(d / R)), top = f.h * std::sqrt(std::max(1.0f - e, 0.0f));
        const float ec = sq(sq(d / (R - 22.0f))), clear = ec < 1.0f ? 0.92f * f.h * std::sqrt(1.0f - ec) : 0.0f;
        const float worn = d / R + 0.05f * valueNoise3(vec3(px * 0.04f, 0.5f, pz * 0.04f), w.seed + 11);
        const bool built = paved && worn < 0.93f; // beyond it the pavement ends in natural rock
        const float canal = built ? channel(px, pz) : 1e6f, slab = canal < 4.0f ? slabOver(px, pz) : -1.0f;
        const float wall = std::max(top - 3.0f, 0.0f);
        // Which of the things stand here.
        const float hx = ax > 160.0f ? (ax > 240.0f ? HEARTH[2] : HEARTH[1]) : HEARTH[0];
        const int nth = (ax > 240.0f ? 2 : ax > 160.0f ? 1 : 0) + (px > 0.0f ? 3 : 0);
        const bool hearth = pz > ROW - 30.0f && pz < ROW + 72.0f && ax > 80.0f && ax < 340.0f;
        const float pillar = len(ax - PILLAR_X, az - PILLAR_Z), octagon = std::max(std::max(std::abs(ax - PILLAR_X), std::abs(az - PILLAR_Z)), 0.7071f * (std::abs(ax - PILLAR_X) + std::abs(az - PILLAR_Z)));
        const vec2 heapAtXZ(360.0f, -132.0f);
        const float hd = len(ax - heapAtXZ.x, pz - heapAtXZ.y);
        const float heap = hd < 66.0f ? 40.0f * (1.0f - hd / 60.0f) + 6.0f * valueNoise3(vec3(px * 0.06f, 0.5f, pz * 0.06f), w.seed + 82) : -1.0f;
        for (int y = 0; y < N; ++y) {
            const vec3 p(px, foot.y + static_cast<float>(y) * step, pz);
            MaterialId& v = ws[voxelIndex(x, y, z)];
            if (p.y > top + 4.0f) break;
            if (p.y < bed) { // the ground itself
                if (p.y < LEVEL - ForgePlan::DEEP - 12.0f) continue;
                if (!built) {
                    const bool lake = past > -14.0f;
                    if (lake && (v == AIR || mats.isLiquid(v))) v = m.shore; // tight, also where the quay stands beside deep lava
                    else if (lake && v != AIR && p.y > bed - std::max(4.0f, step) && past > -6.0f - 5.0f * valueNoise3(p * 0.06f, w.seed + 12)) v = past > -3.0f && chance(cellOf(p.x, 2.0f), cellOf(p.y, 2.0f), cellOf(p.z, 2.0f), w.seed + 13) < 0.3f ? m.magma : m.shore;
                    continue;
                }
                if (canal < 0.0f && p.y >= CANAL_BED) { // lava in the channels
                    if (slab > 0.0f && p.y >= FLOW) v = slab < 3.0f && canal < 99.0f ? m.dwarf.trim : m.dwarf.paving;
                    else v = p.y < FLOW ? m.lava : AIR;
                    continue;
                }
                const float edge = quay - pz; // the wall of the quay stands in the lava
                if (p.y < -14.0f && edge > 10.0f) {
                    if (v == AIR || mats.isLiquid(v)) v = m.dwarf.wallDark;
                    continue;
                }
                if (canal < 4.0f && p.y >= CANAL_BED - 3.0f) v = canal < 1.0f && p.y < FLOW + 1.0f ? m.magma : m.dwarf.trim;
                else if (edge < 6.0f && p.y >= -5.0f) v = m.dwarf.trim;
                else if (p.y >= -std::max(1.0f, step)) {
                    const bool road = az < ROAD && d > RING;
                    const float n = valueNoise3(vec3(px * 0.05f, 0.5f, pz * 0.05f), w.seed + 14);
                    if (road && az > ROAD - 3.0f) v = m.dwarf.trim;
                    else if (d < DAIS + 8.0f && std::abs(d - DAIS - 6.0f) < 2.0f) v = m.dwarf.metal;
                    else if (!road && pmod(std::max(ax, az), 48.0f) < 2.0f) v = m.dwarf.trim;
                    else v = chance(cellOf(px, 12.0f), cellOf(pz, road ? 9.0f : 12.0f), 2, w.seed) < 0.26f + 0.25f * n ? m.dwarf.wallDark : m.dwarf.paving;
                } else v = p.y < LEVEL + 3.0f && edge < 3.0f ? m.magma : dwarf::masonry(p, m.dwarf, w.seed);
                continue;
            }
            if (past > 0.0f) v = p.y < LEVEL ? m.lava : p.y < clear ? AIR : v;
            else if (p.y < clear) v = AIR; // no dripstones, no pools
            if (!built && past <= 0.0f && heap < 0.0f) {
                if (ax < 340.0f || p.y > 90.0f || az > 80.0f) continue; // only the guardians stand further out
            }
            MaterialId s = KEEP;
            if (past > 0.0f) {
                if (ax < 9.0f && pz < quay + 5.0f && p.y >= LEVEL && p.y < FLOW - 0.3f * sq(std::max(pz - quay - 2.0f, 0.0f)) && ax < 6.5f + 1.5f * valueNoise3(vec3(px * 0.2f, p.y * 0.1f, 0.5f), w.seed + 15)) s = m.fall;
            } else {
                // The face and the wall around it.
                if (ax < 170.0f && pz < -FRONT + 66.0f && p.y < wall) s = faceAt(p, w, m);
                if (s == KEEP && hearth) {
                    const vec3 q(px - (px > 0.0f ? hx : -hx), p.y, pz - ROW);
                    const bool lit = !((w.broken >> nth) & 1);
                    s = hearthAt(q, px > 0.0f ? 1.0f : -1.0f, wall, lit, w, m);
                    if (s == KEEP && q.z > 12.0f) s = workplace(q, lit, nth, level, w, m);
                }
                if (s == KEEP && d < DAIS + 6.0f && p.y < 8.0f) { // two steps up to the great anvil
                    if (d < DAIS + (p.y < 4.0f ? 6.0f : 0.0f)) s = p.y >= 7.0f && std::abs(d - DAIS + 6.0f) < 2.0f ? m.dwarf.gold : pmod(p.y, 4.0f) >= 3.0f ? m.dwarf.paving : m.dwarf.trim;
                }
                if (s == KEEP && pillar < 60.0f && p.y < wall) {
                    const float cap = std::max(44.0f - (top - p.y), 0.0f), r = p.y < 10.0f ? 23.0f : p.y < 14.0f ? 20.0f : 17.0f + 0.7f * cap;
                    const float ring = pmod(p.y - 30.0f, 72.0f);
                    if (octagon < r + (p.y > 20.0f && cap <= 0.0f && ring < 6.0f ? 2.0f : 0.0f)) s = p.y < 14.0f || cap > 0.0f ? m.dwarf.trim : ring < 6.0f ? m.dwarf.metal : dwarf::masonry(p, m.dwarf, w.seed);
                    else if (std::min(std::abs(ax - PILLAR_X), std::abs(az - PILLAR_Z)) < 4.0f && octagon < 27.0f && p.y >= 48.0f && p.y < 62.0f) { // lamps on its four sides
                        const vec2 o(ax - PILLAR_X, az - PILLAR_Z);
                        const vec2 side = std::abs(o.x) > std::abs(o.y) ? vec2(o.x > 0.0f ? 1.0f : -1.0f, 0.0f) : vec2(0.0f, o.y > 0.0f ? 1.0f : -1.0f);
                        if (p.y < 50.0f) s = m.dwarf.metal;
                        else s = dwarf::lamp({o.x - 22.5f * side.x, p.y - 50.0f, o.y - 22.5f * side.y}, m.dwarf, chance(static_cast<i64>(side.x), static_cast<i64>(side.y), (px > 0.0f) + 2 * (pz > 0.0f), w.seed + 16) < 0.75f);
                    }
                }
                if (s == KEEP && ax > 108.0f && ax < 320.0f && std::abs(az - 34.0f) < 5.0f && p.y < 28.0f) { // lamps along the road
                    const float post = std::floor(ax / 60.0f), along = ax - post * 60.0f - 30.0f;
                    if (p.y < 17.0f) s = std::max(std::abs(along), std::abs(az - 34.0f)) < (p.y < 3.0f || p.y >= 15.0f ? 3.5f : 2.5f) ? (p.y >= 15.0f || p.y < 3.0f ? m.dwarf.trim : m.dwarf.wall) : KEEP;
                    else s = dwarf::lamp({along, p.y - 17.0f, az - 34.0f}, m.dwarf, chance(static_cast<i64>(post), px > 0.0f, pz > 0.0f, w.seed + 17) < 0.7f);
                }
                if (s == KEEP && ax > 345.0f && ax < 400.0f && az > 34.0f && az < 74.0f && p.y < 92.0f) // guardians beside the road, face to face
                    s = dwarf::statue({ax - 372.0f, p.y, 54.0f - az}, m.dwarf, chance(px > 0.0f, pz > 0.0f, 5, w.seed) < 0.2f, w.seed + 18);
                if (s == KEEP && built && pz > 46.0f && pz < 78.0f && ax > 92.0f && ax < 204.0f && p.y < 7.0f) { // moulds
                    const float row = std::floor((ax - 92.0f) / 28.0f), side = pmod(ax - 92.0f, 28.0f) - 14.0f, z0 = pz - 62.0f;
                    if (std::abs(side) < 12.0f && std::abs(z0) < 15.0f) {
                        const float kind = chance(static_cast<i64>(row), px > 0.0f, 6, w.seed), cross = std::abs(side);
                        const bool form = kind < 0.4f ? (std::abs(z0) < 12.0f && cross < 2.0f) || (cross < 8.0f && std::abs(z0 - 7.0f) < 4.5f) // hammer
                                        : kind < 0.7f ? cross < 3.0f * std::min((13.0f - std::abs(z0)) / 6.0f, 1.0f)                       // blade
                                                      : cross < 8.5f && std::abs(z0) < 11.5f && pmod(z0 + 12.0f, 6.0f) > 1.5f;             // bars
                        if (p.y < 5.0f || !form) s = p.y < 6.0f ? (p.y < 2.0f || !form ? m.dwarf.trim : kind * 7.0f - std::floor(kind * 7.0f) < 0.45f ? m.heat : m.iron) : KEEP;
                    }
                }
                if (s == KEEP && built && pz > quay - 5.0f && ax > 16.0f && ax < 330.0f && p.y < 9.0f && !(p.y >= 5.0f && pmod(px, 24.0f) < 8.0f)) s = p.y >= 7.0f || pmod(px, 24.0f) < 8.0f ? m.dwarf.trim : dwarf::masonry(p, m.dwarf, w.seed);
                if (s == KEEP && p.y < 24.0f)
                    for (const vec2 at : FIRES)
                        if (std::abs(ax - at.x) < 13.0f && std::abs(pz - at.y) < 13.0f) s = fireBowl({ax - at.x, p.y, pz - at.y}, w.seed + 19, m);
                if (s == KEEP && p.y < heap) s = heapAt(p, {ax - heapAtXZ.x, p.y, pz - heapAtXZ.y}, heap - p.y, step, w, m);
            }
            // Over pavement and lake.
            if (s == KEEP && ax < 70.0f && az < 102.0f && p.y >= 8.0f) s = greatAnvil({px, p.y - 8.0f, pz}, wall - 8.0f, step, w, m);
            if (s == KEEP && pz > 40.0f && pz < 270.0f && ax < 215.0f && ax > 20.0f && p.y < 140.0f && p.y > LEVEL)
                s = crane({px - (px > 0.0f ? CRANE_X : -CRANE_X), p.y, pz - CRANE_Z}, px > 0.0f ? w.turn : w.heart, !(w.broken & (px > 0.0f ? 64u : 128u)), step, m);
            if (s != KEEP) v = s;
        }
    }
}

} // namespace vox
