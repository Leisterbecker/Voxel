// Models of the portal shrines on land and of the places where portal stones lie (D-G39). All shrines share the gate
// (the opening is what the renderer looks through, D-R24: middle 2.85 m above the floor, 1.42 x 2.56 m half size, round
// arch) and the pedestals for the stones (WorldGenerator::SHRINE_SOCKETS); platform and company differ by style.
// Units 0.1 m, front = -z, y = 0 is the ground; "floor" (m) must match worldgen.json shrines.styles[].floor.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {
ivec3 fl(vec3 v) { return ivec3(glm::floor(v)); }
constexpr float ARCH_Y = 37.0f, ARCH_R = 14.4f, ARCH_BAND = 7.2f; // above the floor; clear radius, thickness

struct Shrine {
    Ctx& c;
    Rng& rng;
    Masonry ms;
    MaterialId rune, glow, moss, turf, joint;
    int F;       // floor
    int sockets;
    float mossy; // 0..1
    u64 seed;

    explicit Shrine(Ctx& ctx)
        : c(ctx), rng(ctx.rng), ms(masonry(ctx)), rune(ctx.mats.id("portal_rune")), glow(ctx.mats.id("portal_glow")), moss(ctx.mat("mossMaterial", "moss")), turf(ctx.mats.id("grass")),
          joint(ms.dark), F(static_cast<int>(std::lround(ctx.lenNum("floor", 6.0f)))), sockets(std::clamp(static_cast<int>(ctx.num("sockets", 2.0f)), 1, 3)), mossy(ctx.num("moss", 0.5f)), seed(ctx.rng.next()) {}

    // Letters nobody reads any more: 3 x 5 points, mirrored in themselves.
    bool glyph(int x, int y, u64 which) const {
        if (x < -1 || x > 1 || y < 0 || y > 4) return false;
        const u64 h = hashCombine(seed, which);
        if (x == 0) return y == 2 || (h >> (y + 10)) & 1;
        return (h >> (y + (x > 0 && (h >> 30 & 1) ? 5 : 0))) & 1;
    }

    void gate(ModelBuilder& b, bool plinth = true) {
        const float broken = rng.range(0.35f, 1.2f), gap = rng.chance(0.5f) ? 1.0f : -1.0f; // where the crown has fallen
        b.field(vec3(-32, F - 4, -8), vec3(33, F + 68, 9), [&](vec3 q) -> MaterialId {
            const float ax = std::abs(q.x), az = std::abs(q.z), y = q.y - F;
            const float d = std::sqrt(q.x * q.x + (y - ARCH_Y) * (y - ARCH_Y));
            const float worn = 0.8f * valueNoise3(q * 0.17f, seed);
            bool in = y < ARCH_Y && ax >= ARCH_R && ax < 22.5f + worn && az < 4.6f + worn * 0.5f; // pillars
            if (plinth) in |= y < 5.0f && ax >= ARCH_R && ax < 26.0f + worn && az < 7.0f + worn;
            in |= y >= ARCH_Y - 4.0f && y < ARCH_Y && ax >= ARCH_R && ax < 24.5f + worn && az < 6.2f; // imposts
            in |= y >= ARCH_Y && d >= ARCH_R && d < ARCH_R + ARCH_BAND + worn && az < 4.6f + worn * 0.4f;
            const bool key = y > ARCH_Y + ARCH_R && ax < 3.2f + (y - ARCH_Y - ARCH_R) * 0.12f && y < ARCH_Y + ARCH_R + 10.0f && az < 6.0f; // keystone
            in |= key;
            // What is left of the wall above: ragged shoulders.
            const float top = ARCH_Y + 23.0f + 7.0f * valueNoise3(vec3(q.x * 0.11f, 1.0f, 0.0f), seed + 3) - 0.75f * ax;
            in |= y >= ARCH_Y && d >= ARCH_R + 1.0f && y < top && ax < 24.0f && az < 3.4f;
            if (!in) return AIR;
            // One shoulder has broken away outside the bearing ring of stones.
            if (!key && d > ARCH_R + 4.0f && y > ARCH_Y + 2.0f && std::abs(std::atan2(q.x * gap, y - ARCH_Y) - broken) < 0.32f + 0.12f * worn) return AIR;
            if (y >= ARCH_Y && d < ARCH_R + ARCH_BAND) { // wedge stones
                const float ring = std::atan2(q.x, y - ARCH_Y) * 11.0f / PI;
                const u64 h = hash2(static_cast<i64>(std::floor(ring)), 3, seed);
                if (ring - std::floor(ring) < 0.07f) return ms.dark;
                return hashToFloat(h) < 0.2f ? ms.light : ms.main;
            }
            return ms.at(static_cast<int>(std::floor(q.x + (az > 4.0f ? 0.0f : q.z))) + 200, static_cast<int>(std::floor(q.y)) + 60, static_cast<int>(q.z));
        });
        // Runes on both faces: down the pillars and over the arch.
        for (const int side : {-1, 1}) {
            const int face = side < 0 ? -5 : 4;
            for (const int s : {-1, 1})
                for (int k = 0; k < 4; ++k)
                    for (int y = 0; y < 5; ++y)
                        for (int x = -1; x <= 1; ++x)
                            if (glyph(x, y, static_cast<u64>(k + 10 * s + 40)) && hashToFloat(hash3(x, y + k * 9, s * side, seed)) > 0.12f)
                                inlay(b, {s * 18 + x + (s < 0 ? -1 : 0), F + 7 + k * 7 + y, face}, side, rune);
            for (int k = -4; k <= 4; ++k) {
                if (k == 0) continue;
                const float a = static_cast<float>(k) * 0.33f;
                inlay(b, fl(vec3(std::sin(a) * 18.0f, F + ARCH_Y + std::cos(a) * 18.0f, face + 0.5f)), side, rune);
                inlay(b, fl(vec3(std::sin(a + 0.05f) * 19.0f, F + ARCH_Y + std::cos(a + 0.05f) * 19.0f, face + 0.5f)), side, rune);
            }
            for (int y = 0; y < 3; ++y) inlay(b, {0, F + static_cast<int>(ARCH_Y + ARCH_R) + 3 + y, side < 0 ? -6 : 5}, side, glow); // eye in the keystone
        }
        // The seam: a thin glowing line along the inside of the opening.
        for (int y = 0; y < static_cast<int>(ARCH_Y); ++y)
            if (y % 7 != 3)
                for (const int x : {-15, 14}) b.set({x, F + y, 0}, glow);
        for (float a = -PI * 0.5f; a <= PI * 0.5f; a += 0.03f) b.set(fl(vec3(std::sin(a) * (ARCH_R + 0.6f), F + ARCH_Y + std::cos(a) * (ARCH_R + 0.6f), 0.5f)), glow);
    }

