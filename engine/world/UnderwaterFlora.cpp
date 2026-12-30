// Models of the aquatic flora and the small finds on lake and river beds (D-U4). Generators like those in
// Generators.cpp (design units of 0.1 m, y = 0 is the first water voxel above the bed), reached through
// generators::generate() for names starting with "uw_". Placement and data: Underwater.cpp, assets/underwater.json.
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
    // Length ranges: JSON in meters, result in design units.
    float lenRange(const char* key, float lo, float hi) const {
        if (params.contains(key)) return rng.range(params[key][0].get<float>(), params[key][1].get<float>()) * 10.0f;
        return rng.range(lo, hi);
    }
};

ivec3 fl(vec3 p) { return ivec3(glm::floor(p)); }

// Charophyte lawn (Armleuchteralgen): dense low tufts of jointed stems with whorls, grey-green and chalky.
VoxelModel chara(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "chara"), mAlt = c.mat("materialAlt", "chara_light");
    const float spread = c.lenRange("radius", 5.0f, 10.0f);
    const float hMax = c.lenRange("height", 1.5f, 4.0f);
    const int ext = static_cast<int>(spread) + 2;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hMax) + 3, ext + 1}, c.scale);
    for (int i = static_cast<int>(spread * spread * 0.9f); i > 0; --i) {
        const vec2 q(rng.range(-spread, spread), rng.range(-spread, spread));
        const float edge = 1.0f - glm::length(q) / (spread * 1.15f);
        if (edge <= 0.0f) continue;
        const int h = std::max(1, static_cast<int>(rng.range(0.4f, 1.0f) * hMax * (0.5f + 0.5f * edge)));
        const MaterialId mm = rng.chance(0.35f) ? mAlt : m;
        for (int y = 0; y < h; ++y) {
            const ivec3 p(static_cast<int>(std::floor(q.x)), y, static_cast<int>(std::floor(q.y)));
            b.setIfAir(p, mm);
            if (y % 2 == 1 && rng.chance(0.6f)) b.setIfAir(p + (rng.chance(0.5f) ? ivec3(1, 0, 0) : ivec3(0, 0, 1)), mm);
        }
    }
    return b.build();
}

// Water milfoil (Tausendblatt): a few long stems with feathery whorls, reddish growing tips near the top.
VoxelModel milfoil(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "milfoil"), mDark = c.mat("materialAlt", "milfoil_dark"), tip = c.mat("tip", "milfoil_tip");
    const float spread = c.lenRange("radius", 2.0f, 5.0f);
    const vec2 hr(c.lenRange("heightMin", 7.0f, 9.0f), c.lenRange("heightMax", 14.0f, 24.0f));
    const int ext = static_cast<int>(spread) + 6;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hr.y) + 3, ext + 1}, c.scale);
    for (int i = rng.rangeInt(3, 8); i > 0; --i) {
        vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        const int h = static_cast<int>(rng.range(hr.x, hr.y));
        vec2 lean(rng.range(-0.15f, 0.15f), rng.range(-0.15f, 0.15f));
        const MaterialId stem = rng.chance(0.4f) ? mDark : m;
        for (int y = 0; y < h; ++y) {
            lean += vec2(rng.range(-0.03f, 0.03f), rng.range(-0.03f, 0.03f));
            p += vec3(lean.x, 1.0f, lean.y);
            const ivec3 q = fl(p);
            const bool top = y >= h - 2;
            b.setIfAir(q, top ? tip : stem);
            if (y % 2 == 0 && y > 1) { // whorl: four feathery leaves, alternating axes
                const MaterialId leaf = top && rng.chance(0.5f) ? tip : stem;
                if (y % 4 == 0) for (const ivec3 o : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)}) b.setIfAir(q + o, leaf);
                else for (const ivec3 o : {ivec3(1, 0, 1), ivec3(-1, 0, -1), ivec3(1, 0, -1), ivec3(-1, 0, 1)}) if (rng.chance(0.7f)) b.setIfAir(q + o, leaf);
            }
        }
    }
    return b.build();
}

// Waterweed (Wasserpest): dense dark-green bushy cushions.
VoxelModel elodea(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "elodea"), mAlt = c.mat("materialAlt", "elodea_light");
    const float spread = c.lenRange("radius", 3.0f, 7.0f);
    const float hMax = c.lenRange("height", 3.0f, 8.0f);
    const int ext = static_cast<int>(spread + hMax) + 2;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hMax * 1.6f) + 3, ext + 1}, c.scale);
    for (int i = rng.rangeInt(2, 5); i > 0; --i) {
        const vec3 ctr(rng.range(-spread, spread) * 0.6f, 0.0f, rng.range(-spread, spread) * 0.6f);
        const vec3 r(rng.range(0.5f, 0.9f) * spread, rng.range(0.6f, 1.0f) * hMax, rng.range(0.5f, 0.9f) * spread);
        b.blob(ctr, r, m, 0.35f, 0.5f, rng.next(), true, 0.35f, mAlt, 0.6f, 0.0f);
    }
    return b.build();
}

// Hornwort (Hornkraut): loose dark stems with stiff forked side shoots, drifting in tangles.
VoxelModel hornwort(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "hornwort");
    const float spread = c.lenRange("radius", 3.0f, 6.0f);
    const float hMax = c.lenRange("height", 6.0f, 14.0f);
    const int ext = static_cast<int>(spread) + 6;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hMax) + 4, ext + 1}, c.scale);
    for (int i = rng.rangeInt(3, 7); i > 0; --i) {
        vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        const vec3 dir = glm::normalize(vec3(rng.range(-0.5f, 0.5f), 1.0f, rng.range(-0.5f, 0.5f)));
        const int h = static_cast<int>(rng.range(0.5f, 1.0f) * hMax);
        for (int y = 0; y < h; ++y) {
            p += dir;
            const ivec3 q = fl(p);
            b.setIfAir(q, m);
            if (rng.chance(0.45f)) { // forked shoot pointing up and out
                const ivec3 o(rng.rangeInt(-1, 1), 1, rng.rangeInt(-1, 1));
                b.setIfAir(q + ivec3(o.x, 0, o.z), m);
                if (rng.chance(0.5f)) b.setIfAir(q + o + ivec3(o.x, 0, o.z), m);
            }
        }
    }
    return b.build();
}

// Perfoliate pondweed (Durchwachsenes Laichkraut): tall stems with broad clasping leaves, olive to bronze.
VoxelModel broadPondweed(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "pondweed_broad"), mAlt = c.mat("materialAlt", "pondweed_broad_dark");
    const float spread = c.lenRange("radius", 2.0f, 5.0f);
    const vec2 hr(c.lenRange("heightMin", 6.0f, 9.0f), c.lenRange("heightMax", 12.0f, 26.0f));
    const int ext = static_cast<int>(spread) + 5;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hr.y) + 3, ext + 1}, c.scale);
    for (int i = rng.rangeInt(3, 7); i > 0; --i) {
        vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        const int h = static_cast<int>(rng.range(hr.x, hr.y));
        const vec2 lean(rng.range(-0.12f, 0.12f), rng.range(-0.12f, 0.12f));
        const MaterialId mm = rng.chance(0.4f) ? mAlt : m;
        for (int y = 0; y < h; ++y) {
            p += vec3(lean.x, 1.0f, lean.y);
            const ivec3 q = fl(p);
            b.setIfAir(q, mm);
            if (y > 2 && y % 3 == 0) { // broad leaf: a small plate on alternating sides, tilted up
                const ivec3 s = (y / 3) % 2 ? ivec3(1, 0, 0) : ivec3(-1, 0, 0);
                const ivec3 t = (y / 3) % 4 < 2 ? ivec3(0, 0, 1) : ivec3(0, 0, -1);
                b.setIfAir(q + s, mm), b.setIfAir(q + s * 2 + ivec3(0, 1, 0), mm), b.setIfAir(q + s + t, mm), b.setIfAir(q + s - t, mm);
            }
        }
    }
    return b.build();
}

