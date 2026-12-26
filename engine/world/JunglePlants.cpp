// Plants of the wet tropics and of the dry steppe (D-G43): forest giants on plank buttresses, banyans on a palisade of
// aerial roots, tree ferns, bamboo, great-leaved herbs, orchids. Design units of 0.1 m, see GeneratorKit.hpp.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

constexpr float GOLDEN = 2.39996f;

// Rosettes of leaves and moss cushions that sit on limbs.
void epiphytes(ModelBuilder& b, Rng& rng, const std::vector<std::vector<vec3>>& limbs, int count, MaterialId leaf, MaterialId moss, MaterialId bloom) {
    for (int i = 0; i < count && !limbs.empty(); ++i) {
        const auto& l = limbs[rng.rangeInt(0, static_cast<int>(limbs.size()) - 1)];
        const vec3 at = pathPoint(l, rng.range(0.1f, 0.8f)) + vec3(0, 1.5f, 0);
        b.blob(at, vec3(2.2f, 1.2f, 2.2f), moss, 0.3f, 0.5f, rng.next(), true);
        for (int k = rng.rangeInt(5, 9); k > 0; --k) {
            const vec3 d = dirFromAngles(rng.range(0, 2 * PI), rng.range(0.2f, 1.2f)), tip = at + d * rng.range(3.0f, 5.5f);
            b.capsule(at, tip, 0.5f, 0.4f, leaf, true);
            b.capsule(tip, tip + vec3(d.x, -1.2f, d.z), 0.4f, 0.35f, leaf, true);
        }
        if (rng.chance(0.4f)) b.blob(at + vec3(0, 3.0f, 0), vec3(0.8f, 1.2f, 0.8f), bloom, 0.0f, 0.1f, rng.next(), false);
    }
}

// Forest giant: thin plank buttresses, a smooth column without a branch, far above the others a wide, open umbrella.
VoxelModel jungleGiant(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "jungle_bark"), dark = c.mat("barkDark", "jungle_bark_dark");
    const LeafTones tones = leafTones(c, "jungle_leaves", "jungle_leaves_dark", "jungle_leaves_light");
    const float height = c.lenRange("height", 300, 420), r0 = c.lenRange("trunkRadius", 6.5f, 10.5f), crown = c.lenRange("crownRadius", 75, 105);
    FoliageStyle st;
    st.puffR = vec2(4.5f, 7.0f), st.puffsPerLobe = 12, st.squash = 0.65f, st.hole = 0.35f, st.branchR = 1.5f;
    st = foliageStyle(c, st);
    const float dome = crown * rng.range(0.32f, 0.45f), forkH = height - dome * 1.5f;
    const int ext = extentFor(crown * 1.2f + 12.0f);
    ModelBuilder b({-ext, -14, -ext}, {ext, static_cast<int>(height) + 22, ext}, c.scale);
    const auto bole = trunkPath(rng, forkH, 0.7f, 6);
    TrunkStyle ts;
    ts.gnarl = 0.18f, ts.flare = 0.25f, ts.barkDark = dark;
    gnarledTrunk(b, bole, r0, r0 * 0.68f, bark, rng.next(), ts);
    // Buttresses: planks that rise along the bole and run out over the ground in a curve.
    const int planks = rng.rangeInt(5, 8);
    const float a0 = rng.range(0, 2 * PI);
    for (int i = 0; i < planks; ++i) {
        const float az = a0 + i * 2 * PI / planks + rng.range(-0.25f, 0.25f), up = r0 * rng.range(3.8f, 7.5f), out = r0 * rng.range(2.7f, 4.4f), bend = rng.range(-0.35f, 0.35f);
        for (float s = 0.0f; s <= 1.0f; s += 0.5f / out) {
            const float q = r0 * 0.7f + (out - r0 * 0.7f) * s, a = az + bend * s * s, top = up * std::pow(1.0f - s, 2.1f) + 1.0f;
            const vec3 p(std::cos(a) * q, 0, std::sin(a) * q);
            b.capsule(p + vec3(0, -6, 0), p + vec3(0, top, 0), glm::mix(1.2f, 0.7f, s), 0.6f, s > 0.55f && (static_cast<int>(s * 40) % 3 == 0) ? dark : bark);
        }
    }
    const vec3 fork = bole.back(), center = fork + vec3(0, height - forkH - dome * 0.75f, 0);
    std::vector<std::vector<vec3>> skeleton;
    const int arms = rng.rangeInt(5, 8);
    for (int i = 0; i < arms; ++i) {
        const float az = a0 + i * GOLDEN, q = crown * rng.range(0.55f, 0.82f);
        const vec3 from = glm::mix(bole[bole.size() - 2], fork, rng.range(0.4f, 1.0f)), to = center + vec3(std::cos(az) * q, dome * rng.range(-0.35f, 0.35f), std::sin(az) * q);
        const std::vector<vec3> arm{from, glm::mix(from, to, 0.5f) + vec3(0, -crown * 0.04f, 0) + randomInBall(rng) * 5.0f, to};
        drawLimb(b, arm, r0 * 0.42f, 1.6f, bark);
        skeleton.push_back(arm);
        for (int k = 0; k < 2; ++k) {
            const vec3 side = arm[1] + dirFromAngles(az + rng.range(-1.1f, 1.1f), rng.range(0.2f, 0.7f)) * crown * 0.42f;
            const auto sub = limb(rng, arm[1], side, 6.0f);
            drawLimb(b, sub, r0 * 0.22f, 1.2f, bark);
            skeleton.push_back(sub);
        }
    }
    const auto lobes = scatterPuffs(rng, center, vec3(crown, dome, crown), vec2(13.0f, 21.0f), 0.42f, -0.35f, 0.76f, static_cast<int>(crown * crown / 170.0f));
    drawLobes(b, rng, lobes, skeleton, center, vec3(crown, dome, crown), bark, tones, st);
    epiphytes(b, rng, skeleton, rng.rangeInt(5, 10), c.mat("rosette", "jungle_leaves_light"), c.mat("moss", "moss"), c.mat("bloom", "orchid"));
    return b.build();
}

