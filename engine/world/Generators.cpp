// Procedural structure generators. Code draws in design units of 0.1 m (decimeters); ModelBuilder rasterizes at
// the world's real voxel size. Lengths in structures.json params are meters (converted by Ctx::len*).
// Each generator gets its own deterministic Rng, so every variant is reproducible.
#include "world/GeneratorKit.hpp"
#include "world/Structures.hpp"
#include "world/UnderwaterFlora.hpp"

#include <cmath>
#include <functional>
#include <nlohmann/json.hpp>
#include <numbers>
#include <stdexcept>

namespace vox::generators {

namespace kit {


vec3 dirFromAngles(float azimuth, float elevation) {
    return {std::cos(azimuth) * std::cos(elevation), std::sin(elevation), std::sin(azimuth) * std::cos(elevation)};
}

// Trunk as a chain of tapered capsules with a gentle random bend.
std::vector<vec3> trunkPath(Rng& rng, float height, float bend, int segments) {
    std::vector<vec3> pts;
    vec3 p(0.0f);
    vec2 drift(0.0f);
    for (int i = 0; i <= segments; ++i) {
        pts.push_back(p);
        drift += vec2(rng.range(-1, 1), rng.range(-1, 1)) * bend;
        p += vec3(drift.x, height / segments, drift.y);
    }
    return pts;
}

void drawTrunk(ModelBuilder& b, const std::vector<vec3>& pts, float r0, float r1, MaterialId m) {
    const int n = static_cast<int>(pts.size()) - 1;
    for (int i = 0; i < n; ++i) {
        const float ta = static_cast<float>(i) / n, tb = static_cast<float>(i + 1) / n;
        b.capsule(pts[i], pts[i + 1], glm::mix(r0, r1, ta), glm::mix(r0, r1, tb), m);
    }
}

vec3 pathPoint(const std::vector<vec3>& pts, float t) {
    const float f = t * (pts.size() - 1);
    const int i = std::min(static_cast<int>(f), static_cast<int>(pts.size()) - 2);
    return glm::mix(pts[i], pts[i + 1], f - i);
}

void roots(ModelBuilder& b, Rng& rng, float trunkR, MaterialId m) {
    const int count = rng.rangeInt(4, 6);
    const float base = rng.range(0, 2 * PI);
    for (int i = 0; i < count; ++i) {
        const float a = base + i * 2 * PI / count + rng.range(-0.3f, 0.3f);
        const float len = trunkR * rng.range(1.8f, 2.8f);
        const vec3 start(0, trunkR * 1.2f, 0);
        const vec3 end(std::cos(a) * len, -2.5f, std::sin(a) * len);
        b.capsule(start, end, trunkR * 0.55f, 1.2f, m);
    }
}

// Irregular trunk: the radius swells and narrows along the height (bulges), the cross-section has slow ridges
// that twist upwards (furrows, buttresses), and the base flares into root buttresses. `gnarl` 0..1 scales all of
// it; `barkDark` (optional) marks the furrows.
void gnarledTrunk(ModelBuilder& b, const std::vector<vec3>& pts, float r0, float r1, MaterialId bark, u64 seed,
                  const TrunkStyle& ts) {
    vec3 lo(1e9f), hi(-1e9f);
    for (const vec3& p : pts) {
        lo = glm::min(lo, p);
        hi = glm::max(hi, p);
    }
    const float maxR = r0 * (1.0f + ts.gnarl * 0.5f + ts.flare * 1.2f) + 2.0f;
    lo -= vec3(maxR, 2.0f, maxR);
    hi += vec3(maxR, 2.0f, maxR);
    float total = 0.0f;
    for (size_t i = 0; i + 1 < pts.size(); ++i) total += glm::length(pts[i + 1] - pts[i]);
    b.field(lo, hi, [&](vec3 p) -> MaterialId {
        // Nearest point on the polyline and its parameter along the trunk.
        float best = 1e30f, tBest = 0.0f, acc = 0.0f;
        vec3 q(0.0f);
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const vec3 ab = pts[i + 1] - pts[i];
            const float len = glm::length(ab);
            const float u = glm::clamp(glm::dot(p - pts[i], ab) / std::max(len * len, 1e-6f), 0.0f, 1.0f);
            const vec3 c = pts[i] + ab * u;
            const float d = glm::length(p - c);
            if (d < best) {
                best = d;
                q = c;
                tBest = (acc + u * len) / total;
            }
            acc += len;
        }
        const vec3 off = p - q;
        const float ang = std::atan2(off.z, off.x);
        const float h = p.y - pts.front().y;
        float r = glm::mix(r0, r1, tBest);
        // Bulges along the height and twisted ridges around the circumference.
        r *= 1.0f + ts.gnarl * 0.22f * valueNoise3(vec3(h * 0.045f, 0.0f, 0.0f), seed);
        r *= 1.0f + ts.gnarl * 0.2f * valueNoise3(vec3(std::cos(ang + h * 0.02f) * 1.6f, h * 0.03f, std::sin(ang + h * 0.02f) * 1.6f), seed + 1);
        // Root flare: lobed buttresses that fade out within ~1.5 trunk radii.
        if (ts.flare > 0.0f && h < r0 * 2.5f) {
            const float lobes = std::max(0.0f, valueNoise3(vec3(std::cos(ang) * 1.3f, 0.0f, std::sin(ang) * 1.3f), seed + 2) + 0.35f);
            r += r0 * ts.flare * lobes * std::exp(-std::max(h, 0.0f) / (r0 * 0.7f));
        }
        if (best > r) return AIR;
        if (ts.barkDark != AIR && best > r - 1.5f &&
            valueNoise3(vec3(std::cos(ang) * 3.0f, h * 0.025f, std::sin(ang) * 3.0f), seed + 3) > 0.25f)
            return ts.barkDark;
        return bark;
    });
}

// Burls: a few knobby bumps on the trunk.
void burls(ModelBuilder& b, Rng& rng, const std::vector<vec3>& pts, float r0, MaterialId bark, int count) {
    for (int i = 0; i < count; ++i) {
        const float t = rng.range(0.1f, 0.8f);
        const vec3 c = pathPoint(pts, t);
        const float az = rng.range(0, 2 * PI);
        const float rr = r0 * rng.range(0.25f, 0.45f);
        b.blob(c + vec3(std::cos(az), 0, std::sin(az)) * (r0 * 0.85f), vec3(rr, rr * 1.2f, rr), bark, 0.3f, 0.5f, rng.next(), false);
    }
}

// Surface roots: long roots that snake away from the base just at ground level, breaking the surface here and there.
void surfaceRoots(ModelBuilder& b, Rng& rng, float r0, MaterialId bark, int count) {
    const float az0 = rng.range(0, 2 * PI);
    for (int i = 0; i < count; ++i) {
        const float az = az0 + i * 2 * PI / count + rng.range(-0.4f, 0.4f);
        const float len = r0 * rng.range(2.5f, 4.5f);
        vec3 p(std::cos(az) * r0 * 0.7f, r0 * 0.25f, std::sin(az) * r0 * 0.7f);
        float rad = r0 * 0.38f;
        const int segs = 5;
        float a = az;
        for (int k = 0; k < segs; ++k) {
            a += rng.range(-0.35f, 0.35f);
            const vec3 n = p + vec3(std::cos(a), 0, std::sin(a)) * (len / segs) + vec3(0, rng.range(-0.8f, 0.4f), 0);
            const float nr = std::max(1.0f, rad * 0.72f);
            b.capsule(p, vec3(n.x, std::max(n.y, -1.5f), n.z), rad, nr, bark);
            p = vec3(n.x, std::max(n.y, -1.5f), n.z);
            rad = nr;
        }
    }
}

// ---------------------------------------------------------------------------- trees
// Crowns are built from many round leaf "puffs" with gaps between them, each hanging on a twig of the branch
// skeleton. Lit from above, every puff gets its own light top and shaded underside, which reads as foliage
// instead of one solid blob (reference look: Lay of the Land).


vec3 randomInBall(Rng& rng) {
    for (;;) {
        const vec3 v(rng.range(-1, 1), rng.range(-1, 1), rng.range(-1, 1));
        if (glm::dot(v, v) <= 1.0f) return v;
    }
}

// Scatters puffs inside an ellipsoid (center, radii). `shellBias` < 1 pushes them towards the surface,
// `bottomCut` (-1..1) removes the lower part of the envelope. Puffs keep a minimum spacing so gaps remain.
std::vector<Puff> scatterPuffs(Rng& rng, vec3 center, vec3 radii, vec2 puffRadius, float shellBias, float bottomCut,
                               float spacing, int maxPuffs) {
    std::vector<Puff> puffs;
    for (int attempt = 0; attempt < maxPuffs * 30 && static_cast<int>(puffs.size()) < maxPuffs; ++attempt) {
        vec3 u = randomInBall(rng);
        const float l = glm::length(u);
        if (l < 1e-4f) continue;
        u = u / l * std::pow(l, shellBias);
        if (u.y < bottomCut) continue;
        const float r = rng.range(puffRadius.x, puffRadius.y);
        const vec3 p = center + u * radii;
        bool free = true;
        for (const Puff& q : puffs)
            if (glm::length(q.center - p) < (q.radius + r) * spacing) {
                free = false;
                break;
            }
        if (free) puffs.push_back({p, r});
    }
    return puffs;
}

// Nearest point on a set of polylines (branch skeleton).
vec3 nearestOnSkeleton(const std::vector<std::vector<vec3>>& skeleton, vec3 p) {
    vec3 best(0.0f);
    float bestD = 1e30f;
    for (const auto& line : skeleton)
        for (size_t i = 0; i + 1 < line.size(); ++i) {
            const vec3 ab = line[i + 1] - line[i];
            const float t = glm::clamp(glm::dot(p - line[i], ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
            const vec3 q = line[i] + ab * t;
            const float d = glm::length(q - p);
            if (d < bestD) {
                bestD = d;
                best = q;
            }
        }
    return best;
}

// ---- foliage
// Reference look (Lay of the Land): a crown is a set of distinct *lobes* (leaf clusters 1-2 m across) with deep gaps
// between them; every lobe is a heap of small round puffs (0.3-0.6 m) with flat-ish, shaded undersides. Lit from
// above, each puff gets a bright top and a dark bottom, which reads as foliage at 10 cm voxels.

// Three leaf tones; lobes high in the crown lean to the light tone, low ones to the dark tone.

LeafTones leafTones(Ctx& c, const char* main, const char* dark, const char* light) {
    return {c.mat("leavesAlt", dark), c.mat("leaves", main), c.mat("leavesLight", light)};
}


// Puffs of one lobe: biased to the upper/outer half so the lobe has a rounded top and a shaded, open underside.
// `up01` = height of the lobe within the crown (0 bottom, 1 top) for tone selection.
void drawLobe(ModelBuilder& b, Rng& rng, const Puff& lobe, vec3 outward, float up01, const LeafTones& tones,
              const FoliageStyle& st) {
    const MaterialId tone = tones.pick(rng, up01);
    // Dark core keeps the lobe opaque from below without filling the gaps between puffs.
    b.blob(lobe.center - vec3(0, lobe.radius * 0.1f, 0), vec3(lobe.radius * 0.65f, lobe.radius * 0.5f, lobe.radius * 0.65f),
           tones.darker(tone), 0.2f, 0.3f, rng.next(), true);
    const vec3 bias = glm::normalize(outward * vec3(1, 0, 1) + vec3(0, 0.8f, 0)) * lobe.radius * 0.25f;
    auto puffs = scatterPuffs(rng, lobe.center + bias, vec3(lobe.radius, lobe.radius * 0.75f, lobe.radius) * 0.85f,
                              st.puffR, 0.55f, -0.6f, 0.68f, st.puffsPerLobe);
    for (const Puff& p : puffs) {
        const MaterialId m = rng.chance(0.8f) ? tone : tones.pick(rng, up01);
        b.blob(p.center, vec3(p.radius, p.radius * st.squash, p.radius), m, 0.25f, 0.35f, rng.next(), true, st.hole,
               tones.darker(m), 0.3f, st.flatBottom);
    }
}

// Twigs from the skeleton to every lobe (thin, kinked), then the lobes. Twigs are drawn first so leaves never get
// replaced by wood, and stay hidden inside the lobe cores.
void drawLobes(ModelBuilder& b, Rng& rng, const std::vector<Puff>& lobes, const std::vector<std::vector<vec3>>& skeleton,
               vec3 crownCenter, vec3 crownRadii, MaterialId bark, const LeafTones& tones, const FoliageStyle& st) {
    for (const Puff& l : lobes) {
        const vec3 from = nearestOnSkeleton(skeleton, l.center);
        if (glm::length(l.center - from) > l.radius * 0.4f) {
            const vec3 mid = glm::mix(from, l.center, 0.5f) + vec3(rng.range(-1, 1), rng.range(0, 1.5f), rng.range(-1, 1)) * 2.0f;
            b.capsule(from, mid, st.branchR, st.branchR * 0.8f, bark, true);
            b.capsule(mid, l.center, st.branchR * 0.8f, 0.6f, bark, true);
        }
    }
    for (const Puff& l : lobes) {
        const vec3 rel = (l.center - crownCenter) / crownRadii;
        const float up01 = glm::clamp(rel.y * 0.5f + 0.5f, 0.0f, 1.0f);
        drawLobe(b, rng, l, rel, up01, tones, st);
    }
}

// Sparse dark leaf mass inside the crown: you never see it directly, but it closes the view through the crown
// between the outer lobes (as dense real crowns do) and gives the underside depth instead of sky.
void fillCrownCore(ModelBuilder& b, Rng& rng, vec3 center, vec3 radii, MaterialId dark) {
    const int n = 6;
    for (int i = 0; i < n; ++i) {
        const vec3 p = center + randomInBall(rng) * radii * 0.35f;
        b.blob(p, radii * vec3(0.38f, 0.3f, 0.38f), dark, 0.3f, 0.15f, rng.next(), true, 0.0f, AIR, 0.0f, -0.6f);
    }
}

// Branch from `start` towards `end` with a sideways kink, as a 3-point polyline.
std::vector<vec3> limb(Rng& rng, vec3 start, vec3 end, float kink) {
    const vec3 mid = glm::mix(start, end, rng.range(0.4f, 0.6f)) +
                     vec3(rng.range(-1, 1), rng.range(-0.3f, 0.6f), rng.range(-1, 1)) * kink;
    return {start, mid, end};
}

void drawLimb(ModelBuilder& b, const std::vector<vec3>& pts, float r0, float r1, MaterialId m) {
    const float rm = glm::mix(r0, r1, 0.5f);
    b.capsule(pts[0], pts[1], r0, rm, m);
    b.capsule(pts[1], pts[2], rm, r1, m);
}

int extentFor(float radius) { return static_cast<int>(radius) + 16; }

FoliageStyle foliageStyle(Ctx& c, FoliageStyle st) {
    st.puffR = vec2(c.lenNum("puffMin", st.puffR.x), c.lenNum("puffMax", st.puffR.y));
    st.puffsPerLobe = static_cast<int>(c.num("puffsPerLobe", static_cast<float>(st.puffsPerLobe)));
    st.squash = c.num("puffSquash", st.squash);
    st.flatBottom = c.num("flatBottom", st.flatBottom);
    return st;
}

// Broadleaf (oak, beech, maple ...): trunk up to the fork, 3-5 main limbs with a side branch each, lobes spread over
// the crown envelope (mostly near its surface, the inside stays open).
VoxelModel treeBroadleaf(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "oak_bark");
    const LeafTones tones = leafTones(c, "oak_leaves", "oak_leaves_dark", "oak_leaves_light");
    const float height = c.lenRange("height", 150, 210);         // total, design units
    const float r0 = c.lenRange("trunkRadius", 5.0f, 7.0f);
    const float crown = c.lenRange("crownRadius", 55, 75);        // horizontal crown radius
    const float baseT = c.rangeParam("crownBase", 0.34f, 0.44f); // fork height / total height
    const float tall = c.rangeParam("crownTall", 0.95f, 1.1f);   // vertical crown radius factor
    const vec2 lobeR(c.lenNum("lobeMin", 12.0f), c.lenNum("lobeMax", 20.0f));
    const int lobeCount = static_cast<int>(c.num("lobes", 50));
    const FoliageStyle st = foliageStyle(c, FoliageStyle{});
    const int ext = extentFor(crown * 1.35f);
    ModelBuilder b({-ext, -12, -ext}, {ext, static_cast<int>(height) + 24, ext}, c.scale);

    const auto trunk = trunkPath(rng, height * baseT, c.num("bend", 0.6f), 4);
    TrunkStyle ts;
    ts.gnarl = c.rangeParam("gnarl", 0.2f, 0.55f);
    ts.flare = c.rangeParam("flare", 0.35f, 0.8f);
    ts.barkDark = c.params.contains("barkDark") ? c.mat("barkDark", "oak_bark_dark") : AIR;
    gnarledTrunk(b, trunk, r0, r0 * 0.8f, bark, rng.next(), ts);
    roots(b, rng, r0, bark);
    burls(b, rng, trunk, r0, bark, rng.chance(c.num("burlChance", 0.4f)) ? rng.rangeInt(1, 3) : 0);
    if (rng.chance(c.num("surfaceRootChance", 0.0f))) surfaceRoots(b, rng, r0, bark, rng.rangeInt(3, 6));
    // Dead, bare limbs sticking out of old crowns.
    const int dead = static_cast<int>(c.num("deadLimbs", 0.0f) * rng.range(0.5f, 1.5f));
    const vec3 fork = trunk.back();
    const float crownH = height - fork.y;
    const vec3 center = fork + vec3(rng.range(-0.08f, 0.08f) * crown, crownH * 0.5f, rng.range(-0.08f, 0.08f) * crown);
    const vec3 radii(crown * rng.range(0.9f, 1.1f), crownH * 0.5f * tall, crown * rng.range(0.9f, 1.1f));

    std::vector<std::vector<vec3>> skeleton;
    const auto leader = limb(rng, fork, center + vec3(0, radii.y * 0.5f, 0), crown * 0.12f);
    drawLimb(b, leader, r0 * 0.65f, 1.6f, bark);
    skeleton.push_back(leader);
    const int limbs = rng.rangeInt(3, 5);
    const float az0 = rng.range(0, 2 * PI);
    for (int i = 0; i < limbs; ++i) {
        const float az = az0 + i * 2 * PI / limbs + rng.range(-0.35f, 0.35f);
        const vec3 dir = dirFromAngles(az, rng.range(0.25f, 0.7f));
        const vec3 end = center + vec3(dir.x * radii.x, dir.y * radii.y, dir.z * radii.z) * 0.7f;
        const auto main = limb(rng, fork + vec3(0, rng.range(-4.0f, 4.0f), 0), end, crown * 0.15f);
        drawLimb(b, main, r0 * 0.55f, 1.6f, bark);
        skeleton.push_back(main);
        for (int k = 0; k < 2; ++k) {
            const vec3 side = main[1] + dirFromAngles(az + rng.range(-1.3f, 1.3f), rng.range(0.1f, 0.7f)) * crown * 0.5f;
            const auto sub = limb(rng, main[1], side, crown * 0.08f);
            drawLimb(b, sub, r0 * 0.28f, 1.1f, bark);
            skeleton.push_back(sub);
        }
    }
    for (int i = 0; i < dead; ++i) {
        const vec3 start = fork + vec3(0, rng.range(-crownH * 0.1f, crownH * 0.3f), 0);
        const vec3 d = dirFromAngles(rng.range(0, 2 * PI), rng.range(0.1f, 0.8f));
        const vec3 end = center + vec3(d.x * radii.x, d.y * radii.y, d.z * radii.z) * 1.15f;
        drawLimb(b, limb(rng, start, end, crown * 0.1f), r0 * 0.3f, 1.0f, c.mat("deadBark", "deadwood"));
    }
    const vec3 lobeSpace = radii - vec3(lobeR.y * 0.6f);
    auto lobes = scatterPuffs(rng, center, lobeSpace, lobeR, 0.35f, -0.6f, 0.8f, lobeCount);
    // Giants (D-G31): heavy boughs leave the bole below the crown and carry leaf clusters of their own, so the crown
    // reaches down unevenly instead of sitting on the trunk like a ball.
    if (const int boughs = static_cast<int>(c.num("boughs", 0.0f)); boughs > 0) {
        const float az1 = rng.range(0, 2 * PI);
        for (int i = 0; i < boughs; ++i) {
            const float az = az1 + i * 2.4f + rng.range(-0.4f, 0.4f); // golden angle: spread around the bole
            const vec3 from = pathPoint(trunk, rng.range(0.62f, 0.95f));
            const float reach = crown * rng.range(0.55f, 0.95f);
            const vec3 to = from + vec3(std::cos(az), 0, std::sin(az)) * reach + vec3(0, reach * rng.range(0.25f, 0.6f), 0);
            const auto bough = limb(rng, from, to, crown * 0.12f);
            drawLimb(b, bough, r0 * rng.range(0.22f, 0.36f), 1.4f, bark);
            skeleton.push_back(bough);
            for (int k = rng.rangeInt(3, 5); k > 0; --k) {
                const float r = rng.range(lobeR.x, lobeR.y);
                lobes.push_back({glm::mix(bough[1], to, rng.range(0.2f, 1.0f)) + randomInBall(rng) * vec3(r, r * 0.6f, r), r});
            }
        }
    }
    fillCrownCore(b, rng, center, radii, tones.dark);
    drawLobes(b, rng, lobes, skeleton, center, radii, bark, tones, st);
    return b.build();
}

// Growth on old wood (D-G31): moss on everything that faces up and on the foot of the bole, ivy climbing in one or two
// broad strips.
void woodGrowth(ModelBuilder& b, Rng& rng, std::array<MaterialId, 2> barks, MaterialId moss, MaterialId ivy, MaterialId ivyLight,
                float r0, float height, float bole, float reach, float mossAmount, float ivyAmount) {
    const u64 seed = rng.next();
    const int nIvy = ivyAmount > 0.15f ? rng.rangeInt(1, 2) : 0;
    const float ivyAz[2] = {rng.range(0, 2 * PI), rng.range(0, 2 * PI)};
    const float ivyTop = bole * rng.range(0.7f, 1.3f);
    const auto wood = [&](MaterialId m) { return m == barks[0] || m == barks[1]; };
    std::vector<std::pair<ivec3, MaterialId>> add;
    const int rr = static_cast<int>(r0 * 5.0f), hTop = static_cast<int>(height);
    const int e = std::max(rr, static_cast<int>(reach));
    for (int z = -e; z <= e; ++z)
        for (int y = -2; y < hTop; ++y)
            for (int x = -e; x <= e; ++x) {
                const ivec3 p(x, y, z);
                if (!wood(b.get(p))) continue;
                const float n = valueNoise3(vec3(p) * 0.09f, seed) + 0.5f * valueNoise3(vec3(p) * 0.3f, seed + 1);
                const bool open = b.get(p + ivec3(0, 1, 0)) == AIR;
                const float low = 1.0f - glm::clamp(y / (r0 * 3.0f), 0.0f, 1.0f);
                if (open && n > 0.55f - 1.3f * mossAmount) {
                    add.emplace_back(p, moss);
                    if (n > 1.0f - 1.2f * mossAmount) add.emplace_back(p + ivec3(0, 1, 0), moss); // cushions
                } else if (n > 1.25f - 1.1f * mossAmount - 0.75f * low) {
                    for (const ivec3 q : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
                        if (b.get(p + q) == AIR) {
                            add.emplace_back(p, moss);
                            break;
                        }
                }
                if (nIvy > 0 && y < ivyTop && x * x + z * z < r0 * r0 * 4.0f) {
                    const float ang = std::atan2(static_cast<float>(z), static_cast<float>(x));
                    for (int k = 0; k < nIvy; ++k) {
                        const float da = std::abs(std::remainder(ang - ivyAz[k] - 0.01f * y, 2 * PI));
                        const float width = ivyAmount * 1.6f * (1.0f - 0.6f * y / ivyTop);
                        if (da > width || valueNoise3(vec3(p) * 0.22f, seed + 2 + k) < -0.25f + 0.6f * da / width) continue;
                        for (const ivec3 q : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
                            if (b.get(p + q) == AIR) add.emplace_back(p + q, hashToFloat(hash3(x, y, z, seed + 9)) < 0.3f ? ivyLight : ivy);
                    }
                }
            }
    for (const auto& [p, m] : add) b.set(p, m);
}

// Veteran tree (D-G31): centuries old, massive rather than tall. Fluted, bulging bole on snaking buttress roots, heavy
// limbs that leave it at different heights and branch three times, a wide broken crown; hollows at the base and higher
// up, burls, dead limbs, and growth on the wood: moss, ivy, bracket fungi, ferns in the forks, beards of lichen.
struct VeteranBranch {
    vec3 start, dir;
    float len, r;
    int depth;
};

VoxelModel treeVeteran(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "oak_bark"), barkDark = c.mat("barkDark", "oak_bark_dark");
    const MaterialId dead = c.mat("deadBark", "deadwood"), moss = c.mat("moss", "moss"), beard = c.mat("beard", "lichen");
    const MaterialId ivy = c.mat("ivy", "ivy"), ivyLight = c.mat("ivyLight", "ivy_light"), fern = c.mat("fern", "fern");
    const MaterialId fungus = c.mat("fungus", "mushroom_cap_brown"), fungusPale = c.mat("fungusPale", "mushroom_cap_pale");
    const LeafTones tones = leafTones(c, "oak_leaves", "oak_leaves_dark", "oak_leaves_light");
    const float height = c.lenRange("height", 240, 320), r0 = c.lenRange("trunkRadius", 13, 19), crown = c.lenRange("crownRadius", 100, 130);
    const float bole = height * c.rangeParam("crownBase", 0.26f, 0.38f);
    const float mossAmount = c.num("mossAmount", 0.5f), ivyAmount = c.rangeParam("ivyAmount", 0.0f, 0.6f);
    const vec2 lobeR(c.lenNum("lobeMin", 13.0f), c.lenNum("lobeMax", 23.0f));
    const FoliageStyle st = foliageStyle(c, FoliageStyle{});
    const int ext = extentFor(crown * 1.35f);
    ModelBuilder b({-ext, -14, -ext}, {ext, static_cast<int>(height * 1.12f) + 30, ext}, c.scale);

    // Bole: leaning, with deep flutes.
    const auto trunk = trunkPath(rng, bole, c.num("bend", 1.4f), 5);
    TrunkStyle ts;
    ts.gnarl = c.rangeParam("gnarl", 0.9f, 1.3f);
    ts.flare = c.rangeParam("flare", 0.5f, 0.9f);
    ts.barkDark = barkDark;
    gnarledTrunk(b, trunk, r0, r0 * 0.8f, bark, rng.next(), ts);
    burls(b, rng, trunk, r0, bark, rng.rangeInt(2, 5));

    // Buttress roots: fins at the bole that sink away outwards, snake over the ground and fork.
    const int nRoots = rng.rangeInt(7, 10);
    const float rootAz = rng.range(0, 2 * PI);
    for (int i = 0; i < nRoots; ++i) {
        float az = rootAz + i * 2 * PI / nRoots + rng.range(-0.25f, 0.25f);
        const float reach = r0 * rng.range(1.6f, 3.6f), top = r0 * rng.range(0.7f, 1.5f);
        vec3 p(std::cos(az) * r0 * 0.6f, top, std::sin(az) * r0 * 0.6f);
        const int segs = 7;
        for (int k = 1; k <= segs; ++k) {
            const float t = static_cast<float>(k) / segs;
            az += rng.range(-0.22f, 0.22f);
            const vec3 q = p + vec3(std::cos(az), 0, std::sin(az)) * (reach / segs);
            const float y = top * std::pow(1.0f - t, 2.2f) + (k == segs ? -3.0f : rng.range(-1.0f, 1.2f));
            const vec3 n(q.x, y, q.z);
            const float ra = r0 * glm::mix(0.36f, 0.09f, (t - 1.0f / segs)) , rb = std::max(r0 * glm::mix(0.36f, 0.09f, t), 1.0f);
            b.capsule(p, n, ra, rb, bark);
            b.capsule(p - vec3(0, ra * 1.2f, 0), n - vec3(0, rb * 1.2f, 0), ra, rb, bark); // fin down into the ground
            if (k >= 3 && k <= 5 && rng.chance(0.3f)) {
                const float a2 = az + (rng.chance(0.5f) ? 0.8f : -0.8f);
                b.capsule(n, n + vec3(std::cos(a2) * reach * 0.3f, -y - 3.0f, std::sin(a2) * reach * 0.3f), rb * 0.8f, 1.0f, bark);
            }
            p = n;
        }
    }

    // Limbs: two or three leaders from the top of the bole, more from its upper half, each branching twice again.
    std::vector<VeteranBranch> todo;
    const int leaders = rng.rangeInt(3, 4), side = static_cast<int>(c.num("limbs", 6)) + rng.rangeInt(-1, 1);
    const float az0 = rng.range(0, 2 * PI);
    const float up = height - bole;
    for (int i = 0; i < leaders; ++i)
        todo.push_back({trunk.back() - vec3(0, r0 * 0.4f, 0), dirFromAngles(az0 + i * 2 * PI / leaders, rng.range(0.75f, 1.2f)), up * rng.range(0.5f, 0.62f),
                        r0 * rng.range(0.5f, 0.62f), 0});
    for (int i = 0; i < side; ++i)
        todo.push_back({pathPoint(trunk, rng.range(0.55f, 0.98f)), dirFromAngles(az0 + 0.7f + i * 2.4f + rng.range(-0.3f, 0.3f), rng.range(0.15f, 0.6f)),
                        crown * rng.range(0.6f, 0.82f), r0 * rng.range(0.32f, 0.46f), 0});
    std::vector<std::vector<vec3>> skeleton{trunk};
    std::vector<Puff> lobes;
    std::vector<std::pair<vec3, float>> forks; // places for ferns
    std::vector<std::pair<std::vector<vec3>, float>> limbs;
    const float deadChance = c.num("deadLimbs", 0.12f);
    while (!todo.empty()) {
        VeteranBranch br = todo.back();
        todo.pop_back();
        // Crooked path: the direction wanders, sags with the weight and turns up towards the light.
        const int segs = br.depth == 0 ? 5 : 4;
        std::vector<vec3> pts{br.start};
        vec3 d = br.dir;
        const bool isDead = br.depth > 0 && rng.chance(deadChance);
        const float rEnd = std::max(br.r * (br.depth == 2 ? 0.35f : 0.55f), 0.8f);
        for (int k = 0; k < segs; ++k) {
            d = glm::normalize(d + vec3(rng.range(-1, 1), rng.range(-0.55f, 0.75f), rng.range(-1, 1)) * (0.34f + 0.08f * br.depth));
            if (d.y < -0.15f) d.y = -0.1f;
            pts.push_back(pts.back() + d * (br.len / segs));
        }
        for (int k = 0; k < segs; ++k)
            b.capsule(pts[k], pts[k + 1], glm::mix(br.r, rEnd, static_cast<float>(k) / segs), glm::mix(br.r, rEnd, static_cast<float>(k + 1) / segs), isDead ? dead : bark, br.depth == 2);
        if (br.depth == 0 && rng.chance(0.6f)) { // knot where a limb broke off
            const vec3 at = pts[2];
            b.blob(at, vec3(br.r * 1.35f), bark, 0.35f, 0.4f, rng.next(), false);
        }
        if (isDead) continue;
        skeleton.push_back(pts);
        if (br.depth < 2) {
            limbs.emplace_back(pts, br.r);
            forks.emplace_back(pts[1], br.r);
            const int kids = br.depth == 0 ? rng.rangeInt(4, 5) : rng.rangeInt(2, 3);
            for (int k = 0; k < kids; ++k) {
                const float t = k == 0 ? 1.0f : rng.range(0.3f, 0.95f);
                const vec3 at = pathPoint(pts, t);
                const vec3 out = glm::normalize(vec3(d.x, 0, d.z) + vec3(1e-3f, 0, 0));
                const float turn = (k == 0 ? rng.range(-0.3f, 0.3f) : (k % 2 ? 1.0f : -1.0f) * rng.range(0.5f, 1.2f));
                const vec3 dir(out.x * std::cos(turn) - out.z * std::sin(turn), rng.range(0.05f, 0.9f) + (k == 0 ? d.y * 0.5f : 0.0f), out.x * std::sin(turn) + out.z * std::cos(turn));
                todo.push_back({at, glm::normalize(dir), br.len * rng.range(0.42f, 0.6f), glm::mix(br.r, rEnd, t) * rng.range(0.55f, 0.75f), br.depth + 1});
            }
        } else {
            for (float t : {0.45f, 1.0f}) {
                const float r = rng.range(lobeR.x, lobeR.y) * (t < 1.0f ? 0.8f : 1.0f);
                lobes.push_back({pathPoint(pts, t) + randomInBall(rng) * r * 0.35f, r});
            }
        }
    }
    // Stubs of lost limbs on the bole.
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const vec3 at = pathPoint(trunk, rng.range(0.35f, 0.85f));
        const vec3 dir = dirFromAngles(rng.range(0, 2 * PI), rng.range(0.0f, 0.5f));
        b.capsule(at, at + dir * (r0 * rng.range(1.3f, 2.2f)), r0 * 0.24f, r0 * 0.12f, dead);
    }

    // Hollows: lined with dead wood, then carved. A big one between the roots that a person can stand in, small ones above.
    const auto hollow = [&](vec3 centre, vec3 rad, float az) {
        const vec3 f(std::cos(az), 0, std::sin(az)), s(-f.z, 0, f.x);
        const float m = std::max({rad.x, rad.y, rad.z}) + 3.0f;
        const auto inside = [&](vec3 p, float grow) {
            const vec3 q = p - centre;
            const vec3 l(glm::dot(q, f) / (rad.x + grow), q.y / (rad.y + grow), glm::dot(q, s) / (rad.z + grow));
            return glm::dot(l, l) < 1.0f;
        };
        b.edit(centre - m, centre + m, [&](vec3 p, MaterialId d) {
            if (d == AIR || p.y < 0.5f) return d;
            if (inside(p, 0.0f)) return static_cast<MaterialId>(AIR);
            return inside(p, 1.6f) ? barkDark : d;
        });
    };
    if (rng.chance(c.num("hollowChance", 0.6f))) {
        const float az = rootAz + (rng.rangeInt(0, nRoots - 1) + 0.5f) * 2 * PI / nRoots; // between two roots
        const vec3 f(std::cos(az), 0, std::sin(az));
        const float h = std::min(rng.range(10.0f, 14.0f), bole * 0.3f);
        hollow(vec3(0, h * 0.75f, 0) + f * r0 * 0.15f, vec3(r0 * 0.62f, h, r0 * 0.6f), az);                  // chamber
        hollow(vec3(0, h * 0.55f, 0) + f * r0 * 1.0f, vec3(r0 * 0.9f, h * 0.75f, std::min(r0 * 0.36f, 6.5f)), az); // way in
    }
    for (int i = rng.rangeInt(1, 4); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), r = rng.range(1.8f, 3.6f);
        const vec3 f(std::cos(az), 0, std::sin(az)), at = pathPoint(trunk, rng.range(0.45f, 0.95f));
        b.blob(at + f * r0 * 0.88f, vec3(r * 1.7f, r * 2.0f, r * 1.7f), bark, 0.25f, 0.5f, rng.next(), false); // swollen lip
        hollow(at + f * r0 * 0.95f, vec3(r0 * 0.7f, r * 1.35f, r), az);
    }

    // Growth on the wood. Bracket fungi in tiers on one side.
    for (int g = rng.rangeInt(1, 3); g > 0; --g) {
        const float az = rng.range(0, 2 * PI), y0 = rng.range(0.12f, 0.6f);
        const MaterialId cap = rng.chance(0.5f) ? fungus : fungusPale;
        for (int i = rng.rangeInt(3, 7); i > 0; --i) {
            const float a = az + rng.range(-0.35f, 0.35f), s = rng.range(2.0f, 4.5f);
            vec3 at = pathPoint(trunk, y0) + vec3(0, i * rng.range(2.5f, 4.0f), 0);
            const vec3 f(std::cos(a), 0, std::sin(a));
            for (float d = r0 * 1.7f; d > 0.0f; d -= 1.0f) // outermost wood in this direction
                if (b.get(ivec3(glm::floor(at + f * d))) != AIR) {
                    b.blob(at + f * (d + s * 0.4f), vec3(s, 0.9f, s), cap, 0.15f, 0.5f, rng.next(), true, 0.0f, AIR, 0.0f, -0.6f);
                    break;
                }
        }
    }
    woodGrowth(b, rng, {bark, barkDark}, moss, ivy, ivyLight, r0, height, bole, crown * 0.8f, mossAmount, ivyAmount);
    // Ferns in the forks, beards of lichen under the limbs.
    for (const auto& [at, r] : forks)
        if (rng.chance(0.45f))
            for (int k = 0; k < 9; ++k) {
                const vec3 d = dirFromAngles(rng.range(0, 2 * PI), rng.range(0.2f, 0.9f));
                const vec3 a = at + vec3(0, r, 0), tip = a + d * rng.range(3.0f, 6.0f);
                b.capsule(a, tip, 0.6f, 0.5f, fern, true);
                b.capsule(tip, tip + vec3(d.x, -1.2f, d.z) * 2.0f, 0.5f, 0.4f, fern, true);
            }
    const float beards = c.num("beards", 0.5f);
    for (const auto& [pts, r] : limbs)
        for (int k = static_cast<int>(beards * 14.0f); k > 0; --k) {
            const vec3 at = pathPoint(pts, rng.range(0.15f, 1.0f)) + vec3(rng.range(-0.6f, 0.6f) * r, -r * 0.6f, rng.range(-0.6f, 0.6f) * r);
            const int len = rng.rangeInt(4, 14);
            for (int y = 0; y < len; ++y) b.setIfAir(ivec3(glm::floor(at)) - ivec3(0, y, 0), beard);
        }
    // Foliage.
    vec3 lo(1e9f), hi(-1e9f);
    for (const Puff& l : lobes) lo = glm::min(lo, l.center), hi = glm::max(hi, l.center);
    drawLobes(b, rng, lobes, skeleton, (lo + hi) * 0.5f, glm::max((hi - lo) * 0.5f, vec3(1.0f)), bark, tones, st);
    return b.build();
}

// Veteran spruce or fir (D-G31): thick mossy bole on spreading roots, broken old crown with several upturned tops
// ("candelabra"), long sagging branches with beards of lichen, dead lower branches.
VoxelModel treeConiferVeteran(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "pine_bark"), dead = c.mat("deadBark", "deadwood"), beard = c.mat("beard", "lichen");
    const LeafTones tones = leafTones(c, "spruce_needles", "spruce_needles_dark", "spruce_needles_light");
    const float height = c.lenRange("height", 330, 430), r0 = c.lenRange("trunkRadius", 9, 14), maxR = c.lenRange("crownRadius", 55, 75);
    const float baseT = c.rangeParam("crownBase", 0.2f, 0.34f), droopK = c.rangeParam("droop", 0.3f, 0.5f);
    const int ext = extentFor(maxR * 1.35f);
    ModelBuilder b({-ext, -12, -ext}, {ext, static_cast<int>(height * 1.05f) + 24, ext}, c.scale);
    const auto trunk = trunkPath(rng, height, 0.6f, 7);
    const std::vector<vec3> foot(trunk.begin(), trunk.begin() + 4);
    TrunkStyle ts;
    ts.gnarl = 0.5f, ts.flare = c.rangeParam("flare", 0.7f, 1.1f);
    gnarledTrunk(b, foot, r0, r0 * 0.68f, bark, rng.next(), ts);
    for (size_t i = 3; i + 1 < trunk.size(); ++i) {
        const float n = static_cast<float>(trunk.size() - 1);
        b.capsule(trunk[i], trunk[i + 1], r0 * glm::mix(1.0f, 0.08f, (i / n - 0.12f) / 0.88f), r0 * glm::mix(1.0f, 0.08f, ((i + 1) / n - 0.12f) / 0.88f), bark);
    }
    roots(b, rng, r0, bark);
    surfaceRoots(b, rng, r0, bark, rng.rangeInt(6, 9));
    burls(b, rng, foot, r0 * 0.85f, bark, rng.rangeInt(1, 3));
    std::vector<vec3> beardsAt;
    const auto whorls = [&](const std::vector<vec3>& stem, float t0, float R0, float lean) {
        const float top = stem.back().y, y0 = glm::mix(stem.front().y, top, t0), span = top - stem.front().y;
        for (float y = y0; y < top - 5; y += rng.range(5.0f, 8.5f)) {
            const float t = (y - y0) / (top - y0);
            const float R = 4.0f + (R0 - 4.0f) * std::pow(1.0f - t, 0.8f) * rng.range(0.65f, 1.15f); // ragged outline
            const vec3 at = pathPoint(stem, (y - stem.front().y) / span);
            const int n = rng.rangeInt(4, 7);
            const float az0 = rng.range(0, 2 * PI);
            for (int i = 0; i < n; ++i) {
                if (rng.chance(0.12f)) continue; // gaps where branches broke off
                const float az = az0 + i * 2 * PI / n + rng.range(-0.35f, 0.35f), L = R * rng.range(0.6f, 1.1f);
                const vec3 dir(std::cos(az), 0.0f, std::sin(az));
                const float droop = droopK * rng.range(0.7f, 1.3f) * lean;
                const auto branchAt = [&](float s) { return at + dir * (L * s) + vec3(0, -L * droop * s * s + L * 0.16f * std::pow(s, 4.0f), 0); };
                const float br = glm::clamp(L * 0.03f, 0.8f, 2.4f);
                b.capsule(at, branchAt(0.5f), br, br * 0.75f, bark, true);
                b.capsule(branchAt(0.5f), branchAt(0.92f), br * 0.75f, 0.5f, bark, true);
                if (rng.chance(0.5f)) beardsAt.push_back(branchAt(rng.range(0.25f, 0.8f)));
                const MaterialId tone = tones.pick(rng, t);
                const vec3 side(-dir.z, 0, dir.x);
                for (float s = 0.22f; s <= 1.0f; s += 2.6f / std::max(L, 3.0f)) {
                    const float pr = (1.8f + 2.6f * (1.0f - s)) * std::min(1.0f, 0.4f + L / 25.0f);
                    const float fan = L > 25.0f ? L * 0.16f * std::sin(s * PI) : 0.0f; // long branches carry side sprays
                    for (int k = fan > 0.0f ? -1 : 0; k <= (fan > 0.0f ? 1 : 0); ++k) {
                        const MaterialId m = rng.chance(0.85f) ? tone : tones.pick(rng, t);
                        const vec3 p = branchAt(s) + side * (fan * k) + vec3(rng.range(-0.8f, 0.8f), 0.6f - 0.25f * std::abs(k) * fan * 0.3f, rng.range(-0.8f, 0.8f));
                        b.blob(p, vec3(pr * 1.35f, pr * 0.6f, pr * 1.35f), m, 0.3f, 0.4f, rng.next(), true, 0.3f, tones.darker(m), 0.35f, -0.4f);
                    }
                }
            }
        }
        b.capsule(stem.back() - vec3(0, 8, 0), stem.back() + vec3(0, 5, 0), 2.2f, 0.6f, tones.main, true);
    };
    // Side tops: heavy branches that turned up after the main top lost its lead.
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const float t = rng.range(0.38f, 0.62f), az = rng.range(0, 2 * PI), out = maxR * rng.range(0.28f, 0.45f);
        const vec3 at = pathPoint(trunk, t), o(std::cos(az), 0, std::sin(az));
        const float rise = height * (1.0f - t) * rng.range(0.5f, 0.85f);
        const std::vector<vec3> stem{at, at + o * out * 0.75f + vec3(0, rise * 0.1f, 0), at + o * out + vec3(0, rise * 0.45f, 0), at + o * out * 1.05f + vec3(0, rise, 0)};
        drawTrunk(b, stem, r0 * 0.42f, 1.0f, bark);
        whorls(stem, 0.35f, maxR * 0.42f, 0.8f);
    }
    whorls(trunk, baseT, maxR, 1.0f);
    for (int i = rng.rangeInt(6, 12); i > 0; --i) { // dead lower branches
        const vec3 at = pathPoint(trunk, rng.range(baseT * 0.35f, baseT * 1.05f));
        const vec3 d = dirFromAngles(rng.range(0, 2 * PI), rng.range(-0.35f, 0.15f));
        const float L = maxR * rng.range(0.2f, 0.55f);
        b.capsule(at, at + d * L, 1.4f, 0.5f, dead, true);
        beardsAt.push_back(at + d * L * rng.range(0.5f, 0.9f));
    }
    woodGrowth(b, rng, {bark, bark}, c.mat("moss", "moss"), AIR, AIR, r0, height * 0.6f, height * 0.4f, maxR * 0.5f, c.num("mossAmount", 0.55f), 0.0f);
    for (const vec3& at : beardsAt)
        for (int k = rng.rangeInt(1, 3); k > 0; --k) {
            const ivec3 p = ivec3(glm::floor(at)) + ivec3(rng.rangeInt(-2, 2), 0, rng.rangeInt(-2, 2));
            for (int y = 0, len = rng.rangeInt(4, 13); y < len; ++y) b.setIfAir(p - ivec3(0, y, 0), beard);
        }
    return b.build();
}

