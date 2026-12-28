// Mirror lake (D-H19), a wonder: a perfectly still lake under a glowing sky of crystals, on its island a single white tree.
// See Wonders.hpp; the hall with the watertight basin is CaveForm::Type::LakeHall, here come the water, the island, the
// tree and the stepping stones. Lengths in voxels, frame: x towards the two passages, y up from the shore, z across.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vox {
namespace {
constexpr float PI = std::numbers::pi_v<float>;
constexpr float LEVEL = MirrorPlan::LEVEL;
constexpr float ISLAND = 78.0f, CROWN = 13.0f; // radius and height of the island
constexpr float STONE = 20.0f;                 // from one stepping stone to the next

float sq(float x) { return x * x; }

// Top of the island, falls off below the water.
float islandTop(vec3 p, u64 seed) {
    const float wide = ISLAND * (1.0f + 0.16f * valueNoise3(vec3(p.x * 0.017f, 0.5f, p.z * 0.017f), seed + 21));
    return CROWN - (CROWN - LEVEL) * (sq(p.x) + sq(p.z)) / sq(wide) + 1.2f * valueNoise3(vec3(p.x * 0.07f, 0.5f, p.z * 0.07f), seed + 22);
}

// Middle line of the stepping stones, from the shore at -x to the island.
float stoneLine(float x, const Wonder& w) { return w.turn * 34.0f * std::sin(PI * std::clamp((-x - ISLAND) / (w.form->w - ISLAND), 0.0f, 1.0f)); }

void limb(std::vector<RootPiece>& out, std::vector<vec4> path, RootPiece::Kind kind, u32 id) {
    float s = 0.0f;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        const vec3 a(path[i]), b(path[i + 1]);
        out.push_back({a, b, path[i].w, path[i + 1].w, s, {1, 0, 0}, kind, id});
        s += glm::length(b - a);
    }
}
// Quadratic curve with radii.
std::vector<vec4> bow(vec4 a, vec4 b, vec4 c, int n) {
    std::vector<vec4> out;
    for (int i = 0; i <= n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        out.push_back(glm::mix(glm::mix(a, b, t), glm::mix(b, c, t), t));
    }
    return out;
}
} // namespace

float hallRadius(const CaveForm& f, float angle) { return f.a * (1.0f + 0.05f * std::sin(angle * 3.0f + 6.0f * f.k[0]) + 0.03f * std::sin(angle * 7.0f + 6.0f * f.k[1])); }

// Height of the solid ground under and around the lake; `past` = how far inside the shoreline (> 0 = lake).
float mirrorLakeFloor(const CaveForm& f, vec3 q, float& past) {
    const float ang = std::atan2(q.z, q.x);
    const float shore = f.w * (1.0f + 0.045f * std::sin(ang * 3.0f + 6.0f * f.k[2]) + 0.03f * std::sin(ang * 5.0f + 6.0f * f.k[3]));
    past = shore - std::sqrt(sq(q.x) + sq(q.z));
    if (past <= 0.0f) return std::min(LEVEL + 0.5f - 0.22f * past, 0.0f);
    return LEVEL + 0.5f - MirrorPlan::DEEP * (1.0f - std::exp(-past / 75.0f));
}