// Quillwort (Brachsenkraut): lawns of small stiff rosettes in clear, sandy lakes.
VoxelModel quillwort(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "quillwort"), mAlt = c.mat("materialAlt", "chara");
    const float spread = c.lenRange("radius", 5.0f, 9.0f);
    const int ext = static_cast<int>(spread) + 2;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 4, ext + 1}, c.scale);
    for (int i = static_cast<int>(spread * spread * 0.25f); i > 0; --i) {
        const ivec3 p(static_cast<int>(std::floor(rng.range(-spread, spread))), 0, static_cast<int>(std::floor(rng.range(-spread, spread))));
        const MaterialId mm = rng.chance(0.2f) ? mAlt : m;
        b.setIfAir(p, mm);
        b.setIfAir(p + ivec3(0, 1, 0), mm);
        for (const ivec3 o : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
            if (rng.chance(0.75f)) b.setIfAir(p + o, mm);
    }
    return b.build();
}

// Water crowfoot streamers (flutender Hahnenfuß): long bright-green tresses trailing downstream (+x), a few white
// flowers held up at the ends. Placed along the flow (Underwater.cpp).
VoxelModel streamer(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "streamer"), mDark = c.mat("materialAlt", "streamer_dark");
    const MaterialId petal = c.mat("flower", "flower_white"), center = c.mat("center", "flower_center");
    const float len = c.lenRange("length", 10.0f, 28.0f);
    const float width = c.lenRange("width", 2.0f, 5.0f);
    const float rise = c.lenRange("rise", 1.5f, 5.0f);
    const float flowers = c.num("flowers", 0.5f);
    const int ext = static_cast<int>(len) + 3;
    ModelBuilder b({-4, -1, -ext / 2 - 3}, {ext + 2, static_cast<int>(rise) + 5, ext / 2 + 4}, c.scale);
    for (int i = rng.rangeInt(4, 10); i > 0; --i) {
        const float z0 = rng.range(-width, width);
        const float l = rng.range(0.6f, 1.0f) * len;
        const float phase = rng.range(0.0f, 2.0f * PI), wav = rng.range(0.25f, 0.5f);
        const MaterialId mm = rng.chance(0.4f) ? mDark : m;
        ivec3 last(0);
        for (float x = 0.0f; x < l; x += 0.7f) {
            const float t = x / l;
            const vec3 p(x, rise * std::sqrt(t) + 0.3f, z0 + std::sin(phase + x * wav) * (0.5f + 1.5f * t));
            last = fl(p);
            b.setIfAir(last, mm);
            if (rng.chance(0.3f)) b.setIfAir(last + ivec3(0, 0, rng.chance(0.5f) ? 1 : -1), mm);
        }
        if (rng.chance(flowers)) {
            b.setIfAir(last + ivec3(0, 1, 0), center);
            for (const ivec3 o : {ivec3(1, 1, 0), ivec3(-1, 1, 0), ivec3(0, 1, 1), ivec3(0, 1, -1)}) b.setIfAir(last + o, petal);
        }
    }
    return b.build();
}

// Water soldier (Krebsschere): rosettes of stiff serrated leaves, floating with their tips just above the surface.
// Anchored at the water surface (onWater): y = 0 is the first voxel above the water.
VoxelModel waterSoldier(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "water_soldier"), mDark = c.mat("materialAlt", "pondweed_dark");
    const float spread = c.lenRange("radius", 4.0f, 9.0f);
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, 4, ext + 1}, c.scale);
    for (int i = rng.rangeInt(2, 6); i > 0; --i) {
        const vec3 ctr(rng.range(-spread, spread), -2.0f, rng.range(-spread, spread));
        const int leaves = rng.rangeInt(7, 12);
        const float a0 = rng.range(0.0f, 2.0f * PI);
        for (int k = 0; k < leaves; ++k) {
            const float a = a0 + k * 2.0f * PI / leaves;
            const vec3 dir(std::cos(a) * 0.6f, 1.0f, std::sin(a) * 0.6f);
            vec3 p = ctr;
            const int l = rng.rangeInt(3, 5);
            for (int s = 0; s < l; ++s) {
                p += dir * 0.9f;
                b.setIfAir(fl(p), s < 2 ? mDark : m);
            }
        }
    }
    return b.build();
}

// Mussels (Teich- und Flussmuscheln) half buried in the bed, some gaping, a few empty pale shells.
VoxelModel mussels(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "mussel"), pale = c.mat("materialAlt", "mussel_light");
    const float spread = c.lenRange("radius", 3.0f, 8.0f);
    const int ext = static_cast<int>(spread) + 2;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 3, ext + 1}, c.scale);
    for (int i = rng.rangeInt(4, 14); i > 0; --i) {
        const ivec3 p(static_cast<int>(std::floor(rng.range(-spread, spread))), 0, static_cast<int>(std::floor(rng.range(-spread, spread))));
        const bool empty = rng.chance(0.2f);
        const ivec3 along = rng.chance(0.5f) ? ivec3(1, 0, 0) : ivec3(0, 0, 1);
        const MaterialId mm = empty ? pale : m;
        b.set(p, mm), b.set(p + along, mm);
        if (!empty && rng.chance(0.5f)) b.set(p + ivec3(0, 1, 0), mm);
    }
    return b.build();
}

// Sunken log: a waterlogged trunk lying half in the mud, dark wood under a coat of algae, broken branch stubs.
VoxelModel sunkenLog(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("material", "wood_sunken"), algae = c.mat("coat", "algae_coat");
    const float len = c.lenRange("length", 15.0f, 45.0f);
    const float r = c.lenRange("radius", 1.2f, 3.0f);
    const int ext = static_cast<int>(len * 0.5f + r) + 4;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, static_cast<int>(r * 2.0f) + 6, ext + 1}, c.scale);
    const float a = rng.range(0.0f, PI);
    const vec3 d(std::cos(a), 0.0f, std::sin(a));
    const vec3 p0 = -d * len * 0.5f + vec3(0, r * 0.4f, 0), p1 = d * len * 0.5f + vec3(0, r * 0.25f, 0);
    b.capsule(p0, p1, r, r * 0.7f, wood);
    for (int i = rng.rangeInt(1, 4); i > 0; --i) { // branch stubs
        const vec3 s = glm::mix(p0, p1, rng.range(0.2f, 0.9f));
        const vec3 o = glm::normalize(vec3(-d.z * (rng.chance(0.5f) ? 1.0f : -1.0f), rng.range(0.3f, 1.0f), d.x)) * rng.range(r + 2.0f, r + 8.0f);
        b.capsule(s, s + o, r * 0.35f, r * 0.2f, wood);
    }
    // Algae coat on the upper side.
    const ivec3 lo = b.minCorner(), hi = b.maxCorner();
    for (int z = lo.z; z < hi.z; ++z)
        for (int y = hi.y - 2; y >= lo.y; --y)
            for (int x = lo.x; x < hi.x; ++x)
                if (b.get({x, y, z}) == wood && b.get({x, y + 1, z}) == AIR && hashToFloat(hash3(x, y, z, 0xA1CA)) < 0.65f) b.set({x, y, z}, algae);
    return b.build();
}

// Tangle of sunken branches (Astverhau).
VoxelModel branches(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("material", "wood_sunken"), alt = c.mat("materialAlt", "deadwood");
    const float spread = c.lenRange("radius", 6.0f, 12.0f);
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, 8, ext + 1}, c.scale);
    for (int i = rng.rangeInt(4, 9); i > 0; --i) {
        const vec3 a(rng.range(-spread, spread), rng.range(0.0f, 2.0f), rng.range(-spread, spread));
        const vec3 e(rng.range(-spread, spread), rng.range(0.0f, 4.0f), rng.range(-spread, spread));
        b.capsule(a, e, rng.range(0.5f, 1.0f), 0.4f, rng.chance(0.3f) ? alt : wood);
    }
    return b.build();
}