VoxelModel treeBirch(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "birch_bark");
    const MaterialId barkDark = c.mat("barkDark", "birch_bark_dark");
    const LeafTones tones = leafTones(c, "birch_leaves", "birch_leaves_dark", "birch_leaves_light");
    const float height = c.lenRange("height", 140, 190);
    const float r0 = c.lenRange("trunkRadius", 2.6f, 3.6f);
    const float crown = c.lenRange("crownRadius", 24, 34);
    const vec2 lobeR(c.lenNum("lobeMin", 8.0f), c.lenNum("lobeMax", 12.0f));
    const int lobeCount = static_cast<int>(c.num("lobes", 34));
    FoliageStyle def;
    def.puffR = vec2(3.0f, 4.5f);
    def.puffsPerLobe = 10;
    def.branchR = 0.9f;
    const FoliageStyle st = foliageStyle(c, def);
    const int ext = extentFor(crown * 1.4f);
    ModelBuilder b({-ext, -6, -ext}, {ext, static_cast<int>(height) + 20, ext}, c.scale);

    const auto trunk = trunkPath(rng, height * 0.92f, 0.45f, 6);
    drawTrunk(b, trunk, r0, 1.2f, bark);
    // Black bark marks (horizontal dashes).
    const u64 seed = rng.next();
    const int rr = static_cast<int>(r0) + 4;
    for (int z = -rr; z <= rr; ++z)
        for (int y = 0; y < static_cast<int>(height); ++y)
            for (int x = -rr; x <= rr; ++x)
                if (b.get({x, y, z}) == bark && hashToFloat(hash3(x / 2, y, z / 2, seed)) < 0.1f) b.set({x, y, z}, barkDark);

    // Slender, airy crown along the upper part of the trunk; lobes hang on short drooping branches.
    const float base = height * rng.range(0.36f, 0.46f);
    const vec3 center = pathPoint(trunk, (base + height) * 0.5f / height) + vec3(0, 4, 0);
    const vec3 radii(crown, (height - base) * 0.55f, crown);
    std::vector<std::vector<vec3>> skeleton{trunk};
    const int branches = rng.rangeInt(6, 9);
    for (int i = 0; i < branches; ++i) {
        const float t = rng.range(base / height, 0.9f);
        const vec3 start = pathPoint(trunk, t);
        const vec3 end = start + dirFromAngles(rng.range(0, 2 * PI), rng.range(0.1f, 0.6f)) * crown * rng.range(0.55f, 0.9f);
        const auto br = limb(rng, start, end, 3.0f);
        drawLimb(b, br, 1.4f, 0.9f, bark);
        skeleton.push_back(br);
    }
    const auto lobes = scatterPuffs(rng, center, radii - vec3(lobeR.y * 0.5f), lobeR, 0.45f, -0.9f, 0.8f, lobeCount);
    drawLobes(b, rng, lobes, skeleton, center, radii, bark, tones, st);
    return b.build();
}

// Spruce / fir: conical, branches in whorls that droop and turn up at the tip; every branch carries flat needle
// sprays that get smaller towards the tip. Gaps between whorls let light in and show the layered silhouette.
VoxelModel treeConifer(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "pine_bark");
    const LeafTones tones = leafTones(c, "spruce_needles", "spruce_needles_dark", "spruce_needles_light");
    const float height = c.lenRange("height", 180, 270);
    const float r0 = c.lenRange("trunkRadius", 3.5f, 5.0f);
    const float maxR = c.lenRange("crownRadius", 30, 42);
    const float baseT = c.rangeParam("crownBase", 0.1f, 0.22f);
    const float droopK = c.rangeParam("droop", 0.15f, 0.35f);
    const int ext = extentFor(maxR * 1.2f);
    ModelBuilder b({-ext, -10, -ext}, {ext, static_cast<int>(height) + 24, ext}, c.scale);

    const auto trunk = trunkPath(rng, height, 0.2f, 6);
    drawTrunk(b, trunk, r0, 0.8f, bark);
    roots(b, rng, r0, bark);

    const float y0 = height * baseT;
    for (float y = y0; y < height - 6; y += rng.range(4.5f, 7.0f)) {
        const float t = (y - y0) / (height - y0);
        const float R = 3.0f + (maxR - 3.0f) * std::pow(1.0f - t, 1.05f) * rng.range(0.85f, 1.05f);
        const vec3 at = pathPoint(trunk, y / height);
        const int n = rng.rangeInt(5, 8);
        const float az0 = rng.range(0, 2 * PI);
        for (int i = 0; i < n; ++i) {
            const float az = az0 + i * 2 * PI / n + rng.range(-0.3f, 0.3f);
            const float L = R * rng.range(0.75f, 1.05f);
            const vec3 dir(std::cos(az), 0.0f, std::sin(az));
            const float droop = droopK * rng.range(0.7f, 1.3f);
            auto branchAt = [&](float s) { // droops along the branch, tip turns slightly up
                return at + dir * (L * s) + vec3(0, -L * droop * s * s + L * 0.12f * std::pow(s, 4.0f), 0);
            };
            if (L > 6.0f) {
                b.capsule(at, branchAt(0.5f), 0.9f, 0.7f, bark, true);
                b.capsule(branchAt(0.5f), branchAt(0.9f), 0.7f, 0.5f, bark, true);
            }
            const MaterialId tone = tones.pick(rng, t);
            for (float s = 0.2f; s <= 1.0f; s += 2.6f / std::max(L, 3.0f)) {
                const float pr = (1.6f + 2.4f * (1.0f - s)) * std::min(1.0f, 0.4f + L / 25.0f);
                const vec3 p = branchAt(s) + vec3(rng.range(-0.6f, 0.6f), 0.6f, rng.range(-0.6f, 0.6f));
                const MaterialId m = rng.chance(0.85f) ? tone : tones.pick(rng, t);
                b.blob(p, vec3(pr * 1.3f, pr * 0.55f, pr * 1.3f), m, 0.3f, 0.4f, rng.next(), true, 0.3f, tones.darker(m),
                       0.35f, -0.4f);
            }
        }
    }
    // Spire.
    const vec3 top = trunk.back();
    b.capsule(top - vec3(0, 8, 0), top + vec3(0, 6, 0), 2.2f, 0.6f, tones.main, true);
    return b.build();
}

// Scots pine: long, straight bole (orange bark higher up), a few dead branch stubs, and a high, flat, irregular
// crown of needle lobes.
VoxelModel treePine(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "pine_bark");
    const MaterialId barkUpper = c.mat("barkUpper", "pine_bark_upper");
    const LeafTones tones = leafTones(c, "pine_needles", "pine_needles_dark", "pine_needles_light");
    const float height = c.lenRange("height", 200, 280);
    const float r0 = c.lenRange("trunkRadius", 3.2f, 4.5f);
    const float crown = c.lenRange("crownRadius", 30, 45);
    const float baseT = c.rangeParam("crownBase", 0.6f, 0.72f);
    FoliageStyle def;
    def.puffR = vec2(3.0f, 5.0f);
    def.puffsPerLobe = 10;
    def.squash = 0.55f;
    def.flatBottom = -0.25f;
    def.branchR = 1.0f;
    const FoliageStyle st = foliageStyle(c, def);
    const int ext = extentFor(crown * 1.4f);
    ModelBuilder b({-ext, -10, -ext}, {ext, static_cast<int>(height) + 24, ext}, c.scale);

    const auto trunk = trunkPath(rng, height * 0.9f, 0.35f, 6);
    const int n = static_cast<int>(trunk.size()) - 1;
    for (int i = 0; i < n; ++i) {
        const float ta = static_cast<float>(i) / n, tb = static_cast<float>(i + 1) / n;
        b.capsule(trunk[i], trunk[i + 1], glm::mix(r0, 1.2f, ta), glm::mix(r0, 1.2f, tb), ta > 0.45f ? barkUpper : bark);
    }
    roots(b, rng, r0, bark);
    for (int i = rng.rangeInt(2, 5); i > 0; --i) { // dead stubs
        const vec3 at = pathPoint(trunk, rng.range(0.3f, baseT * 0.95f));
        b.capsule(at, at + dirFromAngles(rng.range(0, 2 * PI), rng.range(-0.2f, 0.3f)) * rng.range(4.0f, 12.0f), 0.8f, 0.5f, bark);
    }
    const vec3 fork = pathPoint(trunk, baseT / 0.9f > 1.0f ? 1.0f : baseT / 0.9f);
    const float crownH = height - fork.y;
    const vec3 center = fork + vec3(rng.range(-6, 6), crownH * 0.55f, rng.range(-6, 6));
    const vec3 radii(crown * rng.range(0.85f, 1.1f), crownH * 0.4f, crown * rng.range(0.85f, 1.1f));
    std::vector<std::vector<vec3>> skeleton{trunk};
    for (int i = rng.rangeInt(3, 6); i > 0; --i) {
        const vec3 start = pathPoint(trunk, rng.range(baseT, 0.98f));
        const vec3 end = center + vec3(rng.range(-1, 1) * radii.x, rng.range(-0.3f, 0.8f) * radii.y, rng.range(-1, 1) * radii.z) * 0.8f;
        const auto br = limb(rng, start, end, 5.0f);
        drawLimb(b, br, 1.8f, 1.0f, barkUpper);
        skeleton.push_back(br);
    }
    const auto lobes = scatterPuffs(rng, center, radii, vec2(c.lenNum("lobeMin", 8.0f), c.lenNum("lobeMax", 13.0f)), 0.5f, -0.7f,
                                    0.85f, static_cast<int>(c.num("lobes", 18)));
    drawLobes(b, rng, lobes, skeleton, center, radii, barkUpper, tones, st);
    return b.build();
}

