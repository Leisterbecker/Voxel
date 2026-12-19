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

void PlayerSystem::control(Transform& tr, PlayerControl& pc, Locomotion& loco, const Input& in, bool mouseCaptured,
                           double time) {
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

    loco.gravity = s_.gravity;
    loco.jumpHeight = s_.jumpHeight;
    if (pc.flying) {
        loco.mode = pc.noclip ? Locomotion::Mode::Noclip : Locomotion::Mode::Fly;
        float speed = pc.sprinting ? s_.flySprintSpeed : s_.flySpeed;
        if (in.key(SDL_SCANCODE_LCTRL)) speed = s_.flyTurboSpeed;
        vec3 v = wish;
        if (in.key(SDL_SCANCODE_SPACE)) v.y += 1;
        if (in.key(SDL_SCANCODE_C) || in.key(SDL_SCANCODE_Q)) v.y -= 1;
        loco.wish = dvec3(v) * static_cast<double>(speed);
        loco.jump = loco.swimUp = false;
    } else {
        loco.mode = Locomotion::Mode::Walk;
        float speed = s_.walkSpeed;
        if (pc.sprinting) speed = s_.sprintSpeed;
        if (in.key(SDL_SCANCODE_LCTRL) || pc.crouched) speed = s_.crouchSpeed;
        loco.wish = dvec3(wish) * static_cast<double>(speed);
        loco.jump = loco.swimUp = in.key(SDL_SCANCODE_SPACE);
    }
}

void PlayerSystem::updateStance(CharacterBody& body, PlayerControl& pc, const World& world, const MaterialRegistry& mats,
                                float crouchHeight) const {
    const double standing = s_.height / voxelSize_;
    const double low = std::min(static_cast<double>(crouchHeight), static_cast<double>(s_.height)) / voxelSize_;
    if (pc.sneaking && !pc.flying) {
        pc.crouched = true;
    } else if (pc.crouched) {
        // Stand up only if the full-height box is free (otherwise stay crouched under the overhang).
        const dvec3 lo = body.position - dvec3(body.halfWidth, 0.0, body.halfWidth);
        const dvec3 hi = body.position + dvec3(body.halfWidth, standing, body.halfWidth);
        if (pc.flying || pc.noclip || !CharacterController::overlaps(world, mats, lo + dvec3(0.0, 1e-3, 0.0), hi))
            pc.crouched = false;
    }
    body.height = pc.crouched ? low : standing;
}

void PlayerSystem::update(Transform& tr, CharacterBody& body, PlayerControl& pc, const Input& in, bool mouseCaptured,
                          const World& world, const MaterialRegistry& mats, bool worldReady, double time, float dt) {
    Locomotion loco;
    control(tr, pc, loco, in, mouseCaptured, time);
    body.position = tr.position;
    stepLocomotion(body, loco, world, mats, worldReady, voxelSize_, dt);
    tr.position = body.position;
}

} // namespace game
