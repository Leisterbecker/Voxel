// Titan's hand (D-H20), a wonder: a petrified hand of 40 m rises out of the floor of a hall, palm up, the fingers half
// closed. A stair winds around the forearm to a garden in the palm. See Wonders.hpp; the hall is CaveForm::Type::RootHall.
// Lengths in voxels, frame: x towards the two passages and along the fingers, y up from the floor, z across (thumb at
// +z, times w.turn: left or right hand).
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vox {
namespace {
constexpr float PI = std::numbers::pi_v<float>;
constexpr float PALM = 236.0f;                          // height of the garden's edge and of the head of the stair
constexpr float STAIR = 81.0f, STAIR_HALF = 13.0f;      // distance of its middle from the axis, half width
constexpr float TURN = 0.85f * 2.0f * PI, RISER = 5.0f; // less than one turn, so it stays clear of the palm
constexpr float HEAD = 26.0f;
constexpr vec2 GARDEN{44.0f, 0.0f}, WIDE{108.0f, 84.0f}; // middle and radii
constexpr vec2 POOL{96.0f, -34.0f}, TREE{46.0f, 16.0f};
constexpr float POOL_R = 17.0f;

float sq(float x) { return x * x; }
float smax(float a, float b, float k) {
    const float h = std::max(k - std::abs(a - b), 0.0f) / k;
    return std::max(a, b) + h * h * k * 0.25f;
}

// Ids of the pieces: 1 = arm and palm, 2.. = fingers (2 thumb, 3 index .. 6 little), 7 = tip on the floor.
constexpr u32 ID_PALM = 1, ID_THUMB = 2, ID_FALLEN = 7;

vec4 at(vec3 p, float r) { return vec4(p, r); }
void chain(std::vector<RootPiece>& out, const std::vector<vec4>& path, vec3 side, RootPiece::Kind kind, u32 id) {
    float s = 0.0f;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        const vec3 a(path[i]), b(path[i + 1]);
        out.push_back({a, b, path[i].w, path[i + 1].w, s, side, kind, id});
        s += glm::length(b - a);
    }
}

// Garden: 0 in the middle .. 1 at its edge, and the height of its ground.
float gardenEdge(vec2 q, u64 seed) { return std::sqrt(sq((q.x - GARDEN.x) / WIDE.x) + sq((q.y - GARDEN.y) / WIDE.y)) + 0.07f * valueNoise3(vec3(q.x * 0.05f, 0.5f, q.y * 0.05f), seed + 31); }
float gardenTop(vec2 q, float edge, u64 seed) {
    const float hills = PALM + 9.0f * std::max(1.0f - edge * edge, -0.6f) + 2.5f * valueNoise3(vec3(q.x * 0.045f, 0.5f, q.y * 0.045f), seed + 32) * glm::smoothstep(1.0f, 0.7f, edge);
    return glm::mix(PALM + 6.0f, hills, glm::smoothstep(POOL_R + 5.0f, POOL_R + 18.0f, glm::length(q - POOL)));
}

struct StairHit {
    float side = 1e6f, top = 0.0f, t = -1.0f; // from its middle line, height, place on it
};
StairHit stairAt(vec3 p) {
    StairHit s;
    const float r = std::sqrt(sq(p.x) + sq(p.z));
    if (r - STAIR > STAIR_HALF + 4.0f || STAIR - r > STAIR_HALF + 16.0f) return s;
    float left = PI - std::atan2(p.z, p.x); // angle to go, 0..2 pi
    if (left > TURN + 0.3f) return s;
    s.side = r - STAIR, s.t = 1.0f - left / TURN;
    s.top = s.t <= 0.0f ? 0.0f : std::ceil(PALM * s.t / RISER) * RISER - (PALM - std::floor(PALM / RISER) * RISER > 0.0f && s.t > 0.98f ? RISER - (PALM - std::floor(PALM / RISER) * RISER) : 0.0f);
    return s;
}
} // namespace

