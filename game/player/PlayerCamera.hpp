#pragma once
// First-person camera with body feel (D-P1): the eye sits in the posed head of the player's body (PlayerBody), so
// the gait bounce, crouching and the landing dip move the camera exactly as they move the body. On top: a slight
// roll with the steps, a wider field of view when sprinting, a calm float when swimming, banking when flying, and a
// third-person view (V) to see the figure. Optionally logs the camera curves per frame (--camera-log file.csv).
#include "PlayerBody.hpp"
#include "../Components.hpp"
#include "physics/CharacterController.hpp"

#include <nlohmann/json_fwd.hpp>

#include <fstream>
#include <memory>

namespace game {
struct PlayerControl;
}

namespace game::player {

struct CameraSettings {
    float bob = 1.0f;          // scales the gait bounce of the eye (0 = still camera; the body still moves)
    float roll = 0.6f;         // degrees of roll per step when walking (running: 1.6x)
    float sprintFov = 7.0f;    // extra degrees of field of view at full sprint
    float landing = 1.0f;      // scales the landing dip
    float crouchHeight = 1.25f; // collision height when crouched (m)
    float swimBob = 0.025f;    // m, slow float in water
    float flyBank = 1.0f;      // scales the roll when turning in flight
    float thirdPersonDistance = 3.0f; // m
    bool showBody = true;      // draw the own body in first person
    static CameraSettings fromJson(const nlohmann::json& j);
};

struct CameraView {
    dvec3 eye{0};       // level-0 voxels
    dvec3 head{0};      // the first-person eye also in third person (reach of interactions)
    vec3 forward{0, 0, -1}, right{1, 0, 0}, up{0, 1, 0};
    float fovDeg = 75.0f;
};

// Per-player camera and animation state (ECS component on the player entity).
struct CameraRig {
    bool thirdPerson = false;
    bool wasOnGround = true;
    double prevVelY = 0.0;   // m/s, before this frame's step
    float landDip = 0.0f, landVel = 0.0f; // spring (m, m/s)
    float fovAdd = 0.0f;
    float roll = 0.0f;       // radians (smoothed)
    float prevYaw = 0.0f;
    float time = 0.0f;
    CameraView view;
};

class PlayerCamera {
public:
    PlayerCamera(const CameraSettings& s, float voxelSize) : s_(s), voxelSize_(voxelSize) {}
    // settings.json -> player.camera
    static CameraSettings settingsFrom(const nlohmann::json& playerSettings);
    CameraSettings& settings() { return s_; }
    const CameraSettings& settings() const { return s_; }

    // Before the physics step: remembers the fall speed (for the landing).
    void beforeStep(CameraRig& rig, const CharacterBody& body) const;
    // After the physics step: animates the body (gait, crouch, landing, swimming, air) and places the camera.
    // `world` is used for the third-person camera (no camera behind walls).
    struct Frame {
        float walkSpeed = 4.3f;   // m/s (stride 1)
        float eyeHeight = 1.62f;  // m, eye above the feet while flying (bookmarks and camera paths stay exact)
        float baseFovDeg = 75.0f;
        bool interactive = true;  // false in scripts/screenshots: no banking in flight
        float dt = 0.0f;
    };
    // While flying (spectator/debug mode) the eye is the plain eye height above the feet and the body is hidden.
    const CameraView& update(CameraRig& rig, PlayerAvatar& avatar, const Transform& tr, const CharacterBody& body,
                             const PlayerControl& pc, const World& world, const Frame& f);
    // Draw the body this frame? (first person: showBody, not while flying; third person: always)
    bool bodyVisible(const CameraRig& rig, const PlayerControl& pc) const;
    // Feet position of the visible body (with the step-up smoothing), level-0 voxels.
    dvec3 bodyFeet(const Transform& tr, const CharacterBody& body) const;

    // Camera log: one CSV row per update.
    void openLog(const std::string& path);

private:
    CameraSettings s_;
    float voxelSize_;
    std::unique_ptr<std::ofstream> log_;
    double logTime_ = 0.0;
};

} // namespace game::player
