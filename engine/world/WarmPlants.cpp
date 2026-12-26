// Plants of the warm climates (D-G42): palms, the trees and termite mounds of the savanna, and the evergreen trees and
// shrubs of the Mediterranean. Design units of 0.1 m, see GeneratorKit.hpp.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

constexpr float GOLDEN = 2.39996f;

float smoothstep(float a, float b, float v) {
    const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Rings and scars: every other course of the trunk darker, broken up around the stem.
void scarTrunk(ModelBuilder& b, vec3 lo, vec3 hi, MaterialId bark, MaterialId dark, float ring, float share, u64 seed) {
    b.edit(lo, hi, [&](vec3 p, MaterialId m) {
        if (m != bark) return m;
        const int row = static_cast<int>(std::floor(p.y / ring));
        const u64 h = hash3(static_cast<i64>(std::floor(p.x / 1.6f)) + row, row, static_cast<i64>(std::floor(p.z / 1.6f)), seed);
        return (row & 1) == 0 && hashToFloat(h) < share ? dark : m;
    });
}

// Coconut palm: a slender trunk that leaves the ground at a slant and bends up to the light, feather crown on top.
VoxelModel palmCoconut(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "palm_bark"), dark = c.mat("barkDark", "palm_bark_dark");
    const MaterialId leaf = c.mat("leaves", "palm_leaves"), leafAlt = c.mat("leavesAlt", "palm_leaves_light"), dry = c.mat("dry", "palm_dry");
    const float height = c.lenRange("height", 80, 150), r0 = c.lenRange("trunkRadius", 1.5f, 2.1f);
    const float lean = height * c.rangeParam("lean", 0.05f, 0.45f), len = c.lenRange("frond", 34, 46);
    const float az = rng.range(0, 2 * PI);
    const vec3 out(std::cos(az), 0, std::sin(az));
    const int ext = static_cast<int>(lean + len) + 10;
    ModelBuilder b({-ext, -8, -ext}, {ext, static_cast<int>(height + len * 0.8f) + 6, ext}, c.scale);
    std::vector<vec3> pts;
    const int n = 12;
    for (int i = 0; i <= n; ++i) { // slanting foot, upright top
        const float t = static_cast<float>(i) / n;
        pts.push_back(out * (lean * (1.0f - (1.0f - t) * (1.0f - t))) + vec3(0, height * (0.75f * t + 0.25f * t * t), 0));
    }
    b.capsule(vec3(0, -4, 0) - out, pts[1], r0 * 1.6f, r0 * 1.05f, bark); // swollen foot
    for (int i = 0; i < n; ++i) b.capsule(pts[i], pts[i + 1], glm::mix(r0, r0 * 0.68f, static_cast<float>(i) / n), glm::mix(r0, r0 * 0.68f, static_cast<float>(i + 1) / n), bark);
    scarTrunk(b, vec3(-ext, 0, -ext), vec3(ext, height, ext), bark, dark, 1.6f, 0.75f, rng.next());
    const vec3 top = pts.back() + vec3(0, 1, 0);
    b.blob(top, vec3(2.4f, 2.6f, 2.4f), dark, 0.2f, 0.4f, rng.next(), false);
    const int fronds = rng.rangeInt(18, 24);
    const float a0 = rng.range(0, 2 * PI);
    for (int i = 0; i < fronds; ++i) { // the oldest hang, the youngest stand upright
        const float t = (static_cast<float>(i) + rng.range(-0.3f, 0.3f)) / static_cast<float>(fronds - 1);
        const float elev = glm::mix(-0.35f, 1.25f, std::pow(std::clamp(t, 0.0f, 1.0f), 0.9f));
        const bool old = i < 3 && rng.chance(0.6f);
        frond(b, rng, top + vec3(0, 1.0f, 0), a0 + i * GOLDEN, elev, len * (t > 0.85f ? 0.7f : 1.0f) * rng.range(0.88f, 1.08f), 0.28f + 0.3f * rng.range(0.6f, 1.2f) + 0.35f * std::max(elev, 0.0f),
              len * 0.2f, old ? dry : c.mat("rib", "palm_rib"), old ? dry : leaf, old ? dry : leafAlt);
    }
    if (rng.chance(c.num("nuts", 0.8f)))
        for (int i = rng.rangeInt(4, 10); i > 0; --i) {
            const vec3 d = dirFromAngles(rng.range(0, 2 * PI), rng.range(-0.7f, -0.1f));
            b.blob(top + d * 3.4f, vec3(1.25f), rng.chance(0.4f) ? c.mat("nutOld", "coconut") : c.mat("nut", "coconut_green"), 0.0f, 0.1f, rng.next(), false);
        }
    return b.build();
}

