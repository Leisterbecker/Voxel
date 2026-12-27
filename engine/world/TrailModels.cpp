// Signs along the passages to the wonders (D-H30, CaveTrails.cpp): each kind of wonder announces itself with things of its
// own. Drawn in design units of 0.1 m, front (-z) towards the wonder.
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
} // namespace

GenFn trailGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {
        {"trail_lamp", lampPost}, {"trail_milestone", milestone}, {"trail_paving", paving}, {"trail_roots", crawlingRoots}, {"trail_shoot", sapShoot},
        {"trail_petals", petals}, {"trail_bowl", mirrorBowl}, {"trail_sapling", moonSapling}, {"trail_finger", stoneFinger}, {"trail_print", fingerprint},
    };
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
