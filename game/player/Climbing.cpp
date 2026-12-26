#include "Climbing.hpp"

#include "core/Log.hpp"
#include "physics/CharacterController.hpp"
#include "physics/Locomotion.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace game::player {

void ClimbRules::load(const nlohmann::json& j, const MaterialRegistry& mats) {
    speed = j.value("speed", speed);
    ladderSpeed = j.value("ladderSpeed", ladderSpeed);
    stamina = j.value("stamina", stamina);
    regen = j.value("regen", regen);
    minStart = j.value("minStart", minStart);
    reach = j.value("reach", reach);
    ladders.clear();
    for (const auto& n : j.value("ladderMaterials", std::vector<std::string>{})) ladders.push_back(mats.id(n)); // throws if missing
}

float updateClimb(ClimbState& st, const ClimbRules& rules, const ClimbFrame& f, float yaw, vox::CharacterBody& body,
                  vox::Locomotion& loco, const PlayerActions& act) {
    const double vs = f.voxelSize;
    const float maxStamina = rules.stamina * f.staminaFactor;
    if (st.stamina < 0.0f) st.stamina = maxStamina;
    // Distance climbed since the last frame (the physics step ran in between).
    float climbed = 0.0f;
    if (st.wasClimbing) climbed = static_cast<float>(std::max(0.0, body.position.y - st.lastY) * vs);
    st.lastY = body.position.y;
    st.wasClimbing = false;
    st.mantle = std::max(0.0f, st.mantle - f.dt);
    if (!f.allowed || !f.world) {
        st.climbing = false;
        return climbed;
    }

    // Probe the column just in front of the body at three heights: knees, chest, above the head.
    const dvec3 fwd(std::sin(yaw), 0.0, -std::cos(yaw));
    const dvec3 front = body.position + fwd * (body.halfWidth + rules.reach / vs);
    auto at = [&](double meters) { return floorToVoxel(front + dvec3(0.0, meters / vs, 0.0)); };
    auto solid = [&](double meters) { return f.world->blocks(at(meters)); };
    // A ladder may be one voxel thick with gaps between its rungs: look at every voxel up to the reach, and a little higher.
    auto ladderAt = [&](double meters) {
        for (double ahead = 0.5; ahead <= rules.reach / vs + 0.5; ahead += 1.0)
            for (double up = 0.0; up < 3.0; up += 1.0) {
                const MaterialId m = f.world->voxel(floorToVoxel(body.position + fwd * (body.halfWidth + ahead) + dvec3(0.0, meters / vs + up, 0.0)));
                if (std::find(rules.ladders.begin(), rules.ladders.end(), m) != rules.ladders.end()) return true;
            }
        return false;
    };
    const double height = body.height * vs;
    const bool low = solid(0.3), mid = solid(height * 0.55), high = solid(height + 0.15);
    st.ladder = ladderAt(0.3) || ladderAt(height * 0.55);
    const bool wall = low || mid;

    const bool up = act.held(Action::Jump) || act.move.y > 0.3f;
    const bool down = act.move.y < -0.3f || act.held(Action::Crouch);

    // Stamina: regrows on the ground, used on walls.
    if (body.onGround && !st.climbing) st.stamina = std::min(maxStamina, st.stamina + rules.regen * f.dt);

    if (!st.climbing) {
        // Start: jump held against a wall (ladders also with forward alone), enough stamina, not in water.
        const bool want = act.held(Action::Jump) && act.move.y > 0.3f;
        const bool canStart = st.ladder || st.stamina >= rules.minStart;
        if (wall && !body.inLiquid && canStart && (want || (st.ladder && act.move.y > 0.3f))) st.climbing = true;
        else return climbed;
    }

    // Leave the wall: nothing in front any more, back on the ground going down, or out of stamina.
    if (!wall || (body.onGround && down) || (!st.ladder && st.stamina <= 0.0f) || body.inLiquid) {
        st.climbing = false;
        return climbed;
    }
    // At the top: the wall ends below the chest -> pull over the edge onto the first free standing place on top.
    if (up && low && !mid && !high && f.mats) {
        const dvec3 half(body.halfWidth, 0.0, body.halfWidth);
        const dvec3 onto = body.position + fwd * (body.halfWidth * 2.0 + rules.reach / vs);
        for (double dy = 0.1; dy <= 1.3; dy += 0.1) {
            const dvec3 p = onto + dvec3(0.0, dy / vs, 0.0);
            if (CharacterController::overlaps(*f.world, *f.mats, p - half + dvec3(0, 1e-3, 0), p + half + dvec3(0, body.height, 0))) continue;
            if (!CharacterController::overlaps(*f.world, *f.mats, p - half - dvec3(0, 0.15 / vs, 0), p + half)) continue; // no ground under it
            body.stepOffset -= p.y - body.position.y; // the camera glides up like after a step
            body.position = p;
            body.velocity = dvec3(0);
            st.climbing = false;
            st.mantle = 1.0f; // counted for the statistics (`climb`)
            return climbed + static_cast<float>(dy);
        }
    } else if (up && !low && !mid) {
        st.climbing = false;
        return climbed;
    }
    if (!st.ladder) st.stamina = std::max(0.0f, st.stamina - f.dt);
    const float speed = (st.ladder ? rules.ladderSpeed : rules.speed) * f.speedFactor;
    const double vertical = up ? 1.0 : (down ? -1.0 : 0.0);
    loco.mode = Locomotion::Mode::Fly;
    // A little push into the wall keeps the body at it (the collision stops it), sideways with the stick. Stuck under a
    // bulge (going up, but hardly rising): lean back from the wall so the body gets around the overhang.
    const dvec3 right(-fwd.z, 0.0, fwd.x);
    const bool stuck = up && body.velocity.y * vs < speed * 0.25 && st.stamina < maxStamina - 0.2f;
    const double into = stuck ? -0.6 : 0.3;
    loco.wish = (dvec3(0, vertical, 0) + fwd * into + right * (static_cast<double>(act.move.x) * 0.5)) * static_cast<double>(speed);
    loco.jump = loco.swimUp = false;
    st.wasClimbing = true;
    return climbed;
}

} // namespace game::player