// Date palm: a stout, upright column rough with old leaf bases, a dense ball of stiff grey-green fronds, dates in heavy
// bunches; wild ones keep a skirt of dead fronds and send up side shoots.
VoxelModel palmDate(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "palm_bark"), dark = c.mat("barkDark", "palm_bark_dark");
    const MaterialId leaf = c.mat("leaves", "date_leaves"), leafAlt = c.mat("leavesAlt", "date_leaves_light"), dry = c.mat("dry", "palm_dry"), dates = c.mat("dates", "dates");
    const float height = c.lenRange("height", 70, 130), r0 = c.lenRange("trunkRadius", 2.2f, 2.9f), len = c.lenRange("frond", 28, 38);
    const int ext = static_cast<int>(len + 26);
    ModelBuilder b({-ext, -8, -ext}, {ext, static_cast<int>(height + len) + 6, ext}, c.scale);
    struct Stem { vec3 foot, top; float r, len; };
    std::vector<Stem> stems{{vec3(0), vec3(rng.range(-6, 6), height, rng.range(-6, 6)), r0, len}};
    for (int i = rng.chance(c.num("shoots", 0.45f)) ? rng.rangeInt(1, 3) : 0; i > 0; --i) {
        const float az = rng.range(0, 2 * PI), h = height * rng.range(0.06f, 0.5f);
        const vec3 o(std::cos(az), 0, std::sin(az));
        stems.push_back({o * r0 * 1.6f, o * (r0 * 2.0f + h * 0.22f) + vec3(0, h, 0), r0 * 0.85f, len * rng.range(0.6f, 0.85f)});
    }
    for (const Stem& s : stems) {
        const vec3 mid = glm::mix(s.foot, s.top, 0.5f) + (s.top - s.foot) * vec3(-0.12f, 0, -0.12f);
        b.capsule(s.foot - vec3(0, 4, 0), mid, s.r * 1.25f, s.r, bark), b.capsule(mid, s.top, s.r, s.r * 0.95f, bark);
        const u64 seed = rng.next();
        for (float y = s.r; y < s.top.y; y += 2.2f) { // stubs of old fronds
            const vec3 p = y < mid.y ? glm::mix(s.foot, mid, y / std::max(mid.y, 1.0f)) : glm::mix(mid, s.top, (y - mid.y) / std::max(s.top.y - mid.y, 1.0f));
            for (int k = 0; k < 6; ++k) {
                const float a = k * PI / 3.0f + y * 0.9f;
                if (hashToFloat(hash3(k, static_cast<i64>(y), 3, seed)) < 0.75f)
                    b.capsule(p + vec3(std::cos(a), 0, std::sin(a)) * s.r * 0.7f, p + vec3(std::cos(a) * (s.r + 0.9f), 1.0f, std::sin(a) * (s.r + 0.9f)), 0.7f, 0.5f, dark);
            }
        }
        const float a0 = rng.range(0, 2 * PI);
        if (rng.chance(c.num("skirt", 0.5f)))
            for (int i = rng.rangeInt(7, 14); i > 0; --i) frond(b, rng, s.top - vec3(0, rng.range(0.0f, 4.0f), 0), rng.range(0, 2 * PI), rng.range(-1.35f, -0.9f), s.len * rng.range(0.55f, 0.8f), 0.1f, s.len * 0.1f, dry, dry, dry);
        const int fronds = rng.rangeInt(30, 40);
        for (int i = 0; i < fronds; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(fronds - 1);
            const float elev = glm::mix(-0.55f, 1.35f, t);
            frond(b, rng, s.top, a0 + i * GOLDEN, elev, s.len * rng.range(0.85f, 1.05f), 0.16f + 0.3f * std::max(std::cos(elev), 0.0f) * rng.range(0.6f, 1.2f), s.len * 0.15f, c.mat("rib", "palm_rib"), leaf, leafAlt);
        }
        if (s.top.y > 40.0f && rng.chance(c.num("fruit", 0.7f)))
            for (int i = rng.rangeInt(3, 6); i > 0; --i) {
                const float a = rng.range(0, 2 * PI);
                const vec3 p = s.top + vec3(std::cos(a) * 6.0f, 0.5f, std::sin(a) * 6.0f), q = p + vec3(std::cos(a) * 2.0f, -6.0f, std::sin(a) * 2.0f);
                b.capsule(s.top, p, 0.5f, 0.5f, dates), b.capsule(p, q, 0.6f, 0.6f, dates);
                b.blob(q, vec3(1.7f, 3.2f, 1.7f), dates, 0.35f, 0.6f, rng.next(), false, 0.3f);
            }
    }
    return b.build();
}

// Dwarf fan palm: a clump of short stems, each leaf a fan of stiff spikes.
VoxelModel palmDwarf(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaves", "date_leaves"), leafAlt = c.mat("leavesAlt", "date_leaves_light"), dry = c.mat("dry", "palm_dry");
    const float size = c.lenRange("size", 8, 16);
    const int ext = static_cast<int>(size * 1.9f) + 6;
    ModelBuilder b({-ext, -4, -ext}, {ext, static_cast<int>(size * 2.2f) + 8, ext}, c.scale);
    const int stems = rng.rangeInt(1, 4);
    for (int s = 0; s < stems; ++s) {
        const float az = rng.range(0, 2 * PI), off = s ? size * 0.45f : 0.0f, h = size * rng.range(0.15f, 0.6f);
        const vec3 foot(std::cos(az) * off, 0, std::sin(az) * off), top = foot + vec3(std::cos(az) * off * 0.4f, h, std::sin(az) * off * 0.4f);
        b.capsule(foot - vec3(0, 3, 0), top, 1.5f, 1.3f, c.mat("bark", "palm_bark_dark"));
        const int fans = rng.rangeInt(9, 14);
        for (int i = 0; i < fans; ++i) {
            const float a = i * GOLDEN + az, e = glm::mix(-0.15f, 1.3f, static_cast<float>(i) / fans);
            const vec3 d = dirFromAngles(a, e), palm = top + d * size * rng.range(0.45f, 0.65f);
            const bool old = i < 2;
            b.capsule(top, palm, 0.45f, 0.45f, old ? dry : c.mat("rib", "palm_rib"), true);
            const vec3 side = glm::normalize(glm::cross(d, vec3(0, 1, 0)) + vec3(1e-4f)), up = glm::cross(side, d);
            for (int k = -5; k <= 5; ++k) { // the fan stands across the stalk, folded along the middle
                const float w = k * 0.27f;
                const vec3 dir = glm::normalize(d * std::cos(w) + side * std::sin(w) + up * (0.12f * std::abs(static_cast<float>(k)) * 0.3f));
                b.capsule(palm, palm + dir * size * rng.range(0.38f, 0.48f), 0.5f, 0.35f, old ? dry : k % 3 == 0 ? leafAlt : leaf, true);
            }
        }
    }
    return b.build();
}

