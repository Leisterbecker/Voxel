// A hermitage in the deep (D-H35): a room cut into the rock, with bed, books and stove, a round window looks into a hall
// full of beams of crystal; a door beside it leads to a ledge and down the stairs. Frame see CaveChambers.hpp, voxels.
#include "world/ChamberKit.hpp"

namespace vox::chamber {
namespace {
constexpr float ROOM_X = 39.0f, ROOM_Z = 34.0f;  // half length and width of the room
constexpr float WINDOW_Y = 17.0f, WINDOW = 14.0f, DOOR_Z = 25.0f;
constexpr float POOL = 26.0f;
// All of it hangs on the wall towards the hall, whatever the size of the chamber.
float partition(const CaveChamber& c) { return -c.half.x + 2.0f * ROOM_X + 4.0f; }
vec3 roomLocal(const CaveChamber& c, vec3 q) { return {q.x - partition(c) + ROOM_X, q.y, q.z}; } // x -39 at the door, 39 at the window
float hallFloor(const CaveChamber& c, vec3 q) {
    const float wall = partition(c), D = c.depth - 4.0f;
    const vec2 mid(0.5f * (wall + 8.0f + c.half.x), 0.0f), r(0.5f * (c.half.x - wall - 8.0f), c.half.z);
    const float e = len((q.x - mid.x) / r.x, (q.z - mid.y) / r.y);
    float f = -D + std::floor(glm::smoothstep(0.62f, 1.0f, e) * 12.0f * (0.6f + 0.6f * flatNoise(q.x, q.z, 13.0f, c.seed + 2)));
    const float out = q.x - wall - 8.0f; // from the face of the wall into the hall
    if (out < 26.0f && len(out / 26.0f, (q.z - 6.0f) / 38.0f) < 1.0f) f = 0.0f; // ledge
    if (q.z > 19.0f && q.z < 34.0f && out > 12.0f) f = std::max(f, -2.0f * std::floor((out - 12.0f) / 4.0f)); // stairs
    return f;
}
vec2 poolAt(const CaveChamber& c) { return {0.62f * c.half.x, -0.3f * c.half.z}; }
bool inPool(const CaveChamber& c, vec3 q) {
    const vec2 p = vec2(q.x, q.z) - poolAt(c);
    return len(p.x, 0.7f * p.y) < POOL * (1.0f + 0.12f * std::sin(3.0f * std::atan2(p.y, p.x) + static_cast<float>(c.seed & 7)));
}
bool opening(vec3 r, float grow) { // of window and door in the wall between room and hall
    if (len(r.y - WINDOW_Y, r.z) < WINDOW + grow) return true;
    const float z = std::abs(r.z - DOOR_Z);
    return z < 6.0f + grow && r.y < 13.0f + std::sqrt(std::max(sq(6.0f + grow) - z * z, 0.0f));
}
MaterialId book(i64 a, i64 b, const HermitStyle& m, u64 s) { return m.books[static_cast<size_t>(dice(a, b, 91, s) * 3.99f)]; }
} // namespace

float hermitAir(const CaveChamber& c, vec3 q) {
    const vec3 r = roomLocal(c, q);
    const float wall = partition(c);
    float air = q.x < -c.half.x + 6.0f ? neckAir(c, q, 13.0f, 27.0f) : -1e6f;
    // The room, hewn by hand: a barrel vault, corners not quite true.
    const float hewn = 0.7f * noise(q, 7.0f, c.seed + 5);
    air = std::max(air, std::min({ROOM_X - std::abs(r.x), ROOM_Z - std::abs(r.z) + hewn, 23.0f + 13.0f * std::sqrt(std::max(1.0f - sq(r.z / ROOM_Z), 0.0f)) - r.y + hewn, r.y}));
    if (q.x > wall - 1.0f && q.x < wall + 16.0f && q.y > 0.0f && opening(r, 0.0f)) air = std::max(air, 1.0f);
    // The hall: half an egg above its floor, and room over the ledge.
    if (q.x > wall + 8.0f) {
        const vec3 mid(0.5f * (wall + 8.0f + c.half.x), -c.depth + 4.0f, 0.0f), size(0.5f * (c.half.x - wall - 8.0f), c.half.y - mid.y, c.half.z);
        const vec3 p = (q - mid) / size;
        const float egg0 = (1.0f - glm::length(vec3(p.x, std::max(p.y, 0.0f), p.z))) * 95.0f + 5.0f * noise(q, 19.0f, c.seed + 6) + 1.5f * noise(q, 6.0f, c.seed + 7);
        const float ledge = (1.0f - glm::length((q - vec3(wall + 8.0f, 6.0f, 6.0f)) / vec3(30.0f, 36.0f, 40.0f))) * 30.0f + 1.5f * noise(q, 8.0f, c.seed + 8);
        air = std::max(air, std::min({std::max(egg0, ledge), std::max(q.y - hallFloor(c, q), q.y > 4.0f - c.depth ? -2.5f : -1e6f), q.x - wall - 8.0f}));
    }
    return air;
}

HermitLayout layHermitage(const CaveChamber& c) {
    HermitLayout l;
    Rng rng(hashCombine(c.seed, 0x4E12));
    const float wall = partition(c) + 8.0f, x0 = 0.5f * (wall + c.half.x), rx = 0.5f * (c.half.x - wall), D = c.depth - 4.0f;
    // Beams as thick as trees lean through the hall, most of them low enough to walk below or around.
    for (int i = 0; i < 26; ++i) {
        const bool great = i < 13;
        const float a = 2.0f * PI * (static_cast<float>(i) * 0.618f + 0.1f * rng.uniform()), d = std::sqrt(rng.range(great ? 0.12f : 0.25f, great ? 0.6f : 0.85f));
        const vec3 foot(x0 + rx * d * std::cos(a), -D - 6.0f, c.half.z * d * std::sin(a));
        const float b = rng.range(0.0f, 2.0f * PI), lean = rng.range(0.35f, great ? 1.0f : 0.7f), tall = great ? rng.range(80.0f, 190.0f) : rng.range(18.0f, 46.0f);
        const vec3 dir = glm::normalize(vec3(lean * std::cos(b), 1.0f, lean * std::sin(b)));
        if (foot.x < wall + 74.0f && foot.z > 4.0f && foot.z < 50.0f) continue; // the stairs stay free
        const vec3 tip = foot + dir * tall;
        if (great && std::min(tip.x, foot.x) < wall + 40.0f && std::abs(tip.z) < 46.0f && foot.x + dir.x * 50.0f < wall + 44.0f) continue; // and the view
        if (len(foot.x - poolAt(c).x, foot.z - poolAt(c).y) < POOL * 0.7f) continue;
        l.beam[l.n++] = {foot, tip, great ? rng.range(5.0f, 10.0f) : rng.range(2.0f, 4.5f), great ? (rng.uniform() < 0.45f ? 1 : 0) : (rng.uniform() < 0.5f ? 1 : 2)};
    }
    return l;
}

namespace {
MaterialId room(const CaveChamber& c, vec3 r, const HermitStyle& m) {
    const u64 s = c.seed;
    const bool home = c.state == 0; // somebody has only just gone out
    const float roof = 23.0f + 13.0f * std::sqrt(std::max(1.0f - sq(r.z / ROOM_Z), 0.0f));
    // Front door, standing open into the room, and its frame.
    if (r.x < -ROOM_X + 4.0f) {
        const float z = std::abs(r.z), top = 14.0f + std::sqrt(std::max(49.0f - z * z, 0.0f));
        if (z >= 7.0f || r.y >= top) {
            if (z < 9.5f && r.y < 14.0f + std::sqrt(std::max(90.0f - z * z, 0.0f))) return m.woodDark;
            // Days counted on the wall, in fives.
            if (r.x > -ROOM_X + 3.0f && r.z > 11.0f && r.z < 32.0f && r.y > 9.0f && r.y < 24.0f) {
                const float u = pmod(r.z - 11.0f, 7.0f), v = pmod(r.y - 9.0f, 5.0f);
                if (v < 4.0f && dice(cellOf(r.z - 11.0f, 7.0f), cellOf(r.y - 9.0f, 5.0f), 1, s) < 0.85f && ((u < 5.0f && pmod(u, 2.0f) < 1.0f) || std::abs(v - 0.7f * u) < 0.6f)) return m.scratch;
            }
            return dice(cellOf(r.z + 3.0f * pmod(std::floor(r.y / 4.0f), 2.0f), 7.0f), cellOf(r.y, 4.0f), 2, s) < 0.35f ? m.stonesDark : m.stones;
        }
        return KEEP;
    }
    if (in(r, {-ROOM_X + 4, 0, -9}, {-ROOM_X + 17, 20, -7})) return r.y > 14.0f + std::sqrt(std::max(49.0f - sq(r.x + ROOM_X - 10.5f), 0.0f)) ? KEEP : pmod(r.y, 9.0f) > 4.0f && pmod(r.y, 9.0f) < 6.0f ? m.iron : pmod(r.x, 4.0f) < 1.0f ? m.woodDark : m.wood;
    // Books: a wall full of them.
    if (r.z < -ROOM_Z + 7.0f && r.x > -ROOM_X + 18.0f && r.x < 4.0f && r.y < 26.0f) {
        const float u = r.x + ROOM_X - 18.0f, v = pmod(r.y, 6.0f);
        const i64 bay = cellOf(u, 13.0f), row = cellOf(r.y, 6.0f);
        if (r.y >= 25.0f || v < 1.0f || pmod(u, 13.0f) < 1.0f || r.x > 3.0f || r.z < -ROOM_Z + 2.0f) return r.y >= 25.0f || v < 1.0f ? m.wood : m.woodDark;
        const i64 nth = cellOf(r.x, 1.0f);
        const float tall = 2.6f + 2.4f * dice(nth / 2, row, 3, s), deep = -ROOM_Z + 5.0f + 1.8f * dice(nth / 2, row, 5, s);
        const float full = home ? 0.93f : 0.62f;
        if (dice(bay, row, 4, s) < 0.12f) return r.y < static_cast<float>(row) * 6.0f + 4.0f && len(pmod(u, 13.0f) - 6.5f, r.z + ROOM_Z - 5.0f) < 2.0f ? (row & 1 ? m.crystal : m.pot) : KEEP;
        return v < 1.0f + tall && r.z < deep && dice(nth / 5, row, 6, s) < full ? (v > 2.0f && v < 3.0f && nth % 2 == 0 && dice(nth, row, 7, s) < 0.4f ? m.paper : book(nth, row, m, s)) : KEEP;
    }
    // Desk below the end of the shelf: an open book, ink, a candle; a stool.
    if (in(r, {10, 0, -ROOM_Z}, {32, 16, -ROOM_Z + 13})) {
        const vec3 p = r - vec3(21, 0, -ROOM_Z + 6);
        if (r.y < 9.0f) return r.y >= 8.0f ? m.wood : std::abs(p.x) > 9.0f && (p.z > 4.5f || p.z < -4.0f) ? m.woodDark : p.x > 4.0f && p.x < 10.0f && r.y > 3.0f && p.z < 5.0f ? (pmod(r.y, 2.5f) < 0.8f ? m.woodDark : m.wood) : KEEP;
        if (r.y < 10.0f && std::abs(p.x) < 4.0f && std::abs(p.z - 1.0f) < 2.6f) return std::abs(p.x) < 0.6f ? m.books[1] : m.paper;
        if (r.y < 12.5f && len(p.x + 7.0f, p.z + 2.0f) < 1.4f) return r.y < 11.5f ? m.paper : home ? m.lamp : m.ash; // candle
        if (r.y < 13.0f && p.x > 5.0f && p.x < 9.0f && p.z > -5.0f + dice(cellOf(r.y, 1.0f), 0, 8, s) && p.z < 0.5f) return book(cellOf(r.y, 1.0f), 77, m, s);
        return KEEP;
    }
    if (in(r, {18, 0, -ROOM_Z + 15}, {23, 6, -ROOM_Z + 20})) return r.y >= 5.0f ? m.wood : std::abs(r.x - 20.5f) > 1.5f && std::abs(r.z + ROOM_Z - 17.5f) > 1.5f ? m.woodDark : KEEP;
    // Bed along the other wall, a shelf with crystals over it.
    if (in(r, {-ROOM_X + 7, 0, ROOM_Z - 14}, {-ROOM_X + 33, 12, ROOM_Z + 1})) {
        const vec3 p = r - vec3(-ROOM_X + 7, 0, ROOM_Z - 14);
        if (p.x < 1.5f || p.x > 24.5f) return r.y < (p.x < 1.5f ? 11.0f : 8.0f) ? m.woodDark : KEEP;
        if (p.z < 1.0f) return r.y > 1.0f && r.y < 5.0f ? m.wood : KEEP;
        if (r.y < 4.0f) return r.y >= 3.0f ? m.wood : KEEP;
        if (r.y < 6.0f) return m.straw;
        if (p.x < 7.0f) return r.y < 8.0f && p.z > 3.0f && p.z < 12.0f ? m.paper : KEEP; // pillow
        const float fold = home ? 0.0f : 1.3f * noise(r, 4.0f, s + 11);
        return r.y < 7.3f + fold && p.x > (home ? 7.5f : 12.0f) ? (pmod(p.x, 6.0f) < 1.5f ? m.cloth : m.blanket) : KEEP;
    }
    if (r.z > ROOM_Z - 4.0f && r.x > -ROOM_X + 9.0f && r.x < -ROOM_X + 31.0f && r.y >= 17.0f && r.y < 23.0f) {
        if (r.y < 18.0f) return m.wood;
        const i64 nth = cellOf(r.x, 5.0f);
        const float u = pmod(r.x, 5.0f) - 2.5f, h = 1.5f + 3.5f * dice(nth, 0, 9, s);
        return std::abs(u) + 0.5f * std::abs(r.z - ROOM_Z + 2.0f) < 1.8f * (1.0f - (r.y - 18.0f) / (h + 0.5f)) + 0.3f ? (nth % 3 == 0 ? m.crystalGlow : nth % 3 == 1 ? m.crystal : m.crystalPale) : KEEP;
    }
    // Stove of stone with its chimney.
    if (const vec3 p(r.x - 5.0f, r.y, ROOM_Z - r.z); std::abs(p.x) < 10.0f && p.z < 11.0f) {
        const float half = r.y < 15.0f ? 9.0f : std::max(9.0f - 0.55f * (r.y - 15.0f), 4.0f), deep = r.y < 15.0f ? 10.0f : std::max(10.0f - 0.5f * (r.y - 15.0f), 5.0f);
        if (std::abs(p.x) < half && p.z < deep) {
            const float ax = std::abs(p.x), mouth = 5.0f, top = 6.0f + std::sqrt(std::max(mouth * mouth - p.x * p.x, 0.0f));
            if (r.y >= 1.0f && ax < mouth && r.y < top && p.z > 1.5f) {
                if (r.y < 2.5f + 1.5f * noise(r, 2.5f, s + 12) - 0.25f * ax) return home ? (noise(r, 1.7f, s + 13) > -0.25f ? m.ember : m.ash) : m.ash;
                if (limb(p, {-4, 3, 4}, {3.5f, 4.5f, 7}, 1.0f, 0.9f) < 0.0f) return home ? m.ash : m.woodDark;
                if (home && in(p, {-2.5f, 7, 4}, {2.5f, 10, 9})) return m.iron; // kettle
                return KEEP;
            }
            if (r.y >= 14.0f && r.y < 15.0f) return m.trim;
            return ax < mouth + 1.6f && r.y < top + 1.6f && p.z > deep - 1.5f ? m.trim : dice(cellOf(r.x + 3.0f * pmod(std::floor(r.y / 3.0f), 2.0f), 5.0f), cellOf(r.y, 3.0f), cellOf(r.z, 5.0f), s) < 0.35f ? m.stonesDark : m.stones;
        }
    }
    for (int i = 0; i < 6; ++i) { // firewood beside it, roots by the look of it
        const vec3 at(-9.0f + 0.4f * static_cast<float>(i % 2), 1.2f + 2.2f * static_cast<float>(i / 3), ROOM_Z - 2.0f - 2.4f * static_cast<float>(i % 3) - 1.1f * static_cast<float>(i / 3));
        if (std::abs(r.x + 9.0f) < 4.0f && len(r.y - at.y, r.z - at.z) < 1.2f) return std::abs(r.x + 9.0f) > 3.0f ? m.wood : m.woodDark;
    }
    // Armchair before the window; a small table with a cup.
    if (const vec3 p(r.z - 9.0f, r.y, r.x - 15.0f); std::abs(p.x) < 8.0f && p.z > -8.0f && p.z < 13.0f && r.y < 22.0f) {
        const float ax = std::abs(p.x);
        if (p.z < 6.0f && r.y < 6.0f && ax < 7.0f) return r.y < 1.5f ? (ax > 5.0f && std::abs(p.z) > 3.5f ? m.woodDark : KEEP) : r.y >= 5.0f ? m.cloth : m.woodDark;
        if (ax >= 5.0f && ax < 7.0f && p.z < 6.0f && r.y < 10.0f) return r.y >= 9.0f ? m.wood : m.cloth;
        if (p.z < -4.5f + -0.12f * (r.y - 6.0f) + 2.0f && p.z > -7.0f && ax < 7.0f - std::max(r.y - 12.0f, 0.0f) && r.y < 16.0f) return p.z < -5.5f ? m.woodDark : m.cloth;
        if (home) {
            if (r.y < 7.0f && p.z > -2.0f && ax < 4.0f && pmod(p.x + p.z, 4.0f) < 3.0f && p.z < 5.0f) return m.blanket;
        } else {
            bool eye = false;
            if (skeleton({p.x, r.y - 5.0f, p.z + 2.0f}, eye)) return eye ? m.wallDark : m.bone;
        }
    }
    if (const vec3 p(r.x - 17.0f, r.y, r.z + 4.0f); std::max(std::abs(p.x), std::abs(p.z)) < 3.5f && r.y < 12.0f) {
        if (r.y < 7.0f) return r.y >= 6.0f || len(p.x, p.z) < 1.1f || (r.y < 1.0f && std::min(std::abs(p.x), std::abs(p.z)) < 0.8f) ? m.woodDark : KEEP;
        if (r.y < 9.0f && len(p.x - 1.0f, p.z) < 1.3f) return m.pot;
        if (r.y < 8.0f && p.x < -0.5f && std::abs(p.z) < 2.0f) return m.books[2];
    }
    // Spyglass on its legs, turned towards the hall.
    {
        const vec3 top(29.0f, 15.0f, -13.0f), p = r - top;
        const vec3 dir = glm::normalize(vec3(1.0f, 0.28f, 0.25f));
        float t = 0.0f;
        if (limb(p, dir * -7.0f, dir * 7.0f, 1.0f, 1.7f, &t) < 0.0f) return t > 0.93f || t < 0.06f ? m.glass : pmod(t * 14.0f, 5.0f) < 1.0f ? m.iron : m.brass;
        for (int k = 0; k < 3; ++k) {
            const float a = 0.5f + 2.0f * PI / 3.0f * static_cast<float>(k);
            if (r.y < 15.0f && limb(r, {top.x + 5.0f * std::cos(a), 0, top.z + 5.0f * std::sin(a)}, {top.x, 14, top.z}, 0.7f, 0.7f) < 0.0f) return m.woodDark;
        }
    }
    // Lamp on a chain, high enough to pass below.
    if (const float d = len(r.x + 9.0f, r.z); d < 4.0f && r.y > 20.0f) {
        if (r.y > 27.0f && d < 0.8f) return m.iron;
        if (r.y >= 21.0f && r.y < 28.0f && d < 3.2f) return r.y < 22.0f || r.y >= 26.0f ? (d < 3.2f - 0.9f * std::max(r.y - 26.0f, 0.0f) ? m.brass : KEEP) : home ? m.lamp : d > 2.2f ? m.glass : m.ash;
    }
    // Stores beside the door: a cask, jars, a sack.
    if (const MaterialId v = barrel(r - vec3(-ROOM_X + 10.0f, 0, -ROOM_Z + 7.0f), 5.0f, 12.0f, m.wood, m.iron, m.woodDark); v != KEEP) return v;
    for (int i = 0; i < 3; ++i) {
        const vec3 p = r - vec3(-ROOM_X + 7.0f + 5.0f * static_cast<float>(i), 0, -ROOM_Z + 16.0f + 1.5f * static_cast<float>(i & 1));
        const float h = 5.0f + 2.0f * dice(i, 0, 14, s), y = p.y / h;
        if (y >= 0.0f && y < 1.0f && i != 2 && len(p.x, p.z) < (y < 0.7f ? 1.4f + 1.6f * std::sin(y / 0.7f * PI) : y < 0.85f ? 1.2f : 1.9f)) return m.pot;
    }
    // A rug; leaves of paper and fallen books when nobody has cleared up for long.
    if (r.y < 1.0f) {
        if (const float d = len(r.x + 9.0f, 1.3f * r.z); d < 17.0f) return !home && flatNoise(r.x, r.z, 5.0f, s + 15) > 0.3f ? KEEP : d > 15.0f ? m.straw : pmod(d, 5.0f) < 1.2f ? m.straw : pmod(d, 5.0f) < 3.0f ? m.cloth : m.blanket;
    }
    if (!home) {
        if (r.y < 1.6f) {
            const vec2 g = glm::floor(vec2(r.x, r.z) / 7.0f), p = vec2(r.x, r.z) - (g + 0.5f) * 7.0f;
            const float d = dice(i64(g.x), i64(g.y), 16, s);
            if (d < 0.22f && r.z < 6.0f && std::abs(p.x + (d < 0.1f ? 0.4f * p.y : 0.0f)) < 2.0f && std::abs(p.y) < 1.5f) return r.y < 1.0f || std::abs(p.x) < 0.5f ? (std::abs(p.y) < 1.0f && r.y < 1.0f && d < 0.1f ? m.paper : book(i64(g.x), i64(g.y), m, s)) : KEEP;
        }
        const float corner = (ROOM_X - std::abs(r.x)) + (ROOM_Z - std::abs(r.z)) + 0.7f * (roof - r.y); // cobwebs
        if (corner < 10.0f && corner > 8.5f && noise(r, 2.0f, s + 17) > -0.1f) return m.web;
    }
    return KEEP;
}
} // namespace

MaterialId hermitAt(const CaveChamber& c, const HermitLayout& l, vec3 q, const HermitStyle& m) {
    const vec3 r = roomLocal(c, q);
    const float wall = partition(c), out = q.x - wall - 8.0f;
    const u64 s = c.seed;
    if (q.x < wall - 0.5f) return q.x < -c.half.x + 4.0f ? KEEP : room(c, r, m);
    if (q.x < wall + 8.0f) { // window: a wheel of lead with panes, set in the middle of the wall
        const float d = len(q.y - WINDOW_Y, q.z), a = std::atan2(q.y - WINDOW_Y, q.z);
        if (d < WINDOW + 0.5f && q.x > wall + 2.5f && q.x < wall + 4.6f) {
            const bool bar = d > WINDOW - 1.2f || std::abs(d - 5.0f) < 0.6f || (d > 5.0f && std::abs(pmod(a / (2.0f * PI) * 8.0f + 0.5f, 1.0f) - 0.5f) * d * 2.0f * PI / 8.0f < 0.55f);
            if (bar) return m.lead;
            return q.x > wall + 3.5f ? m.glass : KEEP;
        }
        if (q.z > DOOR_Z - 7.0f && q.x < wall + 1.6f && std::abs(q.z - DOOR_Z) > 5.0f && q.y < 14.0f) return m.woodDark;
        return KEEP;
    }
    // Ledge: a parapet of posts and a rope of wood, a bench, a lantern, a pot with something that grows without sun.
    const float F = hallFloor(c, q), y = q.y - F;
    if (out < 27.0f && q.y > -1.0f && q.y < 24.0f) {
        const float e = len(out / 26.0f, (q.z - 6.0f) / 38.0f);
        if (F == 0.0f && e > 0.9f && (q.z < 18.0f || q.z > 35.0f) && q.y < 10.0f) {
            if (q.y >= 8.0f || (q.y >= 4.0f && q.y < 5.0f)) return m.wood;
            if (pmod(std::atan2(q.z - 6.0f, out) * 11.0f, 2.0f) < 0.45f) return m.woodDark;
        }
        if (in(q, {wall + 8.0f, 0, -24}, {wall + 14.0f, 7, -12})) return q.y >= 5.0f && q.y < 6.0f ? m.wood : q.y < 5.0f && std::abs(q.z + 18.0f) > 4.0f && std::abs(q.z + 18.0f) < 5.5f ? m.woodDark : KEEP;
        if (const vec3 p(out - 3.0f, q.y, q.z - 36.0f); std::max(std::abs(p.x), std::abs(p.z)) < 3.0f && q.y < 9.0f) return q.y < 1.0f || q.y >= 7.0f ? (len(p.x, p.z) < 2.6f ? m.iron : KEEP) : len(p.x, p.z) < 2.0f ? (c.state == 0 ? m.lamp : m.ash) : KEEP;
        if (const vec3 p(out - 5.0f, q.y, q.z - 15.0f + 24.5f); len(p.x, p.z) < 5.0f) {
            if (q.y < 4.0f) return len(p.x, p.z) < 1.8f + 0.25f * q.y ? m.pot : KEEP;
            if (q.y < 10.0f && pmod(std::atan2(p.z, p.x) * 1.6f + 0.3f * q.y, 2.0f) < 0.9f && std::abs(len(p.x, p.z) - 0.6f * (q.y - 4.0f)) < 1.0f) return m.plant;
        }
    }
    // Beams of crystal: six sides, a pointed end.
    for (int i = 0; i < l.n; ++i) {
        const HermitLayout::Beam& b = l.beam[i];
        const vec3 d = b.b - b.a, p = q - b.a;
        const float far = glm::length(d), t = glm::dot(p, d) / far;
        if (t < 0.0f || t > far) continue;
        const vec3 dir = d / far, off = p - dir * t;
        if (glm::dot(off, off) > sq(b.r * 1.2f)) continue;
        const vec3 u = glm::normalize(glm::cross(dir, vec3(0.31f, 0.1f, 0.95f))), w = glm::cross(dir, u);
        const float x = std::abs(glm::dot(off, u)), z = std::abs(glm::dot(off, w)), hex = std::max(x, 0.5f * x + 0.866f * z);
        if (hex > b.r * std::min(1.0f, (far - t) / (2.2f * b.r) + 0.12f)) continue;
        const bool edge = std::max(x, 0.5f * x + 0.866f * z) > b.r - 1.3f && std::abs(x - (0.5f * x + 0.866f * z)) < 1.1f;
        const float band = noise({t * 0.8f, glm::dot(off, u), glm::dot(off, w)}, 9.0f, s + static_cast<u64>(i));
        if (b.kind == 1) return edge || band > 0.3f ? m.crystalPale : m.crystalGlow;
        return b.kind == 2 ? (edge ? m.crystalPale : m.crystal) : edge || band > 0.45f ? m.crystalPale : m.crystal;
    }
    // Druses on floor and walls between them.
    const float air = y < 14.0f ? 1.0f : 0.0f;
    if (air > 0.0f && F < -4.0f && !inPool(c, q) && !(q.z > 14.0f && q.z < 42.0f && out < 80.0f)) {
        const float cell = 13.0f;
        const vec2 g = glm::floor(vec2(q.x, q.z) / cell), at = (g + 0.3f + 0.4f * vec2(dice(i64(g.x), i64(g.y), 21, s), dice(i64(g.x), i64(g.y), 22, s))) * cell;
        const float k = dice(i64(g.x), i64(g.y), 23, s);
        if (k < 0.4f && flatNoise(at.x, at.y, 30.0f, s + 24) > -0.1f) {
            const float h = 4.0f + 24.0f * k, w = (1.2f + 4.0f * k) * (1.0f - y / h), ax = std::abs(q.x - at.x - 0.25f * y * (k > 0.2f ? 1.0f : -1.0f)), az = std::abs(q.z - at.y);
            if (y < h && ax + 0.6f * az < w + 0.4f) return k < 0.12f ? m.crystalGlow : k < 0.26f ? m.crystal : m.crystalPale;
        }
    }
    return KEEP;
}

MaterialId hermitGround(const CaveChamber& c, vec3 q, float air, float step, const HermitStyle& m) {
    const float wall = partition(c);
    const u64 s = c.seed;
    if (q.x < wall + 8.0f && q.y > -10.0f) { // the room: flags, smoothed walls with the marks of the chisel
        if (q.x < -c.half.x - 6.0f || air < -std::max(3.0f, step)) return KEEP;
        const vec3 r = roomLocal(c, q);
        if (q.x > wall - 0.5f && opening(r, 1.8f) && q.y > 0.0f) return m.trim; // frames
        if (q.y < 0.0f) {
            const float row = std::floor(r.z / 8.0f), u = r.x + 5.0f * pmod(row, 2.0f);
            return pmod(r.z, 8.0f) < 1.0f || pmod(u, 11.0f) < 1.0f ? m.wallDark : dice(cellOf(u, 11.0f), i64(row), 31, s) < 0.3f ? m.trim : m.floor;
        }
        return noise(q * vec3(1.0f, 2.2f, 1.0f), 5.0f, s + 32) > 0.38f ? m.wallDark : m.wall;
    }
    const float F = hallFloor(c, q), D = -c.depth + 4.0f;
    if (q.y < D && inPool(c, q) && F == D) { // a pool, as still as glass
        if (q.y >= D - 1.0f) return AIR;
        if (q.y >= D - 6.0f) return m.water;
        return m.crystalPale;
    }
    if (air < -std::max(3.0f, step)) return KEEP;
    const float out = q.x - wall - 8.0f;
    if (q.y < F && F > D + 0.5f && q.z > 17.0f && q.z < 36.0f && out > 10.0f && out < 70.0f) return dice(cellOf(q.x, 4.0f), cellOf(q.y, 2.0f), cellOf(q.z, 6.0f), s) < 0.35f ? m.stonesDark : m.stones;
    const float n = noise(q, 14.0f, s + 33) + 0.4f * noise(q, 5.0f, s + 34);
    return n > 0.62f ? m.crystalPale : n > -0.1f ? m.rock : m.rockDark;
}

// The stove burns and a kettle simmers while somebody lives here; in the hall drops fall on the beams and make them ring.
void hermitVoices(const CaveChamber& c, const HermitStyle& m, std::vector<ChamberVoice>& out) {
    using V = ChamberVoice::Kind;
    const float shift = partition(c) - ROOM_X; // from the frame of the room to that of the chamber
    if (c.state == 0) {
        addVoice(c, out, V::Fire, {5.5f + shift, 5.5f, ROOM_Z - 12.0f}, {5.5f + shift, 1.5f, ROOM_Z - 5.0f}, m.ember, 0.4f);
        addVoice(c, out, V::Kettle, {5.5f + shift, 10.0f, ROOM_Z - 12.0f}, {5.5f + shift, 8.5f, ROOM_Z - 6.5f}, m.iron, 0.3f);
    }
    const HermitLayout l = layHermitage(c);
    int rings = 0;
    for (int i = 0; i < l.n && rings < 9; ++i) {
        const HermitLayout::Beam& b = l.beam[i];
        const vec3 on = glm::floor(glm::mix(b.a, b.b, 0.35f + 0.3f * dice(i, 0, 61, c.seed))) + 0.5f;
        vec3 at = on; // where a drop from the ceiling hits it: straight up out of the crystal
        while (at.y < on.y + 30.0f && hermitAt(c, l, at, m) != KEEP) at.y += 1.0f;
        if (hermitAir(c, on) < 1.0f || hermitAir(c, at + vec3(0, 1, 0)) < 1.0f || hermitAt(c, l, at + vec3(0, 1, 0), m) != KEEP) continue;
        addVoice(c, out, V::Chime, at + vec3(0, 1, 0), at - vec3(0, 1, 0), 0, (b.r - 2.0f) / 8.0f);
        ++rings;
    }
    const vec2 pool = poolAt(c);
    const float D = 4.0f - c.depth;
    addVoice(c, out, V::DripPool, {pool.x + 4.0f, D, pool.y - 3.0f}, {pool.x + 4.0f, D - 2.0f, pool.y - 3.0f}, m.water, 0.7f);
}
} // namespace vox::chamber
