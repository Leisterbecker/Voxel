// Ruins and traces of the past (D-G35): castle ruin, chapel with graveyard, water mill, burial mounds, dolmens, standing
// stones, a collapsed mine adit, a woodcutters' camp, wayside crosses, shepherds' huts. Composed models like the
// handmade places of D-G15: front = -Z, anchor = the levelled ground at the centre, ground paint at y = -1
// (replaceSolid), foundations reach below. Masonry uses stone / stone_dark / stone_light, which "localRock" replaces by
// the rock of the region when stamping: a castle on red sandstone is red.
#include "world/GeneratorKit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace vox::generators::kit {

namespace {

ivec3 fl(vec3 p) { return ivec3(glm::floor(p)); }
int fdiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
float smooth01(float t) { return t = glm::clamp(t, 0.0f, 1.0f), t * t * (3.0f - 2.0f * t); }

struct Masonry {
    MaterialId main, dark, light;
    u64 seed;
    // Coursed blocks: rows of 3, staggered stones of 4-7, a few dark and light ones.
    MaterialId at(int along, int y, int depth = 0) const {
        const int row = fdiv(y, 3);
        const int off = static_cast<int>(hash3(row, 0, 7, seed) % 6);
        const u64 h = hash3(row, fdiv(along + off, 5 + static_cast<int>(row & 1)), fdiv(depth, 5), seed);
        // Single odd stones, more dark ones in weathered zones.
        const float weather = 0.5f + 0.5f * valueNoise3(vec3(along * 0.04f, y * 0.05f, 0.5f), seed);
        const float f = hashToFloat(h);
        return f < 0.03f + 0.22f * weather * weather ? dark : f > 0.9f ? light : main;
    }
};

Masonry masonry(Ctx& c) {
    return {c.mat("stone", "stone"), c.mat("stoneAlt", "stone_dark"), c.mat("stoneLight", "stone_light"), c.rng.next()};
}

WallStyle fieldStones(const Masonry& ms, Ctx& c) {
    WallStyle ws;
    ws.stones[0] = ms.main, ws.stones[1] = ms.dark, ws.stones[2] = ms.light;
    ws.moss = c.mat("moss", "moss");
    ws.vine = c.mat("vine", "vine");
    ws.mossAmount = 0.45f, ws.vineChance = 0.08f;
    return ws;
}

// Height profile of a broken wall: long stretches at full height, collapsed ones between, steps of whole courses.
float broken(float t, float lo, float hi, float scale, u64 seed) {
    const float n = 0.5f + 0.75f * valueNoise3(vec3(t / scale, 0.5f, 0.5f), seed) + 0.12f * valueNoise3(vec3(t * 0.21f, 7.5f, 0.5f), seed);
    return std::floor(glm::mix(lo, hi, smooth01((n - 0.12f) / 0.7f)) / 3.0f) * 3.0f + (hashToFloat(hash2(static_cast<i64>(std::floor(t / 5.0f)), 3, seed)) < 0.4f ? 1.0f : 0.0f);
}

bool pointedArch(float u, float y, float half, float y0, float spring) {
    if (y < y0 || std::abs(u) > half) return false;
    if (y <= spring) return true;
    const float a = std::abs(u) + half;
    return a * a + (y - spring) * (y - spring) < 4.0f * half * half;
}

// Straight masonry wall between two points of the ground plan. top(t) = height at t units from `a`, open(t, y) = gap.
template <class Top, class Open>
void wallRun(ModelBuilder& b, vec2 a, vec2 e, float half, int bottom, const Masonry& ms, Top&& top, Open&& open) {
    const float len = glm::length(e - a);
    const vec2 d = (e - a) / len, n(-d.y, d.x);
    const ivec2 lo(glm::floor(glm::min(a, e) - half - 1.0f)), hi(glm::ceil(glm::max(a, e) + half + 1.0f));
    for (int z = lo.y; z <= hi.y; ++z)
        for (int x = lo.x; x <= hi.x; ++x) {
            const vec2 p = vec2(x + 0.5f, z + 0.5f) - a;
            const float t = glm::dot(p, d), s = glm::dot(p, n);
            if (std::abs(s) > half || t < -half || t > len + half) continue;
            const int h = static_cast<int>(top(t));
            for (int y = bottom; y < h; ++y)
                if (y < 0 || !open(t, static_cast<float>(y) + 0.5f)) b.set({x, y, z}, ms.at(static_cast<int>(std::floor(t)), y, static_cast<int>(s + half)));
        }
}
constexpr auto closed = [](float, float) { return false; };

// Fallen stones: single blocks and a heap, half sunk into the ground.
void debris(ModelBuilder& b, Rng& rng, vec3 at, float spread, int count, const Masonry& ms) {
    for (int i = 0; i < count; ++i) {
        const float r = spread * std::sqrt(rng.uniform()), a = rng.range(0.0f, 2.0f * PI);
        const vec3 p = at + vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
        const float s = rng.range(1.0f, 3.0f) * (1.2f - 0.6f * r / spread);
        const float pile = std::max(0.0f, 1.0f - r / spread) * spread * 0.22f * std::clamp(static_cast<float>(count) / spread - 0.9f, 0.0f, 1.0f);
        const float u = rng.uniform();
        b.blob(p + vec3(0, pile * rng.uniform(), 0), vec3(s * 1.25f, s * 0.8f, s), u < 0.25f ? ms.dark : u < 0.45f ? ms.light : ms.main, 0.2f, 0.5f, rng.next(), true);
    }
}

// A young tree that found its way into the ruin: slightly bent stem, a few leaf lobes.
void selfSownTree(ModelBuilder& b, Rng& rng, vec3 at, float h, MaterialId bark, const LeafTones& tones) {
    const vec3 top = at + vec3(rng.range(-0.15f, 0.15f) * h, h * 0.7f, rng.range(-0.15f, 0.15f) * h);
    b.capsule(at - vec3(0, 4, 0), top, h * 0.028f + 0.6f, 0.8f, bark);
    FoliageStyle st;
    st.puffR = vec2(2.6f, 4.4f);
    const int n = 5 + static_cast<int>(h / 18.0f);
    for (int k = 0; k < n; ++k) {
        const float a = k * 2.4f + rng.range(-0.4f, 0.4f), up = static_cast<float>(k) / static_cast<float>(n);
        const float r = h * 0.2f * (1.1f - up);
        const vec3 c = vec3(glm::mix(at.x, top.x, 0.5f + up * 0.5f), at.y + h * (0.55f + 0.42f * up), glm::mix(at.z, top.z, 0.5f + up * 0.5f)) +
                       vec3(std::cos(a) * r, 0.0f, std::sin(a) * r);
        b.capsule(glm::mix(at, top, 0.45f + 0.5f * up), c, 0.9f, 0.5f, bark, true);
        drawLobe(b, rng, {c, h * rng.range(0.13f, 0.18f)}, vec3(std::cos(a), 0.3f, std::sin(a)), up, tones, st);
    }
}

void shrub(ModelBuilder& b, Rng& rng, vec3 at, float r, const LeafTones& tones) {
    FoliageStyle st;
    st.puffR = vec2(1.8f, 3.2f);
    st.puffsPerLobe = 9;
    for (int k = 0; k < 3; ++k)
        drawLobe(b, rng, {at + vec3(rng.range(-0.6f, 0.6f) * r, r * rng.range(0.4f, 0.9f), rng.range(-0.6f, 0.6f) * r), r * rng.range(0.6f, 0.9f)},
                 vec3(0, 1, 0), 0.4f, tones, st);
}

LeafTones wildLeaves(Ctx& c) { return {c.mats.id("oak_leaves_dark"), c.mats.id("bush_leaves"), c.mats.id("oak_leaves_light")}; }

// Grass, herbs and flowers in drifts on free ground of the plan.
template <class Free> void meadow(ModelBuilder& b, Rng& rng, Ctx& c, ivec2 lo, ivec2 hi, int count, u64 seed, Free&& free) {
    const MaterialId blades[3] = {c.mats.id("grass_blade"), c.mats.id("grass_blade_dark"), c.mats.id("grass_blade_light")};
    const MaterialId blooms[4] = {c.mats.id("flower_white"), c.mats.id("flower_yellow"), c.mats.id("flower_purple"), c.mats.id("fireweed")};
    for (int i = 0; i < count; ++i) {
        const ivec3 p(rng.rangeInt(lo.x, hi.x), 0, rng.rangeInt(lo.y, hi.y));
        const float drift = valueNoise3(vec3(p) * 0.045f, seed);
        if (drift < -0.25f || b.get(p) != AIR || b.get(p - ivec3(0, 1, 0)) != AIR || !free(p)) continue;
        const int h = rng.rangeInt(2, drift > 0.35f ? 7 : 4);
        const MaterialId m = blades[rng.next() % 3];
        for (int y = 0; y < h; ++y) b.set(p + ivec3(0, y, 0), m);
        if (h > 3 && rng.chance(0.3f)) b.set(p + ivec3(0, h, 0), blooms[static_cast<int>(hash3(fdiv(p.x, 24), 0, fdiv(p.z, 24), seed) % 4)]);
    }
}

// ---------------------------------------------------------------------------- castle
// Hill castle: a polygonal curtain wall with wall-walk, battlements and a breach, a gatehouse to the front, one or two
// shell towers, the keep (round or square, one side fallen), the hall with gothic windows, a well, trees in the yard.
VoxelModel castleRuin(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId timber = c.mat("timber", "timber_dark"), iron = c.mat("iron", "iron_dark"), cobble = c.mat("cobble", "cobblestone");
    const float R = rng.range(140.0f, 168.0f);
    ModelBuilder b({-196, -36, -204}, {197, 312, 197}, c.scale);
    const u64 seed = rng.next();
    // --- Curtain wall. Edge 0 faces the front and holds the gate.
    const int n = rng.rangeInt(6, 8);
    std::vector<vec2> v;
    for (int i = 0; i < n; ++i) {
        const float a = -PI * 0.5f + (static_cast<float>(i) - 0.5f) * 2.0f * PI / n + (i > 1 ? rng.range(-0.13f, 0.13f) : 0.0f);
        v.push_back(vec2(std::cos(a), std::sin(a)) * R * (i > 1 ? rng.range(0.84f, 1.08f) : 1.0f));
    }
    const int breach = rng.rangeInt(2, n - 2);
    const float wallH = rng.range(66.0f, 84.0f);
    for (int i = 0; i < n; ++i) {
        const vec2 a = v[i], e = v[(i + 1) % n];
        const float len = glm::length(e - a);
        const u64 ws = hashCombine(seed, static_cast<u64>(i));
        const auto top = [&](float t) {
            float h = broken(t, wallH * 0.38f, wallH * 1.12f, 46.0f, ws);
            if (i == breach) h = std::min(h, 4.0f + 0.034f * (t - len * 0.5f) * (t - len * 0.5f));
            if (i == 0) h = std::max(h, wallH * (0.55f + 0.2f * valueNoise3(vec3(t * 0.05f), ws)));
            return std::min(h, wallH);
        };
        const auto gate = [&](float t, float y) { return i == 0 && pointedArch(t - len * 0.5f, y, 13.0f, 0.0f, 20.0f); };
        wallRun(b, a, e, 7.0f, -32, ms, top, gate);
        // Parapet with merlons on the outer edge where the wall still has its height; arrow loops in every second merlon.
        const vec2 d = (e - a) / len;
        vec2 out(d.y, -d.x);
        if (glm::dot(out, a + e) < 0.0f) out = -out;
        wallRun(b, a + out * 5.0f, e + out * 5.0f, 2.0f, static_cast<int>(wallH), ms,
                [&](float t) { return top(t) < wallH - 0.5f ? 0.0f : wallH + (fdiv(static_cast<int>(t), 9) % 2 ? 4.0f : 12.0f); },
                [&](float t, float y) { return fdiv(static_cast<int>(t), 18) % 2 && static_cast<int>(t) % 9 == 4 && y < wallH + 9.0f; });
        if (i == breach) {
            const vec2 mid = (a + e) * 0.5f;
            debris(b, rng, vec3(mid.x, 0, mid.y) + vec3(out.x, 0, out.y) * 8.0f, 34.0f, 90, ms);
            debris(b, rng, vec3(mid.x, 0, mid.y) - vec3(out.x, 0, out.y) * 14.0f, 26.0f, 50, ms);
        } else {
            debris(b, rng, vec3(glm::mix(a.x, e.x, 0.3f), 0, glm::mix(a.y, e.y, 0.3f)) - vec3(out.x, 0, out.y) * 11.0f, 14.0f, 14, ms);
        }
    }
    // --- Round shell towers on some corners, open to the yard.
    const auto shell = [&](vec2 at, float r, float H, u64 s) {
        const vec2 in = -glm::normalize(at);
        for (int z = static_cast<int>(at.y - r); z <= static_cast<int>(at.y + r); ++z)
            for (int x = static_cast<int>(at.x - r); x <= static_cast<int>(at.x + r); ++x) {
                const vec2 q = vec2(x + 0.5f, z + 0.5f) - at;
                const float d = glm::length(q);
                if (d > r) continue;
                const float ang = std::atan2(q.y, q.x);
                const bool wall = d > r - 7.0f && glm::dot(q / std::max(d, 0.1f), in) < 0.72f;
                const int h = wall ? static_cast<int>(broken(ang * r, H * 0.5f, H, 26.0f, s)) : 0;
                for (int y = -32; y < h; ++y) {
                    const bool loop = y > 14 && (y / 34) % 1 == 0 && y % 34 > 14 && y % 34 < 25 && std::abs(std::fmod(ang + PI + (y / 34) * 0.4f, PI / 3.0f) - PI / 6.0f) < 1.1f / r;
                    if (!loop) b.set({x, y, z}, ms.at(static_cast<int>((ang + PI) * r), y, static_cast<int>(r - d)));
                }
            }
    };
    for (int i = 1, left = rng.rangeInt(1, 3); i < n && left > 0; i += rng.rangeInt(1, 2))
        if (i != breach && (i - 1) != breach) shell(v[i] * 0.98f, rng.range(20.0f, 26.0f), wallH * rng.range(1.15f, 1.5f), rng.next()), --left;
    // --- Gatehouse: two square towers beside the gate, a chamber over the arch, the teeth of the portcullis.
    const vec2 gm = (v[0] + v[1]) * 0.5f;
    for (const int s : {-1, 1}) {
        const vec2 at = gm + vec2(s * 26.0f, 2.0f);
        const float H = wallH * rng.range(0.9f, 1.45f);
        const u64 ts = rng.next();
        for (const auto& [p, q] : std::array<std::pair<vec2, vec2>, 4>{{{{-10, -10}, {10, -10}}, {{10, -10}, {10, 10}}, {{10, 10}, {-10, 10}}, {{-10, 10}, {-10, -10}}}})
            wallRun(b, at + p, at + q, 3.0f, -32, ms,
                    [&](float t) { return broken(t + p.x * 3.0f + p.y * 5.0f, H * 0.62f, H, 30.0f, ts); },
                    [&](float t, float y) { return std::abs(t - 10.0f) < 1.2f && std::fmod(y, 30.0f) > 14.0f && std::fmod(y, 30.0f) < 24.0f; });
    }
    for (int x = -12; x <= 12; x += 5) b.box(ivec3(static_cast<int>(gm.x) + x, 29 - rng.rangeInt(0, 6), static_cast<int>(gm.y)), ivec3(static_cast<int>(gm.x) + x, 46, static_cast<int>(gm.y)), iron);
    for (int z = static_cast<int>(gm.y) - 16; z < -20; ++z) // paved way through the gate into the yard
        for (int x = -9; x <= 9; ++x)
            if (valueNoise3(vec3(x * 0.2f, 0, z * 0.13f), seed + 5) > -0.1f + std::abs(x) * 0.03f) b.set({static_cast<int>(gm.x + std::sin(z * 0.03f) * 4.0f) + x, -1, z}, cobble);
    // --- Keep at the back, one side of the shaft fallen away.
    const float side = rng.chance(0.5f) ? -1.0f : 1.0f;
    const vec2 kc(side * 52.0f, 46.0f);
    {
        const bool round = rng.chance(0.5f);
        const float r = round ? rng.range(38.0f, 44.0f) : rng.range(33.0f, 38.0f), H = rng.range(225.0f, 290.0f), t = 11.0f;
        const float fa = rng.range(0.0f, 2.0f * PI);
        const vec2 fallen(std::cos(fa), std::sin(fa));
        const u64 ks = rng.next();
        for (int z = static_cast<int>(kc.y - r) - 1; z <= static_cast<int>(kc.y + r) + 1; ++z)
            for (int x = static_cast<int>(kc.x - r) - 1; x <= static_cast<int>(kc.x + r) + 1; ++x) {
                const vec2 q = vec2(x + 0.5f, z + 0.5f) - kc;
                const float d = round ? glm::length(q) : std::max(std::abs(q.x), std::abs(q.y));
                if (d > r) continue;
                const float ang = std::atan2(q.y, q.x);
                const float along = round ? (ang + PI) * r : (std::abs(q.x) > std::abs(q.y) ? q.y : q.x) + 200.0f;
                const float lost = smooth01((glm::dot(q, fallen) / r + 0.05f) / 0.9f);
                const float ragged = 9.0f * valueNoise3(vec3(q.x * 0.09f, 0.0f, q.y * 0.09f), ks);
                const int h = static_cast<int>(std::floor((glm::mix(H, H * 0.36f, lost) + ragged) / 3.0f)) * 3;
                for (int y = -32; y < h; ++y) {
                    const float inner = r - t + 1.5f * static_cast<float>(std::clamp(y / 44, 0, 4)); // set-back per storey carries the floors
                    if (y >= 0 && d < inner) {
                        if (y > 4 && y % 44 >= 41) { // floor beams, most of them gone
                            const int beam = fdiv(static_cast<int>(q.x + 200.0f), 9);
                            const float reach = hashToFloat(hash3(beam, y / 44, 1, ks)) * r * 1.5f;
                            if (static_cast<int>(q.x + 200.0f) % 9 < 3 && q.y + inner < reach) b.set({x, y, z}, timber);
                        }
                        continue;
                    }
                    const bool door = std::abs(q.x) < 5.0f && q.y < 0.0f && pointedArch(q.x, static_cast<float>(y) + 0.5f, 5.0f, 44.0f, 57.0f); // high entrance to the yard
                    const float w = round ? std::fmod(ang + PI + (y / 44) * 0.9f, PI * 0.5f) * r - PI * 0.25f * r : (std::abs(q.x) > std::abs(q.y) ? q.y : q.x);
                    const bool slit = y > 60 && y % 44 > 16 && y % 44 < 30 && std::abs(w) < 1.3f + 0.12f * (r - d);
                    if (door || slit) continue;
                    const bool quoin = !round && std::min(std::abs(q.x), std::abs(q.y)) > r - (fdiv(y, 4) % 2 ? 9.0f : 5.0f);
                    b.set({x, y, z}, quoin ? ms.light : ms.at(static_cast<int>(along), y, static_cast<int>(r - d)));
                }
            }
        debris(b, rng, vec3(kc.x + fallen.x * (r + 10.0f), 0, kc.y + fallen.y * (r + 10.0f)), 30.0f, 80, ms);
        for (int k = 0; k < 9; ++k) // rotten outside stair to the high entrance
            if (rng.chance(0.7f)) b.box({static_cast<int>(kc.x) - 6 + k * 3 * static_cast<int>(-side), 44 - k * 4, static_cast<int>(kc.y - r) - 7}, {static_cast<int>(kc.x) - 3 + k * 3 * static_cast<int>(-side), 44 - k * 4, static_cast<int>(kc.y - r) - 1}, timber);
    }
    // --- Hall on the other side: long walls with twin gothic windows, a standing gable with the chimney.
    {
        const float x0 = -side * 40.0f, x1 = -side * 92.0f, z0 = -28.0f, z1 = 62.0f, H = rng.range(52.0f, 62.0f);
        const u64 hs = rng.next();
        const auto twin = [&](float len) {
            return [len](float t, float y) {
                const float u = std::fmod(t + 100.0f * 26.0f - len * 0.5f, 26.0f) - 13.0f;
                return t > 8.0f && t < len - 8.0f && (pointedArch(u - 3.4f, y, 2.8f, 27.0f, 40.0f) || pointedArch(u + 3.4f, y, 2.8f, 27.0f, 40.0f));
            };
        };
        wallRun(b, {x0, z0}, {x0, z1}, 4.0f, -32, ms, [&](float t) { return broken(t, 10.0f, H, 34.0f, hs); },
                [&](float t, float y) { return twin(z1 - z0)(t, y) || pointedArch(t - 22.0f, y, 6.0f, 0.0f, 13.0f); });
        wallRun(b, {x1, z0}, {x1, z1}, 4.0f, -32, ms, [&](float t) { return broken(t, H * 0.55f, H, 40.0f, hs + 1); }, twin(z1 - z0));
        const float span = std::abs(x1 - x0);
        for (const float z : {z0, z1}) {
            const bool stands = (z == z1);
            wallRun(b, {x0, z}, {x1, z}, 4.0f, -32, ms,
                    [&](float t) {
                        const float gable = H + (1.0f - std::abs(t / span * 2.0f - 1.0f)) * 38.0f;
                        return stands ? gable - 5.0f * std::max(0.0f, valueNoise3(vec3(t * 0.1f), hs + 2)) : broken(t, 6.0f, H * 0.8f, 28.0f, hs + 3);
                    },
                    [&](float t, float y) { return stands && pointedArch(t - span * 0.5f, y, 6.0f, 48.0f, 58.0f); });
            if (stands) { // hearth hood with soot
                const int hx = static_cast<int>((x0 + x1) * 0.5f);
                b.box({hx - 9, 0, static_cast<int>(z) - 9}, {hx + 9, 16, static_cast<int>(z) - 4}, ms.dark);
                b.box({hx - 6, 0, static_cast<int>(z) - 10}, {hx + 6, 11, static_cast<int>(z) - 5}, AIR);
                b.box({hx - 6, -1, static_cast<int>(z) - 9}, {hx + 6, -1, static_cast<int>(z) - 5}, c.mats.id("charcoal"));
            }
        }
        for (int k = 0; k < 4; ++k) { // fallen roof beams
            const vec3 p(glm::mix(x0, x1, rng.range(0.2f, 0.8f)), 1.0f, rng.range(z0 + 12.0f, z1 - 12.0f));
            b.capsule(p, p + vec3(rng.range(-22.0f, 22.0f), rng.range(0.0f, 26.0f), rng.range(-12.0f, 12.0f)), 1.3f, 1.1f, timber);
        }
        debris(b, rng, vec3((x0 + x1) * 0.5f, 0, (z0 + z1) * 0.5f), 34.0f, 46, ms);
    }
    // --- Well in the yard.
    {
        const vec3 w(side * rng.range(6.0f, 16.0f), 0, -rng.range(46.0f, 62.0f));
        b.field(w - vec3(9, 1, 9), w + vec3(9, 9, 9), [&](vec3 q) -> MaterialId {
            const float r = glm::length(vec2(q.x - w.x, q.z - w.z));
            if (r > 8.0f || q.y > 8.0f - (q.x > w.x + 3.0f ? 4.0f : 0.0f)) return AIR;
            return r > 5.0f ? ms.at(static_cast<int>(std::atan2(q.z - w.z, q.x - w.x) * 7.0f + 40.0f), static_cast<int>(std::floor(q.y))) : q.y < 0.0f ? c.mats.id("mud_wet") : AIR;
        });
    }
    // --- What grew since: a tree or two in the yard, shrubs on the rubble, grass and fireweed.
    const LeafTones tones = wildLeaves(c);
    selfSownTree(b, rng, vec3(side * 88.0f, 0, -48.0f), rng.range(80.0f, 115.0f), c.mats.id("oak_bark"), tones);
    if (rng.chance(0.6f)) selfSownTree(b, rng, vec3(-side * 66.0f, 0, rng.range(6.0f, 30.0f)), rng.range(60.0f, 85.0f), c.mats.id("birch_bark"), {c.mats.id("birch_leaves_dark"), c.mats.id("birch_leaves"), c.mats.id("birch_leaves_light")});
    for (int k = 0; k < 9; ++k) {
        const float a = rng.range(0.0f, 2.0f * PI), r = R * rng.range(0.55f, 0.88f);
        shrub(b, rng, vec3(std::cos(a) * r, 0, std::sin(a) * r), rng.range(6.0f, 11.0f), tones);
    }
    meadow(b, rng, c, {-130, -130}, {130, 130}, 900, seed + 9, [](ivec3 p) { return p.x * p.x + p.z * p.z < 130 * 130; });
    return b.build();
}

// ---------------------------------------------------------------------------- chapel and graveyard
void headstone(ModelBuilder& b, Rng& rng, vec3 at, const Masonry& ms, MaterialId moss) {
    const int kind = rng.rangeInt(0, 4);
    const float h = rng.range(7.0f, 12.0f), w = rng.range(2.6f, 3.8f);
    const vec3 lean(rng.range(-0.22f, 0.22f), 1.0f, rng.range(-0.3f, 0.3f));
    const MaterialId m = rng.chance(0.5f) ? ms.light : rng.chance(0.5f) ? ms.main : ms.dark;
    const u64 s = rng.next();
    if (kind == 4) { // toppled slab
        b.box(fl(at) - ivec3(4, 1, 7), fl(at) + ivec3(4, 0, 6), m);
        return;
    }
    b.field(at - vec3(9, 4, 9), at + vec3(9, 16, 9), [&](vec3 q) -> MaterialId {
        const float y = q.y - at.y;
        const vec3 d = q - at - lean * y;
        if (std::abs(d.z) > 1.1f) return AIR;
        bool in;
        if (kind == 0) in = y < h - w ? std::abs(d.x) < w : glm::length(vec2(d.x, y - (h - w))) < w; // round top
        else if (kind == 1) in = (std::abs(d.x) < 1.3f && y < h + 3.0f) || (std::abs(d.x) < 4.4f && std::abs(y - h * 0.8f) < 1.3f); // cross
        else if (kind == 2) in = (std::abs(d.x) < 1.3f && y < h + 2.0f) || (std::abs(d.x) < 4.2f && std::abs(y - h * 0.75f) < 1.2f) ||
                                 std::abs(glm::length(vec2(d.x, y - h * 0.75f)) - 3.1f) < 0.7f; // ring cross
        else in = std::abs(d.x) < w && y < h - std::abs(d.x) * 0.9f; // gable top
        if (!in) return AIR;
        return valueNoise3(q * 0.35f, s) > 0.35f ? moss : m;
    });
}

// Chapel ruin: west gable with portal, round window and bell-cote, side walls with lancets and buttresses, one or two
// arches of the vanished vault, a round apse with the altar; a walled graveyard with leaning stones and an old yew.
VoxelModel chapelRuin(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId moss = c.mat("moss", "moss"), timber = c.mat("timber", "timber_dark");
    const int hw = rng.rangeInt(29, 36), hd = rng.rangeInt(50, 64);
    const float H = rng.range(46.0f, 56.0f), rise = hw * 1.25f;
    const int bays = 4;
    ModelBuilder b({-136, -22, -160}, {137, 160, 137}, c.scale);
    const u64 seed = rng.next();
    const float half = 3.5f;
    const float bay = 2.0f * hd / bays;
    const auto lancet = [&](float t, float y) { return pointedArch(std::fmod(t + bay * 8.0f, bay) - bay * 0.5f, y, 3.6f, 15.0f, 32.0f); };
    const int bad = rng.chance(0.5f) ? -1 : 1; // the weather side, mostly fallen
    for (const int s : {-1, 1}) {
        const u64 ws = rng.next();
        wallRun(b, {s * hw, -hd}, {s * hw, hd}, half, -18, ms,
                [&](float t) { return s == bad ? broken(t, 5.0f, H, 30.0f, ws) : broken(t, H * 0.72f, H, 44.0f, ws); }, lancet);
        for (int k = 0; k <= bays; ++k) { // buttresses with sloping weatherings
            const int z = static_cast<int>(-hd + k * bay);
            const float top = s == bad ? rng.range(10.0f, 34.0f) : H * 0.8f;
            for (int d = 0; d < 8; ++d)
                for (int y = -18; y < static_cast<int>(top - d * 1.8f); ++y)
                    for (int w = -2; w <= 2; ++w) b.setIfAir({s * (hw + 3 + d), y, z + w}, ms.at(w + d + 20, y));
        }
    }
    debris(b, rng, vec3(bad * (hw + 10), 0, rng.range(-20.0f, 20.0f)), 28.0f, 44, ms);
    // West front.
    wallRun(b, {-hw, -hd}, {hw, -hd}, half + 0.5f, -18, ms,
            [&](float t) { return H + (1.0f - std::abs(t / hw - 1.0f)) * rise - 2.0f * std::max(0.0f, valueNoise3(vec3(t * 0.12f), seed)); },
            [&](float t, float y) {
                const float u = t - hw;
                return pointedArch(u, y, 7.5f, 0.0f, 16.0f) || (glm::length(vec2(u, y - 48.0f)) < 8.0f && std::abs(u) > 0.8f && std::abs(y - 48.0f) > 0.8f);
            });
    for (int y = 0; y < 30; ++y) // stepped frame of the portal in light stone
        for (int x = -10; x <= 10; ++x)
            if (pointedArch(static_cast<float>(x), y + 0.5f, 9.8f, 0.0f, 16.0f) && !pointedArch(static_cast<float>(x), y + 0.5f, 7.5f, 0.0f, 16.0f))
                b.box({x, y, -hd - 5}, {x, y, -hd - 3}, ms.light);
    { // bell-cote, the bell still hanging or lying below
        const int y0 = static_cast<int>(H + rise) - 3;
        wallRun(b, {-9.0f, -hd}, {9.0f, -hd}, 3.0f, y0 - 4, ms, [&](float t) { return y0 + 24.0f - std::abs(t - 9.0f) * 0.9f; },
                [&](float t, float y) { return pointedArch(t - 9.0f, y, 5.0f, y0 + 2.0f, y0 + 10.0f); });
        const bool hangs = rng.chance(0.5f);
        const vec3 bell = hangs ? vec3(0.5f, y0 + 6.0f, -hd + 0.5f) : vec3(14.0f, 2.0f, -hd - 14.0f);
        b.field(bell - vec3(6), bell + vec3(6), [&](vec3 q) -> MaterialId {
            const vec3 d = hangs ? q - bell : vec3(q.y - bell.y, q.x - bell.x, q.z - bell.z);
            const float r = d.y > 1.0f ? 2.6f : 2.6f + (1.0f - d.y) * 0.35f, rr = glm::length(vec2(d.x, d.z));
            return d.y > -3.5f && d.y < 4.0f && rr < r && (rr > r - 1.4f || d.y > 2.6f) ? c.mats.id("bronze_green") : AIR;
        });
        if (hangs) b.box({-5, y0 + 10, -hd}, {5, y0 + 10, -hd}, timber);
    }
    // Apse.
    const u64 as = rng.next();
    for (int z = hd; z <= hd + hw; ++z)
        for (int x = -hw; x <= hw; ++x) {
            const float r = glm::length(vec2(x + 0.5f, z - hd + 0.5f)), ang = std::atan2(z - hd + 0.5f, x + 0.5f);
            if (r > hw) continue;
            const bool wall = r > hw - 7.0f;
            const int h = wall ? static_cast<int>(broken(ang * hw, H * 0.35f, H * 0.9f, 30.0f, as)) : 0;
            for (int y = -18; y < h; ++y)
                if (y < 0 || !pointedArch(std::fmod(ang * hw, PI * hw / 3.0f) - PI * hw / 6.0f, y + 0.5f, 3.4f, 15.0f, 31.0f))
                    b.set({x, y, z}, ms.at(static_cast<int>(ang * hw + 300.0f), y, static_cast<int>(hw - r)));
        }
    // Arches of the vault: ribs from wall to wall, one broken at the crown.
    for (int k = 1; k < bays; ++k) {
        if (rng.chance(0.3f)) continue;
        const int z = static_cast<int>(-hd + k * bay);
        const float cut = rng.chance(0.5f) ? 1e9f : rng.range(-6.0f, 16.0f) * -bad;
        const float w = hw - half;
        for (int x = -hw; x <= hw; ++x)
            for (int y = 0; y < static_cast<int>(H) + hw * 2; ++y) {
                const bool in = pointedArch(static_cast<float>(x), y + 0.5f, w, 0.0f, H * 0.5f), core = pointedArch(static_cast<float>(x), y + 0.5f, w - 4.0f, 0.0f, H * 0.5f);
                if (!in || core || (cut < 1e8f && (x - cut) * bad > 0.0f)) continue;
                for (int d = -1; d <= 1; ++d) b.setIfAir({x, y, z + d}, y % 5 < 1 ? ms.dark : ms.light);
            }
    }
    // Slab floor with grass in the joints, the altar on two steps.
    for (int z = -hd - 4; z < hd + hw - 7; ++z)
        for (int x = -hw + 4; x <= hw - 4; ++x) {
            if (z > hd && glm::length(vec2(x, z - hd)) > hw - 7.0f) continue;
            if (valueNoise3(vec3(x * 0.1f, 0, z * 0.1f), seed + 4) > 0.3f) continue;
            const bool joint = (x + 200) % 9 == 0 || (z + 200) % 9 == 0;
            b.set({x, -1, z}, joint ? moss : hashToFloat(hash3(fdiv(x + 200, 9), 0, fdiv(z + 200, 9), seed)) < 0.3f ? ms.dark : ms.light);
        }
    b.box({-15, 0, hd - 2}, {15, 1, hd + 16}, ms.main);
    b.box({-11, 2, hd + 2}, {11, 3, hd + 15}, ms.main);
    b.box({-7, 4, hd + 5}, {7, 11, hd + 11}, ms.dark);
    b.box({-8, 12, hd + 4}, {8, 13, hd + 12}, ms.light);
    for (const int x : {-6, -4, 5}) b.box({x, 14, hd + 7}, {x, 14 + rng.rangeInt(0, 2), hd + 7}, c.mats.id("plaster_white")); // candle stubs
    // Graveyard wall with a gap at the lych-gate, stones in uneven rows left and right of the way and behind.
    WallStyle ws = fieldStones(ms, c);
    const int gx = 126, gz0 = -146, gz1 = 122;
    for (int p = -gx; p < gx; p += 30) {
        if (std::abs(p + 15) > 20) stoneWall(b, rng, {p, 0, gz0}, true, 30, rng.rangeInt(8, 13), 5, ws);
        if (rng.chance(0.8f)) stoneWall(b, rng, {p, 0, gz1}, true, std::min(30, gx - p), rng.rangeInt(6, 12), 5, ws);
    }
    for (int p = gz0; p < gz1; p += 30)
        for (const int x : {-gx, gx - 5})
            if (rng.chance(0.85f)) stoneWall(b, rng, {x, 0, p}, false, std::min(30, gz1 - p), rng.rangeInt(6, 12), 5, ws);
    for (const int s : {-1, 1}) {
        b.capsule(vec3(s * 11, -4, gz0 + 2), vec3(s * 11, 26, gz0 + 2), 1.6f, 1.5f, timber);
        b.capsule(vec3(s * 11, 25, gz0 + 2), vec3(0, 36, gz0 + 2), 1.2f, 1.2f, timber);
    }
    b.box({-13, 25, gz0 + 1}, {13, 26, gz0 + 3}, timber);
    for (int row = 0; row < 4; ++row)
        for (int k = -5; k <= 5; ++k) {
            if (k == 0 || rng.chance(0.28f)) continue;
            headstone(b, rng, vec3(k * 20.0f + rng.range(-4.0f, 4.0f), 0, gz0 + 18.0f + row * 18.0f + rng.range(-3.0f, 3.0f)), ms, moss);
        }
    for (int k = 0; k < 12; ++k) headstone(b, rng, vec3((k % 2 ? 1 : -1) * rng.range(hw + 24.0f, 112.0f), 0, rng.range(-50.0f, 108.0f)), ms, moss);
    { // the yew, older than the chapel
        const float s = -static_cast<float>(bad);
        const vec3 p(s * rng.range(84.0f, 96.0f), 0, rng.range(20.0f, 60.0f));
        const MaterialId bark = c.mats.id("oak_bark_dark");
        for (int k = 0; k < 5; ++k) {
            const float a = k * 1.26f;
            b.capsule(p + vec3(std::cos(a) * 5.0f, -4, std::sin(a) * 5.0f), p + vec3(std::cos(a + 0.7f) * 4.0f, 34, std::sin(a + 0.7f) * 4.0f), 4.0f, 2.4f, bark);
        }
        const LeafTones yew{c.mats.id("spruce_needles_dark"), c.mats.id("spruce_needles_dark"), c.mats.id("spruce_needles")};
        FoliageStyle st;
        st.puffR = vec2(3.0f, 5.0f);
        for (int k = 0; k < 16; ++k) {
            const float a = k * 2.4f, up = k / 15.0f, r = 24.0f * std::sqrt(1.0f - up * 0.85f);
            const vec3 q = p + vec3(std::cos(a) * r, 26.0f + up * 38.0f, std::sin(a) * r);
            b.capsule(p + vec3(0, 24 + up * 14.0f, 0), q, 1.6f, 0.8f, bark, true);
            drawLobe(b, rng, {q, rng.range(10.0f, 14.0f)}, vec3(std::cos(a), 0, std::sin(a)), up, yew, st);
        }
        for (int k = 0; k < 60; ++k) {
            const vec3 q = p + randomInBall(rng) * vec3(34, 24, 34) + vec3(0, 44, 0);
            if (b.get(fl(q)) == yew.light) b.set(fl(q), c.mats.id("berry_red"));
        }
    }
    const LeafTones tones = wildLeaves(c);
    if (rng.chance(0.6f)) selfSownTree(b, rng, vec3(bad * hw * 0.3f, 0, rng.range(-24.0f, 20.0f)), rng.range(56.0f, 80.0f), c.mats.id("birch_bark"), {c.mats.id("birch_leaves_dark"), c.mats.id("birch_leaves"), c.mats.id("birch_leaves_light")});
    for (int k = 0; k < 6; ++k) shrub(b, rng, vec3(rng.range(-110.0f, 110.0f), 0, rng.chance(0.5f) ? rng.range(-130.0f, -80.0f) : rng.range(86.0f, 112.0f)), rng.range(5.0f, 9.0f), tones);
    meadow(b, rng, c, {-120, -140}, {120, 118}, 1100, seed + 9, [](ivec3) { return true; });
    return b.build();
}

// ---------------------------------------------------------------------------- deserted village
// House of a hamlet given up long ago: foundations with one higher wall, the chimney that outlived it, floor remnants,
// fallen beams, sometimes a tree in the parlour; behind it a bit of garden wall and a fruit tree run wild. The generator
// sets six to nine of them along a lane (WorldGenerator::layLane), each on its own piece of ground.
VoxelModel villageHouse(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId timber = c.mats.id("timber_dark"), soot = c.mats.id("charcoal");
    ModelBuilder b({-70, -20, -50}, {71, 112, 96}, c.scale);
    const u64 seed = rng.next();
    const WallStyle ws = fieldStones(ms, c);
    const LeafTones oak = wildLeaves(c), birch{c.mats.id("birch_leaves_dark"), c.mats.id("birch_leaves"), c.mats.id("birch_leaves_light")};
    const float along = rng.range(28.0f, 44.0f), deep = rng.range(21.0f, 29.0f); // half sizes; the long side faces the lane (-Z)
    const vec2 lo(-along, -deep), hi(along, deep);
    const float H = rng.range(6.0f, 22.0f);
    const int tall = rng.rangeInt(0, 5); // one wall stands higher in most houses
    const std::array<std::pair<vec2, vec2>, 4> run{{{lo, {hi.x, lo.y}}, {{hi.x, lo.y}, hi}, {hi, {lo.x, hi.y}}, {{lo.x, hi.y}, lo}}};
    const float doorAt = along + rng.range(-10.0f, 10.0f);
    for (int w = 0; w < 4; ++w) {
        const u64 hs = rng.next();
        const float len = glm::length(run[w].second - run[w].first), top = w == tall ? H + 16.0f : H;
        wallRun(b, run[w].first, run[w].second, 3.0f, -16, ms,
                [&](float t) { return broken(t, 0.0f, top, 26.0f, hs) + (w == tall && w % 2 == 1 ? std::max(0.0f, 14.0f - std::abs(t - len * 0.5f) * 0.6f) : 0.0f); },
                [&](float t, float y) { return (w == 0 && std::abs(t - doorAt) < 5.0f) || (y > 10.0f && y < 19.0f && std::abs(std::fmod(t, 26.0f) - 13.0f) < 3.5f); });
    }
    if (rng.chance(0.75f)) { // the chimney with its hearth
        const int x0 = static_cast<int>(rng.range(-0.4f, 0.4f) * along) - 6, z0 = -6, h = rng.rangeInt(24, 66);
        for (int y = -8; y < h; ++y) {
            const int in = y < 16 ? 0 : y < 22 ? (y - 16) / 3 + 1 : 3;
            for (int z = z0 + in; z < z0 + 13 - in; ++z)
                for (int x = x0 + in; x < x0 + 13 - in; ++x) {
                    const bool hearth = y >= 0 && y < 10 && x > x0 + 2 && x < x0 + 10 && z < z0 + 9;
                    const bool flue = y >= 10 && x > x0 + 4 && x < x0 + 8 && z > z0 + 4 && z < z0 + 8;
                    if (y > h - 5 && valueNoise3(vec3(x * 0.3f, 0, z * 0.3f), seed + 3) > (h - y) * 0.2f - 0.6f) continue;
                    if (!hearth && !flue) b.set({x, y, z}, ms.at(x + z + 600, y, x - x0));
                    else if (y == 0 && hearth) b.set({x, -1, z}, soot);
                }
        }
    }
    for (int z = static_cast<int>(lo.y) + 4; z < static_cast<int>(hi.y) - 3; ++z) // floor remnants
        for (int x = static_cast<int>(lo.x) + 4; x < static_cast<int>(hi.x) - 3; ++x)
            if (valueNoise3(vec3(x * 0.09f, 0, z * 0.09f), seed + 4) > 0.2f) b.set({x, -1, z}, ms.at(x + 600, z + 600));
    for (int i = 0; i < 3; ++i) {
        const vec3 p(rng.range(lo.x + 8.0f, hi.x - 8.0f), 0.8f, rng.range(lo.y + 8.0f, hi.y - 8.0f));
        if (rng.chance(0.6f)) b.capsule(p, p + vec3(rng.range(-18.0f, 18.0f), rng.range(0.0f, 13.0f), rng.range(-16.0f, 16.0f)), 1.1f, 0.9f, timber);
    }
    debris(b, rng, vec3(rng.chance(0.5f) ? along : -along, 0, rng.range(-0.6f, 0.6f) * deep), 15.0f, 30, ms);
    if (rng.chance(0.4f)) selfSownTree(b, rng, vec3(rng.range(-16.0f, 16.0f), 0, rng.range(-10.0f, 10.0f)), rng.range(46.0f, 92.0f), rng.chance(0.6f) ? c.mats.id("birch_bark") : c.mats.id("oak_bark"), birch);
    const int g0 = static_cast<int>(deep) + 6; // garden
    for (int p = 0; p < 2 * static_cast<int>(along); p += 22)
        if (rng.chance(0.6f)) stoneWall(b, rng, {static_cast<int>(lo.x) + p, 0, g0 + 42}, true, 22, rng.rangeInt(4, 9), 4, ws);
    if (rng.chance(0.6f)) stoneWall(b, rng, {static_cast<int>(rng.chance(0.5f) ? lo.x : hi.x) - 2, 0, g0}, false, 42, rng.rangeInt(4, 9), 4, ws);
    if (rng.chance(0.6f)) selfSownTree(b, rng, vec3(rng.range(-0.7f, 0.7f) * along, 0, g0 + rng.range(14.0f, 32.0f)), rng.range(34.0f, 48.0f), c.mats.id("oak_bark_dark"), oak);
    return b.build();
}

VoxelModel villageWell(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId timber = c.mats.id("timber_dark");
    ModelBuilder b({-20, -10, -20}, {21, 26, 21}, c.scale);
    b.field(vec3(-10, -8, -10), vec3(10, 9, 10), [&](vec3 q) -> MaterialId {
        const float r = glm::length(vec2(q.x, q.z));
        if (r > 8.0f || (r > 5.0f && q.y > 7.0f - (q.z > 2.0f ? 3.0f : 0.0f))) return AIR;
        return r > 5.0f ? ms.at(static_cast<int>(std::atan2(q.z, q.x) * 7.0f + 40.0f), static_cast<int>(std::floor(q.y))) : q.y < -1.0f ? c.mats.id("water") : AIR;
    });
    for (const int x : {-7, 7}) b.box({x, 0, 0}, {x + 1, 19, 1}, timber);
    b.capsule(vec3(-8, 18, 0.5f), vec3(rng.chance(0.5f) ? 8.0f : 1.0f, 17, 0.5f), 1.0f, 1.0f, timber);
    debris(b, rng, vec3(6, 0, 8), 9.0f, 7, ms);
    return b.build();
}

// Heap of fallen masonry around a ruin: blocks sinking into earth and turf, some still squared, grass and herbs on top.
VoxelModel rubbleHeap(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const float r = c.lenRange("radius", 5.0f, 17.0f), h = r * rng.range(0.14f, 0.3f), k = rng.range(0.55f, 1.5f);
    const int e = static_cast<int>(r * 2.4f) + 6;
    ModelBuilder b({-e, -14, -e}, {e + 1, static_cast<int>(h) + 14, e + 1}, c.scale);
    const u64 seed = rng.next();
    const MaterialId turf = c.mat("turf", "grass"), dirt = c.mats.id("dirt"), moss = c.mats.id("moss");
    const auto top = [&](float x, float z) {
        const float d = glm::length(vec2(x * k, z)) / r + 0.22f * valueNoise3(vec3(x, 0, z) * 0.16f, seed);
        return h * (1.0f - d * d) + 0.9f * valueNoise3(vec3(x, 5, z) * 0.35f, seed);
    };
    b.field(vec3(-e, -13, -e), vec3(e, h + 3, e), [&](vec3 q) -> MaterialId {
        const float t = top(q.x, q.z);
        if (q.y > t || t < -3.0f - 0.8f * r) return AIR;
        return q.y > t - 1.0f ? (valueNoise3(q * 0.25f, seed + 1) > 0.35f ? moss : turf) : dirt;
    });
    const int blocks = static_cast<int>(r * rng.range(1.6f, 3.4f));
    for (int i = 0; i < blocks; ++i) {
        const float a = rng.range(0.0f, 2.0f * PI), d = r * std::sqrt(rng.uniform()) * 1.3f;
        const float x = std::cos(a) * d / k, z = std::sin(a) * d, t = std::max(-1.0f, top(x, z));
        const vec3 half(rng.range(1.0f, 3.2f), rng.range(0.9f, 1.8f), rng.range(1.0f, 2.2f));
        const float yaw = rng.range(0.0f, PI), tilt = rng.range(-0.5f, 0.5f);
        const MaterialId m = rng.chance(0.2f) ? ms.dark : rng.chance(0.2f) ? ms.light : ms.main;
        const vec3 at(x, t + rng.range(-0.3f, 1.0f), z);
        b.field(at - vec3(5), at + vec3(5), [&](vec3 q) -> MaterialId {
            vec3 v = q - at;
            v = vec3(v.x * std::cos(yaw) + v.z * std::sin(yaw), v.y, -v.x * std::sin(yaw) + v.z * std::cos(yaw));
            v = vec3(v.x, v.y * std::cos(tilt) + v.z * std::sin(tilt), -v.y * std::sin(tilt) + v.z * std::cos(tilt));
            const vec3 n = glm::abs(v) / half;
            return std::max({n.x, n.y, n.z}) < 1.0f && n.x + n.y + n.z < 2.5f ? m : AIR;
        });
    }
    const MaterialId blades[3] = {c.mats.id("grass_blade"), c.mats.id("grass_blade_dark"), c.mats.id("fern")};
    for (int i = 0; i < static_cast<int>(r * r * 0.5f); ++i) {
        const float x = rng.range(-r, r) / k, z = rng.range(-r, r), t = top(x, z);
        if (t < 0.0f) continue;
        const MaterialId m = blades[rng.next() % 3];
        for (int y = 1, n = rng.rangeInt(1, 5); y <= n; ++y) b.setIfAir({static_cast<int>(std::floor(x)), static_cast<int>(std::floor(t)) + y, static_cast<int>(std::floor(z))}, m);
    }
    return b.build();
}

// ---------------------------------------------------------------------------- water mill
// Abandoned water mill: stone ground floor, half-timbered upper floor torn open, sagging shingle roof, the wheel with
// missing paddles beside the dry race, a flume on trestles that broke, the cog wheel inside, millstones in the grass.
VoxelModel millRuin(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId timber = c.mat("timber", "timber_dark"), old = c.mat("planks", "planks_old"), daub = c.mats.id("daub"), wattle = c.mats.id("wattle");
    const MaterialId shingle = c.mat("roof", "shingles"), moss = c.mat("moss", "moss"), iron = c.mat("iron", "iron_dark");
    const int hw = rng.rangeInt(38, 46), hd = rng.rangeInt(27, 32), H1 = 27, H2 = 50, oz = 18; // house centre behind the race
    ModelBuilder b({-104, -20, -56}, {150, 112, 84}, c.scale);
    const u64 seed = rng.next();
    const int tornSide = rng.chance(0.5f) ? -1 : 1;
    // Ground floor.
    const vec2 p0(-hw, oz - hd), p1(hw, oz + hd);
    const auto windows = [&](float t, float y) { const float u = std::fmod(t, 24.0f) - 12.0f; return std::abs(u) < 3.0f && y > 11.0f && y < 19.0f; };
    wallRun(b, p0, {p1.x, p0.y}, 3.5f, -16, ms, [&](float) { return static_cast<float>(H1); }, windows);
    wallRun(b, {p0.x, p1.y}, p1, 3.5f, -16, ms, [&](float) { return static_cast<float>(H1); }, [&](float t, float y) { return (std::abs(t - hw) < 6.0f && y < 20.0f) || (std::abs(t - hw) > 14.0f && windows(t, y)); });
    wallRun(b, p0, {p0.x, p1.y}, 3.5f, -16, ms, [&](float t) { return tornSide < 0 ? broken(t, 14.0f, 27.0f, 24.0f, seed) : 27.0f; }, closed);
    wallRun(b, {p1.x, p0.y}, p1, 3.5f, -16, ms, [&](float t) { return tornSide > 0 ? broken(t, 14.0f, 27.0f, 24.0f, seed) : 27.0f; }, closed);
    // Upper floor: frame with daub, more and more gone towards the torn side.
    const int ridge = H2 + static_cast<int>(hd * 1.05f);
    const auto gone = [&](int x, int y, int z) {
        const float e = static_cast<float>(x * tornSide) / hw; // -1 whole side .. 1 torn side
        return e * 0.75f + 0.35f * valueNoise3(vec3(x * 0.07f, y * 0.09f, z * 0.07f), seed + 1) + (y - H1) * 0.002f;
    };
    for (int y = H1; y < ridge; ++y)
        for (int z = oz - hd - 2; z <= oz + hd + 2; ++z)
            for (int x = -hw - 2; x <= hw + 2; ++x) {
                const bool wx = std::abs(x) > hw, wz = std::abs(z - oz) > hd;
                if (!wx && !wz) continue;
                if (y >= H2 && (wz || y > H2 + (hd + 2 - std::abs(z - oz)) * 1.05f - 2)) continue; // gables only at the short sides
                const float g = gone(x, y, z);
                const int along = wz ? x + 60 : z - oz + 60;
                const bool post = along % 14 < 2 || (wx && wz), rail = (y - H1) % 12 < 2, brace = std::abs((along % 14) - (y - H1) % 12) < 1;
                if (post || rail || brace ? g > 0.62f : g > 0.36f) continue;
                if (!post && !rail && along % 28 > 5 && along % 28 < 11 && (y - H1) % 24 > 13 && (y - H1) % 24 < 21) continue; // window
                b.set({x, y, z}, post || rail || brace ? timber : g > 0.2f ? wattle : daub);
            }
    for (int x = -hw + 6; x < hw - 4; x += 9) // floor beams of the upper storey
        if (gone(x, H1, oz) < 0.6f) b.box({x, H1 - 2, oz - hd}, {x + 1, H1 - 1, oz + hd}, timber);
    // Roof with a sagging ridge; rafters outlast the shingles.
    for (int x = -hw - 6; x <= hw + 6; ++x) {
        const float sag = 5.0f * smooth01(static_cast<float>(x * tornSide + hw) / (2.0f * hw));
        for (int z = oz - hd - 7; z <= oz + hd + 7; ++z) {
            const int y = static_cast<int>(H2 + (hd + 2 - std::abs(z - oz)) * 1.05f - sag);
            const float g = gone(x, y, z);
            if ((x + 60) % 9 < 2 && g < 0.66f) b.setIfAir({x, y - 2, z}, timber), b.setIfAir({x, y - 1, z}, timber);
            if (g > 0.34f) continue;
            const bool step = (std::abs(z - oz) % 4) == 0;
            b.set({x, y, z}, shingle), b.set({x, y - 1, z}, shingle);
            if (step) b.set({x, y + 1, z}, hashToFloat(hash3(x / 3, y, z, seed)) < 0.5f ? old : shingle);
        }
    }
    mossTops(b, {-hw - 6, H2 - 10, oz - hd - 7}, {hw + 6, ridge + 4, oz + hd + 7}, shingle, moss, 0.5f, seed + 2);
    debris(b, rng, vec3(tornSide * (hw + 8), 0, oz), 20.0f, 34, ms);
    for (int k = 0; k < 6; ++k) {
        const vec3 p(tornSide * rng.range(hw - 14.0f, hw + 16.0f), 1.0f, oz + rng.range(-20.0f, 20.0f));
        b.capsule(p, p + vec3(rng.range(-16.0f, 16.0f), rng.range(0.0f, 14.0f), rng.range(-14.0f, 14.0f)), 1.0f, 0.9f, timber);
    }
    // Race: stone-lined ditch in front of the house, dry, with mud and sedge.
    const int rz0 = oz - hd - 22, rz1 = oz - hd - 5;
    for (int x = -98; x <= 98; ++x)
        for (int z = rz0; z <= rz1; ++z) {
            const bool edge = z < rz0 + 3 || z > rz1 - 3;
            if (edge) {
                const int h = static_cast<int>(broken(static_cast<float>(x), 1.0f, 6.0f, 20.0f, seed + 3));
                for (int y = -6; y < h; ++y) b.setIfAir({x, y, z}, ms.at(x + 200, y, z - rz0));
            } else {
                b.set({x, -1, z}, valueNoise3(vec3(x * 0.1f, 0, z * 0.1f), seed + 4) > 0.0f ? c.mats.id("mud") : c.mats.id("river_pebbles"));
                if (rng.chance(0.05f)) for (int y = 0, h = rng.rangeInt(3, 9); y < h; ++y) b.setIfAir({x, y, z}, c.mats.id("sedge"));
            }
        }
    // Water wheel, tilted off its bearing.
    const float wr = 26.0f, tilt = rng.range(0.06f, 0.16f) * (rng.chance(0.5f) ? 1.0f : -1.0f), lostA = rng.range(0.0f, 2.0f * PI);
    const vec3 wc(rng.range(-10.0f, 10.0f), wr - 2.0f, (rz0 + rz1) * 0.5f);
    b.field(wc - vec3(wr + 3, wr + 3, 12), wc + vec3(wr + 3, wr + 3, 12), [&](vec3 q) -> MaterialId {
        vec3 d = q - wc;
        d = vec3(d.x, d.y * std::cos(tilt) - d.z * std::sin(tilt), d.y * std::sin(tilt) + d.z * std::cos(tilt));
        const float r = glm::length(vec2(d.x, d.y)), ang = std::atan2(d.y, d.x) + PI;
        if (r > wr || std::abs(d.z) > 5.5f) return AIR;
        if (r < 2.2f) return timber;
        const float gap = std::abs(std::remainder(ang - lostA, 2.0f * PI));
        const bool rim = std::abs(d.z) > 4.0f;
        if (rim && r > wr - 6.0f) return gap < 0.35f ? AIR : (static_cast<int>(ang * wr / 10.0f) % 5 == 0 ? iron : old);
        const float spoke = std::abs(std::remainder(ang, PI / 4.0f)) * r;
        if (rim && spoke < 1.1f && r < wr - 5.0f) return timber;
        if (r > wr - 6.0f) { // paddles
            const int k = static_cast<int>(ang / (2.0f * PI) * 20.0f);
            if (gap < 0.5f || hashToFloat(hash2(k, 5, seed)) < 0.3f) return AIR;
            return std::abs(ang / (2.0f * PI) * 20.0f - k - 0.5f) * 2.0f * PI / 20.0f * r < 0.9f ? old : AIR;
        }
        return AIR;
    });
    b.capsule(wc - vec3(0, 0, 9), vec3(wc.x, wc.y, oz - 6.0f), 2.0f, 2.0f, timber); // axle into the house
    cartWheel(b, vec3(wc.x, wc.y, oz - 8.0f), vec3(1, 0, 0), vec3(0, 1, 0), 15.0f, timber, iron); // the pit wheel
    b.box({static_cast<int>(wc.x) - 3, 0, rz0}, {static_cast<int>(wc.x) + 3, static_cast<int>(wc.y) - 3, rz0 + 3}, ms.main); // outer bearing
    // Flume: trough on trestles from the right, ending over the wheel, one span down.
    const int broke = rng.rangeInt(62, 92);
    for (int x = static_cast<int>(wc.x) + 4; x < 146; x += 21) {
        if (rng.chance(0.15f)) continue;
        for (const int s : {-1, 1}) b.capsule(vec3(x, -4, wc.z + s * 8.0f), vec3(x, 50, wc.z + s * 4.5f), 1.1f, 1.0f, timber);
        b.box({x - 1, 48, static_cast<int>(wc.z) - 7}, {x, 49, static_cast<int>(wc.z) + 7}, timber);
        b.capsule(vec3(x, 8, wc.z - 7.0f), vec3(x, 40, wc.z + 5.0f), 0.8f, 0.8f, timber);
    }
    for (int x = static_cast<int>(wc.x) + 2; x < 148; ++x) {
        const int down = std::max(0, 22 - std::abs(x - broke)) * (x > broke ? 2 : 1);
        if (std::abs(x - broke) < 5) continue;
        const int y = 50 - down, z = static_cast<int>(wc.z);
        if (hashToFloat(hash2(x / 4, 9, seed)) < 0.12f) continue;
        b.box({x, y, z - 5}, {x, y, z + 5}, old);
        for (const int s : {-5, 5}) b.box({x, y, z + s}, {x, y + 4, z + s}, old);
    }
    // Millstones: one leaning at the back door, one in the grass, broken.
    const auto millstone = [&](vec3 at, vec3 normal, bool half) {
        const u64 s = rng.next();
        b.field(at - vec3(12), at + vec3(12), [&](vec3 q) -> MaterialId {
            const vec3 d = q - at;
            const float t = glm::dot(d, normal), r = glm::length(d - normal * t);
            if (std::abs(t) > 1.6f || r > 10.5f || r < 1.9f || (half && d.x + 2.0f * valueNoise3(q * 0.3f, s) > 1.0f)) return AIR;
            return std::fmod(std::atan2(d.z + d.y * 0.7f, d.x) + PI, PI / 5.0f) * r < 1.0f ? ms.dark : ms.light; // furrows
        }, true);
    };
    millstone(vec3(16, 9, oz + hd + 6.5f), glm::normalize(vec3(0.1f, 0.35f, 1.0f)), false);
    millstone(vec3(-22, 1, oz + hd + 18.0f), vec3(0, 1, 0), true);
    // Nature takes over: willow shoots at the race, elder at the walls.
    const LeafTones tones = wildLeaves(c);
    selfSownTree(b, rng, vec3(tornSide * (hw - 12.0f), 0, oz + 4.0f), rng.range(60.0f, 82.0f), c.mats.id("alder_bark"), {c.mats.id("alder_leaves_dark"), c.mats.id("alder_leaves"), c.mats.id("alder_leaves_light")});
    for (int k = 0; k < 5; ++k) shrub(b, rng, vec3(rng.range(-90.0f, 90.0f), 0, rng.range(oz + hd + 12.0f, 76.0f)), rng.range(5.0f, 9.0f), tones);
    meadow(b, rng, c, {-98, -50}, {98, 80}, 500, seed + 9, [&](ivec3 p) { return p.z < rz0 || p.z > rz1; });
    return b.build();
}

// ---------------------------------------------------------------------------- graves and standing stones
void slab(ModelBuilder& b, vec3 c, vec3 half, float yaw, float pitch, float roll, const Masonry& ms, u64 seed) {
    const float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch), cr = std::cos(roll), sr = std::sin(roll);
    const float r = glm::length(half) + 2.0f;
    b.field(c - vec3(r), c + vec3(r), [&](vec3 q) -> MaterialId {
        vec3 d = q - c;
        d = vec3(d.x * cy + d.z * sy, d.y, -d.x * sy + d.z * cy);
        d = vec3(d.x, d.y * cp + d.z * sp, -d.y * sp + d.z * cp);
        d = vec3(d.x * cr + d.y * sr, -d.x * sr + d.y * cr, d.z);
        const vec3 e = glm::abs(d) / (half + 0.9f * valueNoise3(q * 0.22f, seed));
        const float m = std::pow(std::pow(e.x, 5.0f) + std::pow(e.y, 5.0f) + std::pow(e.z, 5.0f), 0.2f); // rounded box
        if (m > 1.0f) return AIR;
        const float n = valueNoise3(q * 0.13f, seed + 1);
        return n > 0.42f ? ms.light : n < -0.44f ? ms.dark : ms.main;
    });
}

