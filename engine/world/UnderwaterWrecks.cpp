// Wrecks and sunken ruins (D-U6): ship hulls lying broken and half buried on the bed, a rowing boat, ruins of drowned
// towers, halls and a church tower, cargo and a treasure chest. Generators in design units of 0.1 m like the rest
// (y = 0 is the first water voxel above the bed; parts below it are buried and never stamped into the ground). Reached
// through generators::generateUnderwater for names starting with "uw_" (UnderwaterFlora.cpp). Placement:
// underwater.json "flora" entries on the vegetation layer "large".
#include "world/UnderwaterFlora.hpp"

#include "core/Hash.hpp"
#include "world/Materials.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <numbers>
#include <string>
#include <unordered_map>
#include <vector>

namespace vox::generators {

namespace {

constexpr float PI = std::numbers::pi_v<float>;

struct Ctx {
    Rng& rng;
    const MaterialRegistry& mats;
    const nlohmann::json& params;
    float scale;
    MaterialId mat(const char* key, const char* fallback) const { return mats.id(params.value(key, std::string(fallback))); }
    float num(const char* key, float fallback) const { return params.value(key, fallback); }
    float lenRange(const char* key, float lo, float hi) const {
        if (params.contains(key)) return rng.range(params[key][0].get<float>(), params[key][1].get<float>()) * 10.0f;
        return rng.range(lo, hi);
    }
};

ivec3 fl(vec3 p) { return ivec3(glm::floor(p)); }

// Rotation of a point about the x axis (the hull's heel) and about y (its yaw in the model).
vec3 rotX(vec3 p, float a) { return {p.x, p.y * std::cos(a) - p.z * std::sin(a), p.y * std::sin(a) + p.z * std::cos(a)}; }
vec3 rotY(vec3 p, float a) { return {p.x * std::cos(a) + p.z * std::sin(a), p.y, -p.x * std::sin(a) + p.z * std::cos(a)}; }

struct CargoMats {
    MaterialId wood, woodDark, iron, rust, gold;
};

// A barrel lying or standing, with iron hoops.
void barrel(ModelBuilder& b, Rng& rng, vec3 p, const CargoMats& m) {
    const bool lying = rng.chance(0.6f);
    const float r = rng.range(2.2f, 3.0f), h = rng.range(6.0f, 8.0f);
    const float yaw = rng.range(0.0f, PI);
    const vec3 axis = lying ? vec3(std::cos(yaw), 0.0f, std::sin(yaw)) : vec3(0, 1, 0);
    const vec3 c = p + (lying ? vec3(0, r * 0.7f, 0) : vec3(0, h * 0.5f - 1.0f, 0));
    b.field(c - vec3(h), c + vec3(h), [&](vec3 q) -> MaterialId {
        const vec3 d = q - c;
        const float t = glm::dot(d, axis);
        if (std::abs(t) > h * 0.5f) return AIR;
        const float rad = r * (1.0f + 0.12f * std::cos(t / (h * 0.5f) * PI * 0.5f)); // bulging staves
        if (glm::length(d - axis * t) > rad) return AIR;
        const float u = std::abs(t) / (h * 0.5f);
        return (u > 0.62f && u < 0.78f) ? m.rust : (hashToFloat(hash3(fl(q).x, fl(q).y, fl(q).z, 0xBA44)) < 0.3f ? m.woodDark : m.wood);
    }, true);
}

// A crate, some planks sprung.
void crate(ModelBuilder& b, Rng& rng, vec3 p, const CargoMats& m) {
    const ivec3 s(rng.rangeInt(4, 6), rng.rangeInt(3, 5), rng.rangeInt(4, 6));
    const ivec3 o = fl(p);
    for (int y = 0; y < s.y; ++y)
        for (int z = 0; z < s.z; ++z)
            for (int x = 0; x < s.x; ++x) {
                const bool shell = x == 0 || z == 0 || y == 0 || x == s.x - 1 || z == s.z - 1 || y == s.y - 1;
                if (!shell || rng.chance(0.12f)) continue;
                const bool edge = (x == 0 || x == s.x - 1) + (z == 0 || z == s.z - 1) + (y == 0 || y == s.y - 1) >= 2;
                b.setIfAir(o + ivec3(x, y, z), edge ? m.woodDark : m.wood);
            }
}

// An anchor: shank, ring and two flukes, lying on its side.
void anchor(ModelBuilder& b, Rng& rng, vec3 p, const CargoMats& m) {
    const float yaw = rng.range(0.0f, 2.0f * PI);
    auto at = [&](vec3 q) { return p + rotY(q, yaw); };
    b.capsule(at({0, 0.6f, -6}), at({0, 0.6f, 6}), 0.8f, 0.8f, m.rust);                  // shank
    b.capsule(at({-3, 0.6f, -5}), at({3, 0.6f, -5}), 0.6f, 0.6f, m.rust);                // stock
    b.capsule(at({0, 0.6f, 6}), at({-4, 0.6f, 4}), 0.7f, 0.5f, m.iron);                  // arms and flukes
    b.capsule(at({0, 0.6f, 6}), at({4, 0.6f, 4}), 0.7f, 0.5f, m.iron);
    b.capsule(at({-4, 0.6f, 4}), at({-4.5f, 1.2f, 2.5f}), 1.0f, 0.4f, m.rust);
    b.capsule(at({4, 0.6f, 4}), at({4.5f, 1.2f, 2.5f}), 1.0f, 0.4f, m.rust);
}

// Scatter of cargo around a point: barrels, crates, maybe an anchor.
void cargo(ModelBuilder& b, Rng& rng, vec3 c, float spread, int count, const CargoMats& m, bool withAnchor) {
    for (int i = 0; i < count; ++i) {
        const vec3 p = c + vec3(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        if (rng.chance(0.55f)) barrel(b, rng, p, m);
        else crate(b, rng, p, m);
    }
    if (withAnchor) anchor(b, rng, c + vec3(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread)), m);
}

// Moss and algae on the upper faces of a finished model.
void coatTops(ModelBuilder& b, MaterialId coat, float share, u64 seed, const std::vector<MaterialId>& onto) {
    const ivec3 lo = b.minCorner(), hi = b.maxCorner();
    for (int z = lo.z; z < hi.z; ++z)
        for (int x = lo.x; x < hi.x; ++x)
            for (int y = hi.y - 2; y >= lo.y; --y) {
                const MaterialId m = b.get({x, y, z});
                if (m == AIR) continue;
                if (b.get({x, y + 1, z}) == AIR && std::find(onto.begin(), onto.end(), m) != onto.end() &&
                    hashToFloat(hash3(x, y, z, seed)) < share)
                    b.set({x, y, z}, coat);
                break;
            }
}

// Ship hull (cog, longship, rowing boat): a parametric shell of planks over ribs, heeled over and sunk into the bed,
// with a broken side where the ribs show. Length along x.
struct Hull {
    float len, beam, depth; // design units
    float sheer = 0.25f;     // ends rise by this share of the depth (longship: high stem and stern)
    float fullness = 4.0f;   // exponent of the waterline: high = boxy cog, low = slender longship
    float heel = 0.3f;       // radians the hull lies over
    float bury = 0.3f;       // share of the depth below the bed
    float plankKeep = 1.0f;  // share of the planking still there (longship: ribs only above the turn of the bilge)
};
void hull(ModelBuilder& b, Rng& rng, const Hull& h, MaterialId plank, MaterialId plankAlt, MaterialId rib, MaterialId tar,
          float yaw) {
    const float halfL = h.len * 0.5f;
    const u64 seed = rng.next();
    // The broken side: a hole in the planking along part of the length.
    const float holeX = rng.range(-0.3f, 0.3f) * h.len, holeW = rng.range(0.18f, 0.32f) * h.len;
    const float holeSide = rng.chance(0.5f) ? 1.0f : -1.0f;
    const vec3 ext(halfL + 4.0f, h.depth * 1.6f + 4.0f, h.beam + 4.0f);
    const float lift = -h.bury * h.depth;
    b.field(-ext, ext, [&](vec3 q) -> MaterialId {
        // Into hull space: undo yaw, sink, heel.
        vec3 p = rotY(q, -yaw);
        p.y -= lift;
        p = rotX(p, -h.heel);
        const float u = p.x / halfL; // -1 stern .. 1 bow
        if (std::abs(u) > 1.0f) return AIR;
        const float endRise = h.sheer * h.depth * u * u;
        const float top = h.depth + endRise;
        if (p.y < 0.0f || p.y > top) return AIR;
        const float wl = std::pow(std::max(0.0f, 1.0f - std::pow(std::abs(u), h.fullness)), 0.5f); // waterline shape
        const float yn = p.y / top;
        const float half = 0.5f * h.beam * wl * std::pow(yn, 0.45f);
        const float az = std::abs(p.z);
        const bool shell = az <= half && az >= half - 1.4f;
        const bool keel = az < 1.0f && p.y < 1.4f;
        if (!shell && !keel) return AIR;
        const ivec3 v = fl(p);
        // Ribs every 7 design units along the length, the planking between them.
        const bool isRib = (static_cast<int>(std::floor(p.x)) % 7 + 7) % 7 == 0;
        const bool inHole = std::abs(p.x - holeX) < holeW * 0.5f && p.z * holeSide > 0.0f && yn > 0.15f &&
                            valueNoise3(vec3(p.x * 0.15f, p.y * 0.15f, 0.0f), seed) > -0.4f;
        const bool lost = yn > h.plankKeep || inHole;
        if (lost && !isRib && !keel) return AIR;
        if (isRib || keel) return rib;
        // Clinker strakes: every third unit of height a darker overlapping edge; tar near the keel.
        if (yn < 0.12f) return tar;
        return (v.y % 3 == 0) ? plankAlt : plank;
    });
}

// Cog (Kogge): a deep, boxy merchant hull with a stern castle, its mast broken off beside it, cargo spilled around.
VoxelModel cogWreck(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId plank = c.mat("plank", "plank_wet"), plankAlt = c.mat("plankAlt", "plank_wet_dark"), rib = c.mat("rib", "wood_sunken");
    const MaterialId tar = c.mat("tar", "hull_tar"), algae = c.mat("coat", "algae_coat"), sail = c.mat("sail", "sail_rot");
    const CargoMats cm{c.mat("cargo", "plank_wet"), c.mat("cargoDark", "wood_sunken"), c.mat("iron", "iron_rust_dark"),
                       c.mat("rust", "iron_rust"), c.mat("gold", "gold_coin")};
    Hull h{c.lenRange("length", 150.0f, 200.0f), c.lenRange("beam", 50.0f, 62.0f), c.lenRange("depth", 32.0f, 40.0f)};
    h.fullness = 5.0f, h.sheer = 0.15f, h.heel = rng.range(0.2f, 0.55f) * (rng.chance(0.5f) ? 1.0f : -1.0f), h.bury = 0.3f;
    const float yaw = rng.range(-0.25f, 0.25f);
    const int ext = static_cast<int>(h.len * 0.5f) + 40;
    ModelBuilder b({-ext, -static_cast<int>(h.depth), -ext}, {ext + 1, static_cast<int>(h.depth * 1.8f), ext + 1}, c.scale);
    hull(b, rng, h, plank, plankAlt, rib, tar, yaw);
    // Stern castle: a box of planks on the stern, half collapsed.
    const float sx = -h.len * 0.38f;
    for (int y = 0; y < 14; ++y)
        for (int z = -static_cast<int>(h.beam * 0.35f); z <= static_cast<int>(h.beam * 0.35f); ++z)
            for (int x = 0; x < 22; ++x) {
                const bool wall = x == 0 || x == 21 || std::abs(z) >= static_cast<int>(h.beam * 0.35f) || y == 13;
                if (!wall || hashToFloat(hash3(x, y, z, 0xCA57)) < 0.25f + 0.04f * y) continue;
                vec3 p(sx + x - 11.0f, h.depth * (1.0f - h.bury) - 2.0f + y, static_cast<float>(z));
                p = rotY(rotX(p, h.heel), yaw);
                b.setIfAir(fl(p), (y + x) % 3 ? plank : plankAlt);
            }
    // The mast, broken off and lying beside the hull, a rag of sail on its yard.
    const float side = h.heel > 0.0f ? 1.0f : -1.0f;
    const vec3 m0 = rotY(vec3(rng.range(-20.0f, 20.0f), 1.5f, side * (h.beam * 0.7f)), yaw);
    const vec3 m1 = m0 + rotY(vec3(rng.range(0.6f, 1.0f) * h.len * 0.6f, 0.5f, side * rng.range(4.0f, 20.0f)), yaw);
    b.capsule(m0, m1, 2.0f, 1.4f, rib);
    const vec3 yardC = glm::mix(m0, m1, 0.75f);
    const vec3 across = glm::normalize(vec3(-(m1 - m0).z, 0.0f, (m1 - m0).x));
    b.capsule(yardC - across * 18.0f, yardC + across * 18.0f, 1.0f, 1.0f, rib);
    for (int k = -16; k <= 16; ++k)
        for (int j = 1; j < 8; ++j)
            if (hashToFloat(hash2(k, j, 0x5A11)) < 0.55f) b.setIfAir(fl(yardC + across * static_cast<float>(k) + vec3(j * 0.6f, 0.4f, 0.0f)), sail);
    // Spilled cargo on the low side, an anchor somewhere.
    cargo(b, rng, rotY(vec3(rng.range(-30.0f, 30.0f), 0.0f, -side * (h.beam * 0.8f)), yaw), 25.0f, rng.rangeInt(4, 9), cm, true);
    coatTops(b, algae, 0.35f, rng.next(), {plank, plankAlt, rib, tar});
    return b.build();
}

// Longship: a slender, low hull with high stem and stern; only keel, ribs and the lowest strakes are left, the carved
// dragon head of the prow broken off beside it.
VoxelModel longshipWreck(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId plank = c.mat("plank", "plank_wet"), plankAlt = c.mat("plankAlt", "plank_wet_dark"), rib = c.mat("rib", "wood_sunken");
    const MaterialId tar = c.mat("tar", "hull_tar"), algae = c.mat("coat", "algae_coat"), eye = c.mat("eye", "iron_rust");
    const CargoMats cm{c.mat("cargo", "plank_wet"), c.mat("cargoDark", "wood_sunken"), c.mat("iron", "iron_rust_dark"),
                       c.mat("rust", "iron_rust"), c.mat("gold", "gold_coin")};
    Hull h{c.lenRange("length", 160.0f, 220.0f), c.lenRange("beam", 34.0f, 42.0f), c.lenRange("depth", 14.0f, 18.0f)};
    h.fullness = 1.6f, h.sheer = 1.6f, h.heel = rng.range(0.05f, 0.3f), h.bury = 0.35f, h.plankKeep = rng.range(0.35f, 0.6f);
    const float yaw = rng.range(-0.3f, 0.3f);
    const int ext = static_cast<int>(h.len * 0.5f) + 30;
    ModelBuilder b({-ext, -static_cast<int>(h.depth), -ext}, {ext + 1, static_cast<int>(h.depth * 3.2f), ext + 1}, c.scale);
    hull(b, rng, h, plank, plankAlt, rib, tar, yaw);
    // Dragon head: a curved neck of a few capsules and a head with a gaping jaw, lying beside the bow.
    const vec3 base = rotY(vec3(h.len * 0.5f + 8.0f, 0.8f, rng.range(-12.0f, 12.0f)), yaw);
    vec3 p = base, dir = rotY(vec3(1.0f, 0.15f, 0.0f), yaw + rng.range(-0.6f, 0.6f));
    for (int k = 0; k < 4; ++k) {
        const vec3 n = p + dir * 4.0f;
        b.capsule(p, n, 2.2f - 0.3f * k, 2.0f - 0.3f * k, rib);
        p = n;
        dir = glm::normalize(dir + vec3(0.0f, 0.35f, 0.0f));
    }
    b.blob(p + dir * 2.0f, vec3(2.8f, 2.2f, 2.2f), rib, 0.15f, 0.6f, rng.next(), true);
    b.capsule(p + dir * 2.0f, p + dir * 7.0f + vec3(0, 0.6f, 0), 1.4f, 0.8f, rib);   // upper jaw
    b.capsule(p + dir * 2.0f, p + dir * 6.0f - vec3(0, 1.6f, 0), 1.2f, 0.7f, rib);   // lower jaw
    const vec3 side = glm::normalize(vec3(-dir.z, 0.0f, dir.x));
    b.set(fl(p + dir * 3.0f + side * 2.2f + vec3(0, 1.0f, 0)), eye), b.set(fl(p + dir * 3.0f - side * 2.2f + vec3(0, 1.0f, 0)), eye);
    // Round shields from the gunwale and a few chests.
    for (int i = rng.rangeInt(2, 5); i > 0; --i) {
        const vec3 s = rotY(vec3(rng.range(-0.4f, 0.4f) * h.len, 0.4f, (rng.chance(0.5f) ? 1.0f : -1.0f) * h.beam * rng.range(0.6f, 1.0f)), yaw);
        b.field(s - vec3(4.0f, 1.0f, 4.0f), s + vec3(4.0f, 1.0f, 4.0f), [&](vec3 q) -> MaterialId {
            const float d = glm::length(vec2(q.x - s.x, q.z - s.z));
            return d < 3.6f ? (d < 0.9f ? cm.rust : (d > 3.0f ? cm.iron : plankAlt)) : AIR;
        }, true);
    }
    cargo(b, rng, rotY(vec3(rng.range(-20.0f, 20.0f), 0.0f, 0.0f), yaw), 12.0f, rng.rangeInt(1, 3), cm, false);
    coatTops(b, algae, 0.3f, rng.next(), {plank, plankAlt, rib, tar});
    return b.build();
}

// Rowing boat (Kahn): small, flat-bottomed, upright or capsized, an oar beside it.
VoxelModel rowboat(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId plank = c.mat("plank", "plank_wet"), plankAlt = c.mat("plankAlt", "plank_wet_dark"), rib = c.mat("rib", "wood_sunken");
    const MaterialId tar = c.mat("tar", "hull_tar"), algae = c.mat("coat", "algae_coat");
    Hull h{c.lenRange("length", 38.0f, 55.0f), c.lenRange("beam", 13.0f, 17.0f), c.lenRange("depth", 5.0f, 7.0f)};
    h.fullness = 2.5f, h.sheer = 0.5f, h.heel = rng.chance(0.3f) ? PI - 0.1f : rng.range(-0.25f, 0.25f), h.bury = 0.2f;
    const bool capsized = std::abs(h.heel) > 1.0f;
    if (capsized) h.bury = -0.85f; // upside down: the hull rests on its gunwale
    const float yaw = rng.range(0.0f, PI);
    const int ext = static_cast<int>(h.len * 0.5f) + 14;
    ModelBuilder b({-ext, -8, -ext}, {ext + 1, 16, ext + 1}, c.scale);
    hull(b, rng, h, plank, plankAlt, rib, tar, yaw);
    const vec3 o0 = rotY(vec3(rng.range(-10.0f, 10.0f), 0.6f, h.beam * 0.9f), yaw), o1 = o0 + rotY(vec3(22.0f, 0.4f, rng.range(-6.0f, 6.0f)), yaw);
    b.capsule(o0, o1, 0.6f, 0.6f, rib);
    b.capsule(o1, o1 + rotY(vec3(5.0f, 0.0f, 0.0f), yaw), 1.2f, 1.0f, plank); // blade
    coatTops(b, algae, 0.3f, rng.next(), {plank, plankAlt, rib});
    return b.build();
}

// Stone ruins: a round tower stump with a doorway, its top broken in steps, fallen blocks around.
VoxelModel towerRuin(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "stone_ruin"), dark = c.mat("stoneAlt", "stone_ruin_dark"), mortar = c.mat("mortar", "mortar");
    const MaterialId algae = c.mat("coat", "algae_coat");
    const float r = c.lenRange("radius", 22.0f, 34.0f), wall = 6.0f;
    const float hMax = c.lenRange("height", 40.0f, 110.0f);
    const u64 seed = rng.next();
    const float door = rng.range(0.0f, 2.0f * PI);
    const int ext = static_cast<int>(r) + 30;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, static_cast<int>(hMax) + 4, ext + 1}, c.scale);
    b.field(vec3(-r - 1, -2, -r - 1), vec3(r + 1, hMax, r + 1), [&](vec3 q) -> MaterialId {
        const float d = glm::length(vec2(q.x, q.z));
        if (d > r || d < r - wall) return AIR;
        const float a = std::atan2(q.z, q.x);
        float da = std::atan2(std::sin(a - door), std::cos(a - door));
        if (std::abs(da) * r < 6.0f && q.y < 20.0f) return AIR; // doorway
        // Broken top: height varies around the ring, in steps of whole blocks.
        const float top = hMax * (0.55f + 0.45f * (0.5f + 0.5f * valueNoise3(vec3(std::cos(a) * 2.0f, 0.0f, std::sin(a) * 2.0f), seed)));
        if (q.y > std::floor(top / 5.0f) * 5.0f) return AIR;
        // Ashlar blocks: courses of 5 units, joints offset every course, mortar in the joints.
        const int course = static_cast<int>(std::floor(q.y / 5.0f));
        const float along = a * r + (course % 2) * 4.0f;
        if (std::fmod(q.y, 5.0f) < 0.7f || std::fmod(std::abs(along), 8.0f) < 0.7f) return mortar;
        return hashToFloat(hash2(course, static_cast<i64>(std::floor(along / 8.0f)), seed)) < 0.3f ? dark : stone;
    });
    for (int i = rng.rangeInt(4, 10); i > 0; --i) { // fallen blocks
        const float a = rng.range(0.0f, 2.0f * PI), d = r + rng.range(2.0f, 22.0f);
        const ivec3 p(static_cast<int>(std::cos(a) * d), 0, static_cast<int>(std::sin(a) * d));
        b.box(p, p + ivec3(rng.rangeInt(3, 7), rng.rangeInt(2, 4), rng.rangeInt(3, 6)), rng.chance(0.3f) ? dark : stone, true);
    }
    coatTops(b, algae, 0.55f, rng.next(), {stone, dark, mortar});
    return b.build();
}

