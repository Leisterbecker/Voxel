// Signs along the ways to wonders (D-H30), mines, catacombs and smugglers (D-H31, CaveTrails.cpp): each kind of goal announces
// itself with things of its own. Drawn in design units of 0.1 m, front (-z) towards the wonder.
#include "world/GeneratorKit.hpp"
#include "core/Hash.hpp"
#include "world/Noise.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {
namespace {
constexpr float PI = 3.14159265f;

// Dwarven bridge: a squat lamp post on a stepped foot. `lit` = chance that the lamp still burns, `broken` = chance of a stump.
VoxelModel lampPost(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wall = c.mat("wall", "stone_brick"), dark = c.mat("dark", "stone_brick_dark"), metal = c.mats.id("bronze_green"), lamp = c.mats.id("lantern_glow"), glass = c.mats.id("glass");
    ModelBuilder b({-6, -3, -6}, {6, 24, 6}, c.scale);
    b.box({-3, -3, -3}, {3, 1, 3}, dark), b.box({-2, 2, -2}, {2, 3, 2}, wall);
    if (rng.chance(c.num("broken", 0.25f))) { // snapped off, the head lies beside it
        const int h = rng.rangeInt(5, 10);
        for (int y = 4; y <= h; ++y)
            for (int z = -1; z <= 1; ++z)
                for (int x = -1; x <= 1; ++x)
                    if (y < h - 1 || rng.chance(0.5f)) b.set({x, y, z}, y % 4 == 0 ? dark : wall);
        const int side = rng.chance(0.5f) ? 1 : -1;
        b.box({4 * side, 0, -4}, {5 * side, 1, -1}, wall), b.set({4 * side, 0, 1}, metal), b.set({4 * side, 1, 1}, glass);
        return b.build();
    }
    b.box({-1, 4, -1}, {1, 14, 1}, wall);
    b.box({-1, 8, -1}, {1, 8, 1}, dark);
    b.box({-2, 15, -2}, {2, 15, 2}, dark);
    const MaterialId light = rng.chance(c.num("lit", 0.7f)) ? lamp : glass;
    for (int y = 16; y <= 18; ++y)
        for (int z = -1; z <= 1; ++z)
            for (int x = -1; x <= 1; ++x) b.set({x, y, z}, x && z ? metal : light);
    b.box({-2, 19, -2}, {2, 19, 2}, metal), b.box({-1, 20, -1}, {1, 20, 1}, metal), b.set({0, 21, 0}, metal);
    return b.build();
}

// Milestone: a slab with a rounded head; on its face an arch over a road, the sign of the bridge.
VoxelModel milestone(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wall = c.mat("wall", "stone_brick"), dark = c.mat("dark", "stone_brick_dark"), rune = c.mat("rune", "portal_rune");
    static const char* sign[7] = {"..###..", ".#...#.", "#.....#", "#.....#", "#######", ".......", "..#.#.."};
    ModelBuilder b({-6, -3, -4}, {6, 15, 4}, c.scale);
    b.box({-5, -3, -2}, {5, 0, 2}, dark);
    const u64 seed = rng.next();
    for (int y = 1; y <= 13; ++y)
        for (int x = -4; x <= 4; ++x) {
            if (y > 9 && x * x + (y - 9) * (y - 9) > 19) continue;
            for (int z = -1; z <= 1; ++z)
                if (hashToFloat(hash3(x, y, z, seed)) > (y > 10 ? 0.12f : 0.0f)) b.set({x, y, z}, wall);
        }
    for (int r = 0; r < 7; ++r)
        for (int x = 0; x < 7; ++x)
            if (sign[r][x] == '#') b.set({x - 3, 11 - r, -1}, rune), b.set({x - 3, 11 - r, 1}, rune); // seen from both ways
    return b.build();
}

// Paving that shows through the floor of the passage, sunk and half lost.
VoxelModel paving(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId a = c.mat("wall", "stone_brick"), d = c.mat("dark", "stone_brick_dark");
    ModelBuilder b({-11, -2, -13}, {11, 2, 13}, c.scale);
    for (int j = -2; j <= 2; ++j)
        for (int i = -2; i <= 1; ++i) {
            const int x0 = i * 5 + (j & 1 ? 2 : 0), z0 = j * 5 - 2;
            if (rng.chance(0.18f + 0.09f * static_cast<float>(j * j))) continue;
            const int top = rng.chance(0.25f) ? 1 : 0;
            b.box({x0, -2, z0}, {x0 + 3, top, z0 + 3}, rng.chance(0.3f) ? d : a);
        }
    return b.build();
}

// Root heart: roots crawl along the floor towards it, a vein of sap glows on them.
VoxelModel crawlingRoots(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "acacia_bark"), dark = c.mat("barkDark", "oak_bark_dark"), sap = c.mat("sap", "sap_gold"), moss = c.mat("moss", "cave_moss");
    ModelBuilder b({-12, -4, -22}, {12, 10, 22}, c.scale);
    const int n = rng.rangeInt(2, 3);
    for (int i = 0; i < n; ++i) {
        const float x0 = (static_cast<float>(i) - 0.5f * static_cast<float>(n - 1)) * 6.0f + rng.range(-1.5f, 1.5f), swing = rng.range(1.5f, 3.5f), phase = rng.range(0.0f, 6.0f);
        const float thick = rng.range(1.5f, 2.4f), arch = i == 0 ? rng.range(2.0f, 4.0f) : 0.0f;
        vec3 last(0.0f);
        for (int s = 0; s <= 20; ++s) {
            const float t = static_cast<float>(s) / 20.0f, z = 20.0f - 40.0f * t;
            const vec3 p(x0 + swing * std::sin(t * 5.0f + phase), -0.4f + arch * std::sin(t * PI) + 0.8f * std::sin(t * 9.0f + phase) - 3.0f * std::pow(std::abs(2.0f * t - 1.0f), 6.0f), z);
            const float r = thick * (0.55f + 0.55f * t); // thicker towards the heart
            if (s > 0) {
                b.capsule(last, p, r, r, s % 5 == 0 ? dark : bark);
                if (hashToFloat(hash3(s, i, 7, c.rng.next())) < 0.75f) b.capsule(last + vec3(0, r, 0), p + vec3(0, r, 0), 0.5f, 0.5f, sap);
                else b.capsule(last + vec3(0.6f, r, 0), p + vec3(0.6f, r, 0), 0.6f, 0.6f, moss);
            }
            last = p;
        }
    }
    return b.build();
}

