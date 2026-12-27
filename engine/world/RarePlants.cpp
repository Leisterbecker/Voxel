// Plants and finds of rare places in deserts, on lava and in mires (D-G53): quiver and dragon trees, giant bromeliads,
// welwitschias, pitcher plants, the bones of stranded whales, hollow moulds of trees in lava. Design units of 0.1 m.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

// Tree that forks in two again and again, a rosette of stiff leaves at every tip. "flat" 0: round open crown (quiver tree),
// 1: dense umbrella with a level top (dragon tree).
VoxelModel forkedTree(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "quiver_bark"), pale = c.mat("barkLight", "quiver_bark_light"), leaf = c.mat("leaves", "quiver_leaf"), leafAlt = c.mat("leavesAlt", "quiver_leaf_dark");
    const MaterialId bloom = c.mat("bloom", "flower_yellow");
    const float height = c.lenRange("height", 32, 62), flat = c.num("flat", 0.0f), r0 = c.lenRange("trunkRadius", 2.6f, 4.4f), blade = c.num("leaf", 3.4f), flower = c.num("flower", 0.3f);
    const int forks = static_cast<int>(c.num("forks", 4));
    const float bole = height * c.rangeParam("bole", 0.42f, 0.56f), crown = height - bole, reach = crown * (1.1f + 0.75f * flat);
    const int ext = extentFor(reach + blade * 1.5f) + 2;
    ModelBuilder b({-ext, -6, -ext}, {ext + 1, static_cast<int>(height * 1.12f + blade * 2.0f) + 6, ext + 1}, c.scale);
    const float lean = rng.range(0, 2 * PI);
    const vec3 top(std::cos(lean) * height * 0.05f, bole, std::sin(lean) * height * 0.05f);
    for (int i = 0; i < 9; ++i) { // stout, tapering, smooth
        const float a = i / 9.0f, e = (i + 1) / 9.0f;
        const auto r = [&](float t) { return r0 * (1.0f - 0.42f * t + 0.75f * std::exp(-t * 9.0f)); };
        b.capsule(glm::mix(vec3(0, -4, 0), top, a), glm::mix(vec3(0, -4, 0), top, e), r(a), r(e), rng.chance(0.4f) ? pale : bark);
    }
    struct Limb { vec3 at, dir; float len, r; int depth; };
    std::vector<Limb> todo;
    const int first = rng.rangeInt(3, 4) + (flat > 0.5f ? 2 : 0);
    const float turn = rng.range(0, 2 * PI);
    // Lengths so that all tips end on the shape of the crown.
    float share = 0.0f;
    for (int d = 0; d <= forks; ++d) share += std::pow(0.76f, static_cast<float>(d));
    const float unit = crown * (1.12f + 0.35f * flat) / share;
    for (int i = 0; i < first; ++i) {
        const float a = turn + (i + rng.range(-0.2f, 0.2f)) * 2 * PI / first, up = glm::mix(1.25f, 0.62f, flat);
        todo.push_back({top, glm::normalize(vec3(std::cos(a), up, std::sin(a))), unit, r0 * 0.5f, 0});
    }
    std::vector<vec3> tips;
    for (size_t k = 0; k < todo.size() && k < 900; ++k) {
        const Limb l = todo[k];
        const vec3 to = l.at + l.dir * l.len * rng.range(0.88f, 1.08f);
        b.capsule(l.at, to, l.r, l.r * 0.82f, rng.chance(0.35f) ? pale : bark, l.depth > 2);
        if (l.depth >= forks) {
            tips.push_back(to);
            continue;
        }
        const vec3 side = glm::normalize(glm::cross(l.dir, vec3(rng.range(-1, 1), rng.range(-0.2f, 0.2f), rng.range(-1, 1))) + vec3(1e-3f));
        for (const float s : {-1.0f, 1.0f}) {
            vec3 d = l.dir + side * s * rng.range(0.42f, 0.7f) + vec3(0, glm::mix(0.16f, 0.28f, flat), 0);
            todo.push_back({to, glm::normalize(d), l.len * 0.76f, std::max(l.r * 0.72f, 0.55f), l.depth + 1});
        }
    }
    float level = 0.0f; // of the umbrella
    for (const vec3& t : tips) level = std::max(level, t.y);
    for (vec3 t : tips) {
        if (flat > 0.5f) { // the dragon tree holds its leaves up to one level, a little domed
            const float q = glm::length(vec2(t.x - top.x, t.z - top.z)) / std::max(reach, 1.0f), y = level - crown * 0.62f * q * q;
            if (t.y < y - 2.5f) continue; // twigs below the umbrella are bare
            if (t.y < y - 1.0f) b.capsule(t, vec3(t.x, y, t.z), 0.55f, 0.5f, bark, true), t.y = y;
        }
        const int n = flat > 0.5f ? 15 : 13;
        const float spin = rng.range(0, 2 * PI);
        for (int i = 0; i < n; ++i) {
            const float a = spin + i * 2.399f, e = glm::mix(1.25f, flat > 0.5f ? 0.1f : -0.25f, (i + 0.5f) / n);
            b.capsule(t, t + vec3(std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e)) * blade * rng.range(0.8f, 1.1f), 0.5f, 0.3f, rng.chance(0.3f) ? leafAlt : leaf, true);
        }
        if (rng.chance(flower)) {
            const vec3 up = t + vec3(rng.range(-0.6f, 0.6f), blade * 1.3f, rng.range(-0.6f, 0.6f));
            b.capsule(t, up, 0.35f, 0.5f, bloom, true);
        }
    }
    return b.build();
}