// Banyan: a tree that has walked. From the low, wide crown aerial roots have grown down and thickened to pillars; the old
// bole is a lattice of fused roots.
VoxelModel banyan(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "banyan_bark"), dark = c.mat("barkDark", "jungle_bark_dark");
    const LeafTones tones = leafTones(c, "jungle_leaves_dark", "fig_leaves", "jungle_leaves");
    const float height = c.lenRange("height", 120, 185), crown = c.lenRange("crownRadius", 80, 115), r0 = c.lenRange("trunkRadius", 8, 14);
    FoliageStyle st;
    st.puffR = vec2(4.0f, 6.5f), st.puffsPerLobe = 13, st.squash = 0.7f, st.hole = 0.3f, st.branchR = 1.3f;
    st = foliageStyle(c, st);
    const float dome = height * 0.3f, base = height - dome * 1.25f;
    const int ext = extentFor(crown * 1.15f + 8.0f);
    ModelBuilder b({-ext, -10, -ext}, {ext, static_cast<int>(height) + 20, ext}, c.scale);
    const float a0 = rng.range(0, 2 * PI);
    // Lattice bole: strands wind both ways and cross.
    const int strands = rng.rangeInt(9, 13);
    const float forkH = base * 0.62f;
    for (int i = 0; i < strands; ++i) {
        const float phase = a0 + i * 2 * PI / strands, turn = (i & 1 ? 1.0f : -1.0f) * rng.range(0.4f, 1.3f), sr = r0 * rng.range(0.16f, 0.3f);
        vec3 prev(0);
        for (int k = 0; k <= 8; ++k) {
            const float t = k / 8.0f, q = r0 * (0.78f + 0.9f * std::pow(1.0f - t, 3.0f)) * (1.0f + rng.range(-0.08f, 0.08f)), a = phase + turn * t;
            const vec3 p(std::cos(a) * q, glm::mix(-5.0f, forkH, t), std::sin(a) * q);
            if (k) b.capsule(prev, p, sr, sr, i % 4 == 3 ? dark : bark);
            prev = p;
        }
    }
    b.capsule(vec3(0, forkH * 0.55f, 0), vec3(0, forkH, 0), r0 * 0.6f, r0 * 0.75f, dark);
    std::vector<std::vector<vec3>> skeleton;
    const vec3 center(0, base + dome * 0.45f, 0);
    const int arms = rng.rangeInt(7, 10);
    for (int i = 0; i < arms; ++i) {
        const float az = a0 + i * GOLDEN + rng.range(-0.2f, 0.2f), q = crown * rng.range(0.6f, 0.88f);
        const vec3 from(std::cos(az) * r0 * 0.5f, forkH * rng.range(0.8f, 1.0f), std::sin(az) * r0 * 0.5f);
        const vec3 to(std::cos(az) * q, base * rng.range(0.9f, 1.08f), std::sin(az) * q);
        const std::vector<vec3> arm{from, glm::mix(from, to, 0.45f) + vec3(0, base * 0.16f, 0) + randomInBall(rng) * 5.0f, to};
        drawLimb(b, arm, r0 * rng.range(0.3f, 0.42f), 2.2f, bark);
        skeleton.push_back(arm);
        // Pillars and thin roots that have not reached the ground yet.
        for (int k = rng.rangeInt(2, 4); k > 0; --k) {
            const vec3 at = pathPoint(arm, rng.range(0.35f, 1.0f)) + vec3(rng.range(-3, 3), 0, rng.range(-3, 3));
            const bool pillar = rng.chance(0.62f);
            const float r = pillar ? rng.range(1.2f, 3.6f) : 0.5f;
            const vec3 foot(at.x + rng.range(-3, 3), pillar ? -5.0f : at.y * rng.range(0.25f, 0.7f), at.z + rng.range(-3, 3)), mid = glm::mix(at, foot, 0.5f) + vec3(rng.range(-1.5f, 1.5f), 0, rng.range(-1.5f, 1.5f));
            b.capsule(at, mid, r * 0.75f, r * 0.8f, bark), b.capsule(mid, foot, r * 0.8f, pillar ? r * 1.25f : 0.35f, bark);
            if (pillar && r > 2.0f) for (int s = 0; s < 3; ++s) {
                const float a = rng.range(0, 2 * PI);
                b.capsule(foot + vec3(0, 7, 0), foot + vec3(std::cos(a) * r * 2.6f, 2.0f, std::sin(a) * r * 2.6f), r * 0.5f, 0.7f, bark);
            }
        }
    }
    const auto lobes = scatterPuffs(rng, center, vec3(crown, dome, crown), vec2(12.0f, 19.0f), 0.42f, -0.3f, 0.72f, static_cast<int>(crown * crown / 130.0f));
    drawLobes(b, rng, lobes, skeleton, center, vec3(crown, dome, crown), bark, tones, st);
    epiphytes(b, rng, skeleton, rng.rangeInt(4, 9), c.mat("rosette", "jungle_leaves_light"), c.mat("moss", "moss"), c.mat("bloom", "orchid"));
    return b.build();
}

