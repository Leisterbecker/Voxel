// Natural monuments and places out of tales (D-G37): hot springs with sinter terraces, geyser cones, petrified trees, an
// oak split by lightning, a stone giant asleep under turf, a giant's throne, the witch's hut in the bog, the bones of a
// dragon. Same rules as RuinModels.cpp: front = -Z, y = 0 is the first free layer above the ground, parts below it
// anchor the model; the generator embeds the place (D-G36).
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

ivec3 fl(vec3 p) { return ivec3(glm::floor(p)); }
float sat(float t) { return glm::clamp(t, 0.0f, 1.0f); }

// Smooth union of ellipsoids: > 0 inside.
struct Body {
    struct Part { vec3 c, r; };
    std::vector<Part> parts;
    void add(vec3 c, vec3 r) { parts.push_back({c, r}); }
    void limb(vec3 a, vec3 e, float ra, float re, int n = 7) {
        for (int i = 0; i <= n; ++i) {
            const float t = static_cast<float>(i) / n;
            add(glm::mix(a, e, t), vec3(glm::mix(ra, re, t)));
        }
    }
    float at(vec3 q) const {
        float sum = 0.0f;
        for (const Part& p : parts) {
            const vec3 d = (q - p.c) / p.r;
            const float l = glm::dot(d, d);
            if (l < 2.2f) sum += (1.0f - l / 2.2f) * (1.0f - l / 2.2f) * 3.36f; // 1 on the surface of a lone part
        }
        return sum - 1.0f;
    }
};

// ---------------------------------------------------------------------------- hot springs
// Sinter terraces: a hot blue pool on top, basins stepping down to the front, scalloped rims, colours of the algae from
// white to ochre and rust with the distance from the source.
VoxelModel hotSpring(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId water = c.mats.id("water_warm"), white = c.mats.id("flowstone_white"), cream = c.mats.id("flowstone");
    const MaterialId sulfur = c.mats.id("sulfur"), ochre = c.mats.id("ochre_rock"), rust = c.mats.id("rust_rock"), pale = c.mats.id("limestone_warm");
    const float R = c.lenRange("radius", 60.0f, 100.0f);
    const int steps = rng.rangeInt(3, 6), rise = rng.rangeInt(3, 5);
    const int e = static_cast<int>(R * 1.7f) + 6;
    ModelBuilder b({-e, -26, -e}, {e + 1, steps * rise + 8, e + 1}, c.scale);
    const u64 seed = rng.next();
    // Height above the ground falls in steps with a warped distance from the source, which lies towards the back.
    const vec2 source(rng.range(-0.15f, 0.15f) * R, 0.35f * R);
    const auto reach = [&](float x, float z) { // 0 at the source .. 1 at the foot
        const vec2 d = vec2(x, z) - source;
        const float back = d.y > 0.0f ? 1.9f : 0.78f;
        return glm::length(vec2(d.x, d.y * back)) / R + 0.13f * valueNoise3(vec3(x, 0, z) * 0.05f, seed) + 0.05f * valueNoise3(vec3(x, 3, z) * 0.17f, seed);
    };
    for (int z = -e; z <= e; ++z)
        for (int x = -e; x <= e; ++x) {
            const float t = reach(x + 0.5f, z + 0.5f);
            if (t > 1.42f) continue;
            const float s = sat(1.0f - t) * steps;
            const int level = std::min(static_cast<int>(s), steps - 1);
            const float in = s - static_cast<float>(level); // 0 at the lip of a basin .. 1 at the wall of the next one
            const bool apron = t > 1.0f || level == 0;
            const int top = level * rise;
            const float n = valueNoise3(vec3(x, 9, z) * 0.12f, seed);
            // Bands of algae: the farther the water has run, the cooler and darker.
            const float band = t + 0.09f * n;
            const MaterialId tint = band < 0.38f ? white : band < 0.6f ? cream : band < 0.74f ? sulfur : band < 0.9f ? ochre : band < 1.0f ? rust : pale;
            if (t > 1.06f) { // crust running out into the meadow in patches
                if (valueNoise3(vec3(x, 5, z) * 0.09f, seed + 1) > (t - 1.06f) * 3.6f - 0.45f)
                    for (int y = -2; y < 0; ++y) b.set({x, y, z}, n > 0.1f ? pale : ochre);
                continue;
            }
            for (int y = -24; y < top; ++y) b.set({x, y, z}, y >= top - 1 ? tint : pale);
            if (apron) {
                if (t < 1.05f + 0.07f * n) b.set({x, -1, z}, tint);
                continue;
            }
            const bool pool = level == steps - 1;
            const float lip = pool ? 0.12f : 0.2f;
            if (in < lip) b.set({x, top, z}, n > 0.3f ? cream : white);       // raised rim
            else if (pool || in < 0.93f) {
                const int deep = pool ? std::min(16, 2 + static_cast<int>((in - lip) * 26.0f)) : 2;
                for (int y = 0; y < deep; ++y) b.set({x, top - y, z}, water);
                b.set({x, top - deep, z}, pool && deep > 9 ? c.mats.id("crystal_blue") : tint);
            }
        }
    return b.build();
}

