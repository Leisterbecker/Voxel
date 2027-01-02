// Cave forms (D-H6): placed rooms and passages with a shape of their own - canyons with rock bridges, lava tubes, shafts,
// giant caverns, mazes, terraced halls, cathedrals, needle forests ... - and galleries that link them. Part of
// WorldGenerator, data in assets/caves.json ("forms").
//
// One form at most per cell of a coarse 3D grid, chosen by depth layer and underground biome. A form is a pair of signed
// distances in voxels: `air` (> 0: carved, whatever the noise says) and `solid` (> 0: rock, whatever the noise says:
// pillars, bridges, floors). Chunks sample both on the half-resolution cave lattice, point queries evaluate them exactly;
// caveCarved() combines them with the noise caves. Biome, rooms, rock and growth work on forms like on any other cave.
#include "world/CavesInline.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace vox {

namespace {
using T = CaveForm::Type;
constexpr float PI = std::numbers::pi_v<float>;
constexpr float NONE = -1e6f;
constexpr float SLAB = 22.0f; // floors of forms close noise caves below them this deep (voxels)

struct Kind {
    const char* name;
    T type;
    float reachA, reachW; // horizontal extent = a * reachA + w * reachW
    bool links;           // galleries lead to it
};
constexpr Kind KINDS[] = {
    {"canyon", T::Canyon, 1.0f, 2.0f, true},       {"lavaTube", T::LavaTube, 1.05f, 2.0f, true},  {"shaft", T::Shaft, 0.0f, 2.8f, true},
    {"cavern", T::Cavern, 1.1f, 0.0f, true},       {"maze", T::Maze, 1.1f, 0.0f, true},           {"bedding", T::Bedding, 1.1f, 0.0f, true},
    {"terraces", T::Terraces, 1.1f, 0.0f, true},   {"helix", T::Helix, 1.0f, 2.0f, true},         {"keyhole", T::Keyhole, 1.0f, 3.0f, true},
    {"cathedral", T::Cathedral, 1.0f, 2.0f, true}, {"bubbles", T::Bubbles, 2.6f, 0.0f, true},     {"needles", T::Needles, 1.1f, 0.0f, true},
    {"collapse", T::Collapse, 1.4f, 0.0f, true},   {"fissures", T::Fissures, 1.05f, 2.0f, true},  {"hidden", T::Hidden, 1.3f, 0.0f, false},
    {"gallery", T::Gallery, 0.0f, 0.0f, false},    {"spiral", T::Spiral, 0.0f, 0.0f, false}};

float len2(float x, float y) { return std::sqrt(x * x + y * y); }
float sq(float x) { return x * x; }
float fract(float x) { return x - std::floor(x); }

struct Field {
    float air = NONE, solid = NONE, bank = NONE; // bank: rock that passages do not cut either
    void open(float d) { air = std::max(air, d); }
    void rock(float d) { solid = std::max(solid, d); }
};

// Uneven rock: bulges of metres and a finer grain.
float rough(vec3 q, u64 seed) { return 6.0f * valueNoise3(q * 0.032f, seed) + 2.2f * valueNoise3(q * 0.11f, seed + 1); }
// d + k * rough, only worked out where it can change the sign.
float roughen(float d, float k, vec3 q, u64 seed) { return std::abs(d) > 8.3f * k ? d : d + k * rough(q, seed); }
// Rolling floor around 0.
float ground(vec3 q, float amp, u64 seed) { return amp * valueNoise3(vec3(q.x * 0.03f, 0.0f, q.z * 0.03f), seed + 2) + 0.14f * amp * valueNoise3(vec3(q.x * 0.08f, 0.0f, q.z * 0.08f), seed + 3); }
// Sideways wander of a passage at x: slow bends with uneven rhythm, about +-1.
float meander(float x, float f, u64 seed) { return 1.1f * valueNoise3(vec3(x * f, 0.3f, 0.7f), seed) + 0.35f * valueNoise3(vec3(x * f * 3.1f, 0.9f, 0.2f), seed + 1); }
// Solid floor of the given height within `inside` (distance to the outline, > 0 inside).
void slab(Field& f, float y, float floor, float inside) { f.rock(std::min({floor - y, y - (floor - SLAB), inside + 12.0f})); }

// Natural pillar between floor and ceiling: thin in the middle, flaring at both ends.
float pillarAt(vec3 q, vec2 at, float r, float height) {
    const float t = std::clamp(q.y / height, 0.0f, 1.0f), k = std::abs(2.0f * t - 1.0f);
    return r * (0.5f + 0.75f * k * k * k) - len2(q.x - at.x, q.z - at.y);
}
} // namespace

// Bed of the lava stream of a lava tube at x (same course as formAt): middle line, floor of the tube, half width, depth.
struct Stream {
    float mid, floor, half, deep;
};
Stream streamAt(const CaveForm& c, float at) {
    const float x = std::clamp(at / c.a, -0.98f, 0.98f), ph = 6.0f * c.k[0];
    const float r = c.w * (1.0f + 0.16f * std::sin(x * 11.0f + ph)) * std::pow(1.0f - x * x, 0.25f);
    const float level = c.a * 0.07f * (std::sin(x * 2.6f + 1.7f * ph) - std::sin(1.7f * ph));
    return {c.a * 0.16f * std::sin(x * 3.4f + ph) + c.a * 0.05f * std::sin(x * 8.0f + 2.0f * ph), level + 0.6f * c.w - 0.6f * r, 0.45f * r, std::max(0.3f * r, 7.0f)};
}

// Middle line of a canyon at x. Under a bridge (D-H17) it runs straight.
float canyonMid(const CaveForm& c, float at) {
    const float swing = 2.6f * c.w * meander(at, 0.007f, c.seed + 11);
    return c.deck > 0.0f ? 0.3f * swing * glm::smoothstep(110.0f, 420.0f, std::abs(at)) : swing;
}

// River of a canyon (D-H14): one level all along, below the lowest spot of the rolling floor; it swings within the cleft.
Stream riverAt(const CaveForm& c, float at) {
    const float x = std::clamp(at / c.a, -0.98f, 0.98f), taper = std::pow(1.0f - x * x, 0.4f);
    return {canyonMid(c, at) + 0.13f * c.w * std::sin(at * 0.03f + 6.0f * c.k[1]), -8.5f, std::max((0.27f + 0.13f * c.k[2]) * c.w * taper * (1.0f + 0.3f * valueNoise3(vec3(at * 0.02f, 0.4f, 0.1f), c.seed + 12)), 3.0f), 9.0f + 6.0f * c.k[0]};
}

// Course of a gallery at e = 0..1: distance to the side of the straight line, height of its floor, radius. The profile drifts
// along the way between a tall slit, a round tube and a low wide crawl, swells into little rooms and opens like a funnel at
// both ends.
struct GalleryLine {
    float side, level, r;
};
// The same for a passage with an origin (D-H37): it runs on its storey between ramps, straight along cracks, in bends else.
GalleryLine genesisLine(const CaveForm& c, float e, float l, float env, float swell) {
    using K = CaveGenesis::Kind;
    const auto& k = c.k;
    const float at = e * l, rise = static_cast<float>(c.to.y - c.origin.y);
    auto ease = [](float t) { t = std::clamp(t, 0.0f, 1.0f); return t - std::sin(2.0f * PI * t) / (8.0f * PI); };
    GalleryLine g;
    g.level = c.storey ? c.level * ease(at / c.ramp.x) + (rise - c.level) * ease((at - l + c.ramp.y) / c.ramp.y) : rise * e;
    const float funnel = 0.35f * std::exp(-std::min(at, l - at) / 16.0f);
    if (c.genesis == K::Fracture) { // straight runs with corners where it changes from one crack to the next
        const float t = e * (1.4f + 1.4f * k[1]) + k[0], zig = 4.0f * std::abs(fract(t) - 0.5f) - 1.0f;
        g.side = env * 0.075f * l * zig;
        g.r = c.w * (1.0f + 0.5f * funnel);
        return g;
    }
    const float bend = c.genesis == K::Water ? 1.0f : 0.6f;
    g.side = env * l * bend * (0.085f * std::sin(e * 7.0f + 6.0f * k[0]) + (c.genesis == K::Water ? 0.035f : 0.012f) * std::sin(e * 19.0f + 6.0f * k[1]));
    g.r = c.w * (1.1f + 0.12f * std::sin(at * 0.03f + 6.0f * k[0]) + (c.genesis == K::Collapse ? 0.0f : 0.3f * swell) + funnel);
    return g;
}
// Rooms on the way (D-H38): by how much the radius grows.
float roomAt(const CaveForm& c, float at) {
    float r = 0.0f;
    for (int i = 0; i < c.beatCount; ++i)
        if (const CaveBeat& b = c.beats[static_cast<size_t>(i)]; b.size > 0.0f) r += b.size * std::exp(-sq((at - b.at) / b.half));
    return r;
}
GalleryLine galleryLine(const CaveForm& c, float e, float l) {
    const auto& k = c.k;
    const float env = std::min({1.0f, 6.0f * e, 6.0f * (1.0f - e)}), at = e * l;
    const float swell = std::max(std::sin(at * 0.031f + 6.0f * k[1]) * std::sin(at * 0.0117f + 6.0f * k[2]) - 0.45f, 0.0f);
    if (c.genesis != CaveGenesis::Kind::None) {
        GalleryLine g = genesisLine(c, e, l, env, 2.2f * swell);
        g.r += roomAt(c, at);
        return g;
    }
    const float funnel = 0.7f * std::exp(-std::min(at, l - at) / 22.0f);
    return {env * (0.09f * l * std::sin(e * 7.0f + 6.0f * k[0]) + 0.035f * l * std::sin(e * 19.0f + 6.0f * k[1])),
            static_cast<float>(c.to.y - c.origin.y) * e + env * std::min(9.0f, 0.009f * l) * std::sin(e * 11.0f + 6.0f * k[2]),
            c.w * (1.0f + 0.25f * std::sin(at * 0.047f + 6.0f * k[0]) + 2.2f * swell + funnel)};
}
dvec3 galleryFloor(const CaveForm& c, float e) {
    const dvec2 to(c.to.x - c.origin.x, c.to.z - c.origin.z);
    const double l = glm::length(to);
    const GalleryLine g = galleryLine(c, e, static_cast<float>(l));
    return c.origin + dvec3(to.x * e - to.y / l * g.side, g.level, to.y * e + to.x / l * g.side);
}

