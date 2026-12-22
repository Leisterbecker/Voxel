#include "physics/Locomotion.hpp"

#include <algorithm>
#include <cmath>

namespace vox {

void stepLocomotion(CharacterBody& body, Locomotion& loco, const World& world, const MaterialRegistry& mats,
                    bool worldReady, float voxelSize, float dt) {
    if (loco.mode == Locomotion::Mode::Kinematic) {
        loco.jump = false;
        return;
    }
    dt = std::min(dt, 0.05f);
    const double toVox = 1.0 / voxelSize;

    // Liquid check at waist height.
    const i64vec3 waist = floorToVoxel(body.position + dvec3(0, body.height * 0.4, 0));
    body.inLiquid = mats.isLiquid(world.voxel(waist));
    const i64vec3 under = floorToVoxel(body.position - dvec3(0, 0.5, 0));
    body.onIce = body.onGround && world.isIce(under, world.voxel(under));

    if (loco.mode != Locomotion::Mode::Walk) {
        const dvec3 target = loco.wish * toVox;
        const double k = 1.0 - std::exp(-dt * loco.accelFly);
        body.velocity += (target - body.velocity) * k;
    } else {
        dvec3 target = dvec3(loco.wish.x, 0, loco.wish.z) * toVox;
        if (body.inLiquid) target *= loco.liquidSpeed;
        else if (body.onGround) target *= loco.groundSpeed;
        const double accel = body.onGround ? loco.accelGround * (body.onIce ? loco.iceGrip : 1.0f) : (body.inLiquid ? loco.accelLiquid : loco.accelAir);
        const double k = 1.0 - std::exp(-dt * accel);
        body.velocity.x += (target.x - body.velocity.x) * k;
        body.velocity.z += (target.z - body.velocity.z) * k;
        if (worldReady) {
            if (body.inLiquid) {
                body.velocity.y -= loco.gravity * 0.15 * toVox * dt;
                body.velocity.y *= std::exp(-dt * 2.0);
                if (loco.swimUp || loco.jump) body.velocity.y = loco.swimSpeed * toVox;
            } else {
                body.velocity.y -= loco.gravity * toVox * dt;
                if (body.onGround && loco.jump) body.velocity.y = std::sqrt(2.0 * loco.gravity * loco.jumpHeight) * toVox;
            }
            body.velocity.y = std::max(body.velocity.y, -60.0 * toVox);
        } else {
            body.velocity.y = 0;
        }
    }
    loco.jump = false;

    const bool collide = loco.mode != Locomotion::Mode::Noclip && worldReady;
    CharacterController::move(body, world, mats, body.velocity * static_cast<double>(dt), collide);
    // Smooth the camera after step-ups.
    body.stepOffset *= std::exp(-dt * 14.0);
    if (std::abs(body.stepOffset) < 0.01) body.stepOffset = 0;
}

} // namespace vox
