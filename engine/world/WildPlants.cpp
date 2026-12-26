// Plants and small things of the small spots (D-G44): stands of tall herbs (nettles, meadowsweet, thistles, horsetail),
// brambles, burrows. Design units of 0.1 m, see GeneratorKit.hpp.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

// Upright stalks standing together, leaves in pairs or whorls up the stem, a head of one of several forms on top.
VoxelModel herbStalks(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stem = c.mat("stem", "grass_blade_dark"), leaf = c.mat("leaf", "bush_leaves"), leafAlt = c.mat("leafAlt", "grass_blade_dark");
    const std::string form = c.params.value("head", std::string("none")); // none, plume, umbel, spike, ball
    const MaterialId bloom = form != "none" ? c.mat("bloom", "flower_white") : AIR, bloomAlt = form != "none" ? c.mat("bloomAlt", "flower_white") : AIR;
    const float height = c.lenRange("height", 6.0f, 11.0f), radius = c.lenRange("radius", 2.5f, 4.5f), whorl = c.num("whorl", 0.0f), leafLen = c.lenNum("leafLength", 1.6f);
    const int every = std::max(1, static_cast<int>(c.num("every", 2.0f)));
    const int ext = static_cast<int>(radius + leafLen) + 4;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(height * 1.2f) + 7, ext + 1}, c.scale);
    const vec2 number = c.params.contains("stalks") ? vec2(c.params["stalks"][0].get<float>(), c.params["stalks"][1].get<float>()) : vec2(5, 10);
    for (int i = rng.rangeInt(static_cast<int>(number.x), static_cast<int>(number.y)); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), q = radius * std::sqrt(rng.uniform());
        const vec3 foot(std::cos(az) * q, 0, std::sin(az) * q);
        const float h = height * (1.15f - 0.4f * q / radius) * rng.range(0.7f, 1.05f);
        const vec3 top = foot + vec3(std::cos(az) * h * 0.1f, h, std::sin(az) * h * 0.1f) + vec3(rng.range(-0.5f, 0.5f), 0, rng.range(-0.5f, 0.5f));
        b.capsule(foot, top, 0.35f, 0.35f, stem);
        int k = rng.rangeInt(0, 3);
        for (float y = 1.0f + rng.uniform(); y < h - 1.0f; y += static_cast<float>(every), ++k) {
            const vec3 at = glm::mix(foot, top, y / h);
            const float l = leafLen * (1.1f - 0.6f * y / h);
            if (whorl > 0.0f) {
                for (int s = 0; s < 4; ++s) b.capsule(at, at + vec3(std::cos(s * 1.571f + k) * l, 0.4f, std::sin(s * 1.571f + k) * l), 0.35f, 0.3f, rng.chance(0.6f) ? leaf : leafAlt, true);
            } else {
                const float a = k * 1.571f; // crossed pairs
                for (int s = -1; s <= 1; s += 2) b.capsule(at, at + vec3(std::cos(a) * l * s, -0.3f, std::sin(a) * l * s), 0.45f, 0.35f, rng.chance(0.65f) ? leaf : leafAlt, true);
            }
        }
        const MaterialId m = rng.chance(0.7f) ? bloom : bloomAlt;
        if (form == "plume") {
            for (int n = 0; n < 6; ++n) b.set(ivec3(glm::floor(top + vec3(rng.range(-1.2f, 1.2f), rng.range(-1.0f, 1.4f), rng.range(-1.2f, 1.2f)))), rng.chance(0.75f) ? m : bloomAlt);
        } else if (form == "umbel") {
            for (int x = -1; x <= 1; ++x)
                for (int z = -1; z <= 1; ++z)
                    if (rng.chance(x && z ? 0.55f : 0.9f)) b.set(ivec3(glm::floor(top)) + ivec3(x, x && z ? 0 : 1, z), m);
        } else if (form == "spike") {
            b.capsule(top - vec3(0, h * 0.28f, 0), top + vec3(0, 0.8f, 0), 0.55f, 0.35f, m);
        } else if (form == "ball") {
            b.set(ivec3(glm::floor(top)) + ivec3(0, 1, 0), m);
            if (rng.chance(0.5f)) b.set(ivec3(glm::floor(top)), bloomAlt);
        }
    }
    return b.build();
}