// Queen of the Andes: a ball of dagger leaves as tall as a man, now and then with a flower column of many meters.
VoxelModel puya(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaf", "puya_leaf"), leafAlt = c.mat("leafAlt", "puya_leaf_dark"), dry = c.mat("dry", "yucca_dry"), bloom = c.mat("bloom", "puya_bloom"), stalk = c.mat("stalk", "puya_stalk");
    const float r = c.lenRange("radius", 9, 15);
    const bool flowers = rng.chance(c.num("flower", 0.4f)), dead = flowers && rng.chance(0.3f);
    const float tall = flowers ? r * rng.range(4.4f, 6.2f) : 0.0f, foot = r * rng.range(0.3f, 0.7f);
    const int ext = static_cast<int>(r * 1.25f) + 4;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, static_cast<int>(foot + std::max(tall, r)) + 8, ext + 1}, c.scale);
    b.capsule(vec3(0, -3, 0), vec3(0, foot, 0), r * 0.24f, r * 0.2f, dry);
    const int n = static_cast<int>(r * 14.0f);
    for (int i = 0; i < n; ++i) {
        const float t = (i + 0.5f) / n, y = 1.0f - 1.45f * t, q = std::sqrt(std::max(0.0f, 1.0f - y * y)), a = i * 2.399f;
        const MaterialId m = dead || t > 0.88f ? dry : i % 4 ? leaf : leafAlt;
        b.capsule(vec3(0, foot, 0), vec3(0, foot, 0) + vec3(std::cos(a) * q, y, std::sin(a) * q) * r * rng.range(0.85f, 1.05f), 0.55f, 0.28f, m, true);
    }
    if (flowers) {
        const float lean = rng.range(-0.03f, 0.03f);
        b.capsule(vec3(0, foot, 0), vec3(lean * tall, foot + tall, 0), r * 0.13f, r * 0.05f, stalk);
        b.field(vec3(-ext, foot, -ext), vec3(ext, foot + tall + 2, ext), [&](vec3 p) -> MaterialId { // thousands of flowers around it
            const float t = (p.y - foot) / tall;
            if (t < 0.16f || t > 1.0f) return AIR;
            const float q = glm::length(vec2(p.x - lean * (p.y - foot), p.z)), wide = r * 0.3f * std::min(1.0f, (t - 0.12f) * 7.0f) * std::pow(1.05f - t, 0.35f);
            if (q > wide) return AIR;
            const float f = hashToFloat(hash3(static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.y)), static_cast<i64>(std::floor(p.z)), 0x9A7));
            return f < 0.3f && q > wide * 0.6f ? AIR : dead ? dry : f > 0.72f ? stalk : bloom;
        });
    }
    return b.build();
}