// Drowned church tower (fantasy of a flooded village): a square tower with belfry openings and a pointed roof, standing
// up out of a lake; its lower part is under water. Placed with "emerge".
VoxelModel churchTower(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "stone_ruin"), dark = c.mat("stoneAlt", "stone_ruin_dark"), roof = c.mat("roof", "roof_slate");
    const MaterialId algae = c.mat("coat", "algae_coat"), bell = c.mat("bell", "bronze_green");
    const int w = static_cast<int>(c.lenRange("width", 40.0f, 50.0f)) / 2;
    const int h = static_cast<int>(c.lenRange("height", 170.0f, 230.0f));
    const int roofH = static_cast<int>(w * 2.4f);
    ModelBuilder b({-w - 2, -4, -w - 2}, {w + 3, h + roofH + 4, w + 3}, c.scale);
    const int belfry = h - 26;
    for (int y = -3; y < h; ++y)
        for (int z = -w; z <= w; ++z)
            for (int x = -w; x <= w; ++x) {
                const bool wallX = std::abs(x) > w - 5, wallZ = std::abs(z) > w - 5;
                if (!wallX && !wallZ) continue;
                // Belfry: two tall arched openings per side; small slit windows below.
                const int u = wallX ? z : x;
                if (y > belfry && y < h - 6 && std::abs(std::abs(u) - w / 2) < 5 - std::max(0, y - (h - 12))) continue;
                if (y % 40 > 30 && std::abs(u) < 2 && y < belfry) continue;
                const bool corner = std::abs(x) > w - 3 && std::abs(z) > w - 3;
                b.set({x, y, z}, corner || y % 5 == 0 ? dark : stone);
            }
    for (int y = 0; y <= roofH; ++y) { // pyramid roof
        const int r = w - static_cast<int>(static_cast<float>(y) / roofH * w);
        for (int z = -r; z <= r; ++z)
            for (int x = -r; x <= r; ++x)
                if (std::abs(x) == r || std::abs(z) == r) b.set({x, h + y, z}, roof);
    }
    b.blob(vec3(0, belfry + 8, 0), vec3(5.0f, 6.0f, 5.0f), bell, 0.05f, 0.5f, rng.next(), false);
    coatTops(b, algae, 0.4f, rng.next(), {stone, dark});
    return b.build();
}

