// Root heart (D-H18), a wonder: the stock of an ancient tree fills a domed hall. It stands on arching roots like a mangrove,
// glowing sap runs down its bark and drips into a basin below; one broad root winds up to a chamber in the wood where the
// heart hangs. See Wonders.hpp; the hall itself is CaveForm::Type::RootHall. Lengths in voxels, frame: x towards the two
// passages, y up from the floor, z across.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vox {
namespace {
constexpr MaterialId KEEP = 0xFFFF; // leave what is there
constexpr float PI = std::numbers::pi_v<float>;
constexpr float BULB = 92.0f, BULB_UP = 104.0f;   // radii of the stock, across and up
constexpr float ROOM = 58.0f, ROOM_UP = 62.0f;    // of the chamber in it
constexpr float FLOOR = -34.0f;                   // floor of the chamber below the middle of the stock
constexpr float RAMP = 152.0f, RAMP_HALF = 14.0f; // the winding root: distance from the middle, half width
constexpr float HEAD = 27.0f;                     // headroom above it
constexpr float BASIN = 50.0f;                    // sap below the stock

float sq(float x) { return x * x; }
float pmodf(float x, float m) { return x - m * std::floor(x / m); }
float smax(float a, float b, float k) { // melts two shapes (inside > 0) into each other
    const float h = std::max(k - std::abs(a - b), 0.0f) / k;
    return std::max(a, b) + h * h * k * 0.25f;
}

// Adds a root along points with radii; `side` = across the plane it bends in.
void addRoot(std::vector<RootPiece>& out, const std::vector<vec4>& path, vec3 side, RootPiece::Kind kind, u32 id) {
    float s = 0.0f;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        const vec3 a(path[i]), b(path[i + 1]);
        const float length = glm::length(b - a);
        if (length < 0.01f) continue;
        out.push_back({a, b, path[i].w, path[i + 1].w, s, side, kind, id});
        s += length;
    }
}

// Smooth curve through the points of `p`, `n` pieces per span.
std::vector<vec4> smooth(const std::vector<vec4>& p, int n) {
    std::vector<vec4> out;
    for (size_t i = 0; i + 1 < p.size(); ++i) {
        const vec4 a = p[i ? i - 1 : 0], b = p[i], c = p[i + 1], d = p[std::min(i + 2, p.size() - 1)];
        for (int k = 0; k < n; ++k) {
            const float t = static_cast<float>(k) / static_cast<float>(n);
            vec4 v = 0.5f * (2.0f * b + (c - a) * t + (2.0f * a - 5.0f * b + 4.0f * c - d) * t * t + (3.0f * b - a - 3.0f * c + d) * t * t * t);
            v.w = std::max(v.w, 1.0f);
            out.push_back(v);
        }
    }
    out.push_back(p.back());
    return out;
}

// How far inside the bark (> 0) a point lies, and what of the bark is there.
struct Bark {
    float in = -1e6f, groove = 0.0f, up = 0.0f;
    bool sap = false;
};

Bark rootAt(const RootPiece& r, vec3 p, float step, u64 seed) {
    Bark b;
    const vec3 d = r.b - r.a;
    const float len = glm::length(d), h = std::clamp(glm::dot(p - r.a, d) / (len * len), 0.0f, 1.0f);
    const vec3 n = p - r.a - d * h;
    const float l = glm::length(n), radius = glm::mix(r.ra, r.rb, h);
    if (l > radius * 1.2f + 3.0f) return b;
    if (r.kind == RootPiece::Kind::Hair) { // thin, a drop of sap at the tip
        b.in = std::max(radius, 0.5f * step) - l;
        b.sap = r.rb < 1.0f && h > 0.93f;
        return b;
    }
    const vec3 along = d / len, u = glm::normalize(r.side - along * glm::dot(r.side, along)), v = glm::cross(along, u);
    const float across = glm::dot(n, u), over = glm::dot(n, v), angle = std::atan2(over, across), s = r.s + h * len;
    // Strands twist slowly around the root.
    const float strands = std::floor(3.0f + radius * 0.22f), twist = 0.012f * s + 1.6f * valueNoise3(vec3(s * 0.02f, 0.5f, 0.5f), seed + r.id);
    b.groove = std::sin(strands * (angle + twist));
    b.in = radius * (1.0f + 0.085f * b.groove) + 0.05f * radius * valueNoise3(p * 0.09f, seed) - l;
    b.up = l > 0.5f ? n.y / l : 0.0f;
    // Sap: one or two veins that wander along the root, broken here and there.
    const int veins = r.kind == RootPiece::Kind::Guide ? 1 : radius > 12.0f ? 2 : 1;
    for (int i = 0; i < veins && !b.sap; ++i) {
        const float at = 1.3f * valueNoise3(vec3(s * 0.017f, 3.0f + i, 0.5f), seed + 7 * r.id) + (i ? 2.4f : 0.9f);
        const float off = std::abs(std::remainder(angle - at, 2.0f * PI)) * radius;
        const float wide = std::max(1.5f + 0.9f * valueNoise3(vec3(s * 0.06f, 7.0f + i, 0.5f), seed + r.id), 0.55f * step);
        b.sap = off < wide && valueNoise3(vec3(s * 0.03f, 11.0f + i, 0.5f), seed + r.id) > -0.42f;
    }
    return b;
}
} // namespace

