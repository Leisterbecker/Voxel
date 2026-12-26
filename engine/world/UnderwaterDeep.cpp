// Models of the deep sea (D-U10): glass sponges, sea lilies, black smokers with tube worms, a whale fall, glowing jellies
// hovering in the water. Generators like those in UnderwaterFlora.cpp (design units of 0.1 m, y = 0 is the first water
// voxel above the bed), reached through generators::generateUnderwater for names starting with "uw_" (after the reef).
// Placement and data: Underwater.cpp, assets/underwater.json (sea characters "hang", "kaltkorallen", "tiefsee",
// "schlotfeld"). Glowing materials (bioluminescence) carry the picture where no daylight arrives.
#include "world/UnderwaterFlora.hpp"

#include "core/Hash.hpp"
#include "world/Materials.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <nlohmann/json.hpp>
#include <string>
#include <unordered_map>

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

void line(ModelBuilder& b, vec3 a, vec3 e, MaterialId m) {
    const int n = std::max(1, static_cast<int>(std::ceil(glm::length(e - a) * 1.5f)));
    for (int i = 0; i <= n; ++i) b.setIfAir(fl(glm::mix(a, e, static_cast<float>(i) / n)), m);
}

// Glass sponges (Glasschwämme): pale lattice vases and tall chimneys, faintly glowing at the rim.
VoxelModel glassSponges(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "glass_sponge"), rim = c.mat("rim", "glow_blue");
    const float spread = c.lenRange("radius", 2.0f, 6.0f);
    const int ext = static_cast<int>(spread) + 8;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 30, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const vec2 p(rng.range(-spread, spread), rng.range(-spread, spread));
        const float h = rng.range(8.0f, 24.0f), r0 = rng.range(1.0f, 2.0f), r1 = r0 + rng.range(1.0f, 4.0f);
        const u64 seed = rng.next();
        b.field(vec3(p.x - r1 - 2, 0.0f, p.y - r1 - 2), vec3(p.x + r1 + 2, h, p.y + r1 + 2), [&](vec3 q) -> MaterialId {
            const float t = q.y / h, rad = glm::mix(r0, r1, std::sqrt(t));
            const float d = glm::length(vec2(q.x - p.x, q.z - p.y));
            if (d > rad || (d < rad - 0.9f && q.y > 1.0f)) return AIR;
            // Lattice: square windows in the wall.
            const float a = std::atan2(q.z - p.y, q.x - p.x) * rad;
            const bool window = std::fmod(std::abs(a) + 100.0f, 2.0f) > 1.1f && std::fmod(q.y, 2.0f) > 1.1f;
            if (window && hashToFloat(hash3(static_cast<i64>(q.x), static_cast<i64>(q.y), static_cast<i64>(q.z), seed)) < 0.8f) return AIR;
            return q.y > h - 1.0f ? rim : m;
        });
    }
    return b.build();
}

// Sea lilies (Seelilien): long jointed stalks with a feathery crown of arms curling outwards.
VoxelModel seaLilies(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stalk = c.mat("material", "sea_lily"), crown = c.mat("crown", "sea_lily_crown");
    const float spread = c.lenRange("radius", 2.0f, 6.0f);
    const int ext = static_cast<int>(spread) + 8;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 26, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 4); i > 0; --i) {
        vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        const float h = rng.range(8.0f, 18.0f);
        const vec3 lean(rng.range(-0.15f, 0.15f), 1.0f, rng.range(-0.15f, 0.15f));
        const vec3 top = p + glm::normalize(lean) * h;
        line(b, p, top, stalk);
        for (int k = 0; k < 8; ++k) { // arms: up and out, then curling down
            const float a = k * PI / 4.0f + rng.range(-0.2f, 0.2f);
            const vec3 out(std::cos(a), 0.0f, std::sin(a));
            const vec3 mid = top + out * 2.5f + vec3(0, 2.0f, 0);
            line(b, top, mid, crown);
            line(b, mid, mid + out * 1.5f - vec3(0, 1.5f, 0), crown);
        }
    }
    return b.build();
}

