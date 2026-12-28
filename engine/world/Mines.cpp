// Mines (D-H15): layout, shape and fittings. See Mines.hpp. Part of WorldGenerator, data in assets/caves.json ("mines").
//
// Layout: the adit runs straight into the hill to the winch chamber. There the shaft goes down; every level has a station
// around it, stairs lead from one to the next (nobody needs a ladder). `along` is the direction of the ore vein: drifts
// follow it from the stations to both sides, stopes rise above them. A drift that meets a natural cave ends there, small
// gaps are bridged with planks. The layout is searched so that the parts that must be whole lie in sound rock.
// Lengths in voxels, positions relative to Mine::origin.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vox {
namespace {
using Part = Mine::Part;
using Prop = Mine::Prop;
using Use = Mine::Part::Use;
using PT = Mine::Part::Type;

constexpr float SHAFT = 13.0f;         // half width of the shaft
constexpr float STATION = 34.0f;       // half width of the chambers around it
constexpr float SETS = 13.0f;          // distance between the timber sets
constexpr float SHELL = 9.0f;          // rock that keeps water in
constexpr float ORE_REACH = 16.0f;     // the vein is worked out this far around the parts
constexpr double MINE_REACH = 2200.0;  // farthest part from the adit

vec2 side(vec2 u) { return {-u.y, u.x}; }
vec2 flat(vec3 p) { return {p.x, p.z}; }
vec3 at3(vec2 p, float y) { return {p.x, y, p.y}; }

struct Hit {
    float d = -1e6f;    // > 0 inside
    float beside = -1e6f; // the same without the floor
    float t = 0.0f, s = 0.0f, y = 0.0f; // along, across, above the floor
    float under = 0.0f; // below the ceiling
    float half = 0.0f;  // half width at this height
};

Hit hit(const Mine& m, const Part& q, vec3 p) {
    Hit h;
    const vec2 r = flat(p) - flat(q.a);
    h.t = glm::dot(r, q.u), h.s = glm::dot(r, side(q.u));
    const bool rough = q.use == Use::Rough;
    const float n = (rough ? 2.4f : 0.9f) * valueNoise3(p * (rough ? 0.11f : 0.23f), q.seed);
    switch (q.type) {
    case PT::Drift:
    case PT::Stairs: {
        float roof;
        if (q.type == PT::Stairs) { // treads of 3, risers of 2 voxels
            const float line = q.a.y - std::clamp(h.t, 0.0f, q.len) * (q.a.y - q.b.y) / q.len;
            h.y = p.y - (h.t < 0.0f ? q.a.y : std::max(q.b.y, q.a.y - 2.0f * std::floor(h.t / 3.0f) - 2.0f));
            roof = line + q.height;
        } else {
            const float floor = std::round(q.a.y + (q.b.y - q.a.y) * std::clamp(h.t / q.len, 0.0f, 1.0f));
            h.y = p.y - floor, roof = floor + q.height;
        }
        if (q.fall >= 0.0f) roof += 13.0f * std::exp(-(h.t - q.fall) * (h.t - q.fall) / 260.0f);
        h.half = q.half * (rough ? 1.0f : 1.03f - 0.1f * std::clamp(h.y / q.height, 0.0f, 1.0f));
        h.under = roof - p.y;
        const float endA = q.endA ? 1.5f * n : q.half, endB = q.endB ? 2.0f * n : q.half;
        h.beside = std::min({h.half + n - std::abs(h.s), h.under + n, h.t + endA, q.len + endB - h.t});
        break;
    }
    case PT::Room:
        h.y = p.y - q.a.y, h.under = q.height - h.y, h.half = q.half;
        h.beside = std::min({q.len - std::abs(h.t), q.half - std::abs(h.s), h.under}) + n;
        break;
    case PT::Shaft:
        h.y = p.y - q.a.y, h.under = q.height - h.y, h.half = q.half;
        h.beside = std::min(q.half - std::max(std::abs(h.t), std::abs(h.s)), h.under);
        break;
    case PT::Stope: {
        const vec2 v = flat(p) - flat(m.shaft);
        h.t = glm::dot(v, m.along), h.s = glm::dot(v, m.across) - m.vein(h.t, p.y);
        h.y = p.y - q.a.y;
        const float x = (2.0f * h.t - q.a.x - q.b.x) / (q.b.x - q.a.x);
        if (std::abs(x) >= 1.0f) break;
        const float top = q.height * (0.72f + 0.28f * valueNoise3(vec3(h.t * 0.035f, 0.5f, 0.5f), q.seed + 1)) * std::pow(1.0f - x * x, 0.35f);
        h.half = q.half * (1.0f + 0.3f * valueNoise3(p * 0.05f, q.seed + 2));
        h.under = top - h.y;
        h.beside = std::min({h.half + 1.3f * n - std::abs(h.s), h.under * 0.7f + n, 0.5f * (q.b.x - q.a.x) * (1.0f - std::abs(x))});
        break;
    }
    }
    h.d = std::min(h.beside, h.y);
    return h;
}

using Mats = MineMaterials;

bool box(vec3 q, vec3 lo, vec3 hi) { return glm::all(glm::greaterThanEqual(q, lo)) && glm::all(glm::lessThan(q, hi)); }
float line(vec3 q, vec3 a, vec3 b) {
    const vec3 d = b - a;
    return glm::length(q - a - d * std::clamp(glm::dot(q - a, d) / glm::dot(d, d), 0.0f, 1.0f));
}

// Tub on its wheels, on the rails (y = 2 on top of them), some of it loaded.
MaterialId tub(vec3 q, const Mats& m, MaterialId ore, float load) {
    for (const float z : {-4.5f, 4.5f})
        if (std::abs(q.x) > 3.4f && std::abs(q.x) < 4.6f && std::hypot(q.z - z, q.y - 3.8f) < 2.0f) return std::hypot(q.z - z, q.y - 3.8f) < 0.8f ? m.rustDark : m.rust;
    if (std::abs(q.x) < 5.0f && std::abs(q.z) < 7.6f && q.y >= 5.0f && q.y < 6.0f) return m.rustDark;
    const float wide = 5.2f + 0.12f * (q.y - 6.0f);
    if (q.y < 6.0f || q.y >= 14.0f + load || std::abs(q.x) > wide || std::abs(q.z) > 8.4f) return AIR;
    if (std::abs(q.x) > wide - 1.1f || std::abs(q.z) > 7.3f) {
        if (q.y >= 14.0f) return AIR;
        return std::abs(std::abs(q.z) - 4.5f) < 0.6f || q.y >= 13.0f ? m.rust : m.plank;
    }
    if (q.y < 7.0f) return m.plank;
    const float heap = 14.0f + load - 0.35f * std::hypot(q.x, 0.6f * q.z);
    return load > 0.0f && q.y < heap ? (hashToFloat(hash3(static_cast<i64>(std::floor(q.x)), static_cast<i64>(q.y), static_cast<i64>(std::floor(q.z)), 0x7AB)) < 0.45f ? ore : m.rock[1]) : AIR;
}

MaterialId prop(const Prop& p, vec3 world, const Mats& m, MaterialId ore) {
    const vec3 r = world - p.at;
    const vec2 v = side(p.u);
    const vec3 q(glm::dot(flat(r), v), r.y, glm::dot(flat(r), p.u));
    const float roll = hashToFloat(p.seed);
    auto grain = [&](float k) { return hashToFloat(hash3(static_cast<i64>(std::floor(q.x)), static_cast<i64>(std::floor(q.y)), static_cast<i64>(std::floor(q.z)), p.seed)) < k; };
    switch (p.type) {
    case Prop::Type::Tub: return tub(q, m, ore, roll < 0.55f ? 3.0f : 0.0f);
    case Prop::Type::TipTub: {
        const MaterialId t = tub(vec3(q.y - 5.5f, 8.0f - q.x, q.z), m, ore, 0.0f);
        if (t != AIR) return t;
        const float d = std::hypot(q.x + 11.0f, q.z); // its load beside it
        return q.y < 4.5f - 0.6f * d + (grain(0.4f) ? 1.0f : 0.0f) ? (grain(0.5f) ? ore : m.rock[1]) : AIR;
    }
    case Prop::Type::Winch: {
        for (const float z : {-17.0f, 17.0f}) {
            for (const float x : {-10.0f, 10.0f})
                if (line(q, vec3(x, 0, z), vec3(0.15f * x, 21, z)) < 1.25f) return m.timber;
            if (std::abs(q.z - z) < 1.1f && std::abs(q.x) < 11.5f && q.y < 1.5f) return m.timber;
        }
        const float d = std::hypot(q.x, q.y - 21.5f);
        if (std::abs(q.z) < 20.0f && d < 1.2f) return m.rustDark;
        if (std::abs(q.z) < 14.5f && d < 2.6f) return std::abs(q.z) < 6.0f ? m.rope : m.plank;
        if (std::abs(q.z) < 6.0f && d < 3.4f) return m.rope;
        if (std::abs(q.z) > 11.5f && std::abs(q.z) < 13.0f && d < 6.0f) return m.plank; // cheeks of the drum
        if (std::abs(std::abs(q.z) - 20.0f) < 0.8f && line(q, vec3(0, 21.5f, q.z), vec3(5, 15.5f, q.z)) < 0.9f) return m.rust; // cranks
        if (std::abs(q.z) >= 20.0f && std::abs(q.z) < 24.0f && std::hypot(q.x - 5.0f, q.y - 15.5f) < 0.9f) return m.timber;
        if (std::abs(q.x - 3.0f) < 0.55f && std::abs(q.z - 0.5f) < 0.55f && q.y < 21.0f && q.y > -p.size) return m.rope;
        return AIR;
    }
    case Prop::Type::Bucket: {
        const float d = std::hypot(q.x, q.z);
        if (q.y >= 0.0f && q.y < 7.0f && d < 3.8f) return q.y < 1.0f || d > 2.7f ? ((q.y >= 1.0f && q.y < 2.0f) || (q.y >= 5.0f && q.y < 6.0f) ? m.rust : m.plank) : (q.y < 5.0f && roll < 0.6f ? ore : AIR);
        return q.y >= 7.0f && q.y < 11.0f && std::abs(q.z) < 0.6f && std::abs(std::abs(q.x) - 3.2f * (1.0f - (q.y - 7.0f) / 4.0f)) < 0.7f ? m.rust : AIR;
    }
    case Prop::Type::Kegs:
        for (int i = 0; i < 6; ++i) {
            const u64 k = hashCombine(p.seed, i);
            const vec2 at(-9.0f + 6.0f * static_cast<float>(i % 4), i < 4 ? 0.0f : -5.6f);
            if (i > 1 && hashToFloat(k) < 0.25f) continue;
            const float d = std::hypot(q.x - at.x, q.z - at.y);
            if (q.y >= 0.0f && q.y < 7.0f && d < 2.3f + 0.4f * std::sin(q.y * 0.45f)) return (q.y >= 1.0f && q.y < 2.0f) || (q.y >= 5.0f && q.y < 6.0f) ? m.iron : m.plank;
        }
        return q.y < 1.0f && q.y >= 0.0f && std::hypot(q.x - 3.0f, q.z + 9.0f) < 2.5f && grain(0.6f) ? m.coal : AIR; // spilt powder
    case Prop::Type::Table:
        if (box(q, vec3(-8, 7, -4), vec3(8, 8, 4))) return m.plank;
        if (q.y >= 0.0f && q.y < 7.0f && std::abs(std::abs(q.x) - 6.5f) < 1.0f && std::abs(std::abs(q.z) - 2.5f) < 0.6f) return m.timber;
        if (box(q, vec3(-7, 4, -10), vec3(7, 5, -7)) || (q.y >= 0.0f && q.y < 4.0f && std::abs(std::abs(q.x) - 5.5f) < 0.6f && q.z >= -9.0f && q.z < -8.0f)) return m.plank;
        if (q.y >= 8.0f && q.y < 9.0f) { // plate, cup, a stub of a candle, papers
            if (std::hypot(q.x + 3.0f, q.z + 1.0f) < 1.6f) return m.clay;
            if (box(q, vec3(2, 8, -2), vec3(5, 9, 1))) return m.cloth;
        }
        if (q.y >= 8.0f && q.y < 10.0f && std::hypot(q.x - 0.5f, q.z - 1.5f) < 0.75f) return m.wax;
        return AIR;
    case Prop::Type::Bunk:
        if (std::abs(q.x) > 10.0f || std::abs(q.z) > 4.5f || q.y < 0.0f || q.y >= 20.0f) return AIR;
        if (std::abs(q.x) > 9.0f && std::abs(q.z) > 3.5f) return m.timber;
        for (const float y : {4.0f, 14.0f}) {
            if (q.y >= y && q.y < y + 1.0f) return m.plank;
            if (q.y >= y + 1.0f && q.y < y + 2.0f && std::abs(q.z) < 3.5f && q.x < (y > 5.0f && roll < 0.5f ? -4.0f : 8.0f)) return m.cloth;
        }
        return AIR;
    case Prop::Type::Shelf:
        if (std::abs(q.x) > 8.0f || q.z < -2.0f || q.z > 2.0f || q.y < 0.0f || q.y >= 17.0f) return AIR;
        if (std::abs(q.x) > 7.0f) return m.timber;
        if (std::fmod(q.y, 5.0f) < 1.0f) return m.plank;
        {
            const int cell = static_cast<int>(std::floor(q.x / 2.0f)), row = static_cast<int>(q.y / 5.0f);
            const u64 k = hash3(cell, row, 0, p.seed);
            if (std::abs(q.z) < 1.0f && std::fmod(q.y, 5.0f) < 1.5f + 2.5f * hashToFloat(hashCombine(k, 1)) && hashToFloat(k) < 0.45f) return hashToFloat(hashCombine(k, 2)) < 0.5f ? m.clay : m.rust;
        }
        return AIR;
    case Prop::Type::Saint: { // Saint Barbara in her niche; somebody still lights the candles
        if (box(q, vec3(-6, 0, -2), vec3(6, 6, 4))) return q.y >= 5.0f ? m.rock[2] : m.rock[0];
        const vec3 s(q.x, q.y - 6.0f, q.z - 1.0f);
        const float robe = 2.3f - 0.17f * s.y;
        if (s.y >= 0.0f && s.y < 8.0f && std::hypot(s.x, 1.2f * s.z) < robe) return m.statue;
        if (glm::length(s - vec3(0, 9.0f, 0)) < 1.5f) return m.statue;
        if (box(s, vec3(-3, 3, -2), vec3(-1, 8, 0))) return m.statue; // her tower
        for (int i = 0; i < 5; ++i) {
            const vec2 at(-5.0f + 2.5f * i, (i % 2 ? -1.0f : 0.0f) - 0.5f);
            if (std::abs(at.x) < 1.0f || std::hypot(q.x - at.x, q.z - at.y) > 0.75f) continue;
            const float tall = 1.0f + std::floor(2.0f * hashToFloat(hashCombine(p.seed, i)));
            if (q.y >= 6.0f && q.y < 6.0f + tall) return m.wax;
            if (q.y >= 6.0f + tall && q.y < 7.0f + tall && roll < 0.75f) return m.glow;
        }
        return AIR;
    }
    case Prop::Type::Rubble: {
        const float d = std::hypot(q.x, q.z) / p.size, h = p.size * 0.62f * (1.0f - d * d) + 2.2f * valueNoise3(world * 0.3f, p.seed);
        if (d > 1.15f || q.y < 0.0f || q.y > h) return AIR;
        const float n = valueNoise3(world * 0.35f, p.seed + 1);
        return n > 0.25f ? m.rock[2] : n < -0.25f ? m.rock[1] : hashToFloat(p.seed + 5) < 0.5f && grain(0.12f) ? ore : m.rock[0];
    }
    case Prop::Type::Ladder:
        if (std::abs(q.x) > 3.0f || q.z < 0.0f || q.z >= 1.0f || q.y < 0.0f || q.y >= p.size) return AIR;
        return std::abs(q.x) > 2.0f || std::fmod(q.y, 3.0f) < 1.0f ? (m.ladder != AIR ? m.ladder : m.timber) : AIR;
    }
    return AIR;
}

// Timber, rails, boards, fallen rock inside a part. AIR: nothing here.
MaterialId fittings(const Mine& mine, const Part& q, const Hit& h, vec3 p, float thickness, float decay, const Mats& m) {
    const float r = std::max(1.1f, 0.6f * thickness);
    auto stone = [&] {
        const float n = valueNoise3(p * 0.3f, q.seed + 7);
        return n > 0.25f ? m.rock[2] : n < -0.25f ? m.rock[1] : m.rock[0];
    };
    auto chance = [&](i64 a, i64 b, u64 k) { return hashToFloat(hash3(a, b, static_cast<i64>(k), q.seed)); };
    switch (q.type) {
    case PT::Drift:
    case PT::Stairs: {
        if (q.fall >= 0.0f) { // heap below the hole in the roof
            const float x = h.t - q.fall, heap = 10.0f * std::exp(-x * x / 330.0f) + 1.8f * valueNoise3(p * 0.28f, q.seed + 8) - 0.8f;
            if (h.y < heap) return stone();
        }
        const bool broken = q.fall >= 0.0f && std::abs(h.t - q.fall) < 12.0f;
        const i64 k = static_cast<i64>(std::floor(h.t / SETS + 0.5f));
        const float dt = h.t - SETS * static_cast<float>(k), at = SETS * static_cast<float>(k);
        if (q.timber && !broken && at > 3.0f && at < q.len - 3.0f && chance(k, 0, 1) > 0.1f * decay) {
            const bool cracked = chance(k, 0, 2) < 0.12f * decay;
            if (std::abs(dt) < r) {
                const i64 s = h.s > 0.0f;
                if (std::abs(std::abs(h.s) - (h.half - 1.1f)) < r && h.under > 2.0f && chance(k, s, 3) > 0.07f * decay) return m.timber;
                const float sag = cracked ? 2.5f * (1.0f - std::abs(h.s) / h.half) : 0.0f;
                if (h.under - sag < 2.2f && h.under - sag >= (cracked ? 0.0f : -1.0f)) return m.timber;
            }
        }
        if (q.timber && !broken && thickness < 2.0f) { // lagging: boards above the caps and behind the legs
            const i64 bay = static_cast<i64>(std::floor(h.t / SETS));
            const i64 row = static_cast<i64>(std::floor((h.s + 60.0f) / 3.0f));
            if (h.under < 1.0f && chance(bay, 0, 4) < 0.62f && chance(bay, row, 5) > 0.16f * decay && std::fmod(h.s + 60.0f, 3.0f) > 0.5f) return m.plank;
            const i64 board = static_cast<i64>(std::floor(h.y / 3.0f)) * 2 + (h.s > 0.0f);
            if (std::abs(h.s) > h.half - 1.0f && chance(bay, h.s > 0.0f, 6) < 0.35f && chance(bay, board, 7) > 0.22f * decay && std::fmod(h.y, 3.0f) > 0.6f) return m.plank;
        }
        if (q.rails && thickness < 3.0f) {
            if (h.y < 1.0f && std::fmod(h.t + 70.0f, 7.0f) < 2.0f && std::abs(h.s) < 6.0f && chance(static_cast<i64>(std::floor((h.t + 70.0f) / 7.0f)), 0, 9) > 0.1f * decay) return m.plank;
            if (h.y >= 1.0f && h.y < 2.0f && std::abs(std::abs(h.s) - 4.0f) < 0.55f && chance(static_cast<i64>(std::floor(h.t / 11.0f)), h.s > 0.0f, 10) > 0.09f * decay) return chance(static_cast<i64>(h.t), 0, 11) < 0.3f ? m.rustDark : m.rust;
        }
        if (h.y < 1.0f && q.type == PT::Drift && chance(static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.z)), 12) < (std::abs(h.s) > 6.0f ? 0.2f : 0.03f)) return stone();
        return AIR;
    }
    case PT::Room: {
        const float wall = std::min(q.len - std::abs(h.t), q.half - std::abs(h.s));
        if (q.use == Use::Office && wall < 1.3f && std::fmod(h.y, 4.0f) > 0.4f) return m.plank;
        if (q.use == Use::Shrine) return AIR;
        const float beam = std::fmod(h.t + q.len + 200.0f * 17.0f, 17.0f) - 8.5f + (q.len > 20.0f ? 0.0f : 2.0f);
        if (h.under < 2.4f && std::abs(beam) < r + 0.3f) return m.timber;
        if (std::abs(beam) < r + 0.2f && q.half - std::abs(h.s) < 3.2f && q.half - std::abs(h.s) > 1.0f) return m.timber;
        if (q.rails) { // railing around the shaft, open towards the ladder
            const float e = std::max(std::abs(h.t), std::abs(h.s));
            if (std::abs(e - SHAFT - 2.0f) < std::max(0.7f, 0.5f * thickness) && !(h.s < 0.0f && std::abs(h.t) < 6.5f)) {
                const float w = std::abs(h.t) > std::abs(h.s) ? h.s : h.t;
                const i64 bay = static_cast<i64>(std::floor((w + 15.0f) / 10.0f));
                const i64 edge = (std::abs(h.t) > std::abs(h.s) ? 0 : 2) + (h.t + h.s > 0.0f);
                if (std::fmod(w + 15.0f, 10.0f) < 1.4f && h.y < 11.0f) return m.timber;
                if (((h.y >= 9.0f && h.y < 10.2f) || (h.y >= 4.0f && h.y < 5.0f)) && chance(bay, edge * 2 + (h.y > 7.0f), 13) > 0.2f * decay) return m.plank;
            }
        }
        return AIR;
    }
    case PT::Shaft: {
        const float in = q.half - std::max(std::abs(h.t), std::abs(h.s));
        if (in < 2.0f && std::fmod(h.y, 12.0f) < 2.0f) return m.timber;
        const i64 board = static_cast<i64>(std::floor((std::abs(h.t) > std::abs(h.s) ? h.s : h.t) / 3.0f));
        if (in < 1.0f && chance(board, static_cast<i64>(h.y / 12.0f) * 4 + (h.t > h.s) * 2 + (h.t > -h.s), 14) > 0.2f * decay) return m.plank;
        return AIR;
    }
    case PT::Stope: {
        // Stulls: props wedged between the walls, some with boards on them.
        if (h.y < 24.0f) return AIR;
        const i64 row = static_cast<i64>(std::floor(h.y / 21.0f)), col = static_cast<i64>(std::floor(h.t / 18.0f));
        const float x = 18.0f * (static_cast<float>(col) + 0.25f + 0.5f * chance(col, row, 15)), y = 21.0f * static_cast<float>(row) + 4.0f + 10.0f * chance(col, row, 16);
        if (chance(col, row, 17) < 0.72f && std::hypot(h.t - x, h.y - y - 0.12f * h.s) < r + 0.35f) return m.timber;
        const float deck = 21.0f * static_cast<float>(row) + 15.0f;
        if (chance(col, row, 18) < 0.3f && h.y >= deck && h.y < deck + 1.0f && chance(col * 6 + static_cast<i64>(std::floor((h.t - 18.0f * col) / 3.0f)), row, 19) > 0.25f) return m.plank;
        return AIR;
    }
    }
    (void)mine;
    return AIR;
}
} // namespace

