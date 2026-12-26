// Plants of river mouths and tropical rivers (D-G47): mangroves on stilts, their breathing roots, nipa palms, papyrus,
// giant water lilies. Design units of 0.1 m, see GeneratorKit.hpp.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

// A stilt: leaves the stem level, bends down and stands steep in the mud.
void stilt(ModelBuilder& b, Rng& rng, vec3 from, float az, float out, float down, float r, MaterialId root, MaterialId wet) {
    const vec3 d(std::cos(az), 0, std::sin(az));
    vec3 last = from;
    const float drop = from.y + down;
    for (int i = 1; i <= 7; ++i) {
        const float t = static_cast<float>(i) / 7.0f;
        const vec3 p = from + d * out * (1.0f - (1.0f - t) * (1.0f - t)) + vec3(0, -drop * std::pow(t, 1.9f), 0);
        b.capsule(last, p, r * (1.0f - 0.25f * t), r * (1.0f - 0.3f * t), p.y < 2.5f ? wet : root, true);
        last = p;
    }
    if (rng.chance(0.4f)) { // forks where it comes down
        const vec3 at = from + d * out * 0.75f + vec3(0, -drop * 0.32f, 0);
        const float a2 = az + rng.range(-0.8f, 0.8f), o2 = out * rng.range(0.25f, 0.45f);
        vec3 l = at;
        for (int i = 1; i <= 4; ++i) {
            const float t = static_cast<float>(i) / 4.0f;
            const vec3 p = at + vec3(std::cos(a2), 0, std::sin(a2)) * o2 * std::sqrt(t) + vec3(0, -(at.y + down) * std::pow(t, 1.5f), 0);
            b.capsule(l, p, r * 0.7f, r * 0.6f, p.y < 2.5f ? wet : root, true);
            l = p;
        }
    }
}

// Red mangrove: the stem starts above the water on a cage of stilts, further roots hang from the limbs, dense glossy crown.
VoxelModel mangrove(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "mangrove_bark"), root = c.mat("root", "mangrove_root"), wet = c.mat("wet", "mangrove_root_wet");
    const LeafTones tones = leafTones(c, "mangrove_leaves", "mangrove_leaves_dark", "mangrove_leaves_light");
    const float height = c.lenRange("height", 50, 95), r0 = c.lenRange("trunkRadius", 1.0f, 1.9f), crown = c.lenRange("crownRadius", 18, 32);
    const float cage = height * c.rangeParam("cage", 0.2f, 0.34f), spread = cage * c.rangeParam("spread", 0.75f, 1.15f);
    const int ext = extentFor(std::max(crown * 1.4f, spread + 6.0f));
    ModelBuilder b({-ext, -17, -ext}, {ext, static_cast<int>(height) + 14, ext}, c.scale);
    const vec3 foot(0, cage * 0.7f, 0);
    std::vector<vec3> stem = trunkPath(rng, height * 0.72f - foot.y, 1.6f, 5);
    for (vec3& p : stem) p += foot;
    drawTrunk(b, stem, r0, r0 * 0.5f, bark);
    const int n = rng.rangeInt(9, 16);
    const float turn = rng.range(0, 2 * PI);
    for (int i = 0; i < n; ++i) {
        const float az = turn + i * 2.399f + rng.range(-0.3f, 0.3f), y = foot.y + rng.range(-0.05f, 0.75f) * cage;
        stilt(b, rng, vec3(0, y, 0), az, spread * rng.range(0.45f, 1.1f) * (0.6f + 0.5f * y / cage), 14.0f, std::max(r0 * 0.42f, 0.55f), root, wet);
    }
    FoliageStyle st;
    st.puffR = vec2(3.0f, 5.0f), st.puffsPerLobe = 11, st.squash = 0.75f, st.hole = 0.28f;
    const int limbs = rng.rangeInt(5, 8);
    for (int i = 0; i < limbs; ++i) {
        const float az = turn + i * 2 * PI / limbs + rng.range(-0.4f, 0.4f), t = rng.range(0.35f, 0.95f), len = crown * rng.range(0.55f, 0.95f);
        const vec3 at = pathPoint(stem, t), d(std::cos(az), 0, std::sin(az));
        const vec3 tip = at + d * len + vec3(0, (height - at.y) * rng.range(0.35f, 0.75f), 0);
        const auto path = limb(rng, at, tip, len * 0.14f);
        drawLimb(b, path, std::max(r0 * 0.55f, 0.8f), 0.5f, bark);
        drawLobe(b, rng, {tip, crown * rng.range(0.3f, 0.42f)}, d, 0.6f, tones, st);
        drawLobe(b, rng, {pathPoint(path, 0.6f) + vec3(0, 2, 0), crown * rng.range(0.24f, 0.34f)}, d, 0.4f, tones, st);
        if (rng.chance(0.45f)) { // aerial root on its way down
            const vec3 h = pathPoint(path, rng.range(0.4f, 0.75f));
            b.capsule(h, vec3(h.x + rng.range(-1, 1), rng.chance(0.6f) ? -14.0f : h.y * rng.range(0.2f, 0.6f), h.z + rng.range(-1, 1)), 0.5f, 0.4f, root, true);
        }
    }
    drawLobe(b, rng, {vec3(stem.back().x, height - crown * 0.3f, stem.back().z), crown * 0.45f}, vec3(0, 1, 0), 0.9f, tones, st);
    return b.build();
}

