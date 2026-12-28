// What stands in the chambers (D-H34): shape of the rooms, treasury, mushroom garden, tomb of ice. Pure functions of the
// position, see CaveChambers.hpp for the frame. Lengths in voxels.
#include "world/ChamberKit.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {
using namespace chamber;
namespace {
// ------------------------------------------------------------------------------------------
// Rooms
// ------------------------------------------------------------------------------------------

constexpr float T1 = -30.0f, T2 = 50.0f, RISE = 8.0f, PATH = 9.0f; // terraces of the garden
float terrace(float x) { return x < T1 ? 0.0f : x < T2 ? RISE : 2.0f * RISE; }
float gardenFloor(const CaveChamber& c, float x, float z) {
    float f = terrace(x);
    if (std::abs(z) < PATH) // stairs
        for (const float t : {T1, T2})
            if (x < t && x >= t - 16.0f) f += 2.0f * std::floor((x - t + 20.0f) / 4.0f);
    const float e = outline(c, x, z);
    return e > 0.86f && std::abs(z) > 16.0f ? f + std::floor(90.0f * (e - 0.86f) + 1.5f * flatNoise(x, z, 9.0f, c.seed + 2)) : f;
}
float tombFloor(const CaveChamber& c, float x, float z) {
    const float e = outline(c, x, z), rough = glm::smoothstep(0.55f, 0.95f, e);
    const float way = (1.0f - glm::smoothstep(18.0f, 42.0f, std::abs(z))) * (1.0f - glm::smoothstep(-c.half.x + 24.0f, -c.half.x + 60.0f, x)); // level at the entrance
    return (1.0f - way) * std::max(rough * (10.0f * (e - 0.55f) / 0.45f + 4.0f * flatNoise(x, z, 14.0f, c.seed + 2)), 0.0f);
}

constexpr float VAULT = 46.0f, CORRIDOR = 30.0f, PASSAGE = 8.0f; // treasury: spring of the vault; corridor behind the wall
float vaultAt(const CaveChamber& c, float z) { return VAULT + 0.62f * std::sqrt(std::max(sq(c.half.z) - z * z, 0.0f)); }
float corridorAir(const CaveChamber& c, vec3 q) {
    if (q.x < -c.half.x - CORRIDOR || q.x > -c.half.x + 1.0f) return -1e6f;
    const float up = std::max(q.y - 17.0f, 0.0f);
    return std::min(PASSAGE - len(q.z, up), std::min(q.y, q.x + c.half.x + CORRIDOR));
}
float crackAir(const CaveChamber& c, vec3 q) {
    if (q.x > -c.half.x - CORRIDOR + 1.0f || q.x < -c.half.x - c.neck || q.y < 1.0f || q.y > 34.0f) return -1e6f;
    const float at = 3.0f * noise(vec3(0.0f, q.y, 0.0f), 7.0f, c.seed + 3) + 1.2f * noise(vec3(q.x, q.y, 0.0f), 5.0f, c.seed + 4) + (q.y - 14.0f) * 0.12f;
    const float half = 1.9f * std::sqrt(std::max(1.0f - sq((q.y - 13.0f) / 21.0f), 0.0f)) - 0.25f;
    return half - std::abs(q.z - at);
}
} // namespace

float chamberDepth(Kind kind) { return kind == Kind::Hermitage ? 32.0f : 0.0f; }

float chamberAir(const CaveChamber& c, vec3 q) {
    if (c.kind == Kind::Treasury) {
        const float room = std::min({c.half.x - std::abs(q.x), c.half.z - std::abs(q.z), q.y, vaultAt(c, q.z) - q.y});
        const bool open = q.x < -c.half.x - c.neck + c.wall + 1.0f;
        return std::max({room, corridorAir(c, q), crackAir(c, q), open ? neckAir(c, q, 11.0f, 24.0f) : -1e6f});
    }
    if (c.kind == Kind::Hermitage) return hermitAir(c, q);
    if (c.kind == Kind::Forest) return forestAir(c, q);
    const bool garden = c.kind == Kind::Garden;
    const float neck = neckAir(c, q, 13.0f, 27.0f);
    const float e = outline(c, q.x, q.z);
    if (e > 1.35f || q.y > c.half.y + 14.0f) return neck;
    const float ceiling = std::sqrt((garden ? sq(sq(e)) : e * e) + sq(std::max(q.y, 0.0f) / c.half.y));
    const float rough = (garden ? 3.5f : 4.5f) * noise(q, 17.0f, c.seed + 5) + 1.5f * noise(q, 6.0f, c.seed + 6);
    return std::max(neck, std::min((1.0f - ceiling) * c.half.y + rough, q.y - (garden ? gardenFloor(c, q.x, q.z) : tombFloor(c, q.x, q.z))));
}

namespace {
// ------------------------------------------------------------------------------------------
// Small things. q: x to the side, y up, z to the front
// ------------------------------------------------------------------------------------------

MaterialId mushroom(vec3 q, float h, float r, const GardenStyle::Species& s) { // stem and cap, gills below
    const float d = len(q.x, q.z), cap = std::max(0.62f * r, 1.6f), from = h - cap;
    if (q.y < 0.0f || q.y >= h) return KEEP;
    if (q.y >= from && sq(d / (r + 0.3f)) + sq((q.y - from) / (cap + 0.3f)) < 1.0f) return r > 3.5f && q.y < from + 1.0f && d < r - 1.2f ? s.gills : s.cap;
    return d < std::max(0.26f * r, 0.75f) * (1.0f + 0.35f * std::max(1.0f - 3.0f * q.y / h, 0.0f)) && q.y < from + 1.0f ? s.stem : KEEP;
}

// ------------------------------------------------------------------------------------------
// Mushroom garden
// ------------------------------------------------------------------------------------------

constexpr float CHANNEL = 16.5f, CHANNEL_HALF = 2.0f, BASIN_X = 126.0f, BASIN = 14.0f;
constexpr float BED_X[6] = {-101.0f, -63.0f, -7.0f, 27.0f, 73.0f, 107.0f}, BED_Z[2] = {39.0f, 73.0f};
constexpr float BED_HX = 14.0f, BED_HZ = 13.0f;
constexpr vec2 HOUSE(-86.0f, -60.0f), GRAVE(104.0f, -52.0f);

struct Bed {
    int nth = -1; // -1: none here
    float u = 0.0f, v = 0.0f;
};
Bed bedAt(const CaveChamber& c, float x, float z) {
    Bed b;
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < 2; ++j) {
            const float u = x - BED_X[i], v = std::abs(z) - BED_Z[j];
            if (std::abs(u) > BED_HX || std::abs(v) > BED_HZ) continue;
            const float side = z > 0.0f ? 1.0f : -1.0f;
            if ((side < 0.0f && (i < 2 || i == 5)) || (side > 0.0f && i < 2 && j == 0)) return b; // house, grave, racks
            for (const float e : {-1.0f, 1.0f})
                if (outline(c, BED_X[i] + e * BED_HX, side * (BED_Z[j] + BED_HZ)) > 0.88f) return b;
            return {i * 4 + j * 2 + (side > 0.0f ? 1 : 0), u, v};
        }
    return b;
}

