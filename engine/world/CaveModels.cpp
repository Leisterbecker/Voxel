// Props of the traces in caves (D-H13): what people and animals left behind. Small models of 0.1 m voxels, front towards
// -z, back (towards the wall) at +z, standing on y = 0. Combined to places in assets/caves.json ("places").
#include "world/GeneratorKit.hpp"

#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {
namespace {

void bone(ModelBuilder& b, vec3 a, vec3 e, float r, MaterialId m, MaterialId knob) {
    b.capsule(a, e, r, r, m);
    b.set(ivec3(glm::floor(a)), knob), b.set(ivec3(glm::floor(e)), knob);
}

// Ring of soot-black stones around cold ash, sometimes with charred sticks or a pot on a tripod.
VoxelModel firepit(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "stone_dark"), light = c.mat("stoneAlt", "stone"), ash = c.mats.id("ash"), coal = c.mats.id("charcoal");
    ModelBuilder b({-8, -1, -8}, {8, 14, 8}, c.scale);
    for (int z = -3; z <= 3; ++z)
        for (int x = -3; x <= 3; ++x)
            if (x * x + z * z <= 10) b.set({x, 0, z}, rng.chance(0.6f) ? ash : coal);
    const int n = rng.rangeInt(9, 11);
    for (int i = 0; i < n; ++i) {
        if (rng.chance(0.1f)) continue;
        const float a = 2.0f * PI * i / n + rng.range(-0.1f, 0.1f), r = rng.range(4.2f, 4.9f), s = rng.range(0.9f, 1.4f);
        b.blob(vec3(std::cos(a) * r, 0.5f, std::sin(a) * r), vec3(s, s * 0.8f, s), rng.chance(0.6f) ? stone : light, 0.15f, 0.5f, rng.next(), false);
    }
    for (int i = rng.rangeInt(2, 4); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI);
        b.capsule(vec3(std::cos(a) * 3.0f, 1.2f, std::sin(a) * 3.0f), vec3(-std::cos(a) * 1.0f, 1.4f, -std::sin(a) * 1.0f), 0.6f, 0.5f, coal);
    }
    if (c.num("pot", 0.5f) > rng.uniform()) {
        const MaterialId wood = c.mats.id("deadwood"), iron = c.mats.id("iron_dark");
        for (int k = 0; k < 3; ++k) {
            const float a = 2.1f * k + 0.4f;
            b.capsule(vec3(std::cos(a) * 6.0f, 0, std::sin(a) * 6.0f), vec3(0, 11.5f, 0), 0.5f, 0.5f, wood);
        }
        b.capsule(vec3(0, 11, 0), vec3(0, 7, 0), 0.3f, 0.3f, iron);
        b.blob(vec3(0, 5.4f, 0), vec3(2.3f, 1.9f, 2.3f), iron, 0.0f, 0.1f, 1, false);
        b.box({-1, 6, -1}, {1, 7, 1}, coal);
    }
    if (c.num("lit", 0.0f) > 0.0f) { // somebody was here a moment ago: embers and a few small flames (D-H29)
        const MaterialId ember = c.mats.id("ember_crystal"), flame = c.mats.id("lantern_glow");
        for (int z = -2; z <= 2; ++z)
            for (int x = -2; x <= 2; ++x)
                if (x * x + z * z <= 6 && rng.chance(0.6f)) b.set({x, 0, z}, ember);
        for (int i = rng.rangeInt(3, 5); i > 0; --i) {
            const int x = rng.rangeInt(-1, 1), z = rng.rangeInt(-1, 1), h = rng.rangeInt(1, 3);
            for (int y = 1; y <= h; ++y) b.set({x, y, z}, y == h && h > 1 ? ember : flame);
        }
    }
    return b.build();
}

