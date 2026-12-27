// Game side of mining and building in survival mode (D-P6): hotbar (inventory slots 1–9, keys 1–9, mouse wheel),
// digging with progress (time per bite from tool and material group), mined voxels into the inventory, building
// consumes them. Creative mode (flying, scripts, `player.mode creative`) keeps the free brush of Game::updateEditing.
#include "../Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace game {

void Game::initMining() {
    try {
        mining_.load(nlohmann::json::parse(paths::readText(paths::asset("mining.json")), nullptr, true, true), *materials_, items_);
        log::info("Abbau: {} Materialgruppen", mining_.groups().size());
    } catch (const std::exception& e) {
        log::error("mining.json: {} (Abbauen ohne Sammeln)", e.what());
    }
    selectHotbar(0);

    Console& c = *console_;
    using Args = Console::Args;
    c.addVar(
        "player.mode", "Spielmodus: auto (Ueberleben zu Fuss im Spiel, sonst Kreativ) | survival | creative",
        [this] { return playerMode_; },
        [this](const std::string& s) {
            if (s != "auto" && s != "survival" && s != "creative") return false;
            playerMode_ = s;
            return true;
        });
    c.addCommand("hotbar", "hotbar [1-9]", "Platz der Schnellleiste waehlen (wie die Tasten 1-9) bzw. die Leiste zeigen",
                 [this](const Args& a) {
                     if (a.size() > 1) selectHotbar(std::clamp(std::stoi(a[1]), 1, 9) - 1);
                     const auto& inv = registry_.get<player::Inventory>(player_);
                     for (int i = 0; i < 9; ++i) {
                         const auto& st = inv.slots[i];
                         log::info("  {}{}: {}", i == hotbar_ ? ">" : " ", i + 1,
                                   st.empty() ? std::string("-") : std::format("{} x{}", player::stackName(items_, st), st.count));
                     }
                     log::info("Rechte Hand: {}, linke Hand: {}", rightHandItem_.empty() ? "-" : rightHandItem_,
                               survivalBlock_.empty() ? "-" : survivalBlock_);
                 });
    c.addCommand("mine", "mine <sekunden>", "Skript: haelt die Abbautaste so lange gedrueckt (Ueberleben)",
                 [this](const Args& a) { simDig_ = a.size() > 1 ? std::stof(a[1]) : 1.0f; });
    c.addCommand("place", "place [n]", "Skript: baut n-mal mit dem Block der linken Hand (Ueberleben)",
                 [this](const Args& a) { simPlace_ += a.size() > 1 ? std::stoi(a[1]) : 1; });
}

bool Game::survivalMode() const {
    if (playerMode_ == "survival") return true;
    if (playerMode_ == "creative") return false;
    return !scripted_ && options_.screenshot.empty() && !registry_.get<PlayerControl>(player_).flying;
}

void Game::selectHotbar(int index) {
    hotbar_ = std::clamp(index, 0, 8);
    if (!registry_.valid(player_) || !registry_.all_of<player::Inventory>(player_)) return;
    const auto& st = registry_.get<player::Inventory>(player_).slots[hotbar_];
    if (st.empty()) return;
    const player::ItemDef* d = items_.find(st.id);
    if (!d) return;
    if (d->kind == "tool") rightHandItem_ = st.id; // a tool goes into the right hand ...
    else if (d->kind == "block") survivalBlock_ = st.id; // ... material into the left (D-P2)
}

MaterialId Game::heldBuildMaterial() const {
    if (!survivalMode()) {
        if (buildMaterials_.empty()) return AIR;
        return buildMaterials_[std::clamp(buildIndex_, 0, static_cast<int>(buildMaterials_.size()) - 1)];
    }
    const player::MiningGroup* g = mining_.groupByItem(survivalBlock_);
    if (!g || !g->material || registry_.get<player::Inventory>(player_).count(survivalBlock_) <= 0) return AIR;
    return g->material;
}

