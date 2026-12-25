#pragma once
// Structure library: every tree, rock, house or ruin the world generator can place.
//
// Structures are defined in assets/structures.json. Each one comes either from a
// procedural generator (baked into N variants at startup) or from a MagicaVoxel .vox
// file. Every variant is stored with a mip chain (one model per level of detail), so
// placing a tree during generation is just a stamp/copy, never a generation routine.
#include "world/Materials.hpp"
#include "world/Site.hpp"
#include "world/VoxelModel.hpp"

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace vox {

struct StructureVariant {
    std::vector<VoxelModel> mips; // index = level of detail
    // Places under limbs and leaves where moss, lichen or lianas may hang (D-H12): first air voxel of the finest model,
    // w = free voxels below it down to the next part of the model or the ground.
    std::vector<glm::i16vec4> hangs;
};

struct Structure {
    std::string id;
    std::vector<StructureVariant> variants;
    int sink = 0;              // voxels the model is lowered into the ground (JSON: meters)
    bool replaceSolid = false; // buildings overwrite terrain, plants only fill air
    float radiusMeters = 0.0f; // horizontal extent from the anchor (for placement queries)
    float sway = 0.0f;         // flexibility in the wind (D-R18): 1 = broadleaf tree, 0 = not at all, < 0 = a building
                               // or rock that also stops the trees next to it (JSON "sway", default by generator)
    bool nearWater = false;
    bool inWater = false, onWater = false; // water plants: grow from the bed / float on the surface
    vec2 waterDepth{0.0f, 1e9f};           // allowed water depth (m) for in/onWater
    int waterBody = 0;                      // 0 any, 1 still (lakes, ponds, bogs), 2 sea, 3 rivers
    float icicles = 0.0f;      // share of the eave columns that carry icicles in frost (D-W26, JSON "icicles")
    float hanging = 0.0f;      // how much hangs from it at a fitting site (D-H12, JSON "hanging", default 1 for trees)
    float maxSlope = 1.15f;    // vegetation placement: max terrain rise per meter (JSON "maxSlope")
    bool localRock = false; // stone, stone_dark, stone_light become the local rock (D-G32)
    bool localGround = false; // grass becomes the surface of the biome at the anchor (turf of burial mounds, D-G35)
    float settle = 0.0f; // m: stands at the lowest ground within this distance (thick boles on slopes, D-G31)
    int keepThin = 3;          // cells of 8 that fill a coarse voxel; 2 keeps thin leaves in the distance (D-G42)
    SiteRule site;             // vegetation placement: preferred site conditions (D-G5, JSON "site")
    // Smaller structures placed around this one (D-G6, JSON "companions"): mushrooms at dead wood, ...
    struct Companion {
        int structure = -1;
        float chance = 1.0f;       // probability of the group (times the companion's site factor)
        ivec2 count{1, 1};         // number of pieces
        vec2 distance{0.3f, 1.0f}; // m from the edge of the host (its radius in the direction is not known: from anchor)
        int maxLevel = 1;          // finest LOD levels only
    };
    std::vector<Companion> companions;
    // Overgrowth (D-G9, JSON "cover"): ivy climbing the open side faces from the ground up, in vertical strands.
    struct Cover {
        MaterialId material = AIR, alt = AIR;
        float amount = 0.0f; // 0..1 share of the faces near the ground
        float height = 0.0f; // voxels above the anchor where it fades out
        vec2 moisture{0.3f, 0.65f}; // site moisture range from none to the full amount (no ivy in dry badlands)
    } cover;
};

class StructureLibrary {
public:
    void load(const nlohmann::json& j, MaterialRegistry& materials, int levels, float voxelSize);

    int index(const std::string& id) const; // -1 if missing
    const Structure& get(int index) const { return structures_[index]; }
    size_t count() const { return structures_.size(); }

private:
    std::vector<Structure> structures_;
    std::unordered_map<std::string, int> byId_;
};

namespace generators {
// Procedural model generators. `params` comes from structures.json (lengths in meters); the model is
// rasterized at `voxelSize`.
VoxelModel generate(const std::string& name, Rng& rng, const MaterialRegistry& mats, const nlohmann::json& params,
                    float voxelSize);
} // namespace generators

} // namespace vox