// River boulder with spring moss (Quellmoos) on top, its strands trailing downstream (+x).
VoxelModel mossBoulder(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("material", "stone"), moss = c.mat("moss", "fontinalis");
    const float r = c.lenRange("radius", 2.5f, 7.0f);
    const int ext = static_cast<int>(r * 1.6f) + 6;
    ModelBuilder b({-ext, -3, -ext}, {ext + 1, static_cast<int>(r * 1.6f) + 4, ext + 1}, c.scale);
    b.blob(vec3(0, r * 0.45f, 0), vec3(r * rng.range(1.0f, 1.4f), r * rng.range(0.6f, 0.9f), r * rng.range(0.8f, 1.2f)), stone, 0.25f, 0.35f,
           rng.next(), false);
    const ivec3 lo = b.minCorner(), hi = b.maxCorner();
    for (int z = lo.z; z < hi.z; ++z)
        for (int x = lo.x; x < hi.x; ++x)
            for (int y = hi.y - 1; y >= lo.y; --y) {
                if (b.get({x, y, z}) != stone) continue;
                if (b.get({x, y + 1, z}) == AIR && hashToFloat(hash3(x, y, z, 0xF0E7)) < 0.7f) {
                    b.set({x, y + 1, z}, moss);
                    for (int s = 1; s <= rng.rangeInt(0, 3); ++s) b.setIfAir({x + s, y + 1 - s / 2, z}, moss); // trailing strand
                }
                break;
            }
    return b.build();
}

// Nixenhaar (fantasy): pale, faintly glowing strands rising from deep clear lakes, brightest at the tips.
VoxelModel nixhair(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "nixhair"), glow = c.mat("glow", "nixhair_glow");
    const float spread = c.lenRange("radius", 2.0f, 5.0f);
    const float hMax = c.lenRange("height", 15.0f, 40.0f);
    const int ext = static_cast<int>(spread) + 8;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hMax) + 3, ext + 1}, c.scale);
    for (int i = rng.rangeInt(5, 12); i > 0; --i) {
        vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        const int h = static_cast<int>(rng.range(0.5f, 1.0f) * hMax);
        const float ph = rng.range(0.0f, 2.0f * PI), amp = rng.range(0.15f, 0.4f);
        for (int y = 0; y < h; ++y) {
            p += vec3(std::sin(ph + y * 0.25f) * amp, 1.0f, std::cos(ph + y * 0.21f) * amp);
            b.setIfAir(fl(p), y > h - 4 || (y % 9 == 4) ? glow : m);
        }
    }
    return b.build();
}

// Relics in the mud (fantasy finds): a rusted sword stuck point down, a sunken helmet or an old jug.
VoxelModel relic(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId rust = c.mat("metal", "iron_rust"), rustDark = c.mat("metalDark", "iron_rust_dark");
    const MaterialId grip = c.mat("grip", "wood_sunken"), clay = c.mat("clay", "pottery");
    const MaterialId algae = c.mat("coat", "algae_coat");
    ModelBuilder b({-6, -3, -6}, {7, 14, 7}, c.scale);
    const int kind = rng.rangeInt(0, 2);
    if (kind == 0) { // sword
        const int blade = rng.rangeInt(3, 5), lean = rng.chance(0.5f) ? 1 : -1;
        for (int y = -3; y < blade; ++y) b.set({y > 1 ? lean : 0, y, 0}, y % 3 == 0 ? rustDark : rust);
        const int g = blade;
        for (int x = -2; x <= 2; ++x) b.set({lean + x, g, 0}, rustDark);           // crossguard
        b.set({lean, g + 1, 0}, grip), b.set({lean, g + 2, 0}, grip);               // grip
        b.set({lean, g + 3, 0}, rust);                                              // pommel
        if (rng.chance(0.6f)) b.set({lean + 1, g, 0}, algae);
    } else if (kind == 1) { // helmet, half buried, tipped over
        b.blob(vec3(0, 0.5f, 0), vec3(2.2f, 2.0f, 2.2f), rust, 0.1f, 0.6f, rng.next(), false, 0.0f, rustDark, 0.8f, 0.0f);
        b.box({-1, 0, -1}, {1, 1, 1}, AIR);
        b.box({-1, -1, -1}, {1, -1, 1}, AIR);
        for (int x = -2; x <= 2; ++x) b.set({x, 0, -3}, rustDark); // nose guard and rim
    } else { // jug
        b.blob(vec3(0, 1.5f, 0), vec3(1.8f, 2.0f, 1.8f), clay, 0.05f, 0.5f, rng.next(), false);
        b.set({0, 4, 0}, clay), b.set({0, 3, 0}, AIR), b.set({0, 2, 0}, AIR);
        b.set({2, 2, 0}, clay), b.set({2, 3, 0}, clay);
        if (rng.chance(0.5f)) b.set({-1, 3, 0}, algae);
    }
    return b.build();
}

// Water lilies (Seerose, Teichrose): round floating pads with a clear notch, flowers as a cup of petals (white or pink)
// or a yellow ball on a short stalk, and long stalks down to the bed. Anchored at the water surface (onWater): y = 0 is
// the first voxel above the water, the pads lie in it, stalks run down through the water and stop where the stamp meets
// the bed (stamping never replaces solid ground).
VoxelModel waterLily(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId pad = c.mat("pad", "lily_pad"), padDark = c.mat("padAlt", "lily_pad_dark"), rim = c.mat("rim", "lily_pad_rim");
    const MaterialId petal = c.mat("petal", rng.chance(0.75f) ? "flower_white" : "flower_pink");
    const MaterialId petalIn = c.mat("petalInner", "lily_petal_inner"), center = c.mat("center", "flower_center");
    const MaterialId stalk = c.mat("stalk", "lily_stalk");
    const bool ball = c.num("ball", 0.0f) > 0.5f; // yellow pond lily: closed ball flowers
    const float spread = c.lenRange("radius", 5.0f, 11.0f);
    const int depth = static_cast<int>(c.lenRange("stalkDepth", 30.0f, 30.0f));
    const float flowers = c.num("flowers", 0.4f);
    const int ext = static_cast<int>(spread) + 6;
    ModelBuilder b({-ext, -depth - 1, -ext}, {ext + 1, 5, ext + 1}, c.scale);
    const vec2 root(rng.range(-1.5f, 1.5f), rng.range(-1.5f, 1.5f)); // rhizome below: all stalks lean towards it
    auto stalkDown = [&](vec2 top) {
        // A gently curving stalk from the pad down towards the rhizome.
        for (int y = -1; y >= -depth; --y) {
            const float t = static_cast<float>(-y) / depth;
            const vec2 p = glm::mix(top, root, std::sqrt(t)) + vec2(std::sin(y * 0.3f + top.x), std::cos(y * 0.27f + top.y)) * 0.2f;
            b.setIfAir(ivec3(static_cast<int>(std::floor(p.x)), y, static_cast<int>(std::floor(p.y))), stalk);
        }
    };
    for (int i = rng.rangeInt(4, 9); i > 0; --i) {
        const vec2 p(rng.range(-spread, spread), rng.range(-spread, spread));
        const float r = rng.range(1.3f, 2.6f);
        const float notch = rng.range(0, 2 * PI);
        const MaterialId m = rng.chance(0.35f) ? padDark : pad;
        const bool showRim = r > 2.0f && rng.chance(0.4f);
        b.field(vec3(p.x - r - 1, 0, p.y - r - 1), vec3(p.x + r + 1, 0.9f, p.y + r + 1), [&](vec3 q) -> MaterialId {
            const vec2 d = vec2(q.x, q.z) - p;
            const float l = glm::length(d);
            if (l > r) return AIR;
            float a = std::atan2(d.y, d.x) - notch;
            a = std::atan2(std::sin(a), std::cos(a));
            if (std::abs(a) < 0.45f && l > 0.35f) return AIR; // the notch, a clear wedge to the centre
            return showRim && l > r - 0.5f ? rim : m;      // some larger pads show a reddish rim
        }, true);
        stalkDown(p);
    }
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        if (!rng.chance(flowers)) continue;
        const ivec3 f(static_cast<int>(std::floor(rng.range(-spread, spread) * 0.7f)), 0, static_cast<int>(std::floor(rng.range(-spread, spread) * 0.7f)));
        stalkDown(vec2(f.x, f.z));
        if (ball) { // Teichrose: a yellow ball held a little above the water
            b.set(f, stalk), b.set(f + ivec3(0, 1, 0), petal), b.set(f + ivec3(0, 2, 0), center);
            for (const ivec3 o : {ivec3(1, 1, 0), ivec3(-1, 1, 0), ivec3(0, 1, 1), ivec3(0, 1, -1)}) b.set(f + o, petal);
        } else { // Seerose: golden centre, an inner ring of upright petals, an outer star of spreading ones
            b.set(f, center), b.set(f + ivec3(0, 1, 0), center);
            for (const ivec3 o : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)}) {
                b.set(f + o, petal);
                b.set(f + o * 2, petal);
                b.set(f + o + ivec3(0, 1, 0), petalIn);
            }
            for (const ivec3 o : {ivec3(1, 0, 1), ivec3(-1, 0, 1), ivec3(1, 0, -1), ivec3(-1, 0, -1)}) {
                b.set(f + o, petal);
                b.set(f + o + ivec3(0, 1, 0), petal);
            }
        }
    }
    return b.build();
}


