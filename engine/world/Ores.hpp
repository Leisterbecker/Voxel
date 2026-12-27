#pragma once
// Ore deposits (D-H25): a deposit is a vein or a set of seams, a thin bent sheet of a few metres around a point in the open
// (a cave, or a cliff face under the sky). Inside the rock the sheet is ore and gangue; where it meets the open, pieces of
// the ore stick out of the rock in a form of their own. What exists where is decided once per cell of a world-wide grid,
// every voxel is a pure function of that. Data: assets/caves.json "ores".
#include "core/Types.hpp"
#include "world/Materials.hpp"

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace vox {

struct OreKind {
    enum class Form : u8 { Ledge, Branch, Stub, Knob, Cube, Needle, Wire, Flake, Blade, Shard, Spire } form = Form::Ledge;
    std::string name, label;
    MaterialId ore = AIR, second = AIR, crust = AIR; // the pieces: main colour, facets or bands, what they sit in
    MaterialId gangue = AIR, stain = AIR;            // the sheet between the ore, coloured rock around it
    float share = 0.5f, stainShare = 0.0f;           // of ore in the sheet, of coloured rock around it
    float weight = 1.0f, outcrop = 1.0f;             // under the earth, in cliffs under the sky
    vec2 depth{0.0f, 1e9f}; // voxels below the surface, fading out over a quarter of the span
    vec2 radius{40.0f, 80.0f}, thick{2.0f, 4.0f}, size{4.0f, 9.0f}; // sheet, half its thickness, pieces
    vec2 dip{0.0f, 0.3f};   // 0 = level, 1 = upright
    ivec2 sheets{1, 1};
    float gap = 12.0f;      // between the sheets
    float spacing = 5.0f;   // between the pieces
    std::vector<u8> rocks;  // full weight on these rock types, `elsewhere` on others (0 = never)
    float elsewhere = 0.0f;
    float margin() const { return std::max(14.0f, 0.8f * size.y + 6.0f); } // how far pieces at the rim stand out beyond the radius
    float room = 0.0f;      // least mean free distance around it, for kinds with tall pieces
    vec2 under{0.0f};       // m below the lava belt: none, full weight, instead of `depth`; 0 = no matter
    vec2 heat{0.0f};        // m above the lava belt (D-H9): there and in the belt full weight on any rock, fading out up to the second value; 0 = no matter
};

struct OreDeposit {
    struct Piece {
        vec3 at{0.0f};      // on the rock, relative to `origin`
        vec3 normal{0.0f};  // out of the rock
        float size = 0.0f;
        int sheet = 0;
        u64 seed = 0;
    };
    int kind = -1;
    dvec3 origin{0.0};      // the open point in front of the rock
    vec3 n{0.0f, 1.0f, 0.0f}; // across the sheet
    vec3 front{0.0f}, wall{0.0f}; // open point a few metres back, rock behind the origin (relative)
    float radius = 0.0f, thick = 0.0f, reach = 0.0f;
    int sheets = 1;
    bool outcrop = false;
    u64 seed = 0;
    dvec3 lo{0.0}, hi{0.0};
    std::vector<Piece> pieces;

    float rest = 0.0f;       // bend at the origin

    float bend(vec3 p) const; // offset of the sheets along n, at most 3 voxels each way before `rest`
};

struct OreSettings { // caves.json "ores", lengths in voxels
    std::vector<OreKind> kinds;
    dvec3 cell{0.0};        // grid under the earth, x = 0: none
    double outcropCell = 0.0;
    float chance = 0.5f, outcropChance = 0.5f, outcropSlope = 1.0f;
};

struct OreCell {
    std::once_flag once;
    OreDeposit deposit;     // kind < 0: nothing here
};

struct OreInfo { // tools, map, inspector
    dvec3 position{0.0};
    vec3 look{0.0f};        // from there to the rock
    int kind = 0;
    std::string label;
    bool outcrop = false;
    int pieces = 0;
    float depth = 0.0f;
};

} // namespace vox
