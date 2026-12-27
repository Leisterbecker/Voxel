#pragma once
// Catacombs (D-H21): burial galleries below the chapel ruins ("chapel_ruin" in worldgen.json). A stair in the nave leads
// down to a gate room, from there galleries with burial niches run on a grid to tombs, an ossuary and a crypt. Somewhere a
// wall is broken through towards the natural caves, if one is near.
//
// Like a mine (Mines.hpp) it is a list of parts in one frame, worked out once per chapel; every voxel is a pure function of
// that list. Frame: x across the nave, y up from its floor, z towards the altar. Data: assets/caves.json "catacombs".
#include "core/Types.hpp"
#include "world/Materials.hpp"

#include <string>
#include <vector>

namespace vox {

struct Catacomb {
    struct Part {
        enum class Type : u8 { Gallery, Stairs, Room, Rough } type = Type::Gallery;
        enum class Use : u8 { Plain, Entry, Landing, Gate, Tomb, Ossuary, Founder, Crypt } use = Use::Plain;
        vec3 a{0.0f}, b{0.0f};     // middle of the floor at both ends; Room: a = b = its middle
        vec2 u{1.0f, 0.0f};        // direction (x, z) from a to b; Room: away from its door
        float len = 0.0f;          // Room: half length along u
        float half = 7.0f, height = 28.0f;
        float endA = 0.0f, endB = 0.0f; // how far it reaches past its ends
        vec2 niches{1.0f, -1.0f};  // burial niches between these places, none if x > y
        u64 seed = 0;
        vec3 lo{0.0f}, hi{0.0f};
    };
    struct Spot { // where something is to be seen (tools)
        std::string label;
        vec3 at{0.0f};
        vec2 look{1.0f, 0.0f};
    };

    bool valid = false;
    dvec3 origin{0.0}, lo{0.0}, hi{0.0}; // origin = middle of the chapel's floor
    vec2 across{1.0f, 0.0f}, in{0.0f, 1.0f};
    float depth = 0.0f;
    u64 seed = 0;
    int rock = -1;
    int breakthroughs = 0;
    std::vector<vec3> doors; // where they meet the caves (floor), for the trails that lead there (D-H30)
    std::vector<Part> parts;
    std::vector<Spot> spots;

    vec3 local(dvec3 p) const {
        const vec3 r(p - origin);
        return {r.x * across.x + r.z * across.y, r.y, r.x * in.x + r.z * in.y};
    }
    dvec3 world(vec3 q) const {
        return origin + dvec3(q.x * across.x + q.z * in.x, q.y, q.x * across.y + q.z * in.y);
    }
};

struct CatacombMaterials {
    MaterialId bone, boneDark, socket, slab, mark, cloth, web, dirt, gravel, plaster, paint, wax, glow, iron, bronze, statue;
    MaterialId rock[3];
};

struct CatacombSettings { // caves.json "catacombs", lengths in voxels
    float chance = 1.0f;
    vec2 depth{0.0f};
    ivec2 nodes{12, 18};
    std::string label;
    CatacombMaterials materials{};
};

struct CatacombInfo { // for tools and the search
    dvec3 entry{0.0};
    std::string label;
    const Catacomb* catacomb = nullptr;
};

} // namespace vox