// Burial mound: turf over a stone chamber, a ring of kerb stones, the passage to the front open or blocked.
VoxelModel barrow(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId turf = c.mat("turf", "grass"), dirt = c.mats.id("dirt");
    const float R = c.lenRange("radius", 42.0f, 78.0f), H = R * rng.range(0.3f, 0.42f), k = rng.range(0.85f, 1.2f);
    const int e = static_cast<int>(R * 1.65f) + 6;
    ModelBuilder b({-e, -34, -e}, {e + 1, static_cast<int>(H) + 50, e + 1}, c.scale);
    const u64 seed = rng.next();
    const bool passage = R > 50.0f && rng.chance(0.7f);
    const auto top = [&](float x, float z) {
        const float r = glm::length(vec2(x, z * k)) / R + 0.05f * valueNoise3(vec3(x, 0, z) * 0.06f, seed);
        const float dent = 5.0f * std::max(0.0f, 1.0f - glm::length(vec2(x - R * 0.2f, z)) / (R * 0.3f)); // robbed long ago
        if (r >= 1.0f) return r > 1.4f ? -100.0f : -(r - 1.0f) * R * 0.75f; // skirt for the low side of a slope
        return H * std::pow(1.0f - r * r, 0.8f) - dent;
    };
    b.field(vec3(-e, -33, -e), vec3(e, H + 2, e), [&](vec3 q) -> MaterialId {
        const float t = top(q.x, q.z);
        if (q.y > t) return AIR;
        if (passage && std::abs(q.x) < 5.0f && q.z < 6.0f && q.y >= 0.0f && q.y < 13.0f) return AIR;
        return q.y > t - 1.0f ? turf : dirt;
    });
    for (float a = 0.0f; a < 2.0f * PI; a += 9.0f / R) {
        if (rng.chance(0.25f)) continue;
        const vec3 p(std::cos(a) * R * 1.0f, 0, std::sin(a) * R / k);
        if (passage && p.z < 0 && std::abs(p.x) < 9.0f) continue;
        const float s = rng.range(2.6f, 5.0f);
        b.blob(p, vec3(s, s * rng.range(0.8f, 1.4f), s), rng.chance(0.3f) ? ms.dark : ms.main, 0.2f, 0.3f, rng.next(), false);
    }
    if (passage) {
        const float z0 = -R / k - 2.0f;
        for (float z = z0; z < 6.0f; z += 9.0f)
            for (const int s : {-1, 1}) slab(b, vec3(s * 6.5f, 6.0f, z + 4.5f), vec3(1.8f, 9.0f, 4.8f), rng.range(-0.06f, 0.06f), 0, s * rng.range(-0.02f, 0.08f), ms, rng.next());
        for (float z = z0 + 3.0f; z < 8.0f; z += 11.0f) slab(b, vec3(0, 15.0f, z + 4.0f), vec3(11.0f, 2.2f, 6.0f), rng.range(-0.1f, 0.1f), rng.range(-0.05f, 0.05f), rng.range(-0.05f, 0.05f), ms, rng.next());
        b.box({-4, 0, 5}, {4, 13, 7}, ms.dark);
        for (int i = 0; i < 5; ++i) b.set({rng.rangeInt(-4, 4), 0, rng.rangeInt(-8, 4)}, c.mats.id(rng.chance(0.5f) ? "bone" : "pottery"));
        if (rng.chance(0.4f)) slab(b, vec3(3.0f, 4.0f, z0 - 8.0f), vec3(6.0f, 7.0f, 1.6f), 0.4f, 0.9f, 0, ms, rng.next()); // closing stone, rolled aside
    }
    if (rng.chance(0.35f)) selfSownTree(b, rng, vec3(-R * 0.2f, H * 0.85f, R * 0.15f), rng.range(28.0f, 44.0f), c.mats.id("oak_bark"), wildLeaves(c));
    const MaterialId blade = c.mat("blade", "grass_blade"), seedHead = c.mats.id("grass_seed");
    for (int i = 0; i < static_cast<int>(R * R * 0.45f); ++i) {
        const float x = rng.range(-R, R), z = rng.range(-R, R), t = top(x, z);
        if (t < 0.0f) continue;
        const ivec3 p(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(t)), static_cast<int>(std::floor(z)));
        for (int y = 1, h = rng.rangeInt(1, 4); y <= h; ++y) b.setIfAir(p + ivec3(0, y, 0), y == 4 ? seedHead : blade);
    }
    return b.build();
}