// Tree fern: a shaggy stem, on top a wide wheel of arching fronds, in its middle the young ones still rolled up.
VoxelModel treeFern(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stem = c.mat("bark", "fern_trunk"), leaf = c.mat("leaves", "tree_fern"), leafAlt = c.mat("leavesAlt", "tree_fern_light"), dry = c.mat("dry", "palm_dry");
    const float height = c.lenRange("height", 15, 65), len = c.lenRange("frond", 18, 29), r0 = rng.range(1.1f, 1.9f);
    const int ext = static_cast<int>(len + height * 0.2f) + 8;
    ModelBuilder b({-ext, -6, -ext}, {ext, static_cast<int>(height + len * 0.8f) + 6, ext}, c.scale);
    const vec3 top(rng.range(-0.15f, 0.15f) * height, height, rng.range(-0.15f, 0.15f) * height), mid = top * vec3(0.25f, 0.5f, 0.25f);
    b.capsule(vec3(0, -4, 0), mid, r0 * 1.5f, r0, stem), b.capsule(mid, top, r0, r0 * 1.1f, stem);
    for (int i = static_cast<int>(height * 1.2f); i > 0; --i) { // shaggy: stubs of old stalks
        const float t = rng.uniform(), a = rng.range(0, 2 * PI);
        const vec3 p = t < 0.5f ? glm::mix(vec3(0), mid, t * 2) : glm::mix(mid, top, t * 2 - 1);
        b.capsule(p, p + vec3(std::cos(a) * (r0 + 0.9f), -1.2f, std::sin(a) * (r0 + 0.9f)), 0.5f, 0.4f, rng.chance(0.3f) ? dry : stem, true);
    }
    const int fronds = rng.rangeInt(12, 18);
    const float a0 = rng.range(0, 2 * PI);
    for (int i = 0; i < fronds; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(fronds - 1), elev = glm::mix(-0.1f, 1.0f, t);
        const bool old = i < 2 && height > 25.0f;
        frond(b, rng, top + vec3(0, 0.8f, 0), a0 + i * GOLDEN, old ? -0.9f : elev, len * rng.range(0.85f, 1.05f), old ? 0.05f : 0.3f + 0.3f * elev, len * 0.24f, old ? dry : c.mat("rib", "tree_fern_light"), old ? dry : leaf, old ? dry : leafAlt);
    }
    for (int i = rng.rangeInt(1, 3); i > 0; --i) { // crozier
        const vec3 q = top + vec3(rng.range(-1.5f, 1.5f), rng.range(5.0f, 8.0f), rng.range(-1.5f, 1.5f));
        b.capsule(top, q, 0.5f, 0.45f, leafAlt), b.blob(q + vec3(0.8f, 0.2f, 0), vec3(1.1f, 1.1f, 0.6f), leafAlt, 0.0f, 0.1f, rng.next(), false);
    }
    return b.build();
}