// Umbrella thorn: a short, leaning, forked bole, arms that spread like the ribs of a parasol and carry one thin, wide,
// almost level roof of leaves; older trees have a second, lower storey.
VoxelModel acaciaUmbrella(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "acacia_bark");
    const LeafTones tones = leafTones(c, "acacia_leaves", "acacia_leaves_dark", "acacia_leaves_light");
    const float height = c.lenRange("height", 75, 125), reach = c.lenRange("reach", 50, 85), r0 = c.lenRange("trunkRadius", 2.6f, 4.4f);
    FoliageStyle st;
    st.puffR = vec2(3.0f, 5.0f), st.puffsPerLobe = 9, st.squash = 0.5f, st.flatBottom = -0.1f, st.hole = 0.42f, st.branchR = 0.9f;
    st = foliageStyle(c, st);
    const int ext = extentFor(reach * 1.15f + 12.0f);
    ModelBuilder b({-ext, -8, -ext}, {ext, static_cast<int>(height) + 20, ext}, c.scale);
    const float forkH = height * rng.range(0.22f, 0.42f);
    const vec3 lean(rng.range(-0.2f, 0.2f), 0, rng.range(-0.2f, 0.2f));
    const vec3 fork = lean * forkH + vec3(0, forkH, 0);
    TrunkStyle ts;
    ts.gnarl = 0.5f, ts.flare = 0.5f;
    gnarledTrunk(b, {vec3(0, -3, 0), fork * vec3(0.3f, 0.5f, 0.3f), fork}, r0, r0 * 0.85f, bark, rng.next(), ts);
    roots(b, rng, r0, bark);
    std::vector<std::vector<vec3>> skeleton;
    std::vector<Puff> lobes;
    const auto storey = [&](vec3 center, float radius, float dome, int arms, float r) {
        const float az0 = rng.range(0, 2 * PI);
        for (int i = 0; i < arms; ++i) {
            const float az = az0 + i * 2 * PI / arms + rng.range(-0.35f, 0.35f), rr = radius * rng.range(0.45f, 0.75f);
            const vec3 to = center + vec3(std::cos(az) * rr, -3.0f, std::sin(az) * rr);
            const vec3 mid = glm::mix(fork, to, 0.5f) + vec3(std::cos(az), 0.3f, std::sin(az)) * radius * 0.08f + randomInBall(rng) * 3.0f; // the arm climbs, then levels out
            const std::vector<vec3> arm{fork, mid, to};
            drawLimb(b, arm, r, 1.2f, bark);
            skeleton.push_back(arm);
            for (int k = rng.rangeInt(2, 4); k > 0; --k) {
                const float a = az + rng.range(-0.9f, 0.9f), q = radius * rng.range(0.7f, 0.97f);
                const vec3 tip(center.x + std::cos(a) * q, center.y - 2.0f, center.z + std::sin(a) * q);
                const auto twig = limb(rng, glm::mix(mid, to, rng.range(0.2f, 0.9f)), tip, 2.5f);
                drawLimb(b, twig, 1.1f, 0.6f, bark);
                skeleton.push_back(twig);
            }
        }
        const int want = static_cast<int>(radius * radius / 62.0f);
        for (const Puff& p : scatterPuffs(rng, vec3(0), vec3(radius, 0.01f, radius), vec2(8.0f, 12.0f), 0.75f, -1.0f, 0.62f, want)) {
            const float d = glm::length(vec2(p.center.x, p.center.z)) / radius;
            lobes.push_back({center + vec3(p.center.x, dome * (1.0f - d * d) - dome * 0.5f + rng.range(-1.2f, 1.2f), p.center.z), p.radius});
        }
    };
    const vec3 crown(fork.x * 1.4f, height - 5.0f, fork.z * 1.4f);
    storey(crown, reach, reach * rng.range(0.05f, 0.14f), rng.rangeInt(4, 6), r0 * 0.6f);
    if (rng.chance(c.num("storeys", 0.45f))) {
        const float az = rng.range(0, 2 * PI);
        storey(glm::mix(fork, crown, 0.55f) + vec3(std::cos(az), 0, std::sin(az)) * reach * 0.62f, reach * 0.42f, 2.0f, 2, r0 * 0.4f);
    }
    drawLobes(b, rng, lobes, skeleton, crown, vec3(reach, 14.0f, reach), bark, tones, st);
    return b.build();
}