float Game::editCursorRadius() const {
    return survivalMode() ? static_cast<float>(mining_.digRadius / voxelSize_) : brushRadius_;
}

void Game::updateSurvivalEditing() {
    using player::Action;
    const auto& act = registry_.get<player::PlayerActions>(player_);
    const double now = SDL_GetTicks() / 1000.0;
    const float dt = static_cast<float>(std::clamp(now - lastMineTime_, 0.0, 0.25));
    lastMineTime_ = now;
    // Hotbar: keys 1–9, mouse wheel, shoulder buttons (actions, D-P7).
    for (int i = 0; i < 9; ++i)
        if (act.hit(static_cast<Action>(static_cast<int>(Action::Hotbar1) + i))) selectHotbar(i);
    if (act.wheel != 0) selectHotbar((hotbar_ + (act.wheel < 0 ? 1 : 8)) % 9);
    if (act.hit(Action::HotbarNext)) selectHotbar((hotbar_ + 1) % 9);
    if (act.hit(Action::HotbarPrev)) selectHotbar((hotbar_ + 8) % 9);
    const bool simulated = simDig_ > 0.0f;
    simDig_ = std::max(simDig_ - dt, 0.0f);
    const bool dig = simulated || act.held(Action::Dig);
    const bool build = simPlace_ > 0 || act.hit(Action::Place);
    if (!target_ || !(dig || build) || survivalDying()) {
        digProgress_ = 0.0f;
        return;
    }
    const double r = mining_.digRadius / voxelSize_;
    const dvec3 center = dvec3(target_->voxel) + 0.5;
    auto voxelAt = [this](i64vec3 p, bool& loaded) { return world_->voxel(p, &loaded); };
    auto& inv = registry_.get<player::Inventory>(player_);
    auto swing = [this](int arm) {
        if (!avatar_) return;
        avatar_->anim().action = 1.0f;
        avatar_->anim().actionArm = arm;
    };

    if (build) {
        if (simPlace_ > 0) --simPlace_;
        const player::MiningGroup* g = mining_.groupByItem(survivalBlock_);
        if (!g || !g->material) {
            interaction_.notify("Kein Baumaterial in der linken Hand.");
            return;
        }
        const dvec3 at = center + dvec3(target_->normal) * r;
        const int placed = mining_.buildCost(at, r, voxelAt, *materials_);
        if (placed <= 0) return;
        // Practice saves material (D-P8): the building skill lowers the cost.
        const auto& sk = registry_.get<player::Skills>(player_);
        const int cost = std::max(1, static_cast<int>(std::ceil(placed * (1.0f - skills_.buildSaving(sk)))));
        const int have = inv.count(survivalBlock_);
        if (have < cost) {
            interaction_.notify(std::format("Zu wenig {} ({} von {}).", g->name, have, cost));
            return;
        }
        inv.remove(survivalBlock_, cost);
        if (playerAudio_) playerAudio_->onPlace(g->material, at);
        world_->editSphere(at, static_cast<float>(r), g->material);
        gainBuildXp(placed);
        swing(0);
        return;
    }

    // Digging: progress on the voxel in sight; a new voxel starts over.
    if (target_->voxel != digVoxel_) {
        digVoxel_ = target_->voxel;
        digProgress_ = 0.0f;
    }
    const player::ItemDef* tool = rightHandItem_.empty() ? nullptr : items_.find(rightHandItem_);
    const float bite = mining_.biteSeconds(target_->material, tool && tool->kind == "tool" ? tool->id : "", tool ? tool->digSpeed : 1.0f) /
                       skills_.digFactor(registry_.get<player::Skills>(player_), mining_.groupOf(target_->material)) / // practice (D-P8)
                       survivalHandFactor(); // shaking hands (D-P10)
    if (!std::isfinite(bite)) {
        if (act.hit(Action::Dig)) interaction_.notify("Das lässt sich nicht abbauen.");
        digProgress_ = 0.0f;
        return;
    }
    const float before = digProgress_;
    digProgress_ += dt / bite;
    if (std::floor(before * 3.0f) != std::floor(digProgress_ * 3.0f)) swing(1); // the arm swings while working
    if (digProgress_ < 1.0f) return;
    digProgress_ = 0.0f;
    // The bite: what the sphere holds goes into the inventory (all or nothing).
    const std::vector<int> yield = mining_.digYield(center, r, voxelAt);
    player::Inventory trial = inv;
    for (size_t g = 0; g < yield.size(); ++g)
        if (yield[g] > 0 && trial.add(items_, mining_.groups()[g].itemId(), yield[g]) > 0) {
            interaction_.notify("Das Inventar ist voll.");
            return;
        }
    inv = std::move(trial);
    if (playerAudio_) playerAudio_->onDig(target_->material, center);
    world_->editSphere(center, static_cast<float>(r), AIR);
    gainMiningXp(yield);
    // The first material picked up goes into the left hand when it holds nothing.
    if (survivalBlock_.empty())
        for (size_t g = 0; g < yield.size(); ++g)
            if (yield[g] > 0 && mining_.groups()[g].material) {
                survivalBlock_ = mining_.groups()[g].itemId();
                break;
            }
}

