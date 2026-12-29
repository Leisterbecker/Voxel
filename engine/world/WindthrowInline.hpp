#pragma once
// Inner structures of the storm damage (D-W58), shared by Windthrow.cpp and WorldGenerator.cpp.
#include "core/Hash.hpp"
#include "world/CavesInline.hpp"
#include "world/WorldGenerator.hpp"

namespace vox {

// One tree a storm took (or a piece of driftwood): what still stands, and one piece that lies somewhere. Lengths in voxels, model
// coordinates relative to the anchor.
struct WorldGenerator::Windfall {
    enum Kind : u8 { Uprooted, Snapped, Torn, Wrack };
    Kind kind = Uprooted;
    Placement tree;
    int age = 0;
    u32 storm = 0;
    float tear = 0.0f;             // Snapped: height where the trunk broke
    vec4 limb{0.0f};               // Torn: this ball of the crown came down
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
    // Does this voxel of the model (level voxels of `step`) still stand? Fresh wood shows at the break.
    bool stands(ivec3 m, int step, const MaterialRegistry& mats, MaterialId& mat, MaterialId wood) const {
        const vec3 p = (vec3(m) + 0.5f) * static_cast<float>(step);
        if (kind == Torn) return glm::length(p - vec3(limb)) > limb.w;
        const float top = tear + splinter(p.x, p.z);
        if (p.y > top) return false;
        if (p.y > top - 2.5f && age < 2 && !(mats.flags(mat) & MAT_FOLIAGE)) mat = wood;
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
            if (f->tree.anchor == p.anchor && f->tree.structure == p.structure && f->kind != Windfall::Wrack) return f;
        return nullptr;
    }
};

} // namespace vox