// Bedroll: spread out with a pillow, or rolled up and tied.
VoxelModel bedroll(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId cloth = c.mat("cloth", "cloth_faded"), dark = c.mat("clothDark", "daub"), strap = c.mats.id("timber_dark");
    ModelBuilder b({-12, -1, -12}, {12, 6, 12}, c.scale);
    if (rng.chance(0.3f)) {
        b.capsule(vec3(-3.5f, 1.5f, 0), vec3(3.5f, 1.5f, 0), 1.6f, 1.6f, cloth);
        for (int x : {-2, 2})
            for (int k = 0; k < 8; ++k) b.set(ivec3(x, static_cast<int>(std::floor(1.5f + 1.7f * std::sin(k * PI / 4))), static_cast<int>(std::floor(1.7f * std::cos(k * PI / 4)))), strap);
        return b.build();
    }
    const u64 seed = rng.next();
    b.field(vec3(-9.5f, 0, -3.5f), vec3(9.5f, 2, 3.5f), [&](vec3 q) -> MaterialId {
        const float fold = valueNoise3(vec3(q.x * 0.35f, 0, q.z * 0.5f), seed);
        if (q.y > 0.9f + 0.7f * fold) return AIR;
        if (std::abs(q.z) > 3.2f + 0.5f * fold) return AIR;
        return std::fmod(q.x + 40.0f, 5.0f) < 1.0f ? dark : cloth;
    });
    b.box({6, 1, -2}, {8, 1, 1}, dark); // pillow
    if (rng.chance(0.5f)) b.box({-9, 1, -3}, {-3, 1, 2}, dark); // blanket thrown back
    return b.build();
}

// Crates, a barrel, sacks; some broken open.
VoxelModel supplies(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId old = c.mats.id("planks_old"), dark = c.mats.id("timber_dark"), rust = c.mats.id("iron_rust"), sack = c.mats.id("cloth_faded");
    ModelBuilder b({-14, -1, -10}, {14, 14, 10}, c.scale);
    auto crate = [&](ivec3 o, int s, bool open) {
        b.box(o, o + ivec3(s, s - 1, s), old);
        for (const int x : {0, s})
            for (const int z : {0, s}) b.box(o + ivec3(x, 0, z), o + ivec3(x, s - 1, z), dark);
        if (open) b.box(o + ivec3(1, 1, 1), o + ivec3(s - 1, s - 1, s - 1), AIR);
    };
    const int n = rng.rangeInt(1, 3);
    const int s0 = rng.rangeInt(4, 6);
    crate({-6, 0, 1}, s0, rng.chance(0.5f));
    if (n > 1) crate({0, 0, 2}, rng.rangeInt(3, 5), rng.chance(0.4f));
    if (n > 2 && s0 >= 5) crate({-5, s0, 2}, 3, false);
    if (rng.chance(0.6f)) { // barrel, upright or on its side
        const bool lying = rng.chance(0.35f);
        const vec3 at(8.0f, 0, 3.0f);
        b.field(at - vec3(5, 0, 5), at + vec3(5, 8, 5), [&](vec3 q) -> MaterialId {
            const vec3 d = q - at;
            const float along = lying ? d.z + 3.5f : d.y, r = lying ? std::hypot(d.x, d.y - 2.8f) : std::hypot(d.x, d.z);
            if (along < 0 || along > 7.0f || r > 2.4f + 0.5f * std::sin(along / 7.0f * PI)) return AIR;
            if (along > 6.0f && r < 1.8f) return AIR;
            return along < 1.6f && along > 0.6f || along > 5.0f && along < 6.0f ? rust : old;
        });
    }
    for (int i = rng.rangeInt(0, 2); i > 0; --i) {
        const float x = rng.range(-10.0f, 2.0f), h = rng.range(1.6f, 2.4f);
        b.blob(vec3(x, h * 0.8f, -4.0f + rng.range(-1.5f, 1.5f)), vec3(2.0f, h, 1.7f), sack, 0.15f, 0.4f, rng.next());
    }
    return b.build();
}