// Two leathery leaves that grow for a thousand years, split into ribbons lying around a woody bowl.
VoxelModel welwitschia(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaf", "welwitschia_leaf"), old = c.mat("dry", "yucca_dry"), wood = c.mat("wood", "deadwood"), cone = c.mat("cone", "puya_stalk");
    const float r = c.lenRange("radius", 6, 13);
    const int ext = static_cast<int>(r * 1.35f) + 4;
    ModelBuilder b({-ext, -3, -ext}, {ext + 1, 10, ext + 1}, c.scale);
    b.blob(vec3(0, 0, 0), vec3(r * 0.2f, 1.7f, r * 0.15f), wood, 0.2f, 0.0f, rng.next(), false, 0.0f);
    const float turn = rng.range(0, PI);
    for (int i = 0; i < 15; ++i) {
        const float a = turn + (i % 2 ? PI : 0.0f) + rng.range(-1.15f, 1.15f), len = r * rng.range(0.6f, 1.05f);
        vec3 p(std::cos(a) * r * 0.14f, 1.4f, std::sin(a) * r * 0.14f);
        float az = a;
        for (int k = 0; k < 8; ++k) {
            const float t = k / 8.0f;
            az += rng.range(-0.28f, 0.28f);
            const vec3 q(p.x + std::cos(az) * len / 8.0f, std::max(0.4f, 1.4f + 2.6f * std::sin(t * 2.6f) * (1.0f - t)), p.z + std::sin(az) * len / 8.0f);
            b.capsule(p, q, 0.85f - 0.3f * t, 0.8f - 0.3f * t, t > rng.range(0.6f, 0.95f) ? old : leaf, true);
            p = q;
        }
    }
    for (int i = rng.rangeInt(2, 6); i > 0; --i) {
        const float a = rng.range(0, 2 * PI);
        const vec3 at(std::cos(a) * r * 0.17f, 2, std::sin(a) * r * 0.13f);
        b.capsule(at, at + vec3(0, rng.range(1.5f, 3.0f), 0), 0.45f, 0.35f, cone, true);
    }
    return b.build();
}

// Pitcher plants: upright trumpets with a hood, red-veined, a nodding flower between them.
VoxelModel pitcherPlant(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId tube = c.mat("tube", "pitcher_green"), red = c.mat("lip", "pitcher_red"), bloom = c.mat("bloom", "pitcher_red"), stalk = c.mat("stalk", "herb_leaves");
    const float height = c.lenRange("height", 3, 7), r = c.lenRange("radius", 1.6f, 3.4f);
    const int ext = static_cast<int>(r + 4);
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(height * 1.5f) + 5, ext + 1}, c.scale);
    for (int i = rng.rangeInt(5, 11); i > 0; --i) {
        const float a = rng.range(0, 2 * PI), q = r * std::sqrt(rng.uniform()), h = height * rng.range(0.55f, 1.05f);
        const vec3 at(std::cos(a) * q, 0, std::sin(a) * q), out(std::cos(a) * h * 0.18f, h, std::sin(a) * h * 0.18f);
        b.capsule(at, at + out * 0.6f, 0.35f, 0.5f, tube, true);
        b.capsule(at + out * 0.6f, at + out, 0.55f, 0.75f, rng.chance(0.28f) ? red : tube, true);
        b.set(ivec3(glm::floor(at + out + vec3(0, 0.9f, 0))), red);
        b.set(ivec3(glm::floor(at + out + vec3(std::cos(a) * -0.9f, 1.6f, std::sin(a) * -0.9f))), red);
    }
    if (rng.chance(0.5f)) {
        const float h = height * rng.range(1.15f, 1.4f);
        b.capsule(vec3(0), vec3(0.5f, h, 0), 0.28f, 0.28f, stalk, true);
        b.capsule(vec3(0.5f, h, 0), vec3(1.6f, h - 0.6f, 0), 0.6f, 0.75f, bloom, true);
    }
    return b.build();
}