float Mine::vein(float e, float y) const {
    auto wave = [&](float x) { return 20.0f * valueNoise3(vec3(x * 0.009f, 0.4f, 0.6f), seed + 1) + 4.0f * valueNoise3(vec3(x * 0.035f, 0.2f, 0.8f), seed + 2); };
    return wave(e) - wave(0.0f) + dip * (y - shaft.y) + 1.6f * valueNoise3(vec3(e * 0.06f, y * 0.06f, 0.3f), seed + 3);
}

// ------------------------------------------------------------------------------------------
// Loading
// ------------------------------------------------------------------------------------------

void WorldGenerator::loadMines(const nlohmann::json& j) {
    const std::string kind = j.at("poi").get<std::string>();
    for (size_t t = 0; t < poiDefs_.size(); ++t)
        if (poiDefs_[t].kind == kind) minePoi_ = static_cast<int>(t);
    if (minePoi_ < 0) throw std::runtime_error("caves.json mines: unknown place " + kind);
    mines_.chance = j.value("chance", 1.0f);
    const float v = 1.0f / voxelSize_;
    auto range = [&](const char* key, vec2 f) { return j.contains(key) ? vec2(j[key][0].get<float>(), j[key][1].get<float>()) : f; };
    mines_.adit = range("adit", vec2(35, 95)) * v, mines_.drop = range("drop", vec2(13, 19)) * v;
    mines_.drift = range("drift", vec2(25, 80)) * v;
    const vec2 n = range("levels", vec2(2, 4));
    mines_.levels = ivec2(n);
    if (j.contains("states")) {
        const char* names[3] = {"abandoned", "collapsed", "flooded"};
        for (int i = 0; i < 3; ++i) mines_.states[i] = j["states"].value(names[i], 1.0f);
    }
    for (const auto& e : j.at("ores")) {
        MineOre o;
        o.name = e.at("name").get<std::string>(), o.label = e.value("label", o.name);
        o.ore = mats_.id(e.at("ore").get<std::string>()), o.rich = mats_.id(e.at("rich").get<std::string>()), o.gangue = mats_.id(e.at("gangue").get<std::string>());
        o.weight = e.value("weight", 1.0f), o.specks = e.value("specks", 0.2f);
        for (const auto& r : e.value("rocks", nlohmann::json::array())) o.rocks.push_back(r.get<std::string>());
        mines_.ores.push_back(std::move(o));
    }
    if (mines_.ores.empty()) throw std::runtime_error("caves.json mines: no ores");
    auto id = [&](const char* n) { return mats_.id(n); };
    mines_.materials = {id("timber_dark"), id("planks_old"), id("iron_rust"), id("iron_rust_dark"), id("iron_dark"), id("thatch"), id("cloth_faded"), id("charcoal"), id("dirt_loose"),
                        id("gravel"), id("lantern_glow"), id("pottery"), id("water"), mats_.find("ladder"), id("statue_stone"), id("plaster_cream"), {}}; // ladder: once it can be climbed (D-P9)
    for (const char* id : {"cave_tools", "cave_lantern", "cave_supplies", "cave_belongings", "cave_sitting"}) {
        const int s = structures_.index(id);
        if (s < 0) throw std::runtime_error(std::string("caves.json mines: missing structure ") + id);
        mines_.structures.push_back(s);
    }
}