// Root heart: a shoot breaks out of the ground and curls over, a drop of light at its tip.
VoxelModel sapShoot(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "acacia_bark"), sap = c.mat("sap", "sap_gold"), moss = c.mat("moss", "cave_moss"), soil = c.mats.id("dirt");
    ModelBuilder b({-9, -4, -11}, {9, 24, 9}, c.scale);
    b.blob(vec3(0, -0.8f, 0), vec3(4.5f, 1.8f, 4.0f), soil, 0.3f, 0.4f, rng.next(), false);
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const float h = rng.range(9.0f, 18.0f), x = rng.range(-3.0f, 3.0f), lean = rng.range(3.0f, 6.0f);
        vec3 last(x, -3, 1);
        for (int s = 1; s <= 12; ++s) {
            const float t = static_cast<float>(s) / 12.0f;
            const vec3 p(x + 1.2f * std::sin(t * 4.0f), h * std::sin(t * 2.1f), 1.0f - lean * t * t * 1.4f);
            b.capsule(last, p, 1.5f - 0.9f * t, 1.4f - 0.9f * t, bark);
            last = p;
        }
        b.blob(last - vec3(0, 1.2f, 0), vec3(1.2f, 1.6f, 1.2f), sap, 0.0f, 0.1f, 1, false);
    }
    for (int i = 0; i < 9; ++i) b.setIfAir({rng.rangeInt(-5, 5), 0, rng.rangeInt(-4, 4)}, moss);
    return b.build();
}

// Mirror lake: white petals blown together on the floor.
VoxelModel petals(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId petal = c.mat("petal", "moon_petal"), leaf = c.mat("leaf", "moon_leaf_dim");
    ModelBuilder b({-11, -1, -14}, {11, 2, 14}, c.scale);
    for (int i = rng.rangeInt(26, 48); i > 0; --i) { // a drifted streak, dense in the middle
        const float t = rng.range(-1.0f, 1.0f), w = 5.0f * (1.0f - t * t) + 1.0f;
        b.set({static_cast<int>(std::floor(2.5f * std::sin(t * 2.5f) + w * (rng.uniform() - rng.uniform()))), 0, static_cast<int>(std::floor(12.0f * t))}, rng.chance(0.8f) ? petal : leaf);
    }
    return b.build();
}

// Mirror lake: a bowl of pale stone with clear water in which petals float.
VoxelModel mirrorBowl(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "flowstone_white"), water = c.mats.id("water_warm"), petal = c.mats.id("moon_petal"), glow = c.mats.id("moon_leaf");
    ModelBuilder b({-7, -2, -7}, {7, 8, 7}, c.scale);
    for (int z = -6; z <= 6; ++z)
        for (int x = -6; x <= 6; ++x) {
            const float r = std::hypot(static_cast<float>(x), static_cast<float>(z));
            if (r < 2.6f) b.box({x, -2, z}, {x, 2, z}, stone);
            for (int y = 2; y <= 5; ++y) {
                const float out = 2.6f + 1.25f * static_cast<float>(y - 1);
                if (r < std::min(out, 6.2f)) b.set({x, y, z}, y >= 4 && r < std::min(out, 6.2f) - 1.3f ? (y == 4 ? water : AIR) : stone);
            }
        }
    for (int i = rng.rangeInt(2, 4); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), r = rng.range(1.0f, 3.5f);
        b.set({static_cast<int>(std::cos(a) * r), 5, static_cast<int>(std::sin(a) * r)}, i == 1 ? glow : petal);
    }
    return b.build();
}

