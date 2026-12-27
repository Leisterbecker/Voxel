// Trees of crests and rare places (D-G50): low, crooked trees with an open crown, bare skeletons of conifers.
// Design units of 0.1 m, see GeneratorKit.hpp.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

// A tree that wind and thin soil have kept low: the stem bends again and again, few thick limbs reach out, the leaves sit in
// flat pads at their ends, so the wood stays in sight.
VoxelModel crookedTree(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "oak_bark"), barkDark = c.mat("barkDark", "oak_bark_dark"), moss = c.mat("moss", "moss");
    const LeafTones tones = leafTones(c, "oak_leaves", "oak_leaves_dark", "oak_leaves_light");
    const float height = c.lenRange("height", 40, 75), r0 = c.lenRange("trunkRadius", 2.0f, 3.8f), reach = height * c.rangeParam("spread", 0.5f, 0.8f), mossy = c.num("mossAmount", 0.3f);
    const float pad = c.num("pads", 1.0f);
    const int ext = extentFor(reach * 1.7f + 6.0f);
    ModelBuilder b({-ext, -8, -ext}, {ext, static_cast<int>(height * 1.35f) + 8, ext}, c.scale);
    const u64 seed = rng.next();
    const float lee = rng.range(0, 2 * PI); // the wind has pushed it over to one side
    struct Limb { vec3 at, dir; float len, r; int depth; };
    std::vector<Limb> todo;
    const int stems = rng.chance(0.3f) ? 2 : 1;
    for (int i = 0; i < stems; ++i)
        todo.push_back({vec3(i * 2.0f, -6, 0), glm::normalize(vec3(std::cos(lee + i * 2.2f) * 0.4f, 1, std::sin(lee + i * 2.2f) * 0.4f)), height * (stems > 1 ? 0.5f : 0.6f) + 6, r0 * (stems > 1 ? 0.75f : 1.0f), 0});
    std::vector<vec4> pads;
    for (size_t k = 0; k < todo.size() && k < 60; ++k) {
        Limb l = todo[k];
        const int n = std::max(4, static_cast<int>(l.len / 3.2f));
        for (int i = 0; i < n; ++i) {
            const vec3 next = l.at + l.dir * (l.len / n);
            const float r = l.r * (l.depth ? 1.0f : 1.0f + 0.9f * std::exp(-std::max(l.at.y + 3.0f, 0.0f) / 4.0f));
            b.capsule(l.at, next, r, r * 0.94f, rng.chance(0.3f) ? barkDark : bark, l.depth > 0);
            if (l.depth == 0 && i > 1 && rng.chance(0.2f)) b.blob(next, vec3(r * 1.25f), bark, 0.2f, 0.7f, rng.next(), true, 0.1f); // burls
            l.at = next, l.r *= l.depth ? 0.92f : 0.95f;
            const vec3 bend(rng.range(-1, 1), rng.range(-0.35f, 0.45f), rng.range(-1, 1));
            l.dir = glm::normalize(l.dir + bend * (l.depth ? 0.42f : 0.5f) + vec3(std::cos(lee) * 0.06f, 0.05f, std::sin(lee) * 0.06f));
            if (l.depth == 0 && i > n / 3 && rng.chance(0.42f)) { // limbs leave the stem almost level
                const float a = rng.range(0, 2 * PI);
                todo.push_back({l.at, glm::normalize(vec3(std::cos(a), rng.range(0.1f, 0.55f), std::sin(a))), reach * rng.range(0.55f, 1.0f), l.r * 0.6f, 1});
            }
        }
        if (l.depth < 2)
            for (int i = rng.rangeInt(2, 3); i > 0; --i) {
                const float a = rng.range(0, 2 * PI);
                todo.push_back({l.at, glm::normalize(l.dir * 0.8f + vec3(std::cos(a), 0.25f, std::sin(a)) * 0.9f), (l.depth ? 0.35f : 0.75f) * reach * rng.range(0.6f, 1.0f), std::max(l.r * 0.72f, 0.45f), l.depth + 1});
            }
        else pads.push_back(vec4(l.at + vec3(0, 1, 0), rng.range(3.6f, 6.2f) * pad));
    }
    for (const vec4& p : pads) {
        const vec3 at(p);
        for (int i = 0; i < 9; ++i) { // a flat cushion of small tufts
            const float a = i * 2.4f + p.x, q = p.w * std::sqrt((i + 0.4f) / 9.0f);
            const vec3 o = at + vec3(std::cos(a) * q, rng.range(-0.8f, 1.3f) - 0.12f * q, std::sin(a) * q);
            b.blob(o, vec3(rng.range(1.9f, 2.9f), rng.range(1.0f, 1.6f), rng.range(1.9f, 2.9f)), tones.pick(rng, std::clamp(o.y / height, 0.0f, 1.0f)), 0.35f, 0.5f, rng.next(), true, 0.3f);
        }
    }
    if (mossy > 0.0f) {
        mossTops(b, {-ext, -4, -ext}, {ext, static_cast<int>(height * 1.2f), ext}, bark, moss, mossy, seed);
        mossTops(b, {-ext, -4, -ext}, {ext, static_cast<int>(height * 1.2f), ext}, barkDark, moss, mossy, seed + 1);
    }
    return b.build();
}

