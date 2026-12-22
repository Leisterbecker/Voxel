#pragma once
// The chasm ("Schlund", D-H11): a gigantic hole in the surface, about 1 km wide and several km deep. Two on the planet.
// Its wall is a distance field (lobes, ledges with overhangs, a path winding down), divided by depth into zones with
// their own rock, ledges and contents: hanging forest, the lava belt cut open, terraces of giant mushrooms, crystal thorns,
// a lightless sea. Contents are placed pieces (roots, caps, spikes, falls, ribs ...) and trees, listed once per site.
//
// Unlike caves it exists at every level of detail, so it can be seen from afar. Data in assets/caves.json ("chasm").
#include "core/Types.hpp"
#include "world/Materials.hpp"

#include <nlohmann/json_fwd.hpp>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace vox {

class Chasms {
public:
    struct Piece {
        enum class Type : u8 { Rope, Cap, Spike, Fall, Island } type = Type::Rope;
        vec3 a{0.0f}, b{0.0f};          // relative to the site (voxels): ends; Cap, Island: centre and (size, height, unused)
        float ra = 0.0f, rb = 0.0f;     // radius at a and b
        std::array<MaterialId, 3> m{AIR, AIR, AIR};
        i8 zone = -1;                   // Island: a terrace grown out of the wall in the rock of this zone
        u64 seed = 0;
        vec3 lo{0.0f}, hi{0.0f};
    };
    struct Tree {
        int structure = 0;
        vec3 at{0.0f};
        u64 seed = 0;
    };
    struct Kind { // contents of a zone, caves.json chasm.zones[].pieces
        std::string type;
        int count = 0;
        vec2 length{0.0f}, radius{0.0f}; // voxels
        std::array<MaterialId, 3> m{AIR, AIR, AIR};
        std::vector<int> structures;
    };
    struct Zone {
        std::string name, label;
        float to = 0.0f;       // lower end (voxels below the rim)
        float radius = 1.0f;   // factor on the site's radius
        float ledge = 0.0f, every = 400.0f; // widest ledge, distance between them (voxels)
        std::vector<MaterialId> layers;     // rock in bands
        float thickness = 40.0f;
        std::array<MaterialId, 3> hang{AIR, AIR, AIR}; // lianas, moss curtains, silk below whatever juts out: stem, second, leaves
        vec2 hangLength{0.0f};
        float hangShare = 0.0f;
        MaterialId floor = AIR, floorAlt = AIR, accent = AIR, blade = AIR; // on ledges, veins in the wall, tufts
        float accentShare = 0.0f;
        std::vector<Kind> pieces;
    };
    struct Mouth { // opening in the wall: a tunnel with a level floor that widens into a hall; caves join in where they meet it
        vec3 a{0.0f}, b{0.0f}, hall{0.0f}; // axis from inside the hole to the hall's centre, half-size of the hall
        float ra = 0.0f, rb = 0.0f;
        vec3 lo{0.0f}, hi{0.0f};
    };
    struct Site {
        std::string name;
        dvec3 center{0.0}; // y = height of the rim
        float radius = 5000.0f, depth = 40000.0f;
        u64 seed = 0;
        std::vector<Piece> pieces;
        std::vector<Tree> trees;
        std::vector<Mouth> mouths;
        std::unordered_map<u64, std::vector<u32>> mouthCells;
        std::unordered_map<u64, std::vector<u32>> cells; // piece index, trees from pieces.size() on
    };

    using StructureIndex = std::function<int(const std::string&)>;
    void load(const nlohmann::json& j, const MaterialRegistry& mats, const StructureIndex& structure, float voxelSize);
    // `groundAt`: height of the untouched ground, `suits`: may a chasm be at (x, z)? Coordinates in level-0 voxels.
    void place(u64 seed, double extent, const std::function<float(double, double)>& groundAt, const std::function<bool(double, double)>& suits);

    const std::vector<Site>& sites() const { return sites_; }
    const std::vector<Zone>& zones() const { return zones_; }
    float mist() const { return mist_; } // density of the wisps in the hole (1/m)
    const Site* near(double x, double z, double margin) const; // site whose rim is within `margin` (voxels), or that contains (x, z)
    float rimDistance(double x, double z) const;                // voxels outside the opening at the surface, < 0 inside; 1e9 if far
    float lift(double x, double z) const;                       // gentle swell around the hole that turns rivers away
    const Zone* zoneAt(dvec3 p) const;                          // zone at a position inside the hole or its wall
    bool touches(i64vec3 origin, int extent) const;

    enum class Fill { None, Open, Wall }; // not touched; nothing but air and pieces; wall in this chunk
    Fill classify(i64vec3 origin, int extent, bool& empty) const; // empty: Open without any piece
    void carve(MaterialId* ws, int level, i64vec3 origin, const MaterialRegistry& mats) const;
    void draw(MaterialId* ws, int level, i64vec3 origin, const MaterialRegistry& mats, std::vector<const Tree*>& trees) const;
    float pathRadius(const Site& s, float depth, float turn) const; // wall side of the path (voxels; turn in radians)
    void finish(MaterialId* ws, int level, i64vec3 origin, const MaterialRegistry& mats) const; // after the trees: keeps the path free
    float air(const Site& s, vec3 p) const; // > 0 inside the hole (voxels)

private:
    struct Wall {
        float radius;  // without ledges
        float ledge;   // width of the ledge at this depth
    };
    Wall wallAt(const Site& s, float depth, vec2 dir, vec3 p) const;
    void profile(float depth, float& radius, float& ledge, float& every, int& zone) const;
    float ledgePhase(const Site& s, float depth, vec2 dir, float every, int zone, int& band) const; // voxels below the ledge's top
    float ledgeWidth(const Site& s, vec2 dir, int band, int zone) const;
    float mouthAir(const Site& s, vec3 p) const; // > 0 inside a side opening
    void openMouths(Site& s) const;
    float smoothRadius(const Site& s, float depth, vec2 dir) const; // the wall without its roughness
    bool path(const Site& s, vec3 q, float& below, float& in) const; // near the path: voxels below its floor (< 0: above), in from the wall
    void furnish(Site& s) const;
    MaterialId rock(const Site& s, const Zone& z, vec3 q) const;
    bool onPath(const Site& s, vec3 q) const;   // headroom above the winding path
    bool pathBody(const Site& s, vec3 q) const; // the rock that carries it
    static float islandTop(const Piece& p, vec3 r, float& d);
    void index(Site& s) const;

    float voxel_ = 0.1f, mist_ = 0.01f;
    int count_ = 0;
    vec2 radius_{4500.0f, 5500.0f};
    float depth_ = 40000.0f, sea_ = 0.0f, path_ = 50.0f, pathPitch_ = 3000.0f, lift_ = 120.0f, liftWidth_ = 2500.0f;
    std::vector<std::string> names_;
    std::vector<Zone> zones_;
    MaterialId water_ = AIR, pathMat_ = AIR;
    std::vector<Site> sites_;
};

} // namespace vox