// Backpack, a cup tipped over, a coil of rope.
VoxelModel belongings(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leather = c.mats.id("timber_dark"), cloth = c.mats.id("cloth_faded"), rope = c.mats.id("thatch"), clay = c.mats.id("pottery");
    ModelBuilder b({-8, -1, -8}, {8, 8, 8}, c.scale);
    b.box({-2, 0, 1}, {1, 4, 3}, leather);
    b.box({-2, 4, 1}, {1, 4, 3}, cloth);
    b.set({-1, 2, 0}, cloth), b.set({0, 2, 0}, cloth);
    b.capsule(vec3(-1.5f, 5.5f, 2), vec3(1.5f, 5.5f, 2), 1.0f, 1.0f, cloth);
    if (rng.chance(0.7f))
        for (int k = 0; k < 24; ++k) {
            const float a = 2.0f * PI * k / 24.0f;
            b.set(ivec3(static_cast<int>(std::floor(5.0f + 2.3f * std::cos(a))), k % 7 == 0 ? 1 : 0, static_cast<int>(std::floor(-1.0f + 2.3f * std::sin(a)))), rope);
        }
    b.set({-5, 0, -2}, clay), b.set({-4, 0, -2}, clay);
    return b.build();
}

// Cold lantern, sometimes lying on its side.
VoxelModel lantern(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId iron = c.mats.id("iron_dark"), glass = c.mat("glass", "glass");
    ModelBuilder b({-4, -1, -4}, {4, 6, 4}, c.scale);
    const bool lying = rng.chance(0.4f);
    auto at = [&](int x, int y, int z) { return lying ? ivec3(x, z + 1, y - 2) : ivec3(x, y, z); };
    for (int z = -1; z <= 1; ++z)
        for (int x = -1; x <= 1; ++x) {
            b.set(at(x, 0, z), iron), b.set(at(x, 3, z), iron);
            for (int y = 1; y <= 2; ++y)
                if (x || z) b.set(at(x, y, z), x && z ? iron : glass);
        }
    b.set(at(0, 4, 0), iron);
    return b.build();
}

void skull(ModelBuilder& b, vec3 at, MaterialId m, MaterialId dark) {
    b.blob(at, vec3(1.15f, 1.15f, 1.3f), m, 0.0f, 0.1f, 1, false);
    const ivec3 p(glm::floor(at));
    b.set(p + ivec3(-1, 0, -1), dark), b.set(p + ivec3(1, 0, -1), dark);
    b.set(p + ivec3(0, -1, -1), m);
}

// Skeleton leaning against the wall with its legs stretched out, one hand in the lap.
VoxelModel sitting(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mats.id("bone"), dark = c.mats.id("bone_dark"), cloth = c.mats.id("cloth_faded"), leather = c.mats.id("timber_dark");
    ModelBuilder b({-9, -1, -12}, {9, 12, 6}, c.scale);
    const float lean = rng.range(-0.8f, 0.8f);
    b.capsule(vec3(0, 1, 1.5f), vec3(lean * 0.6f, 6.0f, 3.0f), 0.5f, 0.5f, m); // spine
    for (int k = 0; k < 3; ++k) {                                            // ribs
        const float y = 3.2f + 1.3f * k, x = lean * 0.12f * y;
        for (const float s : {-1.0f, 1.0f}) {
            b.capsule(vec3(x, y, 2.4f), vec3(x + s * 1.9f, y - 0.2f, 1.6f), 0.35f, 0.35f, dark);
            b.capsule(vec3(x + s * 1.9f, y - 0.2f, 1.6f), vec3(x + s * 0.9f, y - 0.5f, 0.3f), 0.35f, 0.35f, m);
        }
    }
    b.box({-1, 0, 0}, {1, 1, 2}, dark); // pelvis
    skull(b, vec3(lean * 1.2f, 8.0f, 2.2f), m, c.mats.id("charcoal"));
    for (const float s : {-1.0f, 1.0f}) {
        const float turn = s * rng.range(0.6f, 2.2f), knee = rng.chance(0.4f) ? 3.4f : 0.7f;
        bone(b, vec3(s * 1.2f, 0.8f, 0.0f), vec3(s * 1.4f + turn * 0.5f, knee, -3.8f), 0.4f, m, dark);
        bone(b, vec3(s * 1.4f + turn * 0.5f, knee, -3.8f), vec3(s * 1.5f + turn, 0.5f, -7.6f), 0.35f, m, dark);
        b.box(ivec3(glm::floor(vec3(s * 1.5f + turn, 0, -8.6f))), ivec3(glm::floor(vec3(s * 1.5f + turn, 1, -7.8f))), leather); // boots
        const bool lap = s > 0;
        const vec3 shoulder(lean * 0.7f + s * 2.2f, 5.8f, 2.4f), elbow = lap ? vec3(s * 2.8f, 2.8f, 1.0f) : vec3(s * 3.6f, 2.6f, 1.6f);
        bone(b, shoulder, elbow, 0.35f, m, dark);
        bone(b, elbow, lap ? vec3(0.4f, 1.8f, -0.8f) : vec3(s * 4.6f, 0.5f, -0.6f), 0.35f, m, dark);
    }
    const u64 seed = rng.next();
    b.field(vec3(-3, 1, 0), vec3(3, 6, 4), [&](vec3 q) -> MaterialId { return valueNoise3(q * 0.7f, seed) > 0.35f && q.z > 1.5f ? cloth : AIR; }, true); // rags
    return b.build();
}