    // Replaces the outermost stone at this place (looking along z from outside).
    void inlay(ModelBuilder& b, ivec3 p, int side, MaterialId m) const {
        for (int k = -2; k <= 3; ++k) {
            const ivec3 q = p - ivec3(0, 0, side * k);
            if (b.get(q) == AIR) continue;
            b.set(q, m);
            return;
        }
    }

    void pedestals(ModelBuilder& b) {
        static constexpr std::array<ivec2, 3> at = {ivec2(29, -26), ivec2(-29, -26), ivec2(-39, -17)}; // SHRINE_SOCKETS
        for (int i = 0; i < sockets; ++i) {
            const vec3 p(static_cast<float>(at[i].x), static_cast<float>(F), static_cast<float>(at[i].y));
            b.field(p + vec3(-5, -3, -5), p + vec3(5, 9, 5), [&](vec3 q) -> MaterialId {
                const vec3 d = q - p;
                const float r = std::max({std::abs(d.x), std::abs(d.z), (std::abs(d.x) + std::abs(d.z)) * 0.75f});
                const float want = d.y < 2.0f ? 4.2f : d.y > 6.5f ? 3.9f : 2.9f;
                if (r > want || d.y > 9.0f) return AIR;
                if (d.y > 8.0f && r > 1.2f && r < 2.4f) return rune; // ring around the hollow
                return d.y > 6.5f ? ms.light : ms.main;
            });
        }
    }

    // Slabs of the floor: `r2` = distance measure of the outline, `u`, `v` = pattern coordinates. AIR where one is missing.
    MaterialId paving(float u, float v, float edge) const {
        const int row = static_cast<int>(std::floor(v / 7.0f));
        const float shift = 9.0f * hashToFloat(hash2(row, 1, seed));
        const int col = static_cast<int>(std::floor((u + shift) / 9.0f));
        const u64 h = hash2(row, col, seed ^ 0x51AB);
        const float fu = u + shift - col * 9.0f, fv = v - row * 7.0f;
        if (fu < 1.0f || fv < 1.0f) return hashToFloat(hash2(static_cast<i64>(std::floor(u)), static_cast<i64>(std::floor(v)), seed)) < mossy ? moss : joint;
        const float r = hashToFloat(h);
        if (r < 0.05f + 0.35f * edge) return turf;
        return r > 0.88f ? ms.light : r > 0.72f ? ms.dark : ms.main;
    }