void layMirrorLake(Wonder& w, const CaveForm&) {
    Rng rng(hashCombine(w.seed, 0x4111));
    using K = RootPiece::Kind;
    auto& out = w.roots;
    u32 id = 1;
    w.turn = rng.chance(0.5f) ? 1.0f : -1.0f;
    // Trunk: slightly bent, forks into boughs that spread wide and sink at their ends.
    const float lean = rng.uniform() * 2.0f * PI, bend = rng.range(6.0f, 13.0f), tall = rng.range(92.0f, 108.0f);
    const vec3 way(std::cos(lean), 0.0f, std::sin(lean));
    const auto trunk = bow({0, CROWN - 8.0f, 0, 16.0f}, vec4(way * bend + vec3(0, 0.55f * tall, 0), 9.0f), vec4(way * bend * 0.3f + vec3(0, tall, 0), 8.0f), 8);
    limb(out, trunk, K::Root, id++);
    auto leaves = [&](vec3 at, float r) { w.leaves.push_back(vec4(at, r)); };
    constexpr int BOUGHS = 8;
    for (int i = 0; i < BOUGHS; ++i) {
        const float a = (i + rng.range(-0.25f, 0.25f)) * 2.0f * PI / BOUGHS, from = i % 2 ? rng.range(0.8f, 0.98f) : rng.range(0.6f, 0.78f);
        const vec4 base = trunk[static_cast<size_t>(from * 8.0f)];
        const float reach = i % 2 ? rng.range(52.0f, 74.0f) : rng.range(82.0f, 104.0f), top = tall + (i % 2 ? rng.range(42.0f, 62.0f) : rng.range(12.0f, 34.0f));
        const vec3 dir(std::cos(a), 0.0f, std::sin(a)), across(-dir.z, 0.0f, dir.x);
        const auto bough = bow(vec4(vec3(base), 6.5f), vec4(dir * (0.45f * reach) + vec3(0, top + 10.0f, 0) + across * rng.range(-9.0f, 9.0f), 4.6f), vec4(dir * reach + vec3(0, top - 8.0f, 0), 2.0f), 7);
        limb(out, bough, K::Root, id++);
        leaves(vec3(bough.back()), rng.range(18.0f, 24.0f));
        for (int k = 0; k < 4; ++k) {
            const vec4 fork = bough[static_cast<size_t>(3 + k)];
            const float side = k % 2 ? 1.0f : -1.0f, l = rng.range(24.0f, 40.0f);
            const vec3 tip = vec3(fork) + across * side * l + dir * rng.range(2.0f, 14.0f) + vec3(0, rng.range(-4.0f, 14.0f), 0);
            limb(out, bow({vec3(fork), fork.w * 0.7f}, vec4(glm::mix(vec3(fork), tip, 0.5f) + vec3(0, 7, 0), 2.2f), vec4(tip, 1.2f), 4), K::Root, id++);
            leaves(tip, rng.range(15.0f, 22.0f));
        }
    }
    leaves(vec3(trunk.back()) + vec3(0, 50, 0), 26.0f);
    limb(out, bow(trunk.back(), vec4(vec3(trunk.back()) + vec3(5, 25, 3), 5.0f), vec4(vec3(trunk.back()) + vec3(0, 50, 0), 2.0f), 4), K::Root, id++);
    // Strands of leaves hang from the clusters.
    const size_t clusters = w.leaves.size();
    for (size_t i = 0; i < clusters; ++i) {
        const vec4 c = w.leaves[i];
        const int n = 4 + static_cast<int>(rng.uniform() * 4.0f);
        for (int k = 0; k < n; ++k) {
            const float a = rng.uniform() * 2.0f * PI, r = c.w * std::sqrt(rng.uniform()) * 0.95f;
            const vec3 at(c.x + std::cos(a) * r, c.y - 0.3f * c.w, c.z + std::sin(a) * r);
            const float drop = std::min(rng.range(20.0f, 62.0f), at.y - 38.0f); // one can walk below
            if (drop < 8.0f) continue;
            limb(out, {vec4(at, 1.0f), vec4(at - vec3(rng.range(-2.0f, 2.0f), drop, rng.range(-2.0f, 2.0f)), 0.8f)}, K::Hair, id++);
        }
    }
    // Roots over the island and down into the water.
    for (int i = 0; i < 9; ++i) {
        const float a = (i + rng.range(-0.3f, 0.3f)) * 2.0f * PI / 9.0f, swing = rng.range(-0.5f, 0.5f), far = rng.range(48.0f, 96.0f), r = rng.range(5.0f, 8.0f);
        std::vector<vec4> path{{0.0f, CROWN + 14.0f, 0.0f, r + 3.0f}};
        for (int k = 1; k <= 6; ++k) {
            const float t = k / 6.0f, d = 12.0f + (far - 12.0f) * t, at = a + swing * t;
            const vec3 p(std::cos(at) * d, 0.0f, std::sin(at) * d);
            path.push_back(vec4(p.x, islandTop(p, w.seed) + 0.5f * (1.0f - t) - 0.6f, p.z, glm::mix(r, 1.6f, t)));
        }
        limb(out, path, K::Guide, id++);
    }
}

dvec3 mirrorLakeSpot(const Wonder& w, float t) {
    const float x = glm::mix(-w.form->w - 25.0f, -30.0f, t);
    const vec3 q(x, 0.0f, stoneLine(x, w));
    return w.origin + dvec3(q.x * w.along.x - q.z * w.along.y, q.y, q.x * w.along.y + q.z * w.along.x);
}