// Lays out the roots; needs f.a (radius of the hall), f.h, w.heart (height of the middle of the stock) and w.seed.
void layRootHeart(Wonder& w, const CaveForm& f) {
    Rng rng(hashCombine(w.seed, 0x4007));
    const float R = f.a, H = f.h, mid = w.heart;
    auto around = [](float angle, float r, float y, float radius) { return vec4(std::cos(angle) * r, y, std::sin(angle) * r, radius); };
    auto side = [](float angle) { return vec3(-std::sin(angle), 0.0f, std::cos(angle)); };
    using K = RootPiece::Kind;
    u32 id = 1;
    auto& out = w.roots;
    // Legs: out of the stock, over a high arch and down to the floor, clear of the winding root and of both passages.
    constexpr int LEGS = 12;
    for (int i = 0; i < LEGS; ++i) {
        const float a = (i + 0.5f + rng.range(-0.16f, 0.16f)) * 2.0f * PI / LEGS, bend = rng.range(-0.12f, 0.12f);
        const float thick = rng.range(17.0f, 27.0f), foot = R * rng.range(0.6f, 0.78f), crest = mid + rng.range(4.0f, 26.0f);
        const auto path = smooth({around(a, 40.0f, mid - 12.0f, thick * 1.35f), around(a + 0.1f * bend, 100.0f, mid + 6.0f, thick * 1.15f), around(a + 0.3f * bend, 168.0f, crest - 6.0f, thick),
                                  around(a + 0.6f * bend, glm::mix(168.0f, foot, 0.72f), 0.56f * crest, thick * 0.85f), around(a + bend, foot, 8.0f, thick * 0.7f),
                                  around(a + 1.5f * bend, foot + 45.0f, -4.0f, thick * 0.5f), around(a + 2.0f * bend, foot + 100.0f, -26.0f, thick * 0.3f)}, 4);
        addRoot(out, path, side(a), K::Root, id++);
        // A branch leaves the leg halfway down.
        const vec4 from = path[13];
        const float turn = a + (rng.chance(0.5f) ? 1.0f : -1.0f) * rng.range(0.22f, 0.34f), reach = R * rng.range(0.72f, 0.88f);
        addRoot(out, smooth({from * vec4(1, 1, 1, 0.5f), around(0.5f * (a + turn), glm::mix(glm::length(vec2(from.x, from.z)), reach, 0.45f), 0.5f * from.y, thick * 0.42f), around(turn, reach, 2.0f, thick * 0.3f), around(turn, reach + 60.0f, -20.0f, 3.0f)}, 4), side(a), K::Root, id++);
    }
    // Roots into the walls, from the shoulders of the stock.
    const int walls = 6 + static_cast<int>(rng.uniform() * 2.99f);
    for (int i = 0; i < walls; ++i) {
        const float a = (i + rng.range(0.1f, 0.9f)) * 2.0f * PI / walls, y = H * rng.range(0.34f, 0.6f), thick = rng.range(9.0f, 16.0f), swing = rng.range(-0.3f, 0.3f);
        addRoot(out, smooth({around(a, 45.0f, mid + 45.0f, thick * 1.5f), around(a + 0.2f * swing, 0.36f * R, mid + 78.0f, thick * 1.1f), around(a + 0.7f * swing, 0.68f * R, 0.5f * (y + mid) + 20.0f, thick * 0.9f), around(a + swing, R * 0.95f, y, thick * 0.7f), around(a + swing, R + 45.0f, y - 25.0f, thick * 0.4f)}, 4), side(a), K::Root, id++);
    }
    // Roots along the vault.
    for (int i = 0; i < 9; ++i) {
        const float a = (i + rng.range(0.1f, 0.9f)) * 2.0f * PI / 9.0f, thick = rng.range(8.0f, 15.0f), swing = rng.range(-0.35f, 0.35f);
        auto vault = [&](float d) { return H * std::sqrt(1.0f - d * d) - 5.0f; };
        addRoot(out, smooth({around(a, 40.0f, H - 40.0f, thick * 1.6f), around(a + 0.2f * swing, 0.28f * R, vault(0.28f) - 8.0f, thick * 1.2f), around(a + 0.5f * swing, 0.5f * R, vault(0.5f), thick), around(a + swing, 0.72f * R, vault(0.72f), thick * 0.7f), around(a + 1.3f * swing, 0.88f * R, vault(0.88f), thick * 0.4f)}, 4), side(a), K::Root, id++);
    }
    // Guides: a root with a glowing vein creeps out into either passage.
    for (int i = 0; i < 2; ++i) {
        const float dir = i ? -1.0f : 1.0f, z = rng.chance(0.5f) ? 19.0f : -19.0f, end = std::abs(static_cast<float>(glm::length(dvec2(f.port.x - f.origin.x, f.port.z - f.origin.z))));
        std::vector<vec4> p{{dir * 0.5f * R, -6.0f, 4.0f * z, 8.0f}, {dir * 0.72f * R, 2.0f, 2.6f * z, 9.0f}, {dir * R, 3.0f, 1.1f * z, 8.0f}};
        for (float x = R + 45.0f; x < end + 20.0f; x += 40.0f) p.push_back({dir * x, 2.5f, z * rng.range(0.8f, 1.1f), 7.5f - 3.5f * (x - R) / (end + 20.0f - R)});
        addRoot(out, smooth(p, 3), {0.0f, 0.0f, 1.0f}, K::Guide, id++);
    }
    // Hair: thin roots hang from the arches and the vault.
    const size_t thick = out.size();
    for (int i = 0; i < 110; ++i) {
        const RootPiece& r = out[static_cast<size_t>(rng.uniform() * static_cast<float>(thick - 1))];
        const vec3 at = glm::mix(r.a, r.b, rng.uniform());
        const float drop = std::min(rng.range(18.0f, 95.0f), at.y - 34.0f), away = glm::length(vec2(at.x, at.z));
        if (r.kind != K::Root || drop < 12.0f || away > 0.86f * R || std::abs(away - RAMP) < 26.0f) continue;
        const vec3 half = at - vec3(rng.range(-3.0f, 3.0f), 0.5f * drop, rng.range(-3.0f, 3.0f));
        addRoot(out, {vec4(at, 1.5f), vec4(half, 1.1f), vec4(half - vec3(0.0f, 0.5f * drop, 0.0f), rng.chance(0.6f) ? 0.9f : 1.0f)}, {1, 0, 0}, K::Hair, id++);
    }
    // The winding root ends at the door of the chamber.
    w.door = rng.uniform() * 2.0f * PI;
    w.turn = rng.chance(0.5f) ? 1.0f : -1.0f;
}