// Brambles: long canes that arch up and root again with the tip, leaves along them, berries here and there.
VoxelModel bramble(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId cane = c.mat("cane", "deadwood"), berry = c.mat("berry", "berry_blue"), berryAlt = c.mat("berryAlt", "berry_red");
    const LeafTones tones = leafTones(c, "bush_leaves", "oak_leaves_dark", "oak_leaves_light");
    const float reach = c.lenRange("radius", 7.0f, 13.0f), up = c.num("arch", 0.75f), berries = c.num("berries", 0.09f);
    const int ext = static_cast<int>(reach * 1.25f) + 5;
    ModelBuilder b({-ext, -3, -ext}, {ext, static_cast<int>(reach * up * 1.4f) + 7, ext}, c.scale);
    const int canes = rng.rangeInt(6, 10);
    const float a0 = rng.range(0, 2 * PI);
    for (int i = 0; i < canes; ++i) {
        const float az = a0 + i * 2 * PI / canes + rng.range(-0.4f, 0.4f), len = reach * rng.range(0.6f, 1.1f), high = len * up * rng.range(0.7f, 1.2f), turn = rng.range(-0.5f, 0.5f);
        const vec3 foot(rng.range(-1.5f, 1.5f), 0, rng.range(-1.5f, 1.5f));
        vec3 before = foot;
        const int n = std::max(6, static_cast<int>(len * 1.3f));
        for (int k = 1; k <= n; ++k) {
            const float t = static_cast<float>(k) / n, a = az + turn * t;
            const vec3 p = foot + vec3(std::cos(a) * len * t, 4.0f * high * t * (1.0f - t) * (1.0f - 0.25f * t), std::sin(a) * len * t);
            b.capsule(before, p, 0.4f, 0.35f, cane, true);
            before = p;
            for (int s = 0; s < 3; ++s) {
                const vec3 q = p + vec3(rng.range(-1.7f, 1.7f), rng.range(-0.8f, 1.3f), rng.range(-1.7f, 1.7f));
                b.blob(q, vec3(rng.range(0.9f, 1.4f), 0.7f, rng.range(0.9f, 1.4f)), tones.pick(rng, 0.3f + 0.5f * p.y / (high + 1.0f)), 0.2f, 0.6f, rng.next(), true, 0.15f);
                if (rng.chance(berries)) b.set(ivec3(glm::floor(q)) + ivec3(0, 1, 0), rng.chance(0.75f) ? berry : berryAlt);
            }
        }
    }
    return b.build();
}

// Iris: fans of sword leaves, a few stalks with large drooping petals above them.
VoxelModel irisClump(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaf", "herb_leaves"), leafAlt = c.mat("leafAlt", "herb_leaves_light"), bloom = c.mat("bloom", "flower_yellow"), heart = c.mat("heart", "flower_center");
    const float height = c.lenRange("height", 6.0f, 9.5f), radius = c.lenRange("radius", 2.5f, 4.5f);
    const int ext = static_cast<int>(radius + height * 0.5f) + 4;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(height * 1.2f) + 6, ext + 1}, c.scale);
    for (int f = rng.rangeInt(3, 6); f > 0; --f) {
        const float az = rng.range(0, 2 * PI), q = radius * std::sqrt(rng.uniform()), fan = rng.range(0, PI);
        const vec3 foot(std::cos(az) * q, 0, std::sin(az) * q), side(std::cos(fan), 0, std::sin(fan));
        for (int k = -2; k <= 2; ++k) {
            const float h = height * rng.range(0.7f, 1.0f) * (1.0f - 0.09f * std::abs(k));
            const vec3 mid = foot + side * (0.4f * k) + vec3(0, h * 0.6f, 0), tip = foot + side * (h * 0.11f * k) + vec3(0, h, 0);
            const MaterialId m = rng.chance(0.6f) ? leaf : leafAlt;
            b.capsule(foot + side * (0.3f * k), mid, 0.4f, 0.4f, m, true), b.capsule(mid, tip, 0.4f, 0.3f, m, true);
        }
        if (!rng.chance(0.7f)) continue;
        const vec3 top = foot + vec3(rng.range(-0.8f, 0.8f), height * rng.range(0.95f, 1.15f), rng.range(-0.8f, 0.8f));
        b.capsule(foot, top, 0.35f, 0.35f, leafAlt);
        const ivec3 t(glm::floor(top));
        for (const ivec3 o : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1), ivec3(0, 1, 0)}) b.set(t + o, bloom);
        b.set(t, heart);
    }
    return b.build();
}

