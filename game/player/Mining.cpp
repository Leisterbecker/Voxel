#include "Mining.hpp"

#include "world/Materials.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace game::player {

void MiningRules::load(const nlohmann::json& j, const MaterialRegistry& materials, ItemLibrary& items) {
    digRadius = j.value("digRadius", digRadius);
    stack = j.value("stack", stack);
    hand_ = j.value("hand", hand_);
    wrongTool_ = j.value("wrongTool", wrongTool_);
    groups_.clear();
    for (const auto& g : j.at("groups")) {
        MiningGroup m;
        m.id = g.at("id").get<std::string>();
        m.name = g.value("name", m.id);
        m.sounds = g.value("sounds", std::vector<std::string>{});
        for (const std::string& n : g.value("materials", std::vector<std::string>{})) m.materials.push_back(materials.id(n));
        const std::string mat = g.value("material", std::string());
        m.material = mat.empty() ? MaterialId(0) : materials.id(mat); // throws with the name if missing
        m.hardness = std::max(g.value("hardness", m.hardness), 0.01f);
        m.tool = g.value("tool", std::string());
        groups_.push_back(std::move(m));
    }
    auto index = [&](const std::string& id) {
        for (size_t i = 0; i < groups_.size(); ++i)
            if (groups_[i].id == id) return static_cast<int>(i);
        if (!id.empty()) throw std::runtime_error("mining.json: unbekannte Gruppe " + id);
        return -1;
    };
    const int fallbackSolid = index(j.value("fallbackSolid", std::string())), fallbackPlant = index(j.value("fallbackPlant", std::string()));
    groupOfMaterial_.assign(materials.count(), -1);
    for (size_t m = 1; m < materials.count(); ++m) {
        const MaterialId id = static_cast<MaterialId>(m);
        if (materials.isLiquid(id)) continue;
        if (materials.isPlant(id)) { // plants are plants, whatever they sound like (grass blades sound like "grass")
            groupOfMaterial_[m] = fallbackPlant;
            continue;
        }
        const std::string& snd = materials.get(id).acoustic;
        int g = -1;
        for (size_t i = 0; i < groups_.size() && g < 0; ++i)
            if (std::find(groups_[i].materials.begin(), groups_[i].materials.end(), id) != groups_[i].materials.end()) g = static_cast<int>(i);
        for (size_t i = 0; i < groups_.size() && g < 0; ++i)
            if (std::find(groups_[i].sounds.begin(), groups_[i].sounds.end(), snd) != groups_[i].sounds.end()) g = static_cast<int>(i);
        if (g < 0 && snd.empty()) g = fallbackSolid;
        groupOfMaterial_[m] = g;
    }
    // One item per group: the unit of mined material.
    for (const MiningGroup& g : groups_) {
        ItemDef it;
        it.id = g.itemId();
        it.name = g.name;
        it.kind = "block";
        it.stack = stack;
        items.add(std::move(it));
    }
    items_ = &items;
}

const MiningGroup* MiningRules::groupByItem(const std::string& itemId) const {
    for (const MiningGroup& g : groups_)
        if (g.itemId() == itemId) return &g;
    return nullptr;
}

float MiningRules::biteSeconds(MaterialId m, const std::string& tool, float digSpeed) const {
    const int g = groupOf(m);
    if (g < 0) return INFINITY;
    const MiningGroup& grp = groups_[g];
    const float speed = tool.empty() ? hand_ : (tool == grp.tool ? std::max(digSpeed, 0.01f) : wrongTool_ * std::max(digSpeed, 0.01f));
    return grp.hardness / speed;
}

void MiningRules::sphere(dvec3 center, double radius, const std::function<void(i64vec3)>& fn) {
    const i64vec3 lo = floorToVoxel(center - dvec3(radius)), hi = floorToVoxel(center + dvec3(radius));
    for (i64 z = lo.z; z <= hi.z; ++z)
        for (i64 y = lo.y; y <= hi.y; ++y)
            for (i64 x = lo.x; x <= hi.x; ++x)
                if (glm::length(dvec3(x, y, z) + 0.5 - center) <= radius) fn(i64vec3(x, y, z));
}

std::vector<int> MiningRules::digYield(dvec3 center, double radius, const VoxelAt& at) const {
    std::vector<int> out(groups_.size(), 0);
    sphere(center, radius, [&](i64vec3 p) {
        bool loaded = false;
        const MaterialId m = at(p, loaded);
        if (!loaded || m == 0) return;
        const int g = groupOf(m);
        if (g >= 0) ++out[g];
    });
    return out;
}

int MiningRules::buildCost(dvec3 center, double radius, const VoxelAt& at, const MaterialRegistry& materials) const {
    int n = 0;
    sphere(center, radius, [&](i64vec3 p) {
        bool loaded = false;
        const MaterialId m = at(p, loaded);
        if (loaded && (m == 0 || materials.isPlant(m) || materials.isLiquid(m))) ++n;
    });
    return n;
}

} // namespace game::player