MaterialId house(vec3 q, bool tidy, const GardenStyle& m, u64 seed) { // a hollow mushroom, the door towards +z
    const float d = len(q.x, q.z), a = std::atan2(q.z, q.x), ax = std::abs(q.x);
    const float cap = sq(d / 41.0f) + sq((q.y - 27.0f) / (q.y > 27.0f ? 25.0f : 5.0f));
    if (q.y >= 24.0f && cap < 1.0f) {
        if (q.y < 27.0f && d < 39.0f) return pmod(a * 24.0f, 1.0f) < 0.45f ? m.gills : m.stem;
        const vec3 p(q.x, q.y * 1.3f, q.z); // white flecks on the cap
        const vec3 g = glm::floor(p / 11.0f);
        const vec3 at = (g + 0.3f + 0.4f * vec3(dice(i64(g.x), i64(g.y), i64(g.z), seed), dice(i64(g.x), i64(g.y), i64(g.z), seed + 1), dice(i64(g.x), i64(g.y), i64(g.z), seed + 2))) * 11.0f;
        return cap > 0.86f && glm::length(p - at) < 3.4f ? m.giantDots : m.giantCap;
    }
    const float wall = 25.0f + 3.0f * std::exp(-q.y / 5.0f) + 1.2f * std::sin(a * 5.0f);
    if (q.y < 0.0f || q.y >= 25.0f || d >= wall + 2.0f) return KEEP;
    const float door = 6.0f, lintel = 15.0f + std::sqrt(std::max(sq(door) - q.x * q.x, 0.0f));
    if (q.z > 0.0f && ax < door + 2.0f && d > 19.0f) { // frame and door, standing open
        if (ax < door && q.y < lintel) return KEEP;
        if (q.y < 15.0f + std::sqrt(std::max(sq(door + 2.0f) - q.x * q.x, 0.0f))) return m.woodDark;
    }
    if (d >= wall) return KEEP;
    if (d >= 20.0f) {
        const float w = len(q.z, q.y - 14.0f);
        if (ax > 15.0f && w < 6.0f) return w > 4.5f ? m.woodDark : std::abs(q.z) < 0.6f || std::abs(q.y - 14.0f) < 0.6f ? m.woodDark : d > 22.0f && d < 23.5f ? m.window : KEEP; // round windows
        return m.stem;
    }
    if (q.y < 1.0f) return m.wood;
    // Bed under the back wall, table and stool, shelf, a rug.
    if (in(q, {-17, 1, -15}, {3, 9, -6})) {
        if (q.x < -16.0f && q.y < 9.0f) return m.woodDark;
        if (q.y < 5.0f) return q.y < 4.0f ? m.woodDark : m.basket;
        return q.y < 6.0f ? (q.x < -11.0f ? m.thread : m.cloth) : KEEP;
    }
    if (in(q, {8, 1, -6}, {17, 8, 6})) {
        if (q.y >= 7.0f) return m.wood;
        return std::abs(q.z) > 4.5f && (q.x < 9.5f || q.x > 15.5f) ? m.woodDark : KEEP;
    }
    if (in(q, {10, 8, -3}, {14, 11, 1})) return q.y < 9.0f || len(q.x - 12.0f, q.z + 1.0f) > 1.1f ? m.pot : KEEP; // a bowl
    if (in(q, {4, 1, -2}, {7, 5, 1})) return m.woodDark;
    if (in(q, {6, 9, -17}, {15, 20, -12})) return pmod(q.y - 9.0f, 5.0f) < 1.0f ? m.wood : pmod(q.x, 3.0f) < 2.0f && pmod(q.y - 9.0f, 5.0f) < 3.5f && dice(cellOf(q.x, 3.0f), cellOf(q.y - 9.0f, 5.0f), 0, seed) < 0.75f ? m.pot : KEEP;
    if (in(q, {-1.5f, 18, -1.5f}, {1.5f, 24, 1.5f})) return q.y >= 21.0f ? m.iron : tidy ? m.lamp : m.ash;
    if (q.y < 2.0f && len(q.x + 2.0f, q.z - 4.0f) < 8.0f) return pmod(len(q.x + 2.0f, q.z - 4.0f), 3.0f) < 1.0f ? m.thread : m.cloth;
    return KEEP;
}

MaterialId gardenAt(const CaveChamber& c, vec3 q, const GardenStyle& m) {
    const float az = std::abs(q.z), T = terrace(q.x), y = q.y - T;
    const bool tidy = c.state == 0;
    const u64 s = c.seed;
    if (y > 54.0f || (y > 36.0f && q.x > -40.0f)) return KEEP; // nothing is that high
    // The spring: out of the back wall into a basin.
    if (q.x > BASIN_X && az < 3.0f + 0.6f * noise(q, 4.0f, s + 11) && q.x > c.half.x * 0.9f - 6.0f - 0.0045f * sq(y - 34.0f) && q.x < c.half.x * 0.9f - 3.0f && y > -1.0f && y < 34.0f) return m.fall;
    // House.
    if (const vec3 p(q.x - HOUSE.x, q.y, q.z - HOUSE.y); len(p.x, p.z) < 42.0f && q.y < 53.0f)
        if (const MaterialId v = house(p, tidy, m, s + 12); v != KEEP) return v;
    // Beds.
    if (const Bed b = y < 32.0f && az > 25.0f ? bedAt(c, q.x, q.z) : Bed{}; b.nth >= 0) {
        const float au = std::abs(b.u), av = std::abs(b.v);
        const bool rim = au > BED_HX - 1.5f || av > BED_HZ - 1.5f, post = au > BED_HX - 2.5f && av > BED_HZ - 2.5f;
        if (y < (post ? 7.0f : 5.0f) && (rim || post)) return !tidy && !post && dice(cellOf(b.u, 9.0f), cellOf(b.v, 9.0f), b.nth, s) < 0.25f && y > 2.0f ? KEEP : post ? m.woodDark : y >= 4.0f ? m.wood : pmod(y, 4.0f) < 3.0f ? m.wood : m.woodDark;
        if (rim) return KEEP;
        const float soil = 4.0f + 0.9f * std::sin(b.v * 0.9f) * (tidy ? 1.0f : 0.3f) + 0.5f * flatNoise(q.x, q.z, 4.0f, s + 13);
        if (y < soil) return dice(cellOf(q.x, 1.0f), cellOf(q.y, 1.0f), cellOf(q.z, 1.0f), s) < 0.3f ? m.soilDark : m.soil;
        const float kind = dice(b.nth, 1, 7, s);
        const size_t n = std::min(static_cast<size_t>(kind * static_cast<float>(m.species.size())), m.species.size() - 1);
        const GardenStyle::Species& sp = m.species[n];
        const float form = dice(b.nth, 2, 7, s), grown = tidy ? dice(b.nth, 3, 7, s) : 1.0f; // small, medium, a few large ones
        const float cell = form < 0.45f ? 5.0f : form < 0.8f ? 8.0f : 12.5f;
        const vec2 g = glm::floor(vec2(b.u, b.v) / cell);
        const i64 gx = static_cast<i64>(g.x), gz = static_cast<i64>(g.y);
        if (dice(gx, gz, b.nth, s + 14) > (tidy ? 0.92f : 0.8f)) return KEEP;
        const vec2 at = (g + 0.5f + 0.16f * (vec2(dice(gx, gz, 1, s + b.nth), dice(gx, gz, 2, s + b.nth)) - 0.5f)) * cell;
        if (std::abs(at.x) > BED_HX - 1.5f || std::abs(at.y) > BED_HZ - 1.5f) return KEEP;
        const float size = (0.75f + 0.35f * dice(gx, gz, 3, s + b.nth)) * (0.55f + 0.45f * grown) * (tidy ? 1.0f : 1.15f);
        return mushroom({b.u - at.x, y - soil + 0.5f, b.v - at.y}, (cell < 6.0f ? 7.0f : cell < 9.0f ? 11.0f : 21.0f) * size, 0.52f * cell * std::min(size, 1.0f), sp);
    }
    // Drying racks: poles, rods and strings of caps.
    if (q.x > -122.0f && q.x < -46.0f && q.z > 25.0f && q.z < 56.0f && y < 28.0f) {
        const float row = std::floor((q.z - 25.0f) / 11.0f), v = q.z - 25.0f - 11.0f * row - 5.0f, u = pmod(q.x + 122.0f, 25.0f);
        const bool fallen = !tidy && dice(static_cast<i64>(row), cellOf(q.x + 122.0f, 25.0f), 5, s) < 0.45f;
        if (row < 3.0f && !fallen) {
            if ((u < 2.0f || q.x > -48.0f) && std::abs(v) < 1.0f) return m.woodDark;
            const float h = pmod(y, 9.0f);
            if (y > 6.0f && std::abs(v) < 0.6f && h >= 8.0f) return m.wood;
            const float along = pmod(q.x, 4.0f);
            const i64 nth = cellOf(q.x, 4.0f), level = cellOf(y, 9.0f);
            const float drop = 2.5f + 3.0f * dice(nth, level, static_cast<i64>(row), s + 15);
            if (u > 3.0f && u < 24.0f && y > 8.0f && std::abs(v) < 1.6f && along < 3.0f && h < 8.0f && h > 8.0f - drop && dice(nth, level, static_cast<i64>(row), s + 16) < (tidy ? 0.85f : 0.4f))
                return along >= 1.0f && along < 2.0f && std::abs(v) < 0.6f && h > 9.0f - drop + 1.0f ? m.thread : h < 8.0f - drop + 2.0f ? m.species[static_cast<size_t>(dice(nth, level, 3, s) * 2.99f) % m.species.size()].cap : KEEP;
        } else if (row < 3.0f && y < 2.0f && std::abs(v + 0.12f * (u - 12.0f)) < 1.0f) return m.woodDark;
    }
    // Along the path: lamps in jars, small bridges over the channels.
    for (const float lx : {-124.0f, -52.0f, 12.0f, 90.0f}) {
        const vec3 p(q.x - lx, y, az - 11.5f);
        if (std::max(std::abs(p.x), std::abs(p.z)) > 3.0f || y > 26.0f) continue;
        if (y < 18.0f) {
            if (std::max(std::abs(p.x), std::abs(p.z)) < 1.0f) return m.woodDark;
        } else if (len(p.x, p.z) < 2.6f) return y < 19.0f || y >= 24.0f ? m.iron : dice(static_cast<i64>(lx), q.z > 0.0f, 6, s) < (tidy ? 0.9f : 0.12f) ? m.lamp : m.ash;
    }
    if (std::abs(az - CHANNEL) < CHANNEL_HALF + 3.0f && y < 1.0f && y >= 0.0f)
        for (const float bx : {-44.0f - 38.0f, 10.0f, 90.0f})
            if (std::abs(q.x - bx) < 5.0f && std::abs(q.x - T1) > 6.0f) return pmod(q.x, 3.0f) < 2.4f ? m.wood : m.woodDark;
    if (y >= 0.0f && y < 2.0f && q.x > BASIN_X - BASIN - 3.0f) // rim of the basin
        if (const float d = len(q.x - BASIN_X, q.z); d >= BASIN && d < BASIN + 3.0f && std::abs(az - CHANNEL) > CHANNEL_HALF) return dice(cellOf(std::atan2(q.z, q.x - BASIN_X), 0.25f), 0, 8, s) < 0.4f ? m.stonesDark : m.stones;
    // Grave with a stone, a flower and a light.
    if (const vec3 p(q.x - GRAVE.x, y, q.z - GRAVE.y); std::abs(p.x) < 14.0f && std::abs(p.z) < 9.0f && y < 14.0f) {
        if (std::abs(p.x - 11.0f) < 1.6f && y < 9.0f + std::sqrt(std::max(16.0f - p.z * p.z, 0.0f)) && std::abs(p.z) < 4.5f) return p.x < 10.5f && ((std::abs(p.z) < 0.7f && y > 4.0f && y < 11.0f) || (y > 7.0f && y < 8.5f && std::abs(p.z) < 2.6f)) ? m.stonesDark : m.stones;
        const float mound = egg(p, {-1.0f, 0.0f, 0.0f}, {10.0f, 4.5f, 6.0f});
        if (mound < 0.0f) return mound > -1.0f && noise(p, 3.0f, s + 17) > 0.0f ? m.moss : m.soil;
        if (mound < 1.6f && y > 0.0f && std::max(std::abs(p.x), std::abs(p.y)) > 9.0f && std::abs(pmod(std::atan2(p.z, p.x) * 3.0f, 1.0f)) < 0.7f) return m.stones;
        if (const float f = len(p.x - 3.0f, p.z); y < 10.0f && f < 2.4f) return f < 0.7f ? (y >= 8.0f ? m.lamp : m.moss) : y >= 8.0f && y < 9.0f && (std::abs(p.x - 3.0f) < 0.7f || std::abs(p.z) < 0.7f) ? m.flower : KEEP;
        if (in(p, {6, 0, 5}, {9, 4, 8})) return y < 3.0f ? m.lamp : m.iron;
    }
    // Barrels, baskets of the last harvest, tools.
    for (const vec2 at : {vec2(-52.0f, -33.0f), vec2(-44.0f, -39.0f), vec2(-120.0f, 62.0f)})
        if (const MaterialId v = barrel({q.x - at.x, y, q.z - at.y}, 5.0f, 12.0f, m.wood, m.iron, dice(static_cast<i64>(at.x), 0, 9, s) < 0.5f ? m.water : m.woodDark); v != KEEP) return v;
    for (const vec2 at : {vec2(-44.0f, 30.0f), vec2(-122.0f, -24.0f), vec2(10.0f, 60.0f), vec2(90.0f, 24.0f), vec2(-45.0f, 74.0f)}) {
        const vec3 p(q.x - at.x, y, q.z - at.y);
        const float d = len(p.x, p.z), r = 3.4f + 0.25f * y;
        if (y < 0.0f || y >= 7.0f || d >= r) continue;
        if (y < 5.0f) return pmod(q.x + q.y + q.z, 3.0f) < 1.0f ? m.woodDark : m.basket;
        return tidy && y < 5.8f + 1.2f * dice(cellOf(q.x, 2.0f), cellOf(q.z, 2.0f), 4, s) ? m.species[static_cast<size_t>(std::abs(at.x)) % m.species.size()].cap : KEEP;
    }
    if (limb(q, {-58.5f, 1.0f, -29.5f}, {-55.0f, 21.0f, -31.5f}, 0.7f, 0.7f) < 0.0f) return m.wood; // hoe
    if (in(q, {-62.0f, 0.0f, -31.0f}, {-58.0f, 1.5f, -28.0f})) return m.iron;
    // Overgrown: mushrooms all over the place, spread from the beds.
    if (y < 16.0f && flatNoise(q.x, q.z, 26.0f, s + 18) > (tidy ? 0.55f : 0.05f) && outline(c, q.x, q.z) < 0.97f) {
        const float cell = 9.0f, floor = gardenFloor(c, q.x, q.z);
        const vec2 g = glm::floor(vec2(q.x, q.z) / cell), at = (g + 0.35f + 0.3f * vec2(dice(i64(g.x), i64(g.y), 1, s), dice(i64(g.x), i64(g.y), 2, s))) * cell;
        const float r = dice(i64(g.x), i64(g.y), 3, s);
        if (r < 0.5f && std::abs(at.y) > (tidy ? 25.0f : 8.0f) && std::abs(std::abs(at.y) - CHANNEL) > CHANNEL_HALF + 3.0f && len(at.x - BASIN_X, at.y) > BASIN + 5.0f && len(at.x - HOUSE.x, at.y - HOUSE.y) > 32.0f && gardenFloor(c, at.x, at.y) == floor && bedAt(c, at.x, at.y).nth < 0) return mushroom({q.x - at.x, q.y - floor, q.z - at.y}, 4.0f + 16.0f * r, 1.4f + 4.0f * r, m.species[static_cast<size_t>(dice(cellOf(q.x, 50.0f), cellOf(q.z, 50.0f), 5, s) * 0.999f * static_cast<float>(m.species.size()))]);
    }
    return KEEP;
}

