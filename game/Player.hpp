#pragma once
// First-person player: walking, sprinting, jumping, flying (with optional noclip).
#include "physics/CharacterController.hpp"
#include "physics/Locomotion.hpp"
#include "Components.hpp"
#include "platform/Window.hpp"
#include "player/Actions.hpp"

#include <nlohmann/json_fwd.hpp>

namespace game {

using namespace vox;

struct PlayerSettings {
    // Meters / seconds; converted to voxels internally.
    float walkSpeed = 4.3f, sprintSpeed = 7.5f, crouchSpeed = 2.0f;
    float flySpeed = 12.0f, flySprintSpeed = 45.0f, flyTurboSpeed = 180.0f;
    float jumpHeight = 1.25f, gravity = 24.0f;
    float eyeHeight = 1.62f, height = 1.8f, width = 0.6f, stepHeight = 0.55f;
    float mouseSensitivity = 0.0022f;
    static PlayerSettings fromJson(const nlohmann::json& j);
};

// ECS components (Transform: game/Components.hpp).
struct PlayerControl {
    bool flying = false;
    bool noclip = false;
    double lastJumpPress = -1.0;
    bool sprinting = false;
    bool sneaking = false; // crouch key on the ground (slow, quiet steps)
    bool crouched = false; // stance: low collision box (stays crouched while there is no room to stand up)
};

class PlayerSystem {
public:
    PlayerSystem(const PlayerSettings& s, float voxelSize) : s_(s), voxelSize_(voxelSize) {}
    void configureBody(CharacterBody& body) const;
    // Actions of this player -> Locomotion (look, toggles, wish velocity; D-P7, D28). The physics step is
    // stepLocomotion (Game runs it for every entity with Transform + CharacterBody + Locomotion, see game/Movement).
    void control(Transform& tr, PlayerControl& pc, Locomotion& loco, const player::PlayerActions& act, double time);
    // control + physics step for this one player (headless tests). worldReady: physics only runs once the chunks
    // around the player exist.
    // Before the physics step: crouch / stand up (collision height; standing up needs room above the head).
    void updateStance(CharacterBody& body, PlayerControl& pc, const World& world, const MaterialRegistry& mats,
                      float crouchHeight) const;
    // Headless tests: keys of `in` through the default bindings (assets/input.json is not read).
    void update(Transform& tr, CharacterBody& body, PlayerControl& pc, const Input& in, bool mouseCaptured,
                const World& world, const MaterialRegistry& mats, bool worldReady, double time, float dt);
    dvec3 eyePosition(const Transform& tr, const CharacterBody& body) const;
    vec3 forward(const Transform& tr) const;
    const PlayerSettings& settings() const { return s_; }
    PlayerSettings& settings() { return s_; } // live tuning (console); call configureBody after size changes

private:
    PlayerSettings s_;
    float voxelSize_;
};

} // namespace game