// Dolmen: standing slabs carrying a huge tilted capstone, the mound long washed away.
VoxelModel dolmen(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    ModelBuilder b({-46, -12, -46}, {47, 44, 47}, c.scale);
    const float h = rng.range(13.0f, 20.0f), rx = rng.range(11.0f, 15.0f), rz = rng.range(9.0f, 13.0f);
    const int n = rng.rangeInt(4, 6);
    for (int i = 0; i < n; ++i) {
        const float a = PI * 0.5f + (static_cast<float>(i) - (n - 1) * 0.5f) * 1.7f * PI / n; // open to the front
        slab(b, vec3(std::cos(a) * rx, h * 0.5f - 4.0f, std::sin(a) * rz), vec3(6.0f, h * 0.5f + 4.0f, 2.4f), PI * 0.5f - a + rng.range(-0.15f, 0.15f), rng.range(-0.08f, 0.08f), 0, ms, rng.next());
    }
    const bool fallen = rng.chance(0.25f); // the capstone slid off at the back
    slab(b, vec3(rng.range(-2.0f, 2.0f), fallen ? h * 0.62f : h + 2.5f, fallen ? rz * 0.9f : 0.0f), vec3(rx + 8.0f, 4.0f, rz + 8.0f), rng.range(-0.3f, 0.3f), fallen ? 0.55f : rng.range(-0.1f, 0.1f), rng.range(-0.07f, 0.07f), ms, rng.next());
    debris(b, rng, vec3(0, 0, 0), 34.0f, 14, ms);
    return b.build();
}