// Black smoker (Schwarzer Raucher): stacked chimneys of dark sulphide rock with yellow crusts, the vent mouths glowing
// hot; tube worms (white tubes, red plumes) and bacterial mats at the foot.
VoxelModel blackSmoker(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId rock = c.mat("material", "smoker_rock"), sulfur = c.mat("crust", "sulfur"), glow = c.mat("glow", "smoker_glow"),
                     tube = c.mat("tube", "tube_worm"), plume = c.mat("plume", "tube_worm_plume"), mat = c.mat("mat", "bacteria_mat");
    const float h = c.lenRange("height", 25.0f, 60.0f);
    const int ext = 28;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(h) + 12, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 4); i > 0; --i) {
        const vec3 base(rng.range(-6.0f, 6.0f), 0.0f, rng.range(-6.0f, 6.0f));
        const float hh = h * rng.range(0.5f, 1.0f), r = rng.range(2.5f, 4.5f);
        const u64 seed = rng.next();
        b.field(base - vec3(r * 2 + 2, 0, r * 2 + 2), base + vec3(r * 2 + 2, hh + 3, r * 2 + 2), [&](vec3 q) -> MaterialId {
            const vec3 d = q - base;
            const float t = d.y / hh;
            const float rad = r * (1.6f - 0.9f * t) + 0.8f * std::sin(d.y * 0.7f + static_cast<float>(seed % 5)); // knobbly stack
            const float dist = glm::length(vec2(d.x, d.z));
            if (d.y > hh || dist > rad) return AIR;
            if (d.y > hh - 1.5f && dist < 1.2f) return glow;                // the vent mouth
            if (d.y > hh - 2.5f && dist < 1.0f) return AIR;
            return hashToFloat(hash3(static_cast<i64>(q.x), static_cast<i64>(q.y), static_cast<i64>(q.z), seed)) < 0.2f ? sulfur : rock;
        });
    }
    // Tube worms in clumps and bacterial mats on the floor around.
    for (int i = rng.rangeInt(4, 9); i > 0; --i) {
        const float a = rng.range(0.0f, 2.0f * PI), r = rng.range(7.0f, 20.0f);
        const vec3 p(std::cos(a) * r, 0.0f, std::sin(a) * r);
        for (int k = rng.rangeInt(4, 10); k > 0; --k) {
            const vec3 q = p + vec3(rng.range(-2.0f, 2.0f), 0.0f, rng.range(-2.0f, 2.0f));
            const int th = rng.rangeInt(4, 12);
            for (int y = 0; y < th; ++y) b.setIfAir(fl(q) + ivec3(0, y, 0), tube);
            b.setIfAir(fl(q) + ivec3(0, th, 0), plume);
            b.setIfAir(fl(q) + ivec3(1, th, 0), plume);
            b.setIfAir(fl(q) + ivec3(0, th, 1), plume);
        }
    }
    for (int z = -ext; z <= ext; ++z)
        for (int x = -ext; x <= ext; ++x)
            if (b.get({x, 0, z}) == AIR && hashToFloat(hash2(x, z, 0xBAC7)) < 0.25f * (1.0f - std::sqrt(x * x + z * z) / ext)) b.set({x, 0, z}, mat);
    return b.build();
}