// Geyser cone of sinter with a dark throat, water standing in it, runnels down its flanks.
VoxelModel geyserCone(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId white = c.mats.id("flowstone_white"), cream = c.mats.id("flowstone"), rust = c.mats.id("rust_rock"), ochre = c.mats.id("ochre_rock");
    const float R = rng.range(13.0f, 28.0f), H = R * rng.range(0.45f, 0.95f), throat = rng.range(2.4f, 4.0f);
    const int e = static_cast<int>(R * 1.5f) + 4;
    ModelBuilder b({-e, -22, -e}, {e + 1, static_cast<int>(H) + 6, e + 1}, c.scale);
    const u64 seed = rng.next();
    b.field(vec3(-e, -20, -e), vec3(e, H + 4, e), [&](vec3 q) -> MaterialId {
        const float r = glm::length(vec2(q.x, q.z)), a = std::atan2(q.z, q.x);
        const float t = r / R + 0.12f * valueNoise3(vec3(std::cos(a) * 3.0f, q.y * 0.12f, std::sin(a) * 3.0f), seed);
        const float top = t < 1.0f ? H * std::pow(1.0f - t, 1.35f) * 1.25f : (1.0f - t) * 30.0f;
        if (q.y > std::min(top, H)) return AIR;
        if (r < throat) return q.y > H * 0.35f - 3.0f ? AIR : c.mats.id("water_warm");
        const float n = valueNoise3(vec3(std::cos(a) * 6.0f, q.y * 0.07f, std::sin(a) * 6.0f), seed + 1);
        return n > 0.55f ? ochre : n > 0.5f || r > R * 1.05f ? rust : n > 0.1f ? cream : white;
    });
    return b.build();
}

// ---------------------------------------------------------------------------- petrified wood
MaterialId agate(Ctx& c, float r01, float noise) { // rings of a cut trunk, from the heart outwards
    static const char* rings[6] = {"quartz", "ochre_rock", "sandstone_red", "amethyst_rock", "limestone_rose", "rust_rock"};
    return c.mats.id(rings[static_cast<int>(std::fabs(r01 * 5.0f + noise * 1.6f)) % 6]);
}

VoxelModel petrifiedLog(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mats.id("rust_rock"), barkAlt = c.mats.id("limestone_rose");
    const float len = rng.range(40.0f, 110.0f), r0 = rng.range(4.5f, 9.0f), yaw = rng.range(-0.5f, 0.5f) + (rng.chance(0.5f) ? PI * 0.5f : 0.0f);
    const int e = static_cast<int>(len * 0.5f) + 16;
    ModelBuilder b({-e, -16, -e}, {e + 1, 26, e + 1}, c.scale);
    const u64 seed = rng.next();
    const vec3 dir(std::cos(yaw), 0, std::sin(yaw)), side(-dir.z, 0, dir.x);
    for (float s = -len * 0.5f; s < len * 0.5f;) { // broken into drums, each settled a little differently
        const float drum = rng.range(7.0f, 24.0f), end = std::min(s + drum, len * 0.5f);
        const vec3 off = side * rng.range(-1.6f, 1.6f) + vec3(0, rng.range(-2.4f, 0.2f), 0);
        const float r = r0 * (1.0f - 0.35f * (s / len + 0.5f)), tilt = rng.range(-0.05f, 0.05f);
        const vec3 mid = dir * ((s + end) * 0.5f) + off + vec3(0, r * 0.55f, 0);
        const float hl = (end - s) * 0.5f - rng.range(0.4f, 1.4f);
        b.field(mid - vec3(hl + r + 2), mid + vec3(hl + r + 2), [&](vec3 q) -> MaterialId {
            const vec3 d = q - mid;
            const float a = glm::dot(d, dir), h = d.y - a * tilt, w = glm::dot(d, side);
            const float rr = glm::length(vec2(h, w)), rim = r + 0.8f * valueNoise3(q * 0.3f, seed);
            if (std::abs(a) > hl || rr > rim) return AIR;
            return rr > rim - 1.2f ? (valueNoise3(q * vec3(0.4f, 0.4f, 0.4f), seed + 1) > -0.05f ? barkAlt : bark) : agate(c, rr / r, valueNoise3(q * 0.25f, seed + 2));
        });
        s = end;
    }
    return b.build();
}

