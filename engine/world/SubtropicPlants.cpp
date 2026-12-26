// Plants of the humid subtropics (D-G46): swamp cypress on a fluted, flaring foot with its knees, pampas grass, lotus.
// Design units of 0.1 m, see GeneratorKit.hpp.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

// One knee: a rounded peg that the roots send up out of the mud.
void knee(ModelBuilder& b, Rng& rng, vec3 at, float h, MaterialId bark, MaterialId pale) {
    const float r = h * rng.range(0.2f, 0.3f) + 0.5f;
    const vec3 top = at + vec3(rng.range(-0.15f, 0.15f) * h, h, rng.range(-0.15f, 0.15f) * h);
    b.capsule(at - vec3(0, 3, 0), at + vec3(0, h * 0.3f, 0), r * 1.35f, r, bark);
    b.capsule(at + vec3(0, h * 0.3f, 0), top, r, r * 0.55f, bark);
    b.set(ivec3(glm::floor(top + vec3(0, r * 0.4f, 0))), pale);
}

// Swamp cypress: the foot swells to a skirt of folds, the stem runs up straight, the crown is a flat, airy tier of
// feathery sprays; knees stand around it.
VoxelModel baldCypress(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "swamp_bark"), dark = c.mat("barkDark", "swamp_bark_dark");
    const LeafTones tones = leafTones(c, "swamp_needles", "swamp_needles_dark", "swamp_needles_light");
    const float height = c.lenRange("height", 170, 260), r0 = c.lenRange("trunkRadius", 3.6f, 6.0f), crown = c.lenRange("crownRadius", 32, 50);
    const float skirt = c.rangeParam("skirt", 1.5f, 2.7f), rise = height * rng.range(0.1f, 0.16f);
    const int knees = rng.rangeInt(3, 11);
    const int ext = extentFor(std::max(crown * 1.3f, 48.0f));
    ModelBuilder b({-ext, -12, -ext}, {ext, static_cast<int>(height) + 20, ext}, c.scale);
    const auto stem = trunkPath(rng, height, 0.35f, 7);
    // Foot: folds that deepen towards the ground.
    const int folds = rng.rangeInt(6, 9);
    const float turn = rng.range(0, 2 * PI), foot = r0 * (1.0f + skirt);
    const u64 seed = rng.next();
    b.field(vec3(-foot * 1.4f, -11.0f, -foot * 1.4f), vec3(foot * 1.4f, rise * 2.6f, foot * 1.4f), [&](vec3 p) {
        const vec3 axis = pathPoint(stem, std::clamp(p.y / height, 0.0f, 1.0f));
        const float dx = p.x - axis.x, dz = p.z - axis.z, q = std::sqrt(dx * dx + dz * dz), a = std::atan2(dz, dx);
        const float swell = std::exp(-std::max(p.y, 0.0f) / (rise * 0.62f));
        const float fold = std::cos(a * static_cast<float>(folds) + turn + 0.6f * valueNoise3(p * 0.09f, seed));
        const float r = r0 * (1.0f + skirt * swell) * (1.0f + 0.24f * fold * std::min(swell * 1.6f, 1.0f));
        if (q > r) return AIR;
        return fold < -0.45f && swell > 0.12f ? dark : (valueNoise3(vec3(a * 7.0f, p.y * 0.05f, 3.0f), seed) > 0.42f ? dark : bark);
    });
    for (size_t i = 0; i + 1 < stem.size(); ++i) {
        const float t0 = static_cast<float>(i) / (stem.size() - 1), t1 = static_cast<float>(i + 1) / (stem.size() - 1);
        b.capsule(stem[i], stem[i + 1], r0 * glm::mix(1.0f, 0.2f, t0), r0 * glm::mix(1.0f, 0.2f, t1), bark, true);
    }
    // Crown: level limbs in tiers, widest near the top, sprays lying flat on them.
    FoliageStyle st;
    st.puffR = vec2(2.6f, 4.4f), st.puffsPerLobe = 9, st.squash = 0.55f, st.hole = 0.45f, st.flatBottom = -0.3f;
    const float base = c.rangeParam("crownBase", 0.5f, 0.66f);
    for (float t = base; t < 0.985f; t += rng.range(0.035f, 0.06f)) {
        const vec3 at = pathPoint(stem, t);
        const float u = (t - base) / (1.0f - base), reach = crown * (0.55f + 0.5f * std::sin(PI * std::min(u + 0.18f, 1.0f)));
        const int n = rng.rangeInt(2, 4);
        const float a0 = rng.range(0, 2 * PI);
        for (int i = 0; i < n; ++i) {
            const float az = a0 + i * 2 * PI / n + rng.range(-0.4f, 0.4f), len = reach * rng.range(0.6f, 1.05f);
            const vec3 d(std::cos(az), 0, std::sin(az)), tip = at + d * len + vec3(0, len * rng.range(-0.02f, 0.14f), 0);
            const auto path = limb(rng, at, tip, len * 0.1f);
            drawLimb(b, path, std::max(r0 * 0.26f, 0.9f), 0.5f, bark);
            for (float s = 0.45f; s <= 1.02f; s += rng.range(0.2f, 0.3f)) {
                const vec3 p = pathPoint(path, std::min(s, 1.0f)) + vec3(rng.range(-3, 3), rng.range(0, 2), rng.range(-3, 3));
                drawLobe(b, rng, {p, crown * rng.range(0.13f, 0.21f)}, d, 0.3f + 0.6f * u, tones, st);
            }
        }
    }
    for (int i = 0; i < knees; ++i) {
        const float az = rng.range(0, 2 * PI), q = foot * 1.1f + rng.range(2.0f, 26.0f);
        knee(b, rng, vec3(std::cos(az) * q, 0, std::sin(az) * q), rng.range(2.5f, 9.0f), bark, dark);
    }
    return b.build();
}

