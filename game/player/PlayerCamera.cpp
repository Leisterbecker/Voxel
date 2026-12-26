#include "PlayerCamera.hpp"

#include "../Player.hpp"
#include "core/Log.hpp"
#include "world/World.hpp"

#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace game::player {

namespace {
constexpr float PI = 3.14159265f;
// Exponential approach towards `target` with rate `k` (1/s).
float approach(float v, float target, float k, float dt) { return target + (v - target) * std::exp(-k * dt); }
float wrapAngle(float a) {
    a = std::fmod(a + PI, 2.0f * PI);
    if (a < 0) a += 2.0f * PI;
    return a - PI;
}
} // namespace

CameraSettings CameraSettings::fromJson(const nlohmann::json& j) {
    CameraSettings s;
    s.bob = j.value("bob", s.bob);
    s.roll = j.value("roll", s.roll);
    s.sprintFov = j.value("sprintFov", s.sprintFov);
    s.landing = j.value("landing", s.landing);
    s.crouchHeight = j.value("crouchHeight", s.crouchHeight);
    s.swimBob = j.value("swimBob", s.swimBob);
    s.flyBank = j.value("flyBank", s.flyBank);
    s.thirdPersonDistance = j.value("thirdPersonDistance", s.thirdPersonDistance);
    s.showBody = j.value("showBody", s.showBody);
    return s;
}

CameraSettings PlayerCamera::settingsFrom(const nlohmann::json& playerSettings) {
    return CameraSettings::fromJson(playerSettings.value("camera", nlohmann::json::object()));
}

void PlayerCamera::openLog(const std::string& path) {
    log_ = std::make_unique<std::ofstream>(path);
    if (!*log_) {
        log::error("Kamera-Log: {} laesst sich nicht schreiben", path);
        log_.reset();
        return;
    }
    *log_ << "t,dt,x,y,z,vx,vy,vz,onGround,inLiquid,crouch,stride,phase,air,swim,land,eyeY,eyeDy,roll,fov\n";
}

void PlayerCamera::beforeStep(CameraRig& rig, const CharacterBody& body) const {
    rig.prevVelY = body.velocity.y * voxelSize_;
}

dvec3 PlayerCamera::bodyFeet(const Transform& tr, const CharacterBody& body) const {
    return tr.position + dvec3(0.0, body.stepOffset, 0.0);
}

bool PlayerCamera::bodyVisible(const CameraRig& rig, const PlayerControl& pc) const {
    return rig.thirdPerson || (s_.showBody && !pc.flying);
}