// ---------------------------------------------------------------------------------------------------------------------
// Sea (D-U5): cool coastal sea – seagrass, kelp, wrack, red algae, anemones, sponges, urchins and starfish, mussel beds,
// scallops, sea pens, and a rare giant oyster with a pearl.

// Seagrass meadow (Seegras): dense ribbons of single leaves, gently bent, in patches.
VoxelModel seagrass(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "seagrass_blade"), mAlt = c.mat("materialAlt", "seagrass_blade_dark");
    const float spread = c.lenRange("radius", 6.0f, 11.0f);
    const vec2 hr(c.lenRange("heightMin", 3.0f, 4.0f), c.lenRange("heightMax", 6.0f, 10.0f));
    // Optional "tip" (D-U27): a share of the leaves ("tipShare") ends in a faded, brownish tip (Posidonia).
    const bool tips = c.params.contains("tip");
    const MaterialId mTip = tips ? c.mat("tip", "reed_dry") : AIR;
    const float tipShare = c.num("tipShare", 0.5f), tipLength = c.num("tipLength", 0.25f);
    const int ext = static_cast<int>(spread) + 3;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hr.y) + 2, ext + 1}, c.scale);
    for (int i = static_cast<int>(spread * spread * 0.8f); i > 0; --i) {
        const vec2 q(rng.range(-spread, spread), rng.range(-spread, spread));
        if (glm::length(q) > spread * rng.range(0.8f, 1.1f)) continue;
        const int h = static_cast<int>(rng.range(hr.x, hr.y));
        const vec2 bend(rng.range(-0.18f, 0.18f), rng.range(-0.18f, 0.18f));
        const MaterialId mm = rng.chance(0.35f) ? mAlt : m;
        const int tipFrom = tips && rng.chance(tipShare) ? static_cast<int>(h * (1.0f - tipLength * rng.range(0.6f, 1.4f))) : h;
        for (int y = 0; y < h; ++y) {
            const float t = static_cast<float>(y) / h;
            b.setIfAir(ivec3(static_cast<int>(std::floor(q.x + bend.x * y * t)), y, static_cast<int>(std::floor(q.y + bend.y * y * t))), y >= tipFrom ? mTip : mm);
        }
    }
    return b.build();
}

// Kelp (Fingertang/Zuckertang, with "giant" a fantasy kelp forest): holdfast on the rock, a stipe, long blades that
// stream to one side; giant kelp has tall stipes with leaves and gas bladders all the way up.
VoxelModel kelp(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stipe = c.mat("stipe", "kelp_stipe"), blade = c.mat("material", "kelp"), bladeDark = c.mat("materialAlt", "kelp_dark");
    const MaterialId bladder = c.mat("bladder", "kelp_bladder"), hold = c.mat("holdfast", "kelp_stipe");
    const bool giant = c.num("giant", 0.0f) > 0.5f;
    const float spread = c.lenRange("radius", 2.0f, 5.0f);
    const vec2 hr(c.lenRange("heightMin", giant ? 50.0f : 6.0f, giant ? 60.0f : 8.0f), c.lenRange("heightMax", giant ? 90.0f : 12.0f, giant ? 140.0f : 25.0f));
    const int ext = static_cast<int>(spread) + (giant ? 10 : 14);
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hr.y) + 6, ext + 1}, c.scale);
    const vec2 drift = glm::normalize(vec2(rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f)) + vec2(0.01f));
    for (int i = rng.rangeInt(giant ? 2 : 3, giant ? 5 : 8); i > 0; --i) {
        vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        b.blob(p + vec3(0, 0.3f, 0), vec3(1.0f, 0.6f, 1.0f), hold, 0.3f, 0.8f, rng.next(), true);
        const int h = static_cast<int>(rng.range(hr.x, hr.y));
        const int stipeLen = giant ? h : static_cast<int>(h * rng.range(0.3f, 0.5f));
        vec2 lean = drift * rng.range(0.05f, 0.15f);
        for (int y = 0; y < stipeLen; ++y) {
            p += vec3(lean.x, 1.0f, lean.y);
            lean += vec2(rng.range(-0.02f, 0.02f), rng.range(-0.02f, 0.02f));
            b.setIfAir(fl(p), stipe);
            if (giant && y > 3 && y % 3 == 0) { // a leaf with its bladder every few decimeters
                const vec2 side = (y / 3) % 2 ? vec2(-drift.y, drift.x) : vec2(drift.y, -drift.x);
                b.setIfAir(fl(p + vec3(side.x, 0, side.y)), bladder);
                for (int k = 2; k <= 5; ++k) b.setIfAir(fl(p + vec3(side.x * 1.3f + drift.x * k, -0.3f * k, side.y * 1.3f + drift.y * k)), rng.chance(0.4f) ? bladeDark : blade);
            }
        }
        if (!giant) { // the blade: a ribbon two voxels wide streaming down-current from the top of the stipe
            const int len = h - stipeLen;
            const vec2 across(-drift.y, drift.x);
            const MaterialId mm = rng.chance(0.4f) ? bladeDark : blade;
            for (int k = 0; k < len; ++k) {
                const float t = static_cast<float>(k) / len;
                const vec3 q = p + vec3(drift.x * k * 0.45f, k * (0.85f - 0.35f * t), drift.y * k * 0.45f) + vec3(across.x, 0, across.y) * std::sin(k * 0.5f) * 0.6f;
                b.setIfAir(fl(q), mm);
                if (k < len - 2) b.setIfAir(fl(q + vec3(across.x, 0, across.y)), mm);
            }
        }
    }
    return b.build();
}