// q = position relative to the form's origin (middle of its floor), turned into its own axes: x along, z across.
static Field formAt(const CaveForm& c, dvec3 p) {
    Field f;
    const vec3 r(p - c.origin);
    const vec3 q(r.x * c.dir.x + r.z * c.dir.y, r.y, -r.x * c.dir.y + r.z * c.dir.x);
    const float a = c.a, w = c.w, h = c.h;
    const auto& k = c.k; // random numbers 0..1
    const u64 s = c.seed;
    switch (c.type) {
    case T::None: break;
    case T::Canyon: { // deep meandering cleft with ledges; rock bridges cross it
        const float x = q.x / a;
        if (std::abs(x) >= 1.0f) break;
        const float mid = canyonMid(c, q.x);
        const float t = q.y / h, u = q.z - mid;
        const float arch = valueNoise3(vec3(q.x * 0.03f, 0.5f, 0.5f), s);
        const float top = c.deck > 0.0f ? h * (0.94f + 0.06f * arch) * std::pow(1.0f - x * x, 0.3f) : h * (0.75f + 0.25f * arch) * std::sqrt(1.0f - x * x);
        const float ledge = 0.22f * (fract(q.y / (55.0f + 40.0f * k[2]) + 0.35f * valueNoise3(vec3(q.x * 0.02f, 0.0f, u > 0 ? 9.0f : 0.0f), s)) - 0.4f);
        const float natural = w * ((c.stream ? 0.6f : 0.42f) + 0.75f * std::sin(std::clamp(t, 0.0f, 1.0f) * 2.4f) + ledge) * std::pow(1.0f - x * x, 0.4f);
        // Gorge of a bridge: narrow at the bottom, full width from well below the deck on, even walls beside it.
        const float level = q.y / std::max(c.deck, 1.0f), plain = glm::smoothstep(90.0f, 260.0f, std::abs(q.x));
        const float half = c.deck <= 0.0f ? natural : w * (0.5f + 0.5f * glm::smoothstep(0.0f, 0.55f, level) - 0.25f * glm::smoothstep(1.3f, 1.7f, level) + plain * (0.5f * ledge + 0.1f * valueNoise3(q * 0.012f, s + 9))) * std::pow(1.0f - x * x, 0.35f);
        const float floor = ground(q, 7.0f, s);
        f.open(std::min({roughen(half - std::abs(u), c.deck > 0.0f ? 0.25f + 0.55f * plain : 0.7f, q, s), q.y - floor, (top - q.y) * 0.6f}));
        if (c.stream) { // bed of a river (D-H14), left out of the floor and tight towards caves below
            const Stream b = riverAt(c, q.x);
            const float side = std::abs(q.z - b.mid), bottom = b.floor - b.deep, bed = std::min(b.half - side, q.y - bottom);
            f.rock(std::min({floor - q.y, q.y - (floor - SLAB), half - std::abs(u) + 12.0f, -bed}));
            f.open(std::min(bed, floor + 3.0f - q.y));
            f.bank = std::min({b.half + 9.0f - side, q.y - bottom + 9.0f, b.floor + 1.0f - q.y, -bed});
            f.rock(f.bank);
        } else
            slab(f, q.y, floor, half - std::abs(u));
        if (c.deck > 0.0f) { // rock around what is built, a cave at both ends of the road
            const float y = q.y - c.deck;
            for (const dvec3* end : {&c.port, &c.to}) {
                const vec3 e(*end - c.origin);
                const float at = -e.x * c.dir.y + e.z * c.dir.x, t = q.z * (at > 0.0f ? 1.0f : -1.0f), stop = std::abs(at), ax = std::abs(q.x);
                const float court = std::min({t - w - 6.0f, w + 100.0f - t, 96.0f - ax, 134.0f - y}), road = std::min({t - w - 60.0f, stop - 26.0f - t, 58.0f - ax, 82.0f - y});
                f.bank = std::max(f.bank, std::min(std::max(court, road), y + 40.0f));
                const float d = len2(q.x, t - stop);
                f.open(std::min(roughen(36.0f - glm::length(vec3(q.x, 1.2f * std::max(y - 4.0f, 0.0f), t - stop)), 0.6f, q, s + 5), y));
                f.rock(std::min({-y, y + SLAB, 50.0f - d}));
            }
            f.rock(f.bank);
            break;
        }
        const int bridges = 2 + static_cast<int>(k[3] * 3.99f);
        for (int i = 0; i < bridges; ++i) {
            const u64 b = hashCombine(s, 40 + i);
            const float bx = a * (-0.7f + 1.4f * (i + 0.2f + 0.6f * hashToFloat(b)) / bridges), by = h * (0.22f + 0.5f * hashToFloat(hashCombine(b, 1)));
            const float wide = 9.0f + 16.0f * hashToFloat(hashCombine(b, 2)), thick = 10.0f + 13.0f * hashToFloat(hashCombine(b, 3));
            const float e = u / std::max(half, 1.0f);
            const float along = wide * (0.8f + 0.6f * e * e) - std::abs(q.x - bx - 0.25f * u) + 2.0f * valueNoise3(q * 0.12f, b);
            f.rock(std::min({along, by + 5.0f * e * e + 2.5f * valueNoise3(q * 0.07f, b) - q.y, q.y - (by - thick * (1.0f + 2.2f * e * e) + 3.0f * valueNoise3(q * 0.09f, b + 1))}));
        }
        break;
    }
    case T::LavaTube: { // smooth round tube with a flat floor and benches, one side branch
        auto tube = [&](vec3 v, float half, float r0, u64 seed, float ph) {
            const float x = v.x / half;
            if (std::abs(x) >= 1.0f) return;
            const float mid = half * 0.16f * std::sin(x * 3.4f + ph) + half * 0.05f * std::sin(x * 8.0f + 2.0f * ph);
            const float level = half * 0.07f * (std::sin(x * 2.6f + 1.7f * ph) - std::sin(1.7f * ph)), r = r0 * (1.0f + 0.16f * std::sin(x * 11.0f + ph)) * std::pow(1.0f - x * x, 0.25f);
            const float u = std::abs(v.z - mid), y = v.y - level - 0.6f * r0;
            const float bench = std::clamp((u - 0.6f * r) * 0.9f, 0.0f, 0.22f * r);
            const float flute = 0.8f * std::sin(std::atan2(y, u) * 14.0f); // drip lines along the wall
            f.open(std::min(r - len2(u, y * 1.08f) + flute + 1.5f * valueNoise3(v * 0.05f, seed), y + 0.6f * r - bench));
        };
        tube(q, a, w, s, 6.0f * k[0]);
        if (c.stream && std::abs(q.x) < 0.94f * a) { // bed of the lava stream (D-H10), closed towards caves below
            const Stream b = streamAt(c, q.x);
            const float u = std::abs(q.z - b.mid), bottom = b.floor - b.deep;
            f.open(std::min({b.half - u, q.y - bottom, b.floor + 3.0f - q.y}));
            f.rock(std::min({b.half + 8.0f - u, q.y - bottom + 8.0f, b.floor + 1.0f - q.y, std::max(u - b.half, bottom - q.y)}));
        }
        const float bx = a * (k[1] - 0.5f), turn = (k[2] > 0.5f ? 1.0f : -1.0f) * (0.6f + 0.7f * k[3]);
        const float mid = a * 0.16f * std::sin(bx / a * 3.4f + 6.0f * k[0]) + a * 0.05f * std::sin(bx / a * 8.0f + 12.0f * k[0]);
        const float level = a * 0.07f * (std::sin(bx / a * 2.6f + 10.2f * k[0]) - std::sin(10.2f * k[0]));
        const vec3 v(q.x - bx, q.y - level, q.z - mid);
        tube(vec3(v.x * std::cos(turn) + v.z * std::sin(turn), v.y, -v.x * std::sin(turn) + v.z * std::cos(turn)), a * 0.45f, w * 0.62f, s + 9, 0.0f);
        break;
    }
    case T::Shaft: { // round pit, fluted, wider at the foot; a ledge winds up along the wall
        const float t = q.y / h, d = len2(q.x, q.z), ang = std::atan2(q.z, q.x);
        const float r = w * (1.0f + 0.16f * std::sin(t * 7.0f + 6.0f * k[0]) + 1.1f * std::exp(-t * 7.0f)) * (t > 0.85f ? std::sqrt(std::max(1.0f - sq((t - 0.85f) / 0.17f), 0.0f)) : 1.0f);
        const float even = r * (1.0f + 0.05f * std::sin(ang * 11.0f + 2.0f * t)), wall = d + roughen(even - d, 0.6f, q, s);
        const float floor = ground(q, 6.0f, s);
        f.open(std::min({wall - d, q.y - floor, h - q.y}));
        slab(f, q.y, floor, r - d);
        const float pitch = 58.0f + 40.0f * k[1], turnAt = q.y / pitch - ang / (2.0f * PI) + k[2], below = (1.0f - fract(turnAt)) * pitch; // depth below the ledge's top
        const bool window = c.to.y != 0.0; // through the lava belt (D-H9): a broad ledge one can rely on
        const float wide = (window ? 28.0f : 16.0f) + 7.0f * k[3] + 4.0f * valueNoise3(q * 0.06f, s + 5);
        if (t < 0.9f) f.rock(std::min({d - (wall - wide), below, 12.0f + 0.4f * (d - (wall - wide)) - below}));
        break;
    }
    case T::Cavern: { // giant dome with rolling floor, natural pillars and hanging rock cones
        const float d = len2(q.x, q.z), ang = std::atan2(q.z, q.x);
        const float R = a * (1.0f + 0.1f * std::sin(ang * 2.0f + 6.0f * k[0]) + 0.06f * std::sin(ang * 5.0f + 6.0f * k[1]));
        const float e = std::sqrt(sq(d / R) + sq(std::max(q.y, 0.0f) / h));
        const float floor = ground(q * 0.42f, 26.0f, s) + 60.0f * sq(sq(std::min(d / R, 1.0f)));
        f.open(std::min(roughen((1.0f - e) * std::min(R, h), 1.6f, q, s), q.y - floor));
        slab(f, q.y, floor, R - d);
        const float dome = h * std::sqrt(std::max(1.0f - sq(d / R), 0.05f));
        for (int i = 0; i < 7; ++i) {
            const u64 b = hashCombine(s, 60 + i);
            const float pa = 2.0f * PI * (i + 0.7f * hashToFloat(b)) / 7.0f, pr = R * (0.25f + 0.5f * hashToFloat(hashCombine(b, 1)));
            const vec2 at(std::cos(pa) * pr, std::sin(pa) * pr);
            if (sq(q.x - at.x) + sq(q.z - at.y) > 10000.0f) continue;
            const float size = 22.0f + 34.0f * hashToFloat(hashCombine(b, 2));
            if (i < 4) f.rock(roughen(pillarAt(q, at, size, dome), 1.0f, q, b));
            else { // cone from the ceiling
                const float reach = h * (0.3f + 0.35f * hashToFloat(hashCombine(b, 3)));
                f.rock(std::min(roughen(size * 1.1f * std::pow(std::max(1.0f - (dome - q.y) / reach, 0.0f), 0.8f) - len2(q.x - at.x, q.z - at.y), 0.5f, q, b), q.y - dome + reach));
            }
        }
        break;
    }
    case T::RootHall: // round dome over a level floor, a passage to a cave on either side (D-H18)
    case T::LakeHall: { // the same, wide and flat, with a lake in a watertight basin (D-H19)
        const bool lake = c.type == T::LakeHall;
        const float d = len2(q.x, q.z), ang = std::atan2(q.z, q.x);
        const float R = hallRadius(c, ang);
        const float e = std::sqrt((lake ? sq(sq(d / R)) : sq(d / R)) + sq(std::max(q.y, 0.0f) / h));
        float past = NONE, floor = 0.0f, calm = 0.0f;
        if (lake) floor = mirrorLakeFloor(c, q, past), calm = glm::smoothstep(-40.0f, -75.0f, past), floor += calm * ground(q, 7.0f, s);
        else calm = glm::smoothstep(0.42f, 0.6f, d / a), floor = calm * ground(q, 9.0f, s);
        f.open(std::min(roughen((1.0f - e) * std::min(R, h), 1.3f, q, s), q.y - floor));
        slab(f, q.y, floor, R - d);
        if (lake) f.bank = std::min({floor - q.y, q.y + MirrorPlan::DEEP + 14.0f - MirrorPlan::LEVEL, past + 14.0f}), f.rock(f.bank);
        const float start = lake ? c.w * 1.08f + 8.0f : 0.8f * a; // of the passages
        const float end = len2(static_cast<float>(c.port.x - c.origin.x), static_cast<float>(c.port.z - c.origin.z));
        const float bend = 9.0f * std::sin((std::abs(q.x) - a) * 0.03f) * glm::smoothstep(a, a + 40.0f, std::abs(q.x)) * glm::smoothstep(end, end - 40.0f, std::abs(q.x));
        const float side = q.z - bend, low = q.y - calm * ground(q, 4.0f, s);
        const float tube = std::min(29.0f - len2(side, 0.95f * std::max(q.y - 14.0f, 0.0f)), std::min(std::abs(q.x) - start, end - std::abs(q.x)));
        f.open(std::min(roughen(tube, 0.7f, q, s + 4), low));
        f.rock(std::min({-low, q.y + SLAB, 42.0f - std::abs(side), std::abs(q.x) - start, end + 20.0f - std::abs(q.x)}));
        const float room = len2(std::abs(q.x) - end, q.z);
        f.open(std::min(roughen(38.0f - glm::length(vec3(std::abs(q.x) - end, 1.2f * std::max(q.y - 4.0f, 0.0f), q.z)), 0.6f, q, s + 5), low));
        f.rock(std::min({-low, q.y + SLAB, 50.0f - room}));
        break;
    }
    case T::ForgeHall: { // the same with a level floor and a basin for lava on one side (D-H33)
        const float d = len2(q.x, q.z), R = hallRadius(c, std::atan2(q.z, q.x)), e = std::sqrt(sq(sq(d / R)) + sq(std::max(q.y, 0.0f) / h));
        float past = NONE;
        const float floor = forgeFloor(c, q, past);
        f.open(std::min(roughen((1.0f - e) * std::min(R, h), 1.3f, q, s), q.y - floor));
        f.bank = std::min({floor - q.y, q.y + ForgePlan::DEEP + 14.0f - ForgePlan::LEVEL, R + 10.0f - d}), f.rock(f.bank);
        const float start = 0.8f * a, end = len2(static_cast<float>(c.port.x - c.origin.x), static_cast<float>(c.port.z - c.origin.z));
        const float bend = 9.0f * std::sin((std::abs(q.x) - a) * 0.03f) * glm::smoothstep(a, a + 40.0f, std::abs(q.x)) * glm::smoothstep(end, end - 40.0f, std::abs(q.x));
        const float side = q.z - bend, low = q.y - glm::smoothstep(0.92f * a, 1.05f * a, d) * ground(q, 4.0f, s);
        f.open(std::min(roughen(std::min(29.0f - len2(side, 0.95f * std::max(q.y - 14.0f, 0.0f)), std::min(std::abs(q.x) - start, end - std::abs(q.x))), 0.7f, q, s + 4), low));
        f.rock(std::min({-low, q.y + SLAB, 42.0f - std::abs(side), std::abs(q.x) - start, end + 20.0f - std::abs(q.x)}));
        f.open(std::min(roughen(38.0f - glm::length(vec3(std::abs(q.x) - end, 1.2f * std::max(q.y - 4.0f, 0.0f), q.z)), 0.6f, q, s + 5), low));
        f.rock(std::min({-low, q.y + SLAB, 50.0f - len2(std::abs(q.x) - end, q.z)}));
        break;
    }
    case T::Maze: { // storeys of passages along the edges of irregular cells; storeys touch where their floors swing
        const float d = len2(q.x, q.z), rim = a - d + 14.0f * valueNoise3(vec3(q.x, 0.0f, q.z) * 0.03f, s);
        if (rim < -20.0f) break;
        const int storeys = 2 + static_cast<int>(k[0] * 1.99f);
        const float cell = 88.0f + 36.0f * k[1];
        for (int i = 0; i < storeys; ++i) {
            const float level = 58.0f * i + 27.0f * valueNoise3(vec3(q.x, 40.0f * i, q.z) * 0.02f, s + i);
            const float y = q.y - level;
            if (y < -SLAB || y > 45.0f) continue;
            const vec2 g(q.x / cell + 7.3f * i, q.z / cell), base = glm::floor(g);
            vec2 n1(0.0f), n2(0.0f);
            float d1 = 1e9f, d2 = 1e9f;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dx = -1; dx <= 1; ++dx) {
                    const u64 b = hash2(static_cast<i64>(base.x) + dx, static_cast<i64>(base.y) + dz, s + 100 + i);
                    const vec2 at = base + vec2(dx, dz) + vec2(0.15f + 0.7f * hashToFloat(b), 0.15f + 0.7f * hashToFloat(hashCombine(b, 1)));
                    const float e = glm::dot(at - g, at - g);
                    if (e < d1) d2 = d1, n2 = n1, d1 = e, n1 = at;
                    else if (e < d2) d2 = e, n2 = at;
                }
            const float edge = (d2 - d1) / (2.0f * std::max(glm::length(n2 - n1), 0.05f)) * cell; // distance to the passage's middle
            const float half = w * (1.0f + 0.7f * valueNoise3(vec3(q.x, 9.0f * i, q.z) * 0.025f, s + 7)), top = h * (0.85f + 0.4f * valueNoise3(vec3(q.x, 5.0f, q.z) * 0.04f, s + 8 + i));
            f.open(std::min({half - edge - 0.12f * std::max(y, 0.0f) + 1.4f * valueNoise3(q * 0.1f, s), y, top - y, rim}));
            f.rock(std::min({-y, y + 10.0f, half + 4.0f - edge, rim}));
        }
        break;
    }
    case T::Bedding: { // wide flat hall between two rock layers, propped by stubs
        const float d = len2(q.x, q.z), y = q.y - q.x * 0.12f * (k[0] - 0.5f) * 2.0f - ground(q, 5.0f, s);
        const float rim = a - d + 45.0f * valueNoise3(vec3(q.x, 0.0f, q.z) * 0.012f, s);
        const float gap = h * std::clamp(rim / (0.35f * a), 0.0f, 1.0f) * (0.8f + 0.35f * valueNoise3(vec3(q.x, 3.0f, q.z) * 0.02f, s + 4));
        f.open(std::min({y, gap - y, rim}));
        slab(f, y, 0.0f, rim);
        const float cell = 75.0f;
        const vec2 g(q.x / cell, q.z / cell), base = glm::floor(g);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const u64 b = hash2(static_cast<i64>(base.x) + dx, static_cast<i64>(base.y) + dz, s + 200);
                if (hashToFloat(hashCombine(b, 2)) < 0.35f) continue;
                const vec2 at = (base + vec2(dx, dz) + vec2(hashToFloat(b), hashToFloat(hashCombine(b, 1)))) * cell;
                f.rock(std::min(pillarAt(vec3(q.x, y, q.z), at, 7.0f + 10.0f * hashToFloat(hashCombine(b, 3)), std::max(gap, 8.0f)), rim));
            }
        break;
    }
    case T::Terraces: { // amphitheatre: steps down to an arena under a dome
        const float ang = std::atan2(q.z, q.x), d = len2(q.x, q.z) * (1.0f + 0.13f * std::sin(ang * 3.0f + 6.0f * k[0]) + 0.05f * std::sin(ang * 7.0f)) + 9.0f * valueNoise3(vec3(q.x, 0.0f, q.z) * 0.035f, s);
        const float deep = h * 0.5f, step = 7.0f + 4.0f * k[1], arena = 0.22f * a;
        const float slope = deep * std::clamp((d - arena) / (a - arena), 0.0f, 1.2f), floor = std::floor(slope / step) * step;
        const float roof = h * (0.35f + 0.65f * std::sqrt(std::max(1.0f - sq(d / a), 0.0f)));
        f.open(std::min({q.y - floor, roughen(roof + 0.3f * deep - q.y, 1.0f, q, s), a - d}));
        slab(f, q.y, floor, a - d);
        break;
    }
    case T::Helix:
    case T::Spiral: { // winding ramp around a core; as a link it drifts from one end (origin) down to the other (to)
        const bool link = c.type == T::Spiral;
        const float t = q.y / h;
        if (t < -0.1f || t > 1.1f) break;
        vec2 centre(0.0f);
        const float R = a, pitch = 75.0f + 20.0f * k[1];
        if (link) { // the axis runs so that the ramp starts at one end and arrives at the other
            const vec3 to(c.to - c.origin);
            const float a0 = 2.0f * PI * k[2], a1 = a0 + 2.0f * PI * h / pitch;
            centre = glm::mix(vec2(std::cos(a0), std::sin(a0)) * -R, vec2(to.x, to.z) - vec2(std::cos(a1), std::sin(a1)) * R, std::clamp(t, 0.0f, 1.0f));
            for (const vec3 end : {vec3(0.0f), to}) // little landings
                f.open(std::min(1.5f * w - glm::length((q - end - vec3(0.0f, 0.5f * w, 0.0f)) * vec3(1.0f, 1.2f, 1.0f)), q.y - end.y));
        }
        const float x = q.x - centre.x, z = q.z - centre.y, d = len2(x, z);
        if (d > R + 3.0f * w + 30.0f) break;
        const float phase = q.y / pitch - std::atan2(z, x) / (2.0f * PI) + k[2];
        const float dy = (phase - std::round(phase)) * pitch; // height above the nearest turn of the ramp
        const float round = w - len2(d - R, dy), tube = std::abs(round) > 0.25f * w + 5.0f ? round : round + 0.18f * w * valueNoise3(q * 0.03f, s) + 0.5f * rough(q, s);
        f.open(std::min({tube, dy + 0.55f * w, 1.6f * w + h - q.y, q.y + 0.7f * w}));
        f.rock(std::min({-0.55f * w - dy, dy + 0.55f * w + 9.0f, 0.9f * w - std::abs(d - R), h - q.y, q.y + 8.0f}));
        if (!link) f.open(std::min({0.32f * a - d, h - 14.0f - q.y, q.y - 4.0f})); // open core
        else f.rock(std::min({roughen(R - 0.75f * w - d, 0.6f, q, s), h - q.y, q.y + 12.0f})); // in halls it winds around a pillar
        break;
    }
    case T::Keyhole: { // old round tube with a slot cut into its floor by a later stream
        const float x = q.x / a;
        if (std::abs(x) >= 1.0f) break;
        const float mid = 3.0f * w * meander(q.x, 0.01f, s + 11), level = h + 0.05f * a * std::sin(x * 3.0f + 6.0f * k[2]);
        const float end = std::pow(1.0f - x * x, 0.3f), u = std::abs(q.z - mid), y = q.y - level;
        f.open(w * end * (1.0f + 0.15f * valueNoise3(vec3(q.x * 0.04f, 0.0f, 0.0f), s)) - len2(u, y * 1.15f));
        const float slotMid = mid + 0.35f * w * std::sin(q.x * 0.11f + q.y * 0.03f), floor = ground(q, 5.0f, s);
        f.open(std::min({(0.24f * w + 2.0f) * end + 1.2f * std::sin(q.y * 0.16f + q.x * 0.02f) - std::abs(q.z - slotMid), -y, q.y - floor}));
        f.rock(std::min({floor - q.y, q.y - floor + SLAB, 0.24f * w + 12.0f - std::abs(q.z - slotMid), a - std::abs(q.x)}));
        break;
    }
    case T::Cathedral: { // long nave with a pointed vault, ribs, two rows of pillars and low side aisles
        const float line = 0.45f * w * meander(q.x, 0.004f, s + 11); // the nave bends a little and narrows at both ends
        const float x = std::abs(q.x), u = std::abs(q.z - line), t = std::max(q.y, 0.0f) / h, bay = 62.0f + 18.0f * k[0];
        const float wide = w * (0.45f + 0.55f * std::pow(std::max(1.0f - sq(sq(q.x / a)), 0.0f), 0.5f)) * (1.0f + 0.16f * valueNoise3(vec3(q.x * 0.013f, 0.0f, q.z > line ? 5.0f : 0.0f), s + 12));
        const float end = std::min(a - x - 0.25f * a * sq(u / (1.75f * w)) + 9.0f * valueNoise3(vec3(0.0f, q.y, q.z) * 0.04f, s), 200.0f);
        const float vault = wide * std::pow(std::max(1.0f - std::pow(t, 1.9f), 0.0f), 0.8f), floor = ground(q, 3.5f, s);
        const float rib = std::abs(fract(q.x / bay) - 0.5f) * bay; // 0 on the line of the pillars
        f.open(std::min({roughen((vault - u) * 0.8f, 0.5f, q, s), q.y - floor, end}));
        const float aisle = wide * 1.75f, low = h * 0.42f * std::sqrt(std::max(1.0f - sq((u - 1.3f * wide) / (0.6f * wide)), 0.0f));
        f.open(std::min({roughen(aisle - u, 0.5f, q, s), low - q.y, q.y - floor, end}));
        slab(f, q.y, floor, std::min(aisle - u, end));
        f.rock(std::min({5.0f - rib, 7.0f - (vault - u) * 0.8f, end, vault - u + 20.0f, q.y - 0.4f * h})); // ribs of the vault
        const vec2 at(0.0f, wide * 0.92f);
        f.rock(std::min(pillarAt(vec3(rib, q.y, u), at, 15.0f + 7.0f * k[1] + 4.0f * valueNoise3(vec3(std::floor(q.x / bay), 0.5f, q.z > line ? 3.5f : 0.5f), s), h * 0.45f) + 0.8f * std::sin(std::atan2(u - at.y, rib) * 8.0f), h * 0.47f - q.y));
        break;
    }
    case T::Bubbles: { // cluster of gas bubbles that run into each other
        vec3 at(0.0f, 0.6f * w, 0.0f);
        float r = w;
        for (int i = 0; i < 13; ++i) {
            const u64 b = hashCombine(s, 300 + i);
            const vec3 v = q - at;
            f.open(std::min(r - glm::length(v) + 0.7f * valueNoise3(q * 0.1f, s), v.y + 0.72f * r));
            const float ang = 2.0f * PI * hashToFloat(b), next = w * (0.4f + 0.75f * hashToFloat(hashCombine(b, 1)));
            const float step = (r + next) * 0.78f;
            const float rise = (hashToFloat(hashCombine(b, 2)) - 0.5f) * 0.7f;
            vec3 to = at + vec3(std::cos(ang), rise, std::sin(ang)) * step;
            if (len2(to.x, to.z) > 2.0f * a) to = vec3(at.x * 0.6f, at.y + rise * step, at.z * 0.6f); // stay in the cluster
            to.y = std::clamp(to.y, 0.4f * w, std::max(h - 0.6f * next, 0.5f * w));
            at = to, r = next;
        }
        break;
    }
    case T::Needles: { // hall full of slender rock needles, some hanging
        const float d = len2(q.x, q.z), rim = a - d + 25.0f * valueNoise3(vec3(q.x, 0.0f, q.z) * 0.02f, s);
        const float floor = ground(q, 14.0f, s), roof = (h + 34.0f * valueNoise3(vec3(q.x, 0.0f, q.z) * 0.014f, s + 9)) * std::sqrt(std::clamp(rim / (0.6f * a), 0.0f, 1.0f)) ;
        f.open(std::min({q.y - floor, roughen(roof - q.y, 1.2f, q, s + 4), rim}));
        slab(f, q.y, floor, rim);
        const float cell = 46.0f + 16.0f * k[0];
        const vec2 g(q.x / cell, q.z / cell), base = glm::floor(g);
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const u64 b = hash2(static_cast<i64>(base.x) + dx, static_cast<i64>(base.y) + dz, s + 400);
                const vec2 at = (base + vec2(dx, dz) + vec2(hashToFloat(b), hashToFloat(hashCombine(b, 1)))) * cell;
                const float tall = h * (0.12f + 0.75f * sq(hashToFloat(hashCombine(b, 2)))), thick = 6.0f + 0.055f * tall;
                const bool hang = hashToFloat(hashCombine(b, 3)) < 0.25f;
                const float e = (hang ? h - q.y : q.y - floor) / tall; // 0 at the foot .. 1 at the tip
                if (e > 1.0f || hashToFloat(hashCombine(b, 4)) < 0.2f) continue;
                f.rock(std::min(thick * std::pow(1.0f - std::max(e, 0.0f), 0.65f) * (1.0f + 0.16f * std::sin(q.y * 0.35f + 6.0f * hashToFloat(b))) - len2(q.x - at.x, q.z - at.y), rim + 10.0f));
            }
        break;
    }
    case T::Collapse: { // sheer round pit whose fallen roof lies as a cone of blocks in the middle
        const float d = len2(q.x, q.z), t = q.y / h, ang = std::atan2(q.z, q.x);
        const float r = a * (1.0f + 0.07f * std::sin(ang * 4.0f + 6.0f * k[0]) + 0.1f * std::sin(ang * 2.0f + 6.0f * k[1]) + 0.32f * std::exp(-t * 5.0f)) * (t > 0.8f ? std::sqrt(std::max(1.0f - sq((t - 0.8f) / 0.22f), 0.0f)) : 1.0f);
        const float ledges = 4.0f * (fract(q.y / 48.0f + 0.3f * std::sin(ang * 2.0f)) - 0.5f);
        const float cone = 0.3f * h * std::max(1.0f - d / (0.95f * a), 0.0f) + 9.0f * valueNoise3(q * 0.055f, s + 6) + 5.0f * valueNoise3(q * 0.14f, s + 7);
        f.open(std::min({roughen(r - d + ledges, 0.7f, q, s), q.y - cone, h - q.y}));
        f.rock(std::min({cone - q.y, q.y + SLAB, r - d + 12.0f}));
        break;
    }
    case T::Fissures: { // tall narrow cracks that cross each other
        const int count = 3 + static_cast<int>(k[0] * 1.99f);
        const float floor = ground(q, 6.0f, s);
        for (int i = 0; i < count; ++i) {
            const u64 b = hashCombine(s, 500 + i);
            const float ang = PI * (i + 0.5f * hashToFloat(b)) / count, off = (hashToFloat(hashCombine(b, 1)) - 0.5f) * 0.5f * a, lean = (hashToFloat(hashCombine(b, 2)) - 0.5f) * 0.35f;
            const float x = q.x * std::cos(ang) + q.z * std::sin(ang), z = -q.x * std::sin(ang) + q.z * std::cos(ang) - off - lean * q.y;
            const float half = a * (0.65f + 0.35f * hashToFloat(hashCombine(b, 3))), e = 1.0f - sq(x / half);
            if (e <= 0.0f) continue;
            const float top = h * (0.55f + 0.45f * hashToFloat(hashCombine(b, 4))) * std::sqrt(e), jag = 5.0f * valueNoise3(vec3(x * 0.05f, q.y * 0.025f, static_cast<float>(i)), b);
            const float wide = w * std::pow(e, 0.4f) * (1.0f - 0.55f * std::clamp(q.y / top, 0.0f, 1.0f));
            f.open(std::min({wide - std::abs(z + jag) + 0.8f * valueNoise3(q * 0.13f, b), q.y - floor, (top - q.y) * 0.5f}));
            f.rock(std::min({floor - q.y, q.y - floor + SLAB, wide + 8.0f - std::abs(z + jag)}));
        }
        break;
    }
    case T::Hidden: { // sealed little chamber: only a pickaxe finds it
        const float d = glm::length(vec3(q.x / a, (q.y - 0.45f * h) / (0.55f * h), q.z / a)), scale = std::min(a, 0.55f * h);
        const float in = roughen((1.0f - d) * scale, 1.0f, q, s);
        f.open(std::min(in, q.y - ground(q, 2.0f, s)));
        if (in < 14.0f) f.rock(std::min(in + 16.0f, std::max(-in, -(q.y - ground(q, 2.0f, s)))));
        break;
    }
    case T::Lookout: { // short level way with a sill of rock at its end, open to the hall behind (D-H38)
        const vec3 to(c.to - c.origin);
        const float l = len2(to.x, to.z), at = (q.x * to.x + q.z * to.z) / l, side = (-q.x * to.z + q.z * to.x) / l;
        if (at < -6.0f || at > l + 14.0f) break;
        const float flare = w + 5.0f * glm::smoothstep(0.55f * l, l, at) + 1.2f * valueNoise3(vec3(at, q.y, side) * 0.09f, s);
        const float sill = at > l - 9.0f ? 7.0f + 3.0f * valueNoise3(vec3(side * 0.13f, 0.0f, 0.0f), s + 1) : 0.0f; // one leans on it
        const float arch = h + 0.5f * (flare - w) - 0.045f * side * side + 1.5f * valueNoise3(vec3(at, 0.0f, side) * 0.07f, s + 2);
        f.open(std::min({flare - std::abs(side), q.y - sill - 0.6f * valueNoise3(q * 0.08f, s + 3), arch - q.y}));
        if (at > 3.0f && at < l) f.rock(std::min({(at > l - 9.0f ? sill : 0.0f) - q.y - 1.0f, q.y + 12.0f, flare - std::abs(side)}));
        break;
    }
    case T::Gallery: { // walkable passage between two forms, winding on the way
        if (c.genesis != CaveGenesis::Kind::None) { // D-H37
            const GallerySpot at = gallerySpot(c, p);
            if (!at.inside) break;
            const GenesisProfile g = genesisProfile(c, at.at, at.l, at.side, at.y, at.r);
            f.air = g.air, f.solid = g.solid, f.bank = g.bank;
            break;
        }
        const vec3 to(c.to - c.origin);
        const float l2 = to.x * to.x + to.z * to.z, l = std::sqrt(l2);
        const float t = (q.x * to.x + q.z * to.z) / l2;
        if (t < -0.02f || t > 1.02f) break;
        const float e = std::clamp(t, 0.0f, 1.0f);
        const GalleryLine line = galleryLine(c, e, l);
        const float side = (-q.x * to.z + q.z * to.x) / l - line.side, at = e * l, r = line.r, y = q.y - line.level;
        if (y < -30.0f || y > 5.0f * r + 30.0f || std::abs(side) > 4.0f * r + 30.0f) break;
        const float flat = std::exp2(1.5f * (k[3] - 0.5f) + 0.9f * std::sin(at * 0.019f + 6.0f * k[2]) * std::sin(at * 0.0083f + 6.0f * k[0])); // > 1: wide and low
        const float sx = std::max(flat, 9.0f / r), sy = std::max(1.0f / std::sqrt(flat), 12.5f / r); // one can always walk upright
        const float tube = (r - len2(side / sx, (y - 0.7f * r * sy) / sy)) * std::min({sx, sy, 1.0f});
        f.open(std::min(roughen(tube, 0.35f + 0.012f * w, q, s), y + 0.8f * valueNoise3(q * 0.08f, s + 3)));
        f.rock(std::min({-y - 1.0f, y + 8.0f + 0.25f * r, r * sx - std::abs(side)}));
        break;
    }
    }
    return f;
}