dvec3 mirrorLakeStone(const Wonder& w) {
    vec3 best(0.0f);
    float most = -1e9f;
    for (int k = 0; k < 24; ++k) { // first where one comes ashore, then around the tree
        const float a = PI * (1.0f + (k & 1 ? -1.0f : 1.0f) * static_cast<float>((k + 1) / 2) / 12.0f);
        vec3 q(std::cos(a) * 40.0f, 0.0f, std::sin(a) * 40.0f);
        q.y = std::ceil(islandTop(q, w.seed));
        float room = 5.0f;
        for (const RootPiece& r : w.roots) {
            const vec3 d = r.b - r.a;
            const float h = std::clamp(glm::dot(q - r.a, d) / std::max(glm::dot(d, d), 1e-3f), 0.0f, 1.0f);
            room = std::min(room, glm::length(q - r.a - d * h) - glm::mix(r.ra, r.rb, h));
        }
        if (room > most) most = room, best = q;
    }
    return w.origin + dvec3(best.x * w.along.x - best.z * w.along.y, best.y, best.x * w.along.y + best.z * w.along.x);
}

void drawMirrorLake(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const LakeStyle& m, const MaterialRegistry& mats) {
    constexpr int N = CHUNK_SIZE, B = 8;
    const CaveForm& f = *w.form;
    const float step = static_cast<float>(1 << level), half = 0.5f * N * step;
    const vec3 center = w.local(dvec3(origin) + dvec3(half));
    if (glm::length(vec2(center.x, center.z)) > f.w * 1.08f + 42.0f + 1.5f * half || center.y + half < LEVEL - MirrorPlan::DEEP - 12.0f || center.y - half > 0.6f * f.h) return;
    thread_local std::vector<const RootPiece*> chunk, near;
    thread_local std::vector<vec4> clumps;
    auto gather = [](const auto& from, std::vector<const RootPiece*>& to, vec3 c, float r) {
        to.clear();
        for (const auto& it : from) {
            const RootPiece* q;
            if constexpr (std::is_pointer_v<std::decay_t<decltype(it)>>) q = it;
            else q = &it;
            const vec3 d = q->b - q->a;
            const float h = std::clamp(glm::dot(c - q->a, d) / glm::dot(d, d), 0.0f, 1.0f);
            if (glm::length(c - q->a - d * h) < r + 1.2f * std::max(q->ra, q->rb) + 5.0f) to.push_back(q);
        }
    };
    gather(w.roots, chunk, center, half * 1.7321f);
    const float reach = static_cast<float>(B) * step * 0.87f; // half diagonal of a block
    for (int bz = 0; bz < N; bz += B) for (int by = 0; by < N; by += B) for (int bx = 0; bx < N; bx += B) {
        const vec3 c = w.local(dvec3(origin) + (dvec3(bx, by, bz) + 0.5 * B) * static_cast<double>(step));
        gather(chunk, near, c, reach);
        clumps.clear();
        for (const vec4& l : w.leaves) if (glm::length(vec3(l) - c) < l.w * 1.3f + reach) clumps.push_back(l);
        for (int z = bz; z < bz + B; ++z) for (int x = bx; x < bx + B; ++x) {
            const vec3 foot = w.local(dvec3(origin) + (dvec3(x, 0, z) + 0.5) * static_cast<double>(step));
            float past = 0.0f;
            const float bed = mirrorLakeFloor(f, foot, past), d = std::sqrt(sq(foot.x) + sq(foot.z));
            if (past < -40.0f) continue;
            const float wall = sq(sq(d / (hallRadius(f, std::atan2(foot.z, foot.x)) - 22.0f))); // clear of the dome
            const float island = d < 2.2f * ISLAND ? islandTop(foot, w.seed) : -1e6f;
            // Flat stones in the water lead to the island.
            float stone = -1.0f;
            if (foot.x < -0.8f * ISLAND && past > -12.0f && std::abs(foot.z) < 60.0f) {
                const float cell = std::floor(foot.x / STONE);
                const u64 h = hash3(static_cast<i64>(cell), 5, 0, w.seed);
                const float mx = (cell + 0.5f) * STONE, mz = stoneLine(mx, w) + 3.0f * (hashToFloat(h) - 0.5f);
                const float a = std::atan2(foot.z - mz, foot.x - mx), r = 8.2f + 1.0f * std::sin(3.0f * a + 6.0f * hashToFloat(hashCombine(h, 1)));
                stone = r - std::sqrt(sq(foot.x - mx) + sq(foot.z - mz));
            }
            for (int y = by; y < by + B; ++y) {
                const vec3 p(foot.x, foot.y + (static_cast<float>(y)) * step, foot.z);
                MaterialId& v = ws[voxelIndex(x, y, z)];
                if (p.y > 0.6f * f.h) continue;
                if (p.y < bed) { // the ground itself: pale sinter along the shore
                    const bool hole = (v == AIR || mats.isLiquid(v)) && p.y < LEVEL && p.y > bed - 8.0f; // the caves are cut on a coarser raster: keep it tight
                    if (hole) v = m.bed;
                    else if (p.y < bed - std::max(3.0f, step) || v == AIR) continue;
                    if (past > -7.0f - 4.0f * valueNoise3(vec3(p.x * 0.05f, 0.5f, p.z * 0.05f), w.seed + 23)) v = past < 26.0f + 14.0f * valueNoise3(vec3(p.x * 0.03f, 0.5f, p.z * 0.03f), w.seed + 24) ? m.shore : m.bed;
                    continue;
                }
                if (past > 0.0f) v = p.y < LEVEL ? m.water : AIR; // nothing breaks the surface
                else if (v != AIR && (p.y > 0.0f || mats.isPlant(v) || mats.isWater(v)) && wall + sq(p.y / (0.92f * f.h)) < 1.0f) v = AIR; // a bare shore: no dripstones or pools
                if (p.y < island) {
                    const float under = island - p.y;
                    v = under > std::max(2.5f, step) ? m.rock : p.y < LEVEL + 1.5f ? m.shore : m.turf;
                } else if (p.y < LEVEL && p.y + step >= LEVEL && past > 4.0f && d < 2.6f * ISLAND && level == 0) { // fallen leaves drift on the water
                    if (hashToFloat(hash3(static_cast<i64>(std::floor(p.x)), 9, static_cast<i64>(std::floor(p.z)), w.seed)) < 0.012f * std::exp(-sq((d - ISLAND) / 70.0f))) v = m.leaf;
                } else if (level == 0 && p.y < island + 1.0f && p.y > LEVEL + 1.0f && hashToFloat(hash3(static_cast<i64>(std::floor(p.x)), 11, static_cast<i64>(std::floor(p.z)), w.seed)) < 0.05f)
                    v = m.petal;
                if (stone > 0.0f && p.y < 0.0f) v = p.y < -1.0f * step && stone < 1.2f ? m.rock : m.stone;
                // The tree.
                float wood = -1.0f;
                bool strand = false;
                for (const RootPiece* r : near) {
                    const vec3 e = r->b - r->a;
                    const float t = std::clamp(glm::dot(p - r->a, e) / glm::dot(e, e), 0.0f, 1.0f), l = glm::length(p - r->a - e * t), radius = glm::mix(r->ra, r->rb, t);
                    if (r->kind == RootPiece::Kind::Hair) {
                        if (l < std::max(radius, 0.45f * step)) strand = true;
                        continue;
                    }
                    const float ridge = radius > 4.0f ? 0.07f * radius * std::sin(5.0f * std::atan2(p.z - r->a.z, p.x - r->a.x) + 0.05f * p.y) : 0.0f;
                    wood = std::max(wood, std::max(radius + ridge, 0.5f * step) - l);
                }
                if (wood > 0.0f) {
                    v = wood < std::max(1.2f, step) && valueNoise3(vec3(p.x * 0.12f, p.y * 0.5f, p.z * 0.12f), w.seed + 25) > 0.52f ? m.barkDark : m.bark;
                    continue;
                }
                if (v != AIR) continue;
                float best = 1.0f;
                for (const vec4& l : clumps) best = std::min(best, (sq(p.x - l.x) + sq((p.y - l.y) * 1.45f) + sq(p.z - l.z)) / sq(l.w));
                if (best < 1.0f || strand) {
                    // Small tufts with air between them, thinner towards the outside.
                    const float tuft = valueNoise3(p * 0.21f, w.seed + 26) + 0.5f * valueNoise3(p * 0.47f, w.seed + 27);
                    const u64 h = hash3(static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.y)), static_cast<i64>(std::floor(p.z)), w.seed);
                    if (strand ? hashToFloat(h) < 0.65f : tuft > 0.1f + 0.4f * best) v = hashToFloat(hashCombine(h, 2)) < (strand ? 0.45f : 0.22f) ? m.leaf : m.leafDim;
                }
            }
        }
    }
}

} // namespace vox
