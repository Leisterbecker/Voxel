#pragma once
// Skills by doing (D-P8): experience from mining (per material group), building, walking and swimming raises ranks;
// ranks give bonuses (dig speed, material saved when building, walking and swimming speed). Definitions in
// assets/skills.json; the experience is an ECS component on the player entity (D28). Pure logic.
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <optional>
#include <string>
#include <vector>

namespace game::player {

using namespace vox;

class MiningRules;

struct SkillDef {
    std::string id, name;
    std::vector<float> mineXp; // per mining group (index as in MiningRules::groups), 0 = none
    float buildXp = 0.0f, walkXp = 0.0f, swimXp = 0.0f, climbXp = 0.0f; // per voxel placed / meter
    float digSpeed = 0.0f, buildSaving = 0.0f, walkSpeed = 0.0f, swimSpeed = 0.0f; // bonus per rank
    float climbSpeed = 0.0f, climbStamina = 0.0f;                                // bonus per rank (D-P9)
};

// ECS component: experience per skill (index as in SkillBook::skills).
struct Skills {
    std::vector<float> xp;
};

class SkillBook {
public:
    void load(const nlohmann::json& j, const MiningRules& mining); // throws on unknown mining groups
    const std::vector<SkillDef>& skills() const { return skills_; }
    int find(const std::string& id) const; // -1 if unknown

    int rank(float xp) const;
    float xpForRank(int rank) const;  // total experience to reach `rank`
    float progress(float xp) const;   // 0..1 within the current rank (1 at the maximum)
    const std::string& rankName(int rank) const;
    int maxRank() const { return maxRank_; }

    // Adds experience; returns the new rank if it went up.
    std::optional<int> award(Skills& s, int skill, float amount) const;
    // Bonuses from the ranks.
    float digFactor(const Skills& s, int miningGroup) const; // multiplies the dig speed (>= 1)
    float buildSaving(const Skills& s) const;                // share of material saved (0..0.9)
    float walkFactor(const Skills& s) const;
    float swimFactor(const Skills& s) const;
    float climbSpeedFactor(const Skills& s) const;
    float climbStaminaFactor(const Skills& s) const;

private:
    int rankOf(const Skills& s, int i) const { return i < static_cast<int>(s.xp.size()) ? rank(s.xp[i]) : 0; }
    std::vector<SkillDef> skills_;
    std::vector<std::string> rankNames_;
    int maxRank_ = 10;
    float base_ = 150.0f, growth_ = 1.55f;
};

} // namespace game::player