    // Worn outline in steps down to the ground; `measure(q)` = distance from the middle in the shape of the platform.
    template <class M> void platform(ModelBuilder& b, float inner, float stepWidth, int stepHeight, M&& measure, bool polar) {
        const int steps = std::max(1, F / stepHeight);
        const float outer = inner + stepWidth * static_cast<float>(steps - 1) + 3.0f;
        b.field(vec3(-outer, -22, -outer), vec3(outer, F, outer), [&](vec3 q) -> MaterialId {
            const float r = measure(q) + 1.4f * valueNoise3(vec3(q.x * 0.09f, 0.0f, q.z * 0.09f), seed + 9);
            const int k = r <= inner ? 0 : 1 + static_cast<int>((r - inner) / stepWidth);
            const int top = F - k * stepHeight;
            if (k >= steps + (F % stepHeight ? 1 : 0) || q.y > top) return AIR;
            if (q.y > top - 1.0f) {
                const float a = std::atan2(q.z, q.x);
                const float edge = std::clamp((r - inner * 0.55f) / (outer - inner * 0.55f), 0.0f, 1.0f);
                return polar ? paving(a * std::max(12.0f, std::floor(r / 7.0f) * 7.0f), r, edge * edge) : paving(q.x + 300.0f, q.z + 300.0f, edge * edge);
            }
            return ms.at(static_cast<int>(std::floor(polar ? std::atan2(q.z, q.x) * r : q.x + q.z)) + 400, static_cast<int>(std::floor(q.y)) + 60);
        });
    }

    void standingStone(ModelBuilder& b, vec3 at, float h, bool fallen) {
        const float w = rng.range(3.5f, 6.0f), t = rng.range(2.4f, 3.6f), yaw = std::atan2(at.x, -at.z) + rng.range(-0.25f, 0.25f);
        if (fallen) slab(b, at + vec3(0, 1.0f, 0), vec3(w, t, h * 0.5f), yaw + rng.range(-0.8f, 0.8f), rng.range(-0.08f, 0.08f), 0.0f, ms, rng.next());
        else slab(b, at + vec3(0, h * 0.5f - 10.0f, 0), vec3(w, h * 0.5f + 10.0f, t), yaw, rng.range(-0.09f, 0.09f), rng.range(-0.09f, 0.09f), ms, rng.next());
    }

    void column(ModelBuilder& b, vec3 at, float h, float r) {
        const u64 s = rng.next();
        b.field(at + vec3(-r - 3, -20, -r - 3), at + vec3(r + 3, h + 2, r + 3), [&](vec3 q) -> MaterialId {
            const vec3 d = q - at;
            const float a = std::atan2(d.z, d.x), rr = std::sqrt(d.x * d.x + d.z * d.z);
            if (d.y > h + 2.5f * valueNoise3(q * 0.3f, s)) return AIR;
            const float want = d.y < 3.0f ? r + 2.0f : r * (1.0f - 0.0022f * d.y) + 0.35f * std::cos(a * 10.0f); // base, flutes
            if (rr > want) return AIR;
            return std::fmod(d.y + 60.0f, 13.0f) < 1.0f ? ms.dark : valueNoise3(q * 0.12f, s + 1) > 0.4f ? ms.light : ms.main; // drums
        });
    }

    void drum(ModelBuilder& b, vec3 at, float r) { // a fallen piece of a column
        const float a = rng.range(0.0f, PI), len = rng.range(5.0f, 11.0f);
        b.capsule(at + vec3(0, r * 0.6f, 0), at + vec3(std::cos(a) * len, r * 0.6f, std::sin(a) * len), r, r, ms.main);
    }

    void greenTops(ModelBuilder& b, ivec3 lo, ivec3 hi) const {
        for (const MaterialId m : {ms.main, ms.dark, ms.light}) mossTops(b, lo, hi, m, moss, mossy * 0.55f, seed + 31);
    }
};

// Temperate land: a round stepped floor inside a ring of old standing stones.
VoxelModel shrineRound(Ctx& c) {
    Shrine s(c);
    Rng& rng = c.rng;
    ModelBuilder b({-100, -30, -100}, {101, 86, 101}, c.scale);
    s.platform(b, 48.0f, 5.0f, 2, [](vec3 q) { return std::sqrt(q.x * q.x + q.z * q.z); }, true);
    s.gate(b);
    s.pedestals(b);
    const int n = rng.rangeInt(9, 12);
    for (int i = 0; i < n; ++i) {
        const float a = (static_cast<float>(i) + 0.5f) * 2.0f * PI / static_cast<float>(n) + rng.range(-0.08f, 0.08f); // 0 = front
        const float r = rng.range(76.0f, 83.0f);
        if (rng.chance(0.12f)) continue;
        s.standingStone(b, vec3(std::sin(a) * r, 0, -std::cos(a) * r), rng.range(11.0f, 27.0f), rng.chance(0.22f));
    }
    debris(b, rng, vec3(rng.range(-20.0f, 20.0f), static_cast<float>(s.F), 27), 15.0f, 14, s.ms);
    s.greenTops(b, {-99, -2, -99}, {99, 84, 99});
    return b.build();
}

