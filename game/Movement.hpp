#pragma once
// Movement system: one physics step for every entity with Transform + CharacterBody + Locomotion (player and
// creatures alike). Who sets Locomotion: PlayerSystem::control for the player, the creature AI for animals.
#include <entt/entt.hpp>

namespace vox {
class World;
class MaterialRegistry;
} // namespace vox

namespace game {

void updateMovement(entt::registry& registry, const vox::World& world, const vox::MaterialRegistry& mats, float voxelSize,
                    float dt);

} // namespace game