// Krummholz / mountain pine (Latsche, D-G22): several stems creep out low from the root, bend up at their tips
// ("knees" under snow load) and carry dense needle cushions - a low, wide shrub at the tree line.
VoxelModel krummholz(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "pine_bark");
    const LeafTones tones = leafTones(c, "pine_needles_dark", "spruce_needles_dark", "pine_needles");
    const float height = c.lenRange("height", 10, 22);
    const float spread = c.lenRange("spread", 15, 32);
    FoliageStyle def;
    def.puffR = vec2(1.3f, 2.2f); // fine needle tufts, flat cushions
    def.puffsPerLobe = 14;
    def.squash = 0.42f;
    def.flatBottom = -0.2f;
    def.branchR = 0.7f;
    const FoliageStyle st = foliageStyle(c, def);
    const int ext = extentFor(spread * 1.2f);
    ModelBuilder b({-ext, -6, -ext}, {ext, static_cast<int>(height) + 14, ext}, c.scale);
    std::vector<std::vector<vec3>> skeleton;
    std::vector<Puff> lobes;
    const int stems = rng.rangeInt(static_cast<int>(c.num("stemsMin", 4)), static_cast<int>(c.num("stemsMax", 8)));
    const float az0 = rng.range(0, 2 * PI);
    for (int i = 0; i < stems; ++i) {
        const float az = az0 + i * 2 * PI / stems + rng.range(-0.5f, 0.5f);
        const vec3 dir(std::cos(az), 0.0f, std::sin(az));
        const float len = spread * rng.range(0.55f, 1.0f);
        // Creeping part close to the ground, then a knee that turns upwards.
        const vec3 a(rng.range(-1.5f, 1.5f), 0.5f, rng.range(-1.5f, 1.5f));
        const vec3 knee = a + dir * len * rng.range(0.55f, 0.75f) + vec3(0, rng.range(1.0f, 3.5f), 0);
        const vec3 tip = knee + dir * len * rng.range(0.2f, 0.35f) + vec3(0, height * rng.range(0.55f, 1.0f), 0);
        const std::vector<vec3> low = limb(rng, a, knee, 2.0f);
        const std::vector<vec3> up = limb(rng, knee, tip, 2.5f);
        drawLimb(b, low, 1.4f, 1.0f, bark);
        drawLimb(b, up, 1.0f, 0.6f, bark);
        skeleton.push_back(low);
        skeleton.push_back(up);
        // Needle cushions along the upper half of the stem and around its tip.
        const int n = rng.rangeInt(3, 5);
        for (int k = 0; k < n; ++k) {
            const float t = rng.range(0.35f, 1.0f);
            const vec3 at = t < 0.5f ? glm::mix(knee, tip, t) : glm::mix(knee, tip, t);
            const float r = rng.range(c.lenNum("lobeMin", 3.5f), c.lenNum("lobeMax", 5.5f));
            lobes.push_back({at + vec3(rng.range(-2, 2), rng.range(-0.5f, 1.5f), rng.range(-2, 2)), r});
        }
    }
    const vec3 center(0.0f, height * 0.55f, 0.0f), radii(spread, height * 0.6f, spread);
    drawLobes(b, rng, lobes, skeleton, center, radii, bark, tones, st);
    return b.build();
}

VoxelModel treeAcacia(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "acacia_bark");
    const LeafTones tones = leafTones(c, "acacia_leaves", "acacia_leaves_dark", "acacia_leaves_light");
    const float height = c.lenRange("height", 80, 120);
    const float r0 = c.lenRange("trunkRadius", 3.5f, 5.0f);
    const float reach = c.lenRange("reach", 35, 55);
    FoliageStyle def;
    def.puffR = vec2(3.0f, 5.0f);
    def.puffsPerLobe = 6;
    def.squash = 0.6f;
    def.flatBottom = -0.2f; // flat umbrella undersides
    const FoliageStyle st = foliageStyle(c, def);
    const int ext = extentFor(reach + 40);
    ModelBuilder b({-ext, -8, -ext}, {ext, static_cast<int>(height) + 50, ext}, c.scale);

    const vec3 fork(rng.range(-6, 6), height * rng.range(0.45f, 0.6f), rng.range(-6, 6));
    b.capsule(vec3(0), fork, r0, r0 * 0.7f, bark);
    roots(b, rng, r0, bark);
    std::vector<std::vector<vec3>> skeleton;
    std::vector<Puff> lobes;
    vec3 top(0.0f);
    const int arms = rng.rangeInt(2, 4);
    const float az0 = rng.range(0, 2 * PI);
    for (int i = 0; i < arms; ++i) {
        const float az = az0 + i * 2 * PI / arms + rng.range(-0.4f, 0.4f);
        const vec3 end = fork + dirFromAngles(az, rng.range(0.55f, 0.9f)) * reach * rng.range(0.8f, 1.1f);
        const auto arm = limb(rng, fork, end, 5.0f);
        drawLimb(b, arm, r0 * 0.6f, 1.4f, bark);
        skeleton.push_back(arm);
        // Flat umbrella of lobes on top of each arm.
        const float r = rng.range(18, 26);
        auto t = scatterPuffs(rng, end + vec3(0, 3, 0), vec3(r, 2.5f, r), vec2(7.0f, 10.0f), 0.8f, -1.0f, 0.85f, 7);
        lobes.insert(lobes.end(), t.begin(), t.end());
        top += end;
    }
    top /= static_cast<float>(arms);
    drawLobes(b, rng, lobes, skeleton, top, vec3(reach, 6.0f, reach), bark, tones, st);
    return b.build();
}

VoxelModel bush(Ctx& c) {
    Rng& rng = c.rng;
    const LeafTones tones = leafTones(c, "bush_leaves", "oak_leaves_dark", "oak_leaves_light");
    const MaterialId berry = c.mat("berry", "berry_red");
    const float r = c.lenRange("radius", 6, 11);
    FoliageStyle st;
    st.puffR = vec2(c.lenNum("puffMin", 2.5f), c.lenNum("puffMax", 4.5f));
    st.puffsPerLobe = 6;
    st.flatBottom = -0.6f;
    const int ext = static_cast<int>(r * 2.0f) + 8;
    ModelBuilder b({-ext, -4, -ext}, {ext, ext, ext}, c.scale);
    // A few lobes sitting on the ground, each a heap of small puffs.
    const auto lobes = scatterPuffs(rng, vec3(0, r * 0.5f, 0), vec3(r * 0.8f, r * 0.4f, r * 0.8f),
                                    vec2(r * 0.45f, r * 0.65f), 0.7f, -0.6f, 0.85f, rng.rangeInt(2, 5));
    for (const Puff& l : lobes) drawLobe(b, rng, l, l.center / r, 0.4f + 0.4f * l.center.y / r, tones, st);
    if (c.params.contains("stem")) // tall shrubs show their stems (D-G44)
        for (const Puff& l : lobes) b.capsule(vec3(l.center.x * 0.15f, -3.0f, l.center.z * 0.15f), l.center, 0.8f, 0.5f, c.mat("stem", "deadwood"), true);
    const float berryShare = c.num("berryShare", 0.06f); // of the topmost leaves; large for shrubs in bloom
    const bool berries = rng.chance(c.num("berryChance", 0.35f));
    if (berries) {
        const MaterialId leafA = tones.main, leafB = tones.dark, leafC = tones.light;
        const u64 seed = rng.next();
        for (int z = -ext; z < ext; ++z)
            for (int y = 0; y < ext; ++y)
                for (int x = -ext; x < ext; ++x) {
                    const MaterialId m = b.get({x, y, z});
                    if ((m == leafA || m == leafB || m == leafC) && b.get({x, y + 1, z}) == AIR &&
                        hashToFloat(hash3(x, y, z, seed)) < berryShare)
                        b.set({x, y, z}, berry);
                }
    }
    return b.build();
}

VoxelModel rock(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "stone");
    const MaterialId stoneAlt = c.mat("stoneAlt", "stone_dark");
    const MaterialId moss = c.mat("moss", "moss");
    const float s = c.lenRange("size", 5, 12);
    const int ext = static_cast<int>(s * 2.2f) + 4;
    ModelBuilder b({-ext, -ext / 2, -ext}, {ext, ext, ext}, c.scale);
    const int parts = rng.rangeInt(1, 3);
    for (int i = 0; i < parts; ++i) {
        const vec3 r(s * rng.range(0.8f, 1.3f), s * rng.range(0.5f, 0.85f), s * rng.range(0.8f, 1.3f));
        const vec3 p(rng.range(-s * 0.4f, s * 0.4f), r.y * 0.35f, rng.range(-s * 0.4f, s * 0.4f));
        b.blob(p, r, stone, 0.25f, 1.6f / s, rng.next(), false, 0.0f, stoneAlt, 0.9f / s);
    }
    // Facets: cut the rounded blob with a few random planes, so it reads as broken rock, not a pebble.
    const int facets = static_cast<int>(c.num("facets", 3.0f) * rng.range(0.6f, 1.4f));
    for (int i = 0; i < facets; ++i) {
        const vec3 n = glm::normalize(vec3(rng.range(-1, 1), rng.range(-0.2f, 1.0f), rng.range(-1, 1)));
        const float d = s * rng.range(0.45f, 0.8f);
        b.cutPlane(n, d);
    }
    // Moss: patches on the upper, flatter part of the top surface (noise in plan view, no height rings).
    const float mossChance = c.num("mossAmount", 0.8f);
    const u64 seed = rng.next();
    if (mossChance > 0.0f)
        for (int z = -ext; z < ext; ++z)
            for (int x = -ext; x < ext; ++x)
                for (int y = ext - 1; y >= -ext / 2; --y) {
                    if (b.get({x, y, z}) == AIR) continue;
                    if (y > s * 0.15f && valueNoise3(vec3(x * 0.15f, 0, z * 0.15f), seed) > 0.25f - mossChance * 0.55f)
                        b.set({x, y, z}, moss);
                    break; // only the topmost voxel
                }
    return b.build();
}

// ---------------------------------------------------------------------------- buildings
// House facing -Z (door side). Anchor = ground center of the footprint.
VoxelModel house(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId found = c.mat("foundation", "cobblestone");
    const MaterialId plaster = c.mats.id(rng.chance(0.5f) ? "plaster_white" : (rng.chance(0.5f) ? "plaster_cream" : "plaster_ochre"));
    const MaterialId beam = c.mat("beam", "timber_dark");
    const MaterialId floor = c.mat("floor", "planks");
    const MaterialId glass = c.mat("glass", "glass");
    const MaterialId door = c.mat("door", "door_wood");
    const bool slate = rng.chance(0.35f);
    const MaterialId roofA = c.mats.id(slate ? "roof_slate" : (rng.chance(0.3f) ? "thatch" : "roof_tile"));
    const MaterialId roofB = c.mats.id(slate ? "roof_slate_dark" : (roofA == c.mats.id("thatch") ? "thatch_dark" : "roof_tile_dark"));
    const MaterialId chimney = c.mat("chimney", "stone_brick");

    const int hw = rng.rangeInt(24, 36);  // half width (x)
    const int hd = rng.rangeInt(30, 44);  // half depth (z)
    const int wallH = rng.rangeInt(28, 34);
    const int fy = 3;                     // floor level
    const int top = fy + wallH;
    const int over = 4;                   // roof overhang
    const float slope = rng.range(0.65f, 0.9f);
    const int ridge = top + static_cast<int>((hw + over) * slope) + 3;
    ModelBuilder b({-hw - over - 2, -26, -hd - over - 2}, {hw + over + 3, ridge + 14, hd + over + 3}, c.scale);

    b.box({-hw - 1, -26, -hd - 1}, {hw + 1, fy - 1, hd + 1}, found);
    b.box({-hw, fy - 1, -hd}, {hw, fy - 1, hd}, floor);

    // Walls with timber framing.
    for (int y = fy; y < top; ++y)
        for (int z = -hd; z <= hd; ++z)
            for (int x = -hw; x <= hw; ++x) {
                const bool wallX = x <= -hw + 2 || x >= hw - 2;
                const bool wallZ = z <= -hd + 2 || z >= hd - 2;
                if (!wallX && !wallZ) continue;
                const int along = wallZ ? x + hw : z + hd;
                const bool post = (along % 16) < 3 || (wallX && wallZ); // regular studs + corner posts
                const bool rail = y < fy + 2 || y >= top - 2 || std::abs(y - (fy + wallH / 2)) <= 0;
                const bool outer = x == -hw || x == hw || z == -hd || z == hd;
                MaterialId m = plaster;
                if ((post || rail) && outer) m = beam;
                else if (post || rail) m = beam;
                b.set({x, y, z}, m);
            }
    // Diagonal braces in some lower panels.
    for (int panel = 0; panel < (2 * hw) / 16; ++panel) {
        if (!rng.chance(0.4f)) continue;
        const int x0 = -hw + panel * 16 + 3;
        for (int i = 0; i < 12; ++i)
            for (int t = 0; t < 2; ++t) b.set({x0 + i, fy + 2 + i, -hd + t}, beam);
    }
    // Door on the front (-Z), windows on all sides.
    b.box({-6, fy, -hd - 1}, {6, fy + 22, -hd + 3}, AIR);
    b.box({-7, fy + 23, -hd}, {7, fy + 24, -hd + 2}, beam);
    b.box({-6, fy, -hd + 2}, {-5, fy + 21, -hd + 12}, door); // open door leaf
    auto window = [&](ivec3 center, bool alongX) {
        const ivec3 ext = alongX ? ivec3(5, 5, 0) : ivec3(0, 5, 5);
        const ivec3 depth = alongX ? ivec3(0, 0, 2) : ivec3(2, 0, 0);
        b.box(center - ext - depth - ivec3(alongX, 1, !alongX), center + ext + depth + ivec3(alongX, 1, !alongX), beam);
        b.box(center - ext + ivec3(alongX, 0, !alongX) * 1 - depth, center + ext - ivec3(alongX, 0, !alongX) * 1 + depth, glass);
        b.box(center - ivec3(0, ext.y, 0) - depth, center + ivec3(0, ext.y, 0) + depth, beam); // mullion
    };
    const int wy = fy + 14;
    for (int x = -hw + 12; x <= hw - 12; x += 16)
        if (std::abs(x) > 12) window({x, wy, -hd + 1}, true);
    for (int x = -hw + 12; x <= hw - 12; x += 16) window({x, wy, hd - 1}, true);
    for (int z = -hd + 12; z <= hd - 12; z += 18) {
        window({-hw + 1, wy, z}, false);
        window({hw - 1, wy, z}, false);
    }
    // Gabled roof, ridge along Z.
    for (int z = -hd - over; z <= hd + over; ++z)
        for (int x = -hw - over; x <= hw + over; ++x) {
            const int yRoof = top + static_cast<int>((hw + over - std::abs(x)) * slope);
            const MaterialId m = ((std::abs(x) / 3) % 2 == 0) ? roofA : roofB;
            for (int k = 0; k < 3; ++k) b.set({x, yRoof - k, z}, m);
        }
    // Gable walls.
    for (int y = top; y < ridge; ++y)
        for (int x = -hw; x <= hw; ++x) {
            const int yRoof = top + static_cast<int>((hw + over - std::abs(x)) * slope) - 3;
            if (y > yRoof) continue;
            for (int t = 0; t < 3; ++t) {
                b.set({x, y, -hd + t}, std::abs(x) < 2 ? beam : plaster);
                b.set({x, y, hd - t}, std::abs(x) < 2 ? beam : plaster);
            }
        }
    // Chimney.
    const int cx = hw / 2, cz = rng.rangeInt(-hd / 2, hd / 2);
    b.box({cx - 3, fy, cz - 3}, {cx + 3, ridge + 8, cz + 3}, chimney);
    b.box({cx - 1, top, cz - 1}, {cx + 1, ridge + 8, cz + 1}, AIR);
    // Stone steps in front of the door.
    b.box({-7, fy - 2, -hd - 5}, {7, fy - 1, -hd - 1}, found);
    return b.build();
}

VoxelModel well(Ctx& c) {
    const MaterialId stone = c.mat("stone", "cobblestone");
    const MaterialId water = c.mat("water", "water");
    const MaterialId wood = c.mat("wood", "timber_dark");
    const MaterialId roof = c.mat("roof", "roof_tile");
    ModelBuilder b({-14, -40, -14}, {15, 40, 15}, c.scale);
    for (int z = -10; z <= 10; ++z)
        for (int x = -10; x <= 10; ++x) {
            const float d = std::sqrt(static_cast<float>(x * x + z * z));
            if (d <= 9.5f) {
                for (int y = -40; y < 9; ++y) {
                    if (d > 6.5f && y >= -25) b.set({x, y, z}, stone);
                    else if (d <= 6.5f && y < -6 && y >= -25) b.set({x, y, z}, water);
                    else if (y < -25) b.set({x, y, z}, stone);
                }
            }
        }
    for (int s : {-1, 1}) b.box({s * 8 - 1, 9, -1}, {s * 8 + 1, 30, 1}, wood);
    b.box({-8, 26, -1}, {8, 27, 1}, wood);
    for (int z = -12; z <= 12; ++z)
        for (int x = -11; x <= 11; ++x) {
            const int y = 36 - std::abs(z) / 2;
            b.set({x, y, z}, roof);
            b.set({x, y - 1, z}, roof);
        }
    return b.build();
}

VoxelModel lampPost(Ctx& c) {
    const MaterialId wood = c.mat("wood", "timber_dark");
    const MaterialId lamp = c.mat("lamp", "lantern_glow");
    const MaterialId iron = c.mat("metal", "iron_dark");
    ModelBuilder b({-8, -6, -8}, {9, 40, 9}, c.scale);
    b.box({-1, -6, -1}, {1, 30, 1}, wood);
    b.box({-1, 30, -1}, {6, 31, 1}, wood);
    b.box({3, 24, -2}, {7, 28, 2}, lamp);
    b.box({3, 29, -2}, {7, 29, 2}, iron);
    b.box({3, 23, -2}, {7, 23, 2}, iron);
    return b.build();
}

VoxelModel tower(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId brickA = c.mat("brick", "stone_brick");
    const MaterialId brickB = c.mat("brickAlt", "stone_brick_dark");
    const MaterialId moss = c.mat("moss", "moss");
    const MaterialId roofA = c.mat("roof", "roof_slate");
    const MaterialId roofB = c.mat("roofAlt", "roof_slate_dark");
    const MaterialId floorM = c.mat("floor", "planks");
    const bool ruined = rng.chance(c.num("ruinChance", 0.5f));
    const int R = rng.rangeInt(24, 30);
    const int H = rng.rangeInt(130, 190);
    const int wall = 5;
    const int roofH = static_cast<int>(R * rng.range(1.8f, 2.4f));
    ModelBuilder b({-R - 26, -32, -R - 26}, {R + 27, H + roofH + 12, R + 27}, c.scale);
    const u64 seed = rng.next();

    for (int z = -R; z <= R; ++z)
        for (int x = -R; x <= R; ++x) {
            const float d = std::sqrt(static_cast<float>(x * x + z * z));
            if (d > R + 0.5f) continue;
            const float ang = std::atan2(static_cast<float>(z), static_cast<float>(x));
            int localTop = H;
            if (ruined) localTop = static_cast<int>(H * (0.55f + 0.3f * (0.5f + 0.5f * valueNoise3(vec3(ang * 2.2f, 0, 0), seed))));
            for (int y = -32; y < localTop; ++y) {
                const bool isWall = d > R - wall;
                if (y < 0 || isWall) {
                    // Brick pattern: rows of 4, staggered columns along the circumference.
                    const int row = (y + 64) / 4;
                    const int col = static_cast<int>((ang + PI) * R / 7.0f + (row % 2) * 0.5f);
                    MaterialId m = hashToFloat(hash3(row, col, 0, seed)) < 0.35f ? brickB : brickA;
                    if (isWall && y > 0 && valueNoise3(vec3(x, y, z) * 0.08f, seed + 3) > 0.45f) m = moss;
                    b.set({x, y, z}, m);
                } else if (!ruined && y > 0 && y % 40 == 0) {
                    b.set({x, y, z}, floorM);
                }
            }
        }
    // Door and window slits.
    b.box({-5, 0, -R - 1}, {5, 22, -R + wall + 1}, AIR);
    for (int y = 30; y < H - 15; y += 34)
        for (int k = 0; k < 4; ++k) {
            const float a = k * PI / 2 + (y / 34) * 0.7f;
            const ivec3 p(static_cast<int>(std::cos(a) * (R - 2)), y, static_cast<int>(std::sin(a) * (R - 2)));
            b.box(p - ivec3(2, 0, 2), p + ivec3(2, 12, 2), AIR);
        }
    if (!ruined) {
        // Battlement ring and conical roof.
        for (int z = -R - 3; z <= R + 3; ++z)
            for (int x = -R - 3; x <= R + 3; ++x) {
                const float d = std::sqrt(static_cast<float>(x * x + z * z));
                if (d <= R + 3 && d > R - 1)
                    for (int y = H - 6; y < H; ++y) b.set({x, y, z}, brickB);
                const float rr = R + 5.0f;
                if (d > rr) continue;
                const int yTop = H + static_cast<int>((1.0f - d / rr) * roofH);
                const MaterialId m = (static_cast<int>(d) / 3) % 2 ? roofA : roofB;
                for (int y = H; y <= yTop; ++y)
                    if (y >= yTop - 2) b.set({x, y, z}, m);
            }
    } else {
        // Rubble around the base.
        for (int i = 0; i < 40; ++i) {
            const float a = rng.range(0, 2 * PI);
            const float d = rng.range(R * 0.8f, R + 22.0f);
            b.blob(vec3(std::cos(a) * d, 1, std::sin(a) * d), vec3(rng.range(2, 5), rng.range(1.5f, 3), rng.range(2, 5)),
                   rng.chance(0.5f) ? brickA : brickB, 0.2f, 0.4f, rng.next(), true);
        }
    }
    return b.build();
}

VoxelModel stoneCircle(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stone = c.mat("stone", "stone_light");
    const MaterialId stoneAlt = c.mat("stoneAlt", "stone");
    const MaterialId moss = c.mat("moss", "moss");
    const int count = rng.rangeInt(9, 13);
    const float radius = rng.range(55, 75);
    ModelBuilder b({-90, -14, -90}, {91, 50, 91}, c.scale);
    const u64 seed = rng.next();
    for (int i = 0; i < count; ++i) {
        if (rng.chance(0.15f)) continue; // fallen / missing stones
        const float a = i * 2 * PI / count;
        const vec3 base(std::cos(a) * radius, 0, std::sin(a) * radius);
        const float h = rng.range(24, 40), w = rng.range(4.5f, 6.5f), d = rng.range(3, 4.5f);
        const vec3 lean(rng.range(-0.08f, 0.08f), 1, rng.range(-0.08f, 0.08f));
        for (int y = -10; y < static_cast<int>(h); ++y) {
            const vec3 cpos = base + lean * static_cast<float>(y);
            const float taper = 1.0f - 0.25f * std::max(0, y) / h;
            for (int z = -8; z <= 8; ++z)
                for (int x = -8; x <= 8; ++x) {
                    // Rotate the slab to face the center.
                    const float lx = x * std::cos(a) + z * std::sin(a);
                    const float lz = -x * std::sin(a) + z * std::cos(a);
                    const vec3 p = cpos + vec3(x, 0, z);
                    const float n = valueNoise3(p * 0.3f, seed) * 0.8f;
                    if (std::abs(lz) > w * taper + n || std::abs(lx) > d * taper + n) continue;
                    MaterialId m = valueNoise3(p * 0.2f, seed + 1) > 0.2f ? stoneAlt : stone;
                    if (valueNoise3(p * 0.15f, seed + 2) > 0.35f) m = moss;
                    b.set(ivec3(glm::floor(p)), m);
                }
        }
    }
    // Altar stone.
    b.blob(vec3(0, 2, 0), vec3(9, 4, 6), stone, 0.15f, 0.3f, rng.next(), false);
    return b.build();
}

VoxelModel ruins(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId brickA = c.mat("brick", "sandstone_brick");
    const MaterialId brickB = c.mat("brickAlt", "sandstone_brick_dark");
    const MaterialId moss = c.mat("overgrowth", "vine");
    ModelBuilder b({-60, -12, -60}, {61, 60, 61}, c.scale);
    const u64 seed = rng.next();
    const int walls = rng.rangeInt(3, 6);
    for (int w = 0; w < walls; ++w) {
        const ivec3 start(rng.rangeInt(-40, 40), 0, rng.rangeInt(-40, 40));
        const bool alongX = rng.chance(0.5f);
        const int len = rng.rangeInt(20, 50);
        const int maxH = rng.rangeInt(18, 45);
        for (int i = 0; i < len; ++i) {
            const int h = static_cast<int>(maxH * (0.35f + 0.65f * (0.5f + 0.5f * valueNoise3(vec3(i * 0.15f, w, 0), seed))));
            for (int y = -10; y < h; ++y)
                for (int t = 0; t < 4; ++t) {
                    const ivec3 p = start + (alongX ? ivec3(i, y, t) : ivec3(t, y, i));
                    const int row = (y + 64) / 3;
                    const int col = (i + (row % 2) * 3) / 6;
                    MaterialId m = hashToFloat(hash3(row, col, w, seed)) < 0.4f ? brickB : brickA;
                    if (y > 2 && hashToFloat(hash3(p.x, p.y, p.z, seed + 9)) < 0.04f) continue; // erosion holes
                    if (valueNoise3(vec3(p) * 0.12f, seed + 4) > 0.5f) m = moss;
                    b.set(p, m);
                }
        }
    }
    // A few broken pillars.
    for (int i = 0; i < rng.rangeInt(2, 5); ++i) {
        const vec3 p(rng.range(-45, 45), 0, rng.range(-45, 45));
        b.capsule(p - vec3(0, 8, 0), p + vec3(0, rng.range(10, 40), 0), 4.5f, 4.0f, brickA);
    }
    return b.build();
}

// ---------------------------------------------------------------------------- forest floor
// Small things that make the ground look alive: ferns, dead wood, twigs, pebbles, mushrooms, flower clumps.

