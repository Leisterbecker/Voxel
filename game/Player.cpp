#include "Player.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace game {

PlayerSettings PlayerSettings::fromJson(const nlohmann::json& j) {
    PlayerSettings s;
    s.walkSpeed = j.value("walkSpeed", s.walkSpeed);
    s.sprintSpeed = j.value("sprintSpeed", s.sprintSpeed);
    s.crouchSpeed = j.value("crouchSpeed", s.crouchSpeed);
    s.flySpeed = j.value("flySpeed", s.flySpeed);
    s.flySprintSpeed = j.value("flySprintSpeed", s.flySprintSpeed);
    s.flyTurboSpeed = j.value("flyTurboSpeed", s.flyTurboSpeed);
    s.jumpHeight = j.value("jumpHeight", s.jumpHeight);
    s.gravity = j.value("gravity", s.gravity);
    s.eyeHeight = j.value("eyeHeight", s.eyeHeight);
    s.height = j.value("height", s.height);
    s.width = j.value("width", s.width);
    s.stepHeight = j.value("stepHeight", s.stepHeight);
    s.mouseSensitivity = j.value("mouseSensitivity", s.mouseSensitivity);
    return s;
}

void PlayerSystem::configureBody(CharacterBody& body) const {
    body.halfWidth = s_.width * 0.5 / voxelSize_;
    body.height = s_.height / voxelSize_;
    body.stepHeight = std::floor(s_.stepHeight / voxelSize_);
}

vec3 PlayerSystem::forward(const Transform& tr) const {
    return {std::cos(tr.pitch) * std::sin(tr.yaw), std::sin(tr.pitch), -std::cos(tr.pitch) * std::cos(tr.yaw)};
}

dvec3 PlayerSystem::eyePosition(const Transform& tr, const CharacterBody& body) const {
    return tr.position + dvec3(0, s_.eyeHeight / voxelSize_ + body.stepOffset, 0);
}

void PlayerSystem::update(Transform& tr, CharacterBody& body, PlayerControl& pc, const Input& in, bool mouseCaptured,
                          const World& world, const MaterialRegistry& mats, bool worldReady, double time, float dt) {
    dt = std::min(dt, 0.05f);
    if (mouseCaptured) {
        tr.yaw += in.mouseDelta.x * s_.mouseSensitivity;
        tr.pitch -= in.mouseDelta.y * s_.mouseSensitivity;
        tr.pitch = std::clamp(tr.pitch, -1.55f, 1.55f);
    }

    // Toggles: F = fly, N = noclip, double-tap space = fly.
    if (in.keyPressed(SDL_SCANCODE_F)) pc.flying = !pc.flying;
    if (in.keyPressed(SDL_SCANCODE_N)) {
        pc.noclip = !pc.noclip;
        if (pc.noclip) pc.flying = true;
    }
    if (in.keyPressed(SDL_SCANCODE_SPACE)) {
        if (time - pc.lastJumpPress < 0.3) {
            pc.flying = !pc.flying;
            pc.lastJumpPress = -1.0;
        } else {
            pc.lastJumpPress = time;
        }
    }
    if (!pc.flying) pc.noclip = false;

    const float toVox = 1.0f / voxelSize_;
    const vec3 flatFwd = glm::normalize(vec3(std::sin(tr.yaw), 0, -std::cos(tr.yaw)));
    const vec3 right(-flatFwd.z, 0, flatFwd.x);
    vec3 wish(0);
    if (in.key(SDL_SCANCODE_W)) wish += flatFwd;
    if (in.key(SDL_SCANCODE_S)) wish -= flatFwd;
    if (in.key(SDL_SCANCODE_D)) wish += right;
    if (in.key(SDL_SCANCODE_A)) wish -= right;
    if (glm::length(wish) > 0) wish = glm::normalize(wish);
    pc.sprinting = in.key(SDL_SCANCODE_LSHIFT) || in.key(SDL_SCANCODE_RSHIFT);
    pc.sneaking = !pc.flying && in.key(SDL_SCANCODE_LCTRL);

    // Liquid check at waist height.
    const i64vec3 waist = floorToVoxel(tr.position + dvec3(0, body.height * 0.4, 0));
    body.inLiquid = mats.isLiquid(world.voxel(waist));

    if (pc.flying) {
        float speed = pc.sprinting ? s_.flySprintSpeed : s_.flySpeed;
        if (in.key(SDL_SCANCODE_LCTRL)) speed = s_.flyTurboSpeed;
        vec3 v = wish;
        if (in.key(SDL_SCANCODE_SPACE)) v.y += 1;
        if (in.key(SDL_SCANCODE_C) || in.key(SDL_SCANCODE_Q)) v.y -= 1;
        const dvec3 target = dvec3(v) * static_cast<double>(speed * toVox);
        const double k = 1.0 - std::exp(-dt * 10.0);
        body.velocity += (target - body.velocity) * k;
    } else {
        float speed = s_.walkSpeed;
        if (pc.sprinting) speed = s_.sprintSpeed;
        if (in.key(SDL_SCANCODE_LCTRL)) speed = s_.crouchSpeed;
        if (body.inLiquid) speed *= 0.6f;
        const dvec3 target = dvec3(wish) * static_cast<double>(speed * toVox);
        const double accel = body.onGround ? 14.0 : (body.inLiquid ? 4.0 : 2.5);
        const double k = 1.0 - std::exp(-dt * accel);
        body.velocity.x += (target.x - body.velocity.x) * k;
        body.velocity.z += (target.z - body.velocity.z) * k;
        if (worldReady) {
            if (body.inLiquid) {
                body.velocity.y -= s_.gravity * 0.15 * toVox * dt;
                body.velocity.y *= std::exp(-dt * 2.0);
                if (in.key(SDL_SCANCODE_SPACE)) body.velocity.y = 2.5 * toVox;
            } else {
                body.velocity.y -= s_.gravity * toVox * dt;
                if (body.onGround && in.key(SDL_SCANCODE_SPACE))
                    body.velocity.y = std::sqrt(2.0 * s_.gravity * s_.jumpHeight) * toVox;
            }
            body.velocity.y = std::max(body.velocity.y, -60.0 * toVox);
        } else {
            body.velocity.y = 0;
        }
    }

    body.position = tr.position;
    CharacterController::move(body, world, mats, body.velocity * static_cast<double>(dt), !pc.noclip && worldReady);
    tr.position = body.position;
    // Smooth the camera after step-ups.
    body.stepOffset *= std::exp(-dt * 14.0);
    if (std::abs(body.stepOffset) < 0.01) body.stepOffset = 0;
}

} // namespace game