// Columned hall (fantasy temple of a sunken town): two rows of columns, several fallen and broken, an architrave piece,
// floor slabs, and a weathered statue of a sea goddess at the far end.
VoxelModel columnHall(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "statue_stone"), dark = c.mat("stoneAlt", "stone_ruin"), slab = c.mat("slab", "stone_ruin_dark");
    const MaterialId algae = c.mat("coat", "algae_coat");
    const int n = rng.rangeInt(4, 6);
    const float spacing = 22.0f, gap = 42.0f, colR = 3.2f, colH = c.lenRange("height", 50.0f, 70.0f);
    const float len = spacing * (n - 1);
    const int ext = static_cast<int>(len * 0.5f + colH) + 10;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(colH) + 12, ext + 1}, c.scale);
    // Floor slabs, some missing.
    for (int z = static_cast<int>(-gap * 0.5f - 8); z <= static_cast<int>(gap * 0.5f + 8); z += 8)
        for (int x = static_cast<int>(-len * 0.5f - 10); x <= static_cast<int>(len * 0.5f + 10); x += 8)
            if (!rng.chance(0.3f)) b.box({x, 0, z}, {x + 7, 0, z + 7}, slab, true);
    for (int side = -1; side <= 1; side += 2)
        for (int i = 0; i < n; ++i) {
            const vec3 base(-len * 0.5f + i * spacing, 1.0f, side * gap * 0.5f);
            if (rng.chance(0.35f)) { // fallen: drums lying in a row, rolled apart
                const vec3 dir = glm::normalize(vec3(rng.range(-0.4f, 0.4f), 0.0f, static_cast<float>(side)));
                for (int k = 0; k < 4; ++k) {
                    const vec3 p = base + dir * (k * colH / 4.0f + k * 1.5f) + vec3(0, colR - 0.5f, 0);
                    b.capsule(p, p + dir * (colH / 4.0f - 1.0f), colR, colR, k % 2 ? dark : stone, true);
                }
            } else {
                const float hh = colH * (rng.chance(0.4f) ? rng.range(0.3f, 0.8f) : 1.0f);
                b.capsule(base, base + vec3(0, hh, 0), colR, colR, stone, true);
                b.box(fl(base + vec3(-4.5f, -1.0f, -4.5f)), fl(base + vec3(4.5f, 1.0f, 4.5f)), dark, true);   // plinth
                if (hh >= colH * 0.99f) b.box(fl(base + vec3(-4.5f, hh, -4.5f)), fl(base + vec3(4.5f, hh + 2.0f, 4.5f)), dark, true); // capital
            }
        }
    // A fallen architrave block across the floor.
    b.box(fl(vec3(rng.range(-len * 0.3f, len * 0.3f), 1.0f, -12.0f)), fl(vec3(rng.range(-len * 0.3f, len * 0.3f) + 6.0f, 5.0f, 12.0f)), dark, true);
    // Statue of a sea goddess at the end: plinth, robed body, head, a raised arm with a trident.
    const vec3 s(len * 0.5f + 14.0f, 1.0f, 0.0f);
    b.box(fl(s + vec3(-5, 0, -5)), fl(s + vec3(5, 5, 5)), dark, true);
    b.capsule(s + vec3(0, 6, 0), s + vec3(0, 24, 0), 4.5f, 2.8f, stone, true);       // robed body
    b.blob(s + vec3(0, 27, 0), vec3(2.4f, 2.8f, 2.4f), stone, 0.05f, 0.5f, rng.next(), true); // head
    b.capsule(s + vec3(0, 21, 2.5f), s + vec3(0, 31, 5.5f), 1.0f, 0.9f, stone, true); // raised arm
    b.capsule(s + vec3(0, 18, 6.0f), s + vec3(0, 40, 6.0f), 0.6f, 0.6f, dark, true); // trident shaft
    for (int t = -1; t <= 1; ++t) b.capsule(s + vec3(0, 40, 6.0f + t * 2.0f), s + vec3(0, 44, 6.0f + t * 2.0f), 0.5f, 0.4f, dark, true);
    coatTops(b, algae, 0.5f, rng.next(), {stone, dark, slab});
    return b.build();
}