// Mirror lake: a sapling of the white tree.
VoxelModel moonSapling(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mats.id("moon_bark"), leaf = c.mats.id("moon_leaf"), dim = c.mats.id("moon_leaf_dim"), petal = c.mats.id("moon_petal");
    ModelBuilder b({-9, -3, -9}, {9, 24, 9}, c.scale);
    const float h = rng.range(10.0f, 15.0f), bend = rng.range(-2.0f, 2.0f);
    b.capsule(vec3(0, -3, 0), vec3(bend * 0.4f, h * 0.5f, 0), 1.0f, 0.8f, bark), b.capsule(vec3(bend * 0.4f, h * 0.5f, 0), vec3(bend, h, -1), 0.8f, 0.5f, bark);
    for (int i = 0; i < 4; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI), y = h * rng.range(0.55f, 0.95f), r = rng.range(3.0f, 5.0f);
        const vec3 tip(bend + std::cos(a) * r, y + 2.5f, std::sin(a) * r);
        b.capsule(vec3(bend * y / h, y, 0), tip, 0.5f, 0.5f, bark);
        for (int k = 0; k < 16; ++k) b.setIfAir(ivec3(glm::floor(tip + vec3(rng.range(-2.2f, 2.2f), rng.range(-1.2f, 1.6f), rng.range(-2.2f, 2.2f)))), rng.chance(0.4f) ? leaf : dim);
    }
    for (int i = 0; i < 10; ++i) b.setIfAir({rng.rangeInt(-6, 6), 0, rng.rangeInt(-6, 6)}, petal);
    return b.build();
}

// Titan's hand: a petrified finger sticks out of the ground and points at it.
VoxelModel stoneFinger(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "granite_light"), dark = c.mat("dark", "granite_dark"), nail = c.mat("nail", "limestone"), ring = c.mat("ring", "gold_coin"), moss = c.mat("moss", "moss");
    ModelBuilder b({-8, -5, -21}, {8, 20, 9}, c.scale);
    const u64 seed = rng.next();
    const float up = rng.range(7.0f, 11.0f);
    const vec3 joint[4] = {vec3(0, -4, 4), vec3(0, up, 1), vec3(0, up + 3.0f, -8), vec3(0, up + 1.5f, -17)};
    const float r[4] = {4.2f, 3.9f, 3.4f, 2.6f};
    b.field(vec3(-7, -5, -21), vec3(7, 18, 9), [&](vec3 q) -> MaterialId {
        float d = 1e9f, at = 0.0f;
        for (int i = 0; i < 3; ++i) {
            const vec3 e = joint[i + 1] - joint[i];
            const float t = std::clamp(glm::dot(q - joint[i], e) / glm::dot(e, e), 0.0f, 1.0f);
            const float rr = glm::mix(r[i], r[i + 1], t) + 0.5f * std::exp(-30.0f * std::min(t * t, (1 - t) * (1 - t))); // knuckles
            const float k = glm::length(q - joint[i] - e * t) - rr;
            if (k < d) d = k, at = static_cast<float>(i) + t;
        }
        const float n = valueNoise3(q * 0.35f, seed);
        if (d > 0.35f * n) return AIR;
        if (at > 2.72f && q.y > joint[3].y + 1.0f && std::abs(q.x) < 1.9f) return nail;
        if (at > 0.42f && at < 0.58f) return ring;
        if (n > 0.35f && q.y > 2.0f && d > -1.2f) return moss;
        return valueNoise3(vec3(q.x, q.y * 3.0f, q.z) * 0.25f, seed + 1) > 0.32f ? dark : stone;
    });
    return b.build();
}

// Titan's hand: print of a giant fingertip pressed into the ground: a low rim, the ridges of the skin inside.
VoxelModel fingerprint(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "granite_light"), dark = c.mat("dark", "granite_dark"), vein = c.mat("vein", "quartz");
    ModelBuilder b({-9, -2, -12}, {9, 2, 12}, c.scale);
    const float k = rng.range(-0.25f, 0.25f);
    for (int z = -11; z <= 11; ++z)
        for (int x = -8; x <= 8; ++x) {
            const float u = (static_cast<float>(x) + k * static_cast<float>(z)) / 7.0f, v = static_cast<float>(z) / 10.5f, d = std::hypot(u, v);
            if (d > 1.0f) continue;
            const float whorl = std::hypot(u * 7.0f, v * 7.0f + 2.0f) * 1.5f;
            const bool ridge = std::sin(whorl) > 0.0f;
            if (d > 0.86f) b.box({x, 0, z}, {x, 1, z}, hashToFloat(hash2(x, z, 6)) < 0.3f ? dark : stone); // the rock that was pushed aside
            else if (ridge) b.set({x, 0, z}, hashToFloat(hash2(x, z, 5)) < 0.22f ? vein : stone);
        }
    return b.build();
}
// Mine: a stretch of the old rails that once led further, sleepers rotten or gone.
VoxelModel lostRails(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("wood", "deadwood"), dark = c.mat("dark", "timber_dark"), rail = c.mat("rail", "iron_rust"), old = c.mat("old", "iron_rust_dark");
    ModelBuilder b({-9, -2, -17}, {9, 5, 17}, c.scale);
    for (int z = -14; z <= 14; z += 7) {
        if (rng.chance(0.2f)) continue;
        const int skew = rng.rangeInt(-1, 1), l = rng.rangeInt(5, 7), r = rng.rangeInt(5, 7);
        const MaterialId m = rng.chance(0.4f) ? dark : wood;
        for (int x = -l; x <= r; ++x) b.box({x, -1, z + (x > 0 ? skew : 0)}, {x, 0, z + 1 + (x > 0 ? skew : 0)}, m);
    }
    for (const int side : {-1, 1}) {
        const int from = rng.rangeInt(-16, -9), to = rng.rangeInt(6, 16), gap = rng.rangeInt(from, to + 8);
        const float bend = rng.chance(0.35f) ? rng.range(1.0f, 3.0f) : 0.0f; // the end of it is torn up
        for (int z = from; z <= to; ++z) {
            if (std::abs(z - gap) < 2) continue;
            const float t = std::max(0.0f, static_cast<float>(z - to + 8) / 8.0f);
            b.set({side * 3 + static_cast<int>(std::round(static_cast<float>(side) * bend * t * t)), 1 + static_cast<int>(std::round(bend * t * t)), z}, rng.chance(0.3f) ? old : rail);
        }
    }
    return b.build();
}