// The ground: depth = below the floor (0..), the channels with their water are cut into it.
MaterialId gardenGround(const CaveChamber& c, vec3 q, float depth, const GardenStyle& m) {
    const float az = std::abs(q.z), y = q.y - terrace(q.x), d = len(q.x - BASIN_X, q.z);
    const float side = std::abs(az - CHANNEL);
    const bool run = q.x < BASIN_X && q.x > -128.0f, basin = d < BASIN;
    if (y < 0.0f && ((run && side < CHANNEL_HALF) || basin)) { // the terraces stand at even heights, so does the water
        const float deep = basin ? 7.0f : 4.0f;
        if (y >= -1.0f) return AIR;
        if (y >= -deep) return m.water;
    }
    if (y >= -9.0f && ((run && side < CHANNEL_HALF + 2.0f) || d < BASIN + 2.5f)) return dice(cellOf(q.x, 4.0f), cellOf(q.y, 3.0f), cellOf(q.z, 3.0f), c.seed) < 0.35f ? m.stonesDark : m.stones;
    for (const float t : {T1, T2}) // dry walls of the terraces, stairs
        if (q.x >= t - (az < PATH ? 18.0f : 0.0f) && q.x < t + 4.0f && outline(c, q.x, q.z) < 0.95f) {
            const float course = std::floor(q.y / 3.0f);
            return dice(cellOf(q.z + 3.0f * pmod(course, 2.0f), 6.0f), static_cast<i64>(course), cellOf(q.x, 5.0f), c.seed) < 0.35f ? m.stonesDark : m.stones;
        }
    if (depth < 2.0f) {
        if (az < PATH - 1.0f + flatNoise(q.x, q.z, 6.0f, c.seed + 21)) return m.path;
        if (outline(c, q.x, q.z) < 0.9f) return flatNoise(q.x, q.z, 13.0f, c.seed + 22) > (c.state ? -0.1f : 0.3f) ? m.moss : flatNoise(q.x, q.z, 5.0f, c.seed + 23) > 0.3f ? m.soilDark : m.path;
    }
    return KEEP;
}
// Falls of the channels at the terraces, in the air of the lower one.
bool channelFall(vec3 q) {
    if (std::abs(std::abs(q.z) - CHANNEL) >= CHANNEL_HALF) return false;
    for (const float t : {T1, T2})
        if (q.x >= t - 2.0f && q.x < t && q.y < terrace(t + 1.0f) - 1.0f && q.y >= terrace(t - 3.0f) - 1.0f) return true;
    return false;
}

// ------------------------------------------------------------------------------------------
// Tomb of ice
// ------------------------------------------------------------------------------------------

struct Block { // hewn by nobody: a polyhedron around an ellipsoid
    vec3 middle, size;
    vec3 normal[18];
    float at[18];
};
Block blockOf(const CaveChamber& c) {
    Block b;
    b.size = c.state == 0 ? vec3(48, 62, 84) : c.state == 1 ? vec3(64, 62, 66) : vec3(46, 66, 50);
    b.middle = {0.0f, 40.0f, c.state == 0 ? 6.0f : 0.0f};
    for (int i = 0; i < 18; ++i) {
        const float y = 1.0f - (static_cast<float>(i) + 0.5f) / 18.0f * 1.35f, a = 2.399963f * static_cast<float>(i) + 6.0f * dice(i, 0, 1, c.seed) * 0.15f + static_cast<float>(c.seed & 63) * 0.1f;
        const float r = std::sqrt(std::max(1.0f - y * y, 0.0f));
        b.normal[i] = glm::normalize(vec3(r * std::cos(a), y, r * std::sin(a)));
        b.at[i] = glm::length(b.normal[i] * b.size) * (0.9f + 0.1f * dice(i, 0, 2, c.seed));
    }
    return b;
}
float blockAt(const Block& b, vec3 q) { // < 0 inside
    float d = -1e6f;
    for (int i = 0; i < 18; ++i) d = std::max(d, glm::dot(q - b.middle, b.normal[i]) - b.at[i]);
    return d;
}