// Height of the winding root's top and place on it: t = 0 at the floor .. 1 at the door.
static vec2 rampPoint(const Wonder& w, float t, float& angle) {
    angle = w.door - w.turn * (1.0f - t) * 2.15f * PI;
    const float r = t > 0.9f ? glm::mix(RAMP, ROOM - 6.0f, glm::smoothstep(0.9f, 1.0f, t)) : t < 0.06f ? RAMP + 300.0f * (0.06f - t) : RAMP;
    return {r, glm::mix(-5.0f, w.heart + FLOOR, std::clamp(t / 0.93f, 0.0f, 1.0f))};
}

dvec3 rootHeartSpot(const Wonder& w, float t) {
    float angle = 0.0f;
    const vec2 at = rampPoint(w, t, angle);
    const vec3 q(std::cos(angle) * at.x, at.y, std::sin(angle) * at.x);
    return w.origin + dvec3(q.x * w.along.x - q.z * w.along.y, q.y, q.x * w.along.y + q.z * w.along.x);
}

namespace {
struct RampHit {
    float side = 1e6f, top = 0.0f, t = 0.0f; // distance from its middle line (signed), height of its top
};
// The coil nearest below or around p. Turns lie far above each other, so at most two come into question.
RampHit rampAt(const Wonder& w, vec3 p) {
    RampHit best;
    const float r = std::sqrt(sq(p.x) + sq(p.z));
    if (r > RAMP + 45.0f || p.y < -30.0f || p.y > w.heart + FLOOR + HEAD + 8.0f) return best;
    const float turns = 2.15f * PI, back = std::remainder(w.turn * (w.door - std::atan2(p.z, p.x)), 2.0f * PI); // angle left to the door
    float near = 1e6f;
    for (int k = 0; k < 3; ++k) {
        const float left = back + 2.0f * PI * static_cast<float>(k);
        if (left < -0.2f || left > turns + 0.1f) continue;
        const float t = std::clamp(1.0f - left / turns, 0.0f, 1.0f);
        float angle = 0.0f;
        const vec2 at = rampPoint(w, t, angle);
        const float gap = std::abs(p.y - at.y - 6.0f);
        if (gap >= near) continue;
        near = gap;
        best = {r - at.x, at.y, t};
        if (t > 0.9f) { // the last stretch runs inwards: distance across it, not from the middle
            const float t2 = std::min(t + 0.004f, 1.0f);
            float angle2 = 0.0f;
            const vec2 next = rampPoint(w, t2, angle2);
            const float dr = (next.x - at.x), da = at.x * (0.004f * turns);
            best.side *= da / std::sqrt(dr * dr + da * da);
        }
    }
    return best;
}
} // namespace