// ------------------------------------------------------------------------------------------
// Layout
// ------------------------------------------------------------------------------------------

Mine WorldGenerator::buildMine(i64 cellX, i64 cellZ) const {
    Mine m;
    const Poi& place = poi(minePoi_, cellX, cellZ);
    if (!place.valid || place.members.empty()) return m;
    const Placement& adit = place.members.front();
    Rng rng(hash3(adit.anchor.x, adit.anchor.y, adit.anchor.z, static_cast<u64>(seed_) ^ 0x314Eull));
    if (rng.uniform() >= mines_.chance) return m;
    if (!chasms_.sites().empty() && chasms_.rimDistance(static_cast<double>(adit.anchor.x), static_cast<double>(adit.anchor.z)) < 5000.0f) return m;
    m.origin = dvec3(adit.anchor) + dvec3(0.5, 0.0, 0.5);
    m.seed = rng.next() >> 8;
    const vec2 in = std::array<vec2, 4>{vec2(0, 1), vec2(-1, 0), vec2(0, -1), vec2(1, 0)}[adit.rotation & 3]; // the model's back (+z)

    // What is at these points: 0 rock, 1 air, 2 liquid, 3 above the ground. `cover`: rock above each of them (voxels).
    std::vector<double> xs, ys, zs;
    std::vector<float> ground, cover;
    std::vector<BiomeId> top;
    std::vector<u8> got;
    std::vector<CaveSample> raw;
    auto ask = [&](const std::vector<vec3>& pts) {
        xs.clear(), ys.clear(), zs.clear(), ground.clear(), top.clear(), cover.clear(), got.clear();
        vec2 last(1e9f);
        Composed c;
        for (const vec3& p : pts) {
            const dvec3 w = m.origin + dvec3(p);
            if (flat(p) != last) last = flat(p), c = compose(sampleRaw(w.x, w.z), w.x, w.z, false);
            xs.push_back(w.x), ys.push_back(w.y), zs.push_back(w.z), ground.push_back(c.rawHeight), top.push_back(static_cast<BiomeId>(c.biome));
            const bool wet = std::max(c.water, seaLevel_) > c.rawHeight;
            cover.push_back(c.rawHeight - static_cast<float>(w.y) - (wet ? 90.0f : 0.0f));
        }
        raw.resize(pts.size());
        sampleRockCaves(static_cast<int>(pts.size()), xs.data(), ys.data(), zs.data(), ground.data(), top.data(), raw.data());
        for (const CaveSample& s : raw) got.push_back(s.state == CaveSample::ROCK ? 0 : s.state == CaveSample::AIR ? 1 : s.state == CaveSample::LIQUID ? 2 : 3);
    };

    // State and size.
    float total = mines_.states[0] + mines_.states[1] + mines_.states[2], roll = rng.uniform() * total;
    m.state = roll < mines_.states[0] ? Mine::State::Abandoned : roll < mines_.states[0] + mines_.states[1] ? Mine::State::Collapsed : Mine::State::Flooded;
    const int levels = rng.rangeInt(mines_.levels.x, mines_.levels.y);
    std::vector<float> drop;
    for (int i = 1; i < levels; ++i) drop.push_back(2.0f * std::round(0.5f * rng.range(mines_.drop.x, mines_.drop.y)));

    // Search: length of the adit, how far it dips to get below the hill, direction of the vein. Sound rock wins.
    struct Plan {
        float length = 0.0f, dip = 0.0f, turn = 0.0f, bad = 1e9f;
    } best;
    std::vector<vec3> pts;
    const float start = 100.0f, ramp = 0.4f; // the model's own gallery ends at 92
    // Collapsed: the narrow way around the fall takes the side with more rock above it; without enough of it nobody dug one.
    float detour = 1.0f;
    const auto wayAround = [&](float s) { return std::array<vec2, 4>{in * 67.0f, in * 72.0f + side(in) * (s * 20.0f), in * 116.0f + side(in) * (s * 21.0f), in * 127.0f}; };
    if (m.state == Mine::State::Collapsed) {
        float most = 0.0f;
        for (const float s : {-1.0f, 1.0f}) {
            const auto way = wayAround(s);
            pts.clear();
            for (size_t i = 1; i + 1 < way.size(); ++i)
                for (float t = 0.0f; t <= 1.0f; t += 0.2f)
                    for (const float off : {-7.0f, 7.0f}) pts.push_back(at3(glm::mix(way[i], way[i + 1], t) + side(in) * off, 22.0f));
            ask(pts);
            float least = 1e9f;
            for (size_t k = 0; k < pts.size(); ++k) least = std::min(least, got[k] ? 0.0f : cover[k]);
            if (least > most) most = least, detour = s;
        }
        if (most < 12.0f) m.state = Mine::State::Abandoned;
    }
    constexpr int TRIES = 40;
    for (int i = 0; i < TRIES && best.bad > 0.02f; ++i) {
        Plan t;
        t.dip = std::array<float, 5>{0.0f, 0.0f, 40.0f, 80.0f, 130.0f}[i * 5 / TRIES];
        if (t.dip > 0.0f && best.bad < 0.12f) break;
        t.length = std::max(rng.range(mines_.adit.x, mines_.adit.y), start + 60.0f + t.dip / ramp + STATION);
        t.turn = rng.range(-0.55f, 0.55f);
        const float from = m.state == Mine::State::Collapsed ? 132.0f : start;
        pts.clear();
        for (float z = start; z < t.length; z += 8.0f) pts.push_back(at3(in * z, 24.0f - std::clamp((z - from) * ramp, 0.0f, t.dip)));
        const size_t way = pts.size();
        const vec2 s = in * t.length, c(in.x * std::cos(t.turn) - in.y * std::sin(t.turn), in.x * std::sin(t.turn) + in.y * std::cos(t.turn)), e = side(c);
        float y = -t.dip;
        for (int l = 0; l < levels; ++l) {
            for (const vec2 q : {vec2(0, 0), vec2(-1, -1), vec2(1, -1), vec2(-1, 1), vec2(1, 1)})
                for (const float h : {4.0f, l ? 34.0f : 48.0f}) pts.push_back(at3(s + (e * q.x + c * q.y) * STATION, y + h));
            if (l + 1 == levels) break;
            const float d = drop[static_cast<size_t>(l)], dir = l % 2 ? -1.0f : 1.0f;
            for (float x = 0.0f; x <= 1.5f * d; x += 10.0f) {
                pts.push_back(at3(s - e * 16.0f + c * dir * (STATION + x), y - x / 1.5f + 10.0f));
                pts.push_back(at3(s + e * 16.0f + c * dir * (STATION + x), y - d + 10.0f));
            }
            for (float x = 0.0f; x < d; x += 10.0f) pts.push_back(at3(s, y - x));
            y -= d;
        }
        ask(pts);
        float open = 0.0f;
        bool fits = true;
        for (size_t k = 0; k < pts.size() && fits; ++k) {
            fits = got[k] != 3 && got[k] != 2 && cover[k] > (k < way ? 7.0f : 22.0f);
            open += got[k] == 1;
        }
        if (!fits) continue;
        t.bad = open / static_cast<float>(pts.size());
        if (t.bad < best.bad) best = t;
    }
    if (best.bad > 0.3f) return m; // no room in this hill: the old adit stays a dead end

    const vec2 centre = in * best.length;
    m.across = vec2(in.x * std::cos(best.turn) - in.y * std::sin(best.turn), in.x * std::sin(best.turn) + in.y * std::cos(best.turn));
    m.along = side(m.across);
    m.shaft = at3(centre, -best.dip);
    m.dip = rng.range(-0.14f, 0.14f), m.thick = rng.range(2.4f, 5.0f);
    m.rock = rockMap_ ? rockTypeAt(m.origin.x, m.origin.z) : -1;
    {
        const std::string rock = m.rock >= 0 ? rockMap_->type(m.rock).name : std::string();
        auto weight = [&](const MineOre& o) { return o.rocks.empty() || std::find(o.rocks.begin(), o.rocks.end(), rock) != o.rocks.end() ? o.weight : 0.0f; };
        float sum = 0.0f;
        for (const MineOre& o : mines_.ores) sum += weight(o);
        float r = rng.uniform() * sum;
        for (size_t i = 0; i < mines_.ores.size(); ++i) {
            const float w = weight(mines_.ores[i]);
            if (w <= 0.0f) continue;
            m.ore = static_cast<int>(i);
            if (r < w) break;
            r -= w;
        }
    }
    std::vector<float> floor = {-best.dip};
    for (const float d : drop) floor.push_back(floor.back() - d);
    // Flooded: the lowest level up to the knees, or drowned altogether with the water standing in the stairs.
    if (m.state == Mine::State::Flooded) m.water = floor.back() + (rng.chance(0.4f) ? 9.0f : rng.range(0.45f, 0.8f) * drop.back());

    auto world = [&](float e, float c, float y) { return at3(centre + m.along * e + m.across * c, y); };
    auto add = [&](PT type, Use use, vec3 a, vec3 b, float half, float height) -> Part& {
        Part p;
        p.type = type, p.use = use, p.a = a, p.b = b, p.half = half, p.height = height;
        const vec2 d = flat(b) - flat(a);
        p.len = glm::length(d);
        if (p.len > 0.01f) p.u = d / p.len;
        p.seed = rng.next() >> 8;
        m.parts.push_back(p);
        return m.parts.back();
    };
    auto drift = [&](vec3 a, vec3 b, Use use = Use::Plain, float half = 9.5f, float height = 23.0f) -> Part& {
        Part& p = add(PT::Drift, use, a, b, half, height);
        p.timber = use != Use::Rough;
        return p;
    };
    auto room = [&](Use use, vec3 at, vec2 u, float len, float half, float height) -> Part& {
        Part& p = add(PT::Room, use, at, at, half, height);
        p.len = len, p.u = u, p.timber = true;
        return p;
    };
    auto put = [&](Prop::Type type, vec3 at, vec2 u, float size = 0.0f) { m.props.push_back({type, at, u, size, rng.next() >> 8, vec3(0.0f), vec3(0.0f)}); };
    auto spot = [&](const std::string& label, vec3 at, vec2 look) { m.spots.push_back({label, at, look}); };
    enum { TOOLS, LANTERN, SUPPLIES, BELONGINGS, SITTING };
    auto item = [&](int which, vec3 at, vec2 front) {
        Mine::Item i;
        i.structure = mines_.structures[static_cast<size_t>(which)];
        i.variant = static_cast<int>(rng.next() % structures_.get(i.structure).variants.size());
        float most = -1e9f;
        const vec2 dirs[4] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}}; // the front (-z) after each turn
        for (int r = 0; r < 4; ++r)
            if (const float d = glm::dot(dirs[r], front); d > most) most = d, i.rotation = r;
        i.anchor = i64vec3(glm::floor(m.origin + dvec3(at) + dvec3(0.0, 0.01, 0.0)));
        m.items.push_back(i);
    };

    // The adit. Collapsed: the fall just behind the entrance stays, a narrow way was dug around it.
    const bool collapsed = m.state == Mine::State::Collapsed;
    const float open = collapsed ? 112.0f : 70.0f, bend = collapsed ? 132.0f : start;
    const vec2 right = side(in);
    vec3 at = at3(in * open, 0.0f);
    {
        Part& p = drift(at, at3(in * bend, 0.0f), Use::Adit);
        p.rails = true, p.endA = true, p.walled = true, at = p.b;
        if (collapsed) {
            const auto way = wayAround(detour);
            for (int i = 0; i < 3; ++i) drift(at3(way[i], 0.0f), at3(way[i + 1], 0.0f), Use::Rough, 6.0f, 20.0f).walled = true;
            put(Prop::Type::Rubble, at3(in * 109.0f, 0.0f), in, 11.0f); // ends before the way around joins
            spot("Umgehungsstollen", at3(glm::mix(way[1], way[2], 0.9f), 0.0f), glm::normalize(way[1] - way[2]));
        }
    }
    if (best.dip > 0.0f) {
        Part& p = drift(at, at3(in * (bend + best.dip / ramp), -best.dip), Use::Adit);
        p.rails = true, p.walled = true, at = p.b;
    }
    {
        Part& p = drift(at, at3(in * (best.length - STATION + 4.0f), -best.dip), Use::Adit);
        p.rails = true, p.walled = true;
        if (p.len > 120.0f && rng.chance(collapsed ? 0.9f : 0.4f)) p.fall = rng.range(50.0f, p.len - 50.0f);
        spot("Hauptstollen", p.a + at3(in * 20.0f, 0.0f), in);
        // A siding where a tub can pass, and the miners' saint in her niche.
        const float free = p.fall >= 0.0f ? p.fall : 1e9f;
        const vec3 a = p.a;
        const float len = p.len;
        for (int i = 0; i < 2; ++i) {
            const float t = rng.range(35.0f, std::max(36.0f, len - 40.0f)), s = i ? -1.0f : 1.0f;
            if (std::abs(t - free) < 45.0f || len < 90.0f) continue;
            const vec3 c = a + at3(in * t, 0.0f);
            if (i == 0) {
                room(Use::Siding, c + at3(right * (s * 9.0f), 0.0f), in, 26.0f, 15.0f, 25.0f);
                put(rng.chance(0.3f) ? Prop::Type::TipTub : Prop::Type::Tub, c + at3(right * (s * 14.5f), 0.0f), in);
            } else {
                room(Use::Shrine, c + at3(right * (s * 14.0f), 0.0f), in, 8.0f, 9.0f, 21.0f);
                put(Prop::Type::Saint, c + at3(right * (s * 18.0f), 0.0f), right * s);
                spot("Barbaranische", c, right * s);
            }
        }
    }

    // Shaft and stations.
    {
        Part& p = add(PT::Shaft, Use::Plain, at3(centre, floor.back()), at3(centre, floor.back()), SHAFT, floor.front() - floor.back() + 1.0f);
        p.u = m.along;
    }
    const float hang = rng.range(0.3f, 0.8f) * (floor.front() - floor.back());
    for (int l = 0; l < levels; ++l) {
        const float y = floor[static_cast<size_t>(l)];
        Part& p = room(l ? Use::Station : Use::Winch, at3(centre, y), m.along, STATION, STATION, l ? 31.0f : 44.0f);
        p.rails = l + 1 < levels;
        spot(l ? (l + 1 == levels ? "Füllort der tiefsten Sohle" : "Füllort") : "Haspelkammer", world(-26.0f, -26.0f, y), glm::normalize(m.along + m.across));
    }
    put(Prop::Type::Winch, at3(centre, floor.front()), m.along, hang);
    put(Prop::Type::Bucket, at3(centre - side(m.along) * -3.0f, floor.front() - hang - 10.0f), m.along);
    put(Prop::Type::Ladder, world(0.0f, 0.0f, floor.back()) - at3(side(m.along) * (SHAFT - 2.0f), 0.0f), side(m.along), floor.front() - floor.back() + 10.0f);

    // Stairs: down from one station, back below them to the next.
    for (int l = 0; l + 1 < levels; ++l) {
        const float y0 = floor[static_cast<size_t>(l)], y1 = floor[static_cast<size_t>(l) + 1], dir = l % 2 ? -1.0f : 1.0f;
        const float c0 = STATION + 8.0f, c1 = c0 + 1.5f * (y0 - y1);
        drift(world(-16.0f, dir * (STATION - 6.0f), y0), world(-16.0f, dir * c0, y0), Use::Plain, 8.0f).timber = false;
        Part& s = add(PT::Stairs, Use::Plain, world(-16.0f, dir * c0, y0), world(-16.0f, dir * c1, y1), 8.0f, 25.0f);
        s.timber = true;
        spot("Treppengang", s.a, s.u);
        drift(world(-16.0f, dir * c1, y1), world(-16.0f, dir * (c1 + 14.0f), y1), Use::Plain, 8.0f).timber = false;
        drift(world(-16.0f, dir * (c1 + 14.0f), y1), world(16.0f, dir * (c1 + 14.0f), y1), Use::Plain, 8.0f).timber = false;
        drift(world(16.0f, dir * (c1 + 14.0f), y1), world(16.0f, dir * (STATION - 6.0f), y1), Use::Plain, 8.0f);
    }

    // How far a drift gets: on into a cave (`through`), or up to a face where water, daylight or a flooded cave is ahead.
    auto dig = [&](vec3 a, vec3 b, bool& stop, bool& through) {
        const float len = glm::length(b - a);
        const int n = std::max(static_cast<int>(len / 4.0f), 1);
        pts.clear();
        for (int i = 0; i <= n + 7; ++i)
            for (const float h : {3.0f, 11.0f, 21.0f}) pts.push_back(a + (b - a) * (4.0f * static_cast<float>(i) / len) + vec3(0, h, 0));
        ask(pts);
        const bool wet = a.y < m.water + 6.0f;
        int run = 0;
        for (int i = 0; i <= n + 7; ++i) {
            const auto* g = &got[static_cast<size_t>(i) * 3];
            const bool bad = g[0] > 1 || g[1] > 1 || g[2] > 1 || cover[static_cast<size_t>(i) * 3 + 2] < 20.0f, air = g[0] == 1 || g[1] == 1 || g[2] == 1;
            run = air ? run + 1 : 0;
            if (bad || (wet && air)) {
                stop = true;
                return 4.0f * static_cast<float>(i) - 32.0f;
            }
            if (run >= 11) {
                stop = through = true;
                return 4.0f * static_cast<float>(i - run + 1) + 10.0f;
            }
        }
        return len;
    };
    auto clear = [&](vec3 at, float r, size_t except) { // no other part within r
        for (size_t i = 0; i < m.parts.size(); ++i)
            if (i != except && hit(m, m.parts[i], at + vec3(0, 10, 0)).d > -r) return false;
        return true;
    };
    struct End {
        vec3 at;
        vec2 u;
        size_t part;
    };
    std::vector<End> faces;
    std::vector<Use> rooms = {Use::Office, Use::Powder};
    for (int l = 0; l < levels; ++l) {
        const float y = floor[static_cast<size_t>(l)];
        const float ceiling = l ? floor[static_cast<size_t>(l) - 1] - 26.0f - y : 90.0f; // room for a stope
        for (const float dir : {-1.0f, 1.0f}) {
            const float reach = rng.range(mines_.drift.x, mines_.drift.y);
            float e = STATION - 4.0f;
            vec3 from = world(dir * e, 0.0f, y);
            bool stop = false, through = false;
            while (!stop && e < reach) {
                const float next = e + rng.range(95.0f, 190.0f);
                vec3 to = world(dir * next, m.vein(dir * next, y + 10.0f), y);
                const float full = glm::length(to - from), len = dig(from, to, stop, through);
                if (len < 24.0f) {
                    if (!m.parts.empty() && m.parts.back().type == PT::Drift && e > STATION) m.parts.back().endB = !through;
                    break;
                }
                to = from + (to - from) * (len / full);
                Part& p = drift(from, to);
                p.rails = true;
                const size_t host = m.parts.size() - 1;
                const vec2 u = p.u;
                if (!through && len > 90.0f && rng.chance(collapsed ? 0.5f : 0.15f)) p.fall = rng.range(35.0f, len - 35.0f);
                const float fall = p.fall;
                // A stope above it.
                const float e0 = e + 22.0f, e1 = e + (next - e) * len / full - 6.0f;
                if (fall < 0.0f && e1 - e0 > 60.0f && ceiling > 60.0f && rng.chance(0.62f)) {
                    Part s;
                    s.type = PT::Stope, s.half = rng.range(6.5f, 10.0f), s.height = rng.range(0.55f, 1.0f) * std::min(ceiling, 170.0f), s.seed = rng.next() >> 8;
                    s.a = vec3(std::min(dir * e0, dir * e1), y, 0.0f), s.b = vec3(std::max(dir * e0, dir * e1), y, 0.0f);
                    // It must not break into a cave or the open.
                    pts.clear();
                    for (float x = s.a.x; x <= s.b.x; x += 14.0f)
                        for (float h = 26.0f; h <= s.height + 14.0f; h += 14.0f) pts.push_back(world(x, m.vein(x, y + h), y + h));
                    ask(pts);
                    int holes = 0;
                    bool ok = true;
                    for (size_t k = 0; k < pts.size(); ++k) holes += got[k] == 1, ok = ok && got[k] < 2 && cover[k] > 25.0f;
                    if (ok && (s.a.y > m.water + 6.0f || holes == 0) && holes * 8 < static_cast<int>(pts.size())) {
                        m.parts.push_back(s);
                        const float mid = 0.5f * (s.a.x + s.b.x) - dir * 25.0f;
                        spot("Abbau", world(mid, m.vein(mid, y + 10.0f), y), u);
                    }
                }
                // Side works: a room, or a trial drift across the vein.
                if (len > 70.0f) {
                    const float t = rng.range(30.0f, len - 30.0f), s = rng.chance(0.5f) ? 1.0f : -1.0f;
                    const vec3 door = from + at3(u * t, 0.0f);
                    const vec2 out = side(u) * s;
                    if (fall < 0.0f || std::abs(fall - t) > 30.0f) {
                        const bool dry = y > m.water + 2.0f;
                        if (!rooms.empty() && dry && rng.chance(0.7f)) {
                            const Use use = rooms.front();
                            const float half = use == Use::Office ? 17.0f : 12.0f, deep = use == Use::Office ? 21.0f : 13.0f;
                            const vec3 c = door + at3(out * (30.0f + half), 0.0f);
                            pts.clear();
                            bool ok = true;
                            for (const vec2 q : {vec2(0, 0), vec2(-1, -1), vec2(1, -1), vec2(-1, 1), vec2(1, 1)})
                                for (const float h : {-4.0f, 28.0f}) pts.push_back(c + at3(u * (q.x * (deep + 4.0f)) + out * (q.y * (half + 4.0f)), h));
                            ask(pts);
                            for (size_t k = 0; k < pts.size(); ++k) ok = ok && got[k] == 0 && cover[k] > 15.0f && clear(pts[k] - vec3(0, 10, 0), 5.0f, host);
                            if (ok) {
                                rooms.erase(rooms.begin());
                                drift(door, door + at3(out * 34.0f, 0.0f), Use::Plain, 6.5f, 21.0f);
                                room(use, c, u, deep, half, 24.0f);
                                if (use == Use::Office) {
                                    put(Prop::Type::Table, c + at3(u * 5.0f + out * 3.0f, 0.0f), out);
                                    put(Prop::Type::Bunk, c + at3(u * -9.0f + out * 11.5f, 0.0f), out);
                                    put(Prop::Type::Shelf, c + at3(u * 17.0f + out * 1.0f, 0.0f), u);
                                    item(LANTERN, c + at3(u * 14.0f - out * 12.0f, 0.0f), -u);
                                    item(BELONGINGS, c + at3(u * -13.0f - out * 10.0f, 0.0f), u);
                                    spot("Steigerstube", c - at3(out * 13.0f, 0.0f), out);
                                } else {
                                    put(Prop::Type::Kegs, c + at3(out * 7.5f, 0.0f), out);
                                    spot("Pulverkammer", c - at3(out * 9.0f, 0.0f), out);
                                }
                            }
                        } else {
                            vec3 to2 = door + at3(out * rng.range(60.0f, 170.0f), 0.0f);
                            bool halt = false, open2 = false;
                            const float whole = glm::length(to2 - door), l2 = dig(door, to2, halt, open2);
                            bool ok = l2 > 40.0f;
                            for (float x = 26.0f; ok && x < l2 + 16.0f; x += 12.0f) ok = clear(door + at3(out * x, 0.0f), 12.0f, host);
                            if (ok) {
                                to2 = door + (to2 - door) * (l2 / whole);
                                Part& x = drift(door, to2, Use::Plain, 8.0f, 21.0f);
                                x.endB = !open2;
                                if (open2) ++m.breakthroughs, m.doors.push_back(to2), spot("Durchschlag", to2 - at3(out * 25.0f, 0.0f), out);
                                else faces.push_back({to2, out, m.parts.size() - 1});
                            }
                        }
                    }
                }
                if (through) ++m.breakthroughs, m.doors.push_back(to), spot("Durchschlag", to - at3(u * 25.0f, 0.0f), u);
                else if (stop || next >= reach) {
                    m.parts[host].endB = true, stop = true;
                    faces.push_back({to, u, host});
                }
                from = to, e = next;
            }
        }
    }
    // At the faces: tools, a tub, what was broken out last.
    bool rest = rng.chance(0.4f);
    for (const End& f : faces) {
        const vec2 v = side(f.u);
        const bool dry = f.at.y > m.water;
        put(Prop::Type::Rubble, f.at - at3(f.u * 2.0f - v * 5.0f, 0.0f), f.u, rng.range(6.0f, 9.0f));
        if (m.parts[f.part].rails && m.parts[f.part].len > 45.0f) put(Prop::Type::Tub, f.at - at3(f.u * 19.0f + v * 4.0f, 0.0f), f.u); // off the rails, room to pass
        if (dry) item(TOOLS, f.at - at3(f.u * 6.0f + v * 5.0f, 0.0f), -f.u);
        if (dry && rest && !m.parts[f.part].rails) item(SITTING, f.at - at3(f.u * 3.0f + v * 1.0f, 0.0f), -f.u), rest = false;
        spot("Ortsbrust", f.at - at3(f.u * (m.parts[f.part].rails ? 45.0f : 25.0f), 0.0f), f.u);
    }
    // Every mine meets the caves somewhere: if no drift did, one trial drift was driven on towards the nearest one.
    if (m.breakthroughs == 0 && netSize_.x > 0.0) {
        float nearest = 1e9f;
        vec3 goal(0.0f);
        End from{};
        for (const End& f : faces) {
            if (f.at.y < m.water + 6.0f) continue;
            const i64vec3 c(glm::floor((m.origin + dvec3(f.at)) / netSize_));
            for (i64 z = -1; z <= 1; ++z)
                for (i64 y = -1; y <= 1; ++y)
                    for (i64 x = -1; x <= 1; ++x) {
                        const dvec3 n = netNode(c + i64vec3(x, y, z));
                        if (std::isnan(n.y)) continue;
                        const vec3 g(n - m.origin);
                        const float d = glm::length(flat(g) - flat(f.at));
                        if (d < 60.0f || std::abs(g.y - f.at.y) > 0.45f * d || glm::dot(flat(g) - flat(f.at), f.u) < 0.25f * d || d > nearest || g.y < m.water + 6.0f) continue;
                        bool ok = true;
                        for (float t = 30.0f; ok && t < d; t += 20.0f) ok = clear(glm::mix(f.at, g, t / d), 14.0f, f.part);
                        if (ok) nearest = d, goal = g, from = f;
                    }
        }
        if (nearest < 1e8f) {
            m.parts[from.part].endB = false;
            bool halt = false, open2 = false;
            const float len = glm::length(goal - from.at), got2 = dig(from.at, goal, halt, open2);
            drift(from.at, glm::mix(from.at, goal, halt && open2 ? got2 / len : 1.0f), Use::Rough, 8.5f, 22.0f);
            std::erase_if(m.items, [&](const Mine::Item& i) { return glm::length(vec3(dvec3(i.anchor) - m.origin) - from.at) < 14.0f; });
            std::erase_if(m.props, [&](const Prop& p) { return (p.type == Prop::Type::Rubble || p.type == Prop::Type::Tub) && glm::length(p.at - from.at) < 25.0f; });
            ++m.breakthroughs, m.doors.push_back(m.parts.back().b);
            spot("Durchschlag", glm::mix(from.at, goal, 0.6f), glm::normalize(flat(goal) - flat(from.at)));
        }
    }

    // Tubs, supplies and lanterns of the stations: only in corners that no way leads through.
    for (int l = 0; l < levels; ++l) {
        const float y = floor[static_cast<size_t>(l)];
        int what = rng.chance(0.75f) ? 0 : 1;
        for (const vec2 corner : {vec2(24, 22), vec2(24, -22), vec2(-24, 22), vec2(-24, -22)}) {
            const vec3 c = world(corner.x, l % 2 ? -corner.y : corner.y, y);
            bool free = true;
            for (const Part& p : m.parts) free = free && ((p.type != PT::Drift && p.type != PT::Stairs) || hit(m, p, c + vec3(0, 10, 0)).d < -10.0f);
            if (!free) continue;
            if (what == 0) put(rng.chance(0.25f) ? Prop::Type::TipTub : Prop::Type::Tub, c, m.across);
            else if (what == 1) item(LANTERN, c, m.along * (corner.x > 0.0f ? -1.0f : 1.0f));
            else if (what == 2) item(SUPPLIES, c, m.along * (corner.x > 0.0f ? -1.0f : 1.0f));
            ++what;
        }
    }

    // Bounds.
    vec3 lo(1e9f), hi(-1e9f);
    for (Part& p : m.parts) {
        if (p.type == PT::Stope) {
            p.lo = vec3(1e9f), p.hi = vec3(-1e9f);
            for (int i = 0; i <= 12; ++i)
                for (const float h : {0.0f, p.height}) {
                    const float e = glm::mix(p.a.x, p.b.x, static_cast<float>(i) / 12.0f);
                    const vec3 w = world(e, m.vein(e, p.a.y + h), p.a.y + h);
                    p.lo = glm::min(p.lo, w - 20.0f), p.hi = glm::max(p.hi, w + 20.0f);
                }
        } else {
            const float r = p.type == PT::Room ? 1.42f * std::max(p.len, p.half) + 2.0f : 1.5f * p.half + 4.0f;
            p.lo = glm::min(p.a, p.b) - vec3(r, 4.0f, r);
            p.hi = glm::max(p.a, p.b) + vec3(r, p.height + (p.fall >= 0.0f ? 16.0f : 4.0f), r);
        }
        lo = glm::min(lo, p.lo), hi = glm::max(hi, p.hi);
    }
    for (Prop& p : m.props) {
        const float r = p.type == Prop::Type::Winch ? 26.0f : p.type == Prop::Type::Rubble ? 1.3f * p.size : 16.0f;
        p.lo = p.at - vec3(r, p.type == Prop::Type::Winch ? p.size + 2.0f : 2.0f, r);
        p.hi = p.at + vec3(r, p.type == Prop::Type::Ladder ? p.size + 2.0f : 28.0f, r);
    }
    m.lo = m.origin + dvec3(lo - ORE_REACH), m.hi = m.origin + dvec3(hi + ORE_REACH);
    m.valid = true;
    return m;
}