// Fern: arching fronds from a center, each with alternating leaflets that are longest in the middle of the frond.
VoxelModel fern(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId leaf = c.mat("leaves", "fern");
    const MaterialId leafDark = c.mat("leavesAlt", "fern_dark");
    const float size = c.lenRange("radius", 7.0f, 12.0f);
    const float curlChance = c.num("curlChance", 0.25f);
    const int ext = static_cast<int>(size * 1.4f) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, ext + 1, ext + 1}, c.scale);
    // One frond: arch up and out, leaflets alternate left/right and are longest in the middle. A curled frond rolls
    // its tip into a spiral (like an unfolding young fern).
    auto frond = [&](float az, float L, float rise, bool curled, MaterialId m) {
        const vec3 dir(std::cos(az), 0, std::sin(az)), perp(-dir.z, 0, dir.x);
        const float sEnd = curled ? 0.7f : 1.0f;
        const int steps = static_cast<int>(L * 1.6f);
        vec3 p(0.0f);
        for (int i = 0; i <= steps; ++i) {
            const float s = static_cast<float>(i) / steps;
            if (s > sEnd) break;
            p = dir * (L * s) + vec3(0, L * rise * s * (1.0f - s) * 1.2f + 0.5f, 0);
            b.setIfAir(ivec3(glm::floor(p)), leafDark);
            if (s < 0.1f) continue;
            const float w = L * 0.28f * std::pow(std::sin(PI * s), 0.8f);
            const int side = (i % 2) ? 1 : -1; // alternate sides, every step
            for (int k = 1; k <= static_cast<int>(w + 0.5f); ++k) {
                const vec3 q = p + perp * static_cast<float>(side * k) + dir * (k * 0.3f) - vec3(0, k * 0.3f, 0);
                b.setIfAir(ivec3(glm::floor(q)), m);
            }
        }
        if (!curled) return;
        // Spiral: forward, up, back and in, shrinking radius.
        const float R = L * 0.13f;
        const int n = static_cast<int>(R * 14) + 8;
        for (int i = 0; i <= n; ++i) {
            const float th = 1.85f * PI * i / n;
            const float r = R * (1.0f - 0.75f * i / n);
            const vec3 q = p + dir * (r * std::sin(th)) + vec3(0, r * (1.0f - std::cos(th)), 0);
            b.setIfAir(ivec3(glm::floor(q)), i % 3 == 0 ? m : leafDark);
        }
    };
    const int fronds = rng.rangeInt(7, 12);
    const float az0 = rng.range(0, 2 * PI);
    for (int f = 0; f < fronds; ++f)
        frond(az0 + f * 2 * PI / fronds + rng.range(-0.25f, 0.25f), size * rng.range(0.75f, 1.1f), rng.range(1.8f, 3.0f),
              rng.chance(curlChance), rng.chance(0.4f) ? leafDark : leaf);
    // Young fiddleheads standing up in the middle.
    for (int i = rng.chance(0.6f) ? rng.rangeInt(1, 3) : 0; i > 0; --i) {
        const vec3 base(rng.range(-1.5f, 1.5f), 0, rng.range(-1.5f, 1.5f));
        const float h = size * rng.range(0.3f, 0.5f);
        for (int y = 0; y < static_cast<int>(h); ++y) b.setIfAir(ivec3(glm::floor(base)) + ivec3(0, y, 0), leafDark);
        const float az = rng.range(0, 2 * PI);
        const vec3 dir(std::cos(az), 0, std::sin(az));
        const float R = 1.8f;
        for (int k = 0; k <= 14; ++k) {
            const float th = 1.9f * PI * k / 14;
            const float r = R * (1.0f - 0.6f * k / 14);
            const vec3 q = base + vec3(0, h, 0) + dir * (r * std::sin(th)) + vec3(0, r * (1.0f - std::cos(th)) * 0.9f, 0);
            b.setIfAir(ivec3(glm::floor(q)), leaf);
        }
    }
    return b.build();
}

// Mushroom cap; `dots` (optional) are single white voxels scattered over the upper cap surface, never touching.
void mushroomCap(ModelBuilder& b, Rng& rng, vec3 top, float r, MaterialId cap, MaterialId dots, float squash = 0.55f) {
    b.blob(top, vec3(r, r * squash, r), cap, 0.1f, 0.5f, rng.next(), true, 0.0f, AIR, 0.0f, -0.05f);
    if (dots == AIR) return;
    const int R = static_cast<int>(r) + 2;
    const ivec3 c = ivec3(glm::floor(top));
    const u64 seed = rng.next();
    for (int z = -R; z <= R; ++z)
        for (int x = -R; x <= R; ++x)
            for (int y = R; y >= -1; --y) {
                const ivec3 v = c + ivec3(x, y, z);
                const MaterialId m = b.get(v);
                if (m == AIR) continue;
                if (m == cap && hashToFloat(hash3(v.x, v.y, v.z, seed)) < 0.22f && b.get(v + ivec3(1, 0, 0)) != dots &&
                    b.get(v - ivec3(1, 0, 0)) != dots && b.get(v + ivec3(0, 0, 1)) != dots && b.get(v - ivec3(0, 0, 1)) != dots)
                    b.set(v, dots);
                break;
            }
}

// One mushroom of a kind. Sizes in design units (0.1 m); the game exaggerates them slightly for readability.
//   fly_agaric: white stem with bulb and ring, red hemispherical cap with white dots
//   porcini:    thick bulbous light stem, thick brown cap
//   chanterelle: yellow funnel, wavy rim, short
//   trumpet:    black-grey hollow funnel (horn of plenty)
//   foxfire:    tiers of small pale caps in a tight clump, glow at night (D-W33)
//   brown:      generic brown cap; fairy: small pale cap on a thin stem (fairy rings)
void mushroom(ModelBuilder& b, Rng& rng, const MaterialRegistry& mats, const std::string& kind, vec3 p, float big) {
    const MaterialId stem = mats.id("mushroom_stem");
    if (kind == "fly_agaric") {
        const float h = 2.0f + big * 3.0f, rs = 0.55f + big * 0.4f;
        b.blob(p + vec3(0, 0.4f, 0), vec3(rs + 0.6f, 0.9f, rs + 0.6f), stem, 0.0f, 0.0f, 0, true); // bulb
        b.capsule(p, p + vec3(0, h, 0), rs, rs * 0.85f, stem, true);
        const ivec3 ring = ivec3(glm::floor(p + vec3(0, h * 0.68f, 0)));
        for (int z = -1; z <= 1; ++z)
            for (int x = -1; x <= 1; ++x) b.setIfAir(ring + ivec3(x, 0, z), mats.id("mushroom_ring"));
        mushroomCap(b, rng, p + vec3(0, h + 0.3f, 0), 1.6f + big * 1.6f, mats.id("mushroom_cap_red"), mats.id("mushroom_dots"), 0.6f);
    } else if (kind == "porcini") {
        const float h = 1.5f + big * 2.0f, rs = 0.9f + big * 0.8f;
        b.blob(p + vec3(0, h * 0.45f, 0), vec3(rs, h * 0.6f, rs), mats.id("porcini_stem"), 0.1f, 0.6f, rng.next(), true);
        mushroomCap(b, rng, p + vec3(0, h + 0.2f, 0), 1.6f + big * 1.4f, mats.id("porcini_cap"), AIR, 0.7f);
    } else if (kind == "chanterelle") {
        const float h = 1.0f + big * 1.5f, r = 1.0f + big * 1.2f;
        const MaterialId m = mats.id("chanterelle");
        b.capsule(p, p + vec3(0, h, 0), 0.5f, 0.7f, m, true);
        b.field(p + vec3(-r - 1, h - 1, -r - 1), p + vec3(r + 1, h + 2, r + 1), [&](vec3 q) -> MaterialId {
            const vec3 d = q - (p + vec3(0, h, 0));
            const float rad = glm::length(vec2(d.x, d.z));
            const float wave = 0.4f * std::sin(std::atan2(d.z, d.x) * 5.0f);
            const float rimY = rad * 0.55f + wave; // funnel: rises outwards
            return (rad <= r && d.y >= rimY - 0.9f && d.y <= rimY + 0.4f) ? m : AIR;
        }, true);
    } else if (kind == "trumpet") {
        const float h = 2.0f + big * 3.0f, r = 0.8f + big * 0.9f;
        const MaterialId m = mats.id("black_trumpet");
        b.field(p + vec3(-r - 1, 0, -r - 1), p + vec3(r + 1, h + 1, r + 1), [&](vec3 q) -> MaterialId {
            const vec3 d = q - p;
            const float rad = glm::length(vec2(d.x, d.z));
            const float outer = 0.5f + r * std::pow(glm::clamp(d.y / h, 0.0f, 1.0f), 1.6f);
            return (d.y >= 0 && d.y <= h && rad <= outer && (rad >= outer - 0.9f || d.y < h * 0.3f)) ? m : AIR; // hollow
        }, true);
    } else if (kind == "foxfire") {
        const float h = 1.0f + big * 3.2f;
        b.capsule(p, p + vec3(0, h, 0), 0.5f, 0.5f, stem, true);
        const float r = 1.0f + big * 1.3f;
        const MaterialId cap = mats.id("foxfire_cap"), gills = mats.id("foxfire_gills");
        const vec3 top = p + vec3(0, h + 0.3f, 0);
        mushroomCap(b, rng, top, r, cap, AIR, 0.5f);
        // Bright gills under the cap: hidden by day, at night they light the ground and the wood below.
        const ivec3 t = ivec3(glm::floor(top));
        const int R = static_cast<int>(r) + 1;
        for (int z = -R; z <= R; ++z)
            for (int x = -R; x <= R; ++x) {
                if (static_cast<float>(x * x + z * z) > r * r) continue;
                for (int y = -2; y <= 1; ++y) {
                    const ivec3 v = t + ivec3(x, y, z);
                    if (b.get(v + ivec3(0, 1, 0)) == cap && b.get(v) == AIR) b.set(v, gills);
                }
            }
    } else {
        const bool fairy = kind == "fairy";
        const float h = fairy ? 1.0f + big * 1.5f : 1.0f + big * 3.5f;
        b.capsule(p, p + vec3(0, h, 0), fairy ? 0.5f : 0.5f + big * 0.4f, 0.5f, stem, true);
        mushroomCap(b, rng, p + vec3(0, h + 0.4f, 0), fairy ? 0.9f + big * 0.6f : 1.1f + big * 1.8f,
                    mats.id(fairy ? "fairy_cap" : "mushroom_cap_brown"), AIR);
    }
}

// Fallen log: lying trunk with cut ends, moss on top, broken branch stubs, sometimes shelf fungi.
VoxelModel fallenLog(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "deadwood");
    const MaterialId cut = c.mat("cut", "wood_cut");
    const MaterialId moss = c.mat("moss", "moss");
    const MaterialId fungus = c.mat("fungus", "mushroom_cap_brown");
    const float L = c.lenRange("length", 25.0f, 55.0f);
    const float r = c.lenRange("radius", 2.5f, 4.5f);
    const bool plate = rng.chance(c.num("rootPlate", 0.0f)); // uprooted tree: root plate standing up at one end (D-G9)
    const float plateR = r * rng.range(2.3f, 2.9f);
    const int ext = static_cast<int>(std::max(L * 0.5f + r, plateR + 4.0f)) + 6;
    const int top = static_cast<int>(plate ? r * 0.8f + plateR * 1.1f : r * 3) + 8;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, top, ext + 1}, c.scale);
    const vec3 a(-L * 0.5f, r * 0.8f, rng.range(-2, 2)), e(L * 0.5f, r * 0.75f + rng.range(-1, 1), rng.range(-2, 2));
    b.capsule(a, e, r, r * rng.range(0.75f, 0.95f), bark);
    // Cut faces: flatten the rounded capsule ends and show light wood.
    const u64 seed = rng.next();
    for (int z = -ext; z <= ext; ++z)
        for (int y = -4; y < static_cast<int>(r * 3) + 8; ++y)
            for (int x = -ext; x <= ext; ++x) {
                const MaterialId m = b.get({x, y, z});
                if (m == AIR) continue;
                if (x < static_cast<int>(a.x) || x > static_cast<int>(e.x)) b.set({x, y, z}, AIR);
                else if (x == static_cast<int>(a.x) || x == static_cast<int>(e.x)) b.set({x, y, z}, cut);
                else if (b.get({x, y + 1, z}) == AIR && valueNoise3(vec3(x, y, z) * 0.2f, seed) > -0.1f) b.set({x, y, z}, moss);
            }
    if (plate) {
        // Disc of earth held by the roots, a little ragged, with root strands sticking out of its face.
        const MaterialId soil = c.mat("soil", "dirt"), root = c.mat("root", "deadwood");
        const vec3 pc(a.x - 2.0f, r * 0.8f + plateR * 0.25f, a.z);
        const u64 ps = rng.next();
        const int R = static_cast<int>(plateR) + 2;
        for (int dz = -R; dz <= R; ++dz)
            for (int dy = -R; dy <= R; ++dy) {
                const float d = std::sqrt(static_cast<float>(dz * dz + dy * dy));
                const float edge = plateR * (0.85f + 0.2f * valueNoise3(vec3(0.0f, dy * 0.25f, dz * 0.25f), ps));
                if (d > edge || pc.y + dy < -2.0f) continue;
                const int thick = d < edge * 0.6f ? 4 : 2;
                for (int t = 0; t < thick; ++t)
                    b.set(ivec3(static_cast<int>(pc.x) - t, static_cast<int>(pc.y) + dy, static_cast<int>(pc.z) + dz), soil);
            }
        for (int i = rng.rangeInt(7, 12); i > 0; --i) {
            const float az = rng.range(0.0f, 2.0f * PI);
            const vec3 dir(rng.range(-0.6f, -0.1f), std::sin(az), std::cos(az));
            b.capsule(pc + vec3(-1.0f, 0, 0), pc + glm::normalize(dir) * plateR * rng.range(0.7f, 1.05f), r * 0.22f, 0.6f, root);
        }
    }
    for (int i = rng.rangeInt(1, 3); i > 0; --i) {
        const vec3 p = glm::mix(a, e, rng.range(0.2f, 0.8f)) + vec3(0, r * 0.6f, 0);
        b.capsule(p, p + dirFromAngles(rng.range(0, 2 * PI), rng.range(0.2f, 1.0f)) * rng.range(4.0f, 10.0f), 1.0f, 0.6f, bark);
    }
    // Cauliflower fungus (Krause Glucke): a frilly, cream-colored ball at the foot of the log.
    if (rng.chance(c.num("cauliflowerChance", 0.2f))) {
        const vec3 p = glm::mix(a, e, rng.range(0.2f, 0.8f)) + vec3(0, 1.5f, (rng.chance(0.5f) ? 1.0f : -1.0f) * (r + 1.5f));
        b.blob(p, vec3(2.6f, 2.0f, 2.6f), c.mat("cauliflower", "cauliflower_fungus"), 0.45f, 0.9f, rng.next(), true, 0.45f);
    }
    if (rng.chance(c.num("fungusChance", 0.5f)))
        for (int i = rng.rangeInt(2, 5); i > 0; --i) {
            const float side = rng.chance(0.5f) ? 1.0f : -1.0f;
            const vec3 p = glm::mix(a, e, rng.range(0.15f, 0.85f)) + vec3(0, rng.range(-0.3f, 0.3f) * r, side * (r + 0.5f));
            b.blob(p, vec3(rng.range(1.5f, 2.8f), 0.8f, rng.range(1.5f, 2.5f)), fungus, 0.1f, 0.5f, rng.next(), true);
        }
    return b.build();
}

// Tree stump: short trunk with roots, cut or broken top, moss and occasional mushrooms.
VoxelModel stump(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "deadwood");
    const MaterialId cut = c.mat("cut", "wood_cut");
    const MaterialId moss = c.mat("moss", "moss");
    const float r = c.lenRange("radius", 3.0f, 5.0f);
    const float h = c.lenRange("height", 4.0f, 9.0f);
    const bool broken = rng.chance(0.45f);
    const int ext = static_cast<int>(r * 3.2f) + 4;
    ModelBuilder b({-ext, -6, -ext}, {ext + 1, static_cast<int>(h) + 10, ext + 1}, c.scale);
    b.capsule(vec3(0, -3, 0), vec3(0, h + 4, 0), r * 1.1f, r, bark);
    roots(b, rng, r, bark);
    const u64 seed = rng.next();
    const int R = static_cast<int>(r) + 2;
    for (int z = -R; z <= R; ++z)
        for (int x = -R; x <= R; ++x) {
            const float top = broken ? h + 3.5f * (0.5f + 0.5f * valueNoise3(vec3(x * 0.6f, 0, z * 0.6f), seed)) : h;
            bool first = true;
            for (int y = static_cast<int>(h) + 9; y >= 0; --y) {
                if (b.get({x, y, z}) == AIR) continue;
                if (y > top) {
                    b.set({x, y, z}, AIR);
                    continue;
                }
                if (first) b.set({x, y, z}, broken ? bark : cut);
                first = false;
            }
        }
    // Moss on one side, low down.
    const float mossAz = rng.range(0, 2 * PI);
    for (int z = -ext; z <= ext; ++z)
        for (int y = 0; y < static_cast<int>(h * 0.7f); ++y)
            for (int x = -ext; x <= ext; ++x)
                if (b.get({x, y, z}) == bark && std::cos(std::atan2(static_cast<float>(z), static_cast<float>(x)) - mossAz) > 0.3f &&
                    valueNoise3(vec3(x, y, z) * 0.3f, seed + 1) > -0.2f)
                    b.set({x, y, z}, moss);
    if (rng.chance(0.4f)) {
        const MaterialId capM = c.mat("cap", "mushroom_cap_brown");
        for (int i = rng.rangeInt(1, 3); i > 0; --i) {
            const float az = rng.range(0, 2 * PI);
            const vec3 base(std::cos(az) * (r + 2.5f), 0, std::sin(az) * (r + 2.5f));
            const float sh = rng.range(1.5f, 3.0f);
            b.capsule(base, base + vec3(0, sh, 0), 0.6f, 0.6f, c.mat("stem", "mushroom_stem"), true);
            mushroomCap(b, rng, base + vec3(0, sh + 0.5f, 0), rng.range(1.2f, 2.0f), capM, AIR);
        }
    }
    return b.build();
}

// Twigs and leaf litter: a few thin sticks with side twigs lying on the ground, some brown leaves.
VoxelModel twigs(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId wood = c.mat("wood", "deadwood");
    const MaterialId litterA = c.mat("litter", "leaf_litter");
    const MaterialId litterB = c.mat("litterAlt", "leaf_litter_dark");
    const float spread = c.lenRange("radius", 5.0f, 9.0f);
    const int ext = static_cast<int>(spread) + 14;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 6, ext + 1}, c.scale);
    for (int i = rng.rangeInt(2, 6); i > 0; --i) {
        const vec3 p(rng.range(-spread, spread) * 0.6f, 0.5f, rng.range(-spread, spread) * 0.6f);
        const float az = rng.range(0, 2 * PI);
        const vec3 d(std::cos(az), rng.range(0.0f, 0.08f), std::sin(az));
        const float len = rng.range(4.0f, 14.0f);
        b.capsule(p, p + d * len, 0.55f, 0.5f, wood);
        if (len > 7.0f) {
            const vec3 q = p + d * (len * rng.range(0.3f, 0.7f));
            const float az2 = az + (rng.chance(0.5f) ? 0.7f : -0.7f);
            b.capsule(q, q + vec3(std::cos(az2), 0.05f, std::sin(az2)) * rng.range(2.0f, 5.0f), 0.5f, 0.5f, wood);
        }
    }
    for (int i = rng.rangeInt(6, 20); i > 0; --i)
        b.setIfAir(ivec3(static_cast<int>(rng.range(-spread, spread)), 0, static_cast<int>(rng.range(-spread, spread))),
                   rng.chance(0.5f) ? litterA : litterB);
    return b.build();
}

// Pebbles: a small group of round stones, partly sunk into the ground.
VoxelModel pebbles(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stones[3] = {c.mat("stone", "stone"), c.mat("stoneAlt", "stone_dark"), c.mat("stoneLight", "stone_light")};
    const float spread = c.lenRange("radius", 3.0f, 7.0f);
    const vec2 size(c.lenNum("sizeMin", 0.7f), c.lenNum("sizeMax", 2.2f));
    const int ext = static_cast<int>(spread + size.y) + 3;
    ModelBuilder b({-ext, -3, -ext}, {ext + 1, static_cast<int>(size.y * 2) + 3, ext + 1}, c.scale);
    for (int i = rng.rangeInt(2, 7); i > 0; --i) {
        const float r = rng.range(size.x, size.y);
        const vec3 p(rng.range(-spread, spread), r * 0.2f, rng.range(-spread, spread));
        b.blob(p, vec3(r * rng.range(0.9f, 1.3f), r * rng.range(0.6f, 0.9f), r * rng.range(0.9f, 1.3f)), stones[rng.next() % 3],
               0.2f, 0.8f, rng.next(), false);
    }
    return b.build();
}

// Mushroom group: 1-6 mushrooms of one kind (cap material from params), different sizes.
// Mushroom group of one kind ("kind" param, see mushroom()).
VoxelModel mushrooms(Ctx& c) {
    Rng& rng = c.rng;
    const std::string kind = c.params.value("kind", std::string("brown"));
    const float spread = c.lenRange("radius", 2.0f, 5.0f);
    const int ext = static_cast<int>(spread) + 8;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, 14, ext + 1}, c.scale);
    const int maxN = static_cast<int>(c.num("count", 6.0f));
    for (int i = rng.rangeInt(1, maxN); i > 0; --i)
        mushroom(b, rng, c.mats, kind, vec3(rng.range(-spread, spread), 0, rng.range(-spread, spread)), rng.range(0.0f, 1.0f));
    return b.build();
}

// Fairy ring: small pale mushrooms on a circle (1.5-4 m), a few gaps.
VoxelModel fairyRing(Ctx& c) {
    Rng& rng = c.rng;
    const float R = c.lenRange("radius", 15.0f, 40.0f);
    const int ext = static_cast<int>(R) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 6, ext + 1}, c.scale);
    const int n = static_cast<int>(R * 2 * PI / 3.0f);
    for (int i = 0; i < n; ++i) {
        if (rng.chance(0.2f)) continue;
        const float a = i * 2 * PI / n + rng.range(-0.05f, 0.05f);
        const float rr = R + rng.range(-1.5f, 1.5f);
        mushroom(b, rng, c.mats, "fairy", vec3(std::cos(a) * rr, 0, std::sin(a) * rr), rng.range(0.0f, 1.0f));
    }
    return b.build();
}

// Anthill: a ragged cone of needles and twigs.
VoxelModel anthill(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId a = c.mat("material", "anthill"), bMat = c.mat("materialAlt", "anthill_light");
    const MaterialId twig = c.mat("twig", "deadwood");
    const float R = c.lenRange("radius", 6.0f, 10.0f);
    const float H = R * rng.range(0.7f, 1.0f);
    const u64 seed = rng.next();
    const int ext = static_cast<int>(R) + 3;
    ModelBuilder b({-ext, -2, -ext}, {ext + 1, static_cast<int>(H) + 4, ext + 1}, c.scale);
    b.field(vec3(-ext, -2, -ext), vec3(ext, H + 2, ext), [&](vec3 p) -> MaterialId {
        const float rad = glm::length(vec2(p.x, p.z));
        if (rad > R || p.y < -1.0f) return AIR;
        const float h = H * std::pow(std::max(0.0f, 1.0f - rad / R), 0.8f) * (0.9f + 0.15f * valueNoise3(p * 0.5f, seed));
        if (p.y > h) return AIR;
        return hashToFloat(hash3(static_cast<int>(p.x * 7), static_cast<int>(p.y * 7), static_cast<int>(p.z * 7), seed)) < 0.3f ? bMat : a;
    });
    for (int i = rng.rangeInt(3, 7); i > 0; --i) {
        const float az = rng.range(0, 2 * PI), rr = rng.range(0.2f, 0.8f) * R;
        const vec3 p(std::cos(az) * rr, H * std::pow(1.0f - rr / R, 0.8f), std::sin(az) * rr);
        b.capsule(p, p + vec3(rng.range(-3, 3), rng.range(-1, 1), rng.range(-3, 3)), 0.5f, 0.5f, twig);
    }
    return b.build();
}

// Molehill: small mound of loose dark soil.
VoxelModel molehill(Ctx& c) {
    Rng& rng = c.rng;
    const float R = c.lenRange("radius", 2.5f, 4.0f);
    ModelBuilder b({-8, -2, -8}, {9, 6, 9}, c.scale);
    b.blob(vec3(0, -0.5f, 0), vec3(R, R * 0.7f, R), c.mat("material", "dirt_loose"), 0.3f, 0.6f, rng.next(), false, 0.15f, AIR,
           0.0f, 0.0f);
    return b.build();
}

// Flower clump: a few flowers of mostly one color on stems of different height, leaves at the base. Big heads are
// a plus shape (poppy, daisy), small ones a single voxel.
VoxelModel flowerClump(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stem = c.mat("stem", "grass_blade_dark");
    std::vector<MaterialId> heads;
    if (c.params.contains("colors"))
        for (const auto& n : c.params["colors"]) heads.push_back(c.mats.id(n.get<std::string>()));
    if (heads.empty()) heads.push_back(c.mats.id("flower_red"));
    const MaterialId center = c.params.contains("center") ? c.mat("center", "flower_center") : AIR;
    const bool bigHeads = c.num("bigHeads", 0.5f) > rng.range(0.0f, 1.0f);
    const MaterialId mainHead = heads[rng.next() % heads.size()];
    const float spread = c.lenRange("radius", 1.5f, 3.5f);
    const vec2 hRange(c.lenNum("stemMin", 2.0f), c.lenNum("stemMax", 6.0f));
    const int ext = static_cast<int>(spread) + 3;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hRange.y) + 4, ext + 1}, c.scale);
    for (int i = rng.rangeInt(3, 8); i > 0; --i) {
        const ivec3 base(static_cast<int>(std::round(rng.range(-spread, spread))), 0, static_cast<int>(std::round(rng.range(-spread, spread))));
        const int h = static_cast<int>(rng.range(hRange.x, hRange.y));
        for (int y = 0; y < h; ++y) b.setIfAir(base + ivec3(0, y, 0), stem);
        b.setIfAir(base + ivec3(rng.chance(0.5f) ? 1 : -1, 0, 0), stem); // leaf
        const MaterialId head = rng.chance(0.8f) ? mainHead : heads[rng.next() % heads.size()];
        const ivec3 top = base + ivec3(0, h, 0);
        if (bigHeads) {
            for (const ivec3 o : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)}) b.set(top + o, head);
            b.set(top, center != AIR ? center : head);
        } else {
            b.set(top, head);
        }
    }
    return b.build();
}