// Whale fall (Walskelett): a long spine of vertebrae, curved ribs, the skull and jaw bones lying on the mud.
VoxelModel whaleFall(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bone = c.mat("material", "bone"), dark = c.mat("materialAlt", "bone_dark"), mat = c.mat("mat", "bacteria_mat");
    const float L = c.lenRange("length", 90.0f, 140.0f);
    const int ext = static_cast<int>(L * 0.6f) + 8;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, 24, ext + 1}, c.scale);
    const float bend = rng.range(-0.15f, 0.15f);
    auto spine = [&](float t) { return vec3((t - 0.5f) * L, 2.0f, bend * L * (t - 0.5f) * (t - 0.5f) * 2.0f); };
    for (float t = 0.08f; t < 1.0f; t += 0.035f) { // vertebrae
        const vec3 p = spine(t);
        const float r = 2.0f * (1.0f - 0.6f * t);
        b.blob(p, vec3(1.2f, r, r), rng.chance(0.3f) ? dark : bone, 0.15f, 0.5f, rng.next(), true);
    }
    for (float t = 0.15f; t < 0.5f; t += 0.045f) // ribs: arcs on both sides, partly collapsed
        for (const float s : {-1.0f, 1.0f}) {
            if (rng.chance(0.25f)) continue;
            const vec3 p = spine(t);
            const float rr = 10.0f * (1.0f - std::abs(t - 0.3f) * 1.5f), fall = rng.range(0.3f, 1.0f);
            vec3 prev = p;
            for (float a = 0.0f; a <= PI * 0.55f; a += 0.12f) {
                const vec3 q = p + vec3(0.0f, std::cos(a) * rr * 0.6f * fall - 1.5f, s * std::sin(a) * rr);
                line(b, prev, vec3(q.x, std::max(q.y, 0.0f), q.z), bone);
                prev = vec3(q.x, std::max(q.y, 0.0f), q.z);
            }
        }
    const vec3 head = spine(0.02f) - vec3(10.0f, 0.5f, 0.0f); // skull and the two jaw bones
    b.blob(head, vec3(9.0f, 3.0f, 6.0f), bone, 0.2f, 0.3f, rng.next(), true, 0.1f, dark, 0.2f);
    for (const float s : {-1.0f, 1.0f}) line(b, head + vec3(4, -2, s * 4), head - vec3(16.0f, 2.0f, -s * 7.0f), bone);
    for (int z = -ext; z <= ext; ++z) // bacterial mat around the bones
        for (int x = -ext; x <= ext; ++x)
            if (b.get({x, 0, z}) == AIR && std::abs(z) < 12 && std::abs(x) < L * 0.55f && hashToFloat(hash2(x, z, 0xBAC8)) < 0.12f)
                b.set({x, 0, z}, mat);
    return b.build();
}

// Glowing jellies (Leuchtquallen): bells and trailing tentacles hovering 1–6 m above the bed, softly luminous.
VoxelModel glowJellies(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bell = c.mat("material", "jelly_bell"), tent = c.mat("tentacle", "glow_blue");
    const float spread = c.lenRange("radius", 6.0f, 18.0f);
    const int ext = static_cast<int>(spread) + 6;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 72, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 5); i > 0; --i) {
        const vec3 p(rng.range(-spread, spread), rng.range(12.0f, 60.0f), rng.range(-spread, spread));
        const float r = rng.range(1.5f, 3.5f);
        b.field(p - vec3(r + 1), p + vec3(r + 1), [&](vec3 q) -> MaterialId {
            const vec3 d = q - p;
            if (d.y < 0.0f) return AIR;
            const float e = glm::length(vec3(d.x / r, d.y / (r * 0.8f), d.z / r));
            return e <= 1.0f && e > 0.55f ? bell : AIR; // hollow bell
        });
        for (int k = rng.rangeInt(3, 6); k > 0; --k) {
            const float a = rng.range(0.0f, 2.0f * PI);
            vec3 q = p + vec3(std::cos(a) * r * 0.7f, 0.0f, std::sin(a) * r * 0.7f);
            for (int s = static_cast<int>(rng.range(6.0f, 14.0f)); s > 0; --s) {
                b.setIfAir(fl(q), tent);
                q += vec3(rng.range(-0.4f, 0.4f), -1.0f, rng.range(-0.4f, 0.4f));
                if (q.y < 1.0f) break;
            }
        }
    }
    return b.build();
}