bool rootHeartInside(const Wonder& w, vec3 p) {
    const float R = w.form->a, d = std::sqrt(sq(p.x) + sq(p.z));
    return p.y > (w.kind == Wonder::Kind::MirrorLake || w.kind == Wonder::Kind::Forge ? -60.0f : -12.0f) && ((d < R && p.y < w.form->h) || (std::abs(p.z) < 34.0f && std::abs(p.x) < R + 150.0f && p.y < 50.0f));
}

void drawRootHeart(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const RootStyle& m, const MaterialRegistry& mats) {
    constexpr int N = CHUNK_SIZE, B = 8;
    const float step = static_cast<float>(1 << level), H = w.form->h, mid = w.heart;
    const float reach = static_cast<float>(B) * step * 0.87f; // half diagonal of a block
    thread_local std::vector<const RootPiece*> chunk, near;
    auto gather = [](const auto& from, std::vector<const RootPiece*>& to, vec3 c, float r) {
        to.clear();
        for (const auto& it : from) {
            const RootPiece* q;
            if constexpr (std::is_pointer_v<std::decay_t<decltype(it)>>) q = it;
            else q = &it;
            const vec3 d = q->b - q->a;
            const float h = std::clamp(glm::dot(c - q->a, d) / glm::dot(d, d), 0.0f, 1.0f);
            if (glm::length(c - q->a - d * h) < r + 1.2f * std::max(q->ra, q->rb) + 9.0f) to.push_back(q);
        }
    };
    const float half = 0.5f * N * step;
    const vec3 center = w.local(dvec3(origin) + dvec3(half));
    gather(w.roots, chunk, center, half * 1.7321f);
    if (chunk.empty() && glm::length(vec2(center.x, center.z)) > 220.0f + 1.5f * half) return;
    for (int bz = 0; bz < N; bz += B) for (int by = 0; by < N; by += B) for (int bx = 0; bx < N; bx += B) {
        const vec3 c = w.local(dvec3(origin) + (dvec3(bx, by, bz) + 0.5 * B) * static_cast<double>(step));
        const float away = std::sqrt(sq(c.x) + sq(c.z));
        gather(chunk, near, c, reach);
        const bool core = away < RAMP + 45.0f + reach && c.y > -40.0f - reach && c.y < H + 50.0f + reach;
        if (near.empty() && !core) continue;
        for (int z = bz; z < bz + B; ++z) for (int y = by; y < by + B; ++y) for (int x = bx; x < bx + B; ++x) {
            const vec3 p = w.local(dvec3(origin) + (dvec3(x, y, z) + 0.5) * static_cast<double>(step));
            MaterialId& v = ws[voxelIndex(x, y, z)];
            const float d = std::sqrt(sq(p.x) + sq(p.z)), up = p.y - mid;
            Bark best;
            bool hair = false;
            for (const RootPiece* r : near) {
                const Bark b = rootAt(*r, p, step, w.seed);
                if (r->kind == RootPiece::Kind::Hair) {
                    if (b.in > 0.0f && best.in <= 0.0f) hair = true, best.sap = b.sap;
                    continue;
                }
                const float in = smax(best.in, b.in, 9.0f);
                if (b.in > best.in) best = b;
                best.in = in;
            }
            // Stock: a swollen body that narrows into the trunk and spreads again below the vault.
            if (core && d < 190.0f && up > -BULB_UP - 20.0f && p.y < H + 45.0f) {
                const float e = std::sqrt(sq(d / BULB) + sq(up / BULB_UP));
                const float waist = 52.0f + 60.0f * sq(std::max(p.y - (H - 90.0f), 0.0f) / 90.0f);
                const float ang = std::atan2(p.z, p.x), wander = 2.0f * valueNoise3(vec3(p.x * 0.012f, p.y * 0.012f, p.z * 0.012f), w.seed + 3);
                const float groove = std::sin(17.0f * ang + 3.0f * wander + 0.02f * p.y);
                float in = smax((1.0f - e) * BULB, up > 0.0f ? waist - d : -1e6f, 40.0f);
                in += 3.6f * groove + 5.0f * valueNoise3(p * 0.035f, w.seed + 4);
                const float all = smax(best.in, in, 16.0f);
                if (in > best.in) {
                    best.groove = groove, best.up = -0.2f;
                    // Rivulets of sap down the bark.
                    const float run = std::remainder(ang * 9.0f + 2.6f * valueNoise3(vec3(p.x * 0.02f, p.y * 0.028f, p.z * 0.02f), w.seed + 5), 2.0f * PI);
                    best.sap = std::abs(run) * std::max(d, 12.0f) / 9.0f < std::max(1.7f, 0.55f * step) && valueNoise3(vec3(ang * 3.0f, p.y * 0.016f, 0.5f), w.seed + 6) > -0.3f;
                }
                best.in = all;
            }
            const bool body = best.in > 0.0f;
            if (body) {
                hair = false;
                const float skin = std::max(2.2f, 1.1f * step);
                v = best.in > skin ? (std::sin(best.in * 0.9f + 2.0f * valueNoise3(p * 0.05f, w.seed)) > 0.5f ? m.woodDark : m.wood)
                    : best.sap && p.y > -3.0f ? m.sap
                    : best.up > 0.55f && valueNoise3(p * 0.045f, w.seed + 8) > 0.02f ? m.moss
                    : best.groove < -0.35f ? m.barkDark : m.bark;
            } else if (hair && (v == AIR || mats.isPlant(v)))
                v = best.sap ? m.sap : m.hair;
            if (!core) continue;
            // Chamber: smooth walls with veins, a level floor, the heart on its cords.
            const float cave = 1.0f - std::sqrt(sq(d / ROOM) + sq(up / ROOM_UP));
            if (cave > 0.0f && up >= FLOOR) {
                v = AIR;
                const vec3 q(p.x, up - 8.0f, p.z);
                const float beat = 1.0f - std::sqrt(sq(q.x / 13.0f) + sq(q.y / 19.0f) + sq(q.z / 13.0f));
                if (beat > 0.0f) { // the heart, in a net of dark fibres
                    const float fibre = std::abs(std::sin(3.5f * std::atan2(q.z, q.x) + 0.07f * q.y + 2.0f * valueNoise3(q * 0.09f, w.seed + 15))) * std::sqrt(sq(q.x) + sq(q.z));
                    v = beat < 0.16f && fibre < std::max(1.9f, 0.6f * step) ? m.barkDark : m.sap;
                }
                else for (int i = 0; i < 9; ++i) { // cords from the heart to the wall
                    const float a = i * 2.4f, tilt = (i % 3 - 0.6f) * 0.75f;
                    const vec3 dir = glm::normalize(vec3(std::cos(a), tilt, std::sin(a)));
                    const float along = glm::dot(q, dir);
                    if (along > 0.0f && (tilt > -0.3f) && glm::length(q - dir * along) < std::max(1.6f + 0.03f * along, 0.5f * step)) { v = pmodf(along, 9.0f) < 3.0f ? m.sap : m.bark; break; }
                }
            } else if (cave > -0.06f && up >= FLOOR && body) {
                if (std::abs(valueNoise3(p * 0.035f, w.seed + 9)) < 0.035f) v = m.sap;
                else v = m.wood;
            } else if (up < FLOOR && up > FLOOR - 3.0f && cave > -0.02f) {
                v = std::sin(d * 0.55f + 2.0f * valueNoise3(p * 0.04f, w.seed)) > 0.55f ? m.woodDark : m.wood; // rings
                if (up > FLOOR - 1.0f * step && std::abs(d - 24.0f - 2.0f * valueNoise3(p * 0.06f, w.seed + 2)) < std::max(1.0f, 0.5f * step)) v = m.sap;
            }
            // Basin of sap with a knotted rim, threads of sap run down into it.
            if (p.y < 14.0f && d < BASIN + 16.0f && p.y > -16.0f) {
                const float edge = BASIN + 5.0f * valueNoise3(vec3(p.x * 0.04f, 0.5f, p.z * 0.04f), w.seed + 10);
                const float rim = 7.0f - std::sqrt(sq(d - edge - 4.0f) + sq(p.y - 1.0f));
                if (rim > 0.0f) v = rim < 2.2f && valueNoise3(p * 0.06f, w.seed + 8) > 0.1f && p.y > 3.0f ? m.moss : pmodf(p.y + d, 4.0f) < 1.0f ? m.barkDark : m.bark;
                else if (d < edge && p.y < 2.0f) v = p.y > -7.0f ? m.sap : m.barkDark;
            }
            if (d < BASIN + 6.0f && p.y >= 2.0f && p.y < 40.0f && !body && !(d > BASIN - 6.0f && p.y < 10.0f)) v = AIR; // nothing grows in it
            if (p.y >= 2.0f && d < BASIN && !body && up < 0.0f)
                for (int i = 0; i < 4; ++i) {
                    const float a = 1.1f + i * 2.1f, r = 9.0f + 8.0f * i, sway = 2.2f * valueNoise3(vec3(p.y * 0.03f, 0.5f + i, 0.5f), w.seed + 13);
                    if (sq(p.x - std::cos(a) * r - sway) + sq(p.z - std::sin(a) * r + sway) < sq(std::max(2.4f - 0.45f * i + 0.7f * valueNoise3(vec3(p.y * 0.08f, 0.5f + i, 0.5f), w.seed + 14) + std::max(5.0f - 0.35f * p.y, 0.0f), 0.55f * step))) v = m.sapFall;
                }
            // The winding root.
            if (const RampHit hit = rampAt(w, p); std::abs(hit.side) < RAMP_HALF + 2.0f) {
                const float as = std::abs(hit.side), over = p.y - hit.top;
                const float lip = as > RAMP_HALF - 4.0f && hit.t < 0.92f && hit.t > 0.05f ? 4.0f + 2.0f * valueNoise3(p * 0.05f, w.seed + 12) : 0.0f;
                const float under = 3.0f + 15.0f * std::sqrt(std::max(1.0f - sq(as / (RAMP_HALF + 1.0f)), 0.0f));
                if (hit.t < 0.999f && as < RAMP_HALF + 1.0f && over < lip && over > -under) {
                    const bool edge = as > RAMP_HALF - 5.5f && as < RAMP_HALF - 5.5f + std::max(1.4f, step);
                    v = over > -1.0f * step - 0.5f ? (edge ? m.sap : lip > 0.0f ? (over > 2.0f ? m.moss : m.bark) : pmodf(hit.t * 1000.0f, 17.0f) < 1.5f ? m.barkDark : m.wood)
                        : std::sin(hit.side * 1.3f + 0.06f * hit.t * 1000.0f) < -0.3f ? m.barkDark : m.bark;
                } else if (over >= 0.0f && over < HEAD - 0.045f * as * as && as < RAMP_HALF - 0.5f && p.y > 1.0f && up < FLOOR + HEAD) {
                    if (v != m.sap || body) v = AIR; // through whatever root is in the way, and the door
                }
            }
        }
    }
}

} // namespace vox