// Baobab: a grey bottle of a trunk, metres thick and folded, from whose shoulders short, crooked boughs reach out like
// roots; leaves only in small tufts at the ends. Old ones are hollow, with a cleft one can walk through.
VoxelModel baobab(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "baobab_bark"), dark = c.mat("barkDark", "baobab_bark_dark");
    const LeafTones tones = leafTones(c, "acacia_leaves", "acacia_leaves_dark", "acacia_leaves_light");
    const float height = c.lenRange("height", 120, 190), r0 = c.lenRange("trunkRadius", 13, 26), leafy = c.rangeParam("leafy", 0.35f, 1.0f);
    const float boleH = height * rng.range(0.5f, 0.62f), reach = height * rng.range(0.42f, 0.58f);
    const int ext = static_cast<int>(std::max(reach * 1.3f, r0 * 2.2f)) + 14;
    ModelBuilder b({-ext, -14, -ext}, {ext, static_cast<int>(height * 1.1f) + 20, ext}, c.scale);
    const u64 seed = rng.next();
    const vec2 lean(rng.range(-0.06f, 0.06f), rng.range(-0.06f, 0.06f));
    const float belly = rng.range(0.2f, 0.45f), waist = rng.range(0.55f, 0.72f);
    // Bole: bottle profile, vertical folds, a few swellings; foot spreads into broad toes.
    b.field(vec3(-r0 * 2.1f, -10, -r0 * 2.1f), vec3(r0 * 2.1f, boleH + r0, r0 * 2.1f), [&](vec3 p) -> MaterialId {
        const float t = std::clamp(p.y / boleH, 0.0f, 1.0f);
        const vec2 q(p.x - lean.x * p.y, p.z - lean.y * p.y);
        const float ang = std::atan2(q.y, q.x), d = glm::length(q);
        float r = r0 * glm::mix(1.0f, waist, smoothstep(belly, 1.0f, t)) * (1.0f + 0.1f * std::sin(PI * std::clamp(t / belly, 0.0f, 1.0f) * 0.5f));
        const vec3 ring(std::cos(ang + p.y * 0.004f), 0, std::sin(ang + p.y * 0.004f));
        const float fold = valueNoise3(ring * 2.6f + vec3(0, p.y * 0.008f, 0), seed);
        r *= 1.0f + 0.13f * fold + 0.06f * valueNoise3(ring * 1.2f + vec3(0, p.y * 0.035f, 0), seed + 1);
        r += r0 * 0.42f * std::max(0.0f, valueNoise3(ring * 1.8f, seed + 2) + 0.25f) * std::exp(-std::max(p.y, 0.0f) / (r0 * 0.45f));
        if (p.y > boleH) r *= std::sqrt(std::max(0.0f, 1.0f - std::pow((p.y - boleH) / (r0 * 0.6f), 2.0f))); // rounded shoulders
        if (d > r) return AIR;
        return 0.55f * valueNoise3(p * vec3(0.55f, 0.1f, 0.55f), seed + 3) - 0.5f * fold + 0.35f * valueNoise3(p * 0.9f, seed + 4) > 0.5f ? dark : bark; // weathered folds
    });
    const auto axis = [&](float y) { return vec3(lean.x * y, y, lean.y * y); };
    std::vector<vec3> tips;
    // Boughs: thick at the shoulder, quickly thinner, forking three times, bending upwards.
    const auto grow = [&](auto&& self, vec3 from, vec3 dir, float len, float r, int depth) -> void {
        const vec3 mid = from + dir * len * 0.5f + randomInBall(rng) * len * 0.09f;
        const vec3 to = from + glm::normalize(dir + vec3(0, rng.range(-0.05f, 0.35f), 0)) * len + randomInBall(rng) * len * 0.1f;
        const float r1 = r * rng.range(0.5f, 0.62f);
        b.capsule(from, mid, r, glm::mix(r, r1, 0.55f), bark), b.capsule(mid, to, glm::mix(r, r1, 0.55f), r1, bark);
        if (depth == 0 || r1 < 0.7f) {
            tips.push_back(to);
            return;
        }
        if (depth == 1) tips.push_back(to);
        for (int k = rng.rangeInt(2, 3); k > 0; --k) {
            const vec3 d = glm::normalize(dir + randomInBall(rng) * 1.1f + vec3(0, 0.12f, 0));
            self(self, to, d, len * rng.range(0.52f, 0.75f), r1 * rng.range(0.7f, 0.95f), depth - 1);
        }
    };
    const int boughs = rng.rangeInt(5, 8);
    const float az0 = rng.range(0, 2 * PI);
    for (int i = 0; i < boughs; ++i) {
        const float az = az0 + i * 2 * PI / boughs + rng.range(-0.3f, 0.3f), y = boleH * rng.range(0.86f, 1.03f);
        const vec3 out = dirFromAngles(az, rng.range(0.25f, 0.95f));
        grow(grow, axis(y) + vec3(out.x, 0, out.z) * r0 * waist * 0.55f, out, reach * rng.range(0.4f, 0.55f), r0 * rng.range(0.24f, 0.36f), 3);
    }
    grow(grow, axis(boleH), glm::normalize(vec3(rng.range(-0.3f, 0.3f), 1, rng.range(-0.3f, 0.3f))), reach * 0.42f, r0 * 0.34f, 3);
    for (const vec3& t : tips) {
        if (!rng.chance(leafy)) continue;
        const float r = rng.range(4.0f, 7.5f);
        const MaterialId m = tones.pick(rng, std::clamp(t.y / height, 0.0f, 1.0f));
        for (int k = rng.rangeInt(2, 4); k > 0; --k) b.blob(t + randomInBall(rng) * r * 0.7f, vec3(r * 0.6f, r * 0.42f, r * 0.6f), m, 0.3f, 0.35f, rng.next(), true, 0.42f, tones.darker(m), 0.3f, -0.4f);
    }
    if (r0 > 17.0f && rng.chance(c.num("hollow", 0.6f))) { // chamber in the bole and a cleft into it
        const float az = rng.range(0, 2 * PI), rh = r0 * 0.58f, hh = rng.range(28.0f, 42.0f), width = rng.range(4.5f, 6.5f);
        const vec3 out(std::cos(az), 0, std::sin(az)), side(-out.z, 0, out.x);
        b.edit(vec3(-r0 * 2.1f, 0, -r0 * 2.1f), vec3(r0 * 2.1f, hh + 2.0f, r0 * 2.1f), [&](vec3 p, MaterialId m) -> MaterialId {
            const float up = p.y / hh;
            if (up > 1.0f) return m;
            const float n = 1.0f + 0.16f * valueNoise3(p * 0.11f, seed + 5);
            const float along = glm::dot(p, out), off = std::abs(glm::dot(p, side));
            const bool room = glm::length(vec2(p.x, p.z)) < rh * n * std::sqrt(1.0f - up * up);
            const bool door = along > 0.0f && off < width * 0.5f * n * std::sqrt(std::max(0.0f, 1.0f - std::pow(p.y / (hh * 0.78f), 2.0f)));
            return room || door ? AIR : m;
        });
    }
    return b.build();
}