VoxelModel petrifiedStump(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mats.id("rust_rock"), barkAlt = c.mats.id("limestone_rose");
    const float r = rng.range(5.0f, 12.0f), h = rng.chance(0.25f) ? rng.range(30.0f, 58.0f) : rng.range(6.0f, 20.0f);
    const int e = static_cast<int>(r * 2.6f) + 4;
    ModelBuilder b({-e, -16, -e}, {e + 1, static_cast<int>(h) + 8, e + 1}, c.scale);
    const u64 seed = rng.next();
    b.field(vec3(-e, -14, -e), vec3(e, h + 6, e), [&](vec3 q) -> MaterialId {
        const float a = std::atan2(q.z, q.x), rr = glm::length(vec2(q.x, q.z));
        const float flare = q.y < 9.0f ? std::pow(1.0f - std::max(q.y, 0.0f) / 9.0f, 2.0f) * (0.35f + 0.55f * std::max(0.0f, std::cos(a * 5.0f + static_cast<float>(seed % 6)))) : 0.0f;
        const float rim = r * (1.0f - 0.004f * q.y + flare) + 0.9f * valueNoise3(vec3(std::cos(a) * 4.0f, q.y * 0.08f, std::sin(a) * 4.0f), seed);
        if (rr > rim || q.y > h + 5.0f * valueNoise3(vec3(q.x, 0, q.z) * 0.16f, seed + 1)) return AIR;
        return rr > rim - 1.3f ? (valueNoise3(vec3(a * 5.0f, q.y * 0.1f, 0), seed + 2) > -0.1f ? barkAlt : bark) : agate(c, rr / r, valueNoise3(q * 0.2f, seed + 3));
    });
    return b.build();
}

// ---------------------------------------------------------------------------- lightning oak
// Huge oak split by lightning: the trunk gapes open to the root, charred inside; one half is dead and bleached, the other
// has gone on growing. A fallen limb lies in front of it.
VoxelModel lightningOak(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mats.id("oak_bark"), barkDark = c.mats.id("oak_bark_dark"), dead = c.mats.id("deadwood"), coal = c.mats.id("charcoal");
    const float r = rng.range(11.0f, 15.0f), H = rng.range(95.0f, 125.0f);
    ModelBuilder b({-120, -12, -120}, {121, static_cast<int>(H * 1.75f) + 24, 121}, c.scale);
    const u64 seed = rng.next();
    const float live = rng.chance(0.5f) ? 1.0f : -1.0f;
    for (const float s : {-1.0f, 1.0f}) {
        const bool alive = s == live;
        const float top = alive ? H : H * rng.range(0.5f, 0.72f), lean = alive ? 0.13f : 0.24f;
        b.field(vec3(-60, -10, -30), vec3(60, top + 8, 30), [&](vec3 q) -> MaterialId {
            const float t = std::max(q.y, 0.0f) / top, open = 1.2f + 10.0f * t; // the halves lean apart
            const float cx = s * (open + lean * q.y * 0.45f), a = std::atan2(q.z, q.x - cx);
            const float rad = r * (1.0f - 0.45f * t) * (1.0f + (q.y < 14.0f ? 0.6f * std::pow(1.0f - std::max(q.y, 0.0f) / 14.0f, 2.0f) * (0.6f + 0.6f * std::cos(a * 6.0f)) : 0.0f)) + 0.9f * valueNoise3(vec3(a * 2.0f, q.y * 0.06f, s), seed);
            const float d = glm::length(vec2(q.x - cx, q.z));
            const float inner = (q.x - cx) * s; // < 0 towards the split
            if (d > rad || inner < -0.15f * rad + 1.5f * valueNoise3(q * 0.14f, seed + 1)) return AIR;
            if (q.y > top - 9.0f * std::abs(valueNoise3(vec3(q.x, 0, q.z) * 0.3f, seed + 2)) && !alive) return AIR; // splintered
            if (inner < 0.12f * rad) return valueNoise3(q * 0.2f, seed + 3) > -0.15f ? coal : dead;
            return alive ? (valueNoise3(vec3(a * 6.0f, q.y * 0.08f, 0), seed + 4) > 0.0f ? barkDark : bark) : (q.y > top * 0.35f ? dead : barkDark);
        }, true);
    }
    const LeafTones oak{c.mats.id("oak_leaves_dark"), c.mats.id("oak_leaves"), c.mats.id("oak_leaves_light")};
    FoliageStyle st;
    const vec3 fork(live * (10.0f + 0.06f * H + 4.0f), H * 0.93f, 0);
    for (int k = 0; k < 15; ++k) { // living crown, all to its own side
        const float a = k * 2.4f + rng.range(-0.3f, 0.3f), up = static_cast<float>(k) / 15.0f, out = rng.range(26.0f, 58.0f) * (1.15f - 0.6f * up);
        const vec3 tip = fork + vec3(std::cos(a) * out + live * 16.0f, 4.0f + up * H * 0.55f, std::sin(a) * out);
        const vec3 mid = glm::mix(fork, tip, 0.5f) + randomInBall(rng) * 6.0f;
        b.capsule(fork - vec3(0, 6, 0), mid, 4.0f - 2.0f * up, 2.4f - up, barkDark, true);
        b.capsule(mid, tip, 2.4f - up, 1.0f, barkDark, true);
        drawLobe(b, rng, {tip, rng.range(13.0f, 18.0f)}, glm::normalize(vec3(std::cos(a), 0.3f, std::sin(a))), up, oak, st);
    }
    const vec3 stub(-live * (10.0f + 0.05f * H), H * 0.5f, 0);
    for (int k = 0; k < 5; ++k) { // bare limbs of the dead half
        const float a = rng.range(0.0f, 2.0f * PI);
        const vec3 m = stub + vec3(std::cos(a) * 13.0f - live * 6.0f, rng.range(6.0f, 20.0f), std::sin(a) * 13.0f);
        b.capsule(stub, m, 2.6f, 1.8f, dead, true);
        b.capsule(m, m + vec3(rng.range(-12.0f, 12.0f), rng.range(6.0f, 22.0f), rng.range(-12.0f, 12.0f)), 1.7f, 0.6f, dead, true);
    }
    const vec3 f0(-live * rng.range(30.0f, 44.0f), 2.5f, -rng.range(26.0f, 44.0f)), f1 = f0 + vec3(-live * rng.range(30.0f, 46.0f), 2.0f, rng.range(-24.0f, 24.0f));
    b.capsule(f0, f1, 4.2f, 2.2f, dead); // the limb it lost
    for (int k = 0; k < 6; ++k) {
        const vec3 p = glm::mix(f0, f1, rng.range(0.3f, 1.0f));
        b.capsule(p, p + vec3(rng.range(-13.0f, 13.0f), rng.range(1.0f, 15.0f), rng.range(-13.0f, 13.0f)), 1.5f, 0.6f, dead, true);
    }
    return b.build();
}