// Treasure chest (rare): iron-bound, the lid sprung open, gold coins spilling into the sand.
VoxelModel treasureChest(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("wood", "wood_sunken"), iron = c.mat("iron", "iron_rust_dark"), gold = c.mat("gold", "gold_coin");
    const MaterialId algae = c.mat("coat", "algae_coat");
    ModelBuilder b({-12, -2, -12}, {13, 10, 13}, c.scale);
    const int L = 8, W = 5, H = 4;
    for (int y = 0; y < H; ++y)
        for (int z = 0; z < W; ++z)
            for (int x = 0; x < L; ++x) {
                const bool shell = x == 0 || x == L - 1 || z == 0 || z == W - 1 || y == 0;
                if (!shell) { if (y >= 1) b.set({x - L / 2, y, z - W / 2}, gold); continue; } // filled with coins
                b.set({x - L / 2, y, z - W / 2}, (x == 1 || x == L - 2 || y == H - 1) ? iron : wood);
            }
    for (int x = 0; x < L; ++x) // lid, propped open backwards
        for (int k = 0; k < W; ++k) b.set({x - L / 2, H + k, -W / 2 - 1}, x == 1 || x == L - 2 ? iron : wood);
    for (int i = rng.rangeInt(8, 18); i > 0; --i) // spilled coins
        b.setIfAir({rng.rangeInt(-8, 8), 0, rng.rangeInt(W / 2 + 1, 9)}, gold);
    b.set({-L / 2 + 2, H - 1, 0}, algae);
    return b.build();
}