// Tree felled by beavers: the stump gnawed to a cone, pale chips around it, often the fallen stem still beside it.
VoxelModel beaverStump(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "deadwood"), wood = c.mat("cut", "wood_cut");
    const float r = c.lenRange("radius", 1.2f, 2.6f), h = rng.range(3.0f, 6.0f), len = rng.chance(0.6f) ? rng.range(18.0f, 34.0f) : 0.0f, az = rng.range(0, 2 * PI);
    const int ext = static_cast<int>(std::max(len + 6.0f, 9.0f)) + 4;
    ModelBuilder b({-ext, -4, -ext}, {ext, 16, ext}, c.scale);
    b.capsule(vec3(0, -3, 0), vec3(0, h * 0.45f, 0), r * 1.15f, r, bark);
    b.capsule(vec3(0, h * 0.4f, 0), vec3(0, h + r, 0), r * 0.95f, 0.4f, wood);
    if (len > 0.0f) {
        const vec3 d(std::cos(az), 0, std::sin(az)), a = d * (r + 2.5f) + vec3(0, r * 0.8f, 0);
        b.capsule(a, a + d * 2.5f, 0.4f, r * 0.85f, wood);
        b.capsule(a + d * 2.5f, a + d * len, r * 0.9f, r * 0.45f, bark);
        for (int i = 0; i < 6; ++i) {
            const vec3 p = a + d * len * rng.range(0.45f, 1.0f), e(rng.range(-1, 1), rng.range(0.1f, 1.0f), rng.range(-1, 1));
            b.capsule(p, p + glm::normalize(e) * rng.range(3.0f, 6.0f), 0.5f, 0.35f, bark);
        }
    }
    for (int i = rng.rangeInt(14, 26); i > 0; --i) {
        const float a = rng.range(0, 2 * PI), q = r + 0.6f + 5.0f * rng.uniform() * rng.uniform();
        b.setIfAir(ivec3(glm::floor(vec3(std::cos(a) * q, 0, std::sin(a) * q))), wood);
    }
    return b.build();
}

// Glacier table: a slab of rock that has shaded the ice below it and now stands on a pedestal of it.
VoxelModel glacierTable(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId ice = c.mat("ice", "ice"), blue = c.mat("iceDeep", "ice_deep");
    const float r = c.lenRange("radius", 9.0f, 17.0f), h = r * rng.range(0.55f, 1.0f), foot = r * rng.range(0.3f, 0.45f);
    const int ext = static_cast<int>(r * 1.5f) + 5;
    ModelBuilder b({-ext, -6, -ext}, {ext, static_cast<int>(h + r) + 8, ext}, c.scale);
    const vec2 lean(rng.range(-0.15f, 0.15f), rng.range(-0.15f, 0.15f));
    for (float y = -5.0f; y <= h + 1.0f; y += 0.5f) {
        const float t = std::clamp(y / h, 0.0f, 1.0f), q = foot * (1.0f + 0.7f * (1.0f - t) * (1.0f - t) + 0.35f * t * t);
        b.blob(vec3(lean.x * y, y, lean.y * y), vec3(q, 0.9f, q), t < 0.35f ? blue : ice, 0.12f, 0.3f, 7, true);
    }
    slab(b, vec3(lean.x * h, h + r * 0.2f, lean.y * h), vec3(r, r * 0.24f, r * rng.range(0.65f, 0.9f)), rng.range(0.0f, PI), rng.range(-0.14f, 0.14f), rng.range(-0.14f, 0.14f), ms, rng.next());
    return b.build();
}

// Mouth of a burrow: a low heap of dug-out earth with a dark hole in its side and a fan of loose soil before it.
VoxelModel burrow(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId earth = c.mat("earth", "dirt_loose"), turf = c.mat("turf", "dirt"), inside = c.mat("inside", "peat_mud");
    const float r = c.lenRange("radius", 4.0f, 7.5f), hole = r * rng.range(0.24f, 0.32f);
    const int ext = static_cast<int>(r * 2.4f) + 4;
    ModelBuilder b({-ext, -5, -ext}, {ext, static_cast<int>(r) + 4, ext}, c.scale);
    const float az = rng.range(0, 2 * PI);
    const vec3 out(std::cos(az), 0, std::sin(az));
    b.blob(vec3(0, -r * 0.12f, 0), vec3(r * 1.15f, r * 0.72f, r), turf, 0.3f, 0.25f, rng.next(), false, 0.0f, earth, 0.2f);
    b.blob(out * r * 1.25f + vec3(0, -r * 0.1f, 0), vec3(r * 0.95f, r * 0.24f, r * 0.8f), earth, 0.3f, 0.3f, rng.next(), true);
    const vec3 mouth = out * r * 1.25f + vec3(0, hole * 1.05f, 0), deep = vec3(0, hole * 0.7f, 0) + out * r * 0.1f;
    b.edit(vec3(-ext, 0, -ext), vec3(ext, r + 3.0f, ext), [&](vec3 p, MaterialId m) {
        const vec3 ab = deep - mouth;
        const float t = std::clamp(glm::dot(p - mouth, ab) / glm::dot(ab, ab), 0.0f, 1.0f), d = glm::length(p - mouth - ab * t);
        if (d < hole * (1.0f - 0.2f * t)) return t > 0.75f ? inside : AIR;
        return m != AIR && d < hole + 1.0f && t > 0.3f ? inside : m;
    });
    return b.build();
}

} // namespace

GenFn wildPlantGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {{"herb_stalks", herbStalks}, {"bramble", bramble}, {"burrow", burrow},
                                                             {"iris", irisClump}, {"beaver_stump", beaverStump}, {"glacier_table", glacierTable}};
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