// Giant isopods (Riesenasseln): pale segmented shells crawling on the mud, a pair of faintly glowing red eyes.
VoxelModel giantIsopods(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId shell = c.mat("material", "isopod_shell"), dark = c.mat("materialAlt", "isopod_dark"), eye = c.mat("eye", "eye_glow");
    const float spread = c.lenRange("radius", 3.0f, 9.0f);
    const int ext = static_cast<int>(spread) + 8;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 6, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        const float a = rng.range(0.0f, 2.0f * PI), L = rng.range(4.0f, 7.0f), W = L * 0.45f;
        const vec2 f(std::cos(a), std::sin(a)), sd(-f.y, f.x);
        b.field(p - vec3(L + 1, 0, L + 1), p + vec3(L + 1, W * 0.6f + 1, L + 1), [&](vec3 q) -> MaterialId {
            const vec2 d(q.x - p.x, q.z - p.z);
            const float u = glm::dot(d, f) / L, v = glm::dot(d, sd) / W; // along, across
            const float e = u * u + v * v;
            if (e > 1.0f || q.y > (1.0f - e) * W * 0.6f + 0.5f) return AIR;
            const bool ridge = static_cast<int>(std::floor((u + 1.0f) * 6.0f)) % 2 == 0; // segments
            return ridge ? shell : dark;
        });
        const vec2 head = vec2(p.x, p.z) + f * (L * 0.85f);
        for (const float s2 : {-1.0f, 1.0f}) {
            const vec2 e2 = head + sd * (W * 0.35f * s2);
            b.set({static_cast<int>(std::floor(e2.x)), 1, static_cast<int>(std::floor(e2.y))}, eye);
        }
        for (int k = 0; k < 7; ++k) // short legs along both sides
            for (const float s2 : {-1.0f, 1.0f}) {
                const vec2 o = vec2(p.x, p.z) + f * (L * (k / 3.5f - 0.85f)) + sd * (W * 1.05f * s2);
                b.setIfAir({static_cast<int>(std::floor(o.x)), 0, static_cast<int>(std::floor(o.y))}, dark);
            }
    }
    return b.build();
}

// Sea spiders (Asselspinnen): a tiny body on eight long, thin, jointed legs that stand high over the mud.
VoxelModel seaSpiders(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "sea_spider");
    const float spread = c.lenRange("radius", 3.0f, 10.0f);
    const int ext = static_cast<int>(spread) + 10;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 10, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 2); i > 0; --i) {
        const vec3 body(rng.range(-spread, spread), rng.range(3.0f, 5.0f), rng.range(-spread, spread));
        const float span = rng.range(5.0f, 8.0f), a0 = rng.range(0.0f, PI);
        line(b, body - vec3(1, 0, 0), body + vec3(1, 0, 0), m);
        for (int k = 0; k < 8; ++k) {
            const float a = a0 + k * PI / 4.0f + rng.range(-0.15f, 0.15f);
            const vec3 out(std::cos(a), 0.0f, std::sin(a));
            const vec3 knee = body + out * span * 0.55f + vec3(0, rng.range(1.5f, 3.0f), 0);
            const vec3 foot = body + out * span + vec3(0, -body.y, 0);
            line(b, body, knee, m);
            line(b, knee, foot, m);
        }
    }
    return b.build();
}

// Tripod fish (Dreifußfische): dark slender fish standing motionless on three long fin rays, facing the current.
VoxelModel tripodFish(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId body = c.mat("material", "tripod_fish"), fin = c.mat("fin", "tripod_fin");
    const float spread = c.lenRange("radius", 3.0f, 12.0f);
    const int ext = static_cast<int>(spread) + 8;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 10, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const vec3 p(rng.range(-spread, spread), rng.range(4.0f, 6.0f), rng.range(-spread, spread));
        const float a = rng.range(-0.3f, 0.3f); // all face roughly the same way (+x, the current)
        const vec3 f(std::cos(a), 0.0f, std::sin(a)), sd(-f.z, 0.0f, f.x);
        const float L = rng.range(3.0f, 4.5f);
        for (float t = -L; t <= L; t += 0.5f) { // body: thick at the head, thinning into a long tail
            const float r = t > 0.0f ? 0.9f * (1.0f - t / L * 0.4f) : 0.9f * (1.0f + t / L);
            b.blob(p + f * t, vec3(std::max(r, 0.4f)), body, 0.0f, 0.0f, 0, true);
        }
        for (const vec3 off : {sd * 0.6f, -sd * 0.6f}) line(b, p - f * 0.5f + off, vec3(p.x, 0.0f, p.z) - f * 1.5f + off * 2.0f, fin); // pelvic rays
        line(b, p - f * L * 0.9f, vec3(p.x, 0.0f, p.z) - f * (L + 1.5f), fin); // tail ray
        line(b, p + f * L * 0.6f, p + f * L * 0.6f + vec3(0, 3.0f, 0) + f * 1.0f, fin); // feelers up
    }
    return b.build();
}

