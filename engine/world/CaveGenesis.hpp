// Genesis of cave systems (D-H37): what made a system of passages - water, a crack in the rock, collapse, lava - decides the
// course, profile, floor and walls of its passages, and all of them keep to the same storeys. Data in caves.json "genesis".
#pragma once

#include "core/Types.hpp"
#include "world/Materials.hpp"

#include <array>
#include <vector>

namespace vox {

struct CaveForm;

// Rhythm of a passage (D-H38): narrow places and rooms along it.
struct CaveBeat {
    float at = 0.0f, half = 0.0f; // voxels along the passage, half length
    float size = 0.0f;            // > 0: a room, the radius grows by this much; < 0: narrows, half as wide as that
};
struct CavePace { // caves.json "rhythm"
    bool enabled = false;
    dvec3 area{0.0, 0.0, 0.0};   // as for the genesis
    float narrows = 0.35f, gate = 0.85f; // chance of a narrow place at an end; where a hall lies behind it
    float room = 0.4f, middle = 0.4f;    // chance of a room on the way; of narrows in the middle of a passage without one
    vec2 size{16.0f, 38.0f};     // by how much a room is wider than the passage (voxels)
    vec2 tight{7.2f, 8.8f};      // half width of narrows
    float lookout = 0.8f, reach = 200.0f, drop = 60.0f; // window into a hall: chance, longest way there, at least so high above its floor
};

struct CaveGenesis {
    enum class Kind : u8 { None, Water, Fracture, Collapse, Fire, COUNT };
    static constexpr size_t KINDS = static_cast<size_t>(Kind::COUNT);
    using Weights = std::array<float, KINDS>;

    bool enabled = false;
    dvec3 area{0.0, 0.0, 0.0};   // x, z, radius (voxels) of the only place it applies to; radius 0 = everywhere
    double cell = 3200.0;        // size of a system (voxels)
    vec2 spacing{170.0f, 280.0f}; // between storeys
    vec2 table{400.0f, 750.0f};   // depth of the water table below the surface
    float brook = 0.8f;           // share of the wet passages that carry a brook
    std::vector<Weights> weights; // per underground biome
    std::vector<Weights> forms;   // per CaveForm::Type: factor on the weight of a placed form
    template <class T>
    float formFactor(T type, Kind origin) const { return origin == Kind::None ? 1.0f : forms[static_cast<size_t>(type)][static_cast<size_t>(origin)]; }
    MaterialId gravel = AIR, pebbles = AIR, sand = AIR, silt = AIR, stain = AIR, calcite = AIR, crust = AIR, glaze = AIR;
};

// A system: a column of rock some hundred metres wide with one story.
struct CaveSystem {
    u64 hash = 0;
    float spacing = 200.0f, base = 0.0f; // storeys at base + n * spacing
    float table = 0.0f;                  // height of the storey the water runs on today
    float joint = 0.0f;                  // direction of the cracks (radians)
    double storey(double y) const;       // the nearest one
};

struct GallerySpot { // position in the frame of a passage: e = 0..1 and `at` along it, l its length, `side` across, y above its floor, r its radius
    bool inside = false;
    float e = 0.0f, at = 0.0f, l = 1.0f, side = 0.0f, y = 0.0f, r = 1.0f;
};
GallerySpot gallerySpot(const CaveForm& c, dvec3 p);

struct GenesisProfile {
    float air = -1e6f, solid = -1e6f, bank = -1e6f;
};
// Profile of a passage: `at` along it (0..l), `side` across, y above its floor, r its radius. Voxels.
GenesisProfile genesisProfile(const CaveForm& c, float at, float l, float side, float y, float r);

// Bed of the brook at `at`: middle (side), half width (0 = none here), level of the water and depth of the bed.
struct Brook {
    float mid = 0.0f, half = 0.0f, level = -2.5f, deep = 5.0f;
};
Brook genesisBrook(const CaveForm& c, float at, float l, float r);

// Current of the water in a passage or canyon (D-H40, CaveBrooks.cpp) at a place in plan. Distances in voxels.
struct CaveFlow {
    vec2 v{0.0f};        // m/s towards x/z, along the bed
    float off = 1e6f;    // distance to the edge of the water in plan, < 0 on it
    double level = 0.0;  // surface of the water
    float half = 0.0f, deep = 0.0f, rapid = 0.0f; // half width and depth of the bed; 0..1 how broken the water is
};
struct CaveFlowParams { // caves.json "flow"
    float brook = 0.9f, river = 0.7f; // m/s in a bed of usual width
    float rapids = 0.8f;              // so much faster (share) where it runs over stones
};

} // namespace vox