GallerySpot gallerySpot(const CaveForm& c, dvec3 p) {
    GallerySpot s;
    const vec3 q(p - c.origin), to(c.to - c.origin);
    const float l2 = to.x * to.x + to.z * to.z, t = (q.x * to.x + q.z * to.z) / l2;
    s.l = std::sqrt(l2);
    if (t < -0.02f || t > 1.02f) return s;
    s.e = std::clamp(t, 0.0f, 1.0f), s.at = s.e * s.l;
    const GalleryLine line = galleryLine(c, s.e, s.l);
    s.side = (-q.x * to.z + q.z * to.x) / s.l - line.side, s.y = q.y - line.level, s.r = line.r;
    s.inside = s.y >= -30.0f && s.y <= 5.0f * s.r + 30.0f && std::abs(s.side) <= 4.0f * s.r + 30.0f;
    return s;
}

CaveForm::Type WorldGenerator::caveFormType(const std::string& name) {
    for (const Kind& k : KINDS)
        if (name == k.name) return k.type;
    throw std::runtime_error("Unknown cave form: " + name);
}

float WorldGenerator::lavaStream(const CaveForm& c, dvec3 p) {
    if (glm::any(glm::lessThan(p, c.lo)) || glm::any(glm::greaterThan(p, c.hi))) return -1e6f;
    if (c.type == T::Gallery) { // brook on the lowest storeys (D-H37)
        const GallerySpot s = gallerySpot(c, p);
        if (!s.inside || s.y > 1.0f || s.y < -20.0f) return -1e6f;
        const Brook b = genesisBrook(c, s.at, s.l, s.r);
        return b.half <= 0.0f ? -1e6f : std::min({b.half + 1.0f - std::abs(s.side - b.mid), b.level - s.y, s.y - (b.level - b.deep) + 2.0f});
    }
    const vec3 r(p - c.origin);
    const vec3 q(r.x * c.dir.x + r.z * c.dir.y, r.y, -r.x * c.dir.y + r.z * c.dir.x);
    if (std::abs(q.x) > 0.93f * c.a) return -1e6f;
    if (c.type == T::Canyon) {
        const Stream b = riverAt(c, q.x);
        return std::min({b.half + 1.0f - std::abs(q.z - b.mid), b.floor - q.y, q.y - (b.floor - b.deep) + 2.0f});
    }
    const Stream b = streamAt(c, q.x);
    return std::min({b.half + 1.0f - std::abs(q.z - b.mid), b.floor - 2.0f - q.y, q.y - (b.floor - b.deep) + 2.0f});
}