// Standing stone, now and then with a carved ring, leaning a little; rarely lying in the grass.
VoxelModel menhir(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const float h = c.lenRange("height", 16.0f, 42.0f), w = h * rng.range(0.14f, 0.2f) + 1.5f;
    const int e = static_cast<int>(h) + 8;
    ModelBuilder b({-e, -14, -e}, {e + 1, e + 6, e + 1}, c.scale);
    const float yaw = rng.range(0.0f, PI);
    if (rng.chance(0.12f)) {
        slab(b, vec3(0, w * 0.5f, 0), vec3(w, w * 0.7f, h * 0.5f), yaw, rng.range(-0.06f, 0.06f), 0, ms, rng.next());
        return b.build();
    }
    const u64 s = rng.next();
    const vec2 lean(rng.range(-0.12f, 0.12f), rng.range(-0.12f, 0.12f)), tip(rng.range(-0.3f, 0.3f), rng.range(-0.3f, 0.3f));
    b.field(vec3(-e, -12, -e), vec3(e, h + 4, e), [&](vec3 q) -> MaterialId {
        const float t = std::max(0.0f, q.y / h); // 0 foot .. 1 tip
        const vec2 d = vec2(q.x, q.z) - lean * q.y;
        const vec2 l(d.x * std::cos(yaw) + d.y * std::sin(yaw), -d.x * std::sin(yaw) + d.y * std::cos(yaw));
        const float taper = (1.15f - 0.5f * t) * std::sqrt(std::max(0.0f, 1.0f - std::pow(t, 7.0f))) * (1.0f + 0.16f * valueNoise3(vec3(q.x * 0.12f, q.y * 0.07f, q.z * 0.12f), s));
        if (t + glm::dot(tip, l) / h > 1.0f) return AIR; // slanting tip
        const float m = std::pow(std::abs(l.x) / (w * taper + 0.01f), 3.0f) + std::pow(std::abs(l.y) / (w * 0.62f * taper + 0.01f), 3.0f);
        if (m > 1.0f) return AIR;
        const float n = valueNoise3(vec3(q.x * 0.16f, q.y * 0.07f, q.z * 0.16f), s + 1);
        return n > 0.4f ? ms.light : n < -0.42f ? ms.dark : ms.main;
    });
    return b.build();
}

