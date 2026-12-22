#pragma once
// Inventory (D-P4): what a body carries, as stacks of items from assets/items.json. ECS component on the player (later
// also on chests, NPCs, traders). A stack is item id + count + tag; the tag tells items of the same kind apart
// (a portal stone's target shrine) – only stacks with the same id and tag merge. Stack sizes come from items.json
// ("stack", default 1 for tools, 64 for blocks and misc).
#include "Items.hpp"

#include <string>
#include <vector>

namespace game::player {

struct ItemStack {
    std::string id;  // items.json id
    int count = 0;
    std::string tag; // e.g. the target of a portal stone; "" = plain
    bool empty() const { return count <= 0 || id.empty(); }
};

struct Inventory {
    std::vector<ItemStack> slots = std::vector<ItemStack>(24);

    // Adds up to `count` items (fills matching stacks first, then empty slots). Returns how many did not fit.
    int add(const ItemLibrary& items, const std::string& id, int count, const std::string& tag = "");
    // Removes up to `count`; returns how many were removed.
    int remove(const std::string& id, int count, const std::string& tag = "");
    int count(const std::string& id, const std::string& tag = "") const;
    int usedSlots() const;
};

// Display name of a stack: item name, the tag in brackets ("Portalstein (Norden)").
std::string stackName(const ItemLibrary& items, const ItemStack& s);

} // namespace game::player