int WorldGenerator::lakePassage(const CaveForm* const* forms, size_t n, const CavePick& k, dvec3 p) const {
    int found = 0;
    if (k.liquid == AIR || k.liquid != pools_.water || p.y >= k.liquidY + LAVA_FREEBOARD) return found;
    for (size_t i = 0; i < n; ++i) {
        const CaveForm& c = *forms[i];
        if ((c.type != T::Gallery && c.type != T::Spiral) || glm::any(glm::lessThan(p, c.lo)) || glm::any(glm::greaterThan(p, c.hi))) continue;
        const float d = formAt(c, p).air;
        if (d > 0.0f) return 1;
        if (d > -11.0f) found = -1;
    }
    return found;
}

// Middle line of the water (D-H40) at `at` along a passage or canyon, in its own frame: x along, y across.
bool WorldGenerator::brookLine(const CaveForm& c, float at, BrookLine& b) {
    if (c.type == T::Gallery) {
        const float l = len2(static_cast<float>(c.to.x - c.origin.x), static_cast<float>(c.to.z - c.origin.z));
        if (at <= 0.0f || at >= l) return false;
        const GalleryLine g = galleryLine(c, at / l, l);
        const Brook k = genesisBrook(c, at, l, g.r);
        b = {g.side + k.mid, k.half, g.level + k.level, k.deep};
        return k.half > 0.0f;
    }
    if (c.type != T::Canyon || std::abs(at) > 0.93f * c.a) return false;
    const Stream s = riverAt(c, at);
    b = {s.mid, s.half, s.floor, s.deep};
    return true;
}