// Skeleton of a whale in the desert sand, 9 to 16 m: long skull, a row of vertebrae sinking in and out of the ground, ribs
// fallen open to both sides.
VoxelModel whaleBones(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bone = c.mat("bone", "fossil_bone"), dark = c.mat("dark", "fossil_bone_dark");
    const float len = c.lenRange("length", 90, 160), k = len / 130.0f;
    const int ext = static_cast<int>(len * 0.56f) + 6, side = static_cast<int>(26 * k) + 12;
    ModelBuilder b({-ext, -10, -side}, {ext + 1, static_cast<int>(22 * k) + 6, side + 1}, c.scale);
    const float bend = rng.range(-9.0f, 9.0f) * k, phase = rng.range(0, 6.0f), buried = rng.range(0.2f, 1.6f);
    const auto spine = [&](float t) { // 0 behind the skull .. 1 tail
        return vec3(-len * 0.24f + len * 0.76f * t, 2.4f * k - buried + 1.5f * k * std::sin(phase + t * 7.0f) - 1.5f * t, bend * std::sin(t * 3.3f));
    };
    const int n = 30;
    for (int i = 0; i < n; ++i) {
        if (rng.chance(0.08f)) continue;
        const float t = static_cast<float>(i) / n, r = k * 2.5f * (i < 4 ? 0.75f : 1.0f - 0.72f * std::max(t - 0.35f, 0.0f) / 0.65f);
        vec3 p = spine(t), e = spine(t + 0.62f / n);
        const vec3 slip(0, 0, rng.range(-0.8f, 0.8f) * k);
        p += slip, e += slip;
        const MaterialId m = rng.chance(0.25f) ? dark : bone;
        b.capsule(p, e, r, r * 0.95f, m);
        if (t < 0.75f) { // processes up and to the sides
            b.capsule(p, p + vec3(1.0f, r * 2.1f, rng.range(-0.6f, 0.6f)), r * 0.35f, 0.4f, m, true);
            for (const float s : {-1.0f, 1.0f}) b.capsule(p, p + vec3(0.6f, 0.2f, s * r * 2.3f), r * 0.32f, 0.4f, m, true);
        }
    }
    for (int i = 0; i < 12; ++i)
        for (const float s : {-1.0f, 1.0f}) {
            if (rng.chance(0.18f)) continue;
            const float t = 0.05f + i * 0.027f, L = k * (23.0f * std::sin((i + 2.0f) / 15.0f * PI) + 5.0f), cut = rng.chance(0.3f) ? rng.range(0.4f, 0.8f) : 1.0f, open = rng.range(0.55f, 1.1f);
            const vec3 from = spine(t);
            vec3 p = from;
            for (int j = 1; j <= 8; ++j) { // an arch from the spine down into the sand
                const float u = j / 8.0f;
                if (u > cut) break;
                const vec3 q = from + vec3(2.5f * k * u, L * 0.5f * open * std::sin(u * PI * 0.95f) * (1.0f - 0.35f * u) - 2.0f * u, s * L * (0.25f + 0.75f * u) * u);
                b.capsule(p, q, k * (1.0f - 0.35f * u), k * (0.95f - 0.35f * u), rng.chance(0.15f) ? dark : bone, true);
                p = q;
            }
        }
    const vec3 h = spine(0.0f) - vec3(1.5f * k, 0, 0); // skull: broad behind, a long beak
    const float skull = len * 0.25f;
    b.field(h - vec3(skull + 1, 6 * k, 9 * k), h + vec3(3 * k, 8 * k, 9 * k), [&](vec3 p) -> MaterialId {
        const vec3 d = p - h;
        const float u = -d.x / skull;
        if (u < -0.08f || u > 1.0f) return AIR;
        const float wide = k * (u < 0.3f ? 6.2f - 4.0f * std::pow(std::abs(u - 0.12f) / 0.3f, 2.0f) : 3.4f * (1.12f - u)), high = k * (u < 0.3f ? 4.6f : 2.2f * (1.25f - u));
        const vec2 q(d.z / wide, (d.y - 0.3f * k) / high);
        if (glm::dot(q, q) > 1.0f) return AIR;
        if (glm::length((d - vec3(-0.2f * skull, 1.6f * k, d.z > 0 ? 4.4f * k : -4.4f * k)) / vec3(2.0f * k, 1.5f * k, 2.0f * k)) < 1.0f) return AIR; // orbit
        return valueNoise3(p * 0.3f, 77) > 0.35f ? dark : bone;
    });
    for (const float s : {-1.0f, 1.0f}) b.capsule(h + vec3(0, -1.4f * k, s * 5.4f * k), h + vec3(-skull * rng.range(0.8f, 0.98f), -1.6f * k, s * rng.range(1.2f, 4.0f) * k), 1.0f * k, 0.6f * k, bone, true); // jaws
    return b.build();
}

