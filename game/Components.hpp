#pragma once
// ECS components shared by the player and creatures (EnTT, D7). Physics components live in engine/physics
// (CharacterBody, Locomotion); creature components in game/creatures/Creature.hpp.
#include "core/Types.hpp"

namespace game {

using namespace vox;

struct Transform {
    dvec3 position{0}; // feet, level-0 voxels
    float yaw = 0.0f, pitch = 0.0f; // yaw 0 looks along -z, positive turns towards +x
};

} // namespace game