// Weeping willow: thick, gnarled, often leaning trunk, wide arching limbs and long curtains of hanging leaf strands
// that reach almost to the ground.
VoxelModel treeWillow(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "willow_bark");
    const LeafTones tones = leafTones(c, "willow_leaves", "willow_leaves_dark", "willow_leaves_light");
    const float height = c.lenRange("height", 110, 160);
    const float r0 = c.lenRange("trunkRadius", 6.0f, 9.0f);
    const float crown = c.lenRange("crownRadius", 55, 75);
    const int strands = static_cast<int>(c.num("strands", 320));
    FoliageStyle st;
    st.puffR = vec2(3.0f, 5.0f);
    st.puffsPerLobe = 9;
    st.branchR = 1.0f;
    const int ext = extentFor(crown * 1.5f);
    ModelBuilder b({-ext, -12, -ext}, {ext, static_cast<int>(height) + 24, ext}, c.scale);

    // Leaning, bending trunk.
    const vec2 lean = vec2(rng.range(-1, 1), rng.range(-1, 1)) * rng.range(0.0f, 1.6f);
    std::vector<vec3> trunk;
    const float fy = height * rng.range(0.3f, 0.42f);
    for (int i = 0; i <= 4; ++i) {
        const float t = i / 4.0f;
        trunk.push_back(vec3(lean.x * t * t * fy * 0.25f, fy * t, lean.y * t * t * fy * 0.25f) +
                        (i > 0 && i < 4 ? vec3(rng.range(-2, 2), 0, rng.range(-2, 2)) : vec3(0.0f)));
    }
    TrunkStyle ts;
    ts.gnarl = rng.range(0.5f, 0.85f);
    ts.flare = rng.range(0.5f, 0.9f);
    ts.barkDark = c.mat("barkDark", "willow_bark_dark");
    gnarledTrunk(b, trunk, r0, r0 * 0.85f, bark, rng.next(), ts);
    roots(b, rng, r0, bark);
    burls(b, rng, trunk, r0, bark, rng.rangeInt(1, 3));
    if (rng.chance(0.5f)) surfaceRoots(b, rng, r0, bark, rng.rangeInt(3, 5));

    const vec3 fork = trunk.back();
    const float crownH = height - fork.y;
    const vec3 center = fork + vec3(0, crownH * 0.55f, 0);
    const vec3 radii(crown * rng.range(0.9f, 1.1f), crownH * 0.45f, crown * rng.range(0.9f, 1.1f));
    std::vector<std::vector<vec3>> skeleton;
    const int limbs = rng.rangeInt(4, 6);
    const float az0 = rng.range(0, 2 * PI);
    for (int i = 0; i < limbs; ++i) {
        const float az = az0 + i * 2 * PI / limbs + rng.range(-0.3f, 0.3f);
        const vec3 d = dirFromAngles(az, rng.range(0.35f, 0.8f));
        const auto main = limb(rng, fork, center + vec3(d.x * radii.x, d.y * radii.y, d.z * radii.z) * 0.75f, crown * 0.12f);
        drawLimb(b, main, r0 * 0.5f, 1.4f, bark);
        skeleton.push_back(main);
    }
    // Rounded top of lobes, only on the upper half of the envelope.
    const auto lobes = scatterPuffs(rng, center, radii - vec3(6.0f), vec2(9.0f, 14.0f), 0.35f, -0.1f, 0.85f,
                                    static_cast<int>(c.num("lobes", 34)));
    drawLobes(b, rng, lobes, skeleton, center, radii, bark, tones, st);
    // Hanging curtains: strands start on the outer/upper envelope and fall down, drifting slightly outwards.
    for (int i = 0; i < strands; ++i) {
        vec3 u = randomInBall(rng);
        if (glm::length(vec2(u.x, u.z)) < 0.45f || u.y < -0.35f) continue;
        u = glm::normalize(u);
        vec3 p = center + u * radii * rng.range(0.8f, 1.0f);
        const float len = (p.y - 3.0f) * rng.range(0.45f, 0.95f);
        const vec2 out = glm::normalize(vec2(u.x, u.z) + vec2(1e-4f)) * rng.range(0.03f, 0.1f);
        const MaterialId m = tones.pick(rng, 0.5f);
        for (int k = 0; k < static_cast<int>(len); ++k) {
            p += vec3(out.x, -1.0f, out.y);
            b.setIfAir(ivec3(glm::floor(p)), m);
            if (k % 3 == 0) b.setIfAir(ivec3(glm::floor(p + vec3(rng.range(-1.2f, 1.2f), 0, rng.range(-1.2f, 1.2f)))), m);
        }
    }
    return b.build();
}

// ---------------------------------------------------------------------------- traces of the past
// Dry-stone wall segment along +X from `start`: rows of irregular stones, broken top, gaps, moss on top, vines.

void stoneWall(ModelBuilder& b, Rng& rng, ivec3 start, bool alongX, int len, int maxH, int thick, const WallStyle& ws) {
    const u64 seed = rng.next();
    for (int i = 0; i < len; ++i) {
        // Broken profile: noise top, sometimes collapsed to a stub.
        const float n = valueNoise3(vec3(i * 0.09f, 0, 0), seed);
        int h = static_cast<int>(maxH * glm::clamp(0.55f + 0.6f * n, 0.0f, 1.0f));
        if (valueNoise3(vec3(i * 0.05f, 3, 0), seed) < -0.45f) h = std::min(h, 2);
        for (int y = -3; y < h; ++y)
            for (int t = 0; t < thick; ++t) {
                const ivec3 p = start + (alongX ? ivec3(i, y, t) : ivec3(t, y, i));
                // Stones: rows of 3, staggered blocks of 4-6 (by hash), mortar-free gaps at the outer faces.
                const int row = (y + 64) / 3;
                const int blk = (i + (row % 2) * 3) / 5;
                const u64 hs = hash3(row, blk, t / 3, seed);
                if ((t == 0 || t == thick - 1) && (i + (row % 2) * 3) % 5 == 0 && hashToFloat(hashCombine(hs, 1)) < 0.5f)
                    continue; // joint
                MaterialId m = ws.stones[hs % 3];
                b.set(p, m);
            }
        // Moss on the top, vines hanging down the sides.
        for (int t = 0; t < thick; ++t) {
            const ivec3 top = start + (alongX ? ivec3(i, h - 1, t) : ivec3(t, h - 1, i));
            if (h > 0 && valueNoise3(vec3(top) * 0.2f, seed + 5) > 0.3f - ws.mossAmount * 0.6f) b.set(top, ws.moss);
        }
        if (h > 3 && rng.chance(ws.vineChance))
            for (int side : {-1, thick}) {
                const int drop = rng.rangeInt(2, h);
                for (int k = 0; k < drop; ++k)
                    b.setIfAir(start + (alongX ? ivec3(i, h - 1 - k, side) : ivec3(side, h - 1 - k, i)), ws.vine);
            }
    }
}

WallStyle wallStyle(Ctx& c) {
    WallStyle ws;
    ws.stones[0] = c.mat("stone", "cobblestone");
    ws.stones[1] = c.mat("stoneAlt", "stone_brick_dark");
    ws.stones[2] = c.mat("stoneLight", "stone_light");
    ws.moss = c.mat("moss", "moss");
    ws.vine = c.mat("vine", "vine");
    ws.mossAmount = c.num("mossAmount", 0.6f);
    ws.vineChance = c.num("vineChance", 0.15f);
    return ws;
}

void rubble(ModelBuilder& b, Rng& rng, vec3 center, float spread, int count, const WallStyle& ws) {
    for (int i = 0; i < count; ++i) {
        const vec3 p = center + vec3(rng.range(-spread, spread), 0.3f, rng.range(-spread, spread));
        const float r = rng.range(0.8f, 2.2f);
        b.blob(p, vec3(r * 1.2f, r * 0.7f, r), ws.stones[rng.next() % 3], 0.2f, 0.6f, rng.next(), false);
    }
}

// Remnant of a field or boundary wall: one or two (L-shaped) segments, partly collapsed, with rubble.
VoxelModel wallRuin(Ctx& c) {
    Rng& rng = c.rng;
    const WallStyle ws = wallStyle(c);
    const int len = static_cast<int>(c.lenRange("length", 30.0f, 80.0f));
    const int maxH = static_cast<int>(c.lenRange("height", 5.0f, 14.0f));
    const int thick = rng.rangeInt(4, 6);
    const int ext = len + 10;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, maxH + 4, ext + 1}, c.scale);
    const ivec3 start(-len / 2, 0, -thick / 2);
    stoneWall(b, rng, start, true, len, maxH, thick, ws);
    if (rng.chance(0.4f)) {
        const int len2 = rng.rangeInt(len / 3, len * 2 / 3);
        stoneWall(b, rng, start + ivec3(len - thick, 0, thick), false, len2, maxH, thick, ws);
    }
    rubble(b, rng, vec3(0, 0, thick * 1.5f), len * 0.4f, rng.rangeInt(3, 9), ws);
    return b.build();
}

// Small overgrown ruin: rectangular foundation with partly standing walls (one higher with a window gap), a door
// gap, a broken stone floor with grass in the cracks, rubble, vines and a bush growing inside.
VoxelModel ruinSmall(Ctx& c) {
    Rng& rng = c.rng;
    const WallStyle ws = wallStyle(c);
    const MaterialId floorM = c.mat("floor", "cobblestone");
    const MaterialId grassM = c.mat("grass", "grass_blade_dark");
    const int W = static_cast<int>(c.lenRange("width", 40.0f, 70.0f));
    const int D = static_cast<int>(c.lenRange("depth", 40.0f, 65.0f));
    const int H = static_cast<int>(c.lenRange("height", 14.0f, 32.0f));
    const int t = 5;
    const int ext = std::max(W, D) / 2 + 14;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, H + 6, ext + 1}, c.scale);
    const ivec3 o(-W / 2, 0, -D / 2);
    const int high = rng.rangeInt(0, 3); // which wall stays standing
    const int lens[4] = {W, D, W, D};
    const ivec3 starts[4] = {o, o + ivec3(W - t, 0, 0), o + ivec3(0, 0, D - t), o};
    const bool along[4] = {true, false, true, false};
    for (int i = 0; i < 4; ++i) {
        const int h = i == high ? H : static_cast<int>(H * rng.range(0.15f, 0.5f));
        stoneWall(b, rng, starts[i], along[i], lens[i], h, t, ws);
    }
    // Door gap in the front wall, window gap in the high wall.
    const int door = rng.rangeInt(W / 4, W / 2);
    b.box(o + ivec3(door, 0, -1), o + ivec3(door + 9, H + 2, t + 1), AIR);
    if (H > 18) {
        const ivec3 s = starts[high];
        const int at = lens[high] / 2 - 4;
        b.box(s + (along[high] ? ivec3(at, H / 2, -1) : ivec3(-1, H / 2, at)),
              s + (along[high] ? ivec3(at + 7, H / 2 + 8, t + 1) : ivec3(t + 1, H / 2 + 8, at + 7)), AIR);
    }
    // Floor: cobbles with gaps, grass growing through.
    const u64 seed = rng.next();
    for (int z = o.z + t; z < o.z + D - t; ++z)
        for (int x = o.x + t; x < o.x + W - t; ++x) {
            const float n = valueNoise3(vec3(x * 0.15f, 0, z * 0.15f), seed);
            if (n > 0.1f) continue;
            if (hashToFloat(hash3(x, 0, z, seed)) < 0.2f) b.set({x, -1, z}, grassM), b.set({x, 0, z}, grassM);
            else b.set({x, -1, z}, floorM);
        }
    rubble(b, rng, vec3(0, 0, 0), std::max(W, D) * 0.6f, rng.rangeInt(6, 14), ws);
    // A bush that took over a corner.
    const LeafTones tones = leafTones(c, "bush_leaves", "oak_leaves_dark", "oak_leaves_light");
    FoliageStyle st;
    st.puffR = vec2(2.5f, 4.0f);
    st.puffsPerLobe = 8;
    const vec3 corner = vec3(o) + vec3(rng.chance(0.5f) ? t + 6 : W - t - 6, 5, rng.chance(0.5f) ? t + 6 : D - t - 6);
    drawLobe(b, rng, {corner, 7.0f}, vec3(0, 1, 0), 0.5f, tones, st);
    return b.build();
}

// ---------------------------------------------------------------------------- water and shore
// Reeds / cattails / sedges: a clump of upright stalks; tall ones bend at the top, some carry a cattail head.
VoxelModel reeds(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId stalk = c.mat("stalk", "reed");
    const MaterialId stalkAlt = c.mat("stalkAlt", "reed_dark");
    const MaterialId head = c.mat("head", "cattail");
    const float cattail = c.num("cattailChance", 0.3f);
    const float spread = c.lenRange("radius", 4.0f, 9.0f);
    const vec2 hr(c.lenNum("heightMin", 8.0f), c.lenNum("heightMax", 18.0f));
    const int ext = static_cast<int>(spread) + 4;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hr.y) + 6, ext + 1}, c.scale);
    const int n = static_cast<int>(spread * spread * c.num("density", 0.45f));
    for (int i = 0; i < n; ++i) {
        const ivec3 base(static_cast<int>(std::round(rng.range(-spread, spread))), 0, static_cast<int>(std::round(rng.range(-spread, spread))));
        if (glm::length(vec2(base.x, base.z)) > spread) continue;
        const int h = static_cast<int>(rng.range(hr.x, hr.y) * (1.0f - 0.35f * glm::length(vec2(base.x, base.z)) / spread));
        const ivec3 lean = rng.chance(0.4f) ? ivec3(rng.rangeInt(-1, 1), 0, rng.rangeInt(-1, 1)) : ivec3(0);
        const MaterialId m = rng.chance(0.35f) ? stalkAlt : stalk;
        const bool ct = rng.chance(cattail) && h > 8;
        for (int y = 0; y < h; ++y) {
            const ivec3 p = base + ivec3(0, y, 0) + (y > h * 0.75f ? lean : ivec3(0));
            b.set(p, ct && y >= h - 4 && y < h - 1 ? head : m);
        }
    }
    return b.build();
}

// Water lilies: flat round pads with a notch on the water surface, some white or pink flowers.
VoxelModel lilyPads(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId pad = c.mat("pad", "lily_pad"), padDark = c.mat("padAlt", "lily_pad_dark");
    const MaterialId petal = c.mat("petal", rng.chance(0.5f) ? "flower_white" : "flower_pink");
    const MaterialId center = c.mat("center", "flower_center");
    const float spread = c.lenRange("radius", 6.0f, 14.0f);
    const int ext = static_cast<int>(spread) + 6;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 4, ext + 1}, c.scale);
    for (int i = rng.rangeInt(3, 9); i > 0; --i) {
        const vec2 p(rng.range(-spread, spread), rng.range(-spread, spread));
        const float r = rng.range(1.6f, 3.6f);
        const float notch = rng.range(0, 2 * PI);
        const MaterialId m = rng.chance(0.35f) ? padDark : pad;
        b.field(vec3(p.x - r - 1, 0, p.y - r - 1), vec3(p.x + r + 1, 0.9f, p.y + r + 1), [&](vec3 q) -> MaterialId {
            const vec2 d = vec2(q.x, q.z) - p;
            if (glm::length(d) > r) return AIR;
            float a = std::atan2(d.y, d.x) - notch;
            a = std::atan2(std::sin(a), std::cos(a));
            return std::abs(a) < 0.35f && glm::length(d) > 0.5f ? AIR : m;
        }, true);
        if (rng.chance(0.3f)) {
            const ivec3 f(static_cast<int>(std::floor(p.x)), 1, static_cast<int>(std::floor(p.y)));
            for (const ivec3 o : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)}) b.set(f + o, petal);
            b.set(f, center);
            b.set(f + ivec3(0, 1, 0), petal);
        }
    }
    return b.build();
}

// Submerged plants: pondweed (leafy stalks) or seagrass (long ribbons), always shorter than the minimum depth.
VoxelModel waterweed(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId m = c.mat("material", "pondweed"), mAlt = c.mat("materialAlt", "pondweed_dark");
    const bool ribbons = c.num("ribbons", 0.0f) > 0.5f;
    const float spread = c.lenRange("radius", 4.0f, 9.0f);
    const vec2 hr(c.lenNum("heightMin", 3.0f), c.lenNum("heightMax", 7.0f));
    const int ext = static_cast<int>(spread) + 3;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, static_cast<int>(hr.y) + 3, ext + 1}, c.scale);
    for (int i = static_cast<int>(spread * spread * 0.3f); i > 0; --i) {
        vec3 p(rng.range(-spread, spread), 0, rng.range(-spread, spread));
        const int h = static_cast<int>(rng.range(hr.x, hr.y));
        const vec2 sway(rng.range(-0.25f, 0.25f), rng.range(-0.25f, 0.25f));
        const MaterialId mm = rng.chance(0.4f) ? mAlt : m;
        for (int y = 0; y < h; ++y) {
            p += vec3(sway.x, 1.0f, sway.y);
            b.setIfAir(ivec3(glm::floor(p)), mm);
            if (!ribbons && y % 2 == 1) b.setIfAir(ivec3(glm::floor(p)) + (y % 4 == 1 ? ivec3(1, 0, 0) : ivec3(0, 0, -1)), mm);
        }
    }
    return b.build();
}

// Shells and pebbles on a beach.
VoxelModel shells(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId kinds[3] = {c.mat("a", "shell_white"), c.mat("b", "shell_pink"), c.mat("c", "shell_blue")};
    const float spread = c.lenRange("radius", 4.0f, 10.0f);
    const int ext = static_cast<int>(spread) + 2;
    ModelBuilder b({-ext, -1, -ext}, {ext + 1, 3, ext + 1}, c.scale);
    for (int i = rng.rangeInt(3, 10); i > 0; --i) {
        const ivec3 p(static_cast<int>(rng.range(-spread, spread)), 0, static_cast<int>(rng.range(-spread, spread)));
        const MaterialId m = kinds[rng.next() % 3];
        b.set(p, m);
        if (rng.chance(0.5f)) b.set(p + (rng.chance(0.5f) ? ivec3(1, 0, 0) : ivec3(0, 0, 1)), m);
    }
    return b.build();
}

// Dead standing tree (snag): gnarled grey trunk, broken top, a few bare limbs, shelf fungi.
VoxelModel snag(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "deadwood");
    const MaterialId fungus = c.mat("fungus", "mushroom_cap_brown");
    const float height = c.lenRange("height", 50.0f, 110.0f);
    const float r0 = c.lenRange("trunkRadius", 2.5f, 4.5f);
    const int ext = static_cast<int>(height * 0.5f) + 12;
    ModelBuilder b({-ext, -8, -ext}, {ext + 1, static_cast<int>(height) + (c.num("splinters", 0.0f) > 0 ? 30 : 10), ext + 1}, c.scale);
    const auto trunk = trunkPath(rng, height, 0.7f, 5);
    TrunkStyle ts;
    ts.gnarl = rng.range(0.4f, 0.8f);
    ts.flare = rng.range(0.4f, 0.8f);
    gnarledTrunk(b, trunk, r0, r0 * 0.55f, bark, rng.next(), ts);
    roots(b, rng, r0, bark);
    for (int i = rng.rangeInt(1, 4); i > 0; --i) {
        const vec3 at = pathPoint(trunk, rng.range(0.4f, 0.9f));
        b.capsule(at, at + dirFromAngles(rng.range(0, 2 * PI), rng.range(0.1f, 0.7f)) * rng.range(10.0f, 30.0f), r0 * 0.3f, 0.6f, bark);
    }
    for (int i = rng.rangeInt(0, 4); i > 0; --i) {
        const vec3 at = pathPoint(trunk, rng.range(0.1f, 0.6f));
        const float az = rng.range(0, 2 * PI);
        b.blob(at + vec3(std::cos(az), 0, std::sin(az)) * (r0 + 1.0f), vec3(2.2f, 0.7f, 2.2f), fungus, 0.1f, 0.5f, rng.next(), true);
    }
    // Snapped top of a giant (D-G31): a ring of splinters, one side torn off much higher.
    if (const int splinters = static_cast<int>(c.num("splinters", 0.0f)); splinters > 0) {
        const vec3 top = trunk.back();
        const float tr = r0 * 0.55f, tall = rng.range(0, 2 * PI);
        for (int i = 0; i < splinters; ++i) {
            const float az = i * 2 * PI / splinters + rng.range(-0.3f, 0.3f);
            const float len = (4.0f + 14.0f * std::pow(std::cos(0.5f * (az - tall)), 4.0f)) * rng.range(0.6f, 1.2f);
            const vec3 foot = top + vec3(std::cos(az), 0, std::sin(az)) * tr * 0.7f - vec3(0, 3, 0);
            b.capsule(foot, foot + vec3(rng.range(-1, 1), len, rng.range(-1, 1)), tr * 0.35f, 0.5f, bark);
        }
    }
    return b.build();
}

// ---------------------------------------------------------------------------- landforms (D-G10)
// Landmarks seen from afar: glacial erratics, rock arches, rock needles. Large models: the shapes are signed-distance
// style fields rasterized per real voxel (ModelBuilder::field), the surface treatment works on design cells.

// Crust on exposed faces: lichen spots on all faces, moss on upward faces. Only cells with an air neighbour.
struct Crust {
    MaterialId lichen = AIR, lichen2 = AIR, moss = AIR;
    float lichenAmount = 0.0f, mossAmount = 0.0f; // 0..1 share of the faces
    float scale = 0.12f;                          // noise frequency (1 / design units)
};
void weatherSurface(ModelBuilder& b, ivec3 lo, ivec3 hi, const Crust& cr, u64 seed) {
    if (cr.lichenAmount <= 0.0f && cr.mossAmount <= 0.0f) return;
    auto solid = [&](ivec3 p) { return b.get(p) != AIR; };
    std::vector<std::pair<ivec3, MaterialId>> out;
    for (int z = lo.z; z < hi.z; ++z)
        for (int y = lo.y; y < hi.y; ++y)
            for (int x = lo.x; x < hi.x; ++x) {
                const ivec3 p(x, y, z);
                if (!solid(p)) continue;
                const bool up = !solid(p + ivec3(0, 1, 0));
                if (!up && solid(p + ivec3(1, 0, 0)) && solid(p - ivec3(1, 0, 0)) && solid(p + ivec3(0, 0, 1)) &&
                    solid(p - ivec3(0, 0, 1)) && solid(p - ivec3(0, 1, 0)))
                    continue;
                const vec3 q = vec3(p) * cr.scale;
                if (up && cr.mossAmount > 0.0f && valueNoise3(q, seed) > 0.55f - cr.mossAmount * 0.9f) {
                    out.push_back({p, cr.moss});
                    continue;
                }
                if (cr.lichenAmount > 0.0f) {
                    const float n = valueNoise3(q * 2.2f, seed + 1);
                    if (n > 0.6f - cr.lichenAmount * 0.6f)
                        out.push_back({p, cr.lichen2 != AIR && valueNoise3(q * 4.0f, seed + 2) > 0.35f ? cr.lichen2 : cr.lichen});
                }
            }
    for (const auto& [p, m] : out) b.set(p, m);
}

// Glacial erratic (Findling): a large, rounded block of foreign rock (granite) left by the ice, lying on meadow or
// forest floor. Ground smooth with a few broad faces; sometimes split by frost into two halves.
VoxelModel erratic(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId rock = c.mat("stone", "granite");
    const MaterialId rockAlt = c.mat("stoneAlt", "granite_dark");
    const float s = c.lenRange("size", 25, 45); // radius (design units)
    const vec3 r(s * rng.range(0.95f, 1.3f), s * c.rangeParam("tall", 0.55f, 0.8f), s * rng.range(0.75f, 1.05f));
    const int ext = static_cast<int>(std::max(r.x, r.z) * 1.25f) + 4;
    const int top = static_cast<int>(r.y * 1.7f) + 4;
    ModelBuilder b({-ext, -top / 2, -ext}, {ext, top, ext}, c.scale);
    const u64 seed = rng.next();
    const vec3 center(0, r.y * 0.55f, 0);
    // Rounded block: ellipsoid with low-frequency bulges and a flattened base.
    std::vector<std::pair<vec3, float>> faces; // ground faces: normal, distance
    for (int i = rng.rangeInt(2, 4); i > 0; --i)
        faces.push_back({glm::normalize(vec3(rng.range(-1, 1), rng.range(-0.1f, 0.9f), rng.range(-1, 1))),
                         rng.range(0.78f, 0.95f)});
    const bool split = rng.chance(c.num("splitChance", 0.2f));
    const vec3 splitN = glm::normalize(vec3(rng.range(-1, 1), rng.range(-0.15f, 0.15f), rng.range(-1, 1)));
    const float gap = c.lenNum("splitGap", 2.5f);
    const float grain = 3.2f / s;
    b.field(vec3(-ext, -top / 2, -ext), vec3(ext, top, ext), [&](vec3 p) -> MaterialId {
        const vec3 d = (p - center) / r;
        float dist = glm::length(d) - 0.12f * valueNoise3(p * (1.3f / s), seed);
        if (dist > 1.0f) return AIR;
        for (const auto& [n, k] : faces)
            if (glm::dot(d, n) > k) return AIR;
        if (split && std::abs(glm::dot(p - center, splitN)) < gap * (0.6f + 0.4f * (p.y - center.y) / r.y + 0.4f))
            return AIR;
        return valueNoise3(p * grain, seed + 3) > 0.3f ? rockAlt : rock;
    });
    Crust cr;
    cr.lichen = c.mat("lichen", "lichen");
    cr.lichen2 = c.mat("lichenAlt", "lichen_yellow");
    cr.moss = c.mat("moss", "moss");
    cr.lichenAmount = c.num("lichenAmount", 0.45f);
    cr.mossAmount = c.num("mossAmount", 0.35f);
    weatherSurface(b, ivec3(-ext, -top / 2, -ext), ivec3(ext, top, ext), cr, rng.next());
    return b.build();
}

// Granite tor (Felsburg, Wollsackfelsen; D-G33): weathering along the joints leaves piles of rounded blocks, stacked like
// wool sacks. A few pillars of different height side by side, some blocks tumbled at the foot.
VoxelModel tor(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId rock = c.mat("stone", "granite"), rockAlt = c.mat("stoneAlt", "granite_dark");
    const int pillars = static_cast<int>(std::lround(c.rangeParam("pillars", 2, 4)));
    const float H = c.lenRange("height", 50, 110), W = c.lenRange("block", 16, 27); // design units; W = half width of a block
    struct Block {
        vec3 c, r;
        float turn;
    };
    std::vector<Block> blocks;
    float ext = 0.0f;
    const float az0 = rng.range(0.0f, 2 * PI);
    for (int i = 0; i < pillars; ++i) {
        const float az = az0 + i * 2.4f, off = i == 0 ? 0.0f : W * rng.range(1.35f, 1.9f);
        vec3 p(std::cos(az) * off, -W * 0.8f, std::sin(az) * off);
        const float top = H * (i == 0 ? 1.0f : rng.range(0.35f, 0.85f));
        float w = W * rng.range(0.9f, 1.15f);
        while (p.y < top) {
            const float hy = w * rng.range(0.34f, 0.62f);
            blocks.push_back({p + vec3(0, hy, 0), {w * rng.range(0.92f, 1.15f), hy * 1.06f, w * rng.range(0.85f, 1.1f)}, rng.range(-0.35f, 0.35f)});
            p.y += hy * 1.92f;
            p.x += rng.range(-0.22f, 0.22f) * w, p.z += rng.range(-0.22f, 0.22f) * w;
            w *= rng.range(0.88f, 1.06f);
            if (rng.chance(0.12f)) break; // the top has fallen
        }
    }
    for (int i = rng.rangeInt(3, 6); i > 0; --i) { // tumbled blocks
        const float a = rng.range(0, 2 * PI), d = W * rng.range(2.6f, 3.6f), w = W * rng.range(0.35f, 0.7f);
        blocks.push_back({vec3(std::cos(a) * d, w * 0.25f, std::sin(a) * d), {w, w * 0.65f, w * rng.range(0.7f, 1.0f)}, rng.range(0.0f, 3.0f)});
    }
    float topY = 0.0f, low = 0.0f;
    for (const Block& k : blocks)
        ext = std::max({ext, std::abs(k.c.x) + k.r.x * 1.25f, std::abs(k.c.z) + k.r.z * 1.25f, std::abs(k.c.x) + k.r.z * 1.25f, std::abs(k.c.z) + k.r.x * 1.25f}),
        topY = std::max(topY, k.c.y + k.r.y), low = std::min(low, k.c.y - k.r.y);
    const float footing = c.lenNum("footing", 25.0f); // the lowest blocks reach into the slope
    const int ex = static_cast<int>(ext) + 3, ty = static_cast<int>(topY) + 4, by = static_cast<int>(-low + footing) + 2;
    ModelBuilder b({-ex, -by, -ex}, {ex, ty, ex}, c.scale);
    const u64 seed = rng.next();
    for (size_t i = 0; i < blocks.size(); ++i) {
        const Block& k = blocks[i];
        const float ca = std::cos(k.turn), sa = std::sin(k.turn), rad = std::max(k.r.x, k.r.z) * 1.2f + 2.0f;
        const bool ground = k.c.y - k.r.y < 0.0f; // footing below the lowest blocks
        const vec3 lo(k.c.x - rad, ground ? -by : k.c.y - k.r.y - 2, k.c.z - rad), hi(k.c.x + rad, k.c.y + k.r.y + 3, k.c.z + rad);
        b.field(lo, hi, [&](vec3 p) -> MaterialId {
            vec3 d = p - k.c;
            if (ground && d.y < 0.0f) d.y = std::min(d.y + footing * (k.r.x < W * 0.8f ? 0.25f : 1.0f), 0.0f);
            const vec3 q = glm::abs(vec3(d.x * ca + d.z * sa, d.y, d.z * ca - d.x * sa) / k.r);
            // Between a box and an ellipsoid: flat faces, well rounded edges.
            const vec3 q2 = q * q;
            const float e = q2.x * q.x + q2.y * q.y + q2.z * q.z;
            if (e > 1.45f || e > 1.0f + 0.3f * valueNoise3(p * (1.6f / W), seed + i)) return AIR;
            return valueNoise3(p * 0.16f, seed + 77) > 0.35f ? rockAlt : rock;
        });
    }
    Crust cr;
    cr.lichen = c.mat("lichen", "lichen"), cr.lichen2 = c.mat("lichenAlt", "lichen_yellow"), cr.moss = c.mat("moss", "moss");
    cr.lichenAmount = c.num("lichenAmount", 0.3f), cr.mossAmount = c.num("mossAmount", 0.25f);
    weatherSurface(b, ivec3(-ex, -2, -ex), ivec3(ex, ty, ex), cr, rng.next());
    return b.build();
}