// Breathing roots: a bed of thin pegs that stand out of the mud.
VoxelModel airRoots(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId root = c.mat("root", "mangrove_root"), wet = c.mat("wet", "mangrove_root_wet");
    const float radius = c.lenRange("radius", 7.0f, 14.0f);
    const int ext = static_cast<int>(radius) + 3;
    ModelBuilder b({-ext, -5, -ext}, {ext, 8, ext}, c.scale);
    for (int i = static_cast<int>(radius * radius * c.num("density", 0.3f)); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), q = radius * std::sqrt(rng.uniform());
        const vec3 at(std::cos(az) * q, 0, std::sin(az) * q);
        b.capsule(at - vec3(0, 4, 0), at + vec3(rng.range(-0.4f, 0.4f), rng.range(1.0f, 4.5f), rng.range(-0.4f, 0.4f)), 0.35f, 0.3f, rng.chance(0.6f) ? root : wet, true);
    }
    return b.build();
}

// Nipa palm: no stem, a sheaf of tall fronds straight out of the mud.
VoxelModel nipa(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId rib = c.mat("rib", "palm_rib"), leaf = c.mat("leaf", "palm_leaves"), alt = c.mat("leafAlt", "palm_leaves_light");
    const float len = c.lenRange("length", 38, 66);
    const int ext = static_cast<int>(len * 0.85f) + 8;
    ModelBuilder b({-ext, -8, -ext}, {ext, static_cast<int>(len) + 10, ext}, c.scale);
    const int n = rng.rangeInt(8, 14);
    for (int i = 0; i < n; ++i) {
        const float az = i * 2.399f + rng.range(-0.3f, 0.3f);
        const vec3 at(std::cos(az) * 2.0f, 0, std::sin(az) * 2.0f);
        b.capsule(at - vec3(0, 6, 0), at + vec3(0, 3, 0), 1.0f, 0.7f, rib, true);
        frond(b, rng, at + vec3(0, 2, 0), az, rng.range(1.05f, 1.4f), len * rng.range(0.65f, 1.05f), rng.range(0.7f, 1.3f), rng.range(5.0f, 7.5f), rib, leaf, alt);
    }
    return b.build();
}

