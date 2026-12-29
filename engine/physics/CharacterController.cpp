#include "physics/CharacterController.hpp"

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
constexpr double SKIN = 1e-3;
}

bool CharacterController::overlaps(const World& world, const MaterialRegistry& mats, dvec3 min, dvec3 max, bool ice) {
    const i64vec3 lo = floorToVoxel(min);
    const i64vec3 hi = i64vec3(static_cast<i64>(std::ceil(max.x)) - 1, static_cast<i64>(std::ceil(max.y)) - 1,
                               static_cast<i64>(std::ceil(max.z)) - 1);
    for (i64 z = lo.z; z <= hi.z; ++z)
        for (i64 y = lo.y; y <= hi.y; ++y)
            for (i64 x = lo.x; x <= hi.x; ++x)
                if (world.blocks({x, y, z}, ice)) return true;
    return false;
}

// Whether the box reaches into a sheet of ice (D-W25).
bool CharacterController::inIce(const World& world, dvec3 min, dvec3 max) {
    const i64vec3 lo = floorToVoxel(min);
    const i64vec3 hi = i64vec3(static_cast<i64>(std::ceil(max.x)) - 1, static_cast<i64>(std::ceil(max.y)) - 1,
                               static_cast<i64>(std::ceil(max.z)) - 1);
    for (i64 z = lo.z; z <= hi.z; ++z)
        for (i64 y = lo.y; y <= hi.y; ++y)
            for (i64 x = lo.x; x <= hi.x; ++x)
                if (world.isIce({x, y, z}, world.voxel({x, y, z}))) return true;
    return false;
}

// Returns how far the box can move along `axis` (signed), stopping at the first solid layer.
double CharacterController::sweepAxis(const World& world, const MaterialRegistry& mats, dvec3 min, dvec3 max, int axis,
                                      double d, bool ice) {
    if (d == 0.0) return 0.0;
    const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
    const i64 lo1 = static_cast<i64>(std::floor(min[a1])), hi1 = static_cast<i64>(std::ceil(max[a1])) - 1;
    const i64 lo2 = static_cast<i64>(std::floor(min[a2])), hi2 = static_cast<i64>(std::ceil(max[a2])) - 1;
    auto layerSolid = [&](i64 i) {
        for (i64 u = lo1; u <= hi1; ++u)
            for (i64 v = lo2; v <= hi2; ++v) {
                i64vec3 p;
                p[axis] = i;
                p[a1] = u;
                p[a2] = v;
                if (world.blocks(p, ice)) return true;
            }
        return false;
    };
    if (d > 0) {
        const i64 first = static_cast<i64>(std::ceil(max[axis]));
        const i64 last = static_cast<i64>(std::ceil(max[axis] + d)) - 1;
        for (i64 i = first; i <= last; ++i)
            if (layerSolid(i)) return std::max(0.0, static_cast<double>(i) - max[axis] - SKIN);
    } else {
        const i64 first = static_cast<i64>(std::floor(min[axis])) - 1;
        const i64 last = static_cast<i64>(std::floor(min[axis] + d));
        for (i64 i = first; i >= last; --i)
            if (layerSolid(i)) return std::min(0.0, static_cast<double>(i + 1) - min[axis] + SKIN);
    }
    return d;
}

void CharacterController::move(CharacterBody& b, const World& world, const MaterialRegistry& mats, dvec3 delta, bool collide) {
    if (!collide) {
        b.position += delta;
        b.onGround = false;
        return;
    }
    auto bounds = [&](dvec3& mn, dvec3& mx) {
        mn = b.position - dvec3(b.halfWidth, 0, b.halfWidth);
        mx = b.position + dvec3(b.halfWidth, b.height, b.halfWidth);
    };
    dvec3 mn, mx;

    // Vertical first.
    bounds(mn, mx);
    // A dune has crept up on the body (D-G51): it stands on the sand again.
    if ((world.sandMoves() || world.stormMoves()) && overlaps(world, mats, mn, dvec3(mx.x, mn.y + 1.0, mx.z), false))
        for (int s = 1; s <= 400; ++s) { // normally a voxel or two; more only when days are skipped
            if (overlaps(world, mats, mn + dvec3(0, s, 0), mx + dvec3(0, s, 0), false)) continue;
            b.position.y = std::floor(b.position.y + SKIN) + s;
            b.stepOffset -= std::min(s, static_cast<int>(b.stepHeight));
            b.onGround = true;
            bounds(mn, mx);
            break;
        }
    // Ice (D-W25) carries what stands on it. A body standing in the sheet in the shallows (at the shore) climbs onto it
    // like onto a step; one that swims, or stands in too deep, has broken it open and is not held by it.
    bool ice = world.hasIce() && !b.inLiquid;
    if (ice && inIce(world, mn, mx)) {
        ice = false;
        for (int s = 1; b.onGround && s <= static_cast<int>(b.stepHeight); ++s) {
            if (overlaps(world, mats, mn + dvec3(0, s, 0), mx + dvec3(0, s, 0), true)) continue;
            b.position.y = std::floor(b.position.y + SKIN) + s;
            b.stepOffset -= s;
            ice = true;
            bounds(mn, mx);
            break;
        }
    }
    // Swimming up at the edge of a floe or in a hole: once the waist is out of the water, it pulls itself onto the ice (D-W45).
    if (!ice && world.hasIce() && delta.y > 0 && !b.onGround && inIce(world, mn, mx)) {
        for (int s = 1; s <= static_cast<int>(0.5 * b.height); ++s) {
            if (overlaps(world, mats, mn + dvec3(0, s, 0), mx + dvec3(0, s, 0), true)) continue;
            b.position.y = std::floor(b.position.y + SKIN) + s;
            b.stepOffset -= s;
            b.velocity.y = 0;
            b.onGround = ice = true;
            delta.y = 0;
            bounds(mn, mx);
            break;
        }
    }
    const double dy = sweepAxis(world, mats, mn, mx, 1, delta.y, ice);
    b.position.y += dy;
    const bool hitY = std::abs(dy - delta.y) > 1e-9;
    if (hitY) {
        if (delta.y < 0) b.onGround = true;
        b.velocity.y = 0;
    } else if (delta.y != 0) {
        b.onGround = false;
    }

    // Horizontal axes with step-up.
    for (int axis : {0, 2}) {
        const double d = delta[axis];
        if (d == 0) continue;
        bounds(mn, mx);
        const double allowed = sweepAxis(world, mats, mn, mx, axis, d, ice);
        if (std::abs(allowed - d) < 1e-9) {
            b.position[axis] += d;
            continue;
        }
        bool stepped = false;
        if (b.onGround || b.inLiquid) {
            for (int s = 1; s <= static_cast<int>(b.stepHeight); ++s) {
                dvec3 off(0);
                off[axis] = d;
                off.y = s;
                // Need head room for the raise and a free spot at the destination.
                if (overlaps(world, mats, mn + dvec3(0, s, 0), mx + dvec3(0, s, 0), ice)) break;
                if (!overlaps(world, mats, mn + off, mx + off, ice)) {
                    b.position += off;
                    b.stepOffset -= s;
                    stepped = true;
                    break;
                }
            }
        }
        if (!stepped) {
            b.position[axis] += allowed;
            b.velocity[axis] = 0;
        }
    }

    // Ground probe so standing still keeps onGround stable.
    if (delta.y <= 0) {
        bounds(mn, mx);
        b.onGround = std::abs(sweepAxis(world, mats, mn, mx, 1, -0.05, ice)) < 0.049;
    }
}

} // namespace vox