// Brittle stars (Schlangensterne, D-U12): carpets of small discs with five thin, wavy arms, packed on polar mud.
VoxelModel brittleStars(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId a = c.mat("material", "brittle_star"), b2 = c.mat("materialAlt", "brittle_star_alt");
    const float spread = c.lenRange("radius", 5.0f, 9.0f);
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 2, ext + 1}, c.scale);
    for (int i = static_cast<int>(spread * spread * 0.25f); i > 0; --i) {
        const vec2 p(rng.range(-spread, spread), rng.range(-spread, spread));
        if (glm::length(p) > spread) continue;
        const MaterialId m = rng.chance(0.3f) ? b2 : a;
        b.setIfAir({static_cast<int>(std::floor(p.x)), 0, static_cast<int>(std::floor(p.y))}, m);
        const float a0 = rng.range(0.0f, 2.0f * PI);
        for (int k = 0; k < 5; ++k) {
            const float ang = a0 + k * 2.0f * PI / 5.0f, curl = rng.range(-0.4f, 0.4f);
            vec2 q = p;
            for (int s = 0; s < 3; ++s) {
                q += vec2(std::cos(ang + curl * s), std::sin(ang + curl * s)) * 0.9f;
                b.setIfAir({static_cast<int>(std::floor(q.x)), 0, static_cast<int>(std::floor(q.y))}, m);
            }
        }
    }
    return b.build();
}

// Above the water the ice is white with a few blue veins (D-W47): seen from afar, coarse voxels take the color of the mass.
void whiten(ModelBuilder& b, vec3 lo, vec3 hi, MaterialId ice, MaterialId deep, u64 seed) {
    b.edit(lo, hi, [&](vec3 q, MaterialId m) -> MaterialId {
        if (m == AIR) return m;
        return std::abs(valueNoise3(vec3(q.x, q.y * 2.2f + q.x * 0.6f, q.z) / 26.0f, seed)) < 0.045f ? deep : ice;
    });
}

// Grounded iceberg (gestrandeter Eisberg, D-U12): a blocky mass of old blue ice sitting on the bed in shallow polar
// water and rising above the surface (placed with "emerge"), its foot undercut and fluted by the water.
VoxelModel groundedIceberg(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId ice = c.mat("material", "ice"), deep = c.mat("materialAlt", "ice_deep"), snowTop = c.mat("top", "firn");
    const float r = c.lenRange("radius", 45.0f, 65.0f), h = c.lenRange("height", 150.0f, 200.0f);
    const int ext = static_cast<int>(r * 1.3f) + 6;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(h * 1.2f) + 6, ext + 1}, c.scale);
    // A pile of noisy ice lumps: wide in the middle, narrower at the foot (undercut by the water), uneven at the top.
    for (int i = rng.rangeInt(6, 10); i > 0; --i) {
        const float t = rng.range(0.1f, 0.85f);
        const float rr = r * rng.range(0.45f, 0.8f) * (1.0f - 0.5f * std::abs(t - 0.5f));
        const vec3 ctr(rng.range(-0.35f, 0.35f) * r, t * h, rng.range(-0.35f, 0.35f) * r);
        b.blob(ctr, vec3(rr, rng.range(0.25f, 0.45f) * h, rr * rng.range(0.7f, 1.1f)), rng.chance(0.35f) ? deep : ice, 0.3f, 0.06f,
               rng.next(), false, 0.0f, deep, 0.05f, -2.0f);
    }
    // Flat, snowy table on part of the top; the tallest lumps stay as pinnacles.
    const float table = h * rng.range(0.8f, 0.95f);
    b.edit(vec3(-ext, table, -ext), vec3(ext, h * 1.2f + 4.0f, ext), [&](vec3 q, MaterialId m) -> MaterialId {
        if (m == AIR) return m;
        return (q.x + q.z * 0.5f) > 0.0f ? AIR : m;
    });
    whiten(b, vec3(-ext, h * 0.4f, -ext), vec3(ext, h * 1.2f + 4.0f, ext), ice, deep, rng.next());
    for (int z = -ext; z <= ext; ++z) // snow crust on every top face
        for (int x = -ext; x <= ext; ++x) {
            int y = static_cast<int>(h * 1.2f) + 4;
            while (y > 0 && b.get({x, y, z}) == AIR) --y;
            for (int k = 0; k < 4 && y - k > h * 0.4f; ++k)
                if (b.get({x, y - k, z}) != AIR) b.set({x, y - k, z}, snowTop);
        }
    return b.build();
}