// Bamboo: a clump of jointed culms that lean apart and nod, fine leaves in tufts on the upper half.
VoxelModel bamboo(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId culm = c.mat("culm", "bamboo"), joint = c.mat("joint", "bamboo_joint"), old = c.mat("old", "bamboo_old"), leaf = c.mat("leaves", "bamboo_leaves"), leafAlt = c.mat("leavesAlt", "bamboo_leaves_light");
    const float height = c.lenRange("height", 70, 135), spread = c.lenRange("spread", 8, 15);
    const int ext = static_cast<int>(spread + height * 0.42f) + 14;
    ModelBuilder b({-ext, -5, -ext}, {ext, static_cast<int>(height) + 12, ext}, c.scale);
    const int culms = rng.rangeInt(10, 18);
    for (int i = 0; i < culms; ++i) {
        const float a = i * GOLDEN + rng.range(-0.3f, 0.3f), q = spread * std::sqrt((i + 0.5f) / culms), h = height * rng.range(0.6f, 1.0f);
        const vec3 out(std::cos(a), 0, std::sin(a)), foot = out * q;
        const float lean = h * rng.range(0.03f, 0.12f), nod = h * rng.range(0.05f, 0.2f);
        const auto at = [&](float t) { return foot + out * (lean * t + nod * t * t * t) + vec3(0, h * t * (1.0f - 0.07f * t * t), 0); };
        const MaterialId m = rng.chance(0.15f) ? old : culm;
        const float node = rng.range(4.0f, 5.5f);
        const int n = static_cast<int>(h / node);
        for (int k = 0; k < n; ++k) {
            const float t0 = static_cast<float>(k) / n, t1 = static_cast<float>(k + 1) / n, r = glm::mix(0.85f, 0.4f, t0);
            b.capsule(at(t0) - vec3(0, k ? 0 : 4, 0), at(t1), r, r, m);
            b.set(ivec3(glm::floor(at(t1))), joint);
            if (t1 < 0.38f || !rng.chance(0.75f)) continue;
            const vec3 d = dirFromAngles(rng.range(0, 2 * PI), rng.range(0.1f, 0.7f)), tip = at(t1) + d * rng.range(4.0f, 9.0f);
            b.capsule(at(t1), tip, 0.35f, 0.3f, m, true);
            for (int l = rng.rangeInt(5, 9); l > 0; --l) { // drooping blades
                const vec3 s = glm::mix(at(t1), tip, rng.range(0.4f, 1.1f)), e = dirFromAngles(rng.range(0, 2 * PI), rng.range(-0.8f, 0.2f));
                b.capsule(s, s + e * rng.range(2.0f, 3.6f), 0.5f, 0.35f, rng.chance(0.35f) ? leafAlt : leaf, true);
            }
        }
    }
    return b.build();
}