// Papyrus: a sheaf of smooth stalks, each with a round mop of threads.
VoxelModel papyrus(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stalk = c.mat("stalk", "papyrus_stalk"), thread = c.mat("thread", "papyrus_mop"), dry = c.mat("dry", "papyrus_dry");
    const float radius = c.lenRange("radius", 4.0f, 8.0f), size = c.lenRange("height", 17, 34);
    const int ext = static_cast<int>(radius + size * 0.25f) + 8;
    ModelBuilder b({-ext, -12, -ext}, {ext, static_cast<int>(size * 1.15f) + 8, ext}, c.scale);
    for (int i = rng.rangeInt(7, 15); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), q = radius * std::sqrt(rng.uniform()), h = size * rng.range(0.55f, 1.1f), lean = h * rng.range(0.03f, 0.2f);
        const vec3 at(std::cos(az) * q, 0, std::sin(az) * q), top = at + vec3(std::cos(az) * lean, h, std::sin(az) * lean);
        const bool old = rng.chance(0.15f);
        b.capsule(at - vec3(0, 11, 0), top, 0.4f, 0.35f, old ? dry : stalk, true);
        const float r = rng.range(2.4f, 4.4f);
        for (int k = 0; k < 16; ++k) {
            const float a = k * 2.399f, e = rng.range(-0.25f, 1.2f);
            const vec3 d(std::cos(a) * std::cos(e), std::sin(e), std::sin(a) * std::cos(e));
            b.capsule(top, top + d * r - vec3(0, 0.06f * r * r * (1.0f - d.y), 0), 0.3f, 0.3f, old ? dry : thread, true);
        }
    }
    return b.build();
}

// Giant water lily: plates of one to two and a half meters with a raised rim, one or two blossoms.
VoxelModel giantLily(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaf", "giant_lily_leaf"), vein = c.mat("vein", "giant_lily_vein"), rim = c.mat("rim", "giant_lily_rim"), stalk = c.mat("stalk", "herb_leaves");
    const MaterialId white = c.mat("bloom", "flower_white"), pink = c.mat("bloomAlt", "flower_pink");
    const float spread = c.lenRange("radius", 12.0f, 24.0f);
    const int ext = static_cast<int>(spread) + 16;
    ModelBuilder b({-ext, -14, -ext}, {ext, 6, ext}, c.scale);
    std::vector<vec3> plates;
    for (int i = 0; i < 24 && plates.size() < 6; ++i) {
        const float az = rng.range(0, 2 * PI), q = spread * std::sqrt(rng.uniform()), r = rng.range(5.0f, 12.0f);
        const vec3 p(std::cos(az) * q, r, std::sin(az) * q);
        if (std::any_of(plates.begin(), plates.end(), [&](vec3 o) { return glm::length(vec2(p.x - o.x, p.z - o.z)) < p.y + o.y + 1.0f; })) continue;
        plates.push_back(p);
        const float turn = rng.range(0, 2 * PI);
        const int e = static_cast<int>(r) + 1;
        for (int z = -e; z <= e; ++z)
            for (int x = -e; x <= e; ++x) {
                const float d = std::sqrt(static_cast<float>(x * x + z * z));
                if (d > r) continue;
                const float a = std::atan2(static_cast<float>(z), static_cast<float>(x)) + turn;
                const float spoke = std::abs(std::sin(a * 6.0f)) * d;
                const ivec3 at(static_cast<int>(std::floor(p.x)) + x, 0, static_cast<int>(std::floor(p.z)) + z);
                b.set(at, spoke < 0.75f || d < 1.0f ? vein : leaf);
                if (d > r - 1.0f) b.set(at + ivec3(0, 1, 0), rim);
            }
        b.capsule(vec3(p.x, -13, p.z), vec3(p.x, -1, p.z), 0.5f, 0.5f, stalk, true);
    }
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), q = spread * rng.range(0.3f, 1.05f);
        const ivec3 at(glm::floor(vec3(std::cos(az) * q, 1, std::sin(az) * q)));
        const MaterialId m = rng.chance(0.5f) ? white : pink;
        for (int z = -2; z <= 2; ++z)
            for (int x = -2; x <= 2; ++x)
                if (std::abs(x) + std::abs(z) <= 3) b.set(at + ivec3(x, std::max(std::abs(x), std::abs(z)) - 1, z), m);
        b.set(at + ivec3(0, 1, 0), pink);
    }
    return b.build();
}

} // namespace

GenFn riverPlantGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {{"mangrove", mangrove}, {"air_roots", airRoots}, {"nipa", nipa}, {"papyrus", papyrus}, {"giant_lily", giantLily}};
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