const Mine& WorldGenerator::mineOf(i64 cellX, i64 cellZ) const {
    const u64 key = hash3(cellX, 0x314E, cellZ, 0x314Eull);
    {
        std::lock_guard lock(mineMutex_);
        if (const auto it = mineCache_.find(key); it != mineCache_.end()) return *it->second;
    }
    auto made = std::make_unique<Mine>(buildMine(cellX, cellZ));
    std::lock_guard lock(mineMutex_);
    return *mineCache_.emplace(key, std::move(made)).first->second;
}

void WorldGenerator::minesNear(dvec3 lo, dvec3 hi, std::vector<const Mine*>& out) const {
    out.clear();
    if (minePoi_ < 0 || !land_) return;
    const double cell = poiDefs_[minePoi_].cellSize, r = MINE_REACH + poiDefs_[minePoi_].reach;
    if (hi.x - lo.x > 40.0 * cell) return; // maps of whole regions
    for (i64 cz = static_cast<i64>(std::floor((lo.z - r) / cell)); cz <= static_cast<i64>(std::floor((hi.z + r) / cell)); ++cz)
        for (i64 cx = static_cast<i64>(std::floor((lo.x - r) / cell)); cx <= static_cast<i64>(std::floor((hi.x + r) / cell)); ++cx) {
            if (!poiReaches(minePoi_, cx, cz, lo.x - MINE_REACH, lo.z - MINE_REACH, hi.x + MINE_REACH, hi.z + MINE_REACH)) continue;
            const Mine& m = mineOf(cx, cz);
            if (m.valid && glm::all(glm::lessThanEqual(m.lo, hi)) && glm::all(glm::greaterThanEqual(m.hi, lo))) out.push_back(&m);
        }
}