bool WorldGenerator::inLavaStream(const std::vector<const CaveForm*>& forms, dvec3 p) const {
    for (const CaveForm* f : forms)
        if (f->stream && lavaStream(*f, p) > 0.0f) return true;
    return false;
}

bool WorldGenerator::inBrook(const std::vector<const CaveForm*>& forms, dvec3 p) const {
    for (const CaveForm* f : forms)
        if (f->stream && f->type == T::Gallery && lavaStream(*f, p) > 0.0f) return true;
    return false;
}

vec2 WorldGenerator::formField(const CaveForm* const* forms, size_t n, dvec3 p) const {
    float air = NONE, solid = NONE, link = NONE, window = NONE, bank = NONE, gorge = NONE, path = NONE;
    for (size_t i = 0; i < n; ++i) {
        const CaveForm& c = *forms[i];
        if (p.x < c.lo.x || p.y < c.lo.y || p.z < c.lo.z || p.x > c.hi.x || p.y > c.hi.y || p.z > c.hi.z) continue;
        const Field f = formAt(c, p);
        const float near = std::max(1.0f - std::abs(air - f.air) / 16.0f, 0.0f); // neighbours melt into each other
        air = std::max(air, f.air) + 4.0f * near * near, bank = std::max(bank, f.bank);
        if (c.type == T::Gallery || c.type == T::Spiral || c.type == T::Lookout) link = std::max(link, f.air), path = std::max(path, f.solid);
        else solid = std::max(solid, f.solid);
        if (c.wonder) gorge = f.air;
        if (c.type == T::Shaft && c.to.y != 0.0 && f.air > 0.0f) window = f.solid;
    }
    solid = std::max(solid, std::min(path, -gorge)); // no causeways in a wonder (D-H17)
    // In a cold window (D-H9) nothing cuts or blocks the ledge.
    if (window > NONE) return {std::clamp(air, -24.0f, 24.0f), std::clamp(window, -24.0f, 24.0f)};
    // Links stay open through pillars, walls and floors of what they join, but not through the banks of a river.
    return {std::clamp(air, -24.0f, 24.0f), std::clamp(std::max(std::min(solid, -link), bank), -24.0f, 24.0f)};
}

