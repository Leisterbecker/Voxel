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
};

struct Structure {
    std::string id;
    std::vector<StructureVariant> variants;
    int sink = 0;              // voxels the model is lowered into the ground (JSON: meters)
    bool replaceSolid = false; // buildings overwrite terrain, plants only fill air
    float radiusMeters = 0.0f; // horizontal extent from the anchor (for placement queries)
    bool nearWater = false;
    bool inWater = false, onWater = false; // water plants: grow from the bed / float on the surface
    vec2 waterDepth{0.0f, 1e9f};           // allowed water depth (m) for in/onWater
    int waterBody = 0;                      // 0 any, 1 still (lakes, ponds, bogs), 2 sea, 3 rivers
    float maxSlope = 1.15f;    // vegetation placement: max terrain rise per meter (JSON "maxSlope")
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
