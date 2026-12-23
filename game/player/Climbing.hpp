#pragma once
// Climbing (D-P9): walls and ladders. Against a wall in front of the body, jump + forward starts climbing; while
// climbing the body moves in the fly step of Locomotion (collisions, no gravity), so the physics stays untouched.
// Walls cost stamina (it regrows on the ground), ladders (materials from assets/climbing.json) do not. At the top
// edge the body pulls itself over (mantle). ECS component on the player entity (D28). Rules in assets/climbing.json.
#include "Actions.hpp"
#include "core/Types.hpp"
#include "world/Chunk.hpp"

#include <nlohmann/json_fwd.hpp>

#include <vector>

namespace vox {
class World;
class MaterialRegistry;
struct CharacterBody;
struct Locomotion;
} // namespace vox

namespace game::player {

using namespace vox;

struct ClimbRules {
    float speed = 1.1f, ladderSpeed = 2.2f; // m/s
    float stamina = 7.0f, regen = 2.5f;     // s of climbing; s regained per s on the ground
    float minStart = 1.0f;                  // stamina needed to start on a wall
    float reach = 0.25f;                    // m in front of the body that counts as "at the wall"
    float mantleTime = 0.45f;               // s of pulling over the edge
    std::vector<MaterialId> ladders;
    void load(const nlohmann::json& j, const MaterialRegistry& mats);
};

struct ClimbState {
    bool climbing = false;
    bool ladder = false;   // on a ladder this frame
    float stamina = -1.0f; // s left (< 0: not set yet = full)
    float mantle = 0.0f;   // s of the pull-over left
    double lastY = 0.0;    // feet height last frame (level-0 voxels), for the climbed distance
    bool wasClimbing = false;
};

// Per frame after PlayerSystem::control, before the physics step. `yaw` = view direction (Transform::yaw).
// Returns meters climbed upwards this frame (experience).
struct ClimbFrame {
    const World* world = nullptr;
    const MaterialRegistry* mats = nullptr;
    float voxelSize = 0.1f, dt = 0.0f;
    float speedFactor = 1.0f, staminaFactor = 1.0f; // skill bonuses
    bool allowed = true;                            // walking (not flying, not in a menu)
};
float updateClimb(ClimbState& st, const ClimbRules& rules, const ClimbFrame& f, float yaw, const vox::CharacterBody& body,
                  vox::Locomotion& loco, const PlayerActions& act);

} // namespace game::player
