#pragma once
// Mining and building in survival mode (D-P6): material groups from assets/mining.json, what one bite of a dig
// yields, how long it takes with the tool in hand, and the hotbar (the first 9 inventory slots). Pure logic: the
// world is read through a voxel lookup, Game applies the edit (World::editSphere).
#include "Inventory.hpp"
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <functional>
#include <string>
#include <vector>

namespace vox {
class MaterialRegistry;
}

namespace game::player {

using namespace vox;

struct MiningGroup {
    std::string id, name;
    std::vector<std::string> sounds; // acoustic categories of materials.json
    std::vector<MaterialId> materials; // belong here whatever they sound like (ores, D-H25)
    MaterialId material = 0;         // built with this (0 = not buildable)
    float hardness = 1.0f;           // seconds per bite with the right tool at digSpeed 1
    std::string tool;                // items.json id of the right tool
    std::string itemId() const { return "block_" + id; }
};

class MiningRules {
public:
    // Builds the group table for all materials; adds one item ("block_<id>", kind "block") per group to `items`.
    void load(const nlohmann::json& j, const MaterialRegistry& materials, ItemLibrary& items);
    const std::vector<MiningGroup>& groups() const { return groups_; }
    // Group of a material, -1 = cannot be mined (liquids, unknown).
    int groupOf(MaterialId m) const { return m < groupOfMaterial_.size() ? groupOfMaterial_[m] : -1; }
    const MiningGroup* groupByItem(const std::string& itemId) const;
    // Seconds per bite on material `m` with tool `tool` ("" = bare hand) of dig speed `digSpeed`.
    float biteSeconds(MaterialId m, const std::string& tool, float digSpeed) const;
    float digRadius = 0.16f; // m
    int stack = 999;

    // Voxels a sphere edit would change (same test as World::editSphere: voxel centers within the radius, loaded
    // chunks only). Digging: every non-air voxel, counted per group (-1 = no group, e.g. water). Building: voxels
    // that are air, plants or liquid (they become the material).
    using VoxelAt = std::function<MaterialId(i64vec3 p, bool& loaded)>;
    static void sphere(dvec3 center, double radius, const std::function<void(i64vec3)>& fn);
    std::vector<int> digYield(dvec3 center, double radius, const VoxelAt& at) const; // count per group
    int buildCost(dvec3 center, double radius, const VoxelAt& at, const MaterialRegistry& materials) const;

private:
    std::vector<MiningGroup> groups_;
    std::vector<int> groupOfMaterial_;
    float hand_ = 0.3f, wrongTool_ = 0.5f;
    const ItemLibrary* items_ = nullptr;
};

} // namespace game::player