// Kelp forest (Tangwald, D-U22): a few tall stipes from one holdfast that rise from the bed to the surface; the upper
// part bends over and streams down-current as a floating canopy of blades and bladders. `height` (m) is chosen to
// match the depth the entry is placed in: taller kelp is cut at the surface, shorter kelp leaves its canopy below it.
VoxelModel kelpForest(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stipe = c.mat("stipe", "kelp_stipe"), blade = c.mat("material", "kelp"), bladeDark = c.mat("materialAlt", "kelp_dark");
    const MaterialId bladder = c.mat("bladder", "kelp_bladder"), hold = c.mat("holdfast", "kelp_stipe");
    const float hMax = c.params.contains("height") ? c.params["height"][1].get<float>() * 10.0f : 120.0f;
    const float spread = c.lenRange("radius", 6.0f, 14.0f);
    const float canopy = c.lenRange("canopy", 25.0f, 40.0f) + 0.15f * hMax; // length of the streaming top
    const int ext = 82; // 8 m: the "large" vegetation layer searches 9 m around a cell, wider models would widen it
    const auto inside = [&](vec3 q) { return q.x * q.x + q.z * q.z < 78.0f * 78.0f; };
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hMax) + 4, ext + 1}, c.scale);
    const vec2 drift = glm::normalize(vec2(rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f)) + vec2(0.01f));
    const vec2 across(-drift.y, drift.x);
    b.blob(vec3(0, 0.8f, 0), vec3(spread + 2.0f, 1.5f, spread + 2.0f), hold, 0.35f, 0.8f, rng.next(), true);
    for (int i = rng.rangeInt(8, 16); i > 0; --i) {
        vec3 p(rng.range(-spread, spread), 0.5f, rng.range(-spread, spread));
        const float h = c.lenRange("height", 60.0f, 120.0f);
        const float cl = std::min(canopy * rng.range(0.7f, 1.1f), h * 0.7f);
        const float bend = h - cl * 0.5f; // the stipe starts to lean over here
        vec2 lean = drift * rng.range(0.02f, 0.08f) + across * rng.range(-0.04f, 0.04f);
        const MaterialId bm = rng.chance(0.4f) ? bladeDark : blade;
        int k = 0;
        while (p.y < h && k < 600 && inside(p)) {
            const float over = std::clamp((p.y - bend) / std::max(1.0f, h - bend), 0.0f, 1.0f); // 0 upright, 1 lying
            const vec2 horiz = lean + drift * (over * 1.6f);
            p += vec3(horiz.x, 1.0f - 0.8f * over, horiz.y);
            lean += vec2(rng.range(-0.015f, 0.015f), rng.range(-0.015f, 0.015f));
            b.setIfAir(fl(p), stipe);
            if (++k % 3 == 0) { // a blade on a bladder, alternating sides; the canopy carries more and longer blades
                const float side = (k / 3) % 2 ? 1.0f : -1.0f;
                const vec3 a(across.x * side, 0.0f, across.y * side);
                b.setIfAir(fl(p + a), bladder);
                const int len = over > 0.0f ? rng.rangeInt(6, 11) : rng.rangeInt(3, 7);
                for (int t = 1; t <= len; ++t)
                    b.setIfAir(fl(p + a * (1.0f + 0.3f * t) + vec3(drift.x * t, -0.25f * t * (1.0f - over), drift.y * t)), bm);
            }
        }
        // The tip streams on flat under the surface.
        for (int t = 0; t < static_cast<int>(cl * 0.6f) && inside(p); ++t) {
            p += vec3(drift.x, 0.0f, drift.y) + vec3(across.x, 0, across.y) * std::sin(t * 0.4f) * 0.4f;
            b.setIfAir(fl(p), t % 4 == 0 ? bladder : bm);
            if (t % 2 == 0) b.setIfAir(fl(p + vec3(across.x, 0, across.y)), bm);
        }
    }
    return b.build();
}

// Bladderwrack (Blasentang): olive-brown bushy fronds on the rock near the surface, dotted with gas bladders.
VoxelModel wrack(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "wrack"), bl = c.mat("bladder", "wrack_bladder");
    const float spread = c.lenRange("radius", 3.0f, 7.0f);
    const int ext = static_cast<int>(spread) + 8;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 12, ext + 1}, c.scale);
    for (int i = rng.rangeInt(4, 10); i > 0; --i) {
        vec3 p(rng.range(-spread, spread), 0.0f, rng.range(-spread, spread));
        vec3 dir = glm::normalize(vec3(rng.range(-0.7f, 0.7f), 1.0f, rng.range(-0.7f, 0.7f)));
        const int len = rng.rangeInt(4, 9);
        for (int k = 0; k < len; ++k) {
            p += dir;
            b.setIfAir(fl(p), rng.chance(0.15f) ? bl : m);
            if (k % 3 == 2) { // dichotomous fork: the frond splits and bends outwards
                const vec3 o = glm::normalize(vec3(dir.z, 0.4f, -dir.x));
                b.setIfAir(fl(p + o), m), b.setIfAir(fl(p + o * 2.0f), rng.chance(0.3f) ? bl : m);
                dir = glm::normalize(dir + vec3(rng.range(-0.3f, 0.3f), 0.0f, rng.range(-0.3f, 0.3f)));
            }
        }
    }
    return b.build();
}

// Red algae (Rotalgen): small fan-shaped and bushy tufts, crimson to purple.
VoxelModel redAlgae(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "red_algae"), mAlt = c.mat("materialAlt", "red_algae_dark");
    const float spread = c.lenRange("radius", 3.0f, 7.0f);
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 7, ext + 1}, c.scale);
    for (int i = rng.rangeInt(4, 12); i > 0; --i) {
        const ivec3 p(static_cast<int>(std::floor(rng.range(-spread, spread))), 0, static_cast<int>(std::floor(rng.range(-spread, spread))));
        const MaterialId mm = rng.chance(0.4f) ? mAlt : m;
        const int h = rng.rangeInt(1, 4);
        const ivec3 fan = rng.chance(0.5f) ? ivec3(1, 0, 0) : ivec3(0, 0, 1);
        for (int y = 0; y < h; ++y) {
            b.setIfAir(p + ivec3(0, y, 0), mm);
            if (y > 0) for (int s = -y; s <= y; s += 2) if (rng.chance(0.7f)) b.setIfAir(p + ivec3(0, y, 0) + fan * s, mm);
        }
    }
    return b.build();
}

// Plumose anemones (Seenelken): a smooth column with a crown of fine white or orange tentacles; several together.
VoxelModel anemones(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId col = c.mat("column", "anemone_column");
    const MaterialId crowns[3] = {c.mat("a", "anemone_white"), c.mat("b", "anemone_orange"), c.mat("c", "anemone_white")};
    const float spread = c.lenRange("radius", 2.0f, 6.0f);
    const int ext = static_cast<int>(spread) + 3;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 9, ext + 1}, c.scale);
    const MaterialId crown = crowns[rng.next() % 3];
    for (int i = rng.rangeInt(2, 7); i > 0; --i) {
        const ivec3 p(static_cast<int>(std::floor(rng.range(-spread, spread))), 0, static_cast<int>(std::floor(rng.range(-spread, spread))));
        const int h = rng.rangeInt(1, 4);
        for (int y = 0; y < h; ++y) b.setIfAir(p + ivec3(0, y, 0), col);
        const ivec3 t = p + ivec3(0, h, 0);
        b.setIfAir(t, crown), b.setIfAir(t + ivec3(0, 1, 0), crown);
        for (const ivec3 o : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)}) b.setIfAir(t + o, crown);
    }
    return b.build();
}