// Mammoth, about to walk on: z to its head, y up from its soles.
MaterialId mammoth(vec3 q, const TombStyle& m, u64 seed) {
    const float ax = std::abs(q.x);
    const vec3 a(ax, q.y, q.z);
    // Tusks: out, forward and in again.
    constexpr vec3 tusk[5] = {{5, 45, 35}, {10, 33, 43}, {14, 26, 54}, {13, 27, 66}, {7, 34, 74}};
    for (int i = 0; i < 4; ++i)
        if (limb(a, tusk[i], tusk[i + 1], 3.0f - 0.5f * static_cast<float>(i), 2.5f - 0.5f * static_cast<float>(i)) < 0.0f) return m.ivory;
    if (egg(a, {8.6f, 55.5f, 35.5f}, {1.6f, 1.6f, 1.6f}) < 0.0f) return m.eye;
    constexpr vec3 trunk[6] = {{0, 48, 38}, {0, 36, 45}, {0, 24, 45}, {0, 14, 47}, {0, 8, 53}, {0, 9, 58}};
    for (int i = 0; i < 5; ++i)
        if (float t = 0.0f; limb(q, trunk[i], trunk[i + 1], 6.2f - 0.85f * static_cast<float>(i), 5.4f - 0.85f * static_cast<float>(i), &t) < 0.0f) return pmod(q.y + 0.4f * q.z, 4.0f) < 1.0f ? m.furDark : m.skin;
    float d = std::min({egg(q, {0, 40, -4}, {17, 17, 27}), egg(q, {0, 50, 8}, {13, 14, 15}), egg(q, {0, 36, -22}, {15, 17, 13})});
    d = std::min({d, egg(q, {0, 52, 29}, {11, 13, 11}), egg(q, {0, 64, 27}, {7.5f, 7, 7.5f}), egg(a, {12.5f, 51, 26}, {2.2f, 7, 5.5f})});
    float legs = std::min({limb(a, {9, 28, 13}, {9, 3, 16}, 7.5f, 5.8f), limb(a, {9, 28, -20}, {9, 3, -22}, 8.0f, 6.0f)});
    if (q.x > 0.0f && q.z > 4.0f) legs = std::min(limb(a, {9, 28, 13}, {9.5f, 17, 27}, 7.5f, 6.2f), limb(a, {9.5f, 17, 27}, {9.5f, 6, 23}, 6.0f, 5.6f)); // one lifted
    // The coat hangs down in strands.
    const float strand = noise(vec3(q.x, 0.15f * q.y, q.z), 3.2f, seed), hem = 17.0f + 7.0f * strand + 0.012f * sq(q.z + 4.0f);
    const bool coat = q.y > hem && q.y < 42.0f && egg({q.x, 40.0f, q.z}, {0, 40, -4}, {17.0f, 17.0f, 32.0f}) < 0.5f && ax > 6.0f;
    const bool beard = q.y > 34.0f + 5.0f * strand && q.y < 50.0f && ax < 7.0f && q.z > 24.0f && q.z < 36.0f;
    if (std::min(d + 1.2f * strand, legs) < 0.0f || coat || beard) {
        if (legs < 0.0f && q.y < 3.0f) return pmod(std::atan2(q.z - (q.z > 0.0f ? 16.0f : -22.0f), ax - 9.0f) * 1.6f, 1.0f) < 0.7f ? m.furDark : m.ivory; // toes
        return strand > 0.12f || (q.y > 60.0f && strand > -0.3f) ? m.furDark : m.fur;
    }
    if (q.z < -34.0f && limb(q, {0, 44, -34}, {0, 24, -40}, 2.0f, 1.2f) < 0.0f) return m.furDark;
    return KEEP;
}

// Lindworm coiled around itself, its head raised.
vec3 wormAt(float t) { // 0 tail .. 1 back of the head
    if (t < 0.78f) {
        const float u = t / 0.78f, a = -1.2f + 4.4f * PI * u, r = 44.0f - 19.0f * u + 4.0f * std::sin(2.6f * a);
        return {r * std::cos(a), 9.0f + 27.0f * u * u, r * std::sin(a)};
    }
    const float u = (t - 0.78f) / 0.22f, a = -1.2f + 4.4f * PI;
    const vec3 from = {25.0f * std::cos(a) + 4.0f * std::sin(2.6f * a) * std::cos(a), 36.0f, (25.0f + 4.0f * std::sin(2.6f * a)) * std::sin(a)};
    const vec3 p1 = from + vec3(-std::sin(a), 0.35f, std::cos(a)) * 26.0f, p2(12.0f, 72.0f, 2.0f), p3(-9.0f, 74.0f, 0.0f);
    const float v = 1.0f - u;
    return from * (v * v * v) + p1 * (3.0f * v * v * u) + p2 * (3.0f * v * u * u) + p3 * (u * u * u);
}
float wormRadius(float t) { return t < 0.5f ? 1.2f + 9.3f * std::sqrt(t / 0.5f) : 10.5f - 5.0f * glm::smoothstep(0.6f, 0.95f, t); }
constexpr int COILS = 84;
struct Worm {
    vec3 at[COILS + 1];
};
Worm layWorm() {
    Worm w;
    for (int i = 0; i <= COILS; ++i) w.at[i] = wormAt(static_cast<float>(i) / COILS);
    return w;
}
MaterialId lindworm(vec3 q, const Worm& w, const TombStyle& m) {
    { // the head looks to -x, towards the entrance
        const vec3 h = q - w.at[COILS], a(-h.x, h.y, std::abs(h.z));
        if (a.x > -12.0f && a.x < 34.0f && a.z < 14.0f && std::abs(a.y) < 24.0f) {
            if (egg(a, {7.0f, 4.2f, 4.9f}, {2.2f, 1.8f, 1.6f}) < 0.0f) return m.eye;
            if (limb(a, {-1, 5, 4}, {-12, 13, 7}, 2.2f, 1.5f) < 0.0f || limb(a, {-12, 13, 7}, {-19, 22, 6}, 1.5f, 0.6f) < 0.0f) return m.horn;
            if (limb(a, {-2, -1, 6}, {-10, 0, 11}, 1.4f, 0.7f) < 0.0f || limb(a, {-2, -4, 5}, {-8, -6, 9}, 1.2f, 0.6f) < 0.0f) return m.horn;
            const float jaw = -3.0f - 0.32f * std::max(a.x - 2.0f, 0.0f); // the mouth stands open
            const float upper = std::min(egg(a, {2, 1.5f, 0}, {10, 7, 7}), limb(a, {4, 1, 0}, {23, -0.5f, 0}, 5.6f, 3.4f));
            const float lower = limb(a, {0, -5, 0}, {19, -11.5f, 0}, 4.2f, 2.4f);
            if (a.x > 8.0f && a.x < 24.0f && a.z > 1.5f && a.z < 4.6f && pmod(a.x, 4.0f) < 1.7f && (std::abs(a.y + 4.0f) < 2.4f || (a.y > jaw - 3.0f && a.y < jaw))) return m.horn; // teeth
            if (upper < 0.0f && (a.x < 5.0f || a.y > -3.4f)) return egg(a, {23, 2, 2}, {1.5f, 1.2f, 1}) < 0.0f || a.y > 5.5f ? m.scaleDark : m.scale;
            if (lower < 0.0f) return a.y < -8.0f - 0.3f * a.x ? m.belly : m.scale;
        }
    }
    float best = 0.0f;
    MaterialId v = KEEP;
    for (int i = 0; i < COILS; ++i) {
        const vec3 a = w.at[i], b = w.at[i + 1], d = b - a;
        const float t = std::clamp(glm::dot(q - a, d) / glm::dot(d, d), 0.0f, 1.0f), s = (static_cast<float>(i) + t) / COILS, r = wormRadius(s);
        const vec3 o = q - a - d * t;
        const float l = glm::length(o);
        if (l > r + 6.0f) continue;
        const float along = (static_cast<float>(i) + t) * 4.6f;
        const vec3 dir = glm::normalize(d), across = glm::normalize(glm::cross(dir, vec3(0, 1, 0))), up = glm::cross(across, dir);
        const float side = glm::dot(o, across), high = glm::dot(o, up);
        if (l >= r) { // crest of spines
            if (v == KEEP && std::abs(side) < 1.1f && high > 0.0f && l < r + 5.5f * (1.0f - pmod(along, 7.0f) / 7.0f) && s > 0.12f) v = m.horn;
            continue;
        }
        if (l / r - 1.0f >= best) continue;
        best = l / r - 1.0f;
        if (high < -0.55f * r) v = pmod(along, 4.0f) < 1.0f ? m.scaleDark : m.belly;
        else {
            const float ring = std::atan2(side, high) * 3.2f, row = std::floor(along / 3.0f);
            v = pmod(ring + 0.5f * pmod(row, 2.0f), 1.0f) < 0.3f || pmod(along, 3.0f) < 0.8f ? m.scaleDark : m.scale;
        }
    }
    return v;
}

