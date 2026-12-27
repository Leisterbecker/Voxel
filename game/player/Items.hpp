#pragma once
// Items (D-P2): data-driven objects the player can hold (later: carry in the inventory). Each item is a small voxel
// model built at load time from simple shapes in assets/items.json (boxes and tapered rods, meters, relative to the
// grip point where the hand holds it) with its own palette and voxel size, like the creature parts (D-C2).
//
// Item space: the handle runs along +y from the grip, the working end (pick, blade) points to -z.
#include "core/Types.hpp"
#include "world/VoxelModel.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

namespace vox {
class MaterialRegistry;
}

namespace game::player {

using namespace vox;

struct ItemDef {
    std::string id, name;
    std::string kind = "tool"; // tool | block | misc
    float voxel = 0.0125f;     // m per model voxel
    std::vector<vec3> palette{vec3(0)}; // linear RGB, index 0 = empty
    VoxelModel model;          // palette indices, anchor = grip point
    vec3 hold{-60.0f, 0.0f, 0.0f}; // rotation in the hand (degrees: pitch, yaw, roll) on top of "handle up"
    float digSpeed = 1.0f;     // later: mining speed factor (inventory/skills)
    int stack = 1;             // items per inventory slot ("stack"; default 1 for tools and props, 64 otherwise)
    std::vector<std::string> base{"vox_default"}; // per palette index: material the color is based on ("glow": emissive, D-P10)
    // Clothing (D-P10, "wear"): slot head | body | hands | feet ("" = not worn), warmth in clo, share of rain it keeps
    // off, and the body colors it replaces (names as in player.json: hair, tunic, tunicTrim, trousers, belt, boots, hands).
    struct Wear {
        std::string slot;
        float clo = 0.0f, waterproof = 0.0f;
        std::vector<std::pair<std::string, vec3>> look;
    } wear;
};

class ItemLibrary {
public:
    void load(const nlohmann::json& itemsJson); // throws with the item id on errors
    const ItemDef* find(const std::string& id) const;
    const std::vector<ItemDef>& items() const { return items_; }
    // Adds (or replaces) an item made in code, e.g. the material units of mining (D-P6). Call before taking pointers.
    void add(ItemDef item);
    // Palette colors as extra materials, before the material table goes to the GPU (same order every load).
    static void addMaterials(MaterialRegistry& materials, const nlohmann::json& itemsJson);
    // The model with material ids instead of palette indices (for the renderer).
    static VoxelModel toMaterials(const ItemDef& item, MaterialRegistry& materials);

private:
    std::vector<ItemDef> items_;
};

} // namespace game::player