// Sponges (Schwämme): lumpy yellow and orange cushions and short chimneys.
VoxelModel sponges(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId a = c.mat("a", "sponge_yellow"), bmat = c.mat("b", "sponge_orange");
    const float spread = c.lenRange("radius", 2.0f, 6.0f);
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 8, ext + 1}, c.scale);
    for (int i = rng.rangeInt(1, 4); i > 0; --i) {
        const vec3 p(rng.range(-spread, spread), 0.6f, rng.range(-spread, spread));
        const MaterialId m = rng.chance(0.5f) ? a : bmat;
        if (rng.chance(0.6f)) b.blob(p, vec3(rng.range(1.2f, 2.6f), rng.range(0.8f, 1.6f), rng.range(1.2f, 2.6f)), m, 0.35f, 0.9f, rng.next(), true);
        else { // chimney with an opening on top
            const int h = rng.rangeInt(2, 5);
            const ivec3 q = fl(p);
            for (int y = 0; y < h; ++y)
                for (const ivec3 o : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)}) b.setIfAir(q + ivec3(0, y, 0) + o, m);
        }
    }
    return b.build();
}

// Sea urchins and starfish (Seeigel, Seesterne): dark spiny balls and five-armed stars, orange or purple.
VoxelModel urchinsStars(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId urchin = c.mat("urchin", "urchin"), spine = c.mat("spine", "urchin_spine");
    const MaterialId stars[2] = {c.mat("starA", "starfish_orange"), c.mat("starB", "starfish_purple")};
    const float spread = c.lenRange("radius", 3.0f, 9.0f);
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 4, ext + 1}, c.scale);
    for (int i = rng.rangeInt(2, 8); i > 0; --i) {
        const ivec3 p(static_cast<int>(std::floor(rng.range(-spread, spread))), 0, static_cast<int>(std::floor(rng.range(-spread, spread))));
        if (rng.chance(0.55f)) {
            b.setIfAir(p, urchin);
            for (const ivec3 o : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1), ivec3(0, 1, 0)}) b.setIfAir(p + o, spine);
        } else {
            const MaterialId s = stars[rng.next() % 2];
            b.setIfAir(p, s);
            const float a0 = rng.range(0.0f, 2.0f * PI);
            for (int k = 0; k < 5; ++k) {
                const float a = a0 + k * 2.0f * PI / 5.0f;
                b.setIfAir(p + ivec3(static_cast<int>(std::lround(std::cos(a) * 1.4f)), 0, static_cast<int>(std::lround(std::sin(a) * 1.4f))), s);
            }
        }
    }
    return b.build();
}

// Blue mussel bed (Miesmuschelbank): a dense, bumpy carpet of blue-black shells with a few pale empty ones.
VoxelModel musselBed(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "mussel_blue"), alt = c.mat("materialAlt", "mussel"), pale = c.mat("pale", "mussel_light");
    const float spread = c.lenRange("radius", 6.0f, 12.0f);
    const int ext = static_cast<int>(spread) + 2;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 4, ext + 1}, c.scale);
    const u64 seed = rng.next();
    b.field(vec3(-spread, 0, -spread), vec3(spread, 3, spread), [&](vec3 q) -> MaterialId {
        const float r = glm::length(vec2(q.x, q.z)) / spread;
        const float n = valueNoise3(q * 0.45f, seed);
        const float top = 1.0f + 1.6f * (1.0f - r) + 1.2f * n;
        if (r > 1.0f || q.y > top) return AIR;
        const float h = hashToFloat(hash3(static_cast<i64>(std::floor(q.x)), static_cast<i64>(std::floor(q.y)), static_cast<i64>(std::floor(q.z)), seed));
        return h < 0.06f ? pale : h < 0.4f ? alt : m;
    }, true);
    return b.build();
}

// Scallops and cockles (Kammmuscheln, Herzmuscheln) on sand, some open.
VoxelModel scallops(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId kinds[3] = {c.mat("a", "scallop"), c.mat("b", "shell_white"), c.mat("c", "shell_pink")};
    const float spread = c.lenRange("radius", 4.0f, 10.0f);
    const int ext = static_cast<int>(spread) + 3;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 3, ext + 1}, c.scale);
    for (int i = rng.rangeInt(3, 10); i > 0; --i) {
        const ivec3 p(static_cast<int>(std::floor(rng.range(-spread, spread))), 0, static_cast<int>(std::floor(rng.range(-spread, spread))));
        const MaterialId m = kinds[rng.next() % 3];
        b.set(p, m), b.set(p + ivec3(1, 0, 0), m);
        if (rng.chance(0.4f)) b.set(p + ivec3(0, 1, 0), m); // open, the upper valve standing up
    }
    return b.build();
}

// Shell drift (Schillstreu, D-U37): a patch of empty shells that the current swept together on the floor and banks of the
// channels. White and grey fragments everywhere, and between them what gives the colour: cockle valves (cream, ochre,
// brown), whelk shells (ochre with a pale salmon mouth, the spire on top), razor shells (olive lines along the current),
// pink tellins, blue-black mussel halves and now and then a pale yellow clump of whelk eggs.
VoxelModel shellDrift(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId white = c.mat("white", "shell_white"), grey = c.mat("grey", "shell_gravel");
    const MaterialId cockles[3] = {c.mat("cockle", "cockle"), c.mat("cockleAlt", "cockle_ochre"), c.mat("cockleDark", "cockle_brown")};
    const MaterialId whelk = c.mat("whelk", "whelk"), mouth = c.mat("whelkMouth", "whelk_mouth"), razor = c.mat("razor", "razor_shell");
    const MaterialId tellin = c.mat("tellin", "shell_pink"), mussel = c.mat("mussel", "mussel_blue"), eggs = c.mat("eggs", "whelk_eggs");
    const float spread = c.lenRange("radius", 8.0f, 22.0f);
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 4, ext + 1}, c.scale);
    const u64 seed = rng.next();
    // Litter: denser towards the middle, in streaks along x (swept by the current; the stamp turns them in 90-degree steps).
    for (int z = -ext; z <= ext; ++z)
        for (int x = -ext; x <= ext; ++x) {
            const float r = glm::length(vec2(static_cast<float>(x), static_cast<float>(z) * 1.6f)) / spread;
            if (r > 1.0f) continue;
            const float streak = 0.5f + 0.5f * valueNoise3(vec3(x * 0.12f, 0.0f, z * 0.7f), seed);
            const float h = hashToFloat(hash3(x, 0, z, seed));
            if (h < (1.0f - r) * (0.25f + 0.45f * streak)) b.setIfAir(ivec3(x, 0, z), h < 0.12f ? grey : white);
        }
    auto spot = [&](float s) {
        for (int k = 0; k < 6; ++k) {
            const vec2 q(rng.range(-s, s), rng.range(-s, s) * 0.65f);
            if (glm::length(q) <= s) return ivec3(static_cast<int>(std::floor(q.x)), 0, static_cast<int>(std::floor(q.y)));
        }
        return ivec3(0);
    };
    const float n = spread * spread / 100.0f; // pieces scale with the area
    for (int i = static_cast<int>(rng.range(5.0f, 9.0f) * n); i > 0; --i) { // cockle valves, some upturned in pairs
        const ivec3 p = spot(spread);
        const MaterialId m = cockles[rng.chance(0.5f) ? 0 : rng.chance(0.6f) ? 1 : 2];
        b.set(p, m);
        if (rng.chance(0.35f)) b.set(p + ivec3(rng.chance(0.5f) ? 1 : 0, 0, 1), m);
    }
    for (int i = static_cast<int>(rng.range(1.0f, 3.0f) * n); i > 0; --i) { // whelks: body along the flow, mouth at one end
        const ivec3 p = spot(spread * 0.9f);
        const int dir = rng.chance(0.5f) ? 1 : -1;
        b.set(p, whelk), b.set(p + ivec3(dir, 0, 0), whelk), b.set(p + ivec3(-dir, 0, 0), mouth);
        if (rng.chance(0.6f)) b.set(p + ivec3(dir, 1, 0), whelk); // the spire stands up
    }
    for (int i = static_cast<int>(rng.range(1.0f, 4.0f) * n); i > 0; --i) { // razor shells: thin lines along the current
        const ivec3 p = spot(spread);
        const int len = rng.rangeInt(3, 5), dz = rng.chance(0.25f) ? 1 : 0;
        for (int k = 0; k < len; ++k) b.set(p + ivec3(k, 0, dz * (k / 2)), razor);
    }
    for (int i = static_cast<int>(rng.range(2.0f, 5.0f) * n); i > 0; --i) b.set(spot(spread), tellin);
    for (int i = static_cast<int>(rng.range(1.0f, 4.0f) * n); i > 0; --i) b.set(spot(spread), mussel);
    if (rng.chance(c.num("eggChance", 0.35f))) { // a clump of whelk eggs: pale yellow capsules heaped up
        const ivec3 p = spot(spread * 0.6f);
        const int r = rng.rangeInt(1, 2);
        for (int y = 0; y <= r; ++y)
            for (int z = -r; z <= r; ++z)
                for (int x = -r; x <= r; ++x)
                    if (x * x + z * z + y * y * 2 <= r * r + 1 && rng.chance(0.85f)) b.set(p + ivec3(x, y, z), eggs);
    }
    return b.build();
}