// Bones scattered where an animal ate, with a skull or horns among them.
VoxelModel boneLitter(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mats.id("bone"), dark = c.mats.id("bone_dark");
    ModelBuilder b({-14, -1, -14}, {14, 6, 14}, c.scale);
    for (int i = rng.rangeInt(9, 16); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), d = std::sqrt(rng.uniform()) * 11.0f, t = rng.range(0.0f, 2.0f * PI), l = rng.range(1.0f, 3.2f);
        const vec3 p(std::cos(a) * d, 0.5f + (d < 4.0f ? rng.range(0.0f, 1.4f) : 0.0f), std::sin(a) * d), e = p + vec3(std::cos(t) * l, 0.0f, std::sin(t) * l);
        bone(b, p, e, 0.35f, rng.chance(0.7f) ? m : dark, m);
    }
    for (int i = rng.rangeInt(1, 2); i > 0; --i) {
        const vec3 p(rng.range(-5.0f, 5.0f), 1.0f, rng.range(-5.0f, 5.0f));
        skull(b, p, m, c.mats.id("charcoal"));
        if (rng.chance(0.6f))
            for (const float s : {-1.0f, 1.0f}) b.capsule(p + vec3(s * 1.0f, 0.8f, 0.4f), p + vec3(s * 3.2f, 2.6f, 1.2f), 0.45f, 0.3f, dark);
    }
    return b.build();
}

// Nest of trampled grass and moss with a hollow in the middle.
VoxelModel nest(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId straw = c.mats.id("grass_dry"), dark = c.mats.id("thatch_dark"), leaf = c.mats.id("leaf_litter");
    ModelBuilder b({-13, -1, -13}, {13, 5, 13}, c.scale);
    const u64 seed = rng.next();
    const float size = rng.range(7.0f, 10.0f);
    b.field(vec3(-12, 0, -12), vec3(12, 4, 12), [&](vec3 q) -> MaterialId {
        const float d = std::hypot(q.x, q.z * 1.15f) / size * (1.0f + 0.16f * valueNoise3(vec3(q.x * 0.3f, 0, q.z * 0.3f), seed));
        const float h = d > 1.0f ? -1.0f : 0.7f + 2.3f * d * d * (d < 0.85f ? 1.0f : (1.0f - d) * 6.6f);
        if (q.y > h + 0.5f * valueNoise3(q * 0.8f, seed + 1)) return AIR;
        const float n = hashToFloat(hash3(static_cast<i64>(std::floor(q.x)), static_cast<i64>(std::floor(q.y)), static_cast<i64>(std::floor(q.z)), seed));
        return n < 0.55f ? straw : n < 0.8f ? dark : leaf;
    });
    return b.build();
}