struct TombLayout {
    Block block;
    Worm worm;
    vec3 notch; // where somebody dug
};
TombLayout layTomb(const CaveChamber& c) {
    TombLayout t{blockOf(c), layWorm(), {}};
    vec3 p(-140.0f, 17.0f, -18.0f); // from the entrance side
    while (blockAt(t.block, p) > 0.0f && p.x < 0.0f) p.x += 1.0f;
    t.notch = p;
    return t;
}

MaterialId tombAt(const CaveChamber& c, const TombLayout& t, vec3 q, const TombStyle& m) {
    const u64 s = c.seed;
    const float d = blockAt(t.block, q) + 0.7f * noise(q, 8.0f, s + 31);
    if (d < 7.0f) {
        const float hole = glm::length((q - t.notch) * vec3(1.0f, 0.8f, 1.0f)) - 13.0f + 2.5f * noise(q, 4.0f, s + 32);
        if (d < 0.0f && hole > 0.0f) {
            MaterialId v = KEEP;
            if (d < -2.5f) {
                if (c.state == 0) v = mammoth({q.x * 0.985f + 0.17f * (q.y - 40.0f), q.y - 5.0f - 0.03f * q.z, q.z + 14.0f}, m, s);
                else if (c.state == 1) v = lindworm(q - vec3(4.0f, 0.0f, 0.0f), t.worm, m);
                else v = dwarf::statue({q.z, q.y + 5.0f, -q.x}, m.giant, false, s);
            }
            if (v != KEEP) return v;
            if (q.y < 4.0f && d > -10.0f) return m.iceDeep; // it stands on old ice
            for (int k = 0; k < 7; ++k) { // small crystals grew into its foot, they light what stands there from below
                const float a = 0.45f + 2.0f * PI / 7.0f * static_cast<float>(k);
                const vec3 at(t.block.middle.x + 0.74f * t.block.size.x * std::cos(a), 3.0f, t.block.middle.z + 0.74f * t.block.size.z * std::sin(a));
                if (d < -2.0f && limb(q, at, at + vec3(3.0f * std::cos(a), 7.0f + 5.0f * dice(k, 0, 37, s), 3.0f * std::sin(a)), 2.2f, 0.9f) < 0.0f) return m.crystal;
            }
            // Cracks and veils of frost: thin sheets, most of them near the surface.
            const float sheet = std::abs(noise(q, 30.0f, s + 33)), far = -d;
            if (sheet < 0.007f && far < 9.0f && noise(q, 9.0f, s + 34) > 0.45f) return m.crack;
            if (hole < 1.3f && noise(q, 3.0f, s + 36) > 0.35f) return m.crack;
            return m.clear;
        }
        if (c.state == 0 && d < 7.0f && q.z > 40.0f) // a tip of a tusk has melted free
            if (const MaterialId v = mammoth({q.x * 0.985f + 0.17f * (q.y - 40.0f), q.y - 5.0f - 0.03f * q.z, q.z + 14.0f}, m, s); v == m.ivory) return v;
        if (d < 0.0f) { // in the notch: a pick left behind
            if (limb(q, t.notch + vec3(-9, -5, 3), t.notch + vec3(5, 2, 0), 0.8f, 0.8f) < 0.0f) return m.wood;
            if (limb(q, t.notch + vec3(3, 7, 1), t.notch + vec3(6, -4, 0), 1.0f, 0.8f) < 0.0f) return m.iron;
        }
    }
    const float floor = tombFloor(c, q.x, q.z), y = q.y - floor;
    // Clusters of crystals along the wall, one behind the block throws light through it.
    for (int i = 0; i < 9; ++i) {
        const float a = 0.55f + (2.0f * PI - 1.1f) * (static_cast<float>(i) + 0.6f * (dice(i, 1, 3, s) - 0.5f)) / 8.0f + PI;
        const vec2 at = vec2(std::cos(a) * c.half.x, std::sin(a) * c.half.z) * (0.84f / std::max(outline(c, std::cos(a) * c.half.x, std::sin(a) * c.half.z), 0.7f));
        const vec3 p(q.x - at.x, q.y - tombFloor(c, at.x, at.y), q.z - at.y);
        if (len(p.x, p.z) > 20.0f || p.y > 34.0f) continue;
        for (int k = 0; k < 5; ++k) {
            const float b = 1.3f * static_cast<float>(k) + 6.0f * dice(i, k, 4, s), tall = (k == 0 ? 27.0f : 14.0f) * (0.6f + 0.5f * dice(i, k, 5, s)), lean = k == 0 ? 0.15f : 0.55f;
            const vec3 foot(3.5f * std::cos(b), -3.0f, 3.5f * std::sin(b)), tip = foot + vec3(std::cos(b) * lean, 1.0f, std::sin(b) * lean) * tall;
            float u = 0.0f;
            if (limb(p, foot, tip, k == 0 ? 3.6f : 2.4f, k == 0 ? 2.6f : 1.4f, &u) < 0.0f && glm::length(p - tip) > 0.5f) return k == 0 && i == 4 && u > 0.3f && u < 0.8f ? m.light : u > 0.25f ? m.crystal : m.iceLight;
        }
    }
    // Stumps of ice on the floor, icicles below the ceiling.
    if (d > 26.0f && outline(c, q.x, q.z) > 0.6f && (q.x > -40.0f || std::abs(q.z) > 50.0f)) {
        const float cell = 19.0f;
        const vec2 g = glm::floor(vec2(q.x, q.z) / cell), at = (g + 0.3f + 0.4f * vec2(dice(i64(g.x), i64(g.y), 11, s), dice(i64(g.x), i64(g.y), 12, s))) * cell;
        const float r = dice(i64(g.x), i64(g.y), 13, s), away = len(q.x - at.x, q.z - at.y);
        if (r < 0.4f && away < (3.0f + 6.0f * r) * (1.0f - y / (10.0f + 50.0f * r))) return y < 2.0f ? m.frost : noise(q, 5.0f, s + 35) > 0.2f ? m.iceLight : m.ice;
    }
    if (q.y > 0.45f * c.half.y && d > 10.0f) {
        const float cell = 13.0f;
        const vec2 g = glm::floor(vec2(q.x, q.z) / cell), at = (g + 0.3f + 0.4f * vec2(dice(i64(g.x), i64(g.y), 14, s), dice(i64(g.x), i64(g.y), 15, s))) * cell;
        const float r = dice(i64(g.x), i64(g.y), 16, s), away = len(q.x - at.x, q.z - at.y);
        if (r < 0.55f && away < 4.0f) {
            const float e = outline(c, at.x, at.y), top = e < 1.0f ? c.half.y * std::sqrt(1.0f - e * e) : 0.0f, down = top + 5.0f - q.y, l = 12.0f + 44.0f * r;
            if (down < l && away < (1.4f + 4.0f * r) * (1.0f - down / l) + 0.3f) return r < 0.2f ? m.ice : m.iceLight;
        }
    }
    // What the diggers left: ladder at the notch, chunks of ice, a crate, a lamp gone out, one of them.
    const vec3 p = q - t.notch;
    {
        const vec3 e(p.x + 14.0f - 0.32f * q.y, q.y, p.z - 9.0f);
        if (q.y < 34.0f && std::abs(e.x) < 0.9f && std::abs(e.z) < 4.5f && (std::abs(e.z) > 3.2f || pmod(q.y, 4.0f) < 1.0f)) return m.wood;
    }
    for (int i = 0; i < 9; ++i) {
        const vec3 at(-16.0f - 14.0f * dice(i, 1, 21, s), 0.0f, -22.0f + 40.0f * dice(i, 2, 21, s) - 6.0f), r = vec3(2.0f + 3.0f * dice(i, 3, 21, s));
        const vec3 b = glm::abs(vec3(p.x - at.x + 0.3f * q.y, q.y - 0.8f * r.y, p.z - at.z));
        if (std::max({b.x + 0.4f * b.z, b.y, b.z}) < r.x) return i % 3 ? m.clear : m.iceLight;
    }
    if (in(p, {-34, -17, -38}, {-22, -8, -29})) { // crate
        const bool edge = (p.x < -33.0f || p.x >= -23.0f) + (q.y < 1.0f || q.y >= 8.0f) + (p.z < -37.0f || p.z >= -30.0f) >= 2;
        return edge ? m.iron : pmod(q.y, 3.0f) < 1.0f || p.x < -33.0f ? m.wood : m.cloth;
    }
    if (in(p, {-30, -8, -36}, {-26, -2, -32})) return q.y < 10.0f || q.y >= 14.0f ? m.iron : m.frost;
    if (const vec3 b(p.z + 52.0f, q.y - floor, p.x + 26.0f); std::abs(b.x) < 9.0f && std::abs(b.z) < 15.0f && b.y < 18.0f && c.half.z > 130.0f) {
        bool eye = false;
        if (skeleton({b.z * -0.7f + b.x * 0.7f, b.y, b.z * 0.7f + b.x * 0.7f}, eye)) return eye ? m.iron : b.y > 15.0f || (b.y > 5.0f && b.y < 10.0f && noise(b, 3.0f, s) > 0.0f) ? m.cloth : m.bone;
    }
    return KEEP;
}
MaterialId tombSkin(const CaveChamber& c, vec3 q, float air, const TombStyle& m) { // floor and walls
    const bool floor = q.y < tombFloor(c, q.x, q.z) + 0.01f;
    const float n = noise(q, 21.0f, c.seed + 41) + 0.35f * noise(q, 6.0f, c.seed + 42);
    if (air > -1.5f && (floor ? n > 0.25f : n > 0.5f)) return m.frost;
    if (q.x < -c.half.x - 8.0f && n > 0.15f) return KEEP; // bare rock in the passage
    const float band = pmod(q.y + 7.0f * noise(q, 40.0f, c.seed + 43), 17.0f);
    return floor ? (n > -0.15f ? m.iceDeep : m.ice) : band < 3.0f ? m.iceLight : band < 5.0f ? m.iceDeep : m.ice;
}