// Stone pine: a tall bare bole, ribs that all rise to one level, on them a closed, domed roof of needles.
VoxelModel stonePine(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "pine_bark"), upper = c.mat("barkUpper", "pine_bark_upper");
    const LeafTones tones = leafTones(c, "stone_pine_needles", "stone_pine_needles_dark", "stone_pine_needles_light");
    const float height = c.lenRange("height", 110, 180), r0 = c.lenRange("trunkRadius", 2.8f, 4.4f), crown = c.lenRange("crownRadius", 38, 65);
    FoliageStyle st;
    st.puffR = vec2(3.0f, 4.8f), st.puffsPerLobe = 13, st.squash = 0.62f, st.flatBottom = -0.15f, st.hole = 0.28f, st.branchR = 1.0f;
    st = foliageStyle(c, st);
    const float dome = crown * rng.range(0.3f, 0.42f), base = height - dome - 6.0f;
    const vec2 lean(rng.range(-0.14f, 0.14f), rng.range(-0.14f, 0.14f));
    const int ext = extentFor(crown + 14.0f + base * 0.14f);
    ModelBuilder b({-ext, -10, -ext}, {ext, static_cast<int>(height) + 18, ext}, c.scale);
    const vec3 fork(lean.x * base * 0.72f, base * 0.72f, lean.y * base * 0.72f), mid(lean.x * base * 0.5f + rng.range(-3, 3), base * 0.36f, lean.y * base * 0.5f + rng.range(-3, 3));
    b.capsule(vec3(0, -3, 0), mid, r0 * 1.1f, r0 * 0.92f, bark), b.capsule(mid, fork, r0 * 0.92f, r0 * 0.8f, bark);
    scarTrunk(b, vec3(-ext, 0, -ext), vec3(ext, base, ext), bark, upper, 5.0f, 0.4f, rng.next()); // plates of bark
    roots(b, rng, r0, bark);
    const vec3 center(fork.x * 1.15f, base, fork.z * 1.15f);
    std::vector<std::vector<vec3>> skeleton;
    const int ribs = rng.rangeInt(6, 9);
    const float az0 = rng.range(0, 2 * PI);
    for (int i = 0; i < ribs; ++i) {
        const float az = az0 + i * GOLDEN, q = crown * (i < 2 ? 0.25f : rng.range(0.55f, 0.8f));
        const vec3 from = glm::mix(fork, center, i < 2 ? 0.0f : rng.range(0.0f, 0.45f)), to = center + vec3(std::cos(az) * q, dome * 0.25f, std::sin(az) * q);
        const std::vector<vec3> rib{from, glm::mix(from, to, 0.55f) + vec3(0, -crown * 0.05f, 0) + randomInBall(rng) * 2.0f, to};
        drawLimb(b, rib, r0 * 0.5f, 1.1f, upper);
        skeleton.push_back(rib);
    }
    auto lobes = scatterPuffs(rng, center, vec3(crown, dome, crown), vec2(9.0f, 13.0f), 0.4f, 0.02f, 0.66f, static_cast<int>(crown * crown / 38.0f));
    for (Puff& l : lobes) l.center.y += rng.range(-1.0f, 1.0f);
    drawLobes(b, rng, lobes, skeleton, center, vec3(crown, dome, crown), upper, tones, st);
    return b.build();
}

