// Game side of climbing (D-P9): rules, the per-frame step after PlayerSystem::control, experience, stamina bar.
#include "../Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace game {

void Game::initClimbing() {
    try {
        climbRules_.load(nlohmann::json::parse(paths::readText(paths::asset("climbing.json")), nullptr, true, true), *materials_);
    } catch (const std::exception& e) {
        log::error("climbing.json: {} (Standardwerte)", e.what());
    }
    registry_.emplace_or_replace<player::ClimbState>(player_);
    console_->addCommand("climb", "climb", "Zustand des Kletterns (Ausdauer, Wand, Leiter)", [this](const Console::Args&) {
        const auto& st = registry_.get<player::ClimbState>(player_);
        const auto& pc = registry_.get<PlayerControl>(player_);
        const auto& body = registry_.get<CharacterBody>(player_);
        const float yaw = registry_.get<Transform>(player_).yaw;
        const dvec3 fwd(std::sin(yaw), 0.0, -std::cos(yaw));
        const dvec3 front = body.position + fwd * (body.halfWidth + climbRules_.reach / voxelSize_);
        std::string probe;
        for (double h : {0.3, 1.0, 1.95}) probe += world_->blocks(floorToVoxel(front + dvec3(0, h / voxelSize_, 0))) ? "#" : ".";
        log::info("Klettern: {}, Leiter {}, Ausdauer {:.1f} s, Kante {:.2f} s, Wand {} (Knie/Brust/Kopf), fliegt {}, Boden {}",
                  st.climbing ? "ja" : "nein", st.ladder ? "ja" : "nein", st.stamina, st.mantle, probe, pc.flying ? "ja" : "nein",
                  body.onGround ? "ja" : "nein");
        const auto& loco = registry_.get<Locomotion>(player_);
        log::info("  Wunsch ({:.2f}, {:.2f}, {:.2f}) m/s, Modus {}, Tempo ({:.2f}, {:.2f}, {:.2f}) m/s", loco.wish.x, loco.wish.y, loco.wish.z,
                  static_cast<int>(loco.mode), body.velocity.x * voxelSize_, body.velocity.y * voxelSize_, body.velocity.z * voxelSize_);
    });
}

// After PlayerSystem::control (and the skill bonuses), before the physics step.
void Game::updateClimbing(float dt) {
    auto& st = registry_.get<player::ClimbState>(player_);
    const auto& pc = registry_.get<PlayerControl>(player_);
    const auto& sk = registry_.get<player::Skills>(player_);
    player::ClimbFrame f;
    f.world = world_.get();
    f.mats = materials_.get();
    f.voxelSize = voxelSize_;
    f.dt = dt;
    f.speedFactor = skills_.climbSpeedFactor(sk);
    f.staminaFactor = skills_.climbStaminaFactor(sk) * survivalStaminaFactor(); // freezing tires (D-P10)
    f.allowed = !survivalDying() && !pc.flying && !pc.noclip && transit_.phase == 0 && world_->isLoadedAround(registry_.get<Transform>(player_).position);
    const float up = player::updateClimb(st, climbRules_, f, registry_.get<Transform>(player_).yaw, registry_.get<CharacterBody>(player_),
                                         registry_.get<Locomotion>(player_), registry_.get<player::PlayerActions>(player_));
    if (st.mantle >= 0.999f) registry_.get<Transform>(player_).position = registry_.get<CharacterBody>(player_).position; // pulled over
    if (up > 0.0f && up < 3.0f && survivalMode())
        for (size_t i = 0; i < skills_.skills().size(); ++i) awardSkill(static_cast<int>(i), skills_.skills()[i].climbXp * up);
}

void Game::drawClimbing() {
    const auto& st = registry_.get<player::ClimbState>(player_);
    const float maxStamina = climbRules_.stamina * skills_.climbStaminaFactor(registry_.get<player::Skills>(player_)) * survivalStaminaFactor();
    if (st.stamina < 0.0f || (st.stamina >= maxStamina - 0.01f && !st.climbing) || (st.climbing && st.ladder)) return;
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 c(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f + 30.0f);
    const float share = std::clamp(st.stamina / maxStamina, 0.0f, 1.0f);
    dl->AddRectFilled(ImVec2(c.x - 40, c.y), ImVec2(c.x + 40, c.y + 4), IM_COL32(0, 0, 0, 140));
    dl->AddRectFilled(ImVec2(c.x - 40, c.y), ImVec2(c.x - 40 + 80 * share, c.y + 4),
                      share < 0.25f ? IM_COL32(230, 90, 60, 230) : IM_COL32(140, 210, 120, 230));
}

} // namespace game