// Temperate and warm land: a square floor with the stumps of a colonnade.
VoxelModel shrineColumns(Ctx& c) {
    Shrine s(c);
    Rng& rng = c.rng;
    ModelBuilder b({-94, -30, -94}, {95, 86, 95}, c.scale);
    s.platform(b, 48.0f, 5.0f, 2, [](vec3 q) { return std::max(std::abs(q.x), std::abs(q.z)); }, false);
    s.gate(b);
    s.pedestals(b);
    for (const int sx : {-1, 1})
        for (int k = 0; k < 4; ++k) {
            const vec3 at(static_cast<float>(sx) * 42.0f, static_cast<float>(s.F), 40.0f - static_cast<float>(k) * 16.0f);
            if (k == 3 && sx < 0) continue; // room for the pedestal
            const float h = rng.chance(0.35f) ? rng.range(42.0f, 56.0f) : rng.range(3.0f, 28.0f);
            s.column(b, at, h, 4.2f);
            if (h > 41.0f && rng.chance(0.6f)) slab(b, at + vec3(0, h + 2.0f, 0), vec3(6.5f, 2.2f, 6.5f), 0, 0, 0, s.ms, rng.next()); // capital
        }
    for (int i = rng.rangeInt(4, 7); i > 0; --i) {
        const float a = rng.range(0.4f, 5.9f);
        s.drum(b, vec3(std::sin(a) * rng.range(66.0f, 80.0f), 0, -std::cos(a) * rng.range(66.0f, 80.0f)), rng.range(3.6f, 4.4f));
    }
    debris(b, rng, vec3(rng.range(-24.0f, 24.0f), static_cast<float>(s.F), 30), 16.0f, 16, s.ms);
    s.greenTops(b, {-93, -2, -93}, {93, 84, 93});
    return b.build();
}

// Cold land and high mountains: rough slabs, two huge monoliths, a dry wall against the wind, cairns.
VoxelModel shrineNorth(Ctx& c) {
    Shrine s(c);
    Rng& rng = c.rng;
    ModelBuilder b({-98, -30, -98}, {99, 96, 99}, c.scale);
    s.platform(b, 50.0f, 7.0f, 2, [](vec3 q) { const vec3 a = glm::abs(q); return std::max({a.x, a.z, (a.x + a.z) * 0.72f}); }, false);
    s.gate(b, false);
    s.pedestals(b);
    for (const float sx : {-1.0f, 1.0f}) {
        const float h = rng.range(58.0f, 76.0f);
        slab(b, vec3(sx * 31.0f, s.F + h * 0.5f - 6.0f, 4.0f), vec3(6.8f, h * 0.5f + 6.0f, 9.0f), sx * 0.08f, rng.range(-0.05f, 0.05f), sx * rng.range(0.03f, 0.09f), s.ms, rng.next());
        for (int k = 0; k < 5; ++k) // runes cut into the front
            for (int y = 0; y < 5; ++y)
                for (int x = -1; x <= 1; ++x)
                    if (s.glyph(x, y, static_cast<u64>(k + 100 + static_cast<int>(sx) * 20))) {
                        const ivec3 p(static_cast<int>(sx * 31.0f) + x, s.F + 14 + k * 8 + y, -10);
                        for (int z = 0; z < 12; ++z)
                            if (b.get(p + ivec3(0, 0, z)) != AIR) {
                                b.set(p + ivec3(0, 0, z), s.rune);
                                break;
                            }
                    }
    }
    const u64 wall = rng.next(); // half ring behind the gate, fallen in places
    b.field(vec3(-90, -20, -20), vec3(90, 26, 90), [&](vec3 q) -> MaterialId {
        const float r = std::sqrt(q.x * q.x + q.z * q.z), a = std::atan2(q.x, q.z);
        if (std::abs(a) > 1.35f || std::abs(r - 78.0f - 1.6f * valueNoise3(q * 0.08f, wall)) > 4.6f - 0.09f * q.y) return AIR;
        const float h = 15.0f + 9.0f * valueNoise3(vec3(a * 3.0f, 0, 5), wall) - 9.0f * std::max(0.0f, std::abs(a) - 0.9f);
        return q.y < h ? s.ms.at(static_cast<int>(a * 78.0f) + 300, static_cast<int>(q.y) + 60, static_cast<int>(r)) : AIR;
    });
    for (int i = rng.rangeInt(2, 3); i > 0; --i) { // cairns
        const float a = (i % 2 ? 1.0f : -1.0f) * rng.range(0.6f, 1.1f);
        const vec3 at(std::sin(a) * 82.0f, 0, -std::cos(a) * 82.0f);
        float y = -3.0f, r = rng.range(7.5f, 10.0f);
        while (r > 1.6f) {
            b.blob(at + vec3(rng.range(-0.6f, 0.6f), y + r * 0.45f, rng.range(-0.6f, 0.6f)), vec3(r, r * 0.5f, r * 0.9f), rng.chance(0.3f) ? s.ms.dark : s.ms.main, 0.15f, 0.4f, rng.next());
            y += r * 0.72f, r *= 0.82f;
        }
    }
    s.greenTops(b, {-97, -2, -97}, {97, 94, 97});
    return b.build();
}