// Mine: broken rock tipped out, the ore of that mine shows in it.
VoxelModel spoilHeap(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId rock = c.mat("rock", "stone_dark"), grit = c.mat("grit", "gravel"), ore = c.mat("ore", "ore_iron"), rich = c.mat("rich", "ore_iron_dark"), gangue = c.mat("gangue", "ochre_rock");
    ModelBuilder b({-11, -4, -11}, {11, 9, 11}, c.scale);
    const float h = rng.range(2.5f, 4.5f), rx = rng.range(6.0f, 8.5f), rz = rng.range(5.0f, 7.5f);
    const u64 seed = rng.next();
    b.field(vec3(-10, -3, -10), vec3(10, 8, 10), [&](vec3 q) -> MaterialId {
        const float d = std::hypot(q.x / rx, q.z / rz);
        if (q.y > h * (1.0f - d) + 0.9f * valueNoise3(q * 0.4f, seed) - 0.3f) return AIR;
        return valueNoise3(q * 0.7f, seed + 1) > 0.25f ? rock : grit;
    });
    for (int i = rng.rangeInt(9, 14); i > 0; --i) { // lumps on it, every other one holds ore
        const float a = rng.range(0.0f, 2.0f * PI), r = rng.uniform(), s = rng.range(0.9f, 1.8f);
        const vec3 p(std::cos(a) * r * rx * 1.15f, std::max(h * (1.0f - r), 0.3f) + 0.2f, std::sin(a) * r * rz * 1.15f);
        b.blob(p, vec3(s, 0.8f * s, s), i % 2 ? (i % 4 == 1 ? ore : gangue) : rock, 0.25f, 0.5f, rng.next(), false);
        if (i % 2) b.set(ivec3(glm::floor(p + vec3(0, 0.8f * s, 0))), rich), b.set(ivec3(glm::floor(p + vec3(s, 0, 0))), i % 3 ? ore : rich);
    }
    return b.build();
}

// Mine: a pit prop still stands, its cap broken, a lamp on a nail, a pick leaning on it.
VoxelModel pitProp(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("wood", "deadwood"), dark = c.mat("dark", "timber_dark"), iron = c.mats.id("iron_rust"), lamp = c.mats.id("lantern_glow"), glass = c.mats.id("glass"), helve = c.mats.id("planks_old");
    ModelBuilder b({-10, -3, -7}, {10, 24, 7}, c.scale);
    const float lean = rng.range(-2.0f, 2.0f), h = rng.range(15.0f, 19.0f);
    b.capsule(vec3(0, -3, 0), vec3(lean, h, 0), 1.7f, 1.5f, wood);
    const float droop = rng.range(2.0f, 6.0f), side = rng.chance(0.5f) ? 1.0f : -1.0f; // the cap: one short end up, the long one hangs
    b.capsule(vec3(lean - side * 3.0f, h + 1.5f, 0), vec3(lean, h + 1.5f, 0), 1.4f, 1.4f, dark), b.capsule(vec3(lean, h + 1.5f, 0), vec3(lean + side * 7.0f, h + 1.0f - droop, 0), 1.4f, 1.0f, dark);
    const int x = static_cast<int>(std::round(lean * 0.6f - side * 3.0f)), y = static_cast<int>(h * 0.6f);
    b.box({std::min(x, x + static_cast<int>(side)), y + 4, 0}, {std::max(x, x + static_cast<int>(side)), y + 4, 0}, iron);
    b.box({x - 1, y + 3, -1}, {x + 1, y + 3, 1}, iron), b.box({x - 1, y, -1}, {x + 1, y, 1}, iron);
    b.box({x, y + 1, 0}, {x, y + 2, 0}, rng.chance(c.num("lit", 0.35f)) ? lamp : glass);
    if (rng.chance(0.6f)) { // the pick
        const float px = side * 4.5f;
        b.capsule(vec3(px, 0, -3), vec3(px * 0.45f, 8, -1.5f), 0.5f, 0.5f, helve);
        b.capsule(vec3(px * 0.45f - 3.0f, 7.0f, -2), vec3(px * 0.45f, 8.4f, -2), 0.3f, 0.6f, iron), b.capsule(vec3(px * 0.45f, 8.4f, -2), vec3(px * 0.45f + 3.0f, 7.0f, -2), 0.6f, 0.3f, iron);
    }
    for (int i = 0; i < 6; ++i) b.setIfAir({rng.rangeInt(-7, 7), 0, rng.rangeInt(-4, 5)}, rng.chance(0.5f) ? wood : dark); // splinters
    return b.build();
}