// ---------------------------------------------------------------------------- work in the hills and woods
// Collapsed adit: a rock face with a timbered portal in the slope, the gallery blocked after a few metres, rails, a
// tipped tub, the spoil heap running down in front.
VoxelModel mineAdit(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId timber = c.mat("timber", "timber_dark"), old = c.mats.id("planks_old"), rust = c.mats.id("iron_rust"), rustDark = c.mats.id("iron_rust_dark");
    ModelBuilder b({-74, -64, -128}, {75, 66, 104}, c.scale);
    const u64 seed = rng.next();
    const float z0 = 34.0f; // portal plane
    // Rock around the portal; its back is buried in the hillside.
    b.field(vec3(-52, -20, z0), vec3(52, 60, 100), [&](vec3 q) -> MaterialId {
        const float w = 40.0f + 9.0f * valueNoise3(q * 0.05f, seed), h = 38.0f + 10.0f * valueNoise3(vec3(q.x * 0.06f, 0, q.z * 0.05f), seed + 1) + (q.z - z0) * 0.18f;
        const float face = z0 + 5.0f + 5.0f * valueNoise3(q * 0.09f, seed + 2) + std::max(0.0f, q.y - 26.0f) * 0.5f;
        if (std::abs(q.x) > w || q.y > h * (1.0f - 0.35f * std::pow(std::abs(q.x) / w, 3.0f)) || q.z < face) return AIR;
        if (std::abs(q.x) < 9.5f && q.y >= 0.0f && q.y < 21.0f && q.z < z0 + 58.0f) return AIR; // gallery
        const float n = valueNoise3(vec3(q.x * 0.08f, q.y * 0.3f, q.z * 0.08f), seed + 3);
        return n > 0.3f ? ms.light : n < -0.3f ? ms.dark : ms.main;
    });
    debris(b, rng, vec3(0, 0, z0 + 50.0f), 13.0f, 70, ms); // the fall
    for (int k = 0; k < 4; ++k) { // sets of props, the second one cracked
        const float z = z0 + 1.0f + k * 13.0f;
        const float lean = k == 1 ? 3.0f : 0.0f;
        for (const int s : {-1, 1}) b.capsule(vec3(s * 8.5f, -3, z), vec3(s * 7.5f + lean, 19.0f - (k == 1 && s > 0 ? 4.0f : 0.0f), z), 1.5f, 1.4f, timber);
        b.capsule(vec3(-10.0f, 20.0f, z), vec3(10.0f, k == 1 ? 15.5f : 20.0f, z), 1.6f, 1.5f, timber);
    }
    for (int x = -8; x <= 8; x += 3) b.box({x, 22, static_cast<int>(z0)}, {x + 1, 23, static_cast<int>(z0) + 44}, old); // lagging boards
    // Rails on sleepers from the fall out to the tip.
    for (int z = -52; z < static_cast<int>(z0) + 44; ++z) {
        if ((z + 200) % 7 < 2) b.box({-6, -1, z}, {6, 0, z}, old);
        if (hashToFloat(hash2(z / 9, 2, seed)) < 0.85f) b.set({-4, 1, z}, rust);
        if (hashToFloat(hash2(z / 9, 3, seed)) < 0.85f) b.set({4, 1, z}, rust);
    }
    { // tub, lying on its side
        const vec3 p(rng.range(14.0f, 20.0f) * (rng.chance(0.5f) ? 1.0f : -1.0f), 5.0f, rng.range(-24.0f, 6.0f));
        b.field(p - vec3(8, 6, 10), p + vec3(8, 6, 10), [&](vec3 q) -> MaterialId {
            const vec3 d = glm::abs(q - p);
            if (d.x > 6.0f || d.y > 5.0f || d.z > 8.0f) return AIR;
            if (d.x < 4.8f && d.z < 6.8f && q.y - p.y > -20.0f && (q.x - p.x) * (p.x > 0 ? 1.0f : -1.0f) > -3.8f && d.y < 3.8f) return AIR;
            return std::abs(d.z - 5.0f) < 0.6f ? rustDark : old;
        });
        for (const int s : {-1, 1}) cartWheel(b, p + vec3(p.x > 0 ? -6.5f : 6.5f, s * 2.8f, s * 4.0f), vec3(0, 0, 1), vec3(0, 1, 0), 2.4f, rust, rustDark);
    }
    // Spoil heap: a tongue of broken rock from the end of the rails down the slope.
    b.field(vec3(-46, -60, -126), vec3(46, 6, -28), [&](vec3 q) -> MaterialId {
        const float t = (-30.0f - q.z) / 92.0f; // 0 at the tip edge .. 1 at the foot
        const float w = 16.0f + 26.0f * std::sqrt(std::max(t, 0.0f)) + 4.0f * valueNoise3(q * 0.08f, seed + 5);
        const float h = 1.0f - 56.0f * std::max(0.0f, t - 0.18f) - 9.0f * std::pow(std::abs(q.x) / w, 2.0f) + 1.5f * valueNoise3(q * 0.3f, seed + 6);
        if (std::abs(q.x) > w || q.y > h) return AIR;
        const u64 s = hash3(fdiv(static_cast<int>(std::floor(q.x)), 2), fdiv(static_cast<int>(std::floor(q.y)), 2), fdiv(static_cast<int>(std::floor(q.z)), 2), seed);
        return hashToFloat(s) < 0.3f ? ms.dark : hashToFloat(s) < 0.45f ? ms.light : hashToFloat(s) < 0.6f ? c.mats.id("gravel") : hashToFloat(s) < 0.63f ? c.mats.id("ochre_rock") : ms.main;
    });
    // Pick leaning at the portal, a cold lantern on a nail.
    b.capsule(vec3(13, 0, z0 - 1), vec3(12, 11, z0 + 2), 0.6f, 0.6f, old);
    b.capsule(vec3(8.5f, 10.5f, z0 + 1), vec3(15.5f, 11.0f, z0 + 2), 0.6f, 0.5f, rustDark);
    b.box({-10, 13, static_cast<int>(z0) - 3}, {-9, 15, static_cast<int>(z0) - 2}, c.mats.id("iron_dark"));
    const LeafTones tones = wildLeaves(c);
    for (int k = 0; k < 5; ++k) shrub(b, rng, vec3((k % 2 ? 1 : -1) * rng.range(26.0f, 52.0f), 0, rng.range(-6.0f, 26.0f)), rng.range(5.0f, 9.0f), tones);
    if (rng.chance(0.6f)) selfSownTree(b, rng, vec3(rng.chance(0.5f) ? 38.0f : -38.0f, 0, 12.0f), rng.range(48.0f, 70.0f), c.mats.id("birch_bark"), {c.mats.id("birch_leaves_dark"), c.mats.id("birch_leaves"), c.mats.id("birch_leaves_light")});
    return b.build();
}