// Sea pens (Seefedern): pale feathery stalks standing in the mud of deeper water.
VoxelModel seapens(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "seapen"), tip = c.mat("tip", "seapen_tip");
    const float spread = c.lenRange("radius", 4.0f, 10.0f);
    const int ext = static_cast<int>(spread) + 3;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 8, ext + 1}, c.scale);
    for (int i = rng.rangeInt(3, 9); i > 0; --i) {
        const ivec3 p(static_cast<int>(std::floor(rng.range(-spread, spread))), 0, static_cast<int>(std::floor(rng.range(-spread, spread))));
        const int h = rng.rangeInt(3, 6);
        for (int y = 0; y < h; ++y) {
            b.setIfAir(p + ivec3(0, y, 0), y >= h - 1 ? tip : m);
            if (y > 0 && y < h - 1) b.setIfAir(p + ivec3(0, y, 0) + (y % 2 ? ivec3(1, 0, 0) : ivec3(-1, 0, 0)), m);
        }
    }
    return b.build();
}

// Giant oyster with a pearl (fantasy): a ribbed shell, half open, a softly glowing pearl inside.
VoxelModel pearlOyster(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId shell = c.mat("material", "oyster_shell"), inner = c.mat("inner", "oyster_nacre"), pearl = c.mat("pearl", "pearl_glow");
    ModelBuilder b({-8, -1, -8}, {9, 7, 9}, c.scale);
    const float r = rng.range(4.0f, 6.0f);
    b.field(vec3(-r, 0, -r), vec3(r, 2.0f, r), [&](vec3 q) -> MaterialId { // lower valve, a shallow bowl
        const float d = glm::length(vec2(q.x, q.z));
        if (d > r || q.y > 0.6f + 1.2f * d / r) return AIR;
        return d > r - 1.2f || q.y < 0.8f ? shell : inner;
    });
    b.field(vec3(-r, 2.0f, -r), vec3(r, 6.0f, 0.5f), [&](vec3 q) -> MaterialId { // upper valve, propped open towards -z
        const float d = glm::length(vec2(q.x, q.z));
        const float lid = 2.2f + (-q.z) * 0.6f;
        if (d > r || q.z > 0.5f || std::abs(q.y - lid) > 0.6f) return AIR;
        return shell;
    });
    b.set({0, 1, 0}, pearl);
    return b.build();
}

// Maerl (D-U28): a drift of loose, branched nodules of coralline red algae on the gravel, piled a little higher in the
// middle. Live nodules pink to purple-red, dead ones pale; a few branch upwards or sideways by one voxel.
VoxelModel maerl(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId live = c.mat("material", "crust_pink"), dead = c.mat("dead", "shell_pink"), deep = c.mat("dark", "red_algae");
    const float spread = c.lenRange("radius", 5.0f, 11.0f);
    const float deadShare = c.num("deadShare", 0.3f), darkShare = c.num("darkShare", 0.12f);
    const int ext = static_cast<int>(spread) + 2;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 4, ext + 1}, c.scale);
    for (int i = static_cast<int>(spread * spread * 1.6f); i > 0; --i) {
        const vec2 q(rng.range(-spread, spread), rng.range(-spread, spread));
        const float r = glm::length(q) / spread;
        if (r > rng.range(0.75f, 1.05f)) continue;
        const float u = rng.uniform();
        const MaterialId m = u < deadShare ? dead : u < deadShare + darkShare ? deep : live;
        ivec3 p(static_cast<int>(std::floor(q.x)), 0, static_cast<int>(std::floor(q.y)));
        while (b.get(p) != AIR && p.y < 2) ++p.y; // pile up, higher in the middle
        if (p.y > (r < 0.5f ? 2 : r < 0.8f ? 1 : 0)) continue;
        b.setIfAir(p, m);
        if (rng.chance(0.25f)) { // a branch
            const int k = rng.rangeInt(0, 3);
            const ivec3 d = k == 0 ? ivec3(0, 1, 0) : k == 1 ? ivec3(1, 0, 0) : k == 2 ? ivec3(0, 0, 1) : ivec3(-1, 0, 0);
            b.setIfAir(p + d, m);
        }
    }
    return b.build();
}

// Ball sponges (D-U29, Geodia of the deep sponge grounds): a group of lumpy, half-buried bulbs, pale cream to grey,
// each with a dark opening (osculum) on top. Sizes in meters per "radius"; "count" = most bulbs in a group.
VoxelModel ballSponge(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId pale = c.mat("material", "sponge_pale"), grey = c.mat("materialAlt", "sponge_grey"), pit = c.mat("pit", "deep_ooze");
    const int n = rng.rangeInt(1, static_cast<int>(c.num("count", 3.0f)));
    struct Bulb { vec3 c; float r, squash; };
    Bulb bulbs[8];
    float ext = 0.0f;
    for (int i = 0; i < n && i < 8; ++i) {
        Bulb& s = bulbs[i];
        s.r = c.lenRange("radius", 1.5f, 3.5f);
        s.squash = rng.range(0.65f, 1.0f);
        const float off = i == 0 ? 0.0f : rng.range(1.2f, 2.0f) * s.r;
        const float a = rng.range(0.0f, 6.2832f);
        s.c = vec3(off * std::cos(a), s.r * s.squash * 0.75f, off * std::sin(a));
        ext = std::max(ext, std::max(std::abs(s.c.x), std::abs(s.c.z)) + s.r * 1.3f);
    }
    const int e = static_cast<int>(std::ceil(ext)) + 1;
    float top = 0.0f;
    for (int i = 0; i < n && i < 8; ++i) top = std::max(top, bulbs[i].c.y + bulbs[i].r * bulbs[i].squash * 1.3f);
    ModelBuilder b({-e, -1, -e}, {e + 1, static_cast<int>(std::ceil(top)) + 2, e + 1}, c.scale);
    const u64 seed = rng.next();
    b.field(vec3(-ext, 0, -ext), vec3(ext, top, ext), [&](vec3 q) -> MaterialId {
        for (int i = 0; i < n && i < 8; ++i) {
            const Bulb& s = bulbs[i];
            const vec3 d = (q - s.c) / vec3(1.0f, s.squash, 1.0f);
            const float lump = 1.0f + 0.22f * valueNoise3(q * (1.6f / s.r), seed + static_cast<u64>(i));
            if (glm::length(d) > s.r * lump) continue;
            const float h = glm::length(vec2(d.x, d.z));
            if (d.y > s.r * 0.55f && h < s.r * 0.22f) return d.y > s.r * 0.8f ? AIR : pit; // osculum on top
            return valueNoise3(q * 0.35f, seed ^ 0x5B0) > 0.15f ? grey : pale;
        }
        return AIR;
    });
    return b.build();
}