// ------------------------------------------------------------------------------------------
// Loading and placement
// ------------------------------------------------------------------------------------------

void WorldGenerator::loadCaveForms(const nlohmann::json& forms, const std::function<int(const std::string&)>& layerIndex) {
    const float toVox = 1.0f / voxelSize_;
    formSize_ = dvec3(forms.at("cellSize")[0].get<double>(), forms.at("cellSize")[1].get<double>(), forms.at("cellSize")[0].get<double>()) * static_cast<double>(toVox);
    formChance_ = forms.value("chance", formChance_);
    formLink_ = forms.value("link", formLink_);
    formRoof_ = forms.value("roof", 8.0f) * toVox;
    if (forms.contains("net")) {
        const auto& n = forms["net"];
        netSize_ = dvec3(n.at("cellSize")[0].get<double>(), n.at("cellSize")[1].get<double>(), n.at("cellSize")[0].get<double>()) * static_cast<double>(toVox);
        netChance_ = {n.at("chance")[0].get<float>(), n.at("chance")[1].get<float>()};
        netWidth_ = vec2(n.at("width")[0].get<float>(), n.at("width")[1].get<float>()) * toVox;
    }
    auto biomeFactors = [&](const nlohmann::json& j, const std::string& what) {
        std::unordered_map<int, float> out;
        if (!j.contains("biomes")) return out;
        for (const auto& [name, w] : j["biomes"].items()) {
            const auto it = std::find_if(underground_.begin(), underground_.end(), [&](const UndergroundBiome& u) { return u.name == name; });
            if (it == underground_.end()) throw std::runtime_error("Unknown underground biome in " + what + ": " + name);
            out[static_cast<int>(it - underground_.begin())] = w.get<float>();
        }
        return out;
    };
    if (forms.contains("skies"))
        for (const auto& j : forms["skies"]) { // D-H7
            CaveSky s;
            s.name = j.at("name").get<std::string>();
            s.label = j.value("label", s.name);
            s.weight = j.value("weight", s.weight);
            s.biomes = biomeFactors(j, "cave sky " + s.name);
            s.band = j.value("band", s.band);
            s.bandWidth = j.value("bandWidth", 9.0f) * toVox;
            s.scatter = j.value("scatter", s.scatter);
            s.density = j.value("density", s.density);
            for (const auto& f : j.at("features")) {
                const bool large = f.value("large", false);
                const CaveFeature c = loadCaveFeature(f, large ? 56.0f : 20.0f);
                if (c.surface != CaveFeature::CEILING) throw std::runtime_error("Cave sky " + s.name + ": features must hang from the ceiling");
                s.growth[large ? 1 : 0].push_back({c, f.value("hue", -1.0f)});
            }
            caveSkies_.push_back(std::move(s));
        }
    for (const auto& j : forms.at("list")) {
        CaveFormType t;
        const std::string type = j.at("type").get<std::string>();
        const auto* k = std::find_if(std::begin(KINDS), std::end(KINDS), [&](const Kind& e) { return type == e.name; });
        if (k == std::end(KINDS)) throw std::runtime_error("Unknown cave form: " + type);
        t.type = k->type;
        t.label = j.value("label", type);
        t.sky = j.value("sky", 0.0f);
        auto range = [&](const char* key) { return j.contains(key) ? vec2(j[key][0].get<float>(), j[key][1].get<float>()) * toVox : vec2(0.0f); };
        t.size = range("size"), t.width = range("width"), t.height = range("height");
        t.layerWeight.assign(caveLayers_.size(), 0.0f);
        for (const auto& [name, w] : j.at("layers").items()) t.layerWeight[layerIndex(name)] = w.get<float>();
        t.biomes = biomeFactors(j, "cave form " + type);
        // A form may reach half a cell beyond its own (cellForms searches the neighbours).
        if (t.size.y * k->reachA + t.width.y * k->reachW > formSize_.x * 0.62 || t.height.y > formSize_.y * 1.05)
            throw std::runtime_error("Cave form too large for its cell: " + type);
        formTypes_.push_back(std::move(t));
    }
}

// The form of a cell alone (type None if there is none), without its links.
CaveForm WorldGenerator::buildForm(i64vec3 cell) const {
    CaveForm c;
    const u64 h = hash3(cell.x, cell.y, cell.z, static_cast<u64>(seed_) ^ 0xF0F3ull);
    Rng rng(h);
    if (!rng.chance(formChance_)) return c;
    const dvec3 at = (dvec3(cell) + dvec3(rng.range(0.28f, 0.72f), rng.range(0.1f, 0.5f), rng.range(0.28f, 0.72f))) * formSize_;
    const Composed col = compose(sampleRaw(at.x, at.z), at.x, at.z, false);
    const float depth = col.rawHeight - static_cast<float>(at.y);
    if (depth < formRoof_ + 25.0f) return c;
    int layer = 0;
    const float level = layerDepth(depth * voxelSize_, beltAt(at.x, at.z));
    while (layer + 1 < static_cast<int>(caveLayers_.size()) && level >= caveLayers_[layer + 1].top) ++layer;
    CaveRegion cand[MAX_REGION_CANDIDATES];
    const int biome = cavePick(cand, regionCandidates(at, at, cand, MAX_REGION_CANDIDATES), at, nUgA_.point3D(at.x, at.y, at.z),
                               nUgB_.point3D(at.x, at.y, at.z), nUgC_.point3D(at.x, at.y, at.z), depth, col.biome).biome;
    CaveSystem system; // halls fit the passages around them (D-H37)
    const CaveGenesis::Kind origin = genesisAt(at, system) ? genesisKind(system, biome) : CaveGenesis::Kind::None;
    auto weight = [&](const CaveFormType& t) {
        if (depth - formRoof_ < t.height.x) return 0.0f; // no room below the surface
        const auto it = t.biomes.find(biome);
        return t.layerWeight[layer] * (it != t.biomes.end() ? it->second : 1.0f) * genesis_.formFactor(t.type, origin);
    };
    float total = 0.0f;
    for (const CaveFormType& t : formTypes_) total += weight(t);
    if (total <= 0.0f) return c;
    float roll = rng.uniform() * total;
    const CaveFormType* pick = nullptr;
    for (const CaveFormType& t : formTypes_) {
        const float w = weight(t);
        if (w <= 0.0f) continue;
        pick = &t;
        if (roll < w) break;
        roll -= w;
    }
    const float big = std::pow(rng.uniform(), 1.4f); // small ones are common, big ones rare
    c.type = pick->type;
    c.label = &pick->label;
    c.origin = glm::floor(at);
    c.a = glm::mix(pick->size.x, pick->size.y, big);
    c.w = glm::mix(pick->width.x, pick->width.y, 0.5f * (big + rng.uniform()));
    c.h = std::min(glm::mix(pick->height.x, pick->height.y, 0.5f * (big + rng.uniform())), depth - formRoof_);
    const float turn = rng.range(0.0f, 2.0f * PI);
    c.dir = {std::cos(turn), std::sin(turn)};
    for (float& k : c.k) k = rng.uniform();
    c.seed = rng.next() >> 8;
    const Kind& kind = KINDS[static_cast<int>(c.type) - 1];
    const double reach = c.a * kind.reachA + c.w * kind.reachW + 16.0;
    const double low = c.type == T::LavaTube || c.type == T::Bedding ? 0.16 * c.a + SLAB : c.type == T::Maze ? 60.0 : SLAB + 30.0;
    const double high = c.type == T::LavaTube ? 0.16 * c.a + 2.0 * c.w : c.type == T::Keyhole ? c.h + 1.4 * c.w + 0.05 * c.a + 10.0
                      : c.type == T::Maze ? 3.0 * 58.0 + c.h : c.type == T::Bedding ? c.h + 0.13 * c.a + 10.0 : c.type == T::Terraces ? 1.25 * c.h + 12.0 : c.h + 16.0;
    c.lo = c.origin - dvec3(reach, low, reach);
    c.hi = c.origin + dvec3(reach, high, reach);
    c.links = kind.links;
    std::vector<const Wonder*> wonders; // forms make room for them (D-H17)
    wondersNear(c.lo, c.hi, wonders);
    if (!wonders.empty()) return CaveForm{};
    for (int i = 0, side = beltSide(c.origin); i < 10; ++i) { // the crust under the lava belt stays closed (D-H9)
        const dvec2 q = dvec2(c.origin.x, c.origin.z) + (i < 2 ? dvec2(0.0) : dvec2(i & 2 ? reach : -reach, i & 4 ? reach : -reach));
        if (side == 0 || beltSide(dvec3(q.x, i & 1 ? c.hi.y : c.lo.y, q.y)) != side) return CaveForm{};
    }
    if (c.type == T::LavaTube && belt_.enabled && layer == belt_.layer) c.stream = hashToFloat(hashCombine(h, 0x21FE)) < belt_.streamChance; // D-H10
    if (c.type == T::Canyon && pools_.enabled) { // river (D-H14): not in dry or frozen ground, well above the lava
        const RegionColumn col = regionColumn(static_cast<i64>(std::floor(c.origin.x / regionSize_.x)), static_cast<i64>(std::floor(c.origin.z / regionSize_.z)));
        const bool high = !belt_.enabled || c.origin.y > col.beltTop + 0.5 * pools_.aboveBelt;
        c.stream = high && !col.dry && !(col.climate & 0x80) && pools_.frozen[static_cast<size_t>(biome)] == 0 && hashToFloat(hashCombine(h, 0x71E4)) < pools_.rivers * std::min(1.0f, 1.4f * pools_.climate[col.climate & 0x7F]);
    }
    // Glowing sky (D-H7), with random numbers of its own: the shape does not depend on it.
    Rng skyRng(hashCombine(h, 0x5C1E));
    if (skyRng.chance(pick->sky)) c.sky = pickSky(biome, skyRng);
    // Where galleries arrive: just above the middle of the floor.
    c.port = c.origin + dvec3(0.0, c.type == T::LavaTube ? 0.0 : c.type == T::Keyhole ? c.h - 0.6 * c.w : 5.0, 0.0);
    if (c.type == T::Helix) c.port += dvec3(c.dir.x * c.a, 0.0, c.dir.y * c.a);
    return c;
}