void layTitanHand(Wonder& w, const CaveForm& f) {
    Rng rng(hashCombine(w.seed, 0x7174));
    using K = RootPiece::Kind;
    auto& out = w.roots;
    w.turn = rng.chance(0.5f) ? 1.0f : -1.0f;
    // Forearm, heel and the bones of the palm.
    const vec3 none(0, 0, 1);
    chain(out, {at({-14, -45, 0}, 74), at({-10, 60, 0}, 62), at({-10, 150, 0}, 50), at({-12, 185, 0}, 54)}, none, K::Root, ID_PALM);
    chain(out, {at({-32, 200, -40}, 33), at({-32, 200, 40}, 33)}, none, K::Root, ID_PALM);
    const vec3 knuckle[4] = {{130, 212, 64}, {142, 216, 21}, {136, 213, -22}, {116, 207, -63}}; // index .. little
    for (const vec3& k : knuckle) chain(out, {at({-8, 199, 0.55f * k.z}, 33), at({60, 203, 0.8f * k.z}, 28), at(k, 24)}, none, K::Root, ID_PALM);
    // Fingers: three pieces each, more and more bent. side = back of the finger, there sits the nail.
    const int lost = rng.chance(0.65f) ? (rng.chance(0.5f) ? 0 : 3) : -1; // broken off: index or little finger
    const float longs[4] = {0.94f, 1.0f, 0.95f, 0.76f}, thick[4] = {1.0f, 1.03f, 0.98f, 0.86f};
    for (int i = 0; i < 4; ++i) {
        float up = glm::radians(rng.range(30.0f, 46.0f)), bend = glm::radians(rng.range(27.0f, 38.0f));
        const float out_z = 0.17f * knuckle[i].z / 64.0f;
        const float lengths[3] = {92, 62, 45}, radii[4] = {22, 20, 18.5f, 14.5f};
        vec3 p = knuckle[i];
        float s = 0.0f;
        for (int j = 0; j < 3; ++j) {
            const vec3 dir = glm::normalize(vec3(std::cos(up), std::sin(up), out_z)), back(std::sin(up), -std::cos(up), 0.0f);
            float l = lengths[j] * longs[i];
            if (i == lost && j == 1) l *= 0.45f;
            const vec3 q = p + dir * l;
            out.push_back({p, q, radii[j] * thick[i], radii[j + 1] * thick[i], s, back, K::Root, ID_THUMB + 1 + static_cast<u32>(i)});
            p = q, s += l, up += bend;
            if (i == lost && j == 1) { w.broken = static_cast<u32>(i) + 1, w.bite = s; break; }
        }
    }
    {
        const vec3 a(6, 198, 52), b(50, 216, 108), c(80, 264, 134), d(94, 322, 128), e(97, 360, 112);
        const vec3 back = glm::normalize(vec3(0.35f, -0.1f, 1.0f));
        chain(out, {at(a, 36), at(b, 28), at(c, 22.5f), at(d, 21), at(e, 16)}, back, K::Root, ID_THUMB);
    }
    if (lost >= 0) { // its end lies on the floor
        const float a = rng.range(-0.5f, 0.5f), r = std::min(270.0f, 0.6f * f.a), k = thick[lost], l = longs[lost];
        const vec3 p(std::cos(a) * r, 14.0f * k, std::sin(a) * r), d(-std::sin(a + 0.4f), 0.0f, std::cos(a + 0.4f)), e = glm::normalize(d + vec3(std::cos(a), 0.05f, std::sin(a)) * 0.45f);
        chain(out, {at(p, 19.0f * k), at(p + d * 34.0f * l, 18.0f * k), at(p + d * 34.0f * l + e * 45.0f * l, 14.5f * k)}, {0, 1, 0}, K::Root, ID_FALLEN);
    }
    // Tree of the garden: short bent trunk, a round crown, golden fruit (leaves with a radius below 0).
    u32 id = 10;
    const vec3 foot(TREE.x, gardenTop(TREE, gardenEdge(TREE, w.seed), w.seed) - 5.0f, TREE.y);
    const float lean = rng.uniform() * 2.0f * PI, tall = rng.range(34.0f, 42.0f);
    const vec3 off(std::cos(lean) * 7.0f, 0.0f, std::sin(lean) * 7.0f), fork = foot + vec3(0, tall, 0) + off * 0.4f;
    chain(out, {at(foot, 8.5f), at(foot + vec3(0, 0.45f * tall, 0) + off, 5.6f), at(fork, 5.2f)}, none, K::Guide, id++);
    for (int i = 0; i < 7; ++i) {
        const float a = (i + rng.range(-0.25f, 0.25f)) * 2.0f * PI / 7.0f, r = rng.range(22.0f, 36.0f), up = rng.range(14.0f, 36.0f);
        const vec3 tip = fork + vec3(std::cos(a) * r, up, std::sin(a) * r);
        chain(out, {at(fork - vec3(0, 3, 0), 3.8f), at(glm::mix(fork, tip, 0.55f) + vec3(0, 6, 0), 2.6f), at(tip, 1.5f)}, none, K::Guide, id++);
        const float big = rng.range(13.0f, 17.5f);
        w.leaves.push_back(vec4(tip + vec3(0, 3, 0), big));
        for (int k = 0; k < 2; ++k) {
            const float b = rng.uniform() * 2.0f * PI;
            w.leaves.push_back(vec4(tip + vec3(std::cos(b) * big * 0.75f, 3.0f - 0.72f * big - rng.uniform() * 3.0f, std::sin(b) * big * 0.75f), -2.3f));
        }
    }
    w.leaves.push_back(vec4(fork + vec3(0, 38, 0), 17.0f));
    // The light: a crystal in the roof above the palm, and splinters of it on the floor that light the arm from below.
    {
        const vec3 top(GARDEN.x + 12.0f, f.h + 4.0f, 0.0f);
        chain(out, {at(top, 9.0f), at(top - vec3(4, 74, 0), 6.5f), at(top - vec3(5, 88, 0), 1.0f)}, none, K::Shard, id++);
        for (int i = 0; i < 5; ++i) {
            const float a = (i + rng.range(-0.3f, 0.3f)) * 2.0f * PI / 5.0f, l = rng.range(30.0f, 48.0f), o = rng.range(0.35f, 0.7f);
            const vec3 b = top + vec3(std::cos(a), 0.0f, std::sin(a)) * 7.0f, e = glm::normalize(vec3(std::cos(a) * o, -1.0f, std::sin(a) * o));
            chain(out, {at(b, 5.0f), at(b + e * l, 3.6f), at(b + e * (l + 8.0f), 0.8f)}, none, K::Shard, id++);
        }
        for (int i = 0; i < 6; ++i) { // three on each side, clear of the way through the hall
            const float a = (i < 3 ? 0.5f : 1.5f) * PI + (static_cast<float>(i % 3) - 1.0f) * 0.75f + rng.range(-0.15f, 0.15f), r = rng.range(118.0f, 165.0f), l = rng.range(14.0f, 27.0f), o = rng.range(0.1f, 0.6f);
            const vec3 b(std::cos(a) * r, -3.0f, std::sin(a) * r), e = glm::normalize(vec3(std::cos(a) * o, 1.0f, std::sin(a) * o));
            chain(out, {at(b, 4.6f), at(b + e * l, 3.4f), at(b + e * (l + 6.0f), 0.8f)}, none, K::Shard, id++);
        }
        for (float side : {-1.0f, 1.0f}) { // two large ones before the back of the fingers
            const float a = side * rng.range(0.72f, 0.9f), r = rng.range(275.0f, 320.0f), l = rng.range(36.0f, 50.0f);
            const vec3 b(std::cos(a) * r, -4.0f, std::sin(a) * r), e = glm::normalize(vec3(0.25f, 1.0f, side * 0.3f));
            chain(out, {at(b, 7.0f), at(b + e * l, 5.0f), at(b + e * (l + 9.0f), 0.8f)}, none, K::Shard, id++);
        }
    }
    // Creepers over the rim of the palm and from the fingers.
    for (int i = 0; i < 70; ++i) {
        vec3 p;
        if (i < 46) {
            const float a = rng.uniform() * 2.0f * PI;
            if (std::abs(std::remainder(a - PI, 2.0f * PI)) < 0.45f) continue; // the stair arrives there
            p = vec3(GARDEN.x + std::cos(a) * WIDE.x, PALM - 2.0f, std::sin(a) * WIDE.y * 1.06f);
        } else {
            const RootPiece& r = out[static_cast<size_t>(8 + rng.uniform() * 14.0f)];
            if (r.id == ID_FALLEN || r.kind != K::Root || r.a.y < 100.0f) continue;
            p = glm::mix(r.a, r.b, rng.uniform()) + glm::cross(glm::normalize(r.b - r.a), r.side) * r.rb * (rng.chance(0.5f) ? 0.9f : -0.9f);
        }
        const float drop = rng.range(22.0f, i < 46 ? 92.0f : 60.0f);
        chain(out, {at(p, 1.0f), at(p - vec3(rng.range(-3.0f, 3.0f), drop, rng.range(-3.0f, 3.0f)), 0.8f)}, none, K::Hair, id++);
    }
}

