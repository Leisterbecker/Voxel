#pragma once
// Chambers (D-H34): places of middle size (10-40 m) beside the passages of the net, one at most per cell of a 3D grid. They
// are laid out around everything else that is natural, in sound rock, and drawn into the finished chunk: nothing else moves
// for them. A treasury behind a sealed wall that only a crack gives away, a mushroom garden somebody lived in, and a hall
// with something large in a block of clear ice; a room with a window into a hall of crystals and a forest of stone (D-H35). Placement and queries CaveChambers.cpp, what stands in them
// ChamberModels.cpp, ChamberHermitage.cpp and ChamberForest.cpp, data assets/caves.json "chambers".
//
// Frame of a chamber (voxels): origin = middle of its floor, x from the passage inwards (a multiple of 90 degrees), z across.
#include "core/Types.hpp"
#include "world/Wonders.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

namespace vox {

struct CaveChamber {
    enum class Kind : u8 { Treasury, Garden, IceTomb, Hermitage, Forest } kind = Kind::Treasury;
    bool valid = false;
    int type = 0, style = 0; // in ChamberSettings
    int state = 0;           // treasury: whole/plundered corner; garden: 0 tended, 1 overgrown; tomb: what lies in the ice
    u64 seed = 0;
    dvec3 origin{0.0};
    vec2 along{1.0f, 0.0f};
    vec3 half{0.0f};         // half length and width of the room, its height in y
    float depth = 0.0f;      // parts of it lie this far below its floor
    float neck = 0.0f;       // from the room to the middle of the passage
    float wall = 0.0f;       // rock at the passage begins this far from the middle of it
    int rock = -1;           // province (WorldGenerator::rocks_), -1 = plain stone
    dvec3 lo{0.0}, hi{0.0};  // everything, with its shell
    vec3 local(dvec3 p) const {
        const vec3 r(p - origin);
        return {r.x * along.x + r.z * along.y, r.y, -r.x * along.y + r.z * along.x};
    }
    dvec3 world(vec3 q) const { return origin + dvec3(q.x * along.x - q.z * along.y, q.y, q.x * along.y + q.z * along.x); }
};

struct GardenStyle {
    MaterialId rock, rockDark, stones, stonesDark, path, soil, soilDark, moss, wood, woodDark, water, fall, wetStone;
    MaterialId stem, giantCap, giantDots, gills, lamp, window, thread, cloth, iron, ash, bone, flower, basket, pot;
    struct Species { MaterialId stem, cap, gills; };
    std::vector<Species> species;
};
struct TombStyle {
    MaterialId ice, iceLight, iceDeep, frost, crack, clear, crystal, light;                  // the hall and the block
    MaterialId fur, furDark, skin, ivory, eye;                                               // mammoth
    MaterialId scale, scaleDark, belly, horn;                                                // lindworm
    WonderStyle giant;                                                                       // giant in armour
    MaterialId wood, iron, cloth, bone, rope;                                                // of those who dug for it
};
struct TreasuryStyle {
    WonderStyle hall;
    MaterialId silver, gems[4], wood, cloth, bone, dust;
};
struct HermitStyle {
    MaterialId wall, wallDark, floor, trim, stones, stonesDark, glass, lead;                 // the room and its window
    MaterialId wood, woodDark, cloth, blanket, straw, paper, brass, iron, lamp, ember, ash, bone, web, pot, scratch, plant, books[4];
    MaterialId rock, rockDark, crystal, crystalGlow, crystalPale, water;                     // the hall behind
};
struct ForestStyle {
    MaterialId bark, barkDark, agate[5], quartz, druse, amber, lichen;                       // trunks, from the bark to the heart
    MaterialId soil, soilDark, leaf, fern, coal, tuff, tuffDark, tuffPale, bone, egg, nest;  // the old ground and the ash above it
};
struct ChamberStyle { // of the kind it belongs to
    TreasuryStyle treasury;
    GardenStyle garden;
    TombStyle tomb;
    HermitStyle hermit;
    ForestStyle forest;
    float weight = 1.0f;
};
struct ChamberType {
    CaveChamber::Kind kind = CaveChamber::Kind::Treasury;
    std::string name, label;
    std::vector<std::string> states;   // names of the states
    std::vector<float> biomes;         // weight per underground biome
    std::vector<ChamberStyle> styles;
    vec3 size{0.0f};                   // half length, height, half width
    float vary = 0.0f;                 // share they grow at most
    bool insist = false;               // once chosen for a cell, no other type is tried there
};
struct ChamberSettings { // caves.json "chambers", lengths in voxels
    i64vec3 cell{0};     // in cells of the net of passages, 0 = none
    float chance = 0.0f, roof = 0.0f, holes = 0.0f; // of the cells; rock above; share of the room that may have been cave
    std::vector<ChamberType> types;
};
struct ChamberInfo { // for tools and the search
    const CaveChamber* chamber = nullptr;
    dvec3 entry{0.0};    // where to stand: feet, in the passage (treasury) or where the hall opens
    std::string label;
};

// What can be heard in a chamber (D-H36): each voice belongs to a voxel that makes it, once that is gone it is silent.
struct ChamberVoice {
    enum class Kind : u8 { Fire, Kettle, Fall, Chime, DripPool, DripStone, Creak, Ash, Ice, COUNT } kind = Kind::Fire;
    dvec3 at{0.0};         // in the air, level-0 voxels
    dvec3 cause{0.0};      // the voxel behind it
    MaterialId material = 0; // expected there or right beside it, 0 = anything solid
    float size = 0.5f;     // 0..1, large things sound low
    u64 seed = 0;
};
void chamberVoices(const CaveChamber& c, const ChamberStyle& m, std::vector<ChamberVoice>& out); // appends; pure

ChamberStyle loadChamberStyle(CaveChamber::Kind kind, const nlohmann::json& j, const MaterialRegistry& mats);
float chamberDepth(CaveChamber::Kind kind);
float chamberAir(const CaveChamber& c, vec3 q);                             // > 0 inside, voxels
void drawChamber(MaterialId* ws, int level, i64vec3 origin, const CaveChamber& c, const ChamberStyle& m, const MaterialId rock[3], const MaterialRegistry& mats);

} // namespace vox