// Basalt columns (D-G33): cooling lava cracks into six-sided columns. A bank of them, tallest at the back, broken off in
// steps towards the front (-Z), with stumps and fallen pieces before it.
VoxelModel basaltColumns(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId rock = c.mat("stone", "basalt_grey"), dark = c.mat("stoneDark", "basalt"), light = c.mat("stoneLight", "stone_dark");
    const float H = c.lenRange("height", 60, 130), wide = c.lenRange("width", 60, 110), deep = c.lenRange("depth", 35, 60);
    const float pitch = c.lenRange("column", 5.5f, 8.0f); // across the flats
    const float footing = c.lenNum("footing", 40.0f);
    const vec2 lean(rng.range(-0.07f, 0.07f), rng.range(-0.02f, 0.1f));
    const u64 seed = rng.next();
    const int ex = static_cast<int>(wide + H * 0.1f) + 8, ez = static_cast<int>(deep + H * 0.1f) + 10, ty = static_cast<int>(H * 1.15f) + 6;
    ModelBuilder b({-ex, -static_cast<int>(footing), -ez}, {ex, ty, ez}, c.scale);
    const float hx = pitch * 0.8660254f; // spacing of the hexagon rows along X
    // Height of the column (i, j), 0 = none.
    auto columnTop = [&](int i, int j, vec2 at) {
        const float r = hashToFloat(hash2(i, j, seed));
        const float ax = std::abs(at.x) / wide, az = at.y / deep; // az: -1 front .. 1 back
        const float edge = ax * ax + 0.25f * az * az + 0.18f * valueNoise3(vec3(at.x, 0, at.y) * 0.05f, seed + 3);
        if (edge > 0.95f) return 0.0f;
        const float step = std::floor((az * 0.5f + 0.5f) * 4.0f + 0.9f * r) / 4.0f; // broken off in terraces
        return H * std::clamp(0.12f + 0.95f * step, 0.08f, 1.0f) * (1.0f - 0.55f * std::pow(ax, 3.0f)) * (0.93f + 0.12f * r);
    };
    b.field(vec3(-ex, -footing, -ez), vec3(ex, ty, ez), [&](vec3 p) -> MaterialId {
        const vec2 q = vec2(p.x, p.z) - lean * p.y;
        // Nearest hexagon centre; the second nearest gives the distance to the joint.
        const int i0 = static_cast<int>(std::lround(q.x / hx));
        float d1 = 1e9f, d2 = 1e9f;
        int bi = 0, bj = 0;
        vec2 bc(0);
        for (int i = i0 - 1; i <= i0 + 1; ++i) {
            const float zo = (i & 1) ? pitch * 0.5f : 0.0f;
            const int j0 = static_cast<int>(std::lround((q.y - zo) / pitch));
            for (int j = j0 - 1; j <= j0 + 1; ++j) {
                const vec2 at(i * hx, j * pitch + zo);
                const float d = glm::length(q - at);
                if (d < d1) d2 = d1, d1 = d, bi = i, bj = j, bc = at;
                else if (d < d2) d2 = d;
            }
        }
        const float top = columnTop(bi, bj, bc);
        if (top <= 0.0f || p.y > top) return AIR;
        const u64 k = hash2(bi, bj, seed + 1);
        if (d2 - d1 < 1.15f) return p.y > top - 1.0f ? AIR : dark; // joints: dark lines, notched at the top
        // Cross joints every ~1.2 m, at another height in every column.
        const float cross = p.y / 12.0f + hashToFloat(k);
        if (cross - std::floor(cross) < 0.07f) return dark;
        return hashToFloat(hashCombine(k, 2)) < 0.25f ? light : rock;
    });
    for (int i = rng.rangeInt(4, 9); i > 0; --i) { // fallen pieces of columns
        const float x = rng.range(-wide * 0.8f, wide * 0.8f), z = -deep * rng.range(0.95f, 1.12f), a = rng.range(0, PI), len = pitch * rng.range(0.8f, 2.2f);
        const vec3 d(std::cos(a) * len, 0, std::sin(a) * len), at(x, pitch * 0.25f, z);
        b.capsule(at - d * 0.5f, at + d * 0.5f, pitch * 0.45f, pitch * 0.45f, rng.chance(0.5f) ? rock : dark);
    }
    Crust cr;
    cr.lichen = c.mat("lichen", "lichen"), cr.moss = c.mat("moss", "moss");
    cr.lichenAmount = c.num("lichenAmount", 0.12f), cr.mossAmount = c.num("mossAmount", 0.3f);
    weatherSurface(b, ivec3(-ex, 0, -ez), ivec3(ex, ty, ez), cr, rng.next());
    return b.build();
}

// Layered rock: material by height band (strata), bands wavy and of varying thickness.
struct Strata {
    std::vector<MaterialId> bands;
    float thickness = 12.0f; // design units
    MaterialId pick(vec3 p, u64 seed) const {
        const float y = p.y + 4.0f * valueNoise3(p * 0.03f, seed) + 1.5f * valueNoise3(p * 0.15f, seed + 1);
        const i64 k = static_cast<i64>(std::floor(y / thickness));
        return bands[hash2(k, 0, seed) % bands.size()];
    }
};
Strata strata(Ctx& c, const char* a, const char* b2, const char* b3) {
    Strata st;
    st.bands = {c.mat("stone", a), c.mat("stoneAlt", b2), c.mat("stoneLight", b3)};
    st.bands.push_back(st.bands[0]); // main rock twice as common
    st.thickness = c.lenRange("strata", 8, 16);
    return st;
}

// Rock arch (Felsbogen): a fin of layered rock with an opening weathered through it. Fin along X; the anchor is the
// ground in the middle of the opening. The fin reaches well below the anchor, so it stands on uneven ground.
VoxelModel rockArch(Ctx& c) {
    Rng& rng = c.rng;
    const Strata st = strata(c, "sandstone_orange", "sandstone_red", "sandstone_light");
    const float span = c.lenRange("span", 90, 170);      // width of the opening
    const float height = c.lenRange("height", 70, 130);  // top of the opening above the anchor
    const float bridge = c.lenRange("bridge", 18, 32);   // rock above the opening
    const float thick = c.lenRange("thickness", 22, 40); // fin half thickness at the base
    const float L = span * 0.5f + bridge * rng.range(1.0f, 2.2f) + thick * 0.5f;
    const float H = height + bridge;
    const float bottom = c.lenNum("footing", 60.0f);
    const float holeBottom = height * rng.range(-0.05f, 0.2f);
    const float holeX = span * rng.range(-0.08f, 0.08f);
    const float lean = rng.range(-0.12f, 0.12f);
    const u64 seed = rng.next();
    const int ex = static_cast<int>(L * 1.15f) + 6, ez = static_cast<int>(thick * 1.5f) + 6;
    ModelBuilder b({-ex, -static_cast<int>(bottom), -ez}, {ex, static_cast<int>(H * 1.12f) + 6, ez}, c.scale);
    const float nf = 1.0f / std::max(thick, 10.0f);
    b.field(vec3(-ex, -bottom, -ez), vec3(ex, H * 1.12f + 6, ez), [&](vec3 p) -> MaterialId {
        const float y01 = std::clamp(p.y / H, 0.0f, 1.0f);
        // Cheap rejects before any noise: outside the noisy outline and thickness bounds.
        if (std::abs(p.z) > thick * 1.25f + 3.0f) return AIR;
        const float ax = std::abs(p.x - lean * p.y) / L;
        const float ty = std::max(p.y, 0.0f) / H;
        const float outline = ax * ax * ax + ty * ty * std::sqrt(ty);
        if (outline > 1.25f) return AIR;
        const float hx0 = (p.x - holeX) / (span * 0.5f), hy0 = (p.y - holeBottom) / (p.y > holeBottom ? height - holeBottom : span * 0.22f);
        if (hx0 * hx0 + hy0 * hy0 < 0.75f) return AIR; // well inside the opening
        const float n = valueNoise3(p * nf, seed), n2 = valueNoise3(p * (nf * 3.0f), seed + 5);
        // Outline in XY: superellipse above the ground, full width below.
        if (outline > 1.0f + 0.18f * n + 0.06f * n2) return AIR;
        // Thickness: tapers upwards, wavy along the fin.
        const float half = thick * (1.0f - 0.45f * y01) * (1.0f + 0.25f * valueNoise3(vec3(p.x, p.y, 0) * nf * 0.7f, seed + 2)) + 3.0f * n2;
        if (std::abs(p.z) > half) return AIR;
        // Opening: ellipse through the fin, slightly wider in the middle of the fin (weathered).
        // Below its widest point the opening closes in a shallow trough (worn sill), not a flat cut.
        const float hx = (p.x - holeX) / (span * 0.5f);
        const float hy = (p.y - holeBottom) / (p.y > holeBottom ? height - holeBottom : span * 0.22f);
        const float widen = 1.0f + 0.12f * (1.0f - std::abs(p.z) / std::max(half, 1.0f));
        if (hx * hx + hy * hy < widen * widen * (1.0f + 0.1f * n2)) return AIR;
        return st.pick(p, seed + 9);
    });
    // Fallen blocks at the feet.
    const MaterialId rubble = st.bands[0];
    for (int i = rng.rangeInt(3, 7); i > 0; --i) {
        const float side = rng.chance(0.5f) ? 1.0f : -1.0f;
        const vec3 at(rng.range(-L * 0.8f, L * 0.8f), 0, side * thick * rng.range(1.0f, 1.4f));
        const float rr = rng.range(4, 10);
        b.blob(at, vec3(rr, rr * 0.7f, rr), rubble, 0.25f, 0.3f, rng.next(), true);
    }
    Crust cr;
    cr.lichen = c.mat("lichen", "lichen");
    cr.moss = c.mat("moss", "moss");
    cr.lichenAmount = c.num("lichenAmount", 0.1f);
    cr.mossAmount = c.num("mossAmount", 0.0f);
    weatherSurface(b, ivec3(-ex, 0, -ez), ivec3(ex, static_cast<int>(H * 1.12f) + 6, ez), cr, rng.next());
    return b.build();
}

// Rock needle (Felsnadel): a tall, tapering spire of layered rock with ledges, sometimes with a wider cap stone
// (hoodoo). Reaches below the anchor for uneven ground.
VoxelModel rockNeedle(Ctx& c) {
    Rng& rng = c.rng;
    const Strata st = strata(c, "stone", "stone_dark", "stone_light");
    const float H = c.lenRange("height", 120, 240);
    const float R0 = c.lenRange("radius", 22, 38);
    const float bottom = c.lenNum("footing", 100.0f);
    const float taper = rng.range(0.45f, 0.7f);
    const vec2 lean(rng.range(-0.1f, 0.1f), rng.range(-0.1f, 0.1f));
    const bool cap = rng.chance(c.num("capChance", 0.0f));
    const MaterialId capMat = c.mat("cap", "stone_dark");
    const float capR = R0 * rng.range(0.65f, 0.9f), capH = R0 * rng.range(0.35f, 0.55f);
    const float neck = cap ? 0.75f : 1.0f;
    const u64 seed = rng.next();
    const float ledge = st.thickness * rng.range(1.2f, 2.0f);
    const int ext = static_cast<int>(R0 * 1.5f + std::max(std::abs(lean.x), std::abs(lean.y)) * H) + 6;
    const int topY = static_cast<int>(H + (cap ? capH * 2 : 0)) + 6;
    ModelBuilder b({-ext, -static_cast<int>(bottom), -ext}, {ext, topY, ext}, c.scale);
    const float nf = 1.0f / R0;
    b.field(vec3(-ext, -bottom, -ext), vec3(ext, topY, ext), [&](vec3 p) -> MaterialId {
        const float t = std::max(p.y, 0.0f) / H;
        const vec2 axis = lean * (p.y * t);
        const vec2 d = vec2(p.x, p.z) - axis;
        const float rd = glm::length(d);
        // Cheap reject before any noise: well outside the widest possible radius at this height.
        const float rmaxHere = cap && p.y > H - capH ? capR * 1.3f + 4.0f
                                                     : R0 * (1.0f - taper * t) * 1.3f + 4.0f + (p.y < 0.0f ? -p.y * 0.4f : 0.0f);
        if (rd > rmaxHere) return AIR;
        const float n = valueNoise3(p * nf, seed), n2 = valueNoise3(p * (nf * 3.5f), seed + 3);
        if (cap && p.y > H - capH * 0.5f) {
            // Cap stone: a squat, wider block on the slender neck.
            const float cy = (p.y - H) / capH;
            if (cy > 1.0f + 0.2f * n) return AIR;
            if (rd < capR * (1.0f - 0.35f * cy * cy) + 3.0f * n2) return capMat;
            return AIR;
        }
        if (p.y > H * (1.0f + 0.04f * n)) return AIR;
        // Radius: tapers, with ledges at the strata (harder bands stand out) and a rounded tip.
        const float band = std::sin(p.y / ledge * 2.0f * PI + 3.0f * n);
        float rad = R0 * (1.0f - taper * t) * (cap ? glm::mix(1.0f, neck, glm::smoothstep(0.6f, 0.95f, t)) : 1.0f);
        rad *= 1.0f + 0.05f * band * (0.6f + 0.6f * n2) + 0.18f * n;
        if (!cap) rad *= std::sqrt(std::max(0.0f, 1.0f - std::pow(t, 6.0f)));
        rad += 2.5f * n2 + (p.y < 0.0f ? -p.y * 0.4f : 0.0f);
        if (rd > rad) return AIR;
        return st.pick(p, seed + 9);
    });
    // Scree at the foot.
    const MaterialId rubble = st.bands[0];
    for (int i = rng.rangeInt(4, 9); i > 0; --i) {
        const float a = rng.range(0, 2 * PI), dist = R0 * rng.range(1.0f, 1.5f);
        const float rr = rng.range(3, 8);
        b.blob(vec3(std::cos(a) * dist, 0, std::sin(a) * dist), vec3(rr, rr * 0.6f, rr), rubble, 0.3f, 0.35f, rng.next(), true);
    }
    Crust cr;
    cr.lichen = c.mat("lichen", "lichen");
    cr.lichen2 = c.mat("lichenAlt", "lichen_yellow");
    cr.moss = c.mat("moss", "moss");
    cr.lichenAmount = c.num("lichenAmount", 0.25f);
    cr.mossAmount = c.num("mossAmount", 0.1f);
    weatherSurface(b, ivec3(-ext, 0, -ext), ivec3(ext, topY, ext), cr, rng.next());
    return b.build();
}

// ---------------------------------------------------------------------------- handmade places (D-G15)
// Built places of people who live (or lived) in the woods: hunting stand, charcoal burners' site, hermitage, abandoned
// farmstead. Each is one composed model with its near surroundings (soil, flowers, wood piles), front = -Z, anchor = the
// levelled ground (the POI pad) at the centre. Ground paint lives at y = -1 (replaceSolid).

// Horizontal round log along `dir` (unit X or Z) with cut ends showing light wood.
void roundLog(ModelBuilder& b, vec3 a, vec3 e, float r, MaterialId bark, MaterialId cut) {
    b.capsule(a, e, r, r, bark);
    const vec3 d = glm::normalize(e - a);
    for (const vec3 end : {a, e})
        b.field(end - vec3(r + 1), end + vec3(r + 1), [&](vec3 q) -> MaterialId {
            const vec3 o = q - end;
            const float along = glm::dot(o, d);
            return (std::abs(along) < 0.6f && glm::length(o - d * along) < r * 0.85f) ? cut : AIR;
        });
}

// Stack of split logs (a cord of firewood) along X or Z: rows of half-round billets, bark outside, cut faces at the
// ends; posts at both ends hold it.
void woodStack(ModelBuilder& b, Rng& rng, vec3 o, bool alongX, float len, float height, MaterialId bark, MaterialId cut,
               MaterialId post) {
    const vec3 ax = alongX ? vec3(1, 0, 0) : vec3(0, 0, 1);
    const vec3 side = alongX ? vec3(0, 0, 1) : vec3(1, 0, 0);
    const float depth = 8.0f; // billets ~0.8 m long, laid across the stack
    for (float y = 1.2f; y < height; y += 2.2f)
        for (float s = 1.2f; s < len - 1.0f; s += 2.3f + rng.range(-0.2f, 0.3f)) {
            const vec3 c = o + ax * s + vec3(0, y, 0);
            const float r = rng.range(1.0f, 1.3f);
            b.capsule(c - side * (depth * 0.5f), c + side * (depth * 0.5f) + side * rng.range(-0.6f, 0.6f), r, r, bark);
            for (const float e : {-depth * 0.5f, depth * 0.5f}) // end grain
                b.field(c + side * e - vec3(2), c + side * e + vec3(2), [&](vec3 q) -> MaterialId {
                    const vec3 d = q - (c + side * e);
                    return std::abs(glm::dot(d, side)) < 0.7f && glm::length(d - side * glm::dot(d, side)) < r * 0.8f ? cut : AIR;
                });
        }
    for (const float s : {0.0f, len})
        b.capsule(o + ax * s - vec3(0, 3, 0), o + ax * s + vec3(0, height + 1.5f, 0), 0.8f, 0.7f, post);
}

// Tall flower spikes (fireweed, foxglove, mullein): a stem with leaves, the upper part studded with blossoms.
void flowerSpike(ModelBuilder& b, Rng& rng, ivec3 base, int h, MaterialId stem, MaterialId bloom, MaterialId bloomAlt) {
    for (int y = 0; y < h; ++y) {
        const ivec3 p = base + ivec3(0, y, 0);
        if (y < h * 0.55f) {
            b.setIfAir(p, stem);
            if (y % 3 == 1 && y > 1) b.setIfAir(p + (rng.chance(0.5f) ? ivec3(1, 0, 0) : ivec3(0, 0, -1)), stem);
        } else {
            b.setIfAir(p, rng.chance(0.7f) ? bloom : bloomAlt);
            if (y < h - 1 && rng.chance(0.55f))
                b.setIfAir(p + ivec3(rng.rangeInt(-1, 1), 0, rng.rangeInt(-1, 1)), rng.chance(0.8f) ? bloom : bloomAlt);
        }
    }
}

// Moss/lichen spots on the upward faces of a roof or plank surface (only voxels of `on` with air above).
void mossTops(ModelBuilder& b, ivec3 lo, ivec3 hi, MaterialId on, MaterialId moss, float amount, u64 seed) {
    for (int z = lo.z; z <= hi.z; ++z)
        for (int x = lo.x; x <= hi.x; ++x)
            for (int y = hi.y; y >= lo.y; --y) {
                const MaterialId m = b.get({x, y, z});
                if (m == AIR) continue;
                if (m == on && valueNoise3(vec3(x * 0.22f, y * 0.1f, z * 0.22f), seed) > 0.55f - amount) b.set({x, y, z}, moss);
                break;
            }
}

// Hunting stand (Hochsitz): four splayed round-timber legs, a small plank cabin with a lookout slot towards the front
// (-Z, turned to open land by the POI), a moss-grown shingle lean-to roof, a ladder at the back, cross braces. Around
// it: a salt lick on a stump in the meadow, a nesting box on a leg. Older stands lean a little and miss boards.
VoxelModel huntingStand(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId pole = c.mat("pole", "pine_bark");
    const MaterialId boards = c.mat("boards", "planks_old");
    const MaterialId boardsDark = c.mat("boardsDark", "timber_dark");
    const MaterialId roof = c.mat("roof", "shingles");
    const MaterialId moss = c.mat("moss", "moss");
    const MaterialId cut = c.mat("cut", "wood_cut");
    const MaterialId salt = c.mat("salt", "stone_light");
    const float age = rng.uniform(); // 0 new .. 1 old: missing boards, more moss, a lean
    const int P = static_cast<int>(c.lenRange("platform", 32.0f, 42.0f));
    const int W = 7; // cabin half width
    ModelBuilder b({-16, -12, -80}, {17, P + 30, 32}, c.scale);
    const float lean = age > 0.6f ? rng.range(-1.5f, 1.5f) : 0.0f; // top shifted along x (decimetres)
    auto top = [&](float y) { return lean * y / (P + 20.0f); };
    // Legs from below the ground (slopes) to the roof corners, splayed outwards at the bottom.
    for (const int sx : {-1, 1})
        for (const int sz : {-1, 1}) {
            const vec3 base(sx * 11.0f, -10.0f, sz * 11.0f);
            const vec3 t(sx * (W + 1.0f) + top(P + 19.0f), P + (sz < 0 ? 20.0f : 17.0f), sz * (W + 1.0f));
            b.capsule(base, t, 1.4f, 1.0f, pole);
        }
    // Cross braces on the sides and the front, below the platform.
    for (const int s : {-1, 1}) {
        const float y0 = 3.0f, y1 = P - 3.0f;
        b.capsule(vec3(s * 10.6f, y0, -10.6f), vec3(s * 8.6f + top(y1), y1, 8.6f), 0.7f, 0.7f, pole);
        b.capsule(vec3(-10.6f, y0, s * 10.6f), vec3(8.6f + top(y1), y1, s * 8.6f), 0.7f, 0.7f, pole);
    }
    // Platform floor on two bearers.
    const int lx = static_cast<int>(top(P));
    for (const int sz : {-1, 1}) b.box({-10 + lx, P - 3, sz * 8 - 1}, {10 + lx, P - 2, sz * 8 + 1}, boardsDark);
    b.box({-9 + lx, P - 1, -9}, {9 + lx, P, 9}, boards);
    auto roofY = [&](int z) { return P + 20 - static_cast<int>(std::round((z + W + 3) * 3.0f / (2 * W + 7))); };
    // Cabin walls: horizontal boards with narrow gaps; lookout slot on the front and half the sides, door at the back.
    const u64 seed = rng.next();
    for (int y = P + 1; y <= P + 17; ++y) {
        const int ox = static_cast<int>(top(static_cast<float>(y)));
        const bool slot = y >= P + 10 && y <= P + 15;
        const bool gap = (y - P) % 4 == 0;
        for (int z = -W; z <= W; ++z)
            for (int x = -W; x <= W; ++x) {
                const bool edgeX = x == -W || x == W, edgeZ = z == -W || z == W;
                if (!edgeX && !edgeZ) continue;
                const bool corner = edgeX && edgeZ;
                if (y > roofY(z) - 2 && !corner) continue; // under the sloping roof
                if (!corner) {
                    if (slot && (z == -W || (edgeX && z < 2))) continue;           // lookout slot
                    if (z == W && std::abs(x) <= 2 && y <= P + 15) continue;        // door
                    if (gap && hashToFloat(hash3(x, y, z, seed)) < 0.6f) continue;  // gaps between boards
                    if (age > 0.4f && valueNoise3(vec3(x * 0.4f, y * 0.25f, z * 0.4f), seed + 1) > 1.2f - age * 0.8f) continue; // lost boards
                }
                b.set({x + ox, y, z}, corner ? boardsDark : boards);
            }
    }
    // Sill board under the lookout slot, a bench inside.
    b.box({-W + lx, P + 9, -W - 1}, {W + lx, P + 9, -W + 1}, boardsDark);
    b.box({-W + 1 + lx, P + 5, 2}, {W - 1 + lx, P + 5, 5}, boardsDark);
    // Lean-to roof: shingles falling from the front (P+20) to the back (P+17), overhanging.
    for (int z = -W - 3; z <= W + 4; ++z) {
        const int yr = roofY(z);
        for (int x = -W - 3; x <= W + 3; ++x) {
            const int ox = static_cast<int>(top(static_cast<float>(yr)));
            if (age > 0.7f && valueNoise3(vec3(x * 0.3f, 0, z * 0.3f), seed + 2) > 0.75f) continue; // a hole in the roof
            b.set({x + ox, yr, z}, roof);
            if ((x + z) % 5 != 0) b.set({x + ox, yr - 1, z}, roof);
        }
    }
    mossTops(b, {-W - 4 + lx, P + 14, -W - 4}, {W + 4 + lx, P + 22, W + 5}, roof, moss, 0.25f + age * 0.35f, seed + 3);
    // Ladder at the back, leaning against the platform.
    const float lz0 = 24.0f, lz1 = 9.5f;
    for (const int s : {-1, 1}) b.capsule(vec3(s * 4.0f, -2.0f, lz0), vec3(s * 4.0f + top(P), P + 4.0f, lz1), 0.8f, 0.8f, pole);
    for (int k = 1; k * 3 < P; ++k) {
        const float t = (k * 3.0f + 2.0f) / (P + 6.0f);
        const vec3 p(top(P) * t, -2.0f + t * (P + 6.0f), lz0 + t * (lz1 - lz0));
        if (age > 0.5f && rng.chance(0.12f)) continue; // a missing rung
        b.box(ivec3(glm::floor(p + vec3(-3.5f, 0, 0))), ivec3(glm::floor(p + vec3(3.5f, 0, 0))), boardsDark);
    }
    // Nesting box on a front leg.
    {
        const vec3 nb(-10.0f, P * 0.55f, -12.0f);
        b.box(ivec3(nb) + ivec3(-1, 0, -2), ivec3(nb) + ivec3(1, 3, 0), boards);
        b.box(ivec3(nb) + ivec3(-2, 4, -3), ivec3(nb) + ivec3(2, 4, 1), roof);
        b.box(ivec3(nb) + ivec3(0, 2, -2), ivec3(nb) + ivec3(0, 2, -2), AIR); // entrance hole
    }
    // Salt lick: a stump out in front with a pale lick stone on top.
    {
        const vec3 sp(rng.range(-8.0f, 8.0f), 0.0f, -rng.range(48.0f, 68.0f));
        b.capsule(sp - vec3(0, 12, 0), sp + vec3(0, 7, 0), 2.6f, 2.3f, pole); // reaches into slopes
        b.blob(sp + vec3(0, 7, 0), vec3(2.3f, 0.6f, 2.3f), cut, 0.0f, 0.0f, 0, false);
        b.blob(sp + vec3(0.3f, 9.0f, 0), vec3(1.6f, 1.2f, 1.4f), salt, 0.15f, 0.8f, rng.next(), false);
    }
    return b.build();
}