dvec3 titanHandSpot(const Wonder& w, float t) { // 0 floor .. 0.9 head of the stair .. 1 in the garden
    vec3 q;
    if (t <= 0.9f) {
        const float u = t / 0.9f, a = PI - (1.0f - u) * TURN;
        q = {std::cos(a) * STAIR, PALM * u, std::sin(a) * STAIR};
    } else {
        const vec2 g(glm::mix(-STAIR, 8.0f, (t - 0.9f) * 10.0f), 0.0f);
        q = {g.x, std::max(PALM, gardenTop(g, gardenEdge(g, w.seed), w.seed)), 0.0f};
    }
    q.z *= w.turn;
    return w.origin + dvec3(q.x * w.along.x - q.z * w.along.y, q.y, q.x * w.along.y + q.z * w.along.x);
}

void drawTitanHand(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const HandStyle& m, const MaterialRegistry& mats) {
    constexpr int N = CHUNK_SIZE, B = 8;
    const float step = static_cast<float>(1 << level), half = 0.5f * N * step;
    auto frame = [&](dvec3 p) { vec3 q = w.local(p); q.z *= w.turn; return q; };
    const vec3 center = frame(dvec3(origin) + dvec3(half));
    if (glm::length(vec2(center.x, center.z)) > 350.0f + 1.5f * half || center.y - half > w.form->h + 20.0f || center.y + half < -60.0f) return;
    thread_local std::vector<const RootPiece*> chunk, near;
    thread_local std::vector<vec4> clumps;
    auto close = [](const RootPiece& q, vec3 c, float r) {
        const vec3 d = q.b - q.a;
        const float h = std::clamp(glm::dot(c - q.a, d) / glm::dot(d, d), 0.0f, 1.0f);
        return glm::length(c - q.a - d * h) < r + 1.1f * std::max(q.ra, q.rb) + 12.0f;
    };
    chunk.clear();
    for (const RootPiece& r : w.roots) if (close(r, center, half * 1.7321f)) chunk.push_back(&r);
    const float reach = static_cast<float>(B) * step * 0.87f;
    const u64 seed = w.seed;

    // The hand alone: how far inside (> 0), and which piece lies there.
    struct Skin {
        float in = -1e6f, h = 0.0f, s = 0.0f, back = 0.0f; // on the piece 0..1, voxels from the root of the finger, towards its back
        const RootPiece* piece = nullptr;
    };
    auto hand = [&](vec3 p) {
        Skin best;
        float palm = -1e6f, finger = -1e6f, all = -1e6f;
        u32 id = ID_PALM;
        auto flush = [&] { all = std::max(all, id == ID_FALLEN ? finger : smax(palm, finger, 14.0f)); };
        for (const RootPiece* r : near) {
            if (r->kind != RootPiece::Kind::Root) continue;
            const vec3 d = r->b - r->a;
            const float len2 = glm::dot(d, d), h = std::clamp(glm::dot(p - r->a, d) / len2, 0.0f, 1.0f);
            const vec3 n = p - r->a - d * h;
            const float l = glm::length(n), radius = glm::mix(r->ra, r->rb, h);
            float in = radius - l;
            if (r->id != ID_PALM) in += 1.8f * std::exp(-sq(h * std::sqrt(len2) / 9.0f)); // joints
            if (in > best.in) best = {in, h, r->s + h * std::sqrt(len2), l > 0.5f ? glm::dot(n, r->side) / l : 0.0f, r};
            if (r->id == ID_PALM) { palm = smax(palm, in, 26.0f); continue; }
            if (r->id != id) { if (id != ID_PALM) flush(); id = r->id, finger = -1e6f; }
            finger = smax(finger, in, 9.0f);
        }
        if (id != ID_PALM) flush();
        best.in = std::max(palm, all);
        if (w.broken && best.piece && best.piece->id == ID_THUMB + w.broken) { // rough stump
            const RootPiece& r = *best.piece;
            const float past = r.s + glm::dot(p - r.a, glm::normalize(r.b - r.a)) - w.bite + 9.0f + 7.0f * valueNoise3(p * 0.09f, seed + 41);
            if (past > 0.0f) best.in = std::min(best.in, -past);
        }
        return best;
    };

    for (int bz = 0; bz < N; bz += B) for (int by = 0; by < N; by += B) for (int bx = 0; bx < N; bx += B) {
        const vec3 c = frame(dvec3(origin) + (dvec3(bx, by, bz) + 0.5 * B) * static_cast<double>(step));
        near.clear(), clumps.clear();
        for (const RootPiece* r : chunk) if (close(*r, c, reach)) near.push_back(r);
        for (const vec4& l : w.leaves) if (glm::length(vec3(l) - c) < std::abs(l.w) * 1.3f + reach) clumps.push_back(l);
        const float away = std::sqrt(sq(c.x) + sq(c.z));
        const bool low = away < 190.0f + reach && c.y < 30.0f + reach, stair = away < STAIR + 20.0f + reach && c.y < PALM + HEAD + reach && c.y > -30.0f - reach;
        const bool garden = c.y > PALM - 40.0f - reach && c.y < PALM + 130.0f + reach && std::abs(c.x - GARDEN.x) < 1.2f * WIDE.x + reach && std::abs(c.z) < 1.2f * WIDE.y + reach;
        if (near.empty() && clumps.empty() && !low && !stair && !garden) continue;
        for (int z = bz; z < bz + B; ++z) for (int y = by; y < by + B; ++y) for (int x = bx; x < bx + B; ++x) {
            const vec3 p = frame(dvec3(origin) + (dvec3(x, y, z) + 0.5) * static_cast<double>(step));
            MaterialId& v = ws[voxelIndex(x, y, z)];
            const float d = std::sqrt(sq(p.x) + sq(p.z));
            auto rock = [&](vec3 q) { return valueNoise3(q * 0.05f, seed + 42) + 0.5f * valueNoise3(q * 0.13f, seed + 43) > 0.38f ? m.dark : m.stone; };
            // Broken floor heaved up around the arm.
            if (low && d < 185.0f && p.y > -4.0f && p.y < 26.0f) {
                const vec2 cell = glm::floor(vec2(p.x + 7.0f * valueNoise3(p * 0.05f, seed + 44), p.z) / 17.0f);
                const float slab = hashToFloat(hash3(static_cast<i64>(cell.x), 3, static_cast<i64>(cell.y), seed));
                const float heap = 25.0f * std::exp(-std::max(d - 70.0f, 0.0f) / 34.0f) * (0.45f + 0.75f * slab) - 3.0f;
                if (p.y < heap) v = slab > 0.75f ? m.dark : rock(p);
            }
            const Skin skin = near.empty() ? Skin{} : hand(p);
            const bool body = skin.in > 0.0f;
            if (body) {
                const RootPiece& r = *skin.piece;
                const float wall = std::max(1.6f, step), along = skin.h * glm::length(r.b - r.a);
                const bool finger = r.id != ID_PALM, tip = finger && r.rb < 17.0f && skin.s > 100.0f - (r.id == ID_FALLEN ? 70.0f : 0.0f);
                v = rock(p);
                if (skin.in < wall + 1.0f) {
                    const float vein = std::abs(valueNoise3(p * 0.021f, seed + 45) + 0.35f * valueNoise3(p * 0.07f, seed + 46));
                    const float crack = std::abs(valueNoise3(p * vec3(0.034f, 0.026f, 0.034f), seed + 47));
                    if (tip && skin.h > 0.36f && skin.back > 0.42f) v = skin.back > 0.52f && skin.h > 0.43f ? m.nail : m.dark;
                    else if (finger && r.s > 0.0f && along > 0.0f && along < 2.4f && skin.back < 0.1f) v = m.dark;                         // creases inside
                    else if (finger && r.s > 0.0f && along > 0.0f && along < 9.0f && skin.back > 0.55f && std::fmod(along, 3.2f) < 1.1f) v = m.dark; // wrinkles over the joints
                    else if (vein < 0.013f + 0.007f * step && valueNoise3(p * 0.012f, seed + 55) > 0.05f) v = m.vein;
                    else if (crack < 0.012f + 0.006f * step) v = m.dark;
                    else {
                        const float slope = (skin.in - hand(p + vec3(0, 4, 0)).in) / 4.0f; // 1 = level ground: moss
                        if (slope + 0.5f * valueNoise3(p * 0.045f, seed + 48) + 0.15f * valueNoise3(p * 0.3f, seed + 54) > 0.62f) v = m.moss;
                    }
                }
            }
            // A ring on the ring finger.
            for (const RootPiece* r : near) {
                if (r->id != ID_THUMB + 3 || r->s != 0.0f || r->kind != RootPiece::Kind::Root) continue;
                const vec3 e = glm::normalize(r->b - r->a);
                const float on = glm::dot(p - r->a, e) - 50.0f, l = glm::length(p - r->a - e * (on + 50.0f)), radius = glm::mix(r->ra, r->rb, 0.57f);
                if (std::abs(on) > 7.5f || l < radius - 2.0f || l > radius + (std::abs(on) > 5.0f ? 5.0f : 3.8f)) continue;
                const float turn = std::atan2(glm::dot(p - r->a, r->side), p.z - r->a.z) * radius;
                const u64 h = hash3(static_cast<i64>(std::floor(turn / 7.0f)), static_cast<i64>(std::floor((on + 4.0f) / 2.0f)), 1, seed);
                v = std::abs(on) < 4.0f && turn - 7.0f * std::floor(turn / 7.0f) > 2.0f && (h & 3) ? m.rune : m.ring;
            }
            // Garden: earth on the palm, a pool, plants. Only where the hand carries it.
            const bool above = p.y > PALM - 38.0f && p.y < PALM + 125.0f;
            if (garden && above && !(body && p.y > PALM + 12.0f)) {
                const vec2 q(p.x, p.z);
                const float edge = gardenEdge(q, seed), top = gardenTop(q, edge, seed);
                if (edge < 1.06f && hand({p.x, PALM - 14.0f, p.z}).in > -9.0f) {
                    const float pool = POOL_R + 2.0f * std::sin(3.0f * std::atan2(q.y - POOL.y, q.x - POOL.x) + 1.0f) - glm::length(q - POOL);
                    if (p.y < top) {
                        const float depth = top - p.y;
                        if (pool > 0.0f && depth < 2.0f + std::min(0.7f * pool, 7.0f)) v = depth < 2.0f ? AIR : m.water;
                        else if (pool > -3.0f && depth < 10.0f) v = pool > 0.0f || depth < 1.5f * step ? m.stone : m.soil;
                        else if (!body || depth < 5.0f) {
                            const float rim = edge + 0.10f * sq(depth / 14.0f); // the palm rounds off below the edge
                            if (rim < 0.9f) v = depth < std::max(1.0f, step) ? m.turf : m.soil;
                            else if (rim < 1.06f) v = depth < 2.0f * step && valueNoise3(p * 0.09f, seed + 56) > -0.25f ? m.moss : rock(p);
                        }
                    } else if (!body || edge < 0.8f) { // the ball of the thumb must not show through
                        v = AIR;
                        const float over = p.y - top;
                        auto path = [&](float x, float z) { return x < TREE.x - 6.0f && std::abs(z - 0.3f * std::max(x + 20.0f, 0.0f) - 4.0f * std::sin(0.07f * x)) < 5.5f + 4.0f * valueNoise3(vec3(x * 0.17f, 0.5f, z * 0.17f), seed + 57); };
                        if (level == 0 && pool < -3.0f && edge < 0.9f && over < 12.0f) {
                            const i64 ix = static_cast<i64>(std::floor(p.x)), iz = static_cast<i64>(std::floor(p.z));
                            const u64 h = hash3(ix, 21, iz, seed);
                            const float lush = 0.5f + 0.5f * valueNoise3(vec3(p.x * 0.06f, 0.5f, p.z * 0.06f), seed + 49);
                            if (!path(p.x, p.z) && hashToFloat(h) < 0.2f + 0.3f * lush && over < 1.0f + 5.0f * lush * hashToFloat(hashCombine(h, 1))) v = hashToFloat(hashCombine(h, 2)) < 0.35f ? m.fernDark : m.fern;
                            // Flowers on a coarser raster: a stem with a cross of petals.
                            const i64 fx = floorDiv(ix, i64(5)), fz = floorDiv(iz, i64(5));
                            const u64 g = hash3(fx, 22, fz, seed);
                            if (!path(static_cast<float>(fx * 5 + 2), static_cast<float>(fz * 5 + 2)) && hashToFloat(g) < 0.16f + 0.4f * std::max(1.0f - 2.0f * lush, 0.0f)) {
                                const float tall = std::floor(3.0f + 7.0f * hashToFloat(hashCombine(g, 1)));
                                const int cross = static_cast<int>(std::abs(ix - fx * 5 - 2) + std::abs(iz - fz * 5 - 2)), up = static_cast<int>(std::floor(over));
                                const int kind = static_cast<int>(hashToFloat(hashCombine(g, 2)) * 2.99f);
                                if (cross == 0 && up < static_cast<int>(tall)) v = m.fern;
                                else if ((cross <= 1 && up == static_cast<int>(tall)) || (cross == 0 && up == static_cast<int>(tall) + 1)) v = m.flower[kind];
                            }
                        }
                    }
                }
            }
            // Tree, leaves, fruit, creepers.
            if (v == AIR || mats.isPlant(v)) {
                for (const RootPiece* r : near) {
                    if (r->kind == RootPiece::Kind::Root || r->kind == RootPiece::Kind::Shard) continue;
                    const vec3 e = r->b - r->a;
                    const float t = std::clamp(glm::dot(p - r->a, e) / glm::dot(e, e), 0.0f, 1.0f), l = glm::length(p - r->a - e * t);
                    if (r->kind == RootPiece::Kind::Guide) {
                        if (l < std::max(glm::mix(r->ra, r->rb, t) + (r->ra > 5.0f ? 0.8f * std::sin(4.0f * std::atan2(p.z - r->a.z, p.x - r->a.x) + 0.2f * p.y) : 0.0f), 0.5f * step)) v = m.bark;
                    } else if (level < 2 && l < 1.9f) {
                        const u64 h = hash3(static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.y)), static_cast<i64>(std::floor(p.z)), seed + 50);
                        if (l < std::max(0.75f, 0.5f * step)) v = m.vine;
                        else if (hashToFloat(h) < 0.38f) v = hashToFloat(hashCombine(h, 1)) < 0.4f ? m.vineLeafLight : m.vineLeaf;
                    }
                }
                if (v == AIR || mats.isPlant(v)) {
                    float best = 1.0f;
                    bool fruit = false;
                    for (const vec4& l : clumps) {
                        if (l.w < 0.0f) fruit |= glm::length(p - vec3(l)) < std::max(-l.w, 0.7f * step);
                        else best = std::min(best, (sq(p.x - l.x) + sq((p.y - l.y) * 1.3f) + sq(p.z - l.z)) / sq(l.w));
                    }
                    if (fruit) v = m.fruit;
                    else if (best < 1.0f && valueNoise3(p * 0.23f, seed + 51) + 0.5f * valueNoise3(p * 0.5f, seed + 52) > -0.02f + 0.4f * best) {
                        const float h = hashToFloat(hash3(static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.y)), static_cast<i64>(std::floor(p.z)), seed + 53));
                        v = h < 0.3f ? m.leafLight : h < 0.55f ? m.leafDark : m.leaf;
                    }
                }
            }
            // Crystals with six sides.
            for (const RootPiece* r : near) {
                if (r->kind != RootPiece::Kind::Shard) continue;
                const vec3 e = r->b - r->a, n = glm::normalize(e), u = glm::normalize(glm::cross(n, vec3(0.31f, 0.2f, 0.93f))), k = glm::cross(n, u), q = p - r->a;
                const float t = glm::dot(q, n) / glm::length(e), x1 = std::abs(glm::dot(q, u)), y1 = std::abs(glm::dot(q, k));
                if (t >= 0.0f && t <= 1.0f && std::max(x1, 0.5f * x1 + 0.866f * y1) < std::max(glm::mix(r->ra, r->rb, t), 0.6f * step)) v = m.light;
            }
            // Stair around the arm, and the step from its head to the garden.
            if (!stair) continue;
            const StairHit s = stairAt(p);
            const bool sill = p.x < -48.0f && p.x > -STAIR - STAIR_HALF && std::abs(p.z) < 13.0f;
            if (sill && p.y > PALM - 22.0f + 0.25f * std::max(-48.0f - p.x, 0.0f) && p.y < PALM + HEAD) {
                if (p.y >= PALM) v = AIR;
                else v = p.y > PALM - std::max(3.0f, step) && std::abs(p.z) > 11.0f ? m.dark : m.paving;
            } else if (std::abs(s.side) < STAIR_HALF + 1.0f || (s.side < 0.0f && s.side > -STAIR_HALF - 16.0f)) {
                const float over = p.y - s.top, u = (s.side + STAIR_HALF) / (2.0f * STAIR_HALF);
                const bool rail = s.side > STAIR_HALF - 3.0f && s.t > 0.03f;
                if (s.t > 0.0f && over < (rail ? 6.0f : 0.0f) && over > -(6.0f + 17.0f * std::clamp(1.0f - u, 0.0f, 1.0f))) {
                    const float run = (1.0f - s.t) * TURN * STAIR;
                    v = rail ? (over > 4.0f || std::fmod(run, 26.0f) < 6.0f ? m.paving : m.dark) : over > -std::max(1.0f, step) && std::fmod(PALM * s.t, RISER) > RISER - 1.0f ? m.dark : m.paving;
                } else if (over >= 0.0f && over < HEAD && std::abs(s.side) < STAIR_HALF && p.y > 0.0f) v = AIR;
            }
        }
    }
}

} // namespace vox