const CaveSky* WorldGenerator::pickSky(int biome, Rng& rng) const {
    auto weight = [&](const CaveSky& s) {
        const auto it = s.biomes.find(biome);
        return s.weight * (it != s.biomes.end() ? it->second : 1.0f);
    };
    float sum = 0.0f;
    for (const CaveSky& s : caveSkies_) sum += weight(s);
    float r = rng.uniform() * sum;
    const CaveSky* sky = nullptr;
    for (const CaveSky& s : caveSkies_) {
        const float w = weight(s);
        if (w <= 0.0f) continue;
        sky = &s;
        if (r < w) break;
        r -= w;
    }
    return sky;
}

const CaveFeature* WorldGenerator::skyGrowth(const std::vector<const CaveForm*>& forms, int g, dvec3 p, float roll) const {
    for (const CaveForm* f : forms) {
        if (!f->sky || f->sky->growth[g].empty() || p.y < f->origin.y + 0.4 * f->h || glm::any(glm::lessThan(p, f->lo)) || glm::any(glm::greaterThan(p, f->hi))) continue;
        if (formField(&f, 1, p - dvec3(0.0, 4.0, 0.0)).x <= 0.0f) continue; // ceiling of a noise cave or passage beside it
        const CaveSky& s = *f->sky;
        const vec3 q(static_cast<float>(p.x - f->origin.x), 0.5f, static_cast<float>(p.z - f->origin.z));
        auto noise = [&](float scale, u64 k) { return valueNoise3(vec3(q.x / scale, 0.5f, q.z / scale), f->seed + k); };
        const float fine = noise(45.0f, 0x51);
        // A winding band across the middle of the hall, and clusters.
        const float turn = 2.0f * PI * f->k[3], side = (q.x * std::cos(turn) + q.z * std::sin(turn) + 80.0f * noise(260.0f, 0x52)) / s.bandWidth;
        const float band = std::exp(-side * side) * glm::smoothstep(-0.9f, 0.3f, fine);
        const float cluster = glm::smoothstep(-0.02f, 0.4f, noise(120.0f, 0x53) + 0.4f * fine);
        roll /= s.density * std::max(glm::mix(cluster, band, s.band), s.scatter);
        const float hue = std::clamp(0.5f + 0.9f * noise(170.0f, 0x54), 0.0f, 1.0f);
        for (const CaveSky::Growth& e : s.growth[g]) {
            const float chance = e.feature.chance * (e.hue < 0.0f ? 1.0f : std::clamp(1.5f - 2.5f * std::abs(e.hue - hue), 0.0f, 1.0f));
            if (roll < chance) return &e.feature;
            roll -= chance;
        }
        return nullptr;
    }
    return nullptr;
}

static u64 cellKey(i64vec3 c) { return hash3(c.x, c.y, c.z, 0xCE11); }
static u64 netKey(i64vec3 c) { return hash3(c.x, c.y, c.z, 0x4E72); }

// Is this point in a cave (noise and the given forms)?
bool WorldGenerator::carvedAt(dvec3 p, const CaveProbe& probe, const std::vector<const CaveForm*>& forms) const {
    const float depth = probe.ground - static_cast<float>(p.y);
    if (depth <= caveMinDepth_) return false;
    const CavePick k = cavePick(probe.regions.data(), probe.count, p, nUgA_.point3D(p.x, p.y, p.z),
                                nUgB_.point3D(p.x, p.y, p.z), nUgC_.point3D(p.x, p.y, p.z), depth, probe.biome);
    if (p.y < k.liquidY || inLavaStream(forms, p)) return false; // no way through lava
    return caveCarved(nCheese_.point3D(p.x, p.y, p.z), k.shape.large > 0.0f ? nCheeseLarge_.point3D(p.x, p.y, p.z) : 0.0f, nTunnelA_.point3D(p.x, p.y, p.z),
                      nTunnelB_.point3D(p.x, p.y, p.z), depth, k.shape, underground_[k.biome], formField(forms.data(), forms.size(), p));
}

// Walks over the floor of the cave at `from` towards `to` until a wall stops it: links leave a hall there, at floor level,
// instead of crossing it in the air.
dvec3 WorldGenerator::walkToWall(dvec3 from, dvec3 to, const std::vector<const CaveForm*>& forms) const {
    const dvec2 way(to.x - from.x, to.z - from.z);
    const double l = glm::length(way);
    if (l < 40.0) return from;
    const Composed c = compose(sampleRaw(from.x, from.z), from.x, from.z, false);
    CaveProbe col{c.rawHeight, c.biome};
    col.count = regionCandidates(glm::min(from, dvec3(to.x, from.y, to.z)) - dvec3(0, 250, 0), glm::max(from, dvec3(to.x, from.y, to.z)) + dvec3(0, 250, 0), col.regions.data(), MAX_REGION_CANDIDATES);
    dvec3 at = from;
    for (double d = 8.0; d < 0.7 * l; d += 8.0) {
        dvec3 p(from.x + way.x / l * d, at.y, from.z + way.y / l * d);
        if (carvedAt(p, col, forms)) {
            int down = 0;
            while (down < 9 && carvedAt(p - dvec3(0, 3, 0), col, forms)) p.y -= 3.0, ++down;
            if (down == 9) break; // edge of a drop
        } else {
            int up = 0;
            while (up < 5 && !carvedAt(p, col, forms)) p.y += 3.0, ++up;
            if (up == 5) break;
        }
        at = p;
    }
    return at;
}

// Passage between two points: a winding gallery, or a ramp around an axis if `up` or too steep. False if they are too close.
bool WorldGenerator::buildLink(dvec3 a, dvec3 b, bool up, vec2 width, vec2 radius, const std::vector<const CaveForm*>& forms, u64 seed, CaveForm& g) const {
    static const std::string gallery = "Verbindungsgang", spiral = "Wendelgang";
    const dvec3 a0 = a;
    a = walkToWall(a, b, forms), b = walkToWall(b, a0, forms);
    if (a.y > b.y) std::swap(a, b);
    const double flat = glm::length(dvec2(b.x - a.x, b.z - a.z)), rise = b.y - a.y;
    up = rise > 0.5 * flat; // steeper than a staircase
    if (up ? rise < 50.0 : flat < 30.0) return false;
    const int side0 = beltSide(a);
    for (int i = 1; i <= 4; ++i)
        if (side0 == 0 || beltSide(glm::mix(a, b, 0.25 * i) + dvec3(0.0, i == 4 ? 30.0 : 0.0, 0.0)) != side0) return false;
    Rng rng(seed);
    g = CaveForm{};
    g.type = up ? T::Spiral : T::Gallery;
    g.label = up ? &spiral : &gallery;
    g.origin = a, g.to = b;
    g.w = glm::mix(width.x, width.y, sq(rng.uniform()));
    g.a = up ? rng.range(radius.x, radius.y) : 0.0f;
    g.h = static_cast<float>(rise);
    for (float& k : g.k) k = rng.uniform();
    if (up) {
        g.w = std::max(g.w, 14.0f);
        g.a = std::max(g.a, static_cast<float>(flat / rise) * (75.0f + 20.0f * g.k[1]) * 0.4f); // the more the axis drifts, the wider the turns
    }
    g.seed = rng.next() >> 8;
    const double side = up ? 2.0 * g.a + 2.0 * g.w + 8.0 : 0.14 * flat + 8.0 * g.w;
    g.lo = glm::min(a, b) - dvec3(side, 45.0, side);
    g.hi = glm::max(a, b) + dvec3(side, 35.0 + 5.0 * g.w, side);
    if (!up) shapeGallery(g, static_cast<float>(flat)); // D-H37
    for (const CaveForm* f : forms) // no brook across a river or lava, none into the hall of a wonder
        if (g.stream && (f->stream || f->wonder) && glm::all(glm::lessThan(f->lo, g.hi)) && glm::all(glm::greaterThan(f->hi, g.lo))) g.stream = false;
    return true;
}