// Charcoal burners' place (Köhlerplatz): a round clearing of black charcoal earth. In it the earth-covered kiln (Meiler)
// with one flank opened to show charred billets and a ladder against it, the burner's conical hut of poles covered with
// bark and sods (door to the front), a fire pit with a tripod and kettle, a log bench, cords of wood at the edge;
// fireweed along the rim and a ring of fly agarics a little apart - as if someone had just left.
VoxelModel charcoalSite(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId soil = c.mat("soil", "charcoal_soil");
    const MaterialId coal = c.mat("charcoal", "charcoal");
    const MaterialId earth = c.mat("earth", "dirt");
    const MaterialId sod = c.mat("sod", "moss");
    const MaterialId grass = c.mat("grass", "grass_blade_dark");
    const MaterialId bark = c.mat("bark", "oak_bark_dark");
    const MaterialId pole = c.mat("pole", "pine_bark");
    const MaterialId cut = c.mat("cut", "wood_cut");
    const MaterialId stone = c.mat("stone", "cobblestone");
    const MaterialId iron = c.mat("iron", "iron_dark");
    const MaterialId bloom = c.mat("bloom", "fireweed");
    const MaterialId bloomAlt = c.mat("bloomAlt", "flower_pink");
    const MaterialId stem = c.mat("stem", "grass_blade_dark");
    const float R = c.lenRange("radius", 60.0f, 75.0f); // charcoal earth
    const int ext = static_cast<int>(R) + 30;
    ModelBuilder b({-ext, -4, -ext}, {ext + 1, 50, ext + 1}, c.scale);
    const u64 seed = rng.next();
    // Black earth with a frayed rim; a little ordinary earth mixed in.
    b.field(vec3(-R - 12, -2, -R - 12), vec3(R + 12, -0.01f, R + 12), [&](vec3 q) -> MaterialId {
        const float d = glm::length(vec2(q.x, q.z)) / R + 0.22f * valueNoise3(vec3(q.x, 0, q.z) * 0.06f, seed);
        if (d > 1.0f) return AIR;
        if (d > 0.82f && hashToFloat(hash3(static_cast<int>(q.x), 0, static_cast<int>(q.z), seed)) < (d - 0.82f) * 4.0f) return earth;
        return valueNoise3(vec3(q.x, 0, q.z) * 0.15f, seed + 1) > 0.8f ? earth : soil;
    });
    // The kiln: a low dome of earth and sods, the near flank broken open to the stacked, charred billets.
    const vec3 kc(rng.range(-6.0f, 10.0f), 0.0f, rng.range(12.0f, 20.0f));
    const float kr = rng.range(26.0f, 33.0f), kh = rng.range(12.0f, 16.0f);
    const float openAz = rng.range(-2.2f, -1.0f); // towards the front-ish
    b.field(kc + vec3(-kr - 2, 0, -kr - 2), kc + vec3(kr + 2, kh + 2, kr + 2), [&](vec3 q) -> MaterialId {
        const vec3 d = q - kc;
        const float e = glm::length(vec3(d.x / kr, d.y / kh, d.z / kr)) + 0.05f * valueNoise3(q * 0.2f, seed + 2);
        if (e > 1.0f) return AIR;
        const float az = std::atan2(d.z, d.x);
        const bool opened = std::abs(std::remainder(az - openAz, 6.2831853f)) < 0.55f && d.y < kh * 0.75f;
        if (e > 0.86f) {
            if (opened) return AIR;
            // Sooty cover ("Lösche": earth and charcoal dust) with patches of old sods towards the foot.
            const float n = valueNoise3(q * 0.25f, seed + 3);
            if (n > 0.35f - 0.5f * (1.0f - d.y / kh)) return sod;
            return n < -0.2f ? earth : soil;
        }
        // Inside: billets standing upright around the central shaft (vertical grain), charred black.
        if (opened && e > 0.7f) return AIR;
        const float ring = std::fmod(glm::length(vec2(d.x, d.z)), 3.0f);
        return ring < 0.6f ? earth : coal;
    });
    // Grass tufts on the sods.
    for (int i = 0; i < 70; ++i) {
        const float a = rng.range(0.0f, 6.2832f), rr = kr * std::sqrt(rng.uniform()) * 0.9f;
        if (std::abs(std::remainder(a - openAz, 6.2831853f)) < 0.7f) continue;
        const float x = kc.x + std::cos(a) * rr, z = kc.z + std::sin(a) * rr;
        const float y = kh * std::sqrt(std::max(0.0f, 1.0f - (rr / kr) * (rr / kr))) + 0.5f;
        for (int k = 0; k < rng.rangeInt(1, 3); ++k) b.setIfAir(ivec3(glm::floor(vec3(x, y + k, z))), grass);
    }
    // Ladder leaning against the kiln, on the side away from the opening.
    {
        const vec2 dir(std::cos(openAz + 2.0f), std::sin(openAz + 2.0f));
        const vec3 foot = kc + vec3(dir.x * (kr + 7.0f), 0.0f, dir.y * (kr + 7.0f));
        const vec3 head = kc + vec3(dir.x * kr * 0.45f, kh * 0.95f, dir.y * kr * 0.45f);
        const vec3 side(-dir.y * 3.0f, 0.0f, dir.x * 3.0f);
        for (const float s : {-1.0f, 1.0f}) b.capsule(foot + side * s, head + side * s, 0.7f, 0.7f, pole);
        for (int k = 1; k < 9; ++k) {
            const vec3 p = glm::mix(foot, head, k / 9.0f);
            b.capsule(p - side, p + side, 0.5f, 0.5f, cut);
        }
    }
    // The burner's hut: poles leaned into a cone, covered with bark below the smoke hole and sods at the foot.
    const vec3 hc(rng.range(-46.0f, -36.0f), 0.0f, rng.range(-18.0f, -6.0f));
    const float hr = rng.range(17.0f, 20.0f), hh = rng.range(30.0f, 34.0f);
    b.field(hc + vec3(-hr - 2, 0, -hr - 2), hc + vec3(hr + 2, hh, hr + 2), [&](vec3 q) -> MaterialId {
        const vec3 d = q - hc;
        const float shell = hr * (1.0f - d.y / hh);
        const float rad = glm::length(vec2(d.x, d.z));
        if (rad > shell || rad < shell - 1.8f) return AIR;
        if (d.z < 0 && std::abs(d.x) < 4.0f + d.y * 0.05f && d.y < 15.0f) return AIR; // door to the front
        if (d.y > hh - 6.0f) return AIR;                                               // smoke hole
        if (d.y < 5.0f + 2.0f * valueNoise3(q * 0.3f, seed + 4)) return valueNoise3(q * 0.3f, seed + 5) > 0.0f ? sod : earth;
        return valueNoise3(vec3(std::atan2(d.z, d.x) * 6.0f, d.y * 0.15f, 0), seed + 6) > -0.3f ? bark : pole;
    });
    for (int k = 0; k < 9; ++k) { // pole tips crossing above the smoke hole
        const float a = k * 0.698f + rng.range(-0.1f, 0.1f);
        const vec3 foot = hc + vec3(std::cos(a) * hr, 0.0f, std::sin(a) * hr);
        const vec3 apex = hc + vec3(0, hh - 3.0f, 0);
        b.capsule(foot, apex + (apex - foot) * rng.range(0.12f, 0.22f), 0.8f, 0.6f, pole);
    }
    // A bundle of straw as bedding inside, seen through the door.
    b.blob(hc + vec3(4, 1, 6), vec3(6, 1.5f, 4), c.mat("straw", "thatch"), 0.2f, 0.5f, rng.next(), true);
    // Fire pit in front of the hut: a ring of stones, charcoal and ash, a tripod with a kettle; a log bench beside it.
    const vec3 fc = hc + vec3(rng.range(-3.0f, 6.0f), 0.0f, -hr - 16.0f);
    for (int k = 0; k < 10; ++k) {
        const float a = k * 0.628f;
        b.blob(fc + vec3(std::cos(a) * 6.0f, 0.6f, std::sin(a) * 6.0f), vec3(1.8f, 1.3f, 1.6f), stone, 0.2f, 0.6f, rng.next(), false);
    }
    b.blob(fc + vec3(0, -0.3f, 0), vec3(4.5f, 0.9f, 4.5f), coal, 0.3f, 0.6f, rng.next(), false);
    for (int k = 0; k < 3; ++k) {
        const float a = k * 2.094f + 0.4f;
        b.capsule(fc + vec3(std::cos(a) * 8.0f, -1.0f, std::sin(a) * 8.0f), fc + vec3(0, 14.0f, 0), 0.6f, 0.5f, pole);
    }
    b.capsule(fc + vec3(0, 13.5f, 0), fc + vec3(0, 9.0f, 0), 0.3f, 0.3f, iron);                   // chain
    b.blob(fc + vec3(0, 6.5f, 0), vec3(2.6f, 2.2f, 2.6f), iron, 0.0f, 0.0f, 0, false, 0.0f, AIR, 0.0f, -0.9f); // kettle
    b.box(ivec3(fc + vec3(-1, 8, -1)), ivec3(fc + vec3(1, 8, 1)), AIR);                           // open top
    const vec3 bc = fc + vec3(12.0f, 0.0f, rng.range(-3.0f, 3.0f));
    for (const float s : {-8.0f, 8.0f}) b.capsule(bc + vec3(0, -1, s), bc + vec3(0, 3, s), 1.8f, 1.8f, pole);
    roundLog(b, bc + vec3(0, 5.0f, -11.0f), bc + vec3(0, 5.0f, 11.0f), 1.8f, bark, cut);
    // Cords of wood at the edge, waiting for the next kiln.
    for (int k = rng.rangeInt(2, 3); k > 0; --k) {
        const float a = rng.range(-0.6f, 2.4f) + k * 1.9f;
        const vec3 o(std::cos(a) * (R - 6.0f), 0.0f, std::sin(a) * (R - 6.0f));
        if (glm::length(vec2(o.x - hc.x, o.z - hc.z)) < hr + 14.0f || glm::length(vec2(o.x - kc.x, o.z - kc.z)) < kr + 10.0f) continue;
        const bool alongX = std::abs(std::sin(a)) > 0.7f;
        woodStack(b, rng, o - (alongX ? vec3(14, 0, 0) : vec3(0, 0, 14)), alongX, rng.range(22.0f, 32.0f), rng.range(8.0f, 11.0f),
                  bark, cut, pole);
    }
    // Fireweed thrives on burnt ground: tall pink spikes in drifts along the rim.
    for (int g = 0; g < 7; ++g) {
        const float a = rng.range(0.0f, 6.2832f);
        const vec2 gc(std::cos(a) * (R + rng.range(-4.0f, 10.0f)), std::sin(a) * (R + rng.range(-4.0f, 10.0f)));
        for (int k = rng.rangeInt(6, 16); k > 0; --k) {
            const ivec3 p(static_cast<int>(gc.x + rng.range(-7.0f, 7.0f)), 0, static_cast<int>(gc.y + rng.range(-7.0f, 7.0f)));
            if (glm::length(vec2(p.x - hc.x, p.z - hc.z)) < hr + 3) continue;
            flowerSpike(b, rng, p, rng.rangeInt(7, 13), stem, bloom, bloomAlt);
        }
    }
    // A ring of fly agarics just outside the clearing.
    {
        const float a = rng.range(0.0f, 6.2832f);
        const vec3 rc(std::cos(a) * (R + 12.0f), 0.0f, std::sin(a) * (R + 12.0f));
        const float rr = rng.range(8.0f, 12.0f);
        const int n = rng.rangeInt(8, 12);
        for (int k = 0; k < n; ++k) {
            const float t = k * 6.2832f / n + rng.range(-0.15f, 0.15f);
            mushroom(b, rng, c.mats, "fly_agaric", rc + vec3(std::cos(t) * rr, 0, std::sin(t) * rr), rng.range(0.2f, 1.0f));
        }
    }
    return b.build();
}

// Woven hurdle fence (wattle) along a polyline of posts: posts every ~8 dm, rods woven in and out between them.
void wattleFence(ModelBuilder& b, vec3 a, vec3 e, int h, MaterialId post, MaterialId wattle) {
    const vec3 d = e - a;
    const float len = glm::length(vec2(d.x, d.z));
    const int n = std::max(1, static_cast<int>(len / 8.0f));
    for (int i = 0; i <= n; ++i) {
        const vec3 p = a + d * (static_cast<float>(i) / n);
        b.capsule(p - vec3(0, 2, 0), p + vec3(0, h + 1.5f, 0), 0.6f, 0.5f, post);
    }
    const vec3 side = glm::normalize(vec3(-d.z, 0, d.x));
    for (int s = 0; s <= static_cast<int>(len); ++s) {
        const vec3 p = a + d * (s / len);
        for (int y = 1; y < h; ++y) {
            const float weave = ((s / 4 + y) % 2 == 0) ? 0.5f : -0.5f; // in and out between the posts
            b.setIfAir(ivec3(glm::floor(p + side * weave + vec3(0, y, 0))), wattle);
        }
    }
}

// Straw bee skep: a ribbed dome of coiled straw with a dark entrance at the foot.
void beeSkep(ModelBuilder& b, Rng& rng, vec3 p, MaterialId straw, MaterialId strawDark, vec3 front) {
    const float r = rng.range(3.2f, 4.0f), h = rng.range(5.5f, 6.5f);
    b.field(p + vec3(-r - 1, 0, -r - 1), p + vec3(r + 1, h + 1, r + 1), [&](vec3 q) -> MaterialId {
        const vec3 d = q - p;
        if (d.y < 0) return AIR;
        const float e = glm::length(vec3(d.x / r, d.y / h, d.z / r));
        if (e > 1.0f) return AIR;
        return (static_cast<int>(std::floor(d.y)) % 2 == 0) ? straw : strawDark; // coils
    });
    b.box(ivec3(glm::floor(p + front * (r - 0.5f))), ivec3(glm::floor(p + front * (r - 0.5f) + vec3(0, 1, 0))), AIR);
}

// Hermitage (Klause): a small half-timbered hut with wattle-and-daub walls, a steep moss-grown thatch roof, a crooked
// stone chimney and a round window glowing warm; a lantern by the half-open door, herb bundles drying under the eaves.
// Around it a herb garden behind a woven fence, straw bee skeps on a bench, firewood, a rain barrel, stepping stones
// down to a wayside shrine with a candle. The POI turns the front downhill, usually towards the water it lies by.
VoxelModel hermitage(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId frame = c.mat("frame", "timber_dark");
    const MaterialId daub = c.mat("daub", "daub");
    const MaterialId wattle = c.mat("wattle", "wattle");
    const MaterialId stone = c.mat("stone", "cobblestone");
    const MaterialId stoneAlt = c.mat("stoneAlt", "stone_dark");
    const MaterialId floorM = c.mat("floor", "planks");
    const MaterialId thatch = c.mat("thatch", "thatch");
    const MaterialId thatchDark = c.mat("thatchDark", "thatch_dark");
    const MaterialId moss = c.mat("moss", "moss");
    const MaterialId door = c.mat("door", "door_wood");
    const MaterialId glow = c.mat("window", "window_warm");
    const MaterialId lamp = c.mat("lantern", "lantern_glow");
    const MaterialId iron = c.mat("iron", "iron_dark");
    const MaterialId planks = c.mat("planks", "planks_old");
    const MaterialId bark = c.mat("bark", "oak_bark_dark");
    const MaterialId cut = c.mat("cut", "wood_cut");
    const MaterialId water = c.mat("water", "water");
    const MaterialId stem = c.mat("stem", "grass_blade_dark");
    const MaterialId leaves = c.mat("leaves", "bush_leaves");
    const MaterialId herbs[4] = {c.mats.id("flower_purple"), c.mats.id("flower_yellow"), c.mats.id("flower_white"),
                                 c.mats.id("grass_seed")};
    const int hw = rng.rangeInt(17, 21), hd = rng.rangeInt(21, 26), wallH = rng.rangeInt(20, 23);
    const float slope = rng.range(1.0f, 1.2f);
    const int over = 4, porch = 9;
    const int ridge = wallH + static_cast<int>((hw + over) * slope);
    ModelBuilder b({-75, -8, -90}, {70, ridge + 16, 60}, c.scale);
    const u64 seed = rng.next();
    // Plinth of field stones, plank floor.
    b.field(vec3(-hw - 2, -7, -hd - 2), vec3(hw + 2, 0.99f, hd + 2), [&](vec3 q) -> MaterialId {
        return hashToFloat(hash3(static_cast<int>(q.x) / 3, static_cast<int>(q.y) / 2, static_cast<int>(q.z) / 3, seed)) < 0.35f ? stoneAlt : stone;
    });
    b.box({-hw + 2, 1, -hd + 2}, {hw - 2, 1, hd - 2}, floorM);
    // Walls: oak frame (sill, plate, posts, a mid rail, a few braces), daub panels; wattle shows where daub fell off.
    for (int y = 2; y <= wallH; ++y)
        for (int z = -hd; z <= hd; ++z)
            for (int x = -hw; x <= hw; ++x) {
                const bool wx = x <= -hw + 1 || x >= hw - 1, wz = z <= -hd + 1 || z >= hd - 1;
                if (!wx && !wz) continue;
                const int along = wz ? x + hw : z + hd;
                const bool post = along % 12 < 2 || (wx && wz);
                const bool rail = y <= 3 || y >= wallH - 1 || y == wallH / 2 + 2;
                const bool brace = !post && !rail && y < wallH / 2 + 2 && std::abs((along % 12) - (y - 3)) < 1;
                MaterialId m = daub;
                if (post || rail || brace) m = frame;
                else if (valueNoise3(vec3(x * 0.3f, y * 0.3f, z * 0.3f), seed + 1) > 0.62f) m = wattle;
                b.set({x, y, z}, m);
            }
    // Door (front, ajar) with a frame; round window right of it and on both sides, glowing warm.
    b.box({-4, 2, -hd - 1}, {4, 18, -hd + 2}, AIR);
    b.box({-5, 19, -hd - 1}, {5, 20, -hd + 1}, frame);
    b.box({-4, 2, -hd + 2}, {-3, 17, -hd + 8}, door);
    auto roundWindow = [&](vec3 centre, vec3 normal) {
        const vec3 u = glm::abs(normal.x) > 0.5f ? vec3(0, 0, 1) : vec3(1, 0, 0);
        for (int i = -4; i <= 4; ++i)
            for (int j = -4; j <= 4; ++j) {
                const float r = std::sqrt(static_cast<float>(i * i + j * j));
                if (r > 4.3f) continue;
                for (int t = -1; t <= 1; ++t) {
                    const ivec3 p = ivec3(glm::floor(centre + u * static_cast<float>(i) + vec3(0, j, 0) + normal * static_cast<float>(t)));
                    if (r > 3.2f) b.set(p, frame);
                    else if (t == 0) b.set(p, (i == 0 || j == 0) ? frame : glow); // leaded cross
                    else b.set(p, AIR);
                }
            }
    };
    roundWindow(vec3(11, 12, -hd), vec3(0, 0, -1));
    roundWindow(vec3(-hw, 12, 0), vec3(-1, 0, 0));
    roundWindow(vec3(hw, 12, -hd / 3), vec3(1, 0, 0));
    // Steep thatch roof, ridge along Z, a deep porch over the door on two posts.
    for (int z = -hd - over - porch; z <= hd + over; ++z)
        for (int x = -hw - over; x <= hw + over; ++x) {
            const int yr = wallH + static_cast<int>((hw + over - std::abs(x)) * slope);
            const MaterialId m = ((yr + (z / 5)) % 4 == 0) ? thatchDark : thatch;
            const int thick = 4 + (hashToFloat(hash3(x, 0, z, seed)) < 0.3f ? 1 : 0);
            for (int k = 0; k < thick; ++k) b.set({x, yr - k, z}, m);
        }
    for (int z = -hd - over - porch; z <= hd + over; ++z) // moss-grown ridge
        for (int x = -2; x <= 2; ++x) b.set({x, ridge + 1 - std::abs(x) / 2, z}, moss);
    mossTops(b, {-hw - over, wallH - 2, -hd - over - porch}, {hw + over, ridge + 2, hd + over}, thatch, moss, 0.45f, seed + 2);
    mossTops(b, {-hw - over, wallH - 2, -hd - over - porch}, {hw + over, ridge + 2, hd + over}, thatchDark, moss, 0.45f, seed + 3);
    for (int y = wallH; y < ridge; ++y) // gables: daub with a beam down the middle
        for (int x = -hw; x <= hw; ++x) {
            if (wallH + (hw + over - std::abs(x)) * slope - 4 < y) continue;
            for (const int z : {-hd, -hd + 1, hd - 1, hd}) b.set({x, y, z}, std::abs(x) < 1 || y == wallH ? frame : daub);
        }
    for (const int s : {-1, 1}) b.capsule(vec3(s * (hw - 1.0f), 0, -hd - porch - 2.0f), vec3(s * (hw - 1.0f), wallH + 1.0f, -hd - porch - 2.0f), 1.1f, 1.0f, frame);
    b.box({-hw - 1, wallH, -hd - porch - 3}, {hw + 1, wallH + 1, -hd - porch - 1}, frame); // eave beam
    // Herb bundles hanging from the eave beam, heads down.
    for (int x = -hw + 3; x <= hw - 3; x += rng.rangeInt(3, 5)) {
        if (std::abs(x) < 6) continue;
        const MaterialId h = herbs[rng.next() % 4];
        b.set({x, wallH - 1, -hd - porch - 2}, stem);
        for (int k = 2; k < rng.rangeInt(4, 6); ++k) b.set({x, wallH - k, -hd - porch - 2}, k == 2 ? stem : h);
    }
    // Lantern on a hook beside the door.
    b.box({6, 19, -hd - 3}, {6, 19, -hd - 1}, iron);
    b.box({5, 15, -hd - 4}, {7, 18, -hd - 2}, iron);
    b.box({6, 16, -hd - 3}, {6, 17, -hd - 3}, lamp);
    // A crooked chimney of field stones at the back.
    {
        const vec2 cp(hw * 0.45f, hd - 7.0f);
        for (int y = 0; y < ridge + 7; ++y) {
            const float lean = y > wallH ? (y - wallH) * 0.12f : 0.0f;
            const ivec3 c0 = ivec3(glm::floor(vec3(cp.x + lean - 3, y, cp.y - 3)));
            for (int z = 0; z < 6; ++z)
                for (int x = 0; x < 6; ++x) {
                    const bool flue = x > 1 && x < 4 && z > 1 && z < 4 && y > wallH;
                    b.set(c0 + ivec3(x, 0, z), flue ? AIR : (hashToFloat(hash3(x, y / 2, z, seed + 4)) < 0.3f ? stoneAlt : stone));
                }
        }
    }
    // Bench by the door.
    b.box({-hw + 2, 4, -hd - 5}, {-7, 4, -hd - 3}, planks);
    for (const int x : {-hw + 3, -9}) b.box({x, 0, -hd - 5}, {x, 3, -hd - 3}, frame);
    // Herb garden behind a woven fence, at the front left: rows of lavender, marigold, chamomile, cabbages; foxgloves
    // and hollyhocks along the fence.
    {
        const int gx0 = -hw - 40, gx1 = -hw - 6, gz0 = -hd - 34, gz1 = -hd + 14;
        wattleFence(b, vec3(gx0, 0, gz0), vec3(gx1, 0, gz0), 8, frame, wattle);
        wattleFence(b, vec3(gx0, 0, gz0), vec3(gx0, 0, gz1), 8, frame, wattle);
        wattleFence(b, vec3(gx0, 0, gz1), vec3(gx1, 0, gz1), 8, frame, wattle);
        wattleFence(b, vec3(gx1, 0, gz1), vec3(gx1, 0, gz0 + 12), 8, frame, wattle); // gate gap at the front
        int row = 0;
        for (int z = gz0 + 4; z < gz1 - 3; z += 6, ++row) {
            const int kind = (row + static_cast<int>(seed % 4)) % 4;
            for (int x = gx0 + 4; x < gx1 - 3; x += kind == 3 ? 5 : 2) {
                b.set({x, -1, z}, c.mats.id("dirt"));
                if (kind == 3) { // cabbage
                    b.blob(vec3(x, 1.2f, z), vec3(2.0f, 1.4f, 2.0f), leaves, 0.25f, 0.8f, rng.next(), true);
                    continue;
                }
                const int h = kind == 0 ? rng.rangeInt(3, 5) : rng.rangeInt(2, 3);
                for (int y = 0; y < h; ++y) b.setIfAir({x, y, z}, stem);
                const MaterialId bloom = herbs[kind];
                b.setIfAir({x, h, z}, bloom);
                if (kind == 0) b.setIfAir({x, h + 1, z}, bloom), b.setIfAir({x, h - 1, z + (x % 2 ? 1 : -1)}, bloom);
                if (kind == 2) b.setIfAir({x + 1, h - 1, z}, bloom);
            }
        }
        for (int x = gx0 + 3; x < gx1 - 2; x += rng.rangeInt(3, 6))
            flowerSpike(b, rng, {x, 0, gz1 - 2}, rng.rangeInt(10, 16), stem, rng.chance(0.5f) ? c.mats.id("flower_pink") : c.mats.id("flower_purple"),
                        c.mats.id("flower_white"));
    }
    // Bee skeps on a little bench to the right, entrances to the sun side (front).
    {
        const int bx = hw + 14;
        b.box({bx - 2, 5, -hd - 2}, {bx + 18, 5, -hd + 5}, planks);
        for (const int x : {bx - 1, bx + 17}) b.box({x, -2, -hd - 1}, {x, 4, -hd + 4}, frame);
        for (int k = 0; k < rng.rangeInt(2, 3); ++k)
            beeSkep(b, rng, vec3(bx + 3 + k * 7, 6, -hd + 1.5f), thatch, thatchDark, vec3(0, 0, -1));
    }
    // Firewood along the right wall, a rain barrel at the back corner.
    woodStack(b, rng, vec3(hw + 4, 0, -hd + 10), false, static_cast<float>(hd + 6), 12.0f, bark, cut, frame);
    {
        const vec3 rb(hw + 5.0f, 0.0f, hd + 5.0f);
        b.field(rb - vec3(5, 0, 5), rb + vec3(5, 11, 5), [&](vec3 q) -> MaterialId {
            const vec3 d = q - rb;
            const float r = glm::length(vec2(d.x, d.z));
            const float bulge = 3.6f + 0.5f * std::sin(d.y / 11.0f * 3.14159f);
            if (r > bulge) return AIR;
            if (d.y > 9.5f) return r < bulge - 1.0f ? water : planks;
            if (r < bulge - 1.0f) return AIR;
            return (static_cast<int>(d.y) == 2 || static_cast<int>(d.y) == 8) ? iron : planks;
        });
    }
    // Stepping stones from the door down to a wayside shrine (Bildstock) with a candle and flowers at its foot.
    for (float z = -hd - porch - 6.0f; z > -84.0f; z -= rng.range(4.5f, 6.0f)) {
        const vec3 p(rng.range(-1.5f, 1.5f) + std::sin(z * 0.06f) * 4.0f, -0.4f, z);
        b.blob(p, vec3(2.2f, 0.7f, 1.8f), stone, 0.2f, 0.6f, rng.next(), false);
    }
    {
        const vec3 sp(rng.chance(0.5f) ? 12.0f : -12.0f, 0.0f, -78.0f);
        b.capsule(sp - vec3(0, 6, 0), sp + vec3(0, 15, 0), 1.3f, 1.1f, frame);
        b.box(ivec3(sp) + ivec3(-3, 15, -3), ivec3(sp) + ivec3(3, 22, 3), planks);
        b.box(ivec3(sp) + ivec3(-2, 16, -3), ivec3(sp) + ivec3(2, 21, -1), AIR); // niche, open to the path
        b.set(ivec3(sp) + ivec3(0, 16, -1), c.mats.id("plaster_white"));     // candle
        b.set(ivec3(sp) + ivec3(0, 17, -1), lamp);                             // flame
        for (int k = 0; k < 5; ++k) // little gable roof
            b.box(ivec3(sp) + ivec3(-4 + k, 23 + k, -5), ivec3(sp) + ivec3(4 - k, 23 + k, 5), c.mats.id("shingles"));
        for (int k = 0; k < 7; ++k)
            b.setIfAir(ivec3(sp) + ivec3(rng.rangeInt(-4, 4), 0, rng.rangeInt(-4, 0)), herbs[rng.next() % 3]);
    }
    return b.build();
}