// Seep tube worms (D-U30, Lamellibrachia at cold methane seeps): a low carbonate mound with a tangle of thin, pale tubes
// growing up and leaning, some with a red plume at the tip; bacterial mat around the foot. Sizes in meters.
VoxelModel seepTubeworms(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId tube = c.mat("material", "tube_worm"), plume = c.mat("plume", "tube_worm_plume"),
                     rock = c.mat("rock", "seep_carbonate"), mat = c.mat("mat", "bacteria_mat");
    const float radius = c.lenRange("radius", 3.0f, 6.0f);
    const float len = c.lenRange("length", 6.0f, 14.0f);
    const int ext = static_cast<int>(radius + len * 0.6f) + 2;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(len) + 6, ext + 1}, c.scale);
    const u64 seed = rng.next();
    const float moundH = radius * 0.45f;
    b.field(vec3(-radius * 1.4f, 0, -radius * 1.4f), vec3(radius * 1.4f, moundH + 1.0f, radius * 1.4f), [&](vec3 q) -> MaterialId {
        const float r = glm::length(vec2(q.x, q.z));
        const float top = moundH * (1.0f - r / radius) + 0.8f * valueNoise3(q * 0.7f, seed);
        if (r > radius * 1.35f || q.y > std::max(top, 0.5f)) return AIR;
        return r > radius * 0.9f || q.y > top - 0.6f && r > radius * 0.6f ? mat : rock;
    });
    for (int i = rng.rangeInt(static_cast<int>(c.num("tubesMin", 14.0f)), static_cast<int>(c.num("tubesMax", 34.0f))); i > 0; --i) {
        const float a = rng.range(0.0f, 6.2832f), r0 = rng.range(0.0f, radius * 0.7f);
        vec3 p(r0 * std::cos(a), moundH * (1.0f - r0 / radius) + 0.5f, r0 * std::sin(a));
        vec3 dir = glm::normalize(vec3(rng.range(-0.35f, 0.35f) + 0.25f * std::cos(a), 1.0f, rng.range(-0.35f, 0.35f) + 0.25f * std::sin(a)));
        const int steps = static_cast<int>(len * rng.range(0.6f, 1.1f));
        for (int s = 0; s < steps; ++s) {
            b.setIfAir(fl(p), tube);
            dir = glm::normalize(dir + vec3(rng.range(-0.18f, 0.18f), 0.02f, rng.range(-0.18f, 0.18f)));
            p += dir;
        }
        if (rng.chance(c.num("plumeShare", 0.45f))) b.set(fl(p), plume);
    }
    return b.build();
}

// Pillow lava (D-U32): where lava ran into the sea it froze in rounded, sack-like lobes piled on each other, each with a
// glassy black crust, grey where it has weathered, cracked across. Sizes in meters per "radius"; "count" = most lobes.
VoxelModel pillowLava(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId crust = c.mat("material", "lava_black"), old = c.mat("materialAlt", "basalt_grey"), crack = c.mat("crack", "basalt");
    const int n = rng.rangeInt(3, std::max(3, static_cast<int>(c.num("count", 9.0f))));
    struct Lobe { vec3 c, axis; float r, len; };
    Lobe lobes[16];
    float ext = 0.0f, top = 0.0f;
    for (int i = 0; i < n && i < 16; ++i) {
        Lobe& l = lobes[i];
        l.r = c.lenRange("radius", 2.5f, 5.0f);
        l.len = l.r * rng.range(1.2f, 2.2f); // sacks are longer than wide
        const float a = rng.range(0.0f, 6.2832f);
        l.axis = glm::normalize(vec3(std::cos(a), rng.range(-0.35f, 0.1f), std::sin(a))); // they ran down and out
        if (i == 0) l.c = vec3(0, l.r * 0.6f, 0);
        else { // on or next to an earlier lobe: the pile grows
            const Lobe& p = lobes[rng.rangeInt(0, i - 1)];
            const float b = rng.range(0.0f, 6.2832f);
            l.c = p.c + vec3(std::cos(b), 0, std::sin(b)) * (p.r * rng.range(0.9f, 1.7f));
            l.c.y = std::max(l.r * 0.6f, p.c.y + p.r * rng.range(-0.6f, 0.7f));
        }
        ext = std::max(ext, std::max(std::abs(l.c.x), std::abs(l.c.z)) + l.len + l.r);
        top = std::max(top, l.c.y + l.r * 1.2f);
    }
    const int e = static_cast<int>(std::ceil(ext)) + 1;
    ModelBuilder b({-e, -1, -e}, {e + 1, static_cast<int>(std::ceil(top)) + 2, e + 1}, c.scale);
    const u64 seed = rng.next();
    b.field(vec3(-ext, 0, -ext), vec3(ext, top, ext), [&](vec3 q) -> MaterialId {
        for (int i = 0; i < n && i < 16; ++i) {
            const Lobe& l = lobes[i];
            // Distance to a short segment along the axis = a rounded sack, a little flattened.
            const vec3 d = q - l.c;
            const float t = glm::clamp(glm::dot(d, l.axis), -0.5f * l.len, 0.5f * l.len);
            vec3 off = d - l.axis * t;
            off.y *= 1.25f;
            const float lump = 1.0f + 0.12f * valueNoise3(q * (1.2f / l.r), seed + static_cast<u64>(i));
            const float r = glm::length(off), rr = l.r * lump * (1.0f - 0.25f * std::abs(t) / l.len);
            if (r > rr) continue;
            // Cracks across the crust (rings around the axis) and a few along it.
            const float ring = std::abs(std::fmod(t / l.r * 2.2f + 10.0f + 0.3f * valueNoise3(q * 0.8f, seed ^ 0xC4), 1.0f) - 0.5f);
            if (r > rr - 0.9f && ring < 0.05f) return crack;
            return valueNoise3(q * 0.3f, seed ^ 0x9E1) > 0.25f ? old : crust;
        }
        return AIR;
    });
    return b.build();
}

using GenFn = VoxelModel (*)(Ctx&);
const std::unordered_map<std::string, GenFn>& registry() {
    static const std::unordered_map<std::string, GenFn> r = {
        {"uw_chara", chara},           {"uw_milfoil", milfoil},     {"uw_elodea", elodea},
        {"uw_hornwort", hornwort},     {"uw_pondweed", broadPondweed}, {"uw_quillwort", quillwort},
        {"uw_streamer", streamer},     {"uw_water_soldier", waterSoldier}, {"uw_mussels", mussels},
        {"uw_sunken_log", sunkenLog},  {"uw_branches", branches},   {"uw_moss_boulder", mossBoulder},
        {"uw_nixhair", nixhair},       {"uw_relic", relic},         {"uw_water_lily", waterLily},
        {"uw_seagrass", seagrass},     {"uw_kelp", kelp}, {"uw_kelp_forest", kelpForest},           {"uw_wrack", wrack},
        {"uw_red_algae", redAlgae},    {"uw_anemones", anemones},   {"uw_sponges", sponges},
        {"uw_urchins_stars", urchinsStars}, {"uw_mussel_bed", musselBed}, {"uw_scallops", scallops}, {"uw_shell_drift", shellDrift},
        {"uw_seapens", seapens},       {"uw_pearl_oyster", pearlOyster}, {"uw_maerl", maerl}, {"uw_ball_sponge", ballSponge}, {"uw_seep_tubeworms", seepTubeworms}, {"uw_pillow_lava", pillowLava},
    };
    return r;
}

} // namespace

bool generateUnderwater(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                        float voxelSize, VoxelModel& out) {
    auto it = registry().find(name);
    if (it == registry().end()) return generateWreck(name, rng, mats, params, voxelSize, out);
    Ctx ctx{rng, mats, params, 0.1f / voxelSize};
    out = it->second(ctx);
    return true;
}

} // namespace vox::generators
