#include "Movement.hpp"

#include "Components.hpp"
#include "core/Profiler.hpp"
#include "physics/Locomotion.hpp"
#include "world/World.hpp"

namespace game {

void updateMovement(entt::registry& registry, const World& world, const MaterialRegistry& mats, float voxelSize, float dt) {
    VOX_PROFILE_SCOPE("Bewegung");
    auto view = registry.view<Transform, CharacterBody, Locomotion>();
    for (auto [e, tr, body, loco] : view.each()) {
        if (loco.mode == Locomotion::Mode::Kinematic) {
            body.position = tr.position;
            loco.jump = false;
            continue;
        }
        const bool ready = world.isLoadedAround(tr.position);
        body.position = tr.position;
        stepLocomotion(body, loco, world, mats, ready, voxelSize, dt);
        tr.position = body.position;
    }
}

} // namespace game