// Dry land: a floor half under blown sand, two obelisks, stumps of a hall behind.
VoxelModel shrineDesert(Ctx& c) {
    Shrine s(c);
    Rng& rng = c.rng;
    ModelBuilder b({-98, -30, -98}, {99, 92, 99}, c.scale);
    s.platform(b, 52.0f, 5.0f, 2, [](vec3 q) { return std::max(std::abs(q.x), std::abs(q.z)); }, false);
    s.gate(b);
    s.pedestals(b);
    const float whole = rng.chance(0.5f) ? 1.0f : -1.0f;
    for (const float sx : {-1.0f, 1.0f}) {
        const vec3 at(sx * 42.0f, static_cast<float>(s.F), -42.0f);
        const float h = 74.0f, cut = sx == whole ? 200.0f : rng.range(22.0f, 46.0f);
        const u64 seed = rng.next();
        b.field(at + vec3(-9, -20, -9), at + vec3(9, h, 9), [&](vec3 q) -> MaterialId {
            const vec3 d = q - at;
            const float half = d.y < 4.0f ? 8.0f : d.y < h - 9.0f ? 5.4f - d.y * 0.026f : (h - d.y) * 0.4f;
            if (std::max(std::abs(d.x), std::abs(d.z)) > half || d.y > cut + 3.0f * valueNoise3(q * 0.3f, seed) + d.x * 0.5f) return AIR;
            const int line = static_cast<int>(std::floor(d.y)) % 9;
            if (d.y > 8.0f && d.y < h - 14.0f && d.z < -half + 1.2f && s.glyph(static_cast<int>(std::floor(d.x)), line - 2, static_cast<u64>(200 + static_cast<int>(d.y) / 9))) return s.rune;
            return s.ms.at(static_cast<int>(std::floor(d.x + d.z)) + 100, static_cast<int>(std::floor(q.y)) + 60);
        });
        if (cut < 100.0f) // its upper half lies beside it
            slab(b, vec3(at.x + sx * 22.0f, 3.0f, -52.0f), vec3(16.0f, 4.0f, 4.0f), sx * 0.5f, 0, 0.05f, s.ms, rng.next());
    }
    for (int k = 0; k < 4; ++k) s.column(b, vec3(-36.0f + static_cast<float>(k) * 24.0f, static_cast<float>(s.F), 42.0f), rng.chance(0.3f) ? rng.range(36.0f, 50.0f) : rng.range(4.0f, 24.0f), 4.6f);
    const float side = rng.chance(0.5f) ? 1.0f : -1.0f; // the drift, higher behind the gate
    b.field(vec3(-88, -8, -70), vec3(88, 30, 92), [&](vec3 q) -> MaterialId {
        const vec2 d = vec2(q.x - side * 38.0f, q.z - 40.0f) / vec2(50.0f, 46.0f);
        const float h = 21.0f * std::exp(-2.2f * glm::dot(d, d)) + 1.8f * valueNoise3(vec3(q.x * 0.05f, 0, q.z * 0.05f), s.seed) - 2.5f;
        return q.y < h && std::abs(q.x) + std::max(0.0f, -q.z) > 16.0f + (q.z < 12.0f ? 20.0f : 0.0f) ? s.turf : AIR;
    }, true);
    debris(b, rng, vec3(-side * 34.0f, static_cast<float>(s.F), 24), 14.0f, 14, s.ms);
    return b.build();
}