// Node of the passage net (D-H6): a spot on the floor of a cave in this cell (the end of an entrance, a form, a noise cave),
// else sometimes a bare junction. y = NaN: nothing here.
dvec3 WorldGenerator::netNode(i64vec3 cell) const {
    const u64 key = hash3(cell.x, cell.y, cell.z, 0x4E7);
    {
        std::lock_guard lock(formMutex_);
        if (auto it = netNodes_.find(key); it != netNodes_.end()) return it->second;
    }
    const dvec3 lo = dvec3(cell) * netSize_, hi = lo + netSize_, none(0.0, std::nan(""), 0.0);
    dvec3 node = none;
    Rng rng(hash3(cell.x, cell.y, cell.z, static_cast<u64>(seed_) ^ 0x4E70ull));
    auto at = [&] { return lo + netSize_ * dvec3(rng.uniform(), rng.uniform(), rng.uniform()); };
    const dvec3 mid = (lo + hi) * 0.5;
    const float ground = compose(sampleRaw(mid.x, mid.z), mid.x, mid.z, false).rawHeight;
    if (hi.y > ground - formRoof_ && lo.y < ground) { // near the surface: the end of a dry entrance comes first
        std::vector<const CaveEntrance*> es;
        entrancesNear(lo.x, lo.z, hi.x, hi.z, es);
        for (const CaveEntrance* e : es) {
            if (e->nodes.empty() || !e->basins.empty()) continue;
            const dvec3 end = e->origin + dvec3(vec3(e->nodes.back())) - dvec3(0.0, 0.4 * e->nodes.back().w, 0.0);
            if (glm::all(glm::greaterThanEqual(end, lo)) && glm::all(glm::lessThan(end, hi))) node = end;
        }
    }
    if (std::isnan(node.y) && lo.y < ground - formRoof_) {
        std::vector<const CaveForm*> forms;
        placedForms(lo, hi, forms);
        for (const CaveForm* f : forms) { // both ends of a cold window (D-H9)
            if ((f->type != T::Shaft && !f->wonder) || f->to.y == 0.0) continue; // and of a wonder (D-H17)
            for (const dvec3& end : {f->port, f->to})
                if (glm::all(glm::greaterThanEqual(end, lo)) && glm::all(glm::lessThan(end, hi))) node = end;
        }
        // Well below the surface the ground above the middle of the cell will do for all of it.
        const bool shallow = hi.y > ground - 500.0f;
        CaveProbe col{ground, compose(sampleRaw(mid.x, mid.z), mid.x, mid.z, false).biome};
        col.count = regionCandidates(lo - dvec3(0, 250, 0), hi, col.regions.data(), MAX_REGION_CANDIDATES);
        CaveSystem system;
        int near = 0; // 1: in a system, -1: not
        double bestOff = 1e9;
        dvec3 found = none;
        for (int i = 0; i < 26 && std::isnan(node.y); ++i) {
            dvec3 p = at();
            if (shallow) col.ground = compose(sampleRaw(p.x, p.z), p.x, p.z, false).rawHeight;
            if (p.y > col.ground - formRoof_ || !carvedAt(p, col, forms) || !carvedAt(p + dvec3(0, 6, 0), col, forms)) continue;
            int down = 0;
            while (down < 60 && carvedAt(p - dvec3(0, 4, 0), col, forms)) p.y -= 4.0, ++down;
            if (down == 60 || p.y <= lo.y - 40.0) continue;
            if (!near) near = genesisAt(p, system) ? 1 : -1;
            // Best on a storey (D-H37): passages between such places run level.
            if (const double off = near > 0 ? std::abs(p.y - system.storey(p.y)) : 0.0; off < bestOff) bestOff = off, found = glm::floor(p);
            if (bestOff < 12.0) node = found;
        }
        if (std::isnan(node.y)) node = found;
        if (std::isnan(node.y) && rng.chance(0.6f)) {
            const dvec3 p = at();
            if (p.y < compose(sampleRaw(p.x, p.z), p.x, p.z, false).rawHeight - formRoof_ - 20.0f && beltSide(p) != 0) {
                node = glm::floor(p);
                if (CaveSystem s; genesisAt(p, s)) node.y = std::clamp(s.storey(node.y), lo.y - 40.0, node.y); // on a storey (D-H37)
            }
        }
    }
    std::lock_guard lock(formMutex_);
    return netNodes_.emplace(key, node).first->second;
}

// Passages from a cell of the net to the next ones in x, z and y, cached.
const std::vector<CaveForm>& WorldGenerator::netLinks(i64vec3 cell) const {
    const u64 key = netKey(cell);
    {
        std::lock_guard lock(formMutex_);
        if (auto it = net_.find(key); it != net_.end()) return *it->second;
    }
    auto out = std::make_unique<std::vector<CaveForm>>();
    const dvec3 a = netNode(cell);
    if (!std::isnan(a.y)) {
        const i64vec3 steps[3] = {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}};
        std::vector<const Wonder*> wonders; // wide passages always lead to the ends of a wonder (D-H17), none from one to the other
        wondersNear(a - netSize_ * 2.0, a + netSize_ * 2.0, wonders);
        auto wonderEnd = [&](dvec3 p) {
            const auto it = std::find_if(wonders.begin(), wonders.end(), [&](const Wonder* w) { return p == w->form->port || p == w->form->to; });
            return it != wonders.end() ? *it : nullptr;
        };
        for (int i = 0; i < 3; ++i) {
            Rng rng(hash3(cell.x, cell.y, cell.z, 0x4E71 + i));
            const bool chosen = rng.chance(i == 2 ? netChance_.y : netChance_.x);
            if (!chosen && wonders.empty()) continue;
            const dvec3 b = netNode(cell + steps[i]);
            const Wonder *atA = wonderEnd(a), *atB = wonderEnd(b);
            const bool road = i < 2 && (atA || atB);
            if (std::isnan(b.y) || !(chosen || road) || (atA && atA == atB)) continue;
            std::vector<const CaveForm*> forms;
            placedForms(glm::min(a, b) - 60.0, glm::max(a, b) + 60.0, forms);
            CaveForm link;
            if (buildLink(a, b, i == 2, road ? vec2(17.0f, 23.0f) : netWidth_, vec2(30.0f, 52.0f), forms, rng.next(), link)) {
                link.axis = i;
                if (!road && link.type == T::Gallery) paceGallery(link, forms); // D-H38
                CaveForm window;
                const bool view = link.type == T::Gallery && buildLookout(link, window);
                out->push_back(link);
                if (view) out->push_back(window);
            }
        }
    }
    std::lock_guard lock(formMutex_);
    return *net_.emplace(key, std::move(out)).first->second;
}


// Form of a cell and its links to the next cells in x, z (galleries) and y (winding ramps), cached.
const std::vector<CaveForm>& WorldGenerator::cellForms(i64vec3 cell) const {
    const u64 key = cellKey(cell);
    {
        std::lock_guard lock(formMutex_);
        if (auto it = forms_.find(key); it != forms_.end()) return *it->second;
    }
    auto base = [&](i64vec3 c) {
        const u64 k = hash3(c.x, c.y, c.z, 0xBA5E);
        {
            std::lock_guard lock(formMutex_);
            if (auto it = formBases_.find(k); it != formBases_.end()) return it->second;
        }
        const CaveForm f = buildForm(c);
        std::lock_guard lock(formMutex_);
        formBases_.emplace(k, f);
        return f;
    };
    auto out = std::make_unique<std::vector<CaveForm>>();
    const CaveForm own = base(cell);
    if (own.type != T::None) out->push_back(own);
    if (own.links) {
        const i64vec3 steps[3] = {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}};
        for (int i = 0; i < 3; ++i) {
            Rng rng(hash3(cell.x, cell.y, cell.z, 0x71A6 + i));
            if (!rng.chance(formLink_)) continue;
            const CaveForm next = base(cell + steps[i]);
            if (!next.links) continue;
            const std::vector<const CaveForm*> ends = {&own, &next};
            CaveForm link;
            const bool ok = buildLink(own.port, next.port, i == 2, vec2(13.0f, 24.0f), vec2(75.0f, 125.0f), ends, rng.next(), link);
            if (ok) out->push_back(link);
        }
    }
    std::lock_guard lock(formMutex_);
    return *forms_.emplace(key, std::move(out)).first->second;
}

// Cells c0..c1 of a cached grid: adds every form that touches [lo, hi]; `build` makes a missing cell.
template <class Map, class Key, class Build>
static void gather(std::mutex& mutex, const Map& map, i64vec3 c0, i64vec3 c1, dvec3 lo, dvec3 hi, Key&& key, Build&& build, std::vector<const CaveForm*>& out) {
    if ((c1.x - c0.x) * (c1.z - c0.z) * (c1.y - c0.y) > 9000) return; // maps of whole regions: forms are below a pixel
    std::vector<i64vec3> missing;
    auto add = [&](const std::vector<CaveForm>& cell) {
        for (const CaveForm& f : cell)
            if (glm::all(glm::lessThanEqual(f.lo, hi)) && glm::all(glm::greaterThanEqual(f.hi, lo))) out.push_back(&f);
    };
    {
        std::lock_guard lock(mutex); // once for all cells: nearly always they are known
        for (i64 z = c0.z; z <= c1.z; ++z)
            for (i64 y = c0.y; y <= c1.y; ++y)
                for (i64 x = c0.x; x <= c1.x; ++x) {
                    if (auto it = map.find(key({x, y, z})); it != map.end()) add(*it->second);
                    else missing.push_back({x, y, z});
                }
    }
    for (const i64vec3& c : missing) add(build(c));
    // One order for every caller: formField melts forms together one after the other.
    std::sort(out.begin(), out.end(), [](const CaveForm* a, const CaveForm* b) { return a->seed < b->seed; });
}

// Placed forms and the links between them, without the net (which is laid out around them).
void WorldGenerator::placedForms(dvec3 lo, dvec3 hi, std::vector<const CaveForm*>& out) const {
    out.clear();
    if (formTypes_.empty()) return;
    // Forms reach half a cell beyond their own, links into the next one.
    gather(formMutex_, forms_, i64vec3(glm::floor(lo / formSize_)) - i64vec3(2), i64vec3(glm::floor(hi / formSize_)) + i64vec3(1), lo, hi, cellKey,
           [&](i64vec3 c) -> const std::vector<CaveForm>& { return cellForms(c); }, out);
    windowsNear(lo, hi, out);
    std::vector<const Wonder*> wonders;
    wondersNear(lo, hi, wonders);
    if (wonders.empty()) return;
    for (const Wonder* w : wonders) out.push_back(w->form);
    std::sort(out.begin(), out.end(), [](const CaveForm* a, const CaveForm* b) { return a->seed < b->seed; });
}

void WorldGenerator::formsNear(dvec3 lo, dvec3 hi, std::vector<const CaveForm*>& out) const {
    placedForms(lo, hi, out);
    if (netSize_.x <= 0.0) return;
    const dvec3 m(250.0, 120.0, 250.0); // passages swing beyond the line between their ends
    gather(formMutex_, net_, i64vec3(glm::floor((lo - m) / netSize_)) - i64vec3(1), i64vec3(glm::floor((hi + m) / netSize_)), lo, hi, netKey,
           [&](i64vec3 c) -> const std::vector<CaveForm>& { return netLinks(c); }, out);
}

const CaveForm* WorldGenerator::caveFormAt(dvec3 p) const {
    std::vector<const CaveForm*> near;
    formsNear(p, p, near);
    const CaveForm* best = nullptr;
    float air = 0.0f;
    for (const CaveForm* f : near)
        if (const float d = formField(&f, 1, p).x; d > air) air = d, best = f;
    return best;
}

} // namespace vox
