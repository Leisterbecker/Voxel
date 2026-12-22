#include "Player.hpp"

#include "player/InputMap.hpp"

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

void PlayerSystem::control(Transform& tr, PlayerControl& pc, Locomotion& loco, const player::PlayerActions& act,
                           double time) {
    using player::Action;
    tr.yaw += act.look.x;
    tr.pitch = std::clamp(tr.pitch + act.look.y, -1.55f, 1.55f);

    // Toggles: fly (F), noclip (N), double-tap jump = fly.
    if (act.hit(Action::ToggleFly)) pc.flying = !pc.flying;
    if (act.hit(Action::ToggleNoclip)) {
        pc.noclip = !pc.noclip;
        if (pc.noclip) pc.flying = true;
    }
    if (act.hit(Action::Jump)) {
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
    const vec3 wish = flatFwd * act.move.y + right * act.move.x; // |move| <= 1: a half-pushed stick walks slower
    pc.sprinting = act.held(Action::Sprint);
    pc.sneaking = !pc.flying && act.held(Action::Crouch);

    loco.gravity = s_.gravity;
    loco.jumpHeight = s_.jumpHeight;
    if (pc.flying) {
        loco.mode = pc.noclip ? Locomotion::Mode::Noclip : Locomotion::Mode::Fly;
        float speed = pc.sprinting ? s_.flySprintSpeed : s_.flySpeed;
        if (act.held(Action::Crouch) && !act.held(Action::FlyDown)) speed = s_.flyTurboSpeed; // Ctrl in flight
        vec3 v = wish;
        if (act.held(Action::Jump)) v.y += 1;
        if (act.held(Action::FlyDown)) v.y -= 1;
        loco.wish = dvec3(v) * static_cast<double>(speed);
        loco.jump = loco.swimUp = false;
    } else {
        loco.mode = Locomotion::Mode::Walk;
        float speed = s_.walkSpeed;
        if (pc.sprinting) speed = s_.sprintSpeed;
        if (act.held(Action::Crouch) || pc.crouched) speed = s_.crouchSpeed;
        loco.wish = dvec3(wish) * static_cast<double>(speed);
        loco.jump = loco.swimUp = act.held(Action::Jump);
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
    static const player::InputMap defaults; // keyboard defaults, as in assets/input.json
    player::PlayerActions act = defaults.read(in, nullptr, mouseCaptured, false, dt);
    act.look = mouseCaptured ? vec2(in.mouseDelta.x, -in.mouseDelta.y) * s_.mouseSensitivity : vec2(0.0f);
    Locomotion loco;
    control(tr, pc, loco, act, time);
    body.position = tr.position;
    stepLocomotion(body, loco, world, mats, worldReady, voxelSize_, dt);
    tr.position = body.position;
}

} // namespace game