// Cypress: a dark flame, branches pressed to the stem. The surface has upright strands and small gaps.
VoxelModel cypress(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "cypress_bark");
    const LeafTones tones = leafTones(c, "cypress_leaves", "cypress_leaves_dark", "cypress_leaves_light");
    const float height = c.lenRange("height", 90, 200), r = height * c.rangeParam("slender", 0.055f, 0.085f), bole = rng.range(4.0f, 14.0f);
    const int ext = static_cast<int>(r * 1.5f) + 8;
    ModelBuilder b({-ext, -8, -ext}, {ext, static_cast<int>(height) + 8, ext}, c.scale);
    const u64 seed = rng.next();
    const vec2 lean(rng.range(-0.03f, 0.03f), rng.range(-0.03f, 0.03f));
    b.capsule(vec3(0, -4, 0), vec3(lean.x * height, height * 0.85f, lean.y * height), 1.9f, 0.7f, bark);
    roots(b, rng, 1.9f, bark);
    const float widest = rng.range(0.22f, 0.4f);
    b.field(vec3(-ext, bole, -ext), vec3(ext, height + 4.0f, ext), [&](vec3 p) -> MaterialId {
        const float t = (p.y - bole) / (height - bole);
        if (t < 0.0f || t > 1.0f) return AIR;
        const vec2 q(p.x - lean.x * p.y, p.z - lean.y * p.y);
        const float ang = std::atan2(q.y, q.x), d = glm::length(q);
        const float body = t < widest ? std::pow(t / widest, 0.45f) : std::pow(1.0f - (t - widest) / (1.0f - widest), 0.62f);
        const vec3 ring(std::cos(ang), 0, std::sin(ang));
        const float strand = valueNoise3(ring * 2.8f + vec3(0, p.y * 0.05f, 0), seed) + 0.5f * valueNoise3(p * vec3(0.4f, 0.13f, 0.4f), seed + 1);
        const float rr = r * std::max(body, 0.0f) * (1.0f + 0.22f * strand);
        if (d > rr) return AIR;
        const u64 h = hash3(static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.y)), static_cast<i64>(std::floor(p.z)), seed + 2);
        if (d > rr - 1.4f && hashToFloat(h) < 0.3f) return AIR;
        const float tone = strand + 0.3f * (hashToFloat(hashCombine(h, 1)) - 0.5f);
        return tone > 0.42f ? tones.light : tone < -0.25f ? tones.dark : tones.main;
    }, true);
    return b.build();
}

// Olive: a low, wide bole of twisted strands that part and join again, knotted and often split open, under a loose,
// silvery crown.
VoxelModel olive(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "olive_bark"), dark = c.mat("barkDark", "olive_bark_dark");
    const LeafTones tones = leafTones(c, "olive_leaves", "olive_leaves_dark", "olive_leaves_light");
    const float height = c.lenRange("height", 40, 72), r0 = c.lenRange("trunkRadius", 3.0f, 7.5f), crown = height * c.rangeParam("crown", 0.42f, 0.58f);
    FoliageStyle st;
    st.puffR = vec2(2.4f, 4.0f), st.puffsPerLobe = 11, st.squash = 0.75f, st.hole = 0.45f, st.branchR = 0.8f;
    st = foliageStyle(c, st);
    const int ext = extentFor(crown * 1.4f + 6.0f);
    ModelBuilder b({-ext, -8, -ext}, {ext, static_cast<int>(height * 1.15f) + 14, ext}, c.scale);
    const float boleH = height * rng.range(0.26f, 0.38f), turn = rng.range(0.8f, 1.9f) * (rng.chance(0.5f) ? 1.0f : -1.0f), a0 = rng.range(0, 2 * PI);
    const int strands = rng.rangeInt(4, 6);
    const float spread = r0 * rng.range(0.5f, 0.72f);
    std::vector<std::vector<vec3>> skeleton;
    std::vector<vec3> tops;
    for (int i = 0; i < strands; ++i) { // strands wind around the axis, wide at the foot, wide again at the shoulder
        const float sr = r0 * rng.range(0.42f, 0.58f), phase = a0 + i * 2 * PI / strands + rng.range(-0.25f, 0.25f);
        vec3 prev(0);
        const int n = 7;
        for (int k = 0; k <= n; ++k) {
            const float t = static_cast<float>(k) / n, ang = phase + turn * t, q = spread * (1.0f + 0.9f * std::pow(1.0f - t, 3.0f) + 0.55f * t * t);
            const vec3 p(std::cos(ang) * q, glm::mix(-3.0f, boleH, t), std::sin(ang) * q);
            if (k) b.capsule(prev, p, sr * glm::mix(1.15f, 0.8f, t - 1.0f / n), sr * glm::mix(1.15f, 0.8f, t), i % 3 == 2 ? dark : bark);
            prev = p;
        }
        tops.push_back(prev);
    }
    const vec3 center(rng.range(-0.1f, 0.1f) * crown, boleH + (height - boleH) * 0.55f, rng.range(-0.1f, 0.1f) * crown), radii(crown, (height - boleH) * 0.5f, crown);
    for (const vec3& top : tops) {
        const vec3 out = glm::normalize(vec3(top.x, 0, top.z) + vec3(1e-3f));
        const auto arm = limb(rng, top, center + out * crown * rng.range(0.35f, 0.65f) + vec3(0, rng.range(-0.2f, 0.5f) * radii.y, 0), height * 0.09f);
        drawLimb(b, arm, r0 * 0.42f, 1.0f, bark);
        skeleton.push_back(arm);
        const auto sub = limb(rng, arm[1], arm[1] + dirFromAngles(rng.range(0, 2 * PI), rng.range(0.2f, 0.8f)) * crown * 0.55f, height * 0.05f);
        drawLimb(b, sub, r0 * 0.22f, 0.8f, bark);
        skeleton.push_back(sub);
    }
    if (r0 > 4.5f && rng.chance(0.6f)) { // the heart has rotted away
        const float a = rng.range(0, 2 * PI);
        const vec3 d(std::cos(a), 0, std::sin(a));
        b.edit(vec3(-r0 * 2.5f, 1.0f, -r0 * 2.5f), vec3(r0 * 2.5f, boleH * 0.8f, r0 * 2.5f), [&](vec3 p, MaterialId m) -> MaterialId {
            const float u = (p.y - 1.0f) / (boleH * 0.8f), off = glm::length(vec2(p.x, p.z) - vec2(d.x, d.z) * std::clamp(glm::dot(p, d), 0.0f, r0 * 2.5f));
            return m != AIR && off < r0 * 0.36f * std::sqrt(std::max(0.0f, 1.0f - u * u)) ? AIR : m;
        });
    }
    const auto lobes = scatterPuffs(rng, center, radii, vec2(6.0f, 10.0f), 0.45f, -0.55f, 0.78f, static_cast<int>(c.num("lobes", 26)));
    drawLobes(b, rng, lobes, skeleton, center, radii, bark, tones, st);
    return b.build();
}