// ---------------------------------------------------------------------------- the sleeping giant
// A giant of stone asleep on its side, long since part of the hill: turf on its flank, moss in the folds, a birch on the
// hip. The face looks to the front.
VoxelModel sleepingGiant(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId turf = c.mats.id("grass"), moss = c.mats.id("moss");
    ModelBuilder b({-172, -34, -84}, {173, 128, 84}, c.scale);
    const u64 seed = rng.next();
    Body g;
    g.add({-112, 24, -4}, {25, 27, 23});                                  // head
    g.add({-109, 22, -25}, {5, 7, 8});                                    // nose
    g.add({-121, 34, -20}, {10, 4, 7});                                   // brow
    g.add({-103, 9, -18}, {13, 7, 11});                                   // chin
    g.limb({-90, 22, 0}, {-74, 28, 0}, 15, 20, 3);                        // neck
    g.add({-54, 34, 4}, {34, 38, 28});                                    // shoulder
    g.add({-14, 24, 4}, {40, 27, 25});                                    // waist
    g.add({30, 35, 4}, {34, 37, 27});                                     // hip
    g.limb({40, 34, 0}, {88, 22, -34}, 25, 18);                           // upper leg, drawn up
    g.limb({88, 22, -34}, {126, 12, 4}, 17, 11);
    g.limb({126, 9, 4}, {138, 8, -16}, 10, 7, 3);                         // foot
    g.limb({44, 16, 14}, {104, 11, 26}, 21, 14);                          // lower leg, stretched
    g.limb({104, 11, 26}, {156, 7, 30}, 13, 9);
    g.limb({-52, 46, -14}, {-58, 20, -44}, 15, 12, 5);                    // arm over the chest
    g.limb({-58, 18, -44}, {-100, 7, -46}, 11, 8);
    g.add({-108, 6, -44}, {12, 6, 9});                                    // hand under the cheek
    const auto inside = [&](vec3 q) { return g.at(q) + 0.22f * valueNoise3(q * 0.07f, seed) + 0.08f * valueNoise3(q * 0.22f, seed + 1) > 0.0f; };
    b.field(vec3(-170, -32, -82), vec3(171, 100, 82), [&](vec3 q) -> MaterialId {
        if (!inside(vec3(q.x, std::max(q.y, 0.5f), q.z))) return AIR;
        const float eye = glm::length((q - vec3(-117, 29, -26)) / vec3(6.0f, 1.3f, 6.0f)); // closed lid
        if (eye < 1.0f) return ms.dark;
        if (glm::length((q - vec3(-104, 13.5f, -30)) / vec3(9.0f, 0.9f, 7.0f)) < 1.0f) return ms.dark; // mouth
        const float n = valueNoise3(q * vec3(0.06f, 0.14f, 0.06f), seed + 2);
        return n > 0.4f ? ms.light : n < -0.4f ? ms.dark : ms.main;
    });
    // Turf where the back is flat enough, but not on the face.
    for (int z = -82; z < 82; ++z)
        for (int x = -170; x < 171; ++x)
            for (int y = 98; y > 0; --y) {
                if (b.get({x, y, z}) == AIR) continue;
                const float n = valueNoise3(vec3(x, y, z) * 0.045f, seed + 3);
                const bool level = b.get({x + 3, y - 3, z}) != AIR && b.get({x - 3, y - 3, z}) != AIR && b.get({x, y - 3, z + 3}) != AIR && b.get({x, y - 3, z - 3}) != AIR;
                if (x > -86 && level && n > -0.28f) {
                    b.set({x, y, z}, turf);
                    if (rng.chance(0.3f)) for (int k = 1, h = rng.rangeInt(1, 4); k <= h; ++k) b.setIfAir({x, y + k, z}, c.mats.id(k == 4 ? "grass_seed" : "grass_blade"));
                } else if (n > 0.18f) b.set({x, y, z}, moss);
                break;
            }
    const LeafTones oak = wildLeaves(c), birch{c.mats.id("birch_leaves_dark"), c.mats.id("birch_leaves"), c.mats.id("birch_leaves_light")};
    const auto crest = [&](int x, int z) { int y = 98; while (y > 0 && !b.get({x, y, z})) --y; return static_cast<float>(y); };
    selfSownTree(b, rng, vec3(34, crest(34, 4) - 1.0f, 4), rng.range(38.0f, 54.0f), c.mats.id("birch_bark"), birch);
    for (const int x : {-128, -118, -60, -20, 8}) { // hair of brushwood, bushes along the back
        const int z = x < -100 ? 8 : rng.rangeInt(4, 18);
        shrub(b, rng, vec3(x, crest(x, z), z), rng.range(5.0f, 9.0f), oak);
    }
    return b.build();
}

