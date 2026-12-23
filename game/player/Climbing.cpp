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
    mantleTime = j.value("mantleTime", mantleTime);
    ladders.clear();
    for (const auto& n : j.value("ladderMaterials", std::vector<std::string>{})) ladders.push_back(mats.id(n)); // throws if missing
}

float updateClimb(ClimbState& st, const ClimbRules& rules, const ClimbFrame& f, float yaw, const vox::CharacterBody& body,
                  vox::Locomotion& loco, const PlayerActions& act) {
    const double vs = f.voxelSize;
    const float maxStamina = rules.stamina * f.staminaFactor;
    if (st.stamina < 0.0f) st.stamina = maxStamina;
    // Distance climbed since the last frame (the physics step ran in between).
    float climbed = 0.0f;
    if (st.wasClimbing) climbed = static_cast<float>(std::max(0.0, body.position.y - st.lastY) * vs);
    st.lastY = body.position.y;
    st.wasClimbing = false;
    if (!f.allowed || !f.world) {
        st.climbing = false;
        st.mantle = 0.0f;
        return climbed;
    }

    // Probe the column just in front of the body at three heights: knees, chest, above the head.
    const dvec3 fwd(std::sin(yaw), 0.0, -std::cos(yaw));
    const dvec3 front = body.position + fwd * (body.halfWidth + rules.reach / vs);
    auto at = [&](double meters) { return floorToVoxel(front + dvec3(0.0, meters / vs, 0.0)); };
    auto solid = [&](double meters) { return f.world->blocks(at(meters)); };
    auto ladderAt = [&](double meters) {
        const MaterialId m = f.world->voxel(at(meters));
        return std::find(rules.ladders.begin(), rules.ladders.end(), m) != rules.ladders.end();
    };
    const double height = body.height * vs;
    const bool low = solid(0.3), mid = solid(height * 0.55), high = solid(height + 0.15);
    st.ladder = ladderAt(0.3) || ladderAt(height * 0.55);
    const bool wall = low || mid;

    const bool up = act.held(Action::Jump) || act.move.y > 0.3f;
    const bool down = act.move.y < -0.3f || act.held(Action::Crouch);

    // Stamina: regrows on the ground, used on walls.
    if (body.onGround && !st.climbing) st.stamina = std::min(maxStamina, st.stamina + rules.regen * f.dt);

    if (st.mantle > 0.0f) { // pulling over the edge: up and forward
        st.mantle -= f.dt;
        loco.mode = Locomotion::Mode::Fly;
        loco.wish = (dvec3(0, 1, 0) * 1.6 + fwd * 1.4) * static_cast<double>(rules.speed * f.speedFactor);
        loco.jump = loco.swimUp = false;
        st.wasClimbing = true;
        if (st.mantle <= 0.0f) st.climbing = false;
        return climbed;
    }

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
    // At the top: the wall ends at the knees, nothing at head height -> pull over the edge.
    if (up && low && !mid && !high) {
        st.mantle = rules.mantleTime;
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
    const double into = stuck || high ? -0.6 : 0.3;
    loco.wish = (dvec3(0, vertical, 0) + fwd * into + right * (static_cast<double>(act.move.x) * 0.5)) * static_cast<double>(speed);
    loco.jump = loco.swimUp = false;
    st.wasClimbing = true;
    return climbed;
}

} // namespace game::player