// Catacombs: candles on a slab, wax run down its sides, a few of them never go out.
VoxelModel graveCandles(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId slab = c.mat("slab", "statue_stone"), wax = c.mat("wax", "plaster_white"), glow = c.mat("glow", "lantern_glow"), soot = c.mats.id("charcoal");
    ModelBuilder b({-8, -3, -6}, {8, 14, 6}, c.scale);
    const int w = rng.rangeInt(4, 6), d = rng.rangeInt(2, 3);
    b.box({-w, -2, -d}, {w, 1, d}, slab);
    b.set({-w, 1, -d}, AIR), b.set({w, 1, d}, AIR);
    const float lit = c.num("lit", 0.45f);
    bool any = false;
    for (int x = -w + 1; x <= w - 1; x += 2) {
        const int z = rng.rangeInt(-d + 1, d - 1), tall = rng.rangeInt(1, 6);
        if (rng.chance(0.2f)) continue;
        b.box({x, 2, z}, {x, 1 + tall, z}, wax);
        const bool burns = rng.chance(lit) || (!any && x >= w - 2);
        any |= burns;
        b.set({x, 2 + tall, z}, burns ? glow : soot);
        for (int i = 0; i < 3; ++i) b.setIfAir({x + rng.rangeInt(-1, 1), 2, z + rng.rangeInt(-1, 1)}, wax);
        if (rng.chance(0.5f))
            for (int y = 1; y >= rng.rangeInt(-1, 1); --y) b.set({x, y, d + 1}, wax);
    }
    return b.build();
}

// Catacombs: skulls piled up on crossed long bones, all of them look the way one comes from.
VoxelModel skullPile(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bone = c.mat("bone", "bone"), dark = c.mat("dark", "bone_dark"), socket = c.mat("socket", "charcoal");
    ModelBuilder b({-11, -2, -8}, {11, 16, 9}, c.scale);
    for (int i = rng.rangeInt(4, 7); i > 0; --i) {
        const float a = rng.range(-0.7f, 0.7f) + (rng.chance(0.3f) ? 1.5f : 0.0f), x = rng.range(-4.0f, 4.0f), z = rng.range(-3.0f, 3.0f), l = rng.range(3.5f, 5.0f), y = rng.range(0.3f, 1.4f);
        const vec3 u(std::cos(a) * l, 0, std::sin(a) * l), p(x, y, z);
        b.capsule(p - u, p + u, 0.6f, 0.6f, i % 3 ? bone : dark);
        b.setIfAir(ivec3(glm::floor(p + u * 1.15f)) + ivec3(0, 1, 0), bone), b.setIfAir(ivec3(glm::floor(p - u * 1.15f)) + ivec3(0, 1, 0), bone);
    }
    auto skull = [&](int x, int y, int z) {
        const MaterialId m = rng.chance(0.3f) ? dark : bone;
        b.box({x - 2, y + 2, z - 2}, {x + 2, y + 4, z + 2}, m), b.box({x - 1, y + 5, z - 2}, {x + 1, y + 5, z + 1}, m), b.box({x - 1, y, z - 1}, {x + 1, y + 1, z + 2}, m);
        b.set({x - 2, y + 4, z - 2}, AIR), b.set({x + 2, y + 4, z - 2}, AIR);
        b.set({x - 1, y + 3, z + 2}, socket), b.set({x + 1, y + 3, z + 2}, socket), b.set({x, y + 2, z + 2}, socket), b.set({x, y, z + 2}, socket);
    };
    const int base = rng.rangeInt(2, 3);
    for (int i = 0; i < base; ++i) skull(i * 6 - 3 * (base - 1), 1, rng.rangeInt(-1, 1));
    if (base == 3 || rng.chance(0.6f)) skull(base == 3 ? -3 : 0, 7, 0);
    if (base == 3 && rng.chance(0.5f)) skull(3, 7, 0);
    return b.build();
}

// Catacombs: a small leaning grave slab with a cross, seen from both ways.
VoxelModel graveSlab(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("slab", "statue_stone"), mark = c.mat("mark", "timber_dark"), moss = c.mat("moss", "lichen"), bone = c.mat("bone", "bone");
    ModelBuilder b({-8, -4, -6}, {8, 17, 6}, c.scale);
    const int h = rng.rangeInt(10, 13);
    const float lean = rng.range(-0.22f, 0.22f);
    const u64 seed = rng.next();
    for (int y = -3; y <= h; ++y)
        for (int x = -4; x <= 4; ++x) {
            if (y > h - 3 && std::abs(x) > 4 - (y - h + 3)) continue;
            const float chip = hashToFloat(hash3(x, y, 0, seed));
            if (y > h - 5 && chip < 0.06f) continue;
            const int z = static_cast<int>(std::round(lean * static_cast<float>(y)));
            const bool cross = (x == 0 && y >= h - 9 && y <= h - 2) || (y == h - 4 && std::abs(x) <= 2);
            b.set({x, y, z}, stone), b.set({x, y, z - 1}, cross ? mark : chip > 0.9f ? moss : stone), b.set({x, y, z + 1}, cross ? mark : chip > 0.84f ? moss : stone);
        }
    if (rng.chance(0.6f)) b.capsule(vec3(-5, 0.4f, 4), vec3(3, 0.4f, 4.5f), 0.6f, 0.6f, bone);
    return b.build();
}