// Lava ran through a wood and froze around the trunks; the trees burnt, their hollow moulds stand.
VoxelModel lavaMould(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId slag = c.mat("slag", "lava_black"), grey = c.mat("grey", "lava_grey"), red = c.mat("red", "cinder_red"), moss = c.mat("moss", "moss");
    const float height = c.lenRange("height", 10, 34), r = height * 0.05f + rng.range(3.0f, 4.6f), hole = r * rng.range(0.38f, 0.5f), mossy = c.num("mossAmount", 0.0f);
    const int ext = static_cast<int>(r * 2.0f) + 5;
    ModelBuilder b({-ext, -6, -ext}, {ext + 1, static_cast<int>(height * 1.1f) + 5, ext + 1}, c.scale);
    const u64 seed = rng.next();
    const vec2 lean(rng.range(-0.1f, 0.1f), rng.range(-0.1f, 0.1f));
    const float gap = rng.range(0, 2 * PI), drip = rng.range(0, 2 * PI);
    b.field(vec3(-ext, -5, -ext), vec3(ext, height * 1.1f, ext), [&](vec3 p) -> MaterialId {
        const float t = std::max(p.y, 0.0f) / height, lump = valueNoise3(p * vec3(0.28f, 0.2f, 0.28f), seed), fine = valueNoise3(p * 0.65f, seed + 1);
        const vec2 d = vec2(p.x, p.z) - lean * p.y;
        const float q = glm::length(d), a = std::atan2(d.y, d.x);
        if (t > 0.88f + 0.12f * std::cos(a - gap) + 0.12f * fine) return AIR; // broken rim, lower on one side
        const float wide = r * (1.0f + 0.85f * std::exp(-t * 6.0f) + 0.24f * lump + 0.1f * fine + 0.16f * std::max(0.0f, std::cos(a - drip)) * (1.0f - t));
        if (q > wide || (q < hole && t > 0.12f)) return AIR;
        if (q < hole + 1.0f && t > 0.12f) return red;
        return lump > 0.3f ? grey : slag;
    });
    if (mossy > 0.0f) mossTops(b, {-ext, -4, -ext}, {ext, static_cast<int>(height * 1.1f), ext}, slag, moss, mossy, seed);
    return b.build();
}

