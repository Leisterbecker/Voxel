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
        "player.crouch", "Ducken erzwingen (0/1, fuer Skripte; sonst Strg)",
        [this] { return std::string(registry_.get<PlayerControl>(player_).crouched ? "1" : "0"); },
        [this](const std::string& s) {
            forceCrouch_ = s == "1" || s == "true" || s == "on";
            return true;
        });
}

} // namespace game