// ---------------------------------------------------------------------------- the giant's throne
VoxelModel giantThrone(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    ModelBuilder b({-74, -30, -74}, {75, 124, 75}, c.scale);
    const float back = rng.range(78.0f, 104.0f), seat = rng.range(24.0f, 31.0f);
    slab(b, vec3(0, seat * 0.5f - 12.0f, 0), vec3(31, seat * 0.5f + 12.0f, 27), 0.03f, 0, 0, ms, rng.next());
    slab(b, vec3(rng.range(-2.0f, 2.0f), back * 0.5f - 10.0f, 28), vec3(30, back * 0.5f + 10.0f, 9), rng.range(-0.05f, 0.05f), -0.06f, 0, ms, rng.next());
    slab(b, vec3(-6, back + 2.0f, 29), vec3(12, 14, 7), 0.1f, 0, 0.12f, ms, rng.next()); // crowning stone
    for (const float s : {-1.0f, 1.0f}) {
        const bool broken = s > 0 && rng.chance(0.5f);
        slab(b, vec3(s * 33.0f, seat * 0.75f - 8.0f, -2), vec3(8, seat * 0.75f + (broken ? 2.0f : 10.0f), 25), s * 0.04f, 0, 0, ms, rng.next());
    }
    slab(b, vec3(0, 3, -40), vec3(24, 9, 11), 0.06f, 0, 0, ms, rng.next()); // step
    debris(b, rng, vec3(40, 0, -20), 24.0f, 26, ms);
    b.field(vec3(-24, seat, -20), vec3(24, seat + 4, 20), [&](vec3 q) -> MaterialId { // moss cushion on the seat
        return q.y < seat + 1.6f + 1.4f * valueNoise3(q * 0.12f, 77) && b.get(fl(q) - ivec3(0, 1, 0)) != AIR ? c.mats.id("moss") : AIR;
    }, true);
    return b.build();
}