// Smugglers: a hooded lamp on an iron arm. Its light falls away from the hiding place, where those come from who know it.
VoxelModel hoodedLamp(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("wood", "timber_dark"), iron = c.mats.id("iron_dark"), lamp = c.mats.id("lantern_glow"), rope = c.mats.id("wattle");
    ModelBuilder b({-6, -5, -5}, {6, 24, 9}, c.scale);
    const float lean = rng.range(-1.2f, 1.2f);
    b.capsule(vec3(0, -5, 0), vec3(lean, 19, 0), 1.2f, 0.9f, wood);
    const int x = static_cast<int>(std::round(lean * 0.9f));
    b.box({x, 18, 0}, {x, 18, 4}, iron), b.set({x, 17, 4}, iron);
    b.box({x - 1, 12, 3}, {x + 1, 16, 5}, iron);         // the hood, open on one side
    b.box({x, 13, 5}, {x, 15, 5}, lamp), b.set({x, 14, 4}, lamp);
    for (const int y : {6, 7}) b.box({x - 1, y, -1}, {x + 1, y, 1}, rope);
    b.capsule(vec3(static_cast<float>(x), 6, 1), vec3(static_cast<float>(x) + 1.0f, 2, 2), 0.4f, 0.4f, rope);
    return b.build();
}

// Smugglers: a heap of stones like any other, but for the long one on top: it points, and has a dab of chalk.
VoxelModel pointingCairn(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId a = c.mat("stone", "stone"), d = c.mat("dark", "stone_dark"), chalk = c.mat("chalk", "chalk"), moss = c.mat("moss", "lichen");
    ModelBuilder b({-9, -3, -11}, {9, 14, 9}, c.scale);
    float y = 0.0f;
    const int n = rng.rangeInt(3, 5);
    for (int i = 0; i < n; ++i) {
        const float r = 5.6f - 0.9f * static_cast<float>(i) + rng.range(-0.5f, 0.5f), h = rng.range(1.1f, 1.7f);
        b.blob(vec3(rng.range(-0.8f, 0.8f), y + h - (i ? 0.4f : 1.0f), rng.range(-0.8f, 0.8f)), vec3(r, h, r * rng.range(0.75f, 1.0f)), i % 2 ? d : a, 0.12f, 0.35f, rng.next(), false);
        y += 1.7f * h - (i ? 0.4f : 1.0f);
    }
    for (int i = 0; i < 4; ++i) b.blob(vec3(rng.range(-7.0f, 7.0f), 0.2f, rng.range(-5.0f, 6.0f)), vec3(rng.range(1.0f, 1.8f)), rng.chance(0.5f) ? a : d, 0.2f, 0.4f, rng.next(), false);
    const int top = static_cast<int>(std::ceil(y)); // the pointer, sharp towards -z
    for (int z = -9; z <= 4; ++z) {
        const int w = z < -7 ? 0 : z < -3 ? 1 : 2;
        b.box({-w, top, z}, {w, top + (z > -5 ? 1 : 0), z}, hashToFloat(hash2(z, 3, 9)) < 0.3f ? d : a);
    }
    b.box({-1, top + 1, -4}, {0, top + 1, -3}, chalk), b.set({0, top + 1, -2}, chalk), b.set({2, top + 1, 2}, moss);
    return b.build();
}

// Smugglers: a barrel or a crate that fell off in the night and was left where it lay.
VoxelModel lostCargo(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId plank = c.mat("plank", "planks_old"), dark = c.mat("dark", "timber_dark"), hoop = c.mats.id("iron_rust"), rope = c.mats.id("wattle"), cloth = c.mats.id("cloth_faded"), jug = c.mats.id("pottery");
    ModelBuilder b({-10, -5, -11}, {10, 12, 11}, c.scale);
    if (rng.chance(0.55f)) { // the barrel lies on its side, sunk in, its lid broken
        const float yaw = rng.range(-0.6f, 0.6f), sunk = rng.range(0.5f, 2.2f);
        const u64 seed = rng.next();
        b.field(vec3(-9, -4, -9), vec3(9, 10, 9), [&](vec3 q) -> MaterialId {
            const float l = q.x * std::cos(yaw) + q.z * std::sin(yaw), s = q.z * std::cos(yaw) - q.x * std::sin(yaw), h = q.y - 4.6f + sunk;
            const float r = std::hypot(s, h), R = 5.0f - 0.022f * l * l;
            if (std::abs(l) > 7.2f || r > R) return AIR;
            if (r < R - 1.3f && (l > -6.0f)) return AIR;                                // hollow, open at one end
            if (hashToFloat(hash2(static_cast<i64>(std::floor(std::atan2(s, h) * 4.0f)), 1, seed)) < 0.12f && l > 1.0f) return AIR; // a stave is missing
            const float band = std::abs(std::abs(l) - 4.6f);
            return band < 0.6f ? hoop : static_cast<int>(std::floor(std::atan2(s, h) * 4.0f)) & 1 ? plank : dark;
        });
    } else { // the crate stands askew, its lid beside it
        const int s = rng.rangeInt(4, 5), h = rng.rangeInt(6, 8);
        for (int y = -2; y <= h; ++y)
            for (int z = -s; z <= s; ++z)
                for (int x = -s; x <= s; ++x) {
                    const bool wall = std::abs(x) == s || std::abs(z) == s || y <= 0, edge = std::abs(x) == s && std::abs(z) == s;
                    if (wall) b.set({x, y, z}, edge || y == h ? dark : (y & 1) ? plank : rng.chance(0.15f) ? dark : plank);
                }
        for (int z = -s; z <= s; ++z)
            if (z % 3) b.capsule(vec3(static_cast<float>(s) + 1.0f, 6.0f, static_cast<float>(z)), vec3(static_cast<float>(s) + 4.0f, 0, static_cast<float>(z)), 0.5f, 0.5f, plank);
        b.blob(vec3(0, 2.0f, 0), vec3(3.0f, 2.0f, 3.0f), cloth, 0.2f, 0.4f, rng.next(), false);
        b.box({-2, 3, 0}, {-1, 5, 1}, jug), b.set({1, 4, -1}, jug);
    }
    vec3 last(-7, 0.3f, 6);
    for (int i = 1; i <= 7; ++i) { // rope in the grass
        const vec3 p(-7.0f + 2.0f * static_cast<float>(i), 0.3f, 7.0f + 1.8f * std::sin(static_cast<float>(i) * 1.3f));
        b.capsule(last, p, 0.45f, 0.45f, rope), last = p;
    }
    return b.build();
}