// Hot and wet land: the gate on a stepped pyramid, stone heads at the foot of the stairs, roots and creepers.
VoxelModel shrineJungle(Ctx& c) {
    Shrine s(c);
    Rng& rng = c.rng;
    ModelBuilder b({-104, -30, -104}, {105, 112, 105}, c.scale);
    const int F = s.F, tiers = 4, tall = F / tiers;
    b.field(vec3(-90, -22, -90), vec3(90, F, 90), [&](vec3 q) -> MaterialId {
        const float r = std::max(std::abs(q.x), std::abs(q.z)) + 1.2f * valueNoise3(q * 0.1f, s.seed + 9);
        const int k = r <= 48.0f ? 0 : 1 + static_cast<int>((r - 48.0f) / 9.0f);
        const int top = F - k * tall;
        if (k >= tiers || q.y > top) return AIR;
        if (q.y > top - 1.0f) return s.paving(q.x + 300.0f, q.z + 300.0f, k ? 0.8f : 0.15f);
        if (q.y > top - 2.0f || std::fmod(std::floor(q.x + q.z) + 400.0f, 8.0f) < 1.0f) return s.ms.dark; // shadow line, panels
        return s.ms.at(static_cast<int>(std::floor(q.x + q.z)) + 400, static_cast<int>(std::floor(q.y)) + 60);
    });
    b.field(vec3(-20, -22, -90), vec3(20, F, -44), [&](vec3 q) -> MaterialId { // stairs: 0.2 m high, 0.3 m deep
        const int step = static_cast<int>(std::floor((-q.z - 46.0f) / 3.0f));
        const bool cheek = std::abs(q.x) > 15.0f;
        const float top = cheek ? static_cast<float>(F) - std::floor((-q.z - 46.0f) / 9.0f) * static_cast<float>(tall) + 1.0f : static_cast<float>(F - 2 * std::max(step, 0));
        if (q.y > top || q.y > F) return AIR;
        return cheek ? s.ms.at(static_cast<int>(q.z) + 300, static_cast<int>(std::floor(q.y)) + 60) : q.y > top - 1.0f && valueNoise3(q * 0.2f, s.seed) > 0.35f ? s.moss : s.ms.main;
    });
    s.gate(b);
    s.pedestals(b);
    for (const float sx : {-1.0f, 1.0f}) { // heads, one of them fallen over
        const vec3 at(sx * 28.0f, 9.0f, -88.0f);
        const bool down = sx > 0 && rng.chance(0.5f);
        b.field(at - vec3(12, 22, 11), at + vec3(12, 13, 11), [&](vec3 q) -> MaterialId {
            vec3 d = q - at;
            if (down) d = vec3(d.y + 3.0f, -d.x, d.z);
            const vec3 e = glm::abs(d) / vec3(9.0f, 11.0f, 8.5f);
            if (std::pow(e.x, 4.0f) + std::pow(e.y, 4.0f) + std::pow(e.z, 4.0f) > 1.0f && !(d.y < -8.0f && std::max(std::abs(d.x), std::abs(d.z)) < 9.0f)) return AIR;
            if (d.z < -5.0f) { // face: eyes, nose, mouth
                const float ex = std::abs(std::abs(d.x) - 3.8f);
                if (ex < 1.8f && std::abs(d.y - 2.0f) < 1.4f) return d.z < -7.0f ? AIR : ex < 0.8f ? s.rune : s.ms.dark;
                if (std::abs(d.y + 5.0f) < 1.1f && std::abs(d.x) < 4.5f && d.z < -7.2f) return AIR;
                if (d.y > 4.5f && d.y < 6.0f && d.z < -7.6f) return s.ms.dark;
            }
            return valueNoise3(q * 0.15f, s.seed + 4) > 0.35f ? s.ms.dark : s.ms.main;
        });
    }
    const LeafTones leaves = wildLeaves(c);
    selfSownTree(b, rng, vec3(rng.chance(0.5f) ? 40.0f : -40.0f, static_cast<float>(F), 38.0f), rng.range(46.0f, 60.0f), c.mats.id("oak_bark"), leaves);
    for (int i = 0; i < 9; ++i) { // roots creeping down the tiers
        const float a = rng.range(0.6f, 5.7f);
        vec3 p(std::sin(a) * 44.0f, F + 0.5f, -std::cos(a) * 44.0f);
        const vec3 d = glm::normalize(vec3(std::sin(a) + rng.range(-0.4f, 0.4f), 0, -std::cos(a) + rng.range(-0.4f, 0.4f)));
        for (int k = 0; k < 12; ++k) {
            vec3 q = p + d * 5.0f;
            const float r = std::max(std::abs(q.x), std::abs(q.z));
            q.y = static_cast<float>(F - (r <= 48.0f ? 0 : 1 + static_cast<int>((r - 48.0f) / 9.0f)) * tall) + 0.5f;
            if (q.y < 0.0f) q.y = 0.0f;
            b.capsule(p, q, 1.2f - 0.05f * k, 1.1f - 0.05f * k, c.mats.id("oak_bark"), true);
            p = q;
        }
    }
    for (int i = 0; i < 5; ++i) shrub(b, rng, vec3(rng.range(-60.0f, 60.0f), static_cast<float>(F - 2 * tall), rng.chance(0.5f) ? 62.0f : 64.0f), rng.range(4.0f, 7.0f), leaves);
    s.greenTops(b, {-103, -2, -103}, {103, 110, 103});
    return b.build();
}