void WorldGenerator::minesNear(dvec3 center, double radius, std::vector<MineInfo>& out) const {
    static const char* names[3] = {"verlassen", "eingestürzt", "abgesoffen"};
    std::vector<const Mine*> found;
    minesNear(center - dvec3(radius, 1e6, radius), center + dvec3(radius, 1e6, radius), found);
    out.clear();
    for (const Mine* m : found)
        out.push_back({m->origin, m->state, std::string("Bergwerk (") + names[static_cast<int>(m->state)] + ")", mines_.ores[static_cast<size_t>(m->ore)].label, m});
}

// ------------------------------------------------------------------------------------------
// Queries and chunks
// ------------------------------------------------------------------------------------------

float WorldGenerator::mineAir(const Mine& m, dvec3 p, const Mine::Part** part) const {
    const vec3 q(p - m.origin);
    float best = -1e6f;
    for (const Part& e : m.parts) {
        if (glm::any(glm::lessThan(q, e.lo - ORE_REACH)) || glm::any(glm::greaterThan(q, e.hi + ORE_REACH))) continue;
        if (const float d = hit(m, e, q).d; d > best) {
            best = d;
            if (part) *part = &e;
        }
    }
    return best;
}

std::string WorldGenerator::mineLabelAt(dvec3 p) const {
    std::vector<const Mine*> near;
    minesNear(p, p, near);
    for (const Mine* m : near) {
        const Mine::Part* e = nullptr;
        if (mineAir(*m, p, &e) <= 0.0f || !e) continue;
        const char* what = "Strecke";
        switch (e->type) {
        case PT::Shaft: what = "Schacht"; break;
        case PT::Stairs: what = "Treppengang"; break;
        case PT::Stope: what = "Abbau"; break;
        default:
            switch (e->use) {
            case Use::Adit: what = "Hauptstollen"; break;
            case Use::Rough: what = "Suchort"; break;
            case Use::Winch: what = "Haspelkammer"; break;
            case Use::Station: what = "Füllort"; break;
            case Use::Siding: what = "Ausweiche"; break;
            case Use::Office: what = "Steigerstube"; break;
            case Use::Powder: what = "Pulverkammer"; break;
            case Use::Shrine: what = "Barbaranische"; break;
            case Use::Plain: break;
            }
        }
        const char* state = m->state == Mine::State::Abandoned ? "verlassen" : m->state == Mine::State::Collapsed ? "eingestürzt" : "abgesoffen";
        return std::string(what) + " (Bergwerk, " + state + ", " + mines_.ores[static_cast<size_t>(m->ore)].label + ")";
    }
    return {};
}