// Woodcutters' camp: a ridge tent with a torn side, chopping block with the axe, fire ring with a kettle on a tripod,
// log seats, cords of wood, felled trunks and stumps.
VoxelModel woodcutterCamp(Ctx& c) {
    Rng& rng = c.rng;
    const MaterialId bark = c.mat("bark", "oak_bark_dark"), cut = c.mats.id("wood_cut"), cloth = c.mats.id("sail_rot"), timber = c.mats.id("timber_dark");
    const MaterialId iron = c.mats.id("iron_dark"), stone = c.mats.id("stone"), ash = c.mats.id("ash"), coal = c.mats.id("charcoal"), chips = c.mats.id("leaf_litter");
    ModelBuilder b({-84, -8, -84}, {85, 40, 85}, c.scale);
    const u64 seed = rng.next();
    for (int z = -70; z <= 70; ++z) // trodden ground with chips and litter
        for (int x = -70; x <= 70; ++x) {
            const float r = glm::length(vec2(x, z)) + 12.0f * valueNoise3(vec3(x, 0, z) * 0.06f, seed);
            if (r > 58.0f) continue;
            const float h = hashToFloat(hash3(x, 0, z, seed));
            b.set({x, -1, z}, h < 0.05f ? cut : h < 0.45f - r * 0.004f ? c.mats.id("dirt") : chips);
        }
    // Tent, open to the front.
    const int side = rng.chance(0.5f) ? 1 : -1;
    const vec3 t(side * 30.0f, 0, 24.0f);
    const float th = 19.0f, tw = 15.0f, tl = 17.0f;
    const bool torn = rng.chance(0.7f);
    b.field(t - vec3(tw + 2, 1, tl + 2), t + vec3(tw + 2, th + 2, tl + 2), [&](vec3 q) -> MaterialId {
        const vec3 d = q - t;
        if (std::abs(d.z) > tl) return AIR;
        const float sag = 2.2f * (1.0f - std::pow(d.z / tl, 2.0f));
        const float surf = (th - sag) * (1.0f - std::abs(d.x) / tw) - 1.2f * std::sin(std::abs(d.x) / tw * PI);
        const bool skin = d.y > surf - 1.3f && d.y < surf + 0.4f, back = d.z > tl - 1.0f && d.y < surf;
        if (!skin && !back) return AIR;
        if (torn && d.x * side > 2.0f && valueNoise3(q * vec3(0.12f, 0.12f, 0.2f), seed + 1) > 0.12f) return AIR;
        return cloth;
    });
    for (const float z : {-tl, tl}) b.capsule(t + vec3(0, -3, z), t + vec3(0, th + 2, z), 0.8f, 0.7f, timber);
    b.capsule(t + vec3(0, th - 0.5f, -tl - 1), t + vec3(0, th - 0.5f, tl + 1), 0.7f, 0.7f, timber);
    b.box(fl(t) + ivec3(-9, 0, -8), fl(t) + ivec3(-2, 1, 13), c.mats.id("thatch")); // straw bed
    // Fire ring, tripod, kettle.
    const vec3 f(-side * 6.0f, 0, -8.0f);
    for (float a = 0; a < 2 * PI; a += 0.62f) b.blob(f + vec3(std::cos(a) * 7.0f, 0.3f, std::sin(a) * 7.0f), vec3(2.1f, 1.7f, 1.9f), stone, 0.2f, 0.5f, rng.next(), false);
    for (int z = -5; z <= 5; ++z)
        for (int x = -5; x <= 5; ++x)
            if (x * x + z * z < 30) b.set(fl(f) + ivec3(x, -1, z), hashToFloat(hash3(x, 1, z, seed)) < 0.5f ? ash : coal);
    roundLog(b, f + vec3(-4, 0.6f, -1), f + vec3(4, 0.8f, 2), 1.0f, coal, coal);
    for (int k = 0; k < 3; ++k) b.capsule(f + vec3(std::cos(k * 2.1f + 0.4f) * 9.0f, -1, std::sin(k * 2.1f + 0.4f) * 9.0f), f + vec3(0, 19, 0), 0.6f, 0.6f, timber);
    b.box(fl(f) + ivec3(0, 10, 0), fl(f) + ivec3(0, 18, 0), iron);
    b.field(f + vec3(-4, 4, -4), f + vec3(5, 11, 5), [&](vec3 q) -> MaterialId {
        const vec3 d = q - f - vec3(0.5f, 7.5f, 0.5f);
        const float r = glm::length(d * vec3(1, 1.1f, 1));
        return r < 3.6f && r > 2.4f && d.y < 1.8f ? iron : AIR;
    });
    // Seats, chopping block, split wood around it.
    roundLog(b, f + vec3(-14, 1.6f, -9), f + vec3(-12, 1.6f, 9), 2.3f, bark, cut);
    roundLog(b, f + vec3(-8, 1.6f, -15), f + vec3(9, 1.6f, -16), 2.2f, bark, cut);
    const vec3 bl(-side * 34.0f, 0, 14.0f);
    b.field(bl - vec3(6, 1, 6), bl + vec3(6, 6, 6), [&](vec3 q) -> MaterialId {
        const float r = glm::length(vec2(q.x - bl.x, q.z - bl.z));
        return r > 4.6f || q.y > 5.5f ? AIR : q.y > 4.6f && r < 3.8f ? cut : bark;
    });
    b.capsule(bl + vec3(0.5f, 6.5f, 0), bl + vec3(8.0f, 12.0f, 2.0f), 0.6f, 0.6f, c.mats.id("planks_old")); // the axe
    b.box(fl(bl) + ivec3(-1, 5, -1), fl(bl) + ivec3(1, 8, 0), iron);
    for (int k = 0; k < 14; ++k) {
        const vec3 p = bl + vec3(rng.range(-14.0f, 14.0f), 0.8f, rng.range(-14.0f, 14.0f));
        if (glm::length(vec2(p.x - bl.x, p.z - bl.z)) < 7.0f) continue;
        const float a = rng.range(0.0f, PI);
        roundLog(b, p, p + vec3(std::cos(a), 0, std::sin(a)) * 4.0f, 1.1f, bark, cut);
    }
    if (rng.chance(0.75f)) woodStack(b, rng, vec3(-side * 62.0f, 0, -30.0f), false, rng.range(18.0f, 38.0f), 14.0f, bark, cut, timber);
    if (rng.chance(0.7f)) woodStack(b, rng, vec3(-26.0f, 0, 54.0f), true, 30.0f, 11.0f, bark, cut, timber);
    // Trunks ready for hauling, three below and one or two on top.
    const vec3 lp(side * 34.0f, 0, -46.0f);
    const bool pile = rng.chance(0.7f);
    if (pile) for (int k = 0; k < 3; ++k) roundLog(b, lp + vec3(-26 + rng.range(-3.0f, 3.0f), 3.0f, k * 7.2f), lp + vec3(24 + rng.range(-5.0f, 5.0f), 3.0f, k * 7.2f), 3.5f, bark, cut);
    if (pile) for (int k = 0, n = rng.rangeInt(0, 2); k < n; ++k) roundLog(b, lp + vec3(-24, 9.0f, 3.6f + k * 7.2f), lp + vec3(22, 9.0f, 3.6f + k * 7.2f), 3.3f, bark, cut);
    for (int k = 0; k < 7; ++k) { // stumps at the edge
        if (rng.chance(0.25f)) continue;
        const float a = k * 0.9f + rng.range(-0.4f, 0.4f), r = rng.range(62.0f, 78.0f), s = rng.range(3.0f, 5.0f);
        const vec3 p(std::cos(a) * r, 0, std::sin(a) * r);
        b.field(p - vec3(8, 4, 8), p + vec3(8, 6, 8), [&](vec3 q) -> MaterialId {
            const float d = glm::length(vec2(q.x - p.x, q.z - p.z)), w = s + std::max(0.0f, 1.5f - q.y) * 0.7f;
            return d > w || q.y > 4.5f ? AIR : q.y > 3.6f && d < s - 0.9f ? cut : bark;
        });
    }
    return b.build();
}