// Under the earth (D-H32): a round floor grown over by crystals; the hall around it is drawn by CaveShrines.cpp.
VoxelModel shrineDeep(Ctx& c) {
    Shrine s(c);
    Rng& rng = c.rng;
    ModelBuilder b({-70, -30, -70}, {71, 76, 71}, c.scale);
    s.platform(b, 48.0f, 5.0f, 2, [](vec3 q) { return std::sqrt(q.x * q.x + q.z * q.z); }, true);
    s.gate(b);
    s.pedestals(b);
    const MaterialId crystal = c.mats.id(c.params.at("crystal").get<std::string>());
    for (int k = 0; k < 5; ++k) { // clusters at the sides and behind the gate, clear of the way in front
        const float a = rng.range(-1.9f, 1.9f), r = rng.range(42.0f, 54.0f); // 0 = behind
        for (int i = rng.rangeInt(3, 5); i > 0; --i) {
            const vec3 at(std::sin(a) * r + rng.range(-4.0f, 4.0f), static_cast<float>(s.F) - 5.0f, std::cos(a) * r + rng.range(-4.0f, 4.0f));
            const float w = rng.range(1.2f, 2.4f);
            b.capsule(at, at + vec3(rng.range(-5.0f, 5.0f), rng.range(9.0f, 20.0f), rng.range(-5.0f, 5.0f)), w, 0.5f, crystal);
        }
    }
    debris(b, rng, vec3(rng.range(-20.0f, 20.0f), static_cast<float>(s.F), 28), 14.0f, 10, s.ms);
    s.greenTops(b, {-69, -2, -69}, {69, 74, 69});
    return b.build();
}

VoxelModel portalShrineLand(Ctx& c) {
    const std::string style = c.params.value("style", std::string("round"));
    if (style == "round") return shrineRound(c);
    if (style == "columns") return shrineColumns(c);
    if (style == "north") return shrineNorth(c);
    if (style == "desert") return shrineDesert(c);
    if (style == "jungle") return shrineJungle(c);
    if (style == "deep") return shrineDeep(c);
    throw std::runtime_error("portal_shrine: unknown style " + style);
}

