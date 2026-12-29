#pragma once
// Smugglers' cave (D-H24): the hall of some sea grottoes has a jetty, stored goods on its shore and a hidden second way
// out, a passage cut into the rock with a ladder up to a hollow between boulders on the land.
//
// Laid out by the builder of the sea caves (SeaCaves.cpp), which also cuts the passage; this part places and draws what
// people built. Frame of the props: x along `u`, y up, z across, origin `at` (voxels, relative to the origin of the cave).
#include "core/Hash.hpp"
#include "core/Types.hpp"
#include "world/Materials.hpp"

#include <functional>
#include <string>
#include <vector>

namespace vox {

struct HideoutMaterials {
    MaterialId plank, plankWet, timber, cloth, sack, rope, iron, ironDark, lamp, coin, straw, bottle, map, sand, moss, ivy, ladder, tar;
};
struct HideoutSettings {
    float chance = 0.0f;                // of the grottoes that have room for it
    vec2 temperature{-1e9f, 1e9f};      // deg C of the sea
    std::string label;
    HideoutMaterials m;
};

struct SeaHideout {
    static constexpr float TERRACE = 9.0f; // height of the shore and of the jetty above the sea
    struct Prop {
        enum class Type : u8 { Ground, Jetty, Boat, Barrel, BarrelPile, Crate, Sacks, Rope, Table, Chest, Hammock, Crane, Lantern, Frame, Curtain, Ladder, Boulders } type;
        vec3 at{0.0f};
        vec2 u{1.0f, 0.0f};
        vec3 size{0.0f};  // depends on the type
        u64 seed = 0;
        float reach = 0.0f;
    };
    // The hall it lies in: centre at sea level, direction of its length, half length, half width, height.
    vec3 centre{0.0f};
    vec2 u{1.0f, 0.0f};
    float ra = 0.0f, rb = 0.0f, up = 0.0f;
    float edge = 0.0f;       // along `u`: where the flat shore begins
    float pier = 0.0f;       // across: middle of the jetty
    float pierLength = 0.0f; // from the edge towards the sea
    vec3 exit{0.0f};         // on the ground above the ladder
    vec2 exitU{1.0f, 0.0f};  // the way out between the boulders
    u64 seed = 0;
    int rock = -1;           // province of the boulders
    std::vector<Prop> props;

    vec3 place(float along, float across, float y) const { return centre + vec3(u.x * along - u.y * across, y, u.y * along + u.x * across); }
    vec2 local(vec3 p) const { return {(p.x - centre.x) * u.x + (p.z - centre.z) * u.y, (p.z - centre.z) * u.x - (p.x - centre.x) * u.y}; }
    bool inside(float along, float across, float y, float k) const { // of the plain hall
        return glm::length(vec3(along / ra, y / up, across / rb)) < k;
    }
    // Jetty, boat and goods; `door`: direction of the passage as seen from the hall (across per along).
    void furnish(Rng& rng, float doorSlope);
    void draw(MaterialId* ws, vec3 base, float step, const HideoutMaterials& m, const MaterialId* rock, const MaterialRegistry& mats, float flood, MaterialId water) const;
};

} // namespace vox