// Portal shrine: a stone with the sign of the gate, bright on both faces.
VoxelModel gateRune(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "slate"), dark = c.mat("dark", "slate_dark"), moss = c.mat("moss", "lichen"), rune = c.mats.id("portal_rune");
    static const char* sign[9] = {"..###..", ".#...#.", "#..#..#", "#.###.#", "#..#..#", "#.....#", "#.....#", ".......", ".#.#.#."};
    ModelBuilder b({-7, -4, -4}, {7, 18, 4}, c.scale);
    const u64 seed = rng.next();
    const float broken = rng.range(-0.5f, 0.5f);
    for (int y = -4; y <= 16; ++y)
        for (int x = -6; x <= 6; ++x) {
            const float w = 5.6f - (y > 10 ? 0.35f * static_cast<float>(y - 10) : 0.0f) + 0.5f * valueNoise3(vec3(x * 0.3f, y * 0.3f, 0.5f), seed);
            if (std::abs(static_cast<float>(x)) > w || static_cast<float>(y) > 15.0f + broken * static_cast<float>(x)) continue;
            for (int z = -2; z <= 1; ++z)
                if ((z > -2 && z < 1) || y < 14) b.set({x, y, z}, y > 13 && hashToFloat(hash3(x, y, z, seed)) < 0.4f ? moss : hashToFloat(hash3(x / 3, y / 3, z, seed)) < 0.25f ? dark : stone);
        }
    for (int r = 0; r < 9; ++r)
        for (int x = 0; x < 7; ++x)
            if (sign[r][x] == '#') b.set({x - 3, 11 - r, -2}, rune), b.set({x - 3, 11 - r, 1}, rune);
    return b.build();
}

// Portal shrine: its gate once more, knee-high, with a last glimmer in the seam.
VoxelModel smallArch(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "slate"), dark = c.mat("dark", "slate_dark"), light = c.mat("light", "slate_light"), glow = c.mats.id("portal_glow");
    ModelBuilder b({-9, -4, -5}, {9, 18, 5}, c.scale);
    const u64 seed = rng.next();
    const bool fallen = rng.chance(0.4f); // the crown is gone
    b.field(vec3(-9, -4, -4), vec3(9, 17, 4), [&](vec3 q) -> MaterialId {
        const float ax = std::abs(q.x), d = std::hypot(q.x, q.y - 9.0f), az = std::abs(q.z);
        if (q.y < 1.0f) return ax < 8.0f && az < 3.6f ? dark : AIR;
        const bool pillar = q.y < 9.0f && ax > 4.0f && ax < 7.0f && az < 2.0f, arch = q.y >= 9.0f && d > 4.0f && d < 7.0f && az < 2.0f;
        if (!pillar && !arch) return AIR;
        if (fallen && arch && q.x > -1.5f + 1.5f * valueNoise3(q * 0.4f, seed)) return AIR;
        if ((pillar ? ax : d) < 5.0f && az < 0.6f) return hashToFloat(hash3(static_cast<i64>(std::floor(q.x)), static_cast<i64>(std::floor(q.y)), 1, seed)) < 0.7f ? glow : stone;
        const float r = hashToFloat(hash3(static_cast<i64>(std::floor(q.x / 3.0f)), static_cast<i64>(std::floor(q.y / 3.0f)), 2, seed));
        return r < 0.25f ? dark : r > 0.85f ? light : stone;
    });
    if (fallen) b.blob(vec3(5.0f, 1.8f, -3.4f), vec3(2.4f, 1.6f, 1.6f), stone, 0.2f, 0.4f, rng.next(), false);
    return b.build();
}