// Where a portal stone lies (D-G39): built in the way and the stone of the land it leads to, whatever land it stands
// in. The stone rests at SHRINE_STONE: 0.9 m up, 0.4 m in front of the middle.
VoxelModel portalStonePlace(Ctx& c) {
    Rng& rng = c.rng;
    const std::string style = c.params.value("style", std::string("round"));
    const Masonry ms = masonry(c);
    const MaterialId rune = c.mats.id("portal_rune");
    const u64 seed = rng.next();
    ModelBuilder b({-34, -24, -34}, {35, 52, 35}, c.scale);
    const auto table = [&](vec3 half, float top) { // block with a flat top and the ring of runes around the stone
        slab(b, vec3(0, top * 0.5f - 6.0f, -4), vec3(half.x, top * 0.5f + 6.0f, half.z), 0, 0, 0, ms, rng.next());
        b.field(vec3(-half.x, top - 3.0f, -4 - half.z), vec3(half.x, top + 5.0f, -4 + half.z), [&](vec3 q) -> MaterialId { return q.y < top ? ms.main : AIR; });
        b.edit(vec3(-half.x - 3, top, -7 - half.z), vec3(half.x + 3, top + 4.0f, -1 + half.z), [&](vec3, MaterialId) { return AIR; });
        b.edit(vec3(-4, top - 1.0f, -8), vec3(4, top - 0.1f, 0), [&](vec3 q, MaterialId m) {
            const float r = glm::length(vec2(q.x, q.z + 4.0f));
            return m != AIR && r > 1.7f && r < 2.8f ? rune : m;
        });
    };
    const auto sign = [&](int x0, int y0, int z0, int count) { // runes on a front face
        for (int k = 0; k < count; ++k)
            for (int y = 0; y < 5; ++y)
                for (int x = -1; x <= 1; ++x) {
                    const u64 h = hash2(k, 77, seed);
                    if (!(x == 0 ? y == 2 || (h >> y & 1) : (h >> (y + 6) & 1))) continue;
                    for (int z = z0; z < z0 + 16; ++z)
                        if (b.get({x0 + x, y0 + k * 7 + y, z}) != AIR) {
                            b.set({x0 + x, y0 + k * 7 + y, z}, rune);
                            break;
                        }
                }
    };
    if (style == "north") { // cairn before a leaning rune stone
        slab(b, vec3(0, 14, 9), vec3(9, 26, 4), 0.05f, -0.08f, rng.range(-0.06f, 0.06f), ms, rng.next());
        sign(0, 14, 0, 3);
        for (int i = 0; i < 26; ++i) {
            const float a = rng.range(0.0f, 2 * PI), r = rng.range(3.0f, 15.0f);
            b.blob(vec3(std::cos(a) * r, 6.5f - r * 0.45f, -4 + std::sin(a) * r * 0.8f), vec3(rng.range(2.5f, 4.5f), rng.range(1.6f, 2.6f), rng.range(2.5f, 4.0f)), rng.chance(0.3f) ? ms.dark : rng.chance(0.2f) ? ms.light : ms.main, 0.2f, 0.4f, rng.next());
        }
        table(vec3(6, 0, 5), 9.0f);
    } else if (style == "desert") { // stump of an obelisk with a basin at its foot
        const float cut = rng.range(24.0f, 40.0f);
        b.field(vec3(-10, -20, 2), vec3(10, 50, 18), [&](vec3 q) -> MaterialId {
            const float half = q.y < 3.0f ? 7.5f : 5.6f - q.y * 0.03f;
            if (std::max(std::abs(q.x), std::abs(q.z - 10.0f)) > half || q.y > cut + q.x * 0.7f + 2.0f * valueNoise3(q * 0.3f, seed)) return AIR;
            return ms.at(static_cast<int>(std::floor(q.x + q.z)) + 100, static_cast<int>(std::floor(q.y)) + 60);
        });
        sign(0, 12, 0, 2);
        table(vec3(7, 0, 4.5f), 9.0f);
        slab(b, vec3(rng.range(-22.0f, -16.0f), 2, rng.range(-12.0f, 8.0f)), vec3(9, 4, 4), rng.range(0.0f, 3.0f), 0, 0.1f, ms, rng.next());
    } else if (style == "jungle") { // offering bowl before a great stone face
        const vec3 at(0, 16, 12);
        b.field(at - vec3(16, 36, 11), at + vec3(16, 19, 13), [&](vec3 q) -> MaterialId {
            const vec3 d = q - at, e = glm::abs(d) / vec3(13.5f, 18.0f, 10.0f);
            if (std::pow(e.x, 4.0f) + std::pow(e.y, 4.0f) + std::pow(e.z, 4.0f) > 1.0f && !(d.y < -12.0f && std::abs(d.x) < 14.0f && std::abs(d.z) < 9.5f)) return AIR;
            if (d.z < -6.0f) {
                const float ex = std::abs(std::abs(d.x) - 5.4f);
                if (ex < 2.6f && std::abs(d.y - 4.0f) < 1.9f) return d.z < -8.0f ? AIR : ex < 1.1f ? rune : ms.dark;
                if (std::abs(d.y + 6.0f) < 1.4f && std::abs(d.x) < 6.5f && d.z < -8.2f) return AIR;
                if (std::abs(d.x) < 1.8f && d.y > -4.0f && d.y < 4.0f) return ms.light;
            }
            return valueNoise3(q * 0.13f, seed) > 0.35f ? ms.dark : ms.main;
        });
        table(vec3(6, 0, 4.5f), 9.0f);
    } else { // small table grave: two uprights and a cover stone, open to the front
        table(vec3(6, 0, 5), 9.0f);
        for (const float sx : {-1.0f, 1.0f}) slab(b, vec3(sx * 12.0f, 7, 2), vec3(3, 18, 10), sx * 0.06f, 0, sx * rng.range(-0.06f, 0.04f), ms, rng.next());
        slab(b, vec3(0, 9, 13), vec3(10, 16, 2.6f), 0, 0, 0, ms, rng.next());
        slab(b, vec3(0, 27.5f, 2), vec3(18, 3.2f, 14), rng.range(-0.1f, 0.1f), 0.07f, rng.range(-0.06f, 0.06f), ms, rng.next());
        sign(-12, 10, -20, 1), sign(12, 10, -20, 1);
    }
    const float mossy = c.num("moss", 0.5f);
    for (const MaterialId m : {ms.main, ms.dark, ms.light}) mossTops(b, {-33, 0, -33}, {33, 50, 33}, m, c.mats.id("moss"), mossy * 0.55f, seed + 5);
    b.edit(vec3(-1.5f, 8, -5.5f), vec3(1.5f, 8.9f, -2.5f), [&](vec3, MaterialId m) { return m == AIR ? ms.main : m; });
    return b.build();
}
} // namespace

GenFn shrineGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {{"portal_shrine", portalShrineLand}, {"portal_stone_place", portalStonePlace}};
    const auto it = r.find(name);
    return it == r.end() ? largeRuinGenerator(name) : it->second;
}

} // namespace vox::generators::kit