// ------------------------------------------------------------------------------------------
// Treasury
// ------------------------------------------------------------------------------------------

struct Hoard {
    vec4 heap[14]; // x, z, radius, height
    int n = 0;
};
constexpr float DAIS = 62.0f, PILLAR_Z = 31.0f, STATUE = 0.7f;
constexpr float PILLARS[3] = {-70.0f, -28.0f, 14.0f};
Hoard layHoard(const CaveChamber& c) {
    Hoard h;
    Rng rng(hashCombine(c.seed, 0x601D));
    for (int i = 0; i < 12; ++i) {
        const float side = i & 1 ? 1.0f : -1.0f, r = rng.range(11.0f, 22.0f);
        h.heap[h.n++] = {-78.0f + 27.0f * static_cast<float>(i / 2) + rng.range(-6.0f, 6.0f), side * rng.range(20.0f, 46.0f), r, r * rng.range(0.45f, 0.75f)};
    }
    h.heap[h.n++] = {80.0f, -30.0f, 20.0f, 17.0f}, h.heap[h.n++] = {80.0f, 30.0f, 19.0f, 15.0f};
    return h;
}
float dais(float x) { return x < DAIS - 12.0f ? 0.0f : 2.0f * std::min(1.0f + std::floor((x - DAIS + 12.0f) / 6.0f), 3.0f); }
float coins(const Hoard& h, float x, float z, u64 seed) {
    float y = 0.0f;
    for (int i = 0; i < h.n; ++i)
        if (const float d = len(x - h.heap[i].x, z - h.heap[i].y) / h.heap[i].z; d < 1.0f) y = std::max(y, h.heap[i].w * (1.0f - d) * (1.0f + 0.25f * (1.0f - d)));
    if (y > 0.0f) y += 0.9f * flatNoise(x, z, 4.0f, seed + 51);
    const float clear = glm::smoothstep(8.0f, 15.0f, std::abs(z)); // the way through the middle: only scattered pieces
    return y * clear + (flatNoise(x, z, 7.0f, seed + 52) > 0.45f ? 0.8f : 0.0f);
}

MaterialId chest(vec3 q, int which, const TreasuryStyle& m, u64 seed) { // front towards +z, the lid stands open
    const float ax = std::abs(q.x);
    if (ax >= 8.0f || q.y < 0.0f || q.z < -8.0f || q.z >= 5.0f) return KEEP;
    const bool band = std::abs(ax - 5.0f) < 1.0f || ax >= 7.0f;
    if (q.y < 8.0f && q.z >= -5.0f) {
        const bool shell = ax >= 7.0f || q.z < -4.0f || q.z >= 4.0f || q.y < 1.0f;
        if (shell) return q.z >= 4.0f && ax < 1.5f && q.y > 4.0f ? m.hall.gold : band || q.y >= 7.0f ? m.hall.metal : m.wood;
    }
    if (q.z >= -4.0f && q.z < 4.0f && ax < 7.0f && q.y < 9.5f - 0.12f * sq(q.x) * 0.3f - 0.1f * q.z * q.z) {
        const float r = dice(cellOf(q.x, 1.0f), cellOf(q.y, 1.0f), cellOf(q.z, 1.0f), seed);
        return r < 0.12f ? m.gems[static_cast<size_t>(which) & 3] : r < 0.3f ? m.silver : m.hall.gold;
    }
    const float l = len(q.y - 8.0f, q.z + 5.0f - 0.0f); // lid, leaning back
    if (q.y >= 7.5f && q.z < -4.5f + 0.0f && l < 9.0f && std::abs(q.z + 5.5f + 0.25f * (q.y - 8.0f)) < 1.2f) return band ? m.hall.metal : m.wood;
    return KEEP;
}
MaterialId vase(vec3 q, float h, MaterialId a, MaterialId b) {
    const float t = q.y / h;
    if (t < 0.0f || t >= 1.0f) return KEEP;
    const float r = h * (t < 0.65f ? 0.16f + 0.2f * std::sin(t / 0.65f * PI) : t < 0.85f ? 0.13f : 0.19f);
    return len(q.x, q.z) < r ? (std::abs(t - 0.32f) < 0.07f || t > 0.9f ? b : a) : KEEP;
}