// Wayside marks: a Bildstock (pillar shrine), a wooden cross with a little roof, a mossy atonement cross, a milestone,
// a signpost whose boards nobody can read any more.
VoxelModel wayside(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const MaterialId timber = c.mats.id("timber_dark"), old = c.mats.id("planks_old"), moss = c.mats.id("moss"), shingle = c.mats.id("shingles");
    ModelBuilder b({-22, -10, -22}, {23, 44, 23}, c.scale);
    const int kind = static_cast<int>(c.num("kind", static_cast<float>(rng.rangeInt(0, 4))));
    const u64 s = rng.next();
    const auto stone = [&](ivec3 lo, ivec3 hi, MaterialId m) {
        for (int z = lo.z; z <= hi.z; ++z)
            for (int y = lo.y; y <= hi.y; ++y)
                for (int x = lo.x; x <= hi.x; ++x) b.set({x, y, z}, valueNoise3(vec3(x, y, z) * 0.3f, s) > 0.42f ? moss : m);
    };
    if (kind == 0) { // Bildstock
        stone({-5, -6, -5}, {5, 2, 5}, ms.dark);
        stone({-2, 3, -2}, {2, 16, 2}, ms.main);
        stone({-3, 17, -3}, {3, 18, 3}, ms.light);
        stone({-4, 19, -4}, {4, 27, 4}, ms.light);
        b.box({-2, 20, -4}, {2, 25, -1}, AIR); // niche with a small figure
        b.box({0, 20, -2}, {0, 22, -2}, c.mats.id("statue_stone"));
        b.set({0, 23, -2}, c.mats.id("plaster_cream"));
        for (int k = 0; k < 5; ++k) b.box({-5 + k, 28 + k, -5}, {5 - k, 28 + k, 5}, k == 4 ? ms.dark : ms.main);
        b.box({0, 33, 0}, {0, 37, 0}, c.mats.id("iron_dark")), b.box({-1, 36, 0}, {1, 36, 0}, c.mats.id("iron_dark"));
    } else if (kind == 1) { // wooden cross under a roof
        const float l = rng.range(-1.5f, 1.5f);
        b.capsule(vec3(0, -6, 0), vec3(l, 34, 0), 1.3f, 1.1f, timber);
        b.capsule(vec3(l * 0.7f - 7, 24, 0), vec3(l * 0.7f + 7, 24, 0), 1.0f, 1.0f, timber);
        for (int k = 0; k < 9; ++k)
            for (const int d : {-1, 1}) b.box({static_cast<int>(l) + d * k, 37 - k, -3}, {static_cast<int>(l) + d * k, 37 - k, 3}, shingle);
        stone({-3, -3, -3}, {3, 1, 3}, ms.main);
    } else if (kind == 2) { // low stone cross, sunken
        b.field(vec3(-10, -8, -3), vec3(10, 16, 3), [&](vec3 q) -> MaterialId {
            const float x = q.x - q.y * 0.12f;
            const bool in = (std::abs(x) < 2.6f && q.y < 13.0f) || (std::abs(x) < 7.0f && std::abs(q.y - 7.5f) < 2.4f);
            return !in || std::abs(q.z) > 1.7f ? AIR : valueNoise3(q * 0.3f, s) > 0.15f ? moss : ms.main;
        });
    } else if (kind == 3) { // milestone
        b.field(vec3(-5, -8, -4), vec3(5, 15, 4), [&](vec3 q) -> MaterialId {
            const bool in = std::abs(q.x) < 3.6f && std::abs(q.z) < 2.4f && (q.y < 9.0f || glm::length(vec2(q.x, q.y - 9.0f)) < 3.6f);
            if (!in) return AIR;
            if (q.z < -1.4f && std::abs(q.x) < 1.9f && q.y > 5.0f && q.y < 10.0f && static_cast<int>(q.y) % 2 == 0) return ms.dark; // worn lettering
            return valueNoise3(q * 0.3f, s) > 0.35f ? moss : ms.light;
        });
    } else { // signpost
        b.capsule(vec3(0, -6, 0), vec3(1, 27, 0), 1.2f, 1.0f, timber);
        for (int k = 0; k < rng.rangeInt(2, 3); ++k) {
            const float a = rng.range(0.0f, 2 * PI), y = 24.0f - k * 5.0f;
            const vec3 d(std::cos(a), rng.range(-0.25f, 0.05f), std::sin(a));
            for (float t = 0; t < 12.0f; t += 0.5f)
                for (int h = 0; h < 3; ++h) b.set(fl(vec3(0.5f, y + h, 0.5f) + d * t), old);
        }
        stone({-2, -3, -2}, {3, 0, 2}, ms.main);
    }
    const MaterialId blooms[3] = {c.mats.id("flower_white"), c.mats.id("flower_yellow"), c.mats.id("flower_purple")};
    for (int k = 0; k < 26; ++k) {
        const ivec3 p(rng.rangeInt(-10, 10), 0, rng.rangeInt(-10, 10));
        if (b.get(p) != AIR) continue;
        const int h = rng.rangeInt(2, 5);
        for (int y = 0; y < h; ++y) b.setIfAir(p + ivec3(0, y, 0), c.mats.id("grass_blade_dark"));
        if (rng.chance(0.4f)) b.setIfAir(p + ivec3(0, h, 0), blooms[k % 3]);
    }
    return b.build();
}

