// Game side of the player's body and camera (D-P1): creation, renderer binding, console variables.
#include "../Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <algorithm>
#include <format>

namespace game {

void Game::initPlayerBody(const nlohmann::json& settings) {
    player::Appearance look;
    try {
        look = player::Appearance::fromJson(
            nlohmann::json::parse(paths::readText(paths::asset("player.json")), nullptr, true, true));
    } catch (const std::exception& e) {
        log::error("player.json: {} (Standardfigur)", e.what());
        look = player::Appearance::fromJson(nlohmann::json::object());
    }
    avatar_ = std::make_unique<player::PlayerAvatar>(look);
    camera_ = std::make_unique<player::PlayerCamera>(player::PlayerCamera::settingsFrom(settings.at("player")), voxelSize_);
    if (!options_.cameraLog.empty()) camera_->openLog(options_.cameraLog.string());
    avatar_->bindRenderer(*materials_, [this](const VoxelModel& m) {
        if (renderer_.voxelModelCount() >= Renderer::MAX_INSTANCE_MODELS) return -1;
        return static_cast<int>(renderer_.registerVoxelModel(m));
    });
    // Start facing the look direction.
    avatar_->anim().bodyYaw = registry_.get<Transform>(player_).yaw;

    // Items (D-P2): every item model is registered once; the hands are filled per frame (updateHeldItems).
    try {
        items_.load(nlohmann::json::parse(paths::readText(paths::asset("items.json")), nullptr, true, true));
        for (const player::ItemDef& it : items_.items()) {
            if (renderer_.voxelModelCount() >= Renderer::MAX_INSTANCE_MODELS) break;
            itemModels_[it.id] = static_cast<int>(renderer_.registerVoxelModel(player::ItemLibrary::toMaterials(it, *materials_)));
        }
        log::info("Gegenstaende: {} geladen", items_.items().size());
    } catch (const std::exception& e) {
        log::error("items.json: {} (keine Gegenstaende in der Hand)", e.what());
    }
    const auto& ps = settings.at("player");
    rightHandItem_ = ps.value("rightHand", rightHandItem_);
    leftHandBlock_ = ps.value("leftHandBlock", leftHandBlock_);

    Console& c = *console_;
    auto& cs = camera_->settings();
    c.bindFloat("player.camera.bob", "Kopfbewegung beim Gehen (0 = ruhig, 1 = normal)", cs.bob, 0.0f, 3.0f);
    c.bindFloat("player.camera.roll", "Seitenneigung je Schritt (Grad)", cs.roll, 0.0f, 5.0f);
    c.bindFloat("player.camera.sprintFov", "Zusaetzliches Sichtfeld beim Rennen (Grad)", cs.sprintFov, 0.0f, 30.0f);
    c.bindFloat("player.camera.landing", "Staerke des Landestosses", cs.landing, 0.0f, 3.0f);
    c.bindFloat("player.camera.crouchHeight", "Hoehe beim Ducken (m)", cs.crouchHeight, 0.6f, 1.8f);
    c.bindFloat("player.camera.swimBob", "Schaukeln im Wasser (m)", cs.swimBob, 0.0f, 0.2f);
    c.bindFloat("player.camera.flyBank", "Neigung in Flugkurven", cs.flyBank, 0.0f, 3.0f);
    c.bindFloat("player.camera.thirdPersonDistance", "Abstand der dritten Person (m)", cs.thirdPersonDistance, 0.5f, 20.0f);
    c.bindBool("player.camera.showBody", "Eigenen Koerper in der Ego-Sicht zeigen", cs.showBody);
    c.addVar(
        "player.camera.thirdPerson", "Dritte Person (0/1, Taste V)",
        [this] { return std::string(registry_.get<player::CameraRig>(player_).thirdPerson ? "1" : "0"); },
        [this](const std::string& s) {
            registry_.get<player::CameraRig>(player_).thirdPerson = s == "1" || s == "true" || s == "on";
            return true;
        });
    c.addVar(
        "player.rightHand", "Gegenstand in der rechten Hand (id aus items.json, leer = nichts)",
        [this] { return rightHandItem_; },
        [this](const std::string& s) {
            if (!s.empty() && s != "none" && !items_.find(s)) return false;
            rightHandItem_ = s == "none" ? "" : s;
            return true;
        });
    c.bindBool("player.leftHandBlock", "Baumaterial als Block in der linken Hand", leftHandBlock_);
    c.addVar(
        "player.crouch", "Ducken erzwingen (0/1, fuer Skripte; sonst Strg)",
        [this] { return std::string(registry_.get<PlayerControl>(player_).crouched ? "1" : "0"); },
        [this](const std::string& s) {
            forceCrouch_ = s == "1" || s == "true" || s == "on";
            return true;
        });
}

void Game::updateHeldItems() {
    if (!avatar_ || !avatar_->bound()) return;
    // Right hand: the tool.
    const player::ItemDef* tool = rightHandItem_.empty() ? nullptr : items_.find(rightHandItem_);
    const auto it = tool ? itemModels_.find(tool->id) : itemModels_.end();
    if (tool && it != itemModels_.end()) avatar_->setHeld(1, it->second, tool->voxel, tool->hold);
    else avatar_->setHeld(1, -1, 0.0125f, vec3(0.0f));
    // Left hand: a small block of the selected build material (real world material, 9 cm).
    int block = -1;
    if (leftHandBlock_ && !buildMaterials_.empty()) {
        const MaterialId m = buildMaterials_[std::clamp(buildIndex_, 0, static_cast<int>(buildMaterials_.size()) - 1)];
        auto b = blockModels_.find(m);
        if (b == blockModels_.end()) {
            int id = -1;
            if (renderer_.voxelModelCount() < Renderer::MAX_INSTANCE_MODELS) {
                constexpr int n = 7; // 7 x 1.25 cm
                const std::vector<MaterialId> dense(n * n * n, m);
                id = static_cast<int>(renderer_.registerVoxelModel(VoxelModel(ivec3(n), ivec3(n / 2, 0, n / 2), dense)));
            }
            b = blockModels_.emplace(m, id).first;
        }
        block = b->second;
    }
    avatar_->setHeld(0, block, 0.0125f, vec3(0.0f));
}

} // namespace game