// Drift ice (Treibeis, D-U13), stamped on the water surface ("onWater": y = 0 is the surface voxel).
// Bergy bits (Eisbrocken, D-W47): lumps broken off glaciers and icebergs, a few together, a quarter to a third of each above the
// water. Flat floes are the business of the sea ice (world/SeaIce.hpp), which comes and goes with the seasons.
VoxelModel bergyBits(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId ice = c.mat("material", "glacier_ice"), deep = c.mat("materialAlt", "glacier_blue"), snow = c.mat("top", "firn");
    const float largest = c.lenRange("radius", 10.0f, 34.0f), spread = 10.0f * c.num("spread", 4.2f);
    const int ext = static_cast<int>(spread + largest * 1.2f) + 4, up = static_cast<int>(largest * 0.9f) + 6, down = static_cast<int>(largest * 1.6f) + 4;
    ModelBuilder b({-ext, -down, -ext}, {ext + 1, up, ext + 1}, c.scale);
    std::vector<vec3> placed; // xy: place, z: radius
    for (int i = rng.rangeInt(2, 6), tries = 30; i > 0 && tries > 0; --tries) {
        const float r = placed.empty() ? largest : largest * rng.range(0.12f, 0.5f);
        const vec2 p = placed.empty() ? vec2(rng.range(-0.3f, 0.3f), rng.range(-0.3f, 0.3f)) * spread : vec2(rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f)) * spread;
        if (std::any_of(placed.begin(), placed.end(), [&](const vec3& o) { return glm::length(p - vec2(o)) < 1.15f * (o.z + r) + 2.0f; })) continue;
        placed.emplace_back(p, r);
        --i;
        // Two or three lumps grown together, worn round by the water, then flat faces where it broke off.
        const float a = rng.range(0.0f, 2.0f * PI);
        const vec2 along(std::cos(a), std::sin(a));
        std::vector<vec3> cut;
        for (int k = rng.rangeInt(2, 4); k > 0; --k) {
            const float q = rng.range(0.0f, 2.0f * PI);
            cut.emplace_back(glm::normalize(vec3(std::cos(q), rng.range(0.25f, 1.1f), std::sin(q))));
        }
        const float tall = r * rng.range(0.5f, 0.95f), side = rng.range(0.55f, 0.85f), lump = rng.range(0.2f, 0.6f), face = r * rng.range(0.4f, 0.6f);
        const u64 seed = rng.next();
        b.field(vec3(p.x - r - 2, -down + 1, p.y - r - 2), vec3(p.x + r + 2, up - 1, p.y + r + 2), [&](vec3 q) -> MaterialId {
            const vec3 d(q.x - p.x, q.y + 0.42f * tall, q.z - p.y);
            const float u = d.x * along.x + d.z * along.y, v = -d.x * along.y + d.z * along.x;
            const auto body = [&](vec3 at, float size) { return glm::length(vec3((u - at.x) / (r * size), (d.y - at.y) / (tall * size * (d.y < at.y ? 1.35f : 1.0f)), (v - at.z) / (r * side * size))); };
            float e = std::min(body(vec3(0.0f), 0.8f), body(vec3(r * 0.42f, tall * (lump - 0.3f), r * 0.15f), 0.55f));
            const float n = 0.5f * valueNoise3(q / std::max(0.4f * r, 3.0f), seed);
            e += 0.35f * n;
            e += 0.11f * glm::smoothstep(5.0f, 0.0f, std::abs(q.y - 0.5f)); // the swell gnaws a notch at the waterline
            if (e > 1.0f) return AIR;
            for (const vec3& f : cut)
                if (glm::dot(d, f) > face) return AIR;
            return q.y < -1.0f ? (e < 0.8f ? deep : ice) : (std::abs(n) < 0.02f ? deep : ice);
        });
    }
    for (int z = -ext; z <= ext; ++z) // old snow on what faces up
        for (int x = -ext; x <= ext; ++x) {
            int y = up - 1;
            while (y > 0 && b.get({x, y, z}) == AIR) --y;
            for (int k = 0; k < 2 && y - k > 1; ++k)
                if (b.get({x, y - k, z}) != AIR) b.set({x, y - k, z}, snow);
        }
    return b.build();
}