// Shepherds' hut of the high pastures: a corbelled round hut of dry stones, half fallen in some, with a sheepfold ring,
// a stone bench and a water trough.
VoxelModel shepherdHut(Ctx& c) {
    Rng& rng = c.rng;
    const Masonry ms = masonry(c);
    const float r0 = rng.range(19.0f, 24.0f), H = r0 * rng.range(1.35f, 1.6f);
    ModelBuilder b({-96, -28, -84}, {97, 48, 85}, c.scale);
    const u64 seed = rng.next();
    const vec2 hc(rng.chance(0.5f) ? -34.0f : 34.0f, 0.0f);
    const bool fallen = rng.chance(0.4f);
    const float fa = rng.range(0.3f, PI - 0.3f); // the back side falls
    b.field(vec3(hc.x - 30, -26, -30), vec3(hc.x + 30, H + 3, 30), [&](vec3 q) -> MaterialId {
        const vec2 d(q.x - hc.x, q.z);
        const float r = glm::length(d), ang = std::atan2(d.y, d.x);
        const float yy = std::floor(q.y / 2.0f) * 2.0f; // courses, each a little further in
        const float shell = yy < 6.0f ? r0 : r0 * std::sqrt(std::max(0.0f, 1.0f - std::pow((yy - 6.0f) / (H - 4.0f), 2.0f)));
        const float rough = 0.8f * valueNoise3(vec3(ang * 9.0f, yy, 0), seed);
        if (r > shell + rough || (q.y >= 0.0f && r < shell - 6.0f)) return AIR;
        if (fallen && q.y > 9.0f + 6.0f * valueNoise3(vec3(ang * 3.0f, 1, 0), seed) && glm::dot(d / r, vec2(std::cos(fa), std::sin(fa))) > 0.15f) return AIR;
        if (d.y < 0.0f && std::abs(d.x) < 4.0f && q.y >= 0.0f && q.y < 13.0f) return AIR; // door
        if (d.y < 0.0f && std::abs(d.x) < 7.0f && q.y >= 13.0f && q.y < 15.5f && r > shell - 5.0f) return ms.light; // lintel
        const int blk = static_cast<int>(std::floor((ang + PI) * r0 / 4.0f + hashToFloat(hash2(static_cast<int>(yy), 1, seed))));
        const float h = hashToFloat(hash3(static_cast<int>(yy), blk, 0, seed));
        return h < 0.16f ? ms.dark : h > 0.86f ? ms.light : ms.main;
    });
    if (fallen) debris(b, rng, vec3(hc.x + std::cos(fa) * r0, 0, std::sin(fa) * r0), 15.0f, 40, ms);
    // Fold: an uneven ring wall starting and ending at the hut, a gap for the hurdle.
    const float s = hc.x < 0 ? 1.0f : -1.0f;
    const vec2 fc(-s * -26.0f, 6.0f);
    const float fr = rng.range(46.0f, 56.0f);
    b.field(vec3(fc.x - 66, -14, fc.y - 66), vec3(fc.x + 66, 14, fc.y + 66), [&](vec3 q) -> MaterialId {
        const vec2 d(q.x - fc.x, q.z - fc.y);
        const float ang = std::atan2(d.y, d.x), r = glm::length(d), R = fr + 6.0f * valueNoise3(vec3(std::cos(ang), std::sin(ang), 0) * 1.4f, seed + 1);
        if (std::abs(r - R) > 2.8f - q.y * 0.06f) return AIR;
        if (std::abs(std::remainder(ang + PI * 0.5f, 2 * PI)) * R < 7.0f) return AIR; // gate to the front
        if (glm::length(vec2(q.x - hc.x, q.z)) < r0 - 5.0f) return AIR;
        if (q.y > broken(ang * R + 400.0f, 3.0f, 12.0f, 30.0f, seed + 2)) return AIR;
        const float h = hashToFloat(hash3(static_cast<int>(std::floor(q.y / 2.5f)), static_cast<int>(std::floor((ang + PI) * R / 4.5f)), 0, seed + 3));
        return h < 0.16f ? ms.dark : h > 0.86f ? ms.light : ms.main;
    });
    b.box({static_cast<int>(hc.x) - 18, 0, -static_cast<int>(r0) - 5}, {static_cast<int>(hc.x) - 7, 3, -static_cast<int>(r0) - 1}, ms.light); // bench
    { // trough hollowed from a trunk
        const ivec3 t(static_cast<int>(fc.x) - 10, 0, static_cast<int>(fc.y) + 12);
        b.box(t, t + ivec3(20, 5, 7), c.mats.id("planks_old"));
        b.box(t + ivec3(1, 2, 1), t + ivec3(19, 5, 6), AIR);
        if (rng.chance(0.6f)) b.box(t + ivec3(1, 2, 1), t + ivec3(19, 3, 6), c.mats.id("water"));
    }
    for (int k = 0; k < 3; ++k) { // the hurdle, thrown down
        const vec3 p(fc.x - 8.0f, 0.6f + k, fc.y - fr - 8.0f);
        b.capsule(p + vec3(0, 0, k * 2.5f), p + vec3(17, 0, k * 2.5f + 2.0f), 0.7f, 0.7f, c.mats.id("deadwood"));
    }
    return b.build();
}

} // namespace

GenFn ruinGenerator(const std::string& name) {
    static const std::unordered_map<std::string, GenFn> r = {
        {"castle_ruin", castleRuin}, {"chapel_ruin", chapelRuin},       {"mill_ruin", millRuin}, {"village_house", villageHouse}, {"village_well", villageWell}, {"rubble_heap", rubbleHeap}, {"barrow", barrow},         {"dolmen", dolmen},
        {"menhir", menhir},          {"mine_adit", mineAdit},           {"wayside", wayside},    {"shepherd_hut", shepherdHut}, {"woodcutter_camp", woodcutterCamp},
    };
    const auto it = r.find(name);
    return it == r.end() ? nullptr : it->second;
}

} // namespace vox::generators::kit