// ---------------------------------------------------------------------------- the witch's hut
// Crooked hut on gnarled roots above the bog: leaning walls of old planks, a far too tall bent roof with moss, a crooked
// chimney, one warm window, a ladder; around it a cauldron over cold ash, bottles, mushrooms, a dead tree with charms.
VoxelModel witchHut(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId planks = c.mats.id("planks_old"), timber = c.mats.id("timber_dark"), shingle = c.mats.id("shingles"), moss = c.mats.id("moss");
    const MaterialId root = c.mats.id("oak_bark_dark"), dead = c.mats.id("deadwood"), iron = c.mats.id("iron_dark"), glow = c.mats.id("window_warm"), stone = c.mats.id("cobblestone");
    ModelBuilder b({-74, -16, -74}, {75, 118, 75}, c.scale);
    const u64 seed = rng.next();
    const int hw = rng.rangeInt(15, 18), hd = rng.rangeInt(16, 20), y0 = rng.rangeInt(14, 19), H = 22;
    const float lean = rng.range(0.1f, 0.17f) * (rng.chance(0.5f) ? 1.0f : -1.0f);
    for (int k = 0; k < 9; ++k) { // roots the hut stands on
        const float a = k * 0.7f + rng.range(-0.2f, 0.2f);
        const vec3 top(std::cos(a) * hw * 0.7f, y0 + 1.0f, std::sin(a) * hd * 0.7f), knee(std::cos(a) * (hw + 9.0f), y0 * rng.range(0.45f, 0.8f), std::sin(a) * (hd + 9.0f)), foot(std::cos(a + 0.2f) * (hw + 16.0f), -9.0f, std::sin(a + 0.2f) * (hd + 16.0f));
        b.capsule(top, knee, 3.4f, 2.6f, root);
        b.capsule(knee, foot, 2.6f, 1.6f, root);
    }
    const auto sx = [&](int y) { return static_cast<int>(std::lround(lean * (y - y0) + 1.6f * std::sin((y - y0) * 0.09f))); };
    for (int y = y0; y <= y0 + H; ++y)
        for (int z = -hd; z <= hd; ++z)
            for (int x = -hw; x <= hw; ++x) {
                const bool wall = std::abs(x) > hw - 2 || std::abs(z) > hd - 2;
                if (y > y0 + 1 && !wall) continue;
                const int along = std::abs(x) > hw - 2 ? z : x;
                const bool post = std::abs(x) > hw - 2 && std::abs(z) > hd - 2;
                if (wall && !post && hashToFloat(hash3(along / 2, y / 9, x > 0, seed)) < 0.03f) continue; // sprung board
                b.set({x + sx(y), y, z}, post || y >= y0 + H - 1 ? timber : (along + 60) % 4 == 0 ? timber : planks);
            }
    const int door = -hw / 3;
    b.box({door - 4 + sx(y0 + 8), y0 + 2, -hd - 1}, {door + 4 + sx(y0 + 8), y0 + 17, -hd + 2}, AIR);
    b.box({door + 4 + sx(y0 + 8), y0 + 2, -hd - 6}, {door + 5 + sx(y0 + 8), y0 + 16, -hd}, c.mats.id("door_wood")); // door ajar
    for (const vec3 w : {vec3(hw * 0.5f, 11, -hd), vec3(-hw, 12, 2), vec3(hw, 12, -3)})
        for (int i = -3; i <= 3; ++i)
            for (int j = -3; j <= 3; ++j) {
                if (i * i + j * j > 11) continue;
                const bool side = std::abs(w.x) > hw - 1.0f;
                const int y = y0 + static_cast<int>(w.y) + j;
                const ivec3 p(static_cast<int>(w.x) + (side ? 0 : i) + sx(y), y, static_cast<int>(w.z) + (side ? i : 0));
                for (int t = 0; t < 2; ++t) b.set(p + (side ? ivec3(w.x > 0 ? -t : t, 0, 0) : ivec3(0, 0, t)), i == 0 || j == 0 || i * i + j * j > 8 ? timber : glow);
            }
    // Roof: steep, bent over at the tip.
    const int R = 48;
    for (int k = 0; k < R; ++k) {
        const float t = static_cast<float>(k) / R, w = (hw + 7.0f) * (1.0f - std::pow(t, 0.8f)), d = (hd + 7.0f) * (1.0f - 0.92f * std::pow(t, 0.9f));
        const int y = y0 + H + k - 2;
        const float cx = sx(y0 + H) + (lean > 0 ? 1.0f : -1.0f) * (3.0f * t + 13.0f * t * t * t);
        for (int z = static_cast<int>(-d) - 1; z <= static_cast<int>(d) + 1; ++z)
            for (int x = static_cast<int>(cx - w) - 1; x <= static_cast<int>(cx + w) + 1; ++x) {
                const float u = std::max(std::abs(x + 0.5f - cx) / std::max(w, 0.8f), std::abs(z + 0.5f) / std::max(d, 0.8f));
                if (u > 1.0f || (u < 1.0f - 3.2f / std::max(w, 3.2f) && k < R - 4)) continue;
                const float n = valueNoise3(vec3(x, y, z) * 0.16f, seed + 2);
                b.set({x, y, z}, n > 0.22f ? moss : (k + (x + z) / 3) % 5 == 0 ? planks : shingle);
            }
    }
    { // chimney on the side, bent twice
        const float s = lean > 0 ? -1.0f : 1.0f;
        for (int y = y0 - 2; y < y0 + H + 34; ++y) {
            const float cx = s * (hw + 3.0f) + sx(std::min(y, y0 + H)) + 2.2f * std::sin(y * 0.13f), cz = 6.0f + 1.5f * std::cos(y * 0.1f);
            for (int z = -3; z <= 3; ++z)
                for (int x = -3; x <= 3; ++x)
                    if (std::max(std::abs(x), std::abs(z)) > 1 || y < y0 + H) b.set(fl(vec3(cx + x, y, cz + z)), hashToFloat(hash3(x / 2, y / 2, z / 2, seed)) < 0.3f ? c.mats.id("stone_dark") : stone);
        }
    }
    for (int k = 0; k <= y0 + 1; ++k) { // ladder
        const int z = -hd - 3 - (y0 + 1 - k) / 3;
        for (const int x : {door - 4, door + 4}) b.set({x, k, z}, timber);
        if (k % 4 == 1) b.box({door - 3, k, z}, {door + 3, k, z}, timber);
    }
    { // cauldron on three stones, green brew
        const vec3 p(rng.range(26.0f, 34.0f), 0, -rng.range(36.0f, 46.0f));
        for (int k = 0; k < 3; ++k) b.blob(p + vec3(std::cos(k * 2.1f) * 5.0f, 0.5f, std::sin(k * 2.1f) * 5.0f), vec3(2.4f, 2.0f, 2.4f), stone, 0.2f, 0.4f, rng.next(), false);
        b.field(p + vec3(-8, 2, -8), p + vec3(8, 13, 8), [&](vec3 q) -> MaterialId {
            const vec3 d = q - p - vec3(0, 8, 0);
            const float r = glm::length(d * vec3(1, 1.15f, 1));
            if (r > 6.4f || d.y > 3.6f) return AIR;
            return r > 5.2f || d.y < -4.0f ? iron : d.y < 2.0f ? c.mats.id("glowmoss") : AIR;
        });
    }
    { // dead tree with things hung in it
        const vec3 p(-rng.range(40.0f, 50.0f), -4, rng.range(-22.0f, 12.0f));
        vec3 q = p;
        for (int k = 0; k < 5; ++k) {
            const vec3 n = q + vec3(rng.range(-5.0f, 5.0f), 14.0f, rng.range(-5.0f, 5.0f));
            b.capsule(q, n, 4.4f - k * 0.7f, 3.7f - k * 0.7f, dead);
            if (k > 1)
                for (int j = 0; j < 2; ++j) {
                    const vec3 tip = n + vec3(rng.range(-22.0f, 22.0f), rng.range(-2.0f, 10.0f), rng.range(-22.0f, 22.0f));
                    b.capsule(n, tip, 1.5f, 0.6f, dead);
                    const ivec3 h = fl(glm::mix(n, tip, 0.8f));
                    const int drop = rng.rangeInt(4, 10);
                    b.box(h - ivec3(0, drop, 0), h, c.mats.id("cobweb"));
                    b.box(h - ivec3(1, drop + 3, 0), h - ivec3(0, drop + 1, 0), c.mats.id(rng.chance(0.5f) ? "bone" : "glass"));
                }
            q = n;
        }
    }
    const char* caps[3] = {"mushroom_cap_red", "mushroom_cap_violet", "glowshroom_cap"};
    for (int k = 0; k < 26; ++k) { // mushrooms in a rough ring
        const float a = k * 0.2417f + rng.range(-0.1f, 0.1f), r = rng.range(40.0f, 58.0f);
        const ivec3 p = fl(vec3(std::cos(a) * r, 0, std::sin(a) * r));
        const int h = rng.rangeInt(1, 4), s = rng.rangeInt(0, 2);
        for (int y = -1; y < h; ++y) b.setIfAir(p + ivec3(0, y, 0), c.mats.id("mushroom_stem"));
        b.box(p + ivec3(-s, h, -s), p + ivec3(s, h, s), c.mats.id(caps[rng.next() % 3]), true);
        if (s > 0) b.box(p + ivec3(1 - s, h + 1, 1 - s), p + ivec3(s - 1, h + 1, s - 1), c.mats.id(caps[k % 3]), true);
    }
    return b.build();
}