// Loose cargo of a lost ship or a drowned quay: barrels, crates, an anchor.
VoxelModel cargoField(Ctx& c) {
    Rng& rng = c.rng;
    const CargoMats cm{c.mat("cargo", "plank_wet"), c.mat("cargoDark", "wood_sunken"), c.mat("iron", "iron_rust_dark"),
                       c.mat("rust", "iron_rust"), c.mat("gold", "gold_coin")};
    ModelBuilder b({-40, -2, -40}, {41, 14, 41}, c.scale);
    cargo(b, rng, vec3(0.0f), 26.0f, rng.rangeInt(3, 7), cm, rng.chance(0.5f));
    coatTops(b, c.mat("coat", "algae_coat"), 0.3f, rng.next(), {cm.wood, cm.woodDark});
    return b.build();
}

using GenFn = VoxelModel (*)(Ctx&);
const std::unordered_map<std::string, GenFn>& registry() {
    static const std::unordered_map<std::string, GenFn> r = {
        {"uw_cog_wreck", cogWreck},     {"uw_longship_wreck", longshipWreck}, {"uw_rowboat", rowboat},
        {"uw_tower_ruin", towerRuin},   {"uw_church_tower", churchTower},     {"uw_column_hall", columnHall},
        {"uw_treasure_chest", treasureChest}, {"uw_cargo", cargoField},
    };
    return r;
}

} // namespace

bool generateWreck(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                   float voxelSize, VoxelModel& out) {
    auto it = registry().find(name);
    if (it == registry().end()) return generateReef(name, rng, mats, params, voxelSize, out);
    Ctx ctx{rng, mats, params, 0.1f / voxelSize};
    out = it->second(ctx);
    return true;
}

} // namespace vox::generators