MaterialId treasuryAt(const CaveChamber& c, const Hoard& hoard, vec3 q, float step, const TreasuryStyle& m) {
    const WonderStyle& k = m.hall;
    const u64 s = c.seed;
    const float ax = std::abs(q.x), az = std::abs(q.z), hz = c.half.z, side = q.z > 0.0f ? 1.0f : -1.0f;
    (void)ax;
    if (q.x < -c.half.x) { // corridor: a lamp behind the wall shines through the crack, one of the masons stayed
        if (const MaterialId l = dwarf::lamp({q.x + c.half.x + CORRIDOR - 9.0f, q.y - 13.0f, az - 6.0f}, k, true); l != KEEP && l != AIR && q.z > 0.0f) return l;
        if (in({q.x + c.half.x + CORRIDOR - 9.0f, q.y, q.z}, {-1.5f, 11, 5}, {1.5f, 13, 8})) return k.metal;
        bool eye = false;
        if (skeleton({q.x + c.half.x + 9.0f, q.y, q.z + 6.5f}, eye)) return eye ? k.wallDark : m.bone;
        return q.y < 1.0f && flatNoise(q.x, q.z, 3.0f, s + 53) > 0.45f ? k.gold : KEEP;
    }
    const float F = dais(q.x), y = q.y - F;
    if (y < 0.0f) return q.y >= F - 1.0f ? (pmod(q.x - DAIS + 12.0f, 6.0f) < 1.0f ? k.trim : k.paving) : k.wall;
    const float roof = vaultAt(c, q.z);
    // Pillars with lamps; ribs of the vault between them.
    for (int i = 0; i < 3; ++i) {
        const vec3 p(q.x - PILLARS[i], q.y, az - PILLAR_Z);
        if (std::abs(p.x) > 10.0f) continue;
        const float r = std::max(std::abs(p.x), std::abs(p.z)), top = vaultAt(c, PILLAR_Z), cap = std::max(q.y - top + 10.0f, 0.0f);
        const float round = std::max(r, 0.72f * (std::abs(p.x) + std::abs(p.z)));
        if (r < 10.0f && round < (q.y < 5.0f ? 8.0f : q.y < 7.0f ? 7.0f : 5.5f + 0.35f * cap)) {
            if (q.y > 26.0f && q.y < 29.0f) return k.gold;
            return q.y < 7.0f || cap > 0.0f ? k.trim : dwarf::masonry(q, k, s);
        }
        if (std::abs(p.x) < 3.0f && q.y > roof - 3.0f) return k.trim;
        const vec3 l(p.x, q.y - 17.0f, az - PILLAR_Z + 9.0f);
        if (const MaterialId v = dwarf::lamp(l, k, dice(i, q.z > 0.0f, 6, s) < 0.6f); v != KEEP && v != AIR) return v;
        if (std::abs(p.x) < 1.5f && q.y >= 15.0f && q.y < 17.0f && az > PILLAR_Z - 10.0f && az < PILLAR_Z) return k.metal;
    }
    // Walls: pilasters, shields and torn banners, a band of runes.
    const float wall = hz - az;
    if (wall < 4.0f && q.y < VAULT + 2.0f) {
        const float u = pmod(q.x + 91.0f, 42.0f) - 21.0f;
        if (std::abs(u) > 17.0f && wall < 3.0f) return q.y < 6.0f || q.y > VAULT - 4.0f ? k.trim : k.wall;
        if (wall < 1.0f && q.y > VAULT - 9.0f && dwarf::rune(q.x + 200.0f, q.y - VAULT + 9.0f, s + (side > 0.0f ? 55 : 56))) return k.rune;
        const i64 field = cellOf(q.x + 91.0f, 42.0f);
        if ((field + (side > 0.0f)) % 2 == 0) {
            const float r = len(u, q.y - 25.0f);
            if (r < 9.0f && wall < (r < 2.5f ? 3.5f : r > 7.5f ? 2.0f : 1.5f)) return r < 2.5f || r > 7.5f ? k.gold : std::abs(std::abs(u) - std::abs(q.y - 25.0f)) < 1.5f ? k.metal : m.cloth;
        } else if (std::abs(u) < 7.0f && wall < 1.6f && q.y < 38.0f && q.y > 13.0f + 0.5f * std::abs(u) + 7.0f * valueNoise3(vec3(q.x * 0.5f, 0.0f, side), s + 57)) return std::abs(u) > 5.5f || std::abs(q.y - 27.0f) + std::abs(u) < 4.0f ? k.gold : m.cloth;
    }
    // Guardians on both sides of the steps.
    if (std::abs(q.x - 40.0f) < 15.0f && std::abs(az - 32.0f) < 15.0f && q.y < 60.0f)
        if (const MaterialId v = dwarf::statue(vec3(az - 32.0f, q.y, 40.0f - q.x) / STATUE, k, side > 0.0f && dice(0, 0, 7, s) < 0.35f, s + 58); v != KEEP) return v;
    // The end of the hall: a king on his throne, or an altar with a great stone.
    const float X = c.half.x - 14.0f;
    if (c.state == 0) {
        const vec3 p(q.z, y, X - q.x);
        const float a = std::abs(p.x);
        if (p.z > -9.0f && p.z < 9.0f && a < 11.0f) {
            if (p.z < -5.0f && y < 38.0f - 0.9f * a && a < 10.0f) return a > 8.0f || y > 32.0f - 0.9f * a ? k.gold : (std::abs(a - 4.0f) < 0.6f && y > 14.0f) ? k.metal : k.trim;
            if (y < 8.0f && a < 9.0f) return y >= 7.0f ? m.cloth : pmod(y, 4.0f) < 1.0f ? k.gold : k.trim;
            if (a >= 7.0f && a < 9.5f && y < 13.0f) return y >= 12.0f ? k.gold : k.trim;
        }
        bool eye = false;
        if (y > 26.0f && y < 29.5f && len(p.x, p.z + 1.0f) < 3.6f && len(p.x, p.z + 1.0f) > 2.2f && (y < 27.5f || pmod(std::atan2(p.x, p.z + 1.0f) * 0.955f, 1.0f) < 0.5f)) return k.gold; // crown
        if (skeleton(vec3(p.x, y - 8.0f, p.z + 3.5f) / 1.25f, eye)) return eye ? k.rune : m.bone;
        if (limb(p, {9.0f, 2.0f, 8.0f}, {6.0f, 30.0f, 3.0f}, 0.8f, 0.8f) < 0.0f) return k.gold; // sceptre
        if (egg(p, {5.8f, 32.0f, 2.6f}, {2.2f, 2.6f, 2.2f}) < 0.0f) return m.gems[1];
    } else {
        const vec3 p(q.z, y, X - 4.0f - q.x);
        const float r = std::max(std::abs(p.x), std::abs(p.z)), d = len(p.x, p.z);
        if (y < 14.0f && r < (y < 3.0f || y >= 11.0f ? 10.0f : 7.5f)) return y < 3.0f || y >= 11.0f ? k.trim : r > 6.5f && dwarf::rune(p.x + p.z + 40.0f, y - 2.5f, s + 59) ? k.rune : k.wall;
        for (const float cx : {-1.0f, 1.0f}) // claws that hold it
            for (const float cz : {-1.0f, 1.0f})
                if (limb(p, {6 * cx, 14, 6 * cz}, {4.5f * cx, 22, 4.5f * cz}, 1.2f, 0.8f) < 0.0f) return k.gold;
        if (y >= 14.0f && y < 38.0f && d + 0.42f * std::abs(p.x) * 0.5f < (y < 21.0f ? 1.0f + (y - 14.0f) : 8.0f * (38.0f - y) / 17.0f)) return m.gems[0];
    }
    if (q.x > c.half.x - 4.0f) { // a golden sun on the wall behind
        const float r = len(q.z, q.y - 56.0f), a = std::atan2(q.z, q.y - 56.0f);
        const float ray = 11.0f + 8.0f * std::max(1.0f - std::abs(pmod(a * 12.0f / (2.0f * PI), 1.0f) - 0.5f) * 3.2f, 0.0f);
        if (r < ray && c.half.x - q.x < (r < 5.0f ? 4.0f : r < 11.0f ? 2.5f : 1.5f)) return r < 5.0f ? m.gems[1] : r < 7.0f ? k.metal : k.gold;
    }
    // Chests, vases and what lies between them.
    int nth = 0;
    for (const vec2 at : {vec2(-49.0f, 43.0f), vec2(-7.0f, 43.0f), vec2(-88.0f, 26.0f), vec2(60.0f, 16.0f)}) {
        const vec3 p = nth < 2 ? vec3(q.x - at.x, q.y, at.y - az) : nth == 2 ? vec3(az - at.y, q.y, q.x - at.x) : vec3(q.x - at.x, q.y - dais(at.x), at.y - az);
        if (const int which = nth * 2 + (side > 0.0f); dice(which, 0, 8, s) < 0.85f)
            if (const MaterialId v = chest(p, which, m, s); v != KEEP) return v;
        ++nth;
    }
    for (int i = 0; i < 7; ++i) {
        const float x = -80.0f + 23.0f * static_cast<float>(i) + 6.0f * dice(i, side > 0.0f, 9, s), h = 9.0f + 9.0f * dice(i, side > 0.0f, 10, s);
        const bool gold = dice(i, side > 0.0f, 11, s) < 0.5f;
        if (const MaterialId v = vase({q.x - x, y, az - hz + 9.0f}, h, gold ? k.gold : m.silver, gold ? m.gems[static_cast<size_t>(i) & 3] : k.gold); v != KEEP) return v;
    }
    const float heap = coins(hoard, q.x, q.z, s) - (q.x > DAIS - 12.0f ? 0.4f * F : 0.0f);
    if (y < heap || (step < 1.5f && y < 1.0f && heap > 0.3f && dice(cellOf(q.x, 1.0f), 0, cellOf(q.z, 1.0f), s) < 0.5f)) {
        const float r = dice(cellOf(q.x, 1.0f), cellOf(q.y, 1.0f), cellOf(q.z, 1.0f), s + 60);
        const bool silver = flatNoise(q.x, q.z, 15.0f, s + 61) > 0.35f;
        return r < 0.012f ? m.gems[static_cast<size_t>(r * 330.0f) & 3] : silver ? (r < 0.8f ? m.silver : k.gold) : r < 0.88f ? k.gold : m.silver;
    }
    return KEEP;
}
} // namespace

// ------------------------------------------------------------------------------------------
// Data and chunks
// ------------------------------------------------------------------------------------------

ChamberStyle loadChamberStyle(CaveChamber::Kind kind, const nlohmann::json& s, const MaterialRegistry& mats) {
    auto of = [&](const nlohmann::json& j, const char* n) { return mats.id(j.at(n).get<std::string>()); };
    auto id = [&](const char* n) { return of(s, n); };
    auto hall = [&](const nlohmann::json& j) {
        auto i = [&](const char* n) { return of(j, n); };
        return WonderStyle{i("wall"), i("wallDark"), i("trim"), i("paving"), i("statue"), i("armour"), i("metal"), i("gold"), i("lamp"), i("rune"), 1.0f};
    };
    ChamberStyle out;
    out.weight = s.value("weight", 1.0f);
    if (kind == Kind::Treasury) {
        TreasuryStyle& t = out.treasury;
        t.hall = hall(s.at("hall"));
        t.silver = id("silver"), t.wood = id("wood"), t.cloth = id("cloth"), t.bone = id("bone"), t.dust = id("dust");
        for (size_t i = 0; i < 4; ++i) t.gems[i] = mats.id(s.at("gems").at(i).get<std::string>());
    } else if (kind == Kind::Garden) {
        GardenStyle& g = out.garden;
        g.rock = id("rock"), g.rockDark = id("rockDark"), g.stones = id("stones"), g.stonesDark = id("stonesDark"), g.path = id("path"), g.soil = id("soil"), g.soilDark = id("soilDark"), g.moss = id("moss");
        g.wood = id("wood"), g.woodDark = id("woodDark"), g.water = id("water"), g.fall = id("fall"), g.wetStone = id("wetStone"), g.stem = id("stem"), g.giantCap = id("giantCap"), g.giantDots = id("giantDots");
        g.gills = id("gills"), g.lamp = id("lamp"), g.window = id("window"), g.thread = id("thread"), g.cloth = id("cloth"), g.iron = id("iron"), g.ash = id("ash"), g.bone = id("bone"), g.flower = id("flower");
        g.basket = id("basket"), g.pot = id("pot");
        for (const auto& k : s.at("species")) g.species.push_back({of(k, "stem"), of(k, "cap"), of(k, "gills")});
        if (g.species.empty()) throw std::runtime_error("caves.json chambers: a garden without species");
    } else if (kind == Kind::Hermitage) {
        HermitStyle& h = out.hermit;
        h.wall = id("wall"), h.wallDark = id("wallDark"), h.floor = id("floor"), h.trim = id("trim"), h.stones = id("stones"), h.stonesDark = id("stonesDark"), h.glass = id("glass"), h.lead = id("lead");
        h.wood = id("wood"), h.woodDark = id("woodDark"), h.cloth = id("cloth"), h.blanket = id("blanket"), h.straw = id("straw"), h.paper = id("paper"), h.brass = id("brass"), h.iron = id("iron");
        h.lamp = id("lamp"), h.ember = id("ember"), h.ash = id("ash"), h.bone = id("bone"), h.web = id("web"), h.pot = id("pot"), h.scratch = id("scratch"), h.plant = id("plant");
        h.rock = id("rock"), h.rockDark = id("rockDark"), h.crystal = id("crystal"), h.crystalGlow = id("crystalGlow"), h.crystalPale = id("crystalPale"), h.water = id("water");
        for (size_t i = 0; i < 4; ++i) h.books[i] = mats.id(s.at("books").at(i).get<std::string>());
    } else if (kind == Kind::Forest) {
        ForestStyle& f = out.forest;
        f.bark = id("bark"), f.barkDark = id("barkDark"), f.quartz = id("quartz"), f.druse = id("druse"), f.amber = id("amber"), f.lichen = id("lichen"), f.soil = id("soil"), f.soilDark = id("soilDark");
        f.leaf = id("leaf"), f.fern = id("fern"), f.coal = id("coal"), f.tuff = id("tuff"), f.tuffDark = id("tuffDark"), f.tuffPale = id("tuffPale"), f.bone = id("bone"), f.egg = id("egg"), f.nest = id("nest");
        for (size_t i = 0; i < 5; ++i) f.agate[i] = mats.id(s.at("agate").at(i).get<std::string>());
    } else {
        TombStyle& t = out.tomb;
        t.ice = id("ice"), t.iceLight = id("iceLight"), t.iceDeep = id("iceDeep"), t.frost = id("frost"), t.crack = id("crack"), t.clear = id("clear"), t.crystal = id("crystal"), t.light = id("light");
        t.fur = id("fur"), t.furDark = id("furDark"), t.skin = id("skin"), t.ivory = id("ivory"), t.eye = id("eye"), t.scale = id("scale"), t.scaleDark = id("scaleDark"), t.belly = id("belly"), t.horn = id("horn");
        t.giant = hall(s.at("giant")), t.wood = id("wood"), t.iron = id("iron"), t.cloth = id("cloth"), t.bone = id("bone"), t.rope = id("rope");
    }
    return out;
}

