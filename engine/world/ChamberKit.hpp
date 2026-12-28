#pragma once
// Shared by the models of the chambers (D-H34, D-H35): small shapes, the neck to the passage, what stands in several rooms.
// Pure functions of the position in the frame of the chamber, see CaveChambers.hpp. Lengths in voxels.
#include "core/Hash.hpp"
#include "world/CaveChambers.hpp"
#include "world/VoxelModel.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vox::chamber {
using Kind = CaveChamber::Kind;
constexpr MaterialId KEEP = 0xFFFF;
constexpr float PI = std::numbers::pi_v<float>, SHELL = 12.0f;

inline float sq(float x) { return x * x; }
inline float len(float x, float y) { return std::sqrt(x * x + y * y); }
inline float pmod(float x, float m) { return x - m * std::floor(x / m); }
inline i64 cellOf(float x, float size) { return static_cast<i64>(std::floor(x / size)); }
inline float dice(i64 a, i64 b, i64 c, u64 seed) { return hashToFloat(hash3(a, b, c, seed)); }
inline float noise(vec3 p, float scale, u64 seed) { return valueNoise3(p / scale, seed); }
inline float flatNoise(float x, float z, float scale, u64 seed) { return valueNoise3(vec3(x / scale, 0.5f, z / scale), seed); }
inline bool in(vec3 q, vec3 lo, vec3 hi) { return q.x >= lo.x && q.x < hi.x && q.y >= lo.y && q.y < hi.y && q.z >= lo.z && q.z < hi.z; }
// Distance to a rounded cone from a (radius ra) to b (rb), < 0 inside; t = how far along.
inline float limb(vec3 q, vec3 a, vec3 b, float ra, float rb, float* along = nullptr) {
    const vec3 d = b - a;
    const float t = std::clamp(glm::dot(q - a, d) / glm::dot(d, d), 0.0f, 1.0f);
    if (along) *along = t;
    return glm::length(q - a - d * t) - glm::mix(ra, rb, t);
}
inline float egg(vec3 q, vec3 c, vec3 r) { return (glm::length((q - c) / r) - 1.0f) * std::min({r.x, r.y, r.z}); } // about the distance

inline float neckAir(const CaveChamber& c, vec3 q, float half, float tall) {
    const float from = -c.half.x - c.neck, to = -c.half.x + 24.0f;
    if (q.x < from || q.x > to) return -1e6f;
    const float bend = 7.0f * std::sin((q.x - from) / c.neck * PI) * (c.seed & 1 ? 1.0f : -1.0f) * (q.x < -c.half.x ? 1.0f : 0.0f);
    const float s = q.z - bend, up = std::max(q.y - (tall - half), 0.0f);
    return std::min(half - len(s, up) + 2.0f * noise(q, 11.0f, c.seed + 1), q.y);
}

// Outline of the two natural rooms: < 1 inside.
inline float outline(const CaveChamber& c, float x, float z) {
    const float a = std::atan2(z / c.half.z, x / c.half.x);
    const float wobble = 1.0f + 0.05f * std::sin(3.0f * a + static_cast<float>(c.seed & 7)) + 0.03f * std::sin(7.0f * a + static_cast<float>(c.seed >> 3 & 7));
    return c.kind == Kind::Garden ? std::sqrt(std::sqrt(sq(sq(x / c.half.x)) + sq(sq(z / c.half.z)))) * wobble : len(x / c.half.x, z / c.half.z) * wobble;
}

// Skeleton sitting with its back against something behind it.
inline bool skeleton(vec3 q, bool& eye) {
    const float ax = std::abs(q.x);
    const vec3 a(ax, q.y, q.z);
    eye = false;
    if (egg(q, {0.0f, 13.5f, 1.5f}, {2.7f, 3.1f, 3.0f}) < 0.0f) {
        eye = q.z > 3.0f && q.y > 13.0f && q.y < 14.5f && ax > 0.6f && ax < 2.0f;
        return true;
    }
    if (limb(q, {0, 1, -1}, {0, 11, 0}, 0.9f, 0.8f) < 0.0f) return true;
    if (const float r = egg(q, {0.0f, 8.0f, 0.3f}, {3.6f, 3.6f, 2.6f}); r < 0.0f && r > -1.2f && pmod(q.y, 2.0f) < 1.0f) return true;
    return limb(a, {1.5f, 1, 0}, {2.5f, 5, 6}, 0.9f, 0.8f) < 0.0f || limb(a, {2.5f, 5, 6}, {3, 1, 12}, 0.8f, 0.8f) < 0.0f || limb(a, {3.6f, 10.5f, 0}, {4.6f, 5.5f, 2}, 0.8f, 0.7f) < 0.0f || limb(a, {4.6f, 5.5f, 2}, {2.5f, 5, 6}, 0.7f, 0.7f) < 0.0f;
}

inline MaterialId barrel(vec3 q, float r, float h, MaterialId wood, MaterialId hoop, MaterialId top) {
    if (q.y < 0.0f || q.y >= h) return KEEP;
    const float d = len(q.x, q.z), at = r - 1.2f * sq(2.0f * q.y / h - 1.0f);
    if (d >= at) return KEEP;
    if (q.y >= h - 1.0f && d < at - 1.0f) return top;
    return pmod(q.y + 0.5f, h * 0.4f) < 1.0f ? hoop : wood;
}

// The room in the rock with a window into a hall of crystals: ChamberHermitage.cpp
float hermitAir(const CaveChamber& c, vec3 q);
struct HermitLayout {
    struct Beam { vec3 a, b; float r; int kind; };
    Beam beam[26];
    int n = 0;
};
HermitLayout layHermitage(const CaveChamber& c);
MaterialId hermitAt(const CaveChamber& c, const HermitLayout& l, vec3 q, const HermitStyle& m);      // in the air of it
MaterialId hermitGround(const CaveChamber& c, vec3 q, float air, float step, const HermitStyle& m);  // floors and walls

void hermitVoices(const CaveChamber& c, const HermitStyle& m, std::vector<ChamberVoice>& out);

// Adds a voice, places in the frame of the chamber.
inline void addVoice(const CaveChamber& c, std::vector<ChamberVoice>& out, ChamberVoice::Kind kind, vec3 at, vec3 cause, MaterialId material, float size) {
    out.push_back({kind, c.world(at), c.world(cause), material, std::clamp(size, 0.0f, 1.0f), hashCombine(c.seed, 0x50D + out.size())});
}

// Trees turned to stone below the ash that buried them: ChamberForest.cpp
float forestAir(const CaveChamber& c, vec3 q);
struct ForestLayout {
    struct Trunk { vec3 a, b; float r, reach; int kind; u64 seed; }; // kind 0 stands, 1 lies in pieces
    Trunk trunk[24];
    int n = 0;
};
ForestLayout layForest(const CaveChamber& c);
MaterialId forestAt(const CaveChamber& c, const ForestLayout& l, vec3 q, const ForestStyle& m);
MaterialId forestGround(const CaveChamber& c, vec3 q, float air, float step, const ForestStyle& m);
void forestVoices(const CaveChamber& c, const ForestStyle& m, std::vector<ChamberVoice>& out);
} // namespace vox::chamber