const CameraView& PlayerCamera::update(CameraRig& rig, PlayerAvatar& avatar, const Transform& tr, const CharacterBody& body,
                                       const PlayerControl& pc, const World& world, const Frame& f) {
    const float dt = std::clamp(f.dt, 0.0f, 0.1f);
    const float walkSpeed = f.walkSpeed, baseFovDeg = f.baseFovDeg;
    rig.time += dt;
    BodyAnim& an = avatar.anim();
    const bool flying = pc.flying;
    const bool grounded = body.onGround && !flying;
    const bool swimming = body.inLiquid && !body.onGround && !flying;
    const dvec3 velM = body.velocity * static_cast<double>(voxelSize_);
    const float speed = static_cast<float>(glm::length(dvec2(velM.x, velM.z)));

    // Landing: a damped spring, kicked by the fall speed at touchdown.
    if (grounded && !rig.wasOnGround && !body.inLiquid) {
        const float impact = static_cast<float>(-rig.prevVelY);
        if (impact > 2.5f) rig.landVel += std::min((impact - 2.0f) * 0.16f, 2.6f) * s_.landing;
    }
    rig.wasOnGround = grounded;
    {
        // Semi-implicit Euler in steps of <= 1/240 s: stable at any frame rate (lavapipe runs at a few fps).
        const float w = 10.0f, zeta = 0.75f;
        const int n = std::max(1, static_cast<int>(std::ceil(dt * 240.0f)));
        const float h = dt / static_cast<float>(n);
        for (int i = 0; i < n; ++i) {
            rig.landVel += (-w * w * rig.landDip - 2.0f * zeta * w * rig.landVel) * h;
            rig.landDip = std::clamp(rig.landDip + rig.landVel * h, -0.05f, 0.3f);
        }
    }

    // Gait: the cycle advances with the distance (one step per half cycle; longer steps when faster).
    const float moving = grounded ? speed : 0.0f;
    an.speed = approach(an.speed, moving, 10.0f, dt);
    an.stride = approach(an.stride, walkSpeed > 0 ? moving / walkSpeed : 0.0f, 8.0f, dt);
    if (an.stride < 0.03f && grounded) {
        // Standing still: finish the step to the neutral pose (sin = 0).
        const float target = std::round(an.phase / PI) * PI;
        an.phase = approach(an.phase, target, 6.0f, dt);
    }
    const float stepLength = 0.62f + 0.07f * an.speed; // m per step
    an.phase += an.speed * dt / stepLength * PI;
    an.phase = std::fmod(an.phase, 4.0f * PI);
    an.crouch = approach(an.crouch, pc.crouched ? 1.0f : 0.0f, 10.0f, dt);
    an.air = approach(an.air, (!grounded && !swimming && !flying) ? 1.0f : (flying ? 0.4f : 0.0f), 8.0f, dt);
    an.swim = approach(an.swim, swimming ? 1.0f : 0.0f, 4.0f, dt);
    an.swimPhase += dt * (1.6f + 0.6f * speed);
    an.land = rig.landDip;
    an.action = std::max(0.0f, an.action - dt / 0.35f);
    for (int h = 0; h < 2; ++h) an.hold[h] = approach(an.hold[h], avatar.holding(h) ? 1.0f : 0.0f, 8.0f, dt);
    an.lookYaw = tr.yaw;
    an.lookPitch = tr.pitch;
    // Body heading: follows the look when moving; standing, the feet only turn when the head turns too far.
    {
        const float delta = wrapAngle(tr.yaw - an.bodyYaw);
        if (speed > 0.3f || flying || swimming) an.bodyYaw += delta * (1.0f - std::exp(-10.0f * dt));
        else if (std::abs(delta) > 0.85f) an.bodyYaw += delta - std::copysign(0.85f, delta);
        an.bodyYaw = wrapAngle(an.bodyYaw);
    }
    avatar.computePose();

    // Eye: neck joint of the posed body + head offset rotated with the look. The gait bounce can be scaled
    // (settings.bob) by blending with the pose without the gait.
    const Appearance& a = avatar.appearance();
    vec3 eyeBody = eyeInBody(a, an, avatar.pose());
    if (s_.bob != 1.0f) {
        BodyAnim still = an;
        still.stride = 0.0f;
        PoseResult p;
        poseBody(avatar.model(), a, still, p);
        eyeBody = glm::mix(eyeInBody(a, still, p), eyeBody, s_.bob);
    }
    const glm::quat bodyQ = glm::angleAxis(-an.bodyYaw, vec3(0, 1, 0));
    vec3 eyeM = bodyQ * eyeBody;
    // Swimming: a slow float instead of the steps.
    eyeM.y += an.swim * s_.swimBob * std::sin(rig.time * 1.7f);
    if (flying) eyeM = vec3(0.0f, f.eyeHeight, 0.0f);

    // Roll: a little with each step, banking when turning in flight, a slow sway in water.
    float rollTarget = 0.0f;
    const float walk = std::min(an.stride, 1.0f), run = std::clamp(an.stride - 1.0f, 0.0f, 1.0f);
    rollTarget += glm::radians(s_.roll) * std::sin(an.phase) * (walk + 0.6f * run) * (grounded ? 1.0f : 0.0f) * s_.bob;
    rollTarget += an.swim * glm::radians(0.8f) * std::sin(rig.time * 0.9f);
    if (flying && f.interactive && dt > 0) {
        const float yawRate = wrapAngle(tr.yaw - rig.prevYaw) / dt;
        rollTarget += std::clamp(yawRate * 0.02f, -0.12f, 0.12f) * s_.flyBank;
    }
    rig.prevYaw = tr.yaw;
    rig.roll = approach(rig.roll, rollTarget, flying ? 4.0f : 12.0f, dt);

    // Field of view: wider when sprinting forward on the ground (or flying fast).
    const vec3 fwd(std::cos(tr.pitch) * std::sin(tr.yaw), std::sin(tr.pitch), -std::cos(tr.pitch) * std::cos(tr.yaw));
    const float forwardSpeed = static_cast<float>(glm::dot(vec2(velM.x, velM.z), glm::normalize(vec2(fwd.x, fwd.z) + 1e-6f)));
    float fovTarget = 0.0f;
    if (grounded && pc.sprinting && walkSpeed > 0)
        fovTarget = s_.sprintFov * std::clamp((forwardSpeed - walkSpeed) / (walkSpeed * 0.6f), 0.0f, 1.0f);
    if (flying && pc.sprinting) fovTarget = s_.sprintFov * 0.7f;
    rig.fovAdd = approach(rig.fovAdd, fovTarget, 5.0f, dt);

    CameraView& v = rig.view;
    const dvec3 feet = bodyFeet(tr, body);
    v.eye = feet + dvec3(eyeM) / static_cast<double>(voxelSize_);
    v.head = v.eye;
    v.forward = fwd;
    vec3 right = glm::normalize(glm::cross(fwd, vec3(0, 1, 0)));
    vec3 up = glm::cross(right, fwd);
    const float cr = std::cos(rig.roll), sr = std::sin(rig.roll);
    v.right = right * cr + up * sr;
    v.up = up * cr - right * sr;
    v.fovDeg = baseFovDeg + rig.fovAdd;
    if (rig.thirdPerson) {
        // Behind and slightly above the head, pulled in front of walls.
        const dvec3 dir = -dvec3(fwd) + dvec3(0, 0.25, 0);
        const dvec3 d = glm::normalize(dir);
        const double want = s_.thirdPersonDistance / voxelSize_;
        double dist = want;
        // Bushes give way (D-R32): the camera looks through them, but does not stop among their leaves.
        const double gap = 0.25 / voxelSize_;
        double from = 0.0, open = 0.0;
        for (;;) {
            const auto hit = world.raycast(v.eye + d * from, d, want - from);
            const double end = hit ? from + hit->distance : want;
            if (end - from > gap || from == 0.0) open = std::max(0.0, hit ? end - gap : want);
            if (!hit || !world.isBrush(hit->voxel, hit->material)) break;
            from = end + 0.5;
            if (from >= want) break;
        }
        dist = open;
        v.eye += d * dist;
    }

    if (log_) {
        logTime_ += dt;
        const double eyeY = v.eye.y * voxelSize_;
        const double baseY = (tr.position.y) * voxelSize_ + a.p.hipHeight + 0.12 + a.p.torso + a.p.eyeAboveNeck;
        *log_ << std::format("{:.4f},{:.4f},{:.3f},{:.3f},{:.3f},{:.3f},{:.3f},{:.3f},{},{},{:.3f},{:.3f},{:.3f},{:.3f},{:.3f},{:.4f},{:.4f},{:.4f},{:.3f},{:.2f}\n",
                             logTime_, dt, tr.position.x * voxelSize_, tr.position.y * voxelSize_, tr.position.z * voxelSize_,
                             velM.x, velM.y, velM.z, body.onGround ? 1 : 0, body.inLiquid ? 1 : 0, an.crouch, an.stride,
                             an.phase, an.air, an.swim, an.land, eyeY, eyeY - baseY, glm::degrees(rig.roll), v.fovDeg);
    }
    return v;
}

} // namespace game::player
