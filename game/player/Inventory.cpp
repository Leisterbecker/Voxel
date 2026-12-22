#include "Inventory.hpp"

#include <algorithm>

namespace game::player {

namespace {
int stackLimit(const ItemLibrary& items, const std::string& id) {
    const ItemDef* d = items.find(id);
    return d ? std::max(1, d->stack) : 64;
}
} // namespace

int Inventory::add(const ItemLibrary& items, const std::string& id, int n, const std::string& tag) {
    const int limit = stackLimit(items, id);
    for (ItemStack& s : slots) {
        if (n <= 0) break;
        if (s.empty() || s.id != id || s.tag != tag) continue;
        const int k = std::min(n, limit - s.count);
        s.count += std::max(k, 0);
        n -= std::max(k, 0);
    }
    for (ItemStack& s : slots) {
        if (n <= 0) break;
        if (!s.empty()) continue;
        const int k = std::min(n, limit);
        s = {id, k, tag};
        n -= k;
    }
    return n;
}

int Inventory::remove(const std::string& id, int n, const std::string& tag) {
    int removed = 0;
    for (auto it = slots.rbegin(); it != slots.rend() && removed < n; ++it) {
        if (it->empty() || it->id != id || it->tag != tag) continue;
        const int k = std::min(n - removed, it->count);
        it->count -= k;
        removed += k;
        if (it->count <= 0) *it = {};
    }
    return removed;
}

int Inventory::count(const std::string& id, const std::string& tag) const {
    int c = 0;
    for (const ItemStack& s : slots)
        if (!s.empty() && s.id == id && s.tag == tag) c += s.count;
    return c;
}

int Inventory::usedSlots() const {
    return static_cast<int>(std::count_if(slots.begin(), slots.end(), [](const ItemStack& s) { return !s.empty(); }));
}

std::string stackName(const ItemLibrary& items, const ItemStack& s) {
    const ItemDef* d = items.find(s.id);
    std::string n = d ? d->name : s.id;
    if (!s.tag.empty()) n += " (" + s.tag + ")";
    return n;
}

} // namespace game::player