// Candelabra tree (euphorbia): a short bole and many ribbed, leafless arms that curve out and stand upright.
VoxelModel euphorbia(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "acacia_bark"), arm = c.mat("arm", "succulent"), rib = c.mat("rib", "succulent_light");
    const float height = c.lenRange("height", 35, 70), reach = height * rng.range(0.32f, 0.45f);
    const int ext = static_cast<int>(reach * 1.3f) + 8;
    ModelBuilder b({-ext, -6, -ext}, {ext, static_cast<int>(height) + 8, ext}, c.scale);
    const float bole = height * rng.range(0.25f, 0.4f);
    b.capsule(vec3(0, -4, 0), vec3(0, bole, 0), 2.6f, 2.0f, bark);
    for (int i = rng.rangeInt(26, 40); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), q = reach * std::sqrt(rng.uniform());
        const vec3 out(std::cos(az), 0, std::sin(az));
        const float knee = bole + q * rng.range(0.35f, 0.6f), top = height * (1.0f - 0.28f * (q / reach) * (q / reach)) * rng.range(0.86f, 1.0f);
        const vec3 from(0, bole * rng.range(0.8f, 1.0f), 0), k1 = out * q * 0.75f + vec3(0, knee, 0), k2 = out * q + vec3(0, knee + q * 0.45f, 0);
        b.capsule(from, k1, 1.2f, 1.0f, arm), b.capsule(k1, k2, 1.0f, 1.0f, arm);
        if (top > k2.y) b.capsule(k2, vec3(k2.x, top, k2.z), 1.05f, 0.85f, arm);
        if (top > k2.y + 2.0f)
            for (float y = k2.y; y < top; y += 2.0f) b.set(ivec3(glm::floor(vec3(k2.x, y, k2.z) + out * 1.1f)), rib);
    }
    return b.build();
}

// Termite mound: a spire of baked earth with buttresses and side towers.
VoxelModel termiteMound(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId earth = c.mat("earth", "termite_earth"), dark = c.mat("dark", "termite_earth_dark");
    const float height = c.lenRange("height", 10, 38), r0 = height * rng.range(0.13f, 0.23f) + 1.6f;
    const int ext = static_cast<int>(r0 * 2.4f) + 6;
    ModelBuilder b({-ext, -6, -ext}, {ext, static_cast<int>(height * 1.1f) + 6, ext}, c.scale);
    struct Spire { vec2 at; float h, r; };
    std::vector<Spire> spires{{vec2(0), height, r0}};
    for (int i = rng.rangeInt(1, 5); i > 0; --i) {
        const float a = rng.range(0, 2 * PI), q = r0 * rng.range(0.55f, 1.05f);
        spires.push_back({vec2(std::cos(a), std::sin(a)) * q, height * rng.range(0.3f, 0.75f), r0 * rng.range(0.4f, 0.65f)});
    }
    const u64 seed = rng.next();
    b.field(vec3(-ext, -5, -ext), vec3(ext, height * 1.1f, ext), [&](vec3 p) -> MaterialId {
        const float n = valueNoise3(p * vec3(0.32f, 0.12f, 0.32f), seed), fine = valueNoise3(p * 0.55f, seed + 1);
        for (const Spire& s : spires) {
            const float t = std::max(p.y, 0.0f) / s.h;
            if (t > 1.0f) continue;
            const float r = s.r * (std::pow(1.0f - t, 0.75f) + 0.35f * std::exp(-t * 7.0f)) * (1.0f + 0.32f * n + 0.12f * fine);
            if (glm::length(vec2(p.x, p.z) - s.at) < r) return fine > 0.45f ? dark : earth;
        }
        return AIR;
    });
    return b.build();
}