void chamberVoices(const CaveChamber& c, const ChamberStyle& m, std::vector<ChamberVoice>& out) {
    using V = ChamberVoice::Kind;
    switch (c.kind) {
        case Kind::Treasury: break; // sealed for ages, nothing stirs
        case Kind::Garden: // the channels fall from terrace to terrace
            for (const float t : {T1, T2})
                for (const float side : {-1.0f, 1.0f}) {
                    const float low = terrace(t - 3.0f);
                    addVoice(c, out, V::Fall, {t - 4.0f, low + 2.0f, side * CHANNEL}, {t - 1.0f, low + 3.0f, side * CHANNEL}, m.garden.fall, 0.3f);
                }
            break;
        case Kind::IceTomb: { // the block works
            const TombLayout l = layTomb(c);
            for (int i = 0; i < 4; ++i) {
                const float a = PI * (0.25f + 0.5f * static_cast<float>(i));
                const vec3 in(std::cos(a), 0.0f, std::sin(a));
                vec3 cause = vec3(0.0f, 20.5f, 0.0f) - in * 150.0f;
                while (glm::dot(cause, in) < 0.0f && blockAt(l.block, cause) > -2.0f) cause += in;
                const vec3 at = cause - in * 5.0f;
                if (blockAt(l.block, cause) > -2.0f || tombAt(c, l, cause, m.tomb) == KEEP || tombAt(c, l, at, m.tomb) != KEEP || chamberAir(c, at) < 1.0f) continue;
                addVoice(c, out, V::Ice, at, cause, 0, 0.3f + 0.6f * dice(i, 0, 64, c.seed));
            }
            break;
        }
        case Kind::Hermitage: hermitVoices(c, m.hermit, out); break;
        case Kind::Forest: forestVoices(c, m.forest, out); break;
    }
}

void drawChamber(MaterialId* ws, int level, i64vec3 origin, const CaveChamber& c, const ChamberStyle& m, const MaterialId rock[3], const MaterialRegistry& mats) {
    constexpr int N = CHUNK_SIZE;
    const float step = static_cast<float>(1 << level);
    const dvec3 end = dvec3(origin) + static_cast<double>(N) * step;
    if (glm::any(glm::greaterThan(dvec3(origin), c.hi)) || glm::any(glm::lessThan(end, c.lo))) return;
    const TombLayout tomb = c.kind == Kind::IceTomb ? layTomb(c) : TombLayout{};
    const Hoard hoard = c.kind == Kind::Treasury ? layHoard(c) : Hoard{};
    const HermitLayout hermit = c.kind == Kind::Hermitage ? layHermitage(c) : HermitLayout{};
    const ForestLayout forest = c.kind == Kind::Forest ? layForest(c) : ForestLayout{};
    const float open = -c.half.x - c.neck + c.wall; // before it the passage: only its own things are cleared away
    for (int z = 0; z < N; ++z)
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                const vec3 q = c.local(dvec3(origin) + (dvec3(x, y, z) + 0.5) * static_cast<double>(step));
                if (q.y < -14.0f - c.depth || q.y > c.half.y + 16.0f || std::abs(q.z) > c.half.z * 1.12f + SHELL || q.x > c.half.x * 1.12f + SHELL || q.x < -c.half.x - c.neck) continue;
                const float air = chamberAir(c, q);
                if (air <= -SHELL) continue;
                MaterialId& v = ws[voxelIndex(x, y, z)];
                const bool hollow = v == AIR || mats.isLiquid(v) || mats.isPlant(v);
                if (q.x < open) { // the mouth in the passage: nothing stands before it, a ramp leads down where the floor there is lower
                    if (air > 0.0f) v = AIR;
                    else if (hollow && std::abs(q.z) < 12.0f && q.y < -std::floor(0.4f * (open - q.x)) && q.y > -SHELL) v = rock[0];
                    continue;
                }
                if (air > 0.0f) {
                    MaterialId s = KEEP;
                    if (c.kind == Kind::Treasury) s = crackAir(c, q) > 0.0f ? AIR : treasuryAt(c, hoard, q, step, m.treasury);
                    else if (c.kind == Kind::Garden) s = channelFall(q) ? m.garden.fall : gardenAt(c, q, m.garden);
                    else if (c.kind == Kind::Hermitage) s = hermitAt(c, hermit, q, m.hermit);
                    else if (c.kind == Kind::Forest) s = forestAt(c, forest, q, m.forest);
                    else s = tombAt(c, tomb, q, m.tomb);
                    v = s == KEEP ? AIR : s;
                    continue;
                }
                if (hollow) v = rock[noise(q, 9.0f, c.seed + 71) > 0.3f ? 1 : 0];
                if (c.kind == Kind::Treasury) {
                    const WonderStyle& k = m.treasury.hall;
                    const bool built = q.x > -c.half.x - CORRIDOR - 5.0f && air > -std::max(5.0f, step);
                    if (!built) continue;
                    if (q.y < 0.0f && air > -std::max(1.0f, step)) {
                        const float ring = std::max(std::abs(pmod(q.x, 42.0f) - 21.0f), std::abs(q.z));
                        v = q.x > -c.half.x && pmod(ring, 14.0f) < 1.5f ? k.trim : dice(cellOf(q.x, 9.0f), 0, cellOf(q.z, 9.0f), c.seed) < 0.28f ? k.wallDark : k.paving;
                    } else v = dwarf::masonry(std::abs(q.z) >= c.half.z ? q : vec3(q.z, q.y, q.x), k, c.seed);
                } else if (c.kind == Kind::Garden) {
                    const float depth = gardenFloor(c, q.x, q.z) - q.y;
                    if (depth > 0.0f && q.x > -c.half.x && outline(c, q.x, q.z) < 1.0f) {
                        if (const MaterialId g = gardenGround(c, q, depth, m.garden); g != KEEP) v = g;
                    } else if (air > -std::max(2.5f, step)) {
                        const float n = noise(q, 15.0f, c.seed + 72) + 0.4f * noise(q, 5.0f, c.seed + 73);
                        v = q.x < -c.half.x && q.y < 0.0f ? m.garden.path : n > 0.32f ? m.garden.moss : n > -0.2f ? m.garden.rock : m.garden.rockDark;
                    }
                } else if (c.kind == Kind::Hermitage || c.kind == Kind::Forest) {
                    if (const MaterialId g = c.kind == Kind::Forest ? forestGround(c, q, air, step, m.forest) : hermitGround(c, q, air, step, m.hermit); g != KEEP) v = g;
                } else if (air > -std::max(7.0f, step))
                    if (const MaterialId g = tombSkin(c, q, air, m.tomb); g != KEEP) v = g;
            }
}

} // namespace vox