// Drift iceberg (treibender Eisberg): a quarter above the surface (cliffs, a snowy table or pinnacles), the rest a
// broad keel of blue ice in the deep water below.
VoxelModel driftIceberg(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId ice = c.mat("material", "ice"), deep = c.mat("materialAlt", "ice_deep"), snowTop = c.mat("top", "firn");
    const float r = c.lenRange("radius", 40.0f, 65.0f), above = c.lenRange("above", 35.0f, 70.0f), keel = c.lenRange("keel", 100.0f, 170.0f);
    const int ext = static_cast<int>(r * 1.3f) + 6;
    ModelBuilder b({-ext, -static_cast<int>(keel) - 4, -ext}, {ext + 1, static_cast<int>(above * 1.3f) + 6, ext + 1}, c.scale);
    for (int i = rng.rangeInt(7, 11); i > 0; --i) {
        const bool up = i <= 3;
        const float y = up ? rng.range(0.1f, 0.6f) * above : -rng.range(0.15f, 0.75f) * keel;
        const float rr = r * (up ? rng.range(0.4f, 0.7f) : rng.range(0.55f, 0.9f)) * (up ? 1.0f : 1.0f - 0.4f * (-y / keel));
        const vec3 ctr(rng.range(-0.3f, 0.3f) * r, y, rng.range(-0.3f, 0.3f) * r);
        const vec3 rad(rr, up ? rng.range(0.5f, 0.9f) * above : rng.range(0.25f, 0.4f) * keel, rr * rng.range(0.7f, 1.1f));
        b.blob(ctr, rad, rng.chance(up ? 0.15f : 0.5f) ? deep : ice, 0.28f, 0.07f, rng.next(), false, 0.0f, deep, 0.05f, -2.0f);
    }
    // The broadest part sits at the waterline: one wide lump joining keel and top.
    b.blob(vec3(0.0f), vec3(r * 0.95f, above * 0.55f + keel * 0.12f, r * 0.85f), ice, 0.22f, 0.07f, rng.next(), false, 0.0f, deep, 0.05f, -2.0f);
    // Cut the top flat in places (tabular berg) and put snow on all upper faces above the water.
    const float table = above * rng.range(0.6f, 0.9f);
    b.edit(vec3(-ext, table, -ext), vec3(ext, above * 1.3f + 6.0f, ext), [&](vec3 q, MaterialId m) -> MaterialId {
        return m != AIR && (q.x - q.z * 0.4f) > r * 0.1f ? AIR : m;
    });
    whiten(b, vec3(-ext, 1.0f, -ext), vec3(ext, above * 1.3f + 6.0f, ext), ice, deep, rng.next());
    for (int z = -ext; z <= ext; ++z)
        for (int x = -ext; x <= ext; ++x) {
            int y = static_cast<int>(above * 1.3f) + 5;
            while (y > 0 && b.get({x, y, z}) == AIR) --y;
            for (int k = 0; k < 4 && y - k > 1; ++k)
                if (b.get({x, y - k, z}) != AIR) b.set({x, y - k, z}, snowTop);
        }
    return b.build();
}

using GenFn = VoxelModel (*)(Ctx&);
const std::unordered_map<std::string, GenFn>& registry() {
    static const std::unordered_map<std::string, GenFn> r = {
        {"uw_glass_sponges", glassSponges}, {"uw_sea_lilies", seaLilies},   {"uw_black_smoker", blackSmoker},
        {"uw_whale_fall", whaleFall},       {"uw_glow_jellies", glowJellies},   {"uw_giant_isopods", giantIsopods},
        {"uw_sea_spiders", seaSpiders},     {"uw_tripod_fish", tripodFish},     {"uw_brittle_stars", brittleStars},
        {"uw_grounded_iceberg", groundedIceberg}, {"uw_bergy_bits", bergyBits},     {"uw_drift_iceberg", driftIceberg},
    };
    return r;
}

} // namespace

bool generateDeep(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                  float voxelSize, VoxelModel& out) {
    auto it = registry().find(name);
    if (it == registry().end()) return false;
    Ctx ctx{rng, mats, params, 0.1f / voxelSize};
    out = it->second(ctx);
    return true;
}

} // namespace vox::generators