// Cairn: flat stones stacked by hand, the smallest on top.
VoxelModel cairn(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId a = c.mats.id("stone_light"), d = c.mats.id("stone"), e = c.mats.id("limestone");
    ModelBuilder b({-6, -1, -6}, {6, 14, 6}, c.scale);
    float y = 0.0f, r = rng.range(2.6f, 3.4f);
    vec2 at(0.0f);
    for (int i = rng.rangeInt(4, 6); i > 0; --i) {
        const float h = rng.range(0.6f, 1.05f);
        b.blob(vec3(at.x, y + h, at.y), vec3(r, h, r * rng.range(0.75f, 1.0f)), rng.chance(0.4f) ? a : rng.chance(0.5f) ? d : e, 0.12f, 0.4f, rng.next(), false);
        y += 2.0f * h - 0.25f, r *= rng.range(0.66f, 0.82f);
        at += vec2(rng.range(-0.4f, 0.4f), rng.range(-0.4f, 0.4f));
    }
    return b.build();
}

// Offerings: bowls with coins and shells, burnt-down candles.
VoxelModel offerings(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId clay = c.mats.id("pottery"), gold = c.mats.id("gold_coin"), wax = c.mat("wax", "gypsum"), slab = c.mats.id("stone_light"), bronze = c.mats.id("bronze_green");
    ModelBuilder b({-12, -1, -12}, {12, 8, 12}, c.scale);
    b.box({-4, 0, -2}, {4, 1, 2}, slab); // flat stone as a table
    for (const ivec3 o : {ivec3(-2, 2, 0), ivec3(2, 2, 1)}) {
        b.box(o - ivec3(1, 0, 1), o + ivec3(1, 0, 1), rng.chance(0.7f) ? clay : bronze);
        for (int x = -1; x <= 1; ++x)
            for (int z = -1; z <= 1; ++z)
                if (x || z) b.set(o + ivec3(x, 1, z), clay);
        b.set(o + ivec3(0, 1, 0), gold);
    }
    for (int i = rng.rangeInt(4, 9); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), d = rng.range(5.0f, 9.0f);
        const ivec3 p(static_cast<int>(std::cos(a) * d), 0, static_cast<int>(std::sin(a) * d * 0.8f));
        const int h = rng.rangeInt(0, 2);
        b.box(p, p + ivec3(0, h, 0), wax);
        if (c.num("lit", 0.0f) > 0.0f) b.set(p + ivec3(0, h + 1, 0), c.mats.id("lantern_glow"));
    }
    for (int i = rng.rangeInt(3, 7); i > 0; --i) b.setIfAir({rng.rangeInt(-6, 6), 0, rng.rangeInt(-5, 5)}, gold);
    return b.build();
}

// Tools left at the rock face: pickaxe leaning, bucket, a heap of broken ore.
VoxelModel tools(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mats.id("planks_old"), rust = c.mats.id("iron_rust"), rustDark = c.mats.id("iron_rust_dark"), stone = c.mats.id("stone_dark"), ore = c.mat("ore", "ochre_rock");
    ModelBuilder b({-12, -1, -10}, {12, 13, 8}, c.scale);
    b.capsule(vec3(-4, 0, 0), vec3(-3, 9, 4), 0.5f, 0.5f, wood);
    b.capsule(vec3(-6.4f, 8.4f, 4), vec3(0.4f, 8.8f, 4), 0.5f, 0.5f, rustDark);
    b.field(vec3(2, 0, -4), vec3(8, 5, 2), [&](vec3 q) -> MaterialId { // bucket
        const float r = std::hypot(q.x - 5.0f, q.z + 1.0f), w = 1.6f + 0.12f * q.y;
        return q.y > 3.6f || r > w + 0.6f || (r < w - 0.3f && q.y > 0.9f) ? AIR : static_cast<int>(q.y) == 2 ? rust : wood;
    });
    for (int i = rng.rangeInt(12, 22); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), d = std::sqrt(rng.uniform()) * 4.5f;
        b.set(ivec3(static_cast<int>(-6 + std::cos(a) * d), d < 2.0f ? 1 : 0, static_cast<int>(-3 + std::sin(a) * d)), rng.chance(0.3f) ? ore : stone);
    }
    if (rng.chance(0.5f)) b.capsule(vec3(1, 0.5f, -7), vec3(8, 0.5f, -5), 0.45f, 0.45f, wood); // broken handle
    return b.build();
}

