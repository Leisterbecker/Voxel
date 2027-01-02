#pragma once
// Inner structures of the storm damage (D-W58), shared by Windthrow.cpp and WorldGenerator.cpp.
#include "core/Hash.hpp"
#include "world/CavesInline.hpp"
#include "world/WorldGenerator.hpp"

namespace vox {

// One tree a storm took (or a piece of driftwood): what still stands, and one piece that lies somewhere. Lengths in voxels, model
// coordinates relative to the anchor.
struct WorldGenerator::Windfall {
    enum Kind : u8 { Uprooted, Snapped, Torn, Wrack, Grown }; // Grown: a young plant in the gap (D-W62)
    Kind kind = Uprooted;
    Placement tree;
    int age = 0;
    u32 storm = 0;
    bool falling = false;          // still in the air (D-W59): the piece is drawn as a moving model
    float tear = 0.0f;             // Snapped: height where the trunk broke
    vec4 limb{0.0f};               // Torn: middle of the limb that came down and half its length
    vec3 out{1.0f, 0.0f, 0.0f};    // Torn: from the trunk to its tip
    MaterialId bark = AIR;
    MaterialId moss = AIR;         // on old wood, AIR = too dry for it
    int small = 0;                 // Grown: drawn at 1 / 2^small of its model
    glm::mat3 toModel{1.0f};            // world offset from `at` -> model offset from `pivot`
    vec3 pivot{0.0f}, along{1.0f, 0.0f, 0.0f};
    dvec3 at{0.0};
    float length = 0.0f;           // of the piece
    float base = 0.0f;             // model height of the ground
    float plate = 0.0f;            // Uprooted: radius of the root plate
    i64vec3 stand0{0}, stand1{-1}; // box of the whole tree as it stood
    i64vec3 lie0{0}, lie1{-1};     // box of the piece (and the pit)
    i64vec3 lo{0}, hi{0};          // both

    static float splinter(float x, float z) { return 5.0f * hashToFloat(hash2(static_cast<i64>(std::floor(x * 0.6f)), static_cast<i64>(std::floor(z * 0.6f)), 0x5B11)); }
    // Torn: is this point of the crown part of the limb? Narrow at the break, ragged all around.
    bool ofLimb(vec3 p) const {
        const vec3 d = p - vec3(limb);
        const float t = glm::dot(d, out) / limb.w;
        if (std::abs(t) > 1.0f) return false;
        const float ragged = hashToFloat(hash3(static_cast<i64>(std::floor(p.x * 0.3f)), static_cast<i64>(std::floor(p.y * 0.3f)), static_cast<i64>(std::floor(p.z * 0.3f)), 0x5B12));
        const float wide = limb.w * (0.12f + 0.5f * glm::smoothstep(-0.9f, 0.1f, t)) * std::sqrt(std::max(1.0f - t * t * t * t, 0.0f)) * (0.55f + 0.65f * ragged);
        return glm::length(d - out * (t * limb.w)) < wide;
    }
    // Its wood: a bough with some twigs. 0 = none, 1 = bark, 2 = the fresh break.
    int bough(vec3 p, float step) const {
        const vec3 d = p - vec3(limb);
        const float t = glm::dot(d, out) / limb.w;
        if (t < -1.35f || t > 0.8f) return 0;
        const float thick = std::max(0.055f * limb.w * (1.25f - t), 0.55f * step);
        if (glm::length(d - out * (t * limb.w)) < thick) return t < -1.28f ? 2 : 1;
        const vec3 u = glm::normalize(glm::cross(out, vec3(0.31f, 0.9f, 0.3f))), v = glm::cross(out, u);
        for (int k = 0; k < 5; ++k) {
            const float az = 2.4f * static_cast<float>(k) + limb.x, from = -0.75f + 0.27f * static_cast<float>(k), len = 0.62f - 0.07f * static_cast<float>(k);
            const vec3 dir = glm::normalize(out * 0.9f + u * std::cos(az) + v * std::sin(az)), e = d - out * (from * limb.w);
            const float s = std::clamp(glm::dot(e, dir), 0.0f, len * limb.w);
            if (glm::length(e - dir * s) < std::max(0.03f * limb.w, 0.55f * step)) return 1;
        }
        return 0;
    }
    // Does this voxel of the model (level voxels of `step`) still stand? Fresh wood shows at the break.
    bool stands(ivec3 m, int step, const MaterialRegistry& mats, MaterialId& mat, MaterialId wood) const {
        const vec3 p = (vec3(m) + 0.5f) * static_cast<float>(step);
        if (kind == Torn) return !ofLimb(p);
        const float low = age < 5 ? 1.0f : age < 7 ? 0.6f : age < StormBlow::OLDEST ? 0.3f : 0.0f; // the stump rots away
        if (low == 0.0f) return false;
        const float top = base + (tear - base) * low + splinter(p.x, p.z);
        if (p.y > top) return false;
        if (p.y > top - 2.5f && age < 2 && !(mats.flags(mat) & MAT_FOLIAGE)) mat = wood;
        if (moss != AIR && age > 3 && !(mats.flags(mat) & MAT_FOLIAGE) && valueNoise3(p * 0.22f, 0x5B13) < -0.7f + 0.12f * static_cast<float>(age - 2)) mat = moss;
        return true;
    }
};

struct WorldGenerator::StormTile {
    std::vector<Windfall> falls;
};

struct WorldGenerator::StormColumn {
    u32 version = 0;
    std::vector<std::shared_ptr<const StormTile>> tiles; // keeps `near` alive
    std::vector<const Windfall*> near;
    const Windfall* of(const Placement& p) const {
        for (const Windfall* f : near)
            if (f->tree.anchor == p.anchor && f->tree.structure == p.structure && f->kind < Windfall::Wrack) return f;
        return nullptr;
    }
};

} // namespace vox
