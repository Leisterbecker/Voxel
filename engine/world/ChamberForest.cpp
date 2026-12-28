// The petrified forest (D-H35): once this was the surface. Ash buried a wood, its trees turned to agate, and the cave has
// laid them bare again: trunks up to the ceiling or thrown over by the blast, amber on their bark, ferns printed in the old
// ground, the tracks of something large. Frame see CaveChambers.hpp, voxels.
#include "world/ChamberKit.hpp"

namespace vox::chamber {
namespace {
float forestFloor(const CaveChamber& c, float x, float z) {
    const float e = outline(c, x, z), way = (1.0f - glm::smoothstep(18.0f, 44.0f, std::abs(z))) * (1.0f - glm::smoothstep(-c.half.x + 20.0f, -c.half.x + 64.0f, x)); // level at the entrance
    const float hills = 5.0f * (flatNoise(x, z, 46.0f, c.seed + 2) + 0.4f) + 1.2f * flatNoise(x, z, 14.0f, c.seed + 3), bank = 15.0f * glm::smoothstep(0.7f, 1.0f, e);
    return (1.0f - way) * std::max(hills + bank, 0.0f);
}
// Along the middle of the hall something with three toes went by.
float trackZ(const CaveChamber& c, float x) { return 13.0f * std::sin(x * 0.021f + static_cast<float>(c.seed & 7)) * glm::smoothstep(-c.half.x + 20.0f, -c.half.x + 90.0f, x); }
bool footprint(const CaveChamber& c, float x, float z) {
    if (std::abs(x) > 0.8f * c.half.x || std::abs(z) > 34.0f) return false;
    const float n = std::floor(x / 23.0f), mid = (n + 0.5f) * 23.0f, side = pmod(n, 2.0f) < 1.0f ? 1.0f : -1.0f;
    const vec2 p(x - mid, z - trackZ(c, mid) - side * 6.5f);
    if (len(p.x + 1.5f, p.y) < 3.0f) return true;
    for (const float a : {-0.6f, 0.0f, 0.6f}) {
        const vec2 d(std::cos(a), std::sin(a));
        const float t = std::clamp(glm::dot(p, d), 0.0f, 7.5f);
        if (len(p.x - d.x * t, p.y - d.y * t) < 1.7f - 0.13f * t) return true;
    }
    return false;
}
constexpr float NEST_R = 15.0f;
vec2 nestAt(const CaveChamber& c) { return {0.5f * c.half.x, (c.seed & 1 ? 0.55f : -0.55f) * c.half.z}; }

// Across a trunk: rho = distance from its axis, r = its radius there, along = coordinate on it.
MaterialId trunkSection(float rho, float r, float angle, float along, bool end, u64 seed, const ForestStyle& m) {
    const float ridge = valueNoise3(vec3(angle * r * 0.55f, along * 0.09f, 0.5f), seed);              // long ridges
    const float bare = valueNoise3(vec3(angle * 1.9f, along * 0.045f, 7.5f), seed + 1);                // here the bark has come off
    const float skin = r - (bare > 0.04f ? 2.2f : ridge < -0.25f ? 1.0f : 0.0f);
    if (rho >= skin) return KEEP;
    if (bare <= 0.04f && rho > r - 2.2f) {
        const float turn = angle * r;
        const vec2 g(std::floor(turn / 9.0f), std::floor(along / 13.0f)), in(turn - (g.x + 0.5f) * 9.0f, along - (g.y + 0.35f) * 13.0f);
        if (const float d = dice(i64(g.x), i64(g.y), 3, seed); d < 0.1f && len(in.x, in.y * (in.y > 0.0f ? 0.4f : 1.0f)) < 1.0f + 14.0f * d) return m.amber; // drops of resin, drawn out upwards
        return ridge > 0.05f ? m.bark : m.barkDark;
    }
    const float wave = 0.16f * valueNoise3(vec3(rho * std::cos(angle), rho * std::sin(angle), along * 0.25f) / 5.0f, seed + 2), t = rho / r + wave;
    if (t < 0.3f) { // the heart: quartz, hollow at some of the ends
        if (end && t < 0.2f && (seed & 3) != 0) return KEEP;
        return (seed & 3) != 0 && t > 0.2f ? m.druse : m.quartz;
    }
    const float ring = t * r * 0.62f + 2.0f * wave;
    return m.agate[static_cast<size_t>(pmod(std::floor(ring) * 2.0f + (dice(i64(std::floor(ring)), 0, 4, seed) < 0.4f ? 1.0f : 0.0f), 5.0f))];
}
} // namespace

float forestAir(const CaveChamber& c, vec3 q) {
    const float neck = neckAir(c, q, 13.0f, 27.0f), e = outline(c, q.x, q.z);
    if (e > 1.35f || q.y > c.half.y + 14.0f) return neck;
    const float ceiling = std::sqrt(e * e * e + sq(std::max(q.y, 0.0f) / c.half.y));
    const float rough = 5.0f * noise(q, 23.0f, c.seed + 5) + 1.5f * noise(q, 6.0f, c.seed + 6);
    return std::max(neck, std::min((1.0f - ceiling) * c.half.y + rough, q.y - forestFloor(c, q.x, q.z)));
}

ForestLayout layForest(const CaveChamber& c) {
    ForestLayout l;
    Rng rng(hashCombine(c.seed, 0xF0E5));
    const bool blown = c.state == 1;
    const float wind = rng.range(-0.5f, 0.5f) + (rng.uniform() < 0.5f ? PI * 0.5f : -PI * 0.5f); // all of them fell the same way
    const vec2 nest = nestAt(c);
    std::vector<vec3> taken; // x, z, radius
    const int want = blown ? 17 : 20;
    for (int i = 0; i < 400 && l.n < want; ++i) {
        const bool lies = l.n < (blown ? 10 : 4) && i < 250;
        const vec2 p(rng.range(-0.86f, 0.88f) * c.half.x, rng.range(-0.88f, 0.88f) * c.half.z);
        const float r = lies ? rng.range(6.0f, 11.0f) : rng.range(6.5f, 14.0f);
        if (outline(c, p.x, p.y) > 0.9f) continue;
        ForestLayout::Trunk t;
        t.r = r, t.kind = lies, t.seed = rng.next() >> 8;
        auto clear = [&](vec2 at, float gap) { // of the way in, the tracks, the nest and the others
            if (std::abs(at.y - trackZ(c, at.x)) < gap + 15.0f || len(at.x - nest.x, at.y - nest.y) < gap + NEST_R + 4.0f) return false;
            return std::none_of(taken.begin(), taken.end(), [&](vec3 o) { return len(at.x - o.x, at.y - o.y) < gap + o.z + 7.0f; });
        };
        if (!lies) {
            if (!clear(p, r * 1.5f)) continue;
            const float floor = forestFloor(c, p.x, p.y);
            const bool broken = blown || rng.uniform() < 0.35f;
            const float tall = broken ? rng.range(18.0f, blown ? 52.0f : 85.0f) : c.half.y + 26.0f;
            const float a = blown ? wind : rng.range(0.0f, 2.0f * PI), lean = blown ? 0.12f : 0.06f;
            t.a = vec3(p.x, floor - 5.0f, p.y), t.b = t.a + vec3(std::cos(a) * lean, 1.0f, std::sin(a) * lean) * (tall + 5.0f);
            t.reach = broken ? 1.0f : 0.0f; // 1: ends in splinters
            taken.push_back({p.x, p.y, r * 1.5f});
        } else {
            const float a = blown ? wind + rng.range(-0.16f, 0.16f) : rng.range(0.0f, 2.0f * PI), length = rng.range(60.0f, 120.0f);
            const vec2 d(std::cos(a), std::sin(a)), e = p + d * length;
            bool ok = outline(c, e.x, e.y) < 0.92f;
            for (float s = 0.0f; s <= 1.0f && ok; s += 0.1f) ok = clear(p + d * (length * s), r + 2.0f);
            if (!ok) continue;
            t.a = vec3(p.x, forestFloor(c, p.x, p.y) + 0.45f * r, p.y), t.b = vec3(e.x, forestFloor(c, e.x, e.y) + 0.35f * r, e.y);
            t.reach = 0.0f;
            for (float s = 0.0f; s <= 1.0f; s += 0.12f) taken.push_back({p.x + d.x * length * s, p.y + d.y * length * s, r});
        }
        l.trunk[l.n++] = t;
    }
    return l;
}

MaterialId forestAt(const CaveChamber& c, const ForestLayout& l, vec3 q, const ForestStyle& m) {
    const u64 s = c.seed;
    for (int i = 0; i < l.n; ++i) {
        const ForestLayout::Trunk& t = l.trunk[i];
        const vec3 d = t.b - t.a, p = q - t.a;
        const float far = glm::length(d), at = glm::dot(p, d) / far;
        if (at < -2.0f || at > far + 2.0f) continue;
        const vec3 dir = d / far;
        vec3 off = p - dir * at;
        const float rho0 = glm::length(off);
        if (rho0 > t.r * 2.6f) continue;
        const vec3 u = t.kind ? glm::normalize(glm::cross(dir, vec3(0, 1, 0))) : vec3(1, 0, 0), w = t.kind ? glm::cross(dir, u) : vec3(0, 0, 1);
        if (!t.kind) {
            // Standing: roots spread at the foot, splinters where it broke.
            const float angle = std::atan2(glm::dot(off, w), glm::dot(off, u)), up = std::max(at - 5.0f, 0.0f);
            const float lobes = 0.5f + 0.5f * std::cos(angle * 5.0f + static_cast<float>(t.seed & 15) + 0.7f * std::sin(angle * 2.0f));
            const float r = t.r * (1.0f - 0.25f * at / (c.half.y + 30.0f) + (0.3f + 1.1f * lobes * lobes) * std::exp(-up / (0.55f * t.r)));
            bool end = false;
            if (t.reach > 0.0f) {
                const float top = far - 9.0f + 9.0f * valueNoise3(vec3(off.x, 0.5f, off.z) / 3.5f, t.seed + 5) + 5.0f * off.x / t.r;
                if (at > top) continue;
                end = at > top - 7.0f;
            }
            if (const MaterialId v = trunkSection(rho0, r, angle, at, end, t.seed, m); v != KEEP) return v;
            // Shelves of luminous fungus, one above the other on one side of every other trunk.
            if ((t.seed >> 5) % 5 < 3 && at > 9.0f && at < 62.0f && at < far - 12.0f) {
                const float n = std::floor(at / 8.0f), size = (0.3f + 0.5f * dice(i64(n), 5, 6, t.seed)) * std::min(t.r, 11.0f);
                const float a = static_cast<float>(t.seed & 63) * 0.1f + 2.6f * dice(i64(n), 6, 6, t.seed), in = pmod(at + 3.0f * dice(i64(n), 8, 6, t.seed), 8.0f);
                const vec2 p2(glm::dot(off, u) - std::cos(a) * r, glm::dot(off, w) - std::sin(a) * r);
                if (dice(i64(n), 7, 6, t.seed) < 0.6f && in < 2.5f && len(p2.x, p2.y) < size - (in < 1.0f ? 1.5f : 0.0f)) return in < 1.0f ? m.fern : m.lichen;
            }
            // Stubs of branches.
            for (int k = 0; k < 4; ++k) {
                const float h = 34.0f + 19.0f * static_cast<float>(k) + 9.0f * dice(k, 0, 6, t.seed), a = 2.4f * static_cast<float>(k) + 6.0f * dice(k, 1, 6, t.seed);
                if (h > far - 16.0f || std::abs(at - h) > 14.0f) continue;
                const vec3 out(std::cos(a), 0.45f, std::sin(a)), from = t.a + dir * h;
                float along = 0.0f;
                const float size = t.r * 0.32f;
                if (limb(q, from, from + out * (t.r * (1.4f + 0.7f * dice(k, 2, 6, t.seed))), size, size * 0.8f, &along) < 0.0f && along < 0.99f) return along > 0.93f ? m.agate[1] : noise(q, 3.0f, t.seed) > 0.0f ? m.bark : m.barkDark;
            }
        } else {
            // Lying: broken into drums, as if sawn, each a little out of line.
            const float size = 17.0f + static_cast<float>(t.seed % 7), n = std::floor(at / size), in = pmod(at, size), gap = 1.0f + 2.5f * dice(i64(n), 1, 7, t.seed);
            if (at < 0.0f || at > far || in < gap || dice(i64(n), 4, 7, t.seed) < 0.08f) continue;
            off -= (u * (dice(i64(n), 2, 7, t.seed) - 0.5f) * 3.4f + w * (dice(i64(n), 3, 7, t.seed) - 0.5f) * 1.6f);
            const float rho = glm::length(off), angle = std::atan2(glm::dot(off, w), glm::dot(off, u)), r = t.r * (1.05f - 0.25f * at / far);
            const bool end = in < gap + 6.0f || in > size - 5.0f;
            if (const MaterialId v = trunkSection(rho, r, angle, at, end, t.seed + static_cast<u64>(n) * 4, m); v != KEEP) return v;
        }
    }
    const float F = forestFloor(c, q.x, q.z), y = q.y - F;
    if (y < 0.0f || y > 26.0f || q.x < -c.half.x + 8.0f) return KEEP;
    // Nest with eggs, one of them empty.
    if (const vec2 p = vec2(q.x, q.z) - nestAt(c); len(p.x, p.y) < NEST_R + 1.0f) {
        const float d = len(p.x, p.y), rim = 6.0f * std::max(1.0f - std::abs(d - 11.5f) / 4.0f, 0.0f) + 0.8f * flatNoise(q.x, q.z, 3.0f, s + 11);
        if (y < rim) return noise(q, 2.5f, s + 12) > 0.1f ? m.nest : m.soilDark;
        for (int k = 0; k < 6; ++k) {
            const float a = 1.05f * static_cast<float>(k);
            const vec3 at(k ? 5.4f * std::cos(a) : 0.0f, 2.4f, k ? 5.4f * std::sin(a) : 0.0f), e(p.x - at.x, y - at.y, p.y - at.z);
            const float shell = glm::length(e / vec3(2.5f, 3.6f, 2.5f));
            if (shell < 1.0f && (k != 2 || (y < 3.2f + 0.9f * std::sin(q.x * 2.0f) && shell > 0.6f))) return m.egg;
        }
        return KEEP;
    }
    // A rib cage by the wall, sunk halfway into the ground.
    {
        const vec2 at(0.15f * c.half.x, (c.seed & 1 ? -0.68f : 0.68f) * c.half.z);
        const vec3 p(q.x - at.x, y, q.z - at.y);
        if (std::abs(p.x) < 34.0f && std::abs(p.z) < 15.0f) {
            const float taper = 1.0f - sq(p.x / 36.0f), R = 13.0f * std::sqrt(std::max(taper, 0.0f));
            if (std::abs(p.x) < 27.0f && pmod(p.x, 6.0f) < 1.8f && std::abs(len(p.z, p.y * 0.85f) - R) < 1.0f && dice(cellOf(p.x, 6.0f), p.z > 0.0f, 13, s) < 0.8f) return m.bone;
            if (std::abs(p.z) < 1.4f && std::abs(p.y - R * 1.17f) < 1.5f && pmod(p.x, 4.0f) < 3.0f) return m.bone;
        }
    }
    // Loose pieces of agate, stone mushrooms.
    if (y < 9.0f && !footprint(c, q.x, q.z)) {
        const float cell = 12.0f;
        const vec2 g = glm::floor(vec2(q.x, q.z) / cell), at = (g + 0.3f + 0.4f * vec2(dice(i64(g.x), i64(g.y), 14, s), dice(i64(g.x), i64(g.y), 15, s))) * cell;
        const float k = dice(i64(g.x), i64(g.y), 16, s), d = len(q.x - at.x, q.z - at.y);
        if (std::abs(at.y - trackZ(c, at.x)) < 13.0f) return KEEP;
        if (k < 0.16f) {
            const float r = 1.5f + 14.0f * k;
            if (std::max(d, std::abs(q.x - at.x) + 0.6f * std::abs(q.z - at.y)) < r && y < 0.9f * r) return m.agate[static_cast<size_t>(pmod(std::floor(y + d), 5.0f))];
        } else if (k > 0.91f) {
            const float h = 4.0f + 55.0f * (k - 0.91f);
            if (y < h && d < (y > h - 2.0f ? 0.55f * h : 0.8f)) return y > h - 2.0f ? (k > 0.94f ? m.lichen : m.leaf) : m.fern;
        }
    }
    return KEEP;
}

MaterialId forestGround(const CaveChamber& c, vec3 q, float air, float step, const ForestStyle& m) {
    if (q.x < -c.half.x - 4.0f || air < -std::max(4.0f, step)) return KEEP;
    const u64 s = c.seed;
    const float F = forestFloor(c, q.x, q.z), depth = F - q.y;
    if (depth > 0.0f && outline(c, q.x, q.z) < 1.02f) { // the ground of that wood
        if (depth < 1.6f && std::abs(q.x) < 0.8f * c.half.x && footprint(c, q.x, q.z)) return AIR;
        if (depth < 3.0f && footprint(c, q.x, q.z)) return m.soilDark;
        if (depth < 1.01f) {
            const float cell = 27.0f; // fronds of ferns, pressed flat
            const vec2 g = glm::floor(vec2(q.x, q.z) / cell);
            if (dice(i64(g.x), i64(g.y), 41, s) < 0.4f) {
                const float a = 2.0f * PI * dice(i64(g.x), i64(g.y), 42, s);
                const vec2 p = vec2(q.x, q.z) - (g + 0.5f) * cell, d(std::cos(a), std::sin(a));
                const float u = glm::dot(p, d) + 11.0f, v = -p.x * d.y + p.y * d.x + 0.02f * sq(u - 11.0f) - 1.2f, wide = 7.5f * std::sin(std::clamp(u / 23.0f, 0.0f, 1.0f) * PI * 0.8f + 0.5f);
                if (u > 0.0f && u < 22.0f && (std::abs(v) < 0.7f || (std::abs(v) < wide && pmod(u - 0.8f * std::abs(v), 3.4f) < 1.5f))) return m.fern;
            }
            const float n = flatNoise(q.x, q.z, 9.0f, s + 43) + 0.5f * flatNoise(q.x, q.z, 3.0f, s + 44);
            return n > 0.35f ? m.leaf : n < -0.45f ? m.soilDark : m.soil;
        }
        return depth < 5.0f ? m.soilDark : KEEP;
    }
    // Walls: soil below, a seam of coal, then the falls of ash one above the other.
    const float y = q.y + 5.0f * flatNoise(q.x, q.z, 60.0f, s + 45) + 1.0f * noise(q, 8.0f, s + 46);
    if (y < 14.0f) return noise(q, 7.0f, s + 47) > 0.25f ? m.soilDark : m.soil;
    if (y < 18.0f) return m.coal;
    if (y > 21.0f && y < 30.0f && std::abs(y - 25.5f) < 13.0f * noise(q * vec3(1.0f, 0.5f, 1.0f), 17.0f, s + 49) - 1.5f) return m.amber; // the resin of the whole wood ran together here
    if (y > 44.0f) // hollows in the ash, full of crystals
        if (const float n = noise(q, 13.0f, s + 50); n > 0.48f) return n > 0.58f && noise(q, 2.6f, s + 51) > -0.25f ? m.druse : m.quartz;
    const float n = std::floor(y / 6.0f), k = dice(i64(n), 0, 48, s);
    return pmod(y, 6.0f) < 1.0f ? m.tuffDark : k < 0.3f ? m.tuffPale : k < 0.45f ? m.tuffDark : m.tuff;
}

// The stone still settles under the weight above it: trunks creak, ash trickles from the roof, drops fall on what lies about.
void forestVoices(const CaveChamber& c, const ForestStyle& m, std::vector<ChamberVoice>& out) {
    using V = ChamberVoice::Kind;
    const ForestLayout l = layForest(c);
    const auto free = [&](vec3 q) { return forestAir(c, q) > 1.0f && forestAt(c, l, q, m) == KEEP; };
    const auto stone = [&](vec3 q) { const MaterialId v = forestAt(c, l, q, m); return v != KEEP && v != AIR; };
    int creaks = 0, drips = 0;
    for (int i = 0; i < l.n; ++i) {
        const ForestLayout::Trunk& t = l.trunk[i];
        const bool lies = t.kind == 1;
        if (lies ? drips >= 6 : creaks >= 5) continue;
        const float tall = std::max(t.b.y - t.a.y, 1.0f);
        for (int k = 0; k < 8; ++k) { // broken trunks have gaps: until there is stone
            const vec3 on = glm::floor(glm::mix(t.a, t.b, lies ? 0.15f + 0.7f * dice(i, k, 62, c.seed) : std::min(22.0f / tall, 0.7f) - 0.06f * static_cast<float>(k))) + 0.5f;
            if (!stone(on)) continue;
            // Trunks creak on the side towards the middle of the hall, drops fall on top of what lies about.
            const vec3 to = lies ? vec3(0, 1, 0) : std::abs(on.x) > std::abs(on.z) ? vec3(on.x > 0.0f ? -1 : 1, 0, 0) : vec3(0, 0, on.z > 0.0f ? -1 : 1);
            vec3 at = on;
            for (int n = 0; n < 40 && !free(at); ++n) at += to;
            if (!free(at) || !stone(at - to)) continue;
            addVoice(c, out, lies ? V::DripStone : V::Creak, at, at - to, 0, lies ? 0.5f : (t.r - 6.0f) / 8.0f);
            ++(lies ? drips : creaks);
            break;
        }
    }
    int falls = 0;
    for (int i = 0; i < 20 && falls < 3; ++i) {
        const float x = (dice(i, 0, 63, c.seed) - 0.5f) * 1.4f * c.half.x, z = (dice(i, 1, 63, c.seed) - 0.5f) * 1.4f * c.half.z;
        const vec3 at(x, forestFloor(c, x, z) + 3.0f, z);
        if (!free(at)) continue;
        vec3 roof = at;
        while (roof.y < c.half.y + 30.0f && forestAir(c, roof) > 0.0f) roof.y += 1.0f;
        if (roof.y >= c.half.y + 30.0f) continue;
        addVoice(c, out, V::Ash, at, roof + vec3(0, 1, 0), 0, 0.5f);
        ++falls;
    }
}
} // namespace vox::chamber