VoxelModel cypressKnees(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "swamp_bark"), dark = c.mat("barkDark", "swamp_bark_dark");
    const float radius = c.lenRange("radius", 4.0f, 8.0f);
    const int ext = static_cast<int>(radius) + 6;
    ModelBuilder b({-ext, -6, -ext}, {ext, 16, ext}, c.scale);
    for (int i = rng.rangeInt(3, 8); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), q = radius * std::sqrt(rng.uniform());
        knee(b, rng, vec3(std::cos(az) * q, 0, std::sin(az) * q), rng.range(2.0f, 9.5f), rng.chance(0.8f) ? bark : dark, dark);
    }
    return b.build();
}

// Pampas grass: a fountain of long arching blades, tall silky plumes above it.
VoxelModel pampas(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId blade = c.mat("blade", "pampas_blade"), dry = c.mat("bladeDry", "grass_blade_dry"), plume = c.mat("plume", "pampas_plume"), stalk = c.mat("stalk", "grass_blade_dry");
    const float size = c.lenRange("size", 9.0f, 16.0f);
    const int ext = static_cast<int>(size * 0.95f) + 5;
    ModelBuilder b({-ext, -2, -ext}, {ext, static_cast<int>(size * 2.4f) + 8, ext}, c.scale);
    for (int i = static_cast<int>(size * 3.2f); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), len = size * rng.range(0.65f, 1.1f), out = len * rng.range(0.25f, 0.75f);
        const vec3 d(std::cos(az), 0, std::sin(az)), foot = d * rng.range(0.0f, size * 0.16f);
        const vec3 mid = foot + d * out * 0.45f + vec3(0, len * 0.85f, 0), tip = foot + d * out + vec3(0, len * rng.range(0.35f, 0.75f), 0);
        const MaterialId m = rng.chance(0.75f) ? blade : dry;
        b.capsule(foot, mid, 0.4f, 0.35f, m, true), b.capsule(mid, tip, 0.35f, 0.3f, m, true);
    }
    for (int i = rng.rangeInt(3, 9); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), h = size * rng.range(1.5f, 2.1f), lean = h * rng.range(0.02f, 0.2f);
        const vec3 foot(std::cos(az) * size * 0.1f, 0, std::sin(az) * size * 0.1f), top = foot + vec3(std::cos(az) * lean, h, std::sin(az) * lean);
        b.capsule(foot, top, 0.35f, 0.35f, stalk, true);
        const vec3 up = glm::normalize(top - foot);
        b.capsule(top - up * size * 0.42f, top, 1.0f, 0.4f, plume);
    }
    return b.build();
}

// Lotus: round leaves held above the water on stalks, large blossoms between them.
VoxelModel lotus(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaf", "lotus_leaf"), rim = c.mat("leafAlt", "herb_leaves_light"), stalk = c.mat("stalk", "herb_leaves"), petal = c.mat("petal", "lotus_petal"), heart = c.mat("heart", "flower_yellow");
    const float radius = c.lenRange("radius", 6.0f, 11.0f);
    const int ext = static_cast<int>(radius) + 8;
    ModelBuilder b({-ext, -14, -ext}, {ext, 14, ext}, c.scale);
    for (int i = rng.rangeInt(5, 10); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), q = radius * std::sqrt(rng.uniform()), h = rng.chance(0.35f) ? 0.0f : rng.range(1.5f, 6.0f), r = rng.range(1.7f, 3.4f);
        const vec3 at(std::cos(az) * q, h, std::sin(az) * q);
        b.capsule(vec3(at.x, -13.0f, at.z), at, 0.35f, 0.35f, stalk, true);
        for (int z = -4; z <= 4; ++z)
            for (int x = -4; x <= 4; ++x) {
                const float d = std::sqrt(static_cast<float>(x * x + z * z));
                if (d > r) continue;
                b.setIfAir(ivec3(glm::floor(at)) + ivec3(x, d > r - 0.9f && h > 0.0f ? 1 : 0, z), d > r - 0.9f ? rim : leaf);
            }
    }
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), q = radius * std::sqrt(rng.uniform()), h = rng.range(4.0f, 8.5f);
        const ivec3 at(glm::floor(vec3(std::cos(az) * q, h, std::sin(az) * q)));
        b.capsule(vec3(at.x + 0.5f, -13.0f, at.z + 0.5f), vec3(at) + vec3(0.5f, 0, 0.5f), 0.35f, 0.35f, stalk, true);
        for (int z = -1; z <= 1; ++z)
            for (int x = -1; x <= 1; ++x) b.set(at + ivec3(x, 0, z), petal);
        for (const ivec3 o : {ivec3(2, 1, 0), ivec3(-2, 1, 0), ivec3(0, 1, 2), ivec3(0, 1, -2), ivec3(1, 1, 1), ivec3(-1, 1, -1), ivec3(1, 1, -1), ivec3(-1, 1, 1)}) b.set(at + o, petal);
        b.set(at + ivec3(0, 1, 0), heart);
    }
    return b.build();
}

} // namespace

GenFn subtropicPlantGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {{"bald_cypress", baldCypress}, {"cypress_knees", cypressKnees}, {"pampas", pampas}, {"lotus", lotus}};
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