// Point queries see the workings like any other cave.
void WorldGenerator::sampleBuiltCaves(int count, const double* x, const double* y, const double* z, const float* surfaceHeight,
                                 const BiomeId* surfaceBiome, CaveSample* out, const float* waterLevel) const {
    sampleRockCaves(count, x, y, z, surfaceHeight, surfaceBiome, out, waterLevel);
    sampleCatacombs(count, x, y, z, out);
    sampleSeaCaves(count, x, y, z, out);
    if (minePoi_ < 0 || count == 0) return;
    dvec3 lo(x[0], y[0], z[0]), hi = lo;
    for (int i = 1; i < count; ++i) lo = glm::min(lo, dvec3(x[i], y[i], z[i])), hi = glm::max(hi, dvec3(x[i], y[i], z[i]));
    std::vector<const Mine*> near;
    minesNear(lo, hi, near);
    for (const Mine* m : near)
        for (int i = 0; i < count; ++i) {
            const dvec3 p(x[i], y[i], z[i]);
            if (out[i].state == CaveSample::OPEN_AIR || out[i].state == CaveSample::OPEN_WATER || glm::any(glm::lessThan(p, m->lo)) || glm::any(glm::greaterThan(p, m->hi))) continue;
            const float d = mineAir(*m, p);
            const bool low = p.y - m->origin.y < m->water;
            if (d > 0.0f) out[i].state = low ? CaveSample::LIQUID : CaveSample::AIR;
            else if (d > -SHELL && (out[i].state == CaveSample::LIQUID || (low && out[i].state == CaveSample::AIR))) out[i].state = CaveSample::ROCK;
        }
}

