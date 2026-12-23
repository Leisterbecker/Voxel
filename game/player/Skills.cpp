#include "Skills.hpp"

#include "Mining.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace game::player {

void SkillBook::load(const nlohmann::json& j, const MiningRules& mining) {
    if (j.contains("ranks")) {
        const auto& r = j.at("ranks");
        maxRank_ = std::max(r.value("max", maxRank_), 1);
        base_ = std::max(r.value("base", base_), 1.0f);
        growth_ = std::max(r.value("growth", growth_), 1.0f);
    }
    rankNames_ = j.value("rankNames", std::vector<std::string>{});
    skills_.clear();
    const auto& groups = mining.groups();
    for (const auto& e : j.at("skills")) {
        SkillDef s;
        s.id = e.at("id").get<std::string>();
        s.name = e.value("name", s.id);
        s.mineXp.assign(groups.size(), 0.0f);
        if (e.contains("xp")) {
            const auto& x = e.at("xp");
            if (x.contains("mine"))
                for (const auto& [gid, v] : x.at("mine").items()) {
                    const auto it = std::find_if(groups.begin(), groups.end(), [&](const MiningGroup& g) { return g.id == gid; });
                    if (it == groups.end()) throw std::runtime_error("skills.json: " + s.id + ": unbekannte Gruppe " + gid);
                    s.mineXp[it - groups.begin()] = v.get<float>();
                }
            s.buildXp = x.value("build", 0.0f);
            s.walkXp = x.value("walk", 0.0f);
            s.swimXp = x.value("swim", 0.0f);
            s.climbXp = x.value("climb", 0.0f);
        }
        if (e.contains("bonus")) {
            const auto& b = e.at("bonus");
            s.digSpeed = b.value("digSpeed", 0.0f);
            s.buildSaving = b.value("buildSaving", 0.0f);
            s.walkSpeed = b.value("walkSpeed", 0.0f);
            s.swimSpeed = b.value("swimSpeed", 0.0f);
            s.climbSpeed = b.value("climbSpeed", 0.0f);
            s.climbStamina = b.value("climbStamina", 0.0f);
        }
        skills_.push_back(std::move(s));
    }
}

int SkillBook::find(const std::string& id) const {
    for (size_t i = 0; i < skills_.size(); ++i)
        if (skills_[i].id == id) return static_cast<int>(i);
    return -1;
}

float SkillBook::xpForRank(int rank) const {
    if (rank <= 0) return 0.0f;
    if (growth_ <= 1.0001f) return base_ * static_cast<float>(rank);
    return base_ * (std::pow(growth_, static_cast<float>(rank)) - 1.0f) / (growth_ - 1.0f);
}

int SkillBook::rank(float xp) const {
    int r = 0;
    while (r < maxRank_ && xp >= xpForRank(r + 1)) ++r;
    return r;
}

float SkillBook::progress(float xp) const {
    const int r = rank(xp);
    if (r >= maxRank_) return 1.0f;
    const float lo = xpForRank(r), hi = xpForRank(r + 1);
    return std::clamp((xp - lo) / (hi - lo), 0.0f, 1.0f);
}

const std::string& SkillBook::rankName(int rank) const {
    static const std::string none;
    if (rankNames_.empty()) return none;
    return rankNames_[std::clamp(rank, 0, static_cast<int>(rankNames_.size()) - 1)];
}

std::optional<int> SkillBook::award(Skills& s, int skill, float amount) const {
    if (skill < 0 || skill >= static_cast<int>(skills_.size()) || amount <= 0.0f) return std::nullopt;
    if (s.xp.size() < skills_.size()) s.xp.resize(skills_.size(), 0.0f);
    const int before = rank(s.xp[skill]);
    s.xp[skill] += amount;
    const int after = rank(s.xp[skill]);
    if (after > before) return after;
    return std::nullopt;
}

float SkillBook::digFactor(const Skills& s, int g) const {
    float f = 1.0f;
    for (size_t i = 0; i < skills_.size(); ++i)
        if (g >= 0 && g < static_cast<int>(skills_[i].mineXp.size()) && skills_[i].mineXp[g] > 0.0f)
            f += skills_[i].digSpeed * static_cast<float>(rankOf(s, static_cast<int>(i)));
    return f;
}

float SkillBook::buildSaving(const Skills& s) const {
    float f = 0.0f;
    for (size_t i = 0; i < skills_.size(); ++i) f += skills_[i].buildSaving * static_cast<float>(rankOf(s, static_cast<int>(i)));
    return std::clamp(f, 0.0f, 0.9f);
}

float SkillBook::walkFactor(const Skills& s) const {
    float f = 1.0f;
    for (size_t i = 0; i < skills_.size(); ++i) f += skills_[i].walkSpeed * static_cast<float>(rankOf(s, static_cast<int>(i)));
    return f;
}

float SkillBook::swimFactor(const Skills& s) const {
    float f = 1.0f;
    for (size_t i = 0; i < skills_.size(); ++i) f += skills_[i].swimSpeed * static_cast<float>(rankOf(s, static_cast<int>(i)));
    return f;
}

float SkillBook::climbSpeedFactor(const Skills& s) const {
    float f = 1.0f;
    for (size_t i = 0; i < skills_.size(); ++i) f += skills_[i].climbSpeed * static_cast<float>(rankOf(s, static_cast<int>(i)));
    return f;
}

float SkillBook::climbStaminaFactor(const Skills& s) const {
    float f = 1.0f;
    for (size_t i = 0; i < skills_.size(); ++i) f += skills_[i].climbStamina * static_cast<float>(rankOf(s, static_cast<int>(i)));
    return f;
}

} // namespace game::player