// ---------------------------------------------------------------------------- dragon bones
// Skeleton of a dragon half sunk into the ground: skull with horns and open jaw, the arch of the spine with ribs, wing
// bones spread to one side, the tail running out in the grass.
VoxelModel dragonBones(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bone = c.mats.id("bone"), dark = c.mats.id("bone_dark"), moss = c.mats.id("moss");
    ModelBuilder b({-176, -24, -112}, {177, 76, 113}, c.scale);
    const u64 seed = rng.next();
    const auto shaft = [&](vec3 a, vec3 e, float r0, float r1) { b.capsule(a, e, r0, r1, bone, false); };
    const float bend = rng.range(18.0f, 34.0f) * (rng.chance(0.5f) ? 1.0f : -1.0f), w = rng.chance(0.5f) ? 1.0f : -1.0f;
    const auto spine = [&](float t) { // 0 neck .. 1 tail
        const float x = -96.0f + 262.0f * t;
        const float y = t < 0.5f ? 12.0f + 26.0f * std::sin(t * 2.0f * PI) * (t < 0.5f ? 1.0f : 0.0f) + 6.0f * t : 15.0f - 34.0f * (t - 0.5f);
        return vec3(x, y, bend * std::sin(t * 4.2f));
    };
    for (int k = 0; k < 46; ++k) { // vertebrae with spines, some missing
        const float t = k / 46.0f;
        if (rng.chance(0.07f)) continue;
        const vec3 p = spine(t), n = spine(t + 1.0f / 46.0f);
        const float r = 4.6f * (1.0f - 0.78f * t) + 0.5f;
        shaft(p, glm::mix(p, n, 0.62f), r, r * 0.85f);
        if (t < 0.7f) shaft(p, p + vec3(1.5f, r * 2.6f, 0), r * 0.42f, 0.5f);
    }
    for (int k = 0; k < 11; ++k) { // ribs
        const vec3 p = spine(0.1f + k * 0.031f);
        const float L = 38.0f * std::sin((k + 1.5f) / 13.0f * PI) + 8.0f;
        for (const float s : {-1.0f, 1.0f}) {
            if (rng.chance(0.14f)) continue;
            const float cut = rng.chance(0.25f) ? rng.range(0.35f, 0.7f) : 1.0f;
            vec3 q = p;
            for (int i = 1; i <= 9; ++i) {
                const float u = i / 9.0f;
                if (u > cut) break;
                const vec3 nx = p + vec3(3.0f * u, 5.0f * std::sin(u * PI) - (p.y + 8.0f) * u * u, s * L * 0.72f * std::sin(u * PI * 0.62f));
                shaft(q, nx, 2.1f - 1.1f * (u - 0.11f), 2.0f - 1.1f * u);
                q = nx;
            }
        }
    }
    { // wing: arm and four long fingers lying on the ground
        const vec3 s = spine(0.13f), el = s + vec3(34, 6, w * 30.0f), wr = s + vec3(8, -4, w * 58.0f);
        shaft(s, el, 3.4f, 2.6f), shaft(el, wr, 2.6f, 2.2f);
        for (int k = 0; k < 4; ++k) {
            const float a = 0.25f + k * 0.42f;
            const vec3 m = wr + vec3(std::sin(a) * 40.0f, 5.0f - k, w * std::cos(a) * 27.0f), e = wr + vec3(std::sin(a) * 86.0f, -3.0f, w * std::cos(a) * 38.0f);
            shaft(wr, m, 1.8f, 1.4f);
            if (rng.chance(0.8f)) shaft(m, e, 1.4f, 0.7f);
        }
    }
    { // skull, chin on the ground, facing away from the tail
        const vec3 h = spine(0.0f) + vec3(-20, -2, 0);
        b.field(h - vec3(44, 14, 20), h + vec3(18, 24, 20), [&](vec3 q) -> MaterialId {
            const vec3 d = q - h;
            const float u = sat((12.0f - d.x) / 52.0f); // 0 back of the head .. 1 snout
            const float hw = 13.0f - 7.5f * u, top = 13.0f - 9.0f * u + (u > 0.88f ? 2.0f : 0.0f);
            const bool upper = d.x > -40.0f && d.x < 12.0f && std::abs(d.z) < hw && d.y > -1.0f && d.y < top - 0.05f * d.z * d.z;
            if (!upper) return AIR;
            if (glm::length((d - vec3(-4, 7, d.z > 0 ? 10.0f : -10.0f)) / vec3(5.5f, 4.0f, 6.5f)) < 1.0f) return AIR; // orbit
            if (glm::length((d - vec3(-36, 5, d.z > 0 ? 4.0f : -4.0f)) / vec3(2.6f, 1.8f, 2.2f)) < 1.0f) return AIR; // nostril
            if (d.y < 2.0f && std::abs(d.z) < hw - 2.6f) return AIR; // palate
            return valueNoise3(q * 0.18f, seed + 1) > 0.35f ? dark : bone;
        });
        for (const float s : {-1.0f, 1.0f}) {
            shaft(h + vec3(6, -4, s * 11.0f), h + vec3(-36, -11, s * 5.0f), 2.2f, 1.6f); // lower jaw
            shaft(h + vec3(8, 11, s * 8.0f), h + vec3(26, 22, s * 15.0f), 3.0f, 1.8f);   // horns
            shaft(h + vec3(26, 22, s * 15.0f), h + vec3(34, 34, s * 13.0f), 1.8f, 0.5f);
            for (int k = 0; k < 8; ++k) {
                const float x = -36.0f + k * 4.4f, z = s * (12.4f - 7.5f * sat((12.0f - x) / 52.0f));
                b.capsule(h + vec3(x, 0, z), h + vec3(x - 0.5f, -3.5f - (k == 1 ? 3.0f : 0.0f), z), 0.9f, 0.4f, c.mats.id("quartz"));
            }
        }
    }
    b.edit(vec3(-176, -24, -112), vec3(176, 75, 112), [&](vec3 q, MaterialId m) { // weathered, mossy where it touches the ground
        if (m != bone) return m;
        const float n = valueNoise3(q * 0.13f, seed + 2);
        return q.y < 5.0f && n > 0.15f ? moss : n > 0.42f ? dark : m;
    });
    return b.build();
}

} // namespace

GenFn monumentGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {
        {"hot_spring", hotSpring},         {"geyser_cone", geyserCone},       {"petrified_log", petrifiedLog}, {"petrified_stump", petrifiedStump},
        {"lightning_oak", lightningOak},   {"sleeping_giant", sleepingGiant}, {"giant_throne", giantThrone},   {"witch_hut", witchHut},
        {"dragon_bones", dragonBones},
    };
    const auto it = r.find(name);
    return it == r.end() ? shrineGenerator(name) : it->second;
}

} // namespace vox::generators::kit