// Gnarled old apple tree: a short leaning trunk, a few crooked limbs with leaf lobes, red apples in the crown and
// windfalls in the grass below.
void appleTree(ModelBuilder& b, Rng& rng, vec3 base, const LeafTones& tones, MaterialId bark, MaterialId apple) {
    const float h = rng.range(14.0f, 20.0f);
    const vec3 top = base + vec3(rng.range(-3.0f, 3.0f), h, rng.range(-3.0f, 3.0f));
    b.capsule(base - vec3(0, 2, 0), top, 2.0f, 1.4f, bark);
    FoliageStyle st;
    st.puffR = vec2(3.0f, 4.5f);
    st.puffsPerLobe = 10;
    std::vector<Puff> lobes;
    const int limbs = rng.rangeInt(3, 5);
    const float az0 = rng.range(0.0f, 6.2832f);
    for (int i = 0; i < limbs; ++i) {
        const float az = az0 + i * 6.2832f / limbs + rng.range(-0.4f, 0.4f);
        const vec3 dir = glm::normalize(vec3(std::cos(az), rng.range(0.5f, 1.0f), std::sin(az)));
        const vec3 mid = top + dir * rng.range(6.0f, 9.0f) + vec3(0, rng.range(-2.0f, 1.0f), 0);
        const vec3 end = mid + glm::normalize(dir + vec3(0, 0.4f, 0)) * rng.range(5.0f, 8.0f);
        b.capsule(top, mid, 1.1f, 0.8f, bark);
        b.capsule(mid, end, 0.8f, 0.5f, bark);
        lobes.push_back({end + vec3(0, 1.5f, 0), rng.range(7.0f, 9.5f)});
    }
    lobes.push_back({top + vec3(0, 6, 0), rng.range(7.0f, 9.0f)});
    for (const Puff& l : lobes) drawLobe(b, rng, l, glm::normalize(l.center - top + vec3(0, 0.1f, 0)), 0.5f, tones, st);
    // Apples on the outer leaves, windfalls on the ground.
    const u64 seed = rng.next();
    const ivec3 lo = ivec3(top) - ivec3(22, 4, 22), hi = ivec3(top) + ivec3(22, 20, 22);
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y)
            for (int x = lo.x; x <= hi.x; ++x) {
                const MaterialId m = b.get({x, y, z});
                if ((m == tones.main || m == tones.light || m == tones.dark) && b.get({x, y - 1, z}) == AIR &&
                    hashToFloat(hash3(x, y, z, seed)) < 0.07f)
                    b.set({x, y, z}, apple);
            }
    for (int k = rng.rangeInt(5, 12); k > 0; --k) {
        const float a = rng.range(0.0f, 6.2832f), r = rng.range(3.0f, 14.0f);
        b.setIfAir(ivec3(glm::floor(top + vec3(std::cos(a) * r, 0, std::sin(a) * r))) * ivec3(1, 0, 1), apple);
    }
}

// Wooden cart wheel: rim, hub and spokes in the plane spanned by u and v around `c`.
void cartWheel(ModelBuilder& b, vec3 c, vec3 u, vec3 v, float r, MaterialId wood, MaterialId iron) {
    const vec3 n = glm::normalize(glm::cross(u, v));
    b.field(c - vec3(r + 2), c + vec3(r + 2), [&](vec3 q) -> MaterialId {
        const vec3 d = q - c;
        if (std::abs(glm::dot(d, n)) > 0.9f) return AIR;
        const float x = glm::dot(d, u), y = glm::dot(d, v), rad = std::sqrt(x * x + y * y);
        if (rad > r) return AIR;
        if (rad > r - 0.9f) return iron;   // tyre
        if (rad > r - 2.0f) return wood;   // felloes
        if (rad < 1.4f) return wood;       // hub
        const float ang = std::atan2(y, x) * 8.0f / 6.2832f;
        return std::abs(ang - std::round(ang)) * rad < 0.45f ? wood : AIR; // 8 spokes
    });
}

// Scarecrow in the old field: a post with a cross bar, a stuffed sack head under a wide straw hat, a faded coat with
// straw sticking out of the sleeves.
void scarecrow(ModelBuilder& b, Rng& rng, vec3 p, MaterialId pole, MaterialId straw, MaterialId strawDark, MaterialId sack,
               MaterialId coat) {
    b.capsule(p - vec3(0, 5, 0), p + vec3(0, 19, 0), 0.7f, 0.6f, pole);
    b.capsule(p + vec3(-8, 14, 0), p + vec3(8, 14.5f, 0), 0.5f, 0.5f, pole);
    b.box(ivec3(p) + ivec3(-3, 8, -1), ivec3(p) + ivec3(3, 15, 1), coat);   // body
    b.box(ivec3(p) + ivec3(-7, 13, -1), ivec3(p) + ivec3(7, 15, 1), coat);  // sleeves
    for (const int s : {-1, 1})
        for (int k = 0; k < 3; ++k) b.set(ivec3(p) + ivec3(s * (8 + k % 2), 13 - k, k - 1), straw); // straw hands
    b.blob(p + vec3(0, 18, 0), vec3(2.3f, 2.5f, 2.2f), sack, 0.1f, 0.5f, rng.next(), false);
    b.field(p + vec3(-5, 19.5f, -5), p + vec3(5, 24, 5), [&](vec3 q) -> MaterialId { // hat: brim + crown
        const vec3 d = q - (p + vec3(0, 20, 0));
        const float r = glm::length(vec2(d.x, d.z));
        if (d.y < 1.0f) return r < 4.6f ? (static_cast<int>(r) % 2 ? strawDark : straw) : AIR;
        return r < 2.2f && d.y < 3.5f ? straw : AIR;
    });
    for (int k = 0; k < 4; ++k) b.set(ivec3(p) + ivec3(rng.rangeInt(-2, 2), 7, rng.rangeInt(-1, 1)), straw); // straw below the coat
}

// Abandoned farmstead (verlassener Hof, a deserted medieval homestead): the fieldstone ground floor of a longhouse with
// collapsed walls, a bare rafter skeleton and one sagging end of the old thatch, a birch growing in the parlour; a barn
// whose roof slid down to one side, hay rotting under it; a well with a broken windlass, overgrown dry-stone walls
// around yard and fields, an orchard of gnarled apple trees with windfalls, a cart with a lost wheel, a scarecrow
// still standing in the old field, poppies, cornflowers and chamomile everywhere. Ivy climbs the walls (cover).
VoxelModel farmstead(Ctx& c) {
    Rng& rng = c.rng;
    WallStyle ws = wallStyle(c);
    ws.vineChance = 0.35f;
    const MaterialId frame = c.mat("frame", "timber_dark");
    const MaterialId old = c.mat("oldWood", "planks_old");
    const MaterialId thatch = c.mat("thatch", "thatch");
    const MaterialId thatchDark = c.mat("thatchDark", "thatch_dark");
    const MaterialId moss = c.mat("moss", "moss");
    const MaterialId bark = c.mat("bark", "oak_bark_dark");
    const MaterialId apple = c.mat("apple", "apple_red");
    const MaterialId iron = c.mat("iron", "iron_dark");
    const MaterialId water = c.mat("water", "water");
    const MaterialId stem = c.mat("stem", "grass_blade_dark");
    const MaterialId coat = c.mat("coat", "cloth_faded");
    const MaterialId sack = c.mat("sack", "plaster_cream");
    const MaterialId cobble = c.mat("cobble", "cobblestone");
    const MaterialId flowers[3] = {c.mats.id("flower_poppy"), c.mats.id("flower_blue"), c.mats.id("flower_white")};
    ModelBuilder b({-160, -8, -150}, {161, 80, 151}, c.scale);
    const u64 seed = rng.next();

    // --- Longhouse: stone ground floor (front -Z is the long side), door gaps, a collapsed corner.
    const int hw = rng.rangeInt(48, 56), hd = rng.rangeInt(26, 30), H = rng.rangeInt(22, 28), t = 5;
    const ivec3 o(-hw, 0, -hd - 20);
    stoneWall(b, rng, o, true, 2 * hw, H, t, ws);                                   // front
    stoneWall(b, rng, o + ivec3(0, 0, 2 * hd - t), true, 2 * hw, H, t, ws);         // back
    stoneWall(b, rng, o, false, 2 * hd, H + 6, t, ws);                              // gable walls a bit higher
    stoneWall(b, rng, o + ivec3(2 * hw - t, 0, 0), false, 2 * hd, H + 6, t, ws);
    b.box(o + ivec3(hw / 2 - 5, 0, -1), o + ivec3(hw / 2 + 5, H + 8, t + 1), AIR); // house door
    b.box(o + ivec3(hw + 14, 0, -1), o + ivec3(hw + 30, H + 8, t + 1), AIR);       // stable door, wide
    const int corner = rng.chance(0.5f) ? 0 : 2 * hw - 24;                           // a collapsed corner
    b.box(o + ivec3(corner, 4 + rng.rangeInt(0, 6), 2 * hd - t - 1), o + ivec3(corner + 24, H + 10, 2 * hd + 1), AIR);
    for (int k = 0; k < 4; ++k) { // window gaps
        const int x = 12 + k * (2 * hw - 24) / 3;
        if (std::abs(x - hw / 2) < 9) continue;
        b.box(o + ivec3(x - 3, H / 2, -1), o + ivec3(x + 3, H / 2 + 7, t + 1), AIR);
    }
    rubble(b, rng, vec3(o) + vec3(corner + 12, 0, 2 * hd + 4), 14.0f, rng.rangeInt(8, 14), ws);
    // Rafters: A-frames along the house, some fallen; one end keeps its sagging thatch.
    const int ridge = H + 6 + static_cast<int>(hd * 0.95f);
    // Stone gables: one still stands to the ridge with a loft window and an owl hole, the other broke off.
    const bool intactLeft = rng.chance(0.5f);
    for (const int g : {0, 1}) {
        const int gx = g == 0 ? o.x : o.x + 2 * hw - t;
        const bool intact = (g == 0) == intactLeft;
        for (int z = o.z; z < o.z + 2 * hd; ++z) {
            const float across = 1.0f - std::abs(z - (o.z + hd) + 0.5f) / hd;
            int top = H + 6 + static_cast<int>(across * (ridge - H - 6));
            if (!intact) top = std::min(top, H + 6 + static_cast<int>((0.35f + 0.3f * valueNoise3(vec3(0, 0, z * 0.15f), seed + 7)) * (ridge - H - 6)));
            for (int y = H + 6; y < top; ++y)
                for (int x = gx; x < gx + t; ++x) {
                    const int row = y / 3, blk = (z + (row % 2) * 3) / 5;
                    b.set({x, y, z}, ws.stones[hash3(row, blk, x / 3, seed + 8) % 3]);
                }
            if (top > H + 6 && valueNoise3(vec3(gx * 0.2f, top * 0.2f, z * 0.2f), seed + 9) > 0.1f) b.set({gx + t / 2, top - 1, z}, moss);
        }
        if (intact) {
            b.box({gx - 1, H + 12, o.z + hd - 3}, {gx + t, H + 19, o.z + hd + 3}, AIR);     // loft window
            b.box({gx - 1, ridge - 9, o.z + hd - 1}, {gx + t, ridge - 7, o.z + hd + 1}, AIR); // owl hole
        }
    }
    for (int x = o.x + 6; x < o.x + 2 * hw - 4; x += 10) {
        if (rng.chance(0.3f)) continue;
        const float sag = rng.range(0.0f, 4.0f);
        const vec3 front(x, H + 4, o.z + 2), back(x, H + 4, o.z + 2 * hd - 2), apex(x, ridge - sag, o.z + hd);
        b.capsule(front, apex, 1.0f, 0.9f, frame);
        if (rng.chance(0.8f)) b.capsule(back, apex, 1.0f, 0.9f, frame);
    }
    b.capsule(vec3(o.x + 4, ridge - 2, o.z + hd), vec3(o.x + 2 * hw * rng.range(0.55f, 0.8f), ridge - 3, o.z + hd), 1.0f, 1.0f, frame);
    const bool thatchLeft = rng.chance(0.5f);
    const int tx0 = thatchLeft ? o.x - 3 : o.x + 2 * hw - 34, tx1 = thatchLeft ? o.x + 34 : o.x + 2 * hw + 3;
    for (int x = tx0; x <= tx1; ++x)
        for (int z = o.z - 4; z <= o.z + 2 * hd + 4; ++z) {
            const float edge = thatchLeft ? (x - tx0) / 37.0f : (tx1 - x) / 37.0f; // 0 at the gable .. 1 at the torn end
            if (edge > 0.75f && valueNoise3(vec3(x * 0.2f, 0, z * 0.2f), seed) > 1.6f - edge * 1.6f) continue; // ragged
            const float across = std::abs(z - (o.z + hd)) / static_cast<float>(hd + 4);
            const int y = ridge - static_cast<int>(across * (ridge - H - 2)) - static_cast<int>(edge * edge * 8.0f); // sags
            const MaterialId m = (y + x / 4) % 4 == 0 ? thatchDark : thatch;
            for (int k = 0; k < 3; ++k) b.set({x, y - k, z}, m);
        }
    mossTops(b, {tx0, H, o.z - 4}, {tx1, ridge + 2, o.z + 2 * hd + 4}, thatch, moss, 0.55f, seed + 1);
    // A birch grows in the parlour, its crown above the walls.
    {
        const vec3 bp(o.x + hw * rng.range(0.4f, 0.8f), 0.0f, o.z + hd + rng.range(-6.0f, 6.0f));
        const MaterialId bb = c.mats.id("birch_bark"), bd = c.mats.id("birch_bark_dark");
        b.capsule(bp - vec3(0, 3, 0), bp + vec3(2, H + 22, 1), 1.6f, 0.8f, bb);
        for (int y = 2; y < H + 18; y += rng.rangeInt(3, 6)) b.set(ivec3(bp) + ivec3(y > H ? 1 : 0, y, -2), bd);
        const LeafTones bt{c.mats.id("birch_leaves_dark"), c.mats.id("birch_leaves"), c.mats.id("birch_leaves_light")};
        FoliageStyle st;
        st.puffR = vec2(2.5f, 4.0f);
        for (int k = 0; k < 4; ++k)
            drawLobe(b, rng, {bp + vec3(rng.range(-6.0f, 6.0f), H + 16 + k * 4, rng.range(-6.0f, 6.0f)), rng.range(5.0f, 7.0f)},
                     vec3(0, 1, 0), 0.6f, bt, st);
    }
    // --- Barn at the side of the yard: timber frame, some boards, the roof slid down to one side.
    const ivec3 bo(o.x + 2 * hw + rng.rangeInt(14, 22), 0, o.z + rng.rangeInt(-10, 4));
    const int bw = rng.rangeInt(26, 32), bdp = rng.rangeInt(36, 44), bh = rng.rangeInt(26, 32);
    for (int x = 0; x <= bw; x += bw / 2)
        for (int z = 0; z <= bdp; z += bdp / 3) {
            if (rng.chance(0.15f)) continue; // a post is gone
            b.box(bo + ivec3(x - 1, -3, z - 1), bo + ivec3(x + 1, bh - static_cast<int>(rng.range(0.0f, 4.0f)), z + 1), frame);
        }
    for (int z = 0; z <= bdp; ++z)
        for (int y = 2; y < bh - 2; ++y)
            for (const int x : {0, bw}) {
                if ((y / 3) % 2 && hashToFloat(hash3(x, y / 3, z / 2, seed + 2)) < 0.55f) continue;
                if (valueNoise3(vec3(x * 0.3f, y * 0.12f, z * 0.12f), seed + 3) > 0.25f) continue; // lost boards
                b.set(bo + ivec3(x, y, z), old);
            }
    const bool slideLeft = rng.chance(0.5f);
    for (int z = -3; z <= bdp + 3; ++z)
        for (int s = 0; s <= bw + 18; ++s) { // a single tilted roof plane from the top of one wall to the ground
            const float t2 = s / static_cast<float>(bw + 18);
            const int x = slideLeft ? bw + 2 - s : s - 2;
            const int y = static_cast<int>(bh + 2 - t2 * (bh + 2)) + (z % 7 == 0 ? 1 : 0);
            if (valueNoise3(vec3(x * 0.15f, 0, z * 0.15f), seed + 4) > 0.55f) continue; // holes
            b.set(bo + ivec3(x, y, z), (x + z) % 5 == 0 ? thatchDark : thatch);
            b.set(bo + ivec3(x, y - 1, z), thatchDark);
        }
    b.blob(vec3(bo) + vec3(bw * 0.5f, 2, bdp * 0.6f), vec3(10, 4, 12), thatchDark, 0.3f, 0.4f, rng.next(), true); // rotting hay
    // --- Well in the yard: stone ring, dark water, posts with a broken windlass, a bucket on the rim.
    const vec3 wc(o.x + hw + rng.range(-10.0f, 10.0f), 0.0f, o.z - rng.range(28.0f, 38.0f));
    b.field(wc - vec3(8, 4, 8), wc + vec3(8, 8, 8), [&](vec3 q) -> MaterialId {
        const vec3 d = q - wc;
        const float r = glm::length(vec2(d.x, d.z));
        if (r > 6.5f) return AIR;
        if (r > 4.2f) return d.y < 7.0f - (d.x > 3 ? 2.0f : 0.0f) ? ws.stones[hash3(static_cast<int>(q.x) / 2, static_cast<int>(q.y) / 2, 0, seed) % 3] : AIR;
        return d.y < -2.0f ? water : AIR;
    });
    b.box(ivec3(wc) + ivec3(0, -4, 0) - ivec3(4, 0, 4), ivec3(wc) + ivec3(4, -2, 4), AIR);
    for (const int s : {-1, 1}) b.box(ivec3(wc) + ivec3(s * 6, 0, -1), ivec3(wc) + ivec3(s * 6 + s, 16, 0), frame);
    b.capsule(wc + vec3(-6, 13, -0.5f), wc + vec3(2, 11, -0.5f), 0.9f, 0.9f, frame); // windlass, broken off
    b.box(ivec3(wc) + ivec3(5, 7, 2), ivec3(wc) + ivec3(7, 9, 4), old);               // bucket
    b.set(ivec3(wc) + ivec3(6, 10, 3), iron);
    // Cobbled yard remnants in front of the house.
    for (int z = o.z - 30; z < o.z - 2; ++z)
        for (int x = o.x + 10; x < o.x + 2 * hw - 10; ++x)
            if (valueNoise3(vec3(x * 0.12f, 0, z * 0.12f), seed + 5) > 0.35f) b.set({x, -1, z}, cobble);
    // --- Cart by the barn with one wheel lost, the wheel lying in the grass.
    {
        const vec3 cp(bo.x + rng.range(-4.0f, 8.0f), 0.0f, bo.z - 16.0f);
        b.box(ivec3(cp) + ivec3(-6, 4, -9), ivec3(cp) + ivec3(6, 5, 9), old);
        for (const int s : {-1, 1}) b.box(ivec3(cp) + ivec3(s * 6, 5, -9), ivec3(cp) + ivec3(s * 6, 8, 9), old);
        b.capsule(cp + vec3(0, 5, -9), cp + vec3(rng.range(-3.0f, 3.0f), 0.5f, -26.0f), 0.7f, 0.7f, frame); // shaft
        cartWheel(b, cp + vec3(7.5f, 4.5f, 3.0f), vec3(0, 0, 1), vec3(0, 1, 0), 5.0f, old, iron);
        b.box(ivec3(cp) + ivec3(-7, 0, 1), ivec3(cp) + ivec3(-6, 4, 5), old); // the cart rests on a block on this side
        cartWheel(b, cp + vec3(-14.0f, 0.5f, 4.0f), vec3(1, 0, 0), vec3(0, 0, 1), 5.0f, old, iron);
    }
    // --- Dry-stone walls around the yard and the field behind, with gaps.
    {
        const int fx0 = -150, fx1 = 150, fz0 = o.z - 52, fz1 = 145;
        auto wallRun = [&](ivec3 s, bool alongX, int len) {
            for (int p = 0; p < len; p += 28) {
                const int l = std::min(28, len - p);
                if (rng.chance(0.25f)) continue; // a gap
                stoneWall(b, rng, s + (alongX ? ivec3(p, 0, 0) : ivec3(0, 0, p)), alongX, l, rng.rangeInt(6, 11), 4, ws);
            }
        };
        wallRun({fx0, 0, fz0}, true, fx1 - fx0);
        wallRun({fx0, 0, fz0}, false, fz1 - fz0);
        wallRun({fx1 - 4, 0, fz0}, false, fz1 - fz0);
        wallRun({fx0, 0, fz1 - 4}, true, fx1 - fx0);
    }
    // --- Orchard on one side of the house, the old field with the scarecrow behind it.
    {
        const LeafTones tones{c.mats.id("oak_leaves_dark"), c.mats.id("oak_leaves"), c.mats.id("oak_leaves_light")};
        const float side = bo.x > 0 ? -1.0f : 1.0f; // away from the barn
        for (int i = 0; i < 2; ++i) // old orchard rows, some trees gone
            for (int j = 0; j < 4; ++j) {
                if (rng.chance(0.25f)) continue;
                const vec3 p(side * (98.0f + i * 28.0f + rng.range(-3.0f, 3.0f)), 0.0f, o.z - 28.0f + j * 30.0f + rng.range(-4.0f, 4.0f));
                appleTree(b, rng, p, tones, bark, apple);
            }
        scarecrow(b, rng, vec3(rng.range(-40.0f, 40.0f), 0.0f, rng.range(70.0f, 110.0f)), frame, thatch, thatchDark, sack, coat);
    }
    // Wildflowers all over: poppies, cornflowers, chamomile in loose drifts, tall stems along the walls.
    for (int k = 0; k < 900; ++k) {
        const ivec3 p(rng.rangeInt(-150, 150), 0, rng.rangeInt(o.z - 50, 145));
        const float drift = valueNoise3(vec3(p.x * 0.03f, 0, p.z * 0.03f), seed + 6);
        if (drift < 0.0f) continue;
        if (b.get(p) != AIR || b.get(p + ivec3(0, -1, 0)) != AIR) continue; // not on walls, floors or cobbles
        const int h = rng.rangeInt(2, 5);
        for (int y = 0; y < h; ++y) b.set(p + ivec3(0, y, 0), stem);
        b.set(p + ivec3(0, h, 0), flowers[static_cast<int>((drift * 7.0f + k % 2)) % 3]);
    }
    return b.build();
}

const std::unordered_map<std::string, GenFn>& registry() {
    static const std::unordered_map<std::string, GenFn> r = {
        {"tree_broadleaf", treeBroadleaf}, {"tree_veteran", treeVeteran}, {"tree_conifer_veteran", treeConiferVeteran}, {"tree_conifer", treeConifer}, {"tree_birch", treeBirch},
        {"tree_acacia", treeAcacia},       {"bush", bush},                {"rock", rock},
        {"house", house},                  {"well", well},                {"lamp_post", lampPost},
        {"tower", tower},                  {"stone_circle", stoneCircle}, {"ruins", ruins},
        {"tree_pine", treePine},           {"fern", fern},                {"fallen_log", fallenLog},
        {"stump", stump},                  {"twigs", twigs},              {"pebbles", pebbles},
        {"mushrooms", mushrooms},          {"flower_clump", flowerClump}, {"fairy_ring", fairyRing},
        {"anthill", anthill},              {"molehill", molehill},        {"tree_willow", treeWillow},
        {"wall_ruin", wallRuin},           {"ruin_small", ruinSmall},
        {"reeds", reeds},                  {"lily_pads", lilyPads},       {"waterweed", waterweed},
        {"shells", shells},                {"snag", snag},
        {"tor", tor},                      {"basalt_columns", basaltColumns},
        {"erratic", erratic},              {"rock_arch", rockArch},       {"rock_needle", rockNeedle},
        {"hunting_stand", huntingStand},   {"charcoal_site", charcoalSite},
        {"hermitage", hermitage},          {"farmstead", farmstead},
        {"krummholz", krummholz},
    };
    return r;
}

} // namespace kit

VoxelModel generate(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                    float voxelSize) {
    auto it = kit::registry().find(name);
    if (it == kit::registry().end()) {
        if (const kit::GenFn fn = kit::ruinGenerator(name)) { // ruins and traces of the past (RuinModels.cpp, D-G35)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::caveGenerator(name)) { // traces in caves (CaveModels.cpp, D-H13)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::trailGenerator(name)) { // signs on the way to the wonders (TrailModels.cpp, D-H30)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::junglePlantGenerator(name)) { // plants of the wet tropics (JunglePlants.cpp, D-G43)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::wildPlantGenerator(name)) { // herbs, brambles, burrows of small spots (WildPlants.cpp, D-G44)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::subtropicPlantGenerator(name)) { // humid subtropics (SubtropicPlants.cpp, D-G46)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::riverPlantGenerator(name)) { // river mouths and tropical rivers (RiverPlants.cpp, D-G47)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::dryPlantGenerator(name)) { // badlands, cold deserts, lava (DryPlants.cpp, D-G49)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::hillPlantGenerator(name)) { // crests and rare places (HillPlants.cpp, D-G50)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::fortGenerator(name)) { // FortModels.cpp, D-G55
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::rarePlantGenerator(name)) { // rare places (RarePlants.cpp, D-G53)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        if (const kit::GenFn fn = kit::warmPlantGenerator(name)) { // plants of the warm climates (WarmPlants.cpp, D-G42)
            kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
            return fn(ctx);
        }
        VoxelModel uw; // aquatic flora and finds (UnderwaterFlora.cpp, D-U4)
        if (generateUnderwater(name, rng, mats, params, voxelSize, uw)) return uw;
        throw std::runtime_error("Unknown structure generator: " + name);
    }
    kit::Ctx ctx{rng, mats, params, 0.1f / voxelSize};
    return it->second(ctx);
}

} // namespace vox::generators