// A conifer long dead: silver stem, whorls of thin, broken, drooping branches, a snapped top now and then.
VoxelModel coniferSkeleton(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("wood", "ghost_wood"), dark = c.mat("dark", "deadwood"), beard = c.mat("beard", "lichen");
    const float height = c.lenRange("height", 90, 190), r0 = height * rng.range(0.011f, 0.016f) + 0.6f, beards = c.num("beards", 0.5f);
    const float top = rng.chance(0.3f) ? height * rng.range(0.55f, 0.8f) : height;
    const int ext = static_cast<int>(height * 0.17f) + 7;
    ModelBuilder b({-ext, -5, -ext}, {ext + 1, static_cast<int>(height) + 5, ext + 1}, c.scale);
    const vec2 lean(rng.range(-0.05f, 0.05f), rng.range(-0.05f, 0.05f));
    const auto stem = [&](float y) { return vec3(lean.x * y, y, lean.y * y); };
    for (float y = -4; y < top; y += 4.0f) {
        const float t = std::max(y, 0.0f) / height;
        b.capsule(stem(y), stem(std::min(y + 4.0f, top)), r0 * (1.0f - 0.88f * t) + 0.25f + 1.2f * std::exp(-std::max(y, 0.0f) / 3.0f), r0 * (1.0f - 0.88f * t) + 0.22f, rng.chance(0.2f) ? dark : wood);
    }
    for (float y = height * rng.range(0.1f, 0.2f); y < top - 1; y += rng.range(2.6f, 5.0f)) {
        const float t = y / height, turn = rng.range(0, 2 * PI);
        const int n = rng.rangeInt(2, 5);
        for (int i = 0; i < n; ++i) {
            if (rng.chance(0.25f)) continue;
            const float a = turn + i * 2 * PI / n + rng.range(-0.3f, 0.3f), len = height * 0.145f * (1.08f - t) * rng.range(0.35f, 1.0f) + 1.5f;
            const vec3 d(std::cos(a), 0, std::sin(a)), from = stem(y), mid = from + d * len * 0.55f + vec3(0, -len * 0.12f, 0), end = from + d * len + vec3(0, -len * rng.range(0.2f, 0.5f), 0);
            b.capsule(from, mid, 0.45f, 0.35f, wood, true), b.capsule(mid, end, 0.35f, 0.28f, rng.chance(0.3f) ? dark : wood, true);
            for (const vec3& p : {mid, end})
                if (rng.chance(beards)) b.capsule(p, p - vec3(0, rng.range(1.0f, 4.5f), 0), 0.3f, 0.25f, beard, true);
        }
    }
    return b.build();
}

} // namespace

GenFn hillPlantGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {{"crooked_tree", crookedTree}, {"conifer_skeleton", coniferSkeleton}};
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
