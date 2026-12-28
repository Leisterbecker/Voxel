#pragma once
// Wonders (D-H17): large, rare, named places under the earth. One at most per cell of a coarse grid. A wonder brings a cave
// of its own (a CaveForm, so noise caves, rivers and the net of passages know about it) and a building that is drawn into
// the finished chunk, a pure function of the position. Data: assets/caves.json "wonders".
//
// Dwarven bridge: a gorge, a great arch across it, a forecourt in the rock at both ends. Behind the forecourt on the +t
// side stands the gate with a pillared hall, behind the other one a plain road tunnel; both end in natural caves.
#include "core/Types.hpp"
#include "world/Materials.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

namespace vox {

struct CaveForm;

// Root heart (D-H18, RootHeart.cpp): the stock of an ancient tree in a domed hall, glowing sap, a chamber with the heart.
struct RootPiece { // piece of a root in the wonder's frame
    enum class Kind : u8 { Root, Guide, Hair, Shard };
    vec3 a, b;
    float ra, rb;  // radii at both ends
    float s;       // length of the root up to `a`
    vec3 side;     // across the plane the root bends in
    Kind kind = Kind::Root;
    u32 id = 0;
};

// Lengths along the bridge, from the edge of the gorge (voxels).
struct BridgePlan {
    static constexpr float COURT = 70.0f, WALL = 18.0f;  // depth of a forecourt, thickness of the wall behind it
    static constexpr float HALL = 200.0f, ROAD = 90.0f;  // pillared hall behind the gate, tunnel on the other side
    static constexpr float ROOM = 24.0f;                 // from the end of either one to the middle of the cave there
};

struct Wonder {
    enum class Kind : u8 { Bridge, RootHeart, MirrorLake, TitanHand, Shrine, Forge } kind = Kind::Bridge;
    dvec3 origin{0.0};       // middle of the bridge at the height of the forecourts
    dvec3 lo{0.0}, hi{0.0};  // everything, cave included
    vec2 along{1.0f, 0.0f};  // direction (x, z) of the bridge, towards the gate; a multiple of 90 degrees
    float gap = 130.0f;      // half width of the gorge
    int style = 0;
    float bite = 0.0f, biteAt = 0.0f, biteSide = 1.0f; // radius of the piece that broke out of the deck (0 = whole), where
    u32 broken = 0;          // bit per statue: lost its head
    float heart = 0.0f, door = 0.0f, turn = 1.0f; // root heart: height of the middle of the stock, angle of its door, sense of the winding root
    std::vector<RootPiece> roots; // also trunk, boughs and hanging strands of the tree in a mirror lake
    std::vector<vec4> leaves;     // its clusters of leaves: middle, radius
    struct Stamp { // structure in it (D-H32)
        int structure = 0, variant = 0, rotation = 0;
        i64vec3 anchor{0};
    };
    std::vector<Stamp> stamps;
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

struct RootStyle {
    MaterialId bark, barkDark, wood, woodDark, moss, hair, sap, sapFall;
    float weight = 1.0f;
};

// Mirror lake (D-H19, MirrorLake.cpp): a still lake in a wide hall, an island with a single white tree.
struct MirrorPlan {
    static constexpr float LEVEL = -4.0f; // of the water below the shore; a multiple of 4: the same height on all levels
    static constexpr float DEEP = 46.0f;  // of the basin
};

struct LakeStyle {
    MaterialId water, shore, bed, rock, turf, stone, bark, barkDark, leaf, leafDim, petal;
    float weight = 1.0f;
};

// Titan's hand (D-H20, TitanHand.cpp): a petrified hand rises out of the floor, a stair leads to the garden in its palm.
struct HandStyle {
    MaterialId stone, dark, vein, nail, moss, ring, rune, paving;                         // the hand and the stair
    MaterialId soil, turf, water, fern, fernDark, flower[3], bark, leaf, leafLight, leafDark, fruit, vine, vineLeaf, vineLeafLight, light; // the garden and the crystals that light it
    float weight = 1.0f;
};

// Dwarven forge at a lava lake (D-H33, DwarfForge.cpp).
struct ForgePlan {
    static constexpr float LEVEL = -24.0f; // of the lava below the pavement; a multiple of 4: the same height on all levels
    static constexpr float DEEP = 40.0f;
};
struct ForgeStyle {
    WonderStyle dwarf; // masonry, statues, lamps, runes
    MaterialId beard; // of the face
    MaterialId lava, fall, shore, magma, ember, heat, iron, steel, edge, coal, ash, slag, slagRed, wood, leather, water;
    MaterialId bar[3]; // of the stacks beside the hearths
};

struct WonderSettings { // caves.json "wonders", lengths in voxels
    double cell = 0.0;  // 0 = none
    float chance = 0.0f;
    vec2 depth{0.0f}, gap{0.0f}, length{0.0f}, deck{0.0f}; // of the bridge below the ground; gorge: half width, half length, depth below the bridge
    float damaged = 0.5f, sky = 1.0f; // chances
    std::vector<WonderStyle> styles;
    std::vector<std::string> first, second; // parts of the names
    std::string label;
    struct {
        float share = 0.0f; // of the cells without a bridge
        vec2 depth{0.0f}, radius{0.0f};
        std::vector<RootStyle> styles;
        std::vector<std::string> first, second; // parts of the names
        std::string label;
    } root;
    struct {
        float share = 0.0f; // of the cells without a bridge and without a root heart
        vec2 depth{0.0f}, radius{0.0f}, height{0.0f};
        std::vector<LakeStyle> styles;
        std::vector<std::string> first, second;
        std::string label;
    } lake;
    struct {
        float share = 0.0f; // of the cells without any of the others
        vec2 depth{0.0f}, radius{0.0f}, height{0.0f};
        std::vector<HandStyle> styles;
        std::vector<std::string> first, second;
        std::string label;
    } hand;
    struct { // in the lava belt, cells of its own: independent of the others
        float share = 0.0f, roof = 0.0f; // of all cells; least depth of its ceiling
        vec2 radius{0.0f}, height{0.0f};
        std::vector<ForgeStyle> styles;
        std::vector<std::string> first, second;
        std::string label;
    } forge;
};

// Root heart: layout, drawing into a chunk, a spot on the winding root (t = 0 floor .. 1 door), whether a point is inside.
class MaterialRegistry;
void layRootHeart(Wonder& w, const CaveForm& f);
void drawRootHeart(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const RootStyle& m, const MaterialRegistry& mats);
dvec3 rootHeartSpot(const Wonder& w, float t);
bool rootHeartInside(const Wonder& w, vec3 p);

// Mirror lake: ground of the hall (for CaveForms.cpp), layout, drawing, a spot on the stepping stones (t = 0 shore .. 1 island).
float hallRadius(const CaveForm& f, float angle); // of the domes of both halls
float mirrorLakeFloor(const CaveForm& f, vec3 q, float& past);
void layMirrorLake(Wonder& w, const CaveForm& f);
void drawMirrorLake(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const LakeStyle& m, const MaterialRegistry& mats);
dvec3 mirrorLakeSpot(const Wonder& w, float t);
dvec3 mirrorLakeStone(const Wonder& w); // bare ground of the island between the roots

// Titan's hand: layout, drawing, a spot on the way up (t = 0 floor .. 0.9 head of the stair .. 1 in the garden).
HandStyle loadHandStyle(const nlohmann::json& j, const MaterialRegistry& mats);
void layTitanHand(Wonder& w, const CaveForm& f);
void drawTitanHand(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const HandStyle& m, const MaterialRegistry& mats);
dvec3 titanHandSpot(const Wonder& w, float t);

// Masonry and carvings of the dwarves, shared by bridge and forge (Wonders.cpp). KEEP (0xFFFF) = nothing there.
namespace dwarf {
MaterialId masonry(vec3 p, const WonderStyle& m, u64 seed);
bool rune(float x, float y, u64 seed);                                          // a row of runes along x, y 0..9
MaterialId statue(vec3 q, const WonderStyle& m, bool headless, u64 seed);       // guardian, looks towards +z
MaterialId lamp(vec3 at, const WonderStyle& m, bool lit);
} // namespace dwarf

// Forge: ground of the hall (for CaveForms.cpp), layout, drawing, a place in its frame, where the portal stone lies.
float forgeFloor(const CaveForm& f, vec3 q, float& past);
ForgeStyle loadForgeStyle(const nlohmann::json& j, const MaterialRegistry& mats);
void layForge(Wonder& w);
void drawForge(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const ForgeStyle& m, const MaterialRegistry& mats);
dvec3 forgeSpot(const Wonder& w, vec3 q);
dvec3 forgeStone(const Wonder& w);

// Portal shrine in a hall of its own (D-H32, CaveShrines.cpp): a gate below a floating ring of stones.
struct ShrineHallStyle {
    std::string name;
    MaterialId stone, dark, light, crystal, glow, rune, lamp, moss; // masonry, crystals at the walls, runes, the core above the gate
    int gates[3] = {-1, -1, -1};                                    // structure per number of sockets
    std::vector<int> biomes;                                        // underground biomes it belongs to; none = everywhere else
    float mossy = 0.0f;
};
struct CaveShrineSettings { // caves.json "shrines", lengths in voxels
    std::string label;
    std::string prefix;                     // of the names
    std::vector<std::string> first, second;
    std::vector<ShrineHallStyle> styles;
    double cell = 0.0;                      // of the planet, 0 = none
    int cells = 0, candidates = 0;          // per axis; places tried per cell
    float land = 0.0f;                      // least height of the land above it (m)
    dvec2 start{0.0};                       // distance of the first one from the start
    vec2 depth{0.0f}, radius{0.0f}, height{0.0f};
    int offering = -1;                      // kind of place where stones lie, share of them
    float offerings = 0.0f;
    u64 permA = 1, permB = 0;               // number of a cell -> its name
};
void drawShrineHall(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const ShrineHallStyle& m, const MaterialRegistry& mats);

struct WonderInfo { // for tools and the map
    dvec3 position{0.0};
    dvec3 entry{0.0}; // where to stand to see it: feet, before the head of the bridge
    std::string label;
    const Wonder* wonder = nullptr;
};

} // namespace vox
