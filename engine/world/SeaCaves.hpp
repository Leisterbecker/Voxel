#pragma once
// Caves of the sea (D-H23): flooded passages and halls behind the walls of blue holes, grottoes in steep coasts, caves in
// cliffs below the surface and pits in the open sea bed. Some halls hold trapped air.
//
// Like a mine (Mines.hpp) each one is a list of parts, worked out once per place; every voxel is a pure function of that
// list. What grows on the rock is worked out with it. Frame: axes of the world, relative to `origin` (y = 0 at sea level).
// Data: assets/caves.json "seaCaves".
#include "core/Types.hpp"
#include "world/Materials.hpp"
#include "world/SeaHideout.hpp"

#include <optional>
#include <string>
#include <vector>

namespace vox {

struct CaveFeature;

struct SeaCave {
    enum class Kind : u8 { Hole, Grotto, Cliff, Pit } kind = Kind::Hole;
    struct Part {
        // Tube: round, flat or cleft-like passage. Hall: room with a flat floor. Notch: the wall of a blue hole set back all
        // around, so an overhang hangs over it.
        enum class Type : u8 { Tube, Hall, Notch } type = Type::Tube;
        vec3 a{0.0f}, b{0.0f};        // Tube: ends of the axis; Hall: centre (a = b); Notch: a.y = middle height
        float ra = 0.0f, rb = 0.0f;   // Tube: half width at both ends; Hall: half length and half width; Notch: depth, half height
        float up = 0.0f, down = 0.0f; // Hall: to the ceiling and to the floor; Tube: half height over half width in `up`
        float turn = 0.0f;            // Hall: direction of its length
        bool shore = false;           // Hall: the floor rises above `level` at its far end
        bool dome = false;            // Hall: trapped air above `level`
        bool mouth = false;           // may lie outside of the rock
        bool cut = false;             // hewn by people: even walls, plain rock, nothing grows there
        float level = 0.0f;
        int look = 0;
        u64 seed = 0;
        vec3 lo{0.0f}, hi{0.0f};
    };
    struct Growth {
        vec3 pos{0.0f}, normal{0.0f, 1.0f, 0.0f};
        const CaveFeature* feature = nullptr;
        float size = 0.0f, room = 0.0f, reach = 0.0f;
        bool closed = false;
        u64 seed = 0;
    };
    // Something people left behind, drawn by SeaCaves.cpp.
    struct Relic {
        enum class Kind : u8 { Shrine, Camp } kind = Kind::Shrine;
        vec3 at{0.0f};   // middle, on the floor
        vec2 u{1.0f, 0.0f};
        u64 seed = 0;
    };
    struct Find { // structure from structures.json
        int structure = 0, variant = 0, rotation = 0;
        i64vec3 anchor{0};
        float radius = 0.0f;
    };
    struct Spot { // where something is to be seen (tools)
        std::string label;
        vec3 at{0.0f}, look{1.0f, 0.0f, 0.0f};
    };

    dvec3 origin{0.0}, lo{0.0}, hi{0.0};
    u64 seed = 0;
    vec3 mouth{0.0f}, inward{1.0f, 0.0f, 0.0f};
    std::vector<Part> parts;
    std::vector<Growth> growth;
    std::vector<Relic> relics;
    std::vector<Find> finds;
    std::vector<Spot> spots;
    std::optional<SeaHideout> hideout; // smugglers (D-H24)
};

struct SeaCaveInfo { // for tools and the search
    dvec3 entry{0.0};
    dvec3 hideout{0.0}; // on the smugglers' shore, if there is one
    std::string label;
    const SeaCave* cave = nullptr;
};

} // namespace vox