// Pillows and spires of salt, thrown up by brine that dries in the sun.
VoxelModel saltSpires(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId salt = c.mat("salt", "salt_crust"), light = c.mat("light", "salt_bright"), tint = c.mat("tint", "salt_ochre");
    const float reach = c.lenRange("radius", 4, 10), height = c.lenRange("height", 4, 13);
    const int ext = static_cast<int>(reach * 1.3f) + 5;
    ModelBuilder b({-ext, -3, -ext}, {ext + 1, static_cast<int>(height * 1.2f) + 4, ext + 1}, c.scale);
    for (int i = static_cast<int>(reach * 1.6f) + 3; i > 0; --i) {
        const float a = rng.range(0, 2 * PI), q = reach * std::sqrt(rng.uniform()), h = height * rng.range(0.25f, 1.0f) * (1.1f - 0.7f * q / reach), wide = rng.range(1.0f, 2.3f);
        const vec3 at(std::cos(a) * q, -1, std::sin(a) * q);
        b.blob(at, vec3(wide * 1.7f, 1.6f, wide * 1.7f), rng.chance(0.4f) ? tint : salt, 0.25f, 0.0f, rng.next(), true, 0.1f);
        for (float y = 0; y < h; y += 1.6f) b.blob(at + vec3(rng.range(-0.3f, 0.3f), y + 1, rng.range(-0.3f, 0.3f)), vec3(wide * (1.1f - y / (h + 1.0f)) + 0.35f, 1.3f, wide * (1.1f - y / (h + 1.0f)) + 0.35f), y > h * 0.55f ? light : salt, 0.25f, 0.0f, rng.next(), true, 0.05f);
    }
    return b.build();
}

// Fig that roots on bare rock (D-G54): the pale trunk melts into a skirt of roots that flow over the stone and into its cracks.
VoxelModel rockFig(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "rock_fig_bark"), dark = c.mat("barkDark", "rock_fig_bark_dark");
    const LeafTones tones = leafTones(c, "fig_leaves", "jungle_leaves_dark", "jungle_leaves_light");
    const float height = c.lenRange("height", 30, 65), r0 = height * rng.range(0.045f, 0.07f), crown = height * rng.range(0.55f, 0.8f);
    const float spread = height * rng.range(0.45f, 0.75f);
    const int ext = extentFor(std::max(crown, spread)) + 6, deep = static_cast<int>(height * 0.45f);
    ModelBuilder b({-ext, -deep, -ext}, {ext + 1, static_cast<int>(height * 1.15f) + 8, ext + 1}, c.scale);
    const float lean = rng.range(0, 2 * PI);
    const vec3 fork(std::cos(lean) * height * 0.12f, height * rng.range(0.28f, 0.42f), std::sin(lean) * height * 0.12f);
    for (int i = 0; i < 4; ++i) { // trunks grown together
        const float a = rng.range(0, 2 * PI);
        const vec3 foot(std::cos(a) * r0 * 0.8f, -3, std::sin(a) * r0 * 0.8f);
        b.capsule(foot, fork, r0 * rng.range(0.6f, 0.9f), r0 * 0.6f, i == 1 ? dark : bark);
    }
    for (int i = 0, n = rng.rangeInt(9, 14); i < n; ++i) { // roots: they follow the ground, then hang over the edge
        float a = 2 * PI * (i + rng.range(-0.3f, 0.3f)) / n, y = r0 * rng.range(0.6f, 1.6f), r = r0 * rng.range(0.22f, 0.42f);
        vec3 p(std::cos(a) * r0 * 0.6f, y, std::sin(a) * r0 * 0.6f);
        const float len = spread * rng.range(0.55f, 1.0f);
        for (int k = 1; k <= 9; ++k) {
            const float t = k / 9.0f;
            a += rng.range(-0.24f, 0.24f);
            const vec3 q(p.x + std::cos(a) * len / 9, y * (1 - t) * (1 - t) + 0.4f - deep * 0.7f * t * t, p.z + std::sin(a) * len / 9);
            b.capsule(p, q, r * (1.05f - 0.75f * t), r * (1.0f - 0.75f * t), i % 4 ? bark : dark);
            p = q;
        }
    }
    std::vector<Puff> lobes;
    std::vector<std::vector<vec3>> skeleton;
    const vec3 mid = fork + vec3(0, height * 0.36f, 0);
    for (int i = 0, n = rng.rangeInt(8, 12); i < n; ++i) {
        const float a = lean + i * 2.399f, q = std::sqrt((i + 0.5f) / n);
        const vec3 at = mid + vec3(std::cos(a) * q * crown * 0.72f, height * (0.2f * (1 - q * q) + rng.range(-0.05f, 0.05f)), std::sin(a) * q * crown * 0.72f);
        lobes.push_back({at, height * rng.range(0.14f, 0.2f)});
        skeleton.push_back(limb(rng, fork, at, 0.3f));
        drawLimb(b, skeleton.back(), r0 * 0.42f, r0 * 0.14f, i % 3 ? bark : dark);
    }
    drawLobes(b, rng, lobes, skeleton, mid, vec3(crown, height * 0.35f, crown), bark, tones, foliageStyle(c, {}));
    return b.build();
}