// Portal shrine: a piece of a ring that does not fall any more.
VoxelModel hoveringPiece(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "slate"), dark = c.mat("dark", "slate_dark"), light = c.mat("light", "slate_light"), glow = c.mats.id("portal_glow"), rune = c.mats.id("portal_rune");
    ModelBuilder b({-10, -4, -10}, {10, 20, 10}, c.scale);
    const u64 seed = rng.next();
    const float a = rng.range(0.0f, 6.28f), up = rng.range(9.0f, 12.0f);
    const vec3 u(std::cos(a), rng.range(-0.25f, 0.25f), std::sin(a)), v(-std::sin(a), 0.0f, std::cos(a));
    b.field(vec3(-9, 5, -9), vec3(9, 18, 9), [&](vec3 q) -> MaterialId {
        const vec3 p = q - vec3(0, up, 0);
        const float s = glm::dot(p, u), r = glm::dot(p, v) + 0.035f * s * s, h = p.y - u.y * s, worn = 0.8f * valueNoise3(q * 0.3f, seed);
        if (std::abs(s) > 7.0f + worn * 2.0f || std::abs(r) > 2.4f + worn || std::abs(h) > 3.0f + worn) return AIR;
        if (h < -2.2f && std::abs(r) < 1.0f) return glow;
        if (std::abs(h) < 1.2f && std::abs(r) > 1.7f && (static_cast<int>(std::floor(s + 20.0f)) % 3)) return rune;
        const float k = hashToFloat(hash3(static_cast<i64>(std::floor(s / 4.0f)), static_cast<i64>(std::floor(h / 3.0f)), 2, seed));
        return k < 0.25f ? dark : k > 0.85f ? light : stone;
    });
    for (int i = 0; i < 7; ++i) // rubble below, crumbs in the air
        b.blob(vec3(rng.range(-6.5f, 6.5f), rng.range(-0.4f, 0.4f), rng.range(-6.5f, 6.5f)), vec3(rng.range(1.0f, 2.2f)), rng.chance(0.4f) ? dark : stone, 0.2f, 0.4f, rng.next(), false);
    for (int i = 0; i < 5; ++i) b.set({rng.rangeInt(-6, 6), rng.rangeInt(3, 6), rng.rangeInt(-6, 6)}, rng.chance(0.3f) ? glow : stone);
    return b.build();
}

// Dwarven forge: a small anvil on a block, a hammer and bars somebody put down beside it. Some have tipped over.
VoxelModel fieldAnvil(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId iron = c.mat("iron", "iron_dark"), rust = c.mats.id("iron_rust"), wood = c.mats.id("wood_sunken"), bar = c.mats.id(rng.chance(0.3f) ? "ore_mithril" : rng.chance(0.4f) ? "ore_gold" : "ore_iron_dark");
    ModelBuilder b({-12, -3, -9}, {12, 14, 9}, c.scale);
    const bool tipped = rng.chance(0.35f);
    b.box({-3, -3, -3}, {3, 4, 3}, wood), b.box({-3, 2, -3}, {3, 2, 3}, rust);
    auto anvil = [&](ivec3 at) {
        b.box(at + ivec3(-3, 0, -2), at + ivec3(3, 0, 2), iron), b.box(at + ivec3(-1, 1, -1), at + ivec3(1, 2, 1), iron);
        b.box(at + ivec3(-4, 3, -2), at + ivec3(3, 5, 2), iron), b.box(at + ivec3(4, 4, -1), at + ivec3(5, 5, 1), iron), b.box(at + ivec3(6, 5, 0), at + ivec3(7, 5, 0), iron);
    };
    anvil(tipped ? ivec3(1, 0, -6) : ivec3(0, 5, 0));
    const int side = rng.chance(0.5f) ? 1 : -1; // hammer on the ground, leaning on the block
    b.capsule(vec3(4 * side, 6, 4), vec3(8 * side, 1.5f, 5), 0.6f, 0.6f, wood);
    b.box({8 * side - 1, 0, 3}, {8 * side + 1, 2, 7}, rust);
    for (int i = rng.rangeInt(2, 5); i > 0; --i) { // bars
        const int x = -7 * side + rng.rangeInt(-1, 1), z = -5 + i * 2;
        b.box({x - 3, i > 3 ? 1 : 0, z}, {x + 3, i > 3 ? 1 : 0, z}, bar);
    }
    return b.build();
}
} // namespace

GenFn trailGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {
        {"trail_lamp", lampPost}, {"trail_milestone", milestone}, {"trail_paving", paving}, {"trail_roots", crawlingRoots}, {"trail_shoot", sapShoot},
        {"trail_petals", petals}, {"trail_bowl", mirrorBowl}, {"trail_sapling", moonSapling}, {"trail_finger", stoneFinger}, {"trail_print", fingerprint},
        {"trail_rails", lostRails}, {"trail_spoil", spoilHeap}, {"trail_prop", pitProp}, {"trail_candles", graveCandles}, {"trail_skulls", skullPile},
        {"trail_grave", graveSlab}, {"trail_hook", hoodedLamp}, {"trail_cairn", pointingCairn}, {"trail_cargo", lostCargo},
        {"trail_rune", gateRune}, {"trail_arch", smallArch}, {"trail_hover", hoveringPiece}, {"trail_smith", fieldAnvil},
    };
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