// Great-leaved herb (banana, heliconia): paddles on long stalks, split at the edge by the wind, a hanging or upright bloom.
VoxelModel paddleHerb(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stalk = c.mat("stalk", "banana_stalk"), leaf = c.mat("leaves", "banana_leaves"), leafAlt = c.mat("leavesAlt", "banana_leaves_light"), bloom = c.mat("bloom", "heliconia");
    const float size = c.lenRange("size", 12, 30);
    const int ext = static_cast<int>(size * 1.5f) + 8;
    ModelBuilder b({-ext, -4, -ext}, {ext, static_cast<int>(size * 2.3f) + 8, ext}, c.scale);
    const int stems = rng.rangeInt(1, 3);
    for (int s = 0; s < stems; ++s) {
        const float a0 = rng.range(0, 2 * PI), off = s ? size * 0.4f : 0.0f, h = size * rng.range(0.45f, 0.95f) * (s ? 0.75f : 1.0f);
        const vec3 foot(std::cos(a0) * off, 0, std::sin(a0) * off), top = foot + vec3(rng.range(-1, 1), h, rng.range(-1, 1));
        b.capsule(foot - vec3(0, 3, 0), top, size * 0.055f + 0.5f, size * 0.04f + 0.4f, stalk);
        const int leaves = rng.rangeInt(6, 9);
        for (int i = 0; i < leaves; ++i) {
            const float az = a0 + i * GOLDEN, el = glm::mix(0.35f, 1.3f, static_cast<float>(i) / leaves), len = size * rng.range(0.85f, 1.15f), droop = 0.55f + 0.25f * std::cos(el);
            const vec3 out(std::cos(az), 0, std::sin(az)), side(-out.z, 0, out.x);
            const auto at = [&](float t) { return top + out * len * std::cos(el) * t * 1.05f + vec3(0, len * (std::sin(el) * t - droop * t * t), 0); };
            const float width = len * 0.2f;
            for (float t = 0.0f; t <= 1.0f; t += 0.55f / len) {
                const vec3 p = at(t);
                b.set(ivec3(glm::floor(p)), t < 0.25f ? stalk : leafAlt);
                if (t < 0.22f) continue;
                const float w = width * std::pow(std::sin(PI * std::clamp((t - 0.2f) / 0.82f, 0.0f, 1.0f)), 0.55f);
                const bool torn = hashToFloat(hash3(static_cast<i64>(t * len / 1.6f), i, s, 77)) < 0.16f;
                for (int g = -1; g <= 1; g += 2) {
                    if (torn && w > 1.5f) continue;
                    const vec3 e = p + side * (w * static_cast<float>(g)) + vec3(0, -0.22f * w, 0); // blade folds down from the rib
                    b.capsule(p, e, 0.45f, 0.4f, static_cast<int>(t * len / 2.2f) % 4 == 0 ? leafAlt : leaf, true);
                }
            }
        }
        if (rng.chance(c.num("flowers", 0.55f))) {
            const float az = rng.range(0, 2 * PI);
            const vec3 q = top + vec3(std::cos(az) * size * 0.22f, size * 0.3f, std::sin(az) * size * 0.22f);
            b.capsule(top, q, 0.5f, 0.5f, stalk);
            for (int k = 0; k < 6; ++k) {
                const vec3 p = q - vec3(0, k * 1.3f, 0);
                b.capsule(p, p + vec3(std::cos(az + (k & 1 ? 1.2f : -1.2f)) * 2.2f, 0.9f, std::sin(az + (k & 1 ? 1.2f : -1.2f)) * 2.2f), 0.7f, 0.4f, bloom);
            }
        }
    }
    return b.build();
}

// Skeleton of a tree that died standing in the dry air.
VoxelModel deadTree(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("wood", "bleached_wood");
    const float height = c.lenRange("height", 25, 60), r0 = c.lenRange("trunkRadius", 0.9f, 1.9f);
    const int ext = static_cast<int>(height * 0.8f) + 8;
    ModelBuilder b({-ext, -6, -ext}, {ext, static_cast<int>(height * 1.2f) + 8, ext}, c.scale);
    const auto grow = [&](auto&& self, vec3 from, vec3 dir, float len, float r, int depth) -> void {
        const vec3 mid = from + dir * len * 0.5f + randomInBall(rng) * len * 0.12f, to = from + glm::normalize(dir + randomInBall(rng) * 0.25f) * len;
        b.capsule(from, mid, r, r * 0.85f, wood), b.capsule(mid, to, r * 0.85f, r * 0.6f, wood);
        if (depth == 0) return;
        for (int k = rng.rangeInt(2, 3); k > 0; --k) self(self, glm::mix(mid, to, rng.range(0.2f, 1.0f)), glm::normalize(dir + randomInBall(rng) * 1.2f + vec3(0, 0.25f, 0)), len * rng.range(0.5f, 0.75f), std::max(r * 0.5f, 0.5f), depth - 1);
    };
    roots(b, rng, r0, wood);
    grow(grow, vec3(0, -3, 0), glm::normalize(vec3(rng.range(-0.25f, 0.25f), 1, rng.range(-0.25f, 0.25f))), height * 0.45f, r0, 3);
    return b.build();
}

} // namespace

GenFn junglePlantGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {
        {"jungle_giant", jungleGiant}, {"banyan", banyan}, {"tree_fern", treeFern}, {"bamboo", bamboo}, {"paddle_herb", paddleHerb}, {"dead_tree", deadTree},
    };
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
