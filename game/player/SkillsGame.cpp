// Game side of the skills (D-P8): experience from mining, building, walking and swimming (survival only), rank-up
// messages, bonuses on movement, the skills list in the inventory window, console commands.
#include "../Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <imgui.h>

#include <algorithm>
#include <format>

namespace game {

void Game::initSkills() {
    try {
        skills_.load(nlohmann::json::parse(paths::readText(paths::asset("skills.json")), nullptr, true, true), mining_);
        log::info("Faehigkeiten: {}", skills_.skills().size());
    } catch (const std::exception& e) {
        log::error("skills.json: {} (keine Faehigkeiten)", e.what());
    }
    registry_.emplace_or_replace<player::Skills>(player_).xp.assign(skills_.skills().size(), 0.0f);

    Console& c = *console_;
    using Args = Console::Args;
    c.addCommand("skills", "skills | skills give <id> <ep> | skills reset",
                 "Faehigkeiten mit Rang und Erfahrung zeigen, Erfahrung geben (Test) oder alles zuruecksetzen",
                 [this](const Args& a) {
                     auto& sk = registry_.get<player::Skills>(player_);
                     if (a.size() >= 4 && a[1] == "give") {
                         const int i = skills_.find(a[2]);
                         if (i < 0) {
                             log::error("Unbekannte Faehigkeit {}", a[2]);
                             return;
                         }
                         awardSkill(i, std::stof(a[3]));
                     } else if (a.size() >= 2 && a[1] == "reset") {
                         sk.xp.assign(skills_.skills().size(), 0.0f);
                     }
                     sk.xp.resize(skills_.skills().size(), 0.0f);
                     for (size_t i = 0; i < skills_.skills().size(); ++i) {
                         const float xp = sk.xp[i];
                         const int r = skills_.rank(xp);
                         log::info("  {:12} Rang {:2} {:16} {:7.1f} EP ({:3.0f} %)", skills_.skills()[i].name, r, skills_.rankName(r), xp,
                                   skills_.progress(xp) * 100.0f);
                     }
                     log::info("Boni: Gehen x{:.3f}, Schwimmen x{:.3f}, Bauen spart {:.0f} %", skills_.walkFactor(sk), skills_.swimFactor(sk),
                               skills_.buildSaving(sk) * 100.0f);
                 });
}

void Game::awardSkill(int skill, float amount) {
    if (skill < 0) return;
    if (const auto up = skills_.award(registry_.get<player::Skills>(player_), skill, amount))
        interaction_.notify(std::format("{} steigt auf Rang {} ({}).", skills_.skills()[skill].name, *up, skills_.rankName(*up)), 4.0f);
}

void Game::gainMiningXp(const std::vector<int>& yield) {
    for (size_t i = 0; i < skills_.skills().size(); ++i) {
        float xp = 0.0f;
        const auto& per = skills_.skills()[i].mineXp;
        for (size_t g = 0; g < yield.size() && g < per.size(); ++g) xp += per[g] * static_cast<float>(yield[g]);
        awardSkill(static_cast<int>(i), xp);
    }
}

void Game::gainBuildXp(int voxels) {
    for (size_t i = 0; i < skills_.skills().size(); ++i)
        awardSkill(static_cast<int>(i), skills_.skills()[i].buildXp * static_cast<float>(voxels));
}

// After PlayerSystem::control, before the physics step: practice makes walking and swimming faster.
void Game::applySkillBonuses() {
    auto& loco = registry_.get<Locomotion>(player_);
    loco.liquidSpeed = Locomotion{}.liquidSpeed;
    if (!survivalMode() || loco.mode != Locomotion::Mode::Walk) return;
    const auto& sk = registry_.get<player::Skills>(player_);
    loco.wish *= static_cast<double>(skills_.walkFactor(sk));
    loco.liquidSpeed = Locomotion{}.liquidSpeed * skills_.swimFactor(sk) / skills_.walkFactor(sk); // in water only the swim bonus
}

// After the physics step: distance on foot and in the water.
void Game::trackMovementXp() {
    const auto& body = registry_.get<CharacterBody>(player_);
    const dvec3 p = body.position;
    const dvec3 d = p - lastSkillPos_;
    lastSkillPos_ = p;
    const double meters = glm::length(dvec2(d.x, d.z)) * voxelSize_;
    if (!survivalMode() || meters > 5.0 || meters <= 0.0) return; // teleports and standing still
    const auto& pc = registry_.get<PlayerControl>(player_);
    if (pc.flying) return;
    for (size_t i = 0; i < skills_.skills().size(); ++i) {
        const auto& s = skills_.skills()[i];
        const float xp = body.inLiquid ? s.swimXp : (body.onGround ? s.walkXp : 0.0f);
        awardSkill(static_cast<int>(i), xp * static_cast<float>(meters));
    }
}

void Game::drawSkills() {
    if (skills_.skills().empty()) return;
    const auto& sk = registry_.get<player::Skills>(player_);
    ImGui::SeparatorText("Fähigkeiten");
    for (size_t i = 0; i < skills_.skills().size(); ++i) {
        const float xp = i < sk.xp.size() ? sk.xp[i] : 0.0f;
        const int r = skills_.rank(xp);
        ImGui::TextUnformatted(skills_.skills()[i].name.c_str()); // columns by position: UTF-8 names break printf widths
        ImGui::SameLine(110.0f);
        ImGui::Text("Rang %d", r);
        ImGui::SameLine(175.0f);
        ImGui::TextUnformatted(skills_.rankName(r).c_str());
        ImGui::SameLine(300.0f);
        const std::string over = r >= skills_.maxRank() ? std::string("Höchster Rang") : std::format("{:.0f} / {:.0f} EP", xp, skills_.xpForRank(r + 1));
        ImGui::ProgressBar(skills_.progress(xp), ImVec2(240.0f, 0.0f), over.c_str());
    }
}

} // namespace game
