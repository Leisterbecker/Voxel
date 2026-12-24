#pragma once
// Wonders (D-H17): large, rare, named places under the earth. One at most per cell of a coarse grid. A wonder brings a cave
// of its own (a CaveForm, so noise caves, rivers and the net of passages know about it) and a building that is drawn into
// the finished chunk, a pure function of the position. Data: assets/caves.json "wonders".
//
// Dwarven bridge: a gorge, a great arch across it, a forecourt in the rock at both ends. Behind the forecourt on the +t
// side stands the gate with a pillared hall, behind the other one a plain road tunnel; both end in natural caves.
#include "core/Types.hpp"
#include "world/Materials.hpp"

#include <string>
#include <vector>

namespace vox {

struct CaveForm;

// Lengths along the bridge, from the edge of the gorge (voxels).
struct BridgePlan {
    static constexpr float COURT = 70.0f, WALL = 18.0f;  // depth of a forecourt, thickness of the wall behind it
    static constexpr float HALL = 200.0f, ROAD = 90.0f;  // pillared hall behind the gate, tunnel on the other side
    static constexpr float ROOM = 24.0f;                 // from the end of either one to the middle of the cave there
};

struct Wonder {
    dvec3 origin{0.0};       // middle of the bridge at the height of the forecourts
    dvec3 lo{0.0}, hi{0.0};  // everything, cave included
    vec2 along{1.0f, 0.0f};  // direction (x, z) of the bridge, towards the gate; a multiple of 90 degrees
    float gap = 130.0f;      // half width of the gorge
    int style = 0;
    float bite = 0.0f, biteAt = 0.0f, biteSide = 1.0f; // radius of the piece that broke out of the deck (0 = whole), where
    u32 broken = 0;          // bit per statue: lost its head
    u64 seed = 0;
    std::string label;
    const CaveForm* form = nullptr;
    // Position in the frame of the bridge: x along it, y up, z along the gorge.
    vec3 local(dvec3 p) const {
        const vec3 r(p - origin);
        return {r.x * along.x + r.z * along.y, r.y, -r.x * along.y + r.z * along.x};
    }
};

struct WonderStyle {
    MaterialId wall, wallDark, trim, paving, statue, armour, metal, gold, lamp, rune;
    float weight = 1.0f;
};

struct WonderSettings { // caves.json "wonders", lengths in voxels
    double cell = 0.0;  // 0 = none
    float chance = 0.0f;
    vec2 depth{0.0f}, gap{0.0f}, length{0.0f}, deck{0.0f}; // of the bridge below the ground; gorge: half width, half length, depth below the bridge
    float damaged = 0.5f, sky = 1.0f; // chances
    std::vector<WonderStyle> styles;
    std::vector<std::string> first, second; // parts of the names
    std::string label;
};

struct WonderInfo { // for tools and the map
    dvec3 position{0.0};
    dvec3 entry{0.0}; // where to stand to see it: feet, before the head of the bridge
    std::string label;
    const Wonder* wonder = nullptr;
};

} // namespace vox