// Low aromatic shrub (lavender, thyme, rosemary, rock rose, broom): a cushion of thin twigs, in bloom at the tips.
VoxelModel scentShrub(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaves", "lavender_leaves"), leafAlt = c.mat("leavesAlt", "macchia_leaves"), bloom = c.mat("bloom", "flower_purple"), bloomAlt = c.mat("bloomAlt", "flower_purple");
    const float r = c.lenRange("radius", 2.5f, 5.0f), spike = c.lenNum("spike", 2.0f), flowers = c.num("flowers", 0.6f);
    const int ext = static_cast<int>(r * 2.2f + spike) + 4;
    ModelBuilder b({-ext, -3, -ext}, {ext, static_cast<int>(r * 1.6f + spike) + 6, ext}, c.scale);
    const int cushions = rng.rangeInt(1, 3);
    for (int k = 0; k < cushions; ++k) {
        const float a = rng.range(0, 2 * PI), q = k ? r * 0.9f : 0.0f, rr = r * (k ? rng.range(0.55f, 0.85f) : 1.0f);
        const vec3 o(std::cos(a) * q, 0, std::sin(a) * q);
        b.blob(o + vec3(0, rr * 0.35f, 0), vec3(rr * 0.75f, rr * 0.6f, rr * 0.75f), leafAlt, 0.3f, 0.5f, rng.next(), true, 0.2f);
        for (int i = static_cast<int>(12.0f + rr * 9.0f); i > 0; --i) {
            const vec3 d = dirFromAngles(rng.range(0, 2 * PI), rng.range(0.15f, 1.5f)), tip = o + vec3(0, rr * 0.2f, 0) + d * vec3(rr, rr * 1.05f, rr) * rng.range(0.85f, 1.05f);
            b.capsule(o, tip, 0.4f, 0.4f, leaf, true);
            if (!rng.chance(flowers)) continue;
            const vec3 up = glm::normalize(d + vec3(0, 1.4f, 0));
            const MaterialId m = rng.chance(0.7f) ? bloom : bloomAlt;
            if (spike > 0.5f) b.capsule(tip, tip + up * spike * 0.45f, 0.35f, 0.35f, leaf, true), b.capsule(tip + up * spike * 0.45f, tip + up * spike, 0.45f, 0.4f, m);
            else b.set(ivec3(glm::floor(tip + up * 0.8f)), m);
        }
    }
    return b.build();
}

} // namespace

// One palm frond: a rib that arches out from `base` and droops, leaflets hanging from it on both sides in single thin
// strips with gaps between them, so the sky shows through and the frond reads as a feather.
void frond(ModelBuilder& b, Rng& rng, vec3 base, float az, float elev, float len, float droop, float leaflet, MaterialId rib, MaterialId leaf,
           MaterialId leafAlt) {
    const vec3 out(std::cos(az), 0, std::sin(az)), side(-out.z, 0, out.x);
    const float twist = rng.range(-0.25f, 0.25f); // the wind turns the tip a little sideways
    const auto at = [&](float t) {
        const float run = len * (std::cos(elev) * t + 0.12f * t * (1.0f - t));
        return base + out * run + side * (twist * len * t * t * 0.5f) + vec3(0, len * (std::sin(elev) * t - droop * t * t), 0);
    };
    const int n = std::max(6, static_cast<int>(len / 3.0f));
    for (int i = 0; i < n; ++i)
        b.capsule(at(static_cast<float>(i) / n), at(static_cast<float>(i + 1) / n), glm::mix(0.9f, 0.45f, static_cast<float>(i) / n), glm::mix(0.9f, 0.45f, static_cast<float>(i + 1) / n), rib, true);
    const float step = 1.9f / len;
    int k = 0;
    for (float t = 0.14f; t <= 1.0f; t += step, ++k) {
        const vec3 p = at(t), dir = glm::normalize(at(std::min(t + 0.02f, 1.02f)) - at(t - 0.02f));
        const float l = leaflet * std::pow(std::sin(PI * std::clamp(0.12f + 0.86f * t, 0.0f, 1.0f)), 0.6f) * rng.range(0.85f, 1.1f);
        for (int s = -1; s <= 1; s += 2) {
            const vec3 d = glm::normalize(side * static_cast<float>(s) + dir * 0.55f + vec3(0, -0.35f - 0.35f * t, 0));
            const vec3 mid = p + d * l * 0.55f, tip = mid + glm::normalize(d + vec3(0, -0.7f, 0)) * l * 0.45f;
            const MaterialId m = (k + (s > 0)) % 4 == 0 ? leafAlt : leaf;
            b.capsule(p, mid, 0.5f, 0.45f, m, true);
            b.capsule(mid, tip, 0.45f, 0.35f, m, true);
        }
    }
}

GenFn warmPlantGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {
        {"palm_coconut", palmCoconut}, {"palm_date", palmDate}, {"palm_dwarf", palmDwarf}, {"acacia_umbrella", acaciaUmbrella}, {"baobab", baobab},
        {"stone_pine", stonePine},     {"cypress", cypress},    {"olive", olive},          {"euphorbia", euphorbia},            {"termite_mound", termiteMound},
        {"scent_shrub", scentShrub},
    };
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