void Game::drawHotbar() {
    if (!survivalMode() || inventoryOpen_) return; // the inventory window shows the same slots
    const auto& inv = registry_.get<player::Inventory>(player_);
    const ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    constexpr float box = 54.0f, gap = 4.0f;
    const float w = 9 * box + 8 * gap;
    const ImVec2 origin((io.DisplaySize.x - w) * 0.5f, io.DisplaySize.y - box - 14.0f);
    for (int i = 0; i < 9; ++i) {
        const ImVec2 a(origin.x + i * (box + gap), origin.y), b(a.x + box, a.y + box);
        const auto& st = inv.slots[i];
        dl->AddRectFilled(a, b, IM_COL32(20, 22, 26, 170), 4.0f);
        ImU32 border = IM_COL32(90, 90, 90, 200);
        if (!st.empty() && st.id == rightHandItem_) border = IM_COL32(220, 180, 70, 255); // tool in the right hand
        if (!st.empty() && st.id == survivalBlock_) border = IM_COL32(110, 170, 240, 255); // material in the left hand
        dl->AddRect(a, b, border, 4.0f, 0, i == hotbar_ ? 3.0f : 1.0f);
        if (i == hotbar_) dl->AddRect(ImVec2(a.x - 3, a.y - 3), ImVec2(b.x + 3, b.y + 3), IM_COL32(255, 255, 255, 220), 5.0f, 0, 2.0f);
        dl->AddText(ImVec2(a.x + 3, a.y + 2), IM_COL32(160, 160, 160, 255), std::to_string(i + 1).c_str());
        if (st.empty()) continue;
        const player::ItemDef* d = items_.find(st.id);
        std::string name = d ? d->name : st.id;
        if (name.size() > 8) name = name.substr(0, 7) + ".";
        dl->AddText(ImVec2(a.x + 4, a.y + 18), IM_COL32(235, 235, 235, 255), name.c_str());
        if (st.count > 1) {
            const std::string n = std::to_string(st.count);
            const ImVec2 ts = ImGui::CalcTextSize(n.c_str());
            dl->AddText(ImVec2(b.x - ts.x - 4, b.y - ts.y - 2), IM_COL32(255, 255, 255, 255), n.c_str());
        }
    }
    // Dig progress under the crosshair.
    if (digProgress_ > 0.0f) {
        const ImVec2 c(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f + 18.0f);
        dl->AddRectFilled(ImVec2(c.x - 30, c.y), ImVec2(c.x + 30, c.y + 5), IM_COL32(0, 0, 0, 150));
        dl->AddRectFilled(ImVec2(c.x - 30, c.y), ImVec2(c.x - 30 + 60 * std::min(digProgress_, 1.0f), c.y + 5),
                          IM_COL32(240, 220, 150, 230));
    }
}

} // namespace game