// Someone wrapped in spider silk, hanging upright against the wall; a boot shows.
VoxelModel cocoon(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId silk = c.mats.id("cobweb"), body = c.mat("silk", "cloth_faded"), leather = c.mats.id("timber_dark"), m = c.mats.id("bone");
    ModelBuilder b({-9, -1, -7}, {9, 24, 8}, c.scale);
    const u64 seed = rng.next();
    b.field(vec3(-4, 2, -3), vec3(4, 20, 5), [&](vec3 q) -> MaterialId {
        const float t = (q.y - 11.0f) / 8.6f, w = 2.7f * std::sqrt(std::max(1.0f - t * t, 0.0f)) * (1.0f + 0.12f * valueNoise3(q * 0.6f, seed));
        const float r = std::hypot(q.x, q.z - 1.0f);
        if (r > w) return AIR;
        return valueNoise3(vec3(q.x, q.y * 2.2f + q.x, q.z) * 0.8f, seed + 1) > 0.25f ? silk : body;
    });
    b.box({-2, 1, 0}, {-1, 3, 1}, leather), b.set({-2, 1, -1}, leather);
    b.set({0, 17, -2}, m), b.set({1, 17, -2}, m); // a bit of face
    for (int i = 0; i < 9; ++i) {
        const float a = 2.0f * PI * i / 9.0f;
        b.capsule(vec3(std::cos(a) * 2.0f, 11.0f + 7.0f * std::sin(a), 2.0f), vec3(std::cos(a) * 7.5f, 11.0f + 11.0f * std::sin(a), 7.0f), 0.3f, 0.3f, silk, true);
    }
    return b.build();
}

// Basket of a mushroom picker, half full, a knife beside it.
VoxelModel basket(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId weave = c.mats.id("wattle"), cap = c.mats.id("mushroom_cap_brown"), pale = c.mats.id("mushroom_cap_pale"), stem = c.mats.id("mushroom_stem"), iron = c.mats.id("iron_rust");
    ModelBuilder b({-7, -1, -7}, {7, 8, 7}, c.scale);
    b.field(vec3(-4, 0, -4), vec3(4, 4, 4), [&](vec3 q) -> MaterialId {
        const float r = std::hypot(q.x, q.z), w = 2.2f + 0.25f * q.y;
        return q.y > 3.0f || r > w + 0.5f ? AIR : r < w - 0.4f && q.y > 1.0f ? (q.y < 2.0f ? (hashToFloat(hash2(static_cast<i64>(std::floor(q.x)), static_cast<i64>(std::floor(q.z)), 7)) < 0.5f ? cap : pale) : AIR) : weave;
    });
    b.capsule(vec3(-2.6f, 3, 0), vec3(0, 6, 0), 0.35f, 0.35f, weave), b.capsule(vec3(0, 6, 0), vec3(2.6f, 3, 0), 0.35f, 0.35f, weave);
    for (int i = 0; i < 3; ++i) {
        const ivec3 p(rng.rangeInt(-6, 6), 0, rng.chance(0.5f) ? -5 : 5);
        b.set(p, stem), b.set(p + ivec3(0, 1, 0), cap);
    }
    b.set({5, 0, 0}, iron), b.set({5, 0, 1}, iron), b.set({5, 0, 2}, c.mats.id("timber_dark"));
    return b.build();
}

} // namespace

GenFn caveGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {
        {"cave_firepit", firepit}, {"cave_bedroll", bedroll},     {"cave_supplies", supplies},   {"cave_belongings", belongings}, {"cave_lantern", lantern},
        {"cave_sitting", sitting}, {"cave_bones", boneLitter},    {"cave_nest", nest},           {"cave_cairn", cairn},           {"cave_offerings", offerings},
        {"cave_tools", tools},     {"cave_cocoon", cocoon},       {"cave_basket", basket},
    };
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