void WorldGenerator::drawMines(MaterialId* ws, int level, i64vec3 origin, const Column& col) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const float size = static_cast<float>(N * step), w = static_cast<float>(step);
    thread_local std::vector<const Mine*> near;
    minesNear(dvec3(origin), dvec3(origin) + dvec3(size), near);
    for (const Mine* mine : near) {
        const Mine& m = *mine;
        const vec3 base(dvec3(origin) - m.origin);
        thread_local std::vector<const Part*> parts;
        thread_local std::vector<const Prop*> props;
        parts.clear(), props.clear();
        vec3 lo(1e9f), hi(-1e9f);
        auto touches = [&](vec3 a, vec3 b) { return glm::all(glm::lessThan(a, base + size)) && glm::all(glm::greaterThan(b, base)); };
        for (const Part& p : m.parts)
            if (touches(p.lo - ORE_REACH, p.hi + ORE_REACH)) parts.push_back(&p), lo = glm::min(lo, p.lo - ORE_REACH), hi = glm::max(hi, p.hi + ORE_REACH);
        if (parts.empty()) continue;
        for (const Prop& p : m.props)
            if (touches(p.lo, p.hi)) props.push_back(&p);
        Mats k = mines_.materials;
        for (int i = 0; i < 3; ++i) k.rock[i] = m.rock >= 0 ? rocks_[static_cast<size_t>(m.rock)].stones[i] : i == 1 ? stoneDark_ : stone_;
        const MineOre& ore = mines_.ores[static_cast<size_t>(m.ore)];
        const float decay = m.state == Mine::State::Collapsed ? 1.9f : 1.0f;
        const ivec3 a = glm::clamp(ivec3(glm::floor((lo - base) / w)), ivec3(0), ivec3(N - 1)), b = glm::clamp(ivec3(glm::floor((hi - base) / w)), ivec3(0), ivec3(N - 1));
        for (int z = a.z; z <= b.z; ++z)
            for (int x = a.x; x <= b.x; ++x) {
                const float ground = col.height[x + z * N];
                for (int y = a.y; y <= b.y; ++y) {
                    const vec3 p = base + (vec3(x, y, z) + 0.5f) * w;
                    MaterialId& v = ws[voxelIndex(x, y, z)];
                    if (static_cast<float>(origin.y) + (static_cast<float>(y) + 0.5f) * w >= ground) { // the model's rock may stand above the ground
                        if (v == AIR || mats_.isPlant(v) || mats_.isLiquid(v)) {
                            const vec2 in = m.parts.front().u; // not into the gallery of the model
                            if (std::abs(glm::dot(flat(p), side(in))) < 10.0f && glm::dot(flat(p), in) < 95.0f) continue;
                            float skin = -1e6f;
                            for (const Part* e : parts)
                                if (e->walled) skin = std::max(skin, hit(m, *e, p).d);
                            if (skin <= 0.0f && skin > -7.0f - 2.0f * valueNoise3(p * 0.12f, m.seed + 7)) v = valueNoise3(p * vec3(0.08f, 0.3f, 0.08f), m.seed + 8) > 0.2f ? k.rock[2] : k.rock[0];
                            continue;
                        }
                    }
                    // Nearest part, the second one that holds this voxel, and the floor it may belong to.
                    float d = -1e6f, floor = -1e6f, floorS = 0.0f, floorY = 0.0f;
                    const Part *in = nullptr, *over = nullptr;
                    Hit at;
                    int inside = 0;
                    for (const Part* e : parts) {
                        if (glm::any(glm::lessThan(p, e->lo - ORE_REACH)) || glm::any(glm::greaterThan(p, e->hi + ORE_REACH))) continue;
                        const Hit h = hit(m, *e, p);
                        if (h.d > 1.2f) ++inside;
                        if (h.d > d) d = h.d, in = e, at = h;
                        if (h.beside > 0.0f && h.y < 0.0f && h.y >= -std::max(4.0f, w) && h.y > floor && e->type != PT::Shaft) floor = h.y, over = e, floorS = h.s, floorY = h.y;
                    }
                    const MaterialId was = v;
                    const bool open = was == AIR || mats_.isLiquid(was) || mats_.isPlant(was);
                    if (d > 0.0f) {
                        MaterialId is = p.y < m.water ? k.water : AIR;
                        MaterialId extra = AIR;
                        // Fittings of every part here; walls and timber only where no other part opens.
                        if (inside <= 1 || at.y < 2.0f || in->type == PT::Stope) {
                            extra = fittings(m, *in, at, p, w, decay, k);
                            if (inside > 1 && in->type != PT::Drift) extra = AIR;
                        }
                        if (in->type == PT::Room || in->type == PT::Shaft)
                            if (inside > 1) { // around the shaft: the railing stays, the lining ends
                                extra = AIR;
                                if (in->rails && in->type == PT::Room && at.d > 1.2f && std::max(std::abs(at.t), std::abs(at.s)) < SHAFT + 4.0f) extra = fittings(m, *in, at, p, w, decay, k);
                            }
                        if (open && extra != AIR && at.y > 2.0f) extra = AIR; // no timber across the void of a cave
                        if (extra != AIR) is = extra;
                        for (const Prop* e : props) {
                            if (level > 1 && e->type != Prop::Type::Winch && e->type != Prop::Type::Rubble) continue;
                            if (glm::any(glm::lessThan(p, e->lo)) || glm::any(glm::greaterThan(p, e->hi))) continue;
                            if (const MaterialId t = prop(*e, p, k, ore.ore); t != AIR) is = t;
                        }
                        v = is;
                        continue;
                    }
                    const u64 h = hash3(static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.y)), static_cast<i64>(std::floor(p.z)), m.seed);
                    const float r = hashToFloat(h);
                    if (over && floorY >= -std::max(1.0f, w)) {
                        if (open) v = k.plank;                                                           // bridge
                        else if (over->type == PT::Stairs || over->use == Use::Office) v = r < 0.93f ? k.plank : was; // treads, boards
                        else { // trodden dirt, gravel in patches, a few chips of rock
                            const float patch = valueNoise3(p * vec3(0.09f, 0.0f, 0.09f), m.seed + 6) + 0.5f * (r - 0.5f);
                            v = r > 0.96f ? k.rock[1] : patch > 0.3f ? k.gravel : k.dirt;
                        }
                        continue;
                    }
                    if (over && open && over->type != PT::Stope && (std::abs(std::abs(floorS) - 5.0f) < std::max(1.1f, 0.6f * w))) { // beams below the boards
                        v = k.timber;
                        continue;
                    }
                    if (d > -SHELL && open && (mats_.isLiquid(was) || p.y < m.water + 2.0f)) {
                        v = r < 0.3f ? k.rock[1] : k.rock[0];
                        continue;
                    }
                    if (open || d < -ORE_REACH) continue;
                    // The vein, and thin stringers beside it.
                    const vec2 s = flat(p) - flat(m.shaft);
                    const float e = glm::dot(s, m.along), off = std::abs(glm::dot(s, m.across) - m.vein(e, p.y));
                    if (off > 46.0f) continue;
                    const float full = m.thick * std::clamp(0.75f + 0.9f * valueNoise3(vec3(e, p.y, 0.0f) * 0.045f, m.seed + 4), 0.0f, 1.5f);
                    if (off < full) v = r < ore.specks ? ore.rich : ore.ore;
                    else if (off < full + 1.4f && full > 0.3f) v = ore.gangue;
                    else if (std::abs(valueNoise3(p * vec3(0.05f, 0.035f, 0.05f), m.seed + 5)) < 0.03f * (1.0f - off / 46.0f)) v = r < ore.specks ? ore.rich : r < 0.7f ? ore.ore : ore.gangue;
                }
            }
        // Baked pieces: tools, lanterns, crates.
        if (level <= 1)
            for (const Mine::Item& i : m.items) {
                Placement q;
                q.structure = i.structure, q.variant = i.variant, q.rotation = i.rotation, q.anchor = i.anchor;
                const dvec3 c = dvec3(i.anchor) - dvec3(origin);
                if (glm::any(glm::lessThan(c, dvec3(-24.0))) || glm::any(glm::greaterThan(c, dvec3(size + 24.0)))) continue;
                stamp(ws, level, floorDiv(origin, static_cast<i64>(step)), q);
            }
    }
}

} // namespace vox
