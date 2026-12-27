#pragma once
// Mines (D-H15): the workings behind the old adits on the surface ("mine_adit" in worldgen.json). An adit leads to a
// chamber with a winch over a shaft; two to four levels below each other are joined by stairs, drifts follow an ore
// vein, tall narrow stopes were dug out above them. Three states: abandoned, collapsed, flooded.
//
// A mine is a list of parts (drifts, stairs, rooms, stopes, a shaft) in one frame, worked out once per adit. Every voxel is
// a pure function of that list and of the rock that was there before. Data: assets/caves.json "mines".
#include "core/Types.hpp"
#include "world/Materials.hpp"

#include <string>
#include <vector>

namespace vox {

struct Mine {
    enum class State : u8 { Abandoned, Collapsed, Flooded };
    struct Part {
        enum class Type : u8 { Drift, Stairs, Room, Shaft, Stope } type = Type::Drift;
        enum class Use : u8 { Plain, Adit, Rough, Winch, Station, Siding, Office, Powder, Shrine } use = Use::Plain;
        vec3 a{0.0f}, b{0.0f}; // middle of the floor at both ends; Room, Shaft: a = middle of the floor
        vec2 u{1.0f, 0.0f};    // direction (x, z) from a to b
        float len = 0.0f;      // length; Room: half length; Stope: from a.x to b.x along the vein (see `along`)
        float half = 9.5f, height = 23.0f;
        bool timber = false, rails = false;
        bool endA = false, endB = false; // a dead end: no overlap for a corner, rough face
        bool walled = false;             // rock is added around it where the slope is too low to hold it
        float fall = -1.0f;              // the roof came down here (along the part), one can climb over it
        u64 seed = 0;
        vec3 lo{0.0f}, hi{0.0f};
    };
    struct Prop {
        enum class Type : u8 { Tub, TipTub, Winch, Bucket, Kegs, Table, Bunk, Shelf, Saint, Rubble, Ladder } type = Type::Tub;
        vec3 at{0.0f};
        vec2 u{1.0f, 0.0f}; // local z axis
        float size = 0.0f;
        u64 seed = 0;
        vec3 lo{0.0f}, hi{0.0f};
    };
    struct Item { // baked structure
        int structure = 0, variant = 0, rotation = 0;
        i64vec3 anchor{0};
    };
    struct Spot { // where something is to be seen (tools, inspector)
        std::string label;
        vec3 at{0.0f};
        vec2 look{1.0f, 0.0f};
    };

    bool valid = false;
    State state = State::Abandoned;
    dvec3 origin{0.0};          // middle of the adit model, y = floor of the adit
    dvec3 lo{0.0}, hi{0.0};
    vec3 shaft{0.0f};           // middle of the shaft at the floor of the upper level
    vec2 along{1.0f, 0.0f}, across{0.0f, 1.0f}; // the vein's direction and the one square to it
    float dip = 0.0f, water = -1e9f;            // sideways drift per voxel of height; level of the water (relative)
    float thick = 3.0f;                         // half width of the vein
    u64 seed = 0;
    int ore = 0, rock = -1;                     // index into the ores, rock type
    std::vector<Part> parts;
    std::vector<Prop> props;
    std::vector<Item> items;
    std::vector<Spot> spots;
    int breakthroughs = 0; // drifts that end in a natural cave
    std::vector<vec3> doors; // where they do (floor), for the trails that lead there (D-H30)

    float vein(float e, float y) const; // offset of the vein across, at `e` along it and height y
};

struct MineOre {
    std::string name, label;
    MaterialId ore = AIR, rich = AIR, gangue = AIR; // most of it, bright specks, the band around it
    float weight = 1.0f, specks = 0.2f;
    std::vector<std::string> rocks; // only in these, empty = anywhere
};

struct MineMaterials {
    MaterialId timber, plank, rust, rustDark, iron, rope, cloth, coal, dirt, gravel, glow, clay, water, ladder, statue, wax;
    MaterialId rock[3];
};

struct MineSettings { // caves.json "mines", lengths in voxels
    float chance = 1.0f;
    float states[3] = {1.0f, 1.0f, 1.0f};
    vec2 adit{0.0f}, drop{0.0f}, drift{0.0f};
    ivec2 levels{2, 4};
    std::vector<MineOre> ores;
    std::vector<int> structures;
    MineMaterials materials{};
};

struct MineInfo { // for tools and the map
    dvec3 portal{0.0};
    Mine::State state = Mine::State::Abandoned;
    std::string label, ore;
    const Mine* mine = nullptr;
};

} // namespace vox