// Bromeliads in a clump: funnels of stiff leaves that hold the rain, red spikes out of some of them.
VoxelModel bromeliads(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaf", "bromeliad_leaf"), pale = c.mat("leafAlt", "bromeliad_pale"), heart = c.mat("heart", "bromeliad_red"), bloom = c.mat("bloom", "bromeliad_red");
    const float r = c.lenRange("radius", 3.2f, 6.0f), flower = c.num("flower", 0.35f);
    const int ext = static_cast<int>(r * 3.4f) + 4;
    ModelBuilder b({-ext, -3, -ext}, {ext + 1, static_cast<int>(r * 3.4f) + 4, ext + 1}, c.scale);
    for (int k = 0, n = rng.rangeInt(2, 6); k < n; ++k) {
        const float a0 = rng.range(0, 2 * PI), d = k ? r * rng.range(0.9f, 2.0f) : 0.0f, size = r * (k ? rng.range(0.5f, 0.95f) : 1.0f);
        const vec3 at(std::cos(a0) * d, 0, std::sin(a0) * d);
        const int leaves = 9 + static_cast<int>(size * 1.6f);
        for (int i = 0; i < leaves; ++i) {
            const float a = i * 2.399f, t = (i + 0.5f) / leaves, e = glm::mix(1.25f, 0.35f, t);
            const vec3 dir(std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e));
            const vec3 bend = at + dir * size * 0.7f, tip = bend + vec3(dir.x, dir.y * 0.25f - 0.25f, dir.z) * size * 0.55f;
            b.capsule(at, bend, 0.75f, 0.6f, t < 0.25f ? heart : i % 3 ? leaf : pale, true);
            b.capsule(bend, tip, 0.6f, 0.35f, i % 3 ? leaf : pale, true);
        }
        if (rng.chance(flower)) {
            const float tall = size * rng.range(1.6f, 2.6f);
            b.capsule(at, at + vec3(0, tall, 0), 0.4f, 0.4f, pale, true);
            b.capsule(at + vec3(0, tall * 0.55f, 0), at + vec3(rng.range(-0.6f, 0.6f), tall, 0), 0.9f, 0.4f, bloom);
        }
    }
    return b.build();
}

} // namespace

GenFn rarePlantGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {{"forked_tree", forkedTree}, {"puya", puya}, {"rock_fig", rockFig}, {"bromeliads", bromeliads}, {"welwitschia", welwitschia}, {"pitcher_plant", pitcherPlant},
        {"whale_bones", whaleBones}, {"lava_mould", lavaMould}, {"salt_spires", saltSpires}};
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
