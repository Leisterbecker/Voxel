// Creature motion per locomotor (walker, hopper, climber, bird) and the voxel world queries they use.
// Walkers and climbers on the ground use the shared physics (Locomotion + CharacterBody, game/Movement) while they
// are inside the physics radius; everything else is kinematic: hops and flights are ballistic/arc segments,
// climbing follows a vertical trunk axis, far creatures follow the generator surface.
#include "CreatureSystem.hpp"

#include "../Components.hpp"
#include "core/Hash.hpp"
#include "core/JobSystem.hpp"
#include "core/Log.hpp"
#include "physics/Locomotion.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace game::creatures {

namespace {

constexpr float PI = 3.14159265f;

float wrapAngle(float a) {
    while (a > PI) a -= 2 * PI;
    while (a < -PI) a += 2 * PI;
    return a;
}
float yawOf(dvec3 d) { return static_cast<float>(std::atan2(d.x, -d.z)); }
dvec3 forwardOf(float yaw) { return {std::sin(yaw), 0.0, -std::cos(yaw)}; }
float turnTowards(float yaw, float target, float maxStep) {
    const float d = wrapAngle(target - yaw);
    return wrapAngle(yaw + std::clamp(d, -maxStep, maxStep));
}
dvec3 flat(dvec3 v) { return {v.x, 0.0, v.z}; }
double flatLen(dvec3 v) { return std::sqrt(v.x * v.x + v.z * v.z); }
dvec3 rotateY(dvec3 v, double a) { return {v.x * std::cos(a) - v.z * std::sin(a), v.y, v.x * std::sin(a) + v.z * std::cos(a)}; }

} // namespace

// ---------------------------------------------------------------------------------------------------------------
// World queries
// ---------------------------------------------------------------------------------------------------------------

bool CreatureSystem::loaded(const CreatureContext& ctx, dvec3 p) const {
    bool l = false;
    ctx.world->voxel(floorToVoxel(p), &l);
    return l;
}

bool CreatureSystem::groundBelow(const CreatureContext& ctx, dvec3 p, double maxDown, double& groundY, bool* liquid,
                                 bool stopAtLiquid) const {
    const i64vec3 v = floorToVoxel(p);
    const int n = static_cast<int>(maxDown) + 1;
    for (int i = 0; i < n; ++i) {
        bool l = false;
        const MaterialId m = ctx.world->voxel(v - i64vec3(0, i, 0), &l);
        if (!l) return false;
        const i64vec3 at = v - i64vec3(0, i, 0);
        bool isLiquid = ctx.materials->isLiquid(m);
        i64vec3 wet = at;
        MaterialId wm = m;
        if (!isLiquid && stopAtLiquid && m != AIR && !ctx.materials->isSolid(m)) {
            // A reed stem or lily standing in the water replaces the water voxels of its column: look beside it.
            static const int DX[4] = {1, -1, 0, 0}, DZ[4] = {0, 0, 1, -1};
            for (int k = 0; k < 4 && !isLiquid; ++k) {
                wet = at + i64vec3(DX[k], 0, DZ[k]);
                wm = ctx.world->voxel(wet);
                isLiquid = ctx.materials->isLiquid(wm);
            }
        }
        // Ice that carries (D-W25) is ground: nothing swims there, everything walks on it.
        const bool ice = isLiquid && ctx.world->hasIce() && ctx.world->isIce(wet, wm);
        if (ice) isLiquid = false;
        if ((isLiquid && stopAtLiquid) || ice || (ctx.materials->isSolid(m) && !ctx.world->isBrush(at, m))) { // bushes carry nobody (D-R32)
            groundY = static_cast<double>(v.y - i + 1);
            if (liquid) *liquid = isLiquid;
            return true;
        }
    }
    return false;
}

double CreatureSystem::terrainHeight(const CreatureContext& ctx, dvec3 p) const {
    double g;
    if (loaded(ctx, p) && groundBelow(ctx, p, 60.0 / voxelSize_, g, nullptr, false)) return g;
    return std::ceil(ctx.generator->surfaceAt(p.x, p.z).height);
}

bool CreatureSystem::findTree(const CreatureContext& ctx, dvec3 around, double radius, u64 seed, dvec3& trunk) const {
    if (!loaded(ctx, around)) return false;
    Rng rng(seed ^ 0x7EE5);
    const double toV = 1.0 / voxelSize_;
    double best = 1e30;
    bool found = false;
    const double heights[] = {1.0, 2.2, 3.5};
    for (int i = 0; i < 700; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * radius;
        const dvec3 q = around + dvec3(std::cos(a) * r, heights[i % 3] * toV, std::sin(a) * r);
        bool l = false;
        const MaterialId m = ctx.world->voxel(floorToVoxel(q), &l);
        if (!l || m >= trunk_.size() || !trunk_[m]) continue;
        if (r < best) {
            best = r;
            trunk = dvec3(std::floor(q.x) + 0.5, std::floor(q.y), std::floor(q.z) + 0.5);
            found = true;
        }
    }
    return found;
}

bool CreatureSystem::findFlower(const CreatureContext& ctx, dvec3 around, double radius, Rng& rng, int tries, dvec3& top, bool anyPlant) const {
    // From 1.5 m above the point down to the first voxel that is not air: a flower head if that is a flower material.
    const double toV = 1.0 / voxelSize_;
    const int maxDown = static_cast<int>(4.0 * toV);
    for (int i = 0; i < tries; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * radius;
        const dvec3 q = around + dvec3(std::cos(a) * r, 1.5 * toV, std::sin(a) * r);
        if (!loaded(ctx, q)) continue;
        i64vec3 v = floorToVoxel(q);
        if (ctx.world->voxel(v) != AIR) continue;
        for (int k = 0; k < maxDown; ++k) {
            --v.y;
            const MaterialId m = ctx.world->voxel(v);
            if (m == AIR) continue; // flowers are plants (not solid): the first voxel that is not air
            if ((m < flower_.size() && flower_[m]) || (anyPlant && ctx.materials->isPlant(m))) { // caterpillars: any plant
                top = dvec3(static_cast<double>(v.x) + 0.5, static_cast<double>(v.y + 1), static_cast<double>(v.z) + 0.5);
                return true;
            }
            break;
        }
    }
    return false;
}

bool CreatureSystem::findTreeNest(const CreatureContext& ctx, dvec3 around, u64 seed, dvec3& nest) const {
    // A trunk within 25 m, then sideways out of the bark at 2-4 m until the air: the entrance hole.
    const double toV = 1.0 / voxelSize_;
    dvec3 trunk;
    if (!findTree(ctx, around, 25.0 * toV, seed, trunk)) return false;
    Rng rng(seed ^ 0x4E57);
    for (int i = 0; i < 12; ++i) {
        const double ang = rng.uniform() * 2 * PI;
        const dvec3 dir(std::cos(ang), 0, std::sin(ang));
        const double g = terrainHeight(ctx, trunk);
        dvec3 p(trunk.x, g + rng.range(1.8f, 4.0f) * toV, trunk.z);
        if (!loaded(ctx, p) || p.y < trunk.y - 2.0 * toV) continue;
        const MaterialId at = ctx.world->voxel(floorToVoxel(p));
        if (at >= trunk_.size() || !trunk_[at]) continue; // the trunk is thinner up there
        for (int k = 0; k < static_cast<int>(1.5 * toV); ++k) {
            p += dir;
            const MaterialId m = ctx.world->voxel(floorToVoxel(p));
            if (m < trunk_.size() && trunk_[m]) continue;
            if (ctx.materials->isSolid(m)) break; // a branch or leaves right at the bark: another side
            nest = dvec3(std::floor(p.x) + 0.5, std::floor(p.y) + 0.5, std::floor(p.z) + 0.5);
            return true;
        }
    }
    return false;
}

// Stork nest (D-C36): the highest top within the radius - a crown, a roof, a ruined tower - at least 6 m above the
// generator ground and open to the sky (searched down from above, so the first hit is the top).
bool CreatureSystem::findNestTop(const CreatureContext& ctx, dvec3 around, double radius, u64 seed, dvec3& nest) const {
    Rng rng(seed ^ 0x570C);
    const double toV = 1.0 / voxelSize_;
    double best = 6.0;
    bool found = false;
    for (int i = 0; i < 72; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * radius;
        const dvec3 q = around + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        const double ground = ctx.generator->surfaceAt(q.x, q.z).height;
        if (!loaded(ctx, dvec3(q.x, ground, q.z))) continue;
        for (double y = ground + 32.0 * toV; y > ground + best * toV; y -= 1.0) {
            const MaterialId m = ctx.world->voxel(floorToVoxel(dvec3(q.x, y, q.z)));
            if (m == AIR) continue;
            if (ctx.materials->isSolid(m) && !ctx.materials->isLiquid(m)) {
                best = (y - ground) * voxelSize_;
                nest = dvec3(std::floor(q.x) + 0.5, std::floor(y) + 1.0 + 0.3 * toV, std::floor(q.z) + 0.5); // the floor of the cup: the nest sits half in the top
                found = true;
            }
            break;
        }
    }
    return found;
}

// Kestrel (D-C44): the nearest place of one of the species' ledge kinds (towers, ruins, farmsteads, the village) within
// its radius, from the generator's points of interest; the anchor is the place's center on the ground. The first lookup
// in a region can take seconds (the places are built then), so it runs in a job, one per species and 100-m cell.
const CreatureSystem::BuildingLookup* CreatureSystem::findBuilding(const CreatureContext& ctx, size_t species, dvec3 around) {
    const SpeciesDef& sp = cfg_.species[species];
    if (sp.ledges.empty() || !ctx.generator) return nullptr;
    if (!ledgesChecked_) { // unknown kinds are an error in creatures.json
        ledgesChecked_ = true;
        const auto kinds = ctx.generator->pointOfInterestKinds();
        for (const SpeciesDef& s : cfg_.species)
            for (const std::string& n : s.ledges)
                if (std::none_of(kinds.begin(), kinds.end(), [&](const auto& k) { return k.first == n; }))
                    throw std::runtime_error("creatures.json: unbekannte Ortsart '" + n + "' in ledges bei " + s.id);
    }
    const double cell = 100.0 / voxelSize_;
    const i64 cx = static_cast<i64>(std::floor(around.x / cell)), cz = static_cast<i64>(std::floor(around.z / cell));
    const u64 key = hashCombine(hashCombine(static_cast<u64>(species), static_cast<u64>(cx)), static_cast<u64>(cz));
    auto& slot = buildings_[key];
    if (!slot) {
        slot = std::make_shared<BuildingLookup>();
        ++buildingSearches_;
        const dvec3 center((static_cast<double>(cx) + 0.5) * cell, around.y, (static_cast<double>(cz) + 0.5) * cell);
        auto run = [r = slot, gen = ctx.generator, kinds = sp.ledges, center, radius = sp.ledgeRadius / voxelSize_] {
            const auto t0 = std::chrono::steady_clock::now();
            double best = 1e30;
            for (const PointOfInterest& p : gen->pointsOfInterest(center, radius)) {
                if (std::find(kinds.begin(), kinds.end(), p.kind) == kinds.end()) continue;
                const double d = glm::length(dvec2(p.position.x - center.x, p.position.z - center.z));
                if (d < best) {
                    best = d;
                    r->anchor = p.position;
                }
            }
            r->found = best < 1e29;
            r->ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            r->done = true;
        };
        if (ctx.jobs) ctx.jobs->submit(-1.0f, std::move(run), "Tiere");
        else run();
    }
    return slot.get();
}

// Moves a ledge bird's home to its building once the lookup is there (D-C44).
void CreatureSystem::settleAtBuilding(const CreatureContext& ctx, Creature& c, Motion& m, dvec3 around) {
    const BuildingLookup* r = findBuilding(ctx, c.species, around);
    m.buildingPending = r && !r->done;
    if (!r || !r->done || !r->found) return;
    buildingMaxMs_ = std::max(buildingMaxMs_, r->ms);
    ++buildingsFound_;
    m.building = r->anchor;
    m.hasBuilding = true;
    c.home = r->anchor;
}

// A top or ledge on the building: random columns around its anchor, searched down from above; the first hit must be
// masonry or wood of the building (not a crown, a bush or water) at least 3.5 m above the generator ground.
bool CreatureSystem::findLedge(const CreatureContext& ctx, dvec3 building, u64 seed, dvec3& ledge) const {
    Rng rng(seed ^ 0x1ED6E);
    const double toV = 1.0 / voxelSize_;
    for (int i = 0; i < 60; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * 14.0 * toV;
        const dvec3 q = building + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        const double ground = ctx.generator->surfaceAt(q.x, q.z).height;
        if (!loaded(ctx, dvec3(q.x, ground + 4.0 * toV, q.z))) continue; // voxels not loaded higher up read as air
        for (double y = ground + 40.0 * toV; y > ground + 3.5 * toV; y -= 1.0) {
            const MaterialId m = ctx.world->voxel(floorToVoxel(dvec3(q.x, y, q.z)));
            if (m == AIR) continue;
            if (ctx.materials->isSolid(m) && !ctx.materials->isLiquid(m) && !ctx.materials->isPlant(m) &&
                !(m < foliage_.size() && (foliage_[m] || trunk_[m]))) {
                ledge = dvec3(std::floor(q.x) + 0.5, std::floor(y) + 1.0, std::floor(q.z) + 0.5);
                return true;
            }
            break;
        }
    }
    return false;
}

bool CreatureSystem::findLookout(const CreatureContext& ctx, dvec3 around, double radius, u64 seed, dvec3& spot) const {
    // The highest ground among random points (rocks, root plates, hill tops), a little above the surroundings.
    Rng rng(seed ^ 0x100C);
    const double toV = 1.0 / voxelSize_;
    const double base = terrainHeight(ctx, around + dvec3(0, 3.0 * toV, 0));
    double best = base + 0.3 * toV;
    bool found = false;
    for (int i = 0; i < 40; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * radius;
        const dvec3 q = around + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        if (!loaded(ctx, q)) continue;
        double g;
        if (!groundBelow(ctx, dvec3(q.x, base + 6.0 * toV, q.z), 12.0 * toV, g, nullptr, true)) continue;
        const MaterialId top = ctx.world->voxel(floorToVoxel(dvec3(q.x, g - 0.5, q.z)));
        if (ctx.materials->isPlant(top) || (top < foliage_.size() && foliage_[top])) continue; // a rock, not the top of a bush
        if (g > best) {
            best = g;
            spot = dvec3(q.x, g, q.z);
            found = true;
        }
    }
    return found;
}

bool CreatureSystem::findPerch(const CreatureContext& ctx, dvec3 around, double radius, u64 seed, dvec3 away, dvec3& perch,
                               vec2 heights) const {
    Rng rng(seed ^ 0x9E7C);
    const double toV = 1.0 / voxelSize_;
    const dvec3 center = around + flat(away) * radius * 0.6;
    const double base = terrainHeight(ctx, center + dvec3(0, 3.0 * toV, 0));
    for (int i = 0; i < 40; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * radius;
        const dvec3 top = dvec3(center.x + std::cos(a) * r, base + rng.range(heights.x, heights.y) * toV, center.z + std::sin(a) * r);
        if (!loaded(ctx, top)) continue;
        const i64vec3 v = floorToVoxel(top);
        if (ctx.materials->isSolid(ctx.world->voxel(v))) continue; // start in the open
        for (int k = 1; k < static_cast<int>((heights.y + 1.0f) * toV); ++k) {
            const i64vec3 q = v - i64vec3(0, k, 0);
            const MaterialId m = ctx.world->voxel(q);
            if (ctx.materials->isLiquid(m)) break;
            if (!ctx.materials->isSolid(m)) continue;
            if (m < foliage_.size() && (foliage_[m] || trunk_[m]) && static_cast<double>(q.y + 1) > base + std::max(0.4, heights.x * 0.6) * toV) {
                perch = dvec3(static_cast<double>(q.x) + 0.5, static_cast<double>(q.y + 1), static_cast<double>(q.z) + 0.5);
                return true;
            }
            break;
        }
    }
    return false;
}

bool CreatureSystem::findWater(const CreatureContext& ctx, dvec3 around, double radius, dvec3& water) const {
    if (!loaded(ctx, around)) return false;
    const double toV = 1.0 / voxelSize_;
    for (double r = 0.0; r <= radius; r += 0.5 * toV)
        for (int k = 0; k < (r == 0.0 ? 1 : 16); ++k) {
            const double a = k * PI / 8;
            const dvec3 q = around + dvec3(std::cos(a) * r, 2.0 * toV, std::sin(a) * r);
            double g;
            bool liquid = false;
            if (groundBelow(ctx, q, 6.0 * toV, g, &liquid) && liquid) {
                water = dvec3(q.x, g, q.z);
                return true;
            }
        }
    return false;
}

bool CreatureSystem::waterColumn(const CreatureContext& ctx, dvec3 p, double& surface, double& depth) const {
    const double toV = 1.0 / voxelSize_;
    bool liquid = false;
    if (!groundBelow(ctx, p + dvec3(0, 3.0 * toV, 0), 7.0 * toV, surface, &liquid) || !liquid) return false;
    double bottom;
    depth = groundBelow(ctx, dvec3(p.x, surface - 0.5, p.z), 12.0 * toV, bottom, nullptr, false) ? (surface - bottom) * voxelSize_ : 12.0;
    return true;
}

bool CreatureSystem::clearOfReeds(const CreatureContext& ctx, dvec3 p) const {
    for (int k = 0; k < 8; ++k)
        if (ctx.world->voxel(floorToVoxel(p + rotateY(dvec3(0.7 / voxelSize_, 2.5, 0), k * PI / 4))) != AIR) return false;
    return true;
}

bool CreatureSystem::findOpenWater(const CreatureContext& ctx, dvec3 around, double radius, double minDepth, u64 seed, dvec3 away,
                                   dvec3& water) const {
    Rng rng(seed ^ 0x3A7E);
    const double toV = 1.0 / voxelSize_;
    const bool directed = flatLen(away) > 1e-6;
    const double base = directed ? std::atan2(away.z, away.x) : 0.0;
    // Reeds are water to swim through, but not where to go: clear spots first, then clear ones farther away, then any.
    for (int i = 0; i < 44; ++i) {
        const bool wide = i >= 16 && i < 32;
        const double a = directed ? base + rng.range(-1.0f, 1.0f) * (0.4 + i % 16 * 0.1) : rng.uniform() * 2 * PI;
        const double r = (directed ? rng.range(0.35f, 1.0f) * radius : std::sqrt(rng.uniform()) * radius) * (wide && !directed ? 2.5 : 1.0);
        const dvec3 q = around + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        double surf, depth;
        if (!waterColumn(ctx, q, surf, depth) || depth < minDepth) continue;
        if (i < 32 && !clearOfReeds(ctx, dvec3(q.x, surf, q.z))) continue;
        bool open = true;
        for (int k = 0; k < 4 && open; ++k) {
            double s2, d2;
            open = waterColumn(ctx, q + rotateY(dvec3(0.6 * toV, 0, 0), k * PI / 2), s2, d2) && std::abs(s2 - surf) < 1.5;
        }
        if (!open) continue;
        water = dvec3(q.x, surf, q.z);
        return true;
    }
    return false;
}

void CreatureSystem::checkIce(const CreatureContext& ctx, const SpeciesDef& sp, dvec3 pos, Motion& m, float dt) const {
    if (!ctx.world->hasIce() && !m.waterFrozen) return; // nothing frozen, nothing to thaw
    if (m.mode == Motion::Mode::Water || m.mode == Motion::Mode::Hidden || (!m.hasWater && !m.waterFrozen)) return;
    double surf, depth;
    if (m.hasWater) {
        if (waterColumn(ctx, m.water, surf, depth)) return; // still open
        m.hasWater = false;
        m.waterFrozen = true;
        m.waterRetry = 0.0f;
    }
    if ((m.waterRetry -= dt) > 0.0f) return;
    m.waterRetry = 15.0f;
    const double toV = 1.0 / voxelSize_;
    dvec3 open;
    if (waterColumn(ctx, m.water, surf, depth)) open = m.water; // thawed
    else if (!findOpenWater(ctx, pos, std::max(sp.waterDistance * 6.0, 60.0) * toV, sp.swims ? sp.swimDepth : 0.0, hashCombine(static_cast<u64>(pos.x), static_cast<u64>(pos.z)), dvec3(0), open))
        return; // all frozen around here: stays on land and the ice
    m.water = open;
    m.hasWater = true;
    m.waterFrozen = false;
}

bool CreatureSystem::liftOntoIce(const CreatureContext& ctx, dvec3& p) const {
    const double toV = 1.0 / voxelSize_;
    double g;
    bool liquid = false;
    if (!groundBelow(ctx, p + dvec3(0, 0.6 * toV, 0), 1.2 * toV, g, &liquid) || liquid || g <= p.y + 1e-3) return false;
    const i64vec3 top = floorToVoxel(dvec3(p.x, g - 0.5, p.z));
    if (!ctx.world->isIce(top, ctx.world->voxel(top))) {
        // Reeds stand in for the water of their column: the ice is beside them.
        static const int DX[4] = {1, -1, 0, 0}, DZ[4] = {0, 0, 1, -1};
        bool ice = false;
        for (int k = 0; k < 4 && !ice; ++k) ice = ctx.world->isIce(top + i64vec3(DX[k], 0, DZ[k]), ctx.world->voxel(top + i64vec3(DX[k], 0, DZ[k])));
        if (!ice) return false;
    }
    p.y = g;
    return true;
}

// Ground under p (level-0 voxels) and the water standing on it (m), searched from `up` above to `down` below p.
bool CreatureSystem::wadeSpot(const CreatureContext& ctx, dvec3 p, double up, double down, double& ground, double& depth) const {
    bool liquid = false;
    double top;
    if (!groundBelow(ctx, p + dvec3(0, up, 0), up + down, top, &liquid)) return false;
    ground = top;
    depth = 0.0;
    if (!liquid) return true;
    if (!groundBelow(ctx, dvec3(p.x, top - 0.5, p.z), 2.0 / voxelSize_, ground, nullptr, false)) return false; // deep
    depth = (top - ground) * voxelSize_;
    return true;
}

// Shallow water to fish in, best of several samples: open (no reeds around), nearest to the middle of the wading depths.
bool CreatureSystem::findShallow(const CreatureContext& ctx, const SpeciesDef& sp, dvec3 around, double radius, u64 seed, dvec3 away, dvec3& spot) const {
    Rng rng(seed ^ 0x3E40);
    const double toV = 1.0 / voxelSize_;
    const bool directed = flatLen(away) > 1e-6;
    const double base = directed ? std::atan2(away.z, away.x) : 0.0;
    int found = 0;
    double best = 1e9;
    for (int i = 0; i < 60 && found < 6; ++i) {
        const double a = directed ? base + rng.range(-1.0f, 1.0f) * (0.4 + i * 0.05) : rng.uniform() * 2 * PI;
        const double r = directed ? rng.range(0.4f, 1.0f) * radius : std::sqrt(rng.uniform()) * radius;
        const dvec3 q = around + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        double g, depth;
        if (!loaded(ctx, q) || !wadeSpot(ctx, q, 4.0 * toV, 6.0 * toV, g, depth) || depth < sp.wadeDepth.x || depth > sp.wadeDepth.y) continue;
        ++found;
        double off = std::abs(depth - 0.5 * (sp.wadeDepth.x + sp.wadeDepth.y));
        for (int k = 0; k < 8; ++k) // reeds at chest height within reach
            if (ctx.world->voxel(floorToVoxel(dvec3(q.x, g, q.z) + dvec3(std::cos(k * PI / 4) * 0.6, depth + 0.4, std::sin(k * PI / 4) * 0.6) * toV)) != AIR) off += 0.1;
        if (off < best) {
            best = off;
            spot = dvec3(q.x, g, q.z);
        }
    }
    return found > 0;
}

bool CreatureSystem::findMud(const CreatureContext& ctx, dvec3 around, double radius, bool& found, dvec3& mud) {
    const double toV = 1.0 / voxelSize_;
    const double cell = 16.0 * toV;
    const u64 key = hashCombine(static_cast<u64>(static_cast<i64>(std::floor(around.x / cell))),
                                static_cast<u64>(static_cast<i64>(std::floor(around.z / cell))));
    MudSpot& best = mudCache_[key];
    if (best.done) {
        mud = best.pos;
        found = best.found;
        return true;
    }
    found = false;
    if (mudSlices_++ > 0) return false; // another search had its slice this frame
    const auto t0 = std::chrono::steady_clock::now();
    constexpr u8 MUD = 64, WET = 128; // SurfaceInfo::ground bits (WorldGenerator COL_MUD, COL_WET)
    // Rings of 2-m samples from the cell center outwards; the first ring with wet mud (wallow core) wins,
    // plain muddy ground only if no wallow is in range.
    const dvec3 c((std::floor(around.x / cell) + 0.5) * cell, 0, (std::floor(around.z / cell) + 0.5) * cell);
    bool& bestWet = best.wet;
    double& bestD = best.distance;
    const double step = 2.0 * toV;
    for (; best.radius <= radius && !bestWet; best.radius += step) {
        if (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() > 1.5) { // go on next time
            mudSearchMs_ += 1.5;
            return false;
        }
        const double r = best.radius;
        const int n = r == 0 ? 1 : std::max(6, static_cast<int>(2 * PI * r / step));
        for (int k = 0; k < n; ++k) {
            const double a = k * 2 * PI / n;
            const double x = c.x + std::cos(a) * r, z = c.z + std::sin(a) * r;
            const auto s = ctx.generator->surfaceAt(x, z);
            if (!(s.ground & (MUD | WET)) || s.water > s.height) continue;
            const bool wet = (s.ground & WET) != 0;
            const double d = std::hypot(x - around.x, z - around.z);
            if ((wet && !bestWet) || (wet == bestWet && d < bestD)) {
                best.found = true;
                best.pos = dvec3(x, s.height, z);
                bestD = d;
                bestWet = wet;
            }
        }
    }
    if (best.found && bestWet) {
        // Center of the wet core: mean of the wet samples on a 0.5-m grid around the hit.
        dvec3 sum(0);
        int count = 0;
        for (int i = -6; i <= 6; ++i)
            for (int j = -6; j <= 6; ++j) {
                const double x = best.pos.x + i * 0.5 * toV, z = best.pos.z + j * 0.5 * toV;
                const auto s = ctx.generator->surfaceAt(x, z);
                if (s.ground & WET) {
                    sum += dvec3(x, s.height, z);
                    ++count;
                }
            }
        if (count > 0) best.pos = sum / static_cast<double>(count);
    }
    best.done = true;
    ++mudSearches_;
    mudSearchMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    mud = best.pos;
    found = best.found;
    return true;
}

bool CreatureSystem::findHome(const CreatureContext& ctx, int species, dvec3 around, u64 seed, Home& home) const {
    const SpeciesDef& sp = cfg_.species[species];
    const HomeDef& hd = sp.home;
    if (!loaded(ctx, around)) return false;
    if (hd.type == "lodge") return findLodge(ctx, species, around, seed, home);
    const double toV = 1.0 / voxelSize_;
    const auto& near = homeNear_[species];
    Rng rng(seed ^ 0x40ED);
    // Random ground spots around the home point, ranked: 2 = everything wanted (beside a `near` material, in a bank,
    // on a fitting site), 1 = bank and site only, 0 = open ground (if allowed). Nearest of the best rank wins.
    int bestRank = -1;
    double best = 1e30;
    dvec3 pick(0);
    static const int DX[4] = {1, -1, 0, 0}, DZ[4] = {0, 0, 1, -1};
    for (int i = 0; i < 160; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * hd.radius * toV;
        const dvec3 q = around + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        double g;
        bool liquid = false;
        if (!groundBelow(ctx, dvec3(q.x, around.y + 3.0 * toV, q.z), 8.0 * toV, g, &liquid) || liquid) continue;
        const i64vec3 v = floorToVoxel(dvec3(q.x, g, q.z));
        if (ctx.materials->isSolid(ctx.world->voxel(v))) continue; // not inside a trunk or a wall
        bool beside = near.empty();
        for (int dy = -1; dy <= 2 && !beside; ++dy)
            for (int k = 0; k < 4 && !beside; ++k) {
                const MaterialId m = ctx.world->voxel(v + i64vec3(DX[k], dy, DZ[k]));
                beside = m < near.size() && near[m];
            }
        bool bank = hd.bank <= 0.0f;
        if (!bank) {
            // A bank: the ground rises steeply on one side (the burrow goes in there).
            for (int k = 0; k < 4 && !bank; ++k) {
                double g2;
                const dvec3 side = dvec3(q.x + DX[k] * 1.5 * toV, g + (hd.bank + 1.5) * toV, q.z + DZ[k] * 1.5 * toV);
                if (groundBelow(ctx, side, (hd.bank + 3.0) * toV, g2, nullptr, false)) bank = (g2 - g) * voxelSize_ >= hd.bank;
            }
        }
        const bool site = !hd.site.active || hd.site.membership(ctx.generator->siteAt(q.x, q.z)) > 0.5f;
        const int rank = (bank && site) ? (beside ? 2 : 1) : (hd.open ? 0 : -1);
        if (rank < 0 || rank < bestRank) continue;
        if (rank > bestRank) best = 1e30;
        if (r < best) {
            best = r;
            bestRank = rank;
            pick = dvec3(std::floor(q.x) + 0.5, g, std::floor(q.z) + 0.5);
        }
    }
    home.found = bestRank >= 0;
    home.covered = bestRank >= 1 && (!near.empty() ? bestRank == 2 : true);
    if (home.found) home.entrance = home.water = pick;
    return home.found;
}

// Lodge: low bank right beside open water, clear of trunks; the heap stands half in the water. Gnawed stumps around it.
bool CreatureSystem::findLodge(const CreatureContext& ctx, int species, dvec3 around, u64 seed, Home& home) const {
    const SpeciesDef& sp = cfg_.species[species];
    const double toV = 1.0 / voxelSize_;
    Rng rng(seed ^ 0x10D6E);
    double best = 1e30;
    dvec3 level(0); // the same water the family lives on, not the stream below its outlet
    const bool hasLevel = findWater(ctx, around, sp.waterDistance * 2.0 * toV, level);
    for (int i = 0; i < 160; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * sp.home.radius * toV;
        if (r > best) continue;
        const dvec3 q = around + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        double g;
        bool liquid = false;
        if (!loaded(ctx, q) || !groundBelow(ctx, q + dvec3(0, 2.0 * toV, 0), 5.0 * toV, g, &liquid) || liquid) continue;
        for (int k = 0; k < 8; ++k) {
            const dvec3 dir(std::cos(k * PI / 4), 0, std::sin(k * PI / 4));
            double surf, depth;
            // Water deep enough at the foot of the heap, and the bank hardly above it.
            if (!waterColumn(ctx, dvec3(q.x, g, q.z) + dir * 2.4 * toV, surf, depth) || depth < sp.swimDepth || g < surf || g > surf + 0.5 * toV) continue;
            if (hasLevel && std::abs(surf - level.y) > 0.2 * toV) continue;
            const dvec3 center = dvec3(q.x, surf - 0.25 * toV, q.z) + dir * 0.6 * toV;
            bool clear = true;
            for (int j = 0; j < 12 && clear; ++j) {
                const dvec3 p = dvec3(center.x, surf + (j % 3 + 1.0) * 0.4 * toV, center.z) + dvec3(std::cos(j * PI / 6), 0, std::sin(j * PI / 6)) * ((j % 2 ? 0.7 : 1.4) * toV);
                const MaterialId w = ctx.world->voxel(floorToVoxel(p));
                clear = !(w < trunk_.size() && trunk_[w]);
            }
            if (!clear) continue;
            best = r;
            home.entrance = center;
            home.water = dvec3(q.x, surf, q.z) + dir * 2.4 * toV;
            break;
        }
    }
    home.found = best < 1e29;
    home.covered = home.found;
    home.propCount = 0;
    if (!home.found) return false;
    std::vector<int> lodges, stumps;
    for (size_t i = 0; i < models_[species].size(); ++i) {
        if (models_[species][i].prop == "lodge") lodges.push_back(static_cast<int>(i));
        if (models_[species][i].prop == "stump") stumps.push_back(static_cast<int>(i));
    }
    if (!lodges.empty()) home.props[home.propCount++] = {home.entrance, rng.uniform() * 2 * PI, lodges[rng.next() % lodges.size()]};
    for (int i = 0; i < 24 && !stumps.empty() && home.propCount < static_cast<int>(home.props.size()); ++i) {
        const double a = rng.uniform() * 2 * PI, r = rng.range(2.6f, 9.0f) * toV;
        const dvec3 q = home.entrance + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        double g;
        bool liquid = false;
        if (!groundBelow(ctx, q + dvec3(0, 2.0 * toV, 0), 4.0 * toV, g, &liquid) || liquid) continue;
        if (ctx.materials->isSolid(ctx.world->voxel(floorToVoxel(dvec3(q.x, g + 0.5, q.z))))) continue;
        home.props[home.propCount++] = {dvec3(q.x, g, q.z), rng.uniform() * 2 * PI, stumps[rng.next() % stumps.size()]};
    }
    return true;
}

void CreatureSystem::updateHome(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    auto& h = reg.get<Home>(e);
    if (h.searched) return;
    const auto& c = reg.get<Creature>(e);
    // The group shares one home: the leader's, searched around the leader's home point with the group seed.
    const entt::entity lead = reg.get<Brain>(e).leader;
    const bool hasLead = lead != entt::null && reg.valid(lead) && lead != e && reg.all_of<Home>(lead);
    if (hasLead && reg.get<Home>(lead).searched) {
        h = reg.get<Home>(lead);
        return;
    }
    // Groups without a leader (console spawns): whoever searched first decides for all.
    if (!hasLead)
        for (auto [o, oc, oh] : reg.view<Creature, Home>().each())
            if (oh.searched && oc.group == c.group && oc.species == c.species) {
                h = oh;
                return;
            }
    const dvec3 from = hasLead ? reg.get<Creature>(lead).home : c.home;
    if (!loaded(ctx, from)) return; // try again when the chunks are there
    h.searched = true;
    ++homeStats_.searches;
    const auto t0 = std::chrono::steady_clock::now();
    const bool ok = findHome(ctx, c.species, from, c.group, h);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    homeStats_.ms += ms;
    homeStats_.maxMs = std::max(homeStats_.maxMs, ms);
    if (ok) {
        ++homeStats_.found;
        homeStats_.covered += h.covered ? 1 : 0;
    }
    if (hasLead) reg.get<Home>(lead) = h;
}

bool CreatureSystem::pathClear(const CreatureContext& ctx, dvec3 a, dvec3 b) const {
    const dvec3 d = b - a;
    const double len = glm::length(d);
    if (len < 1.0) return true;
    const auto hit = ctx.world->raycast(a, d / len, len);
    if (!hit || hit->distance > len - 1.5) return true;
    // Landing in a crown: leaves in the last meter before the perch do not block.
    return hit->material < foliage_.size() && foliage_[hit->material] && hit->distance > len - 1.0 / voxelSize_;
}

void CreatureSystem::beginSegment(Motion& m, dvec3 from, dvec3 to, float duration, float arcVoxels) {
    m.moving = true;
    m.from = from;
    m.to = to;
    m.t = 0;
    m.duration = std::max(duration, 0.05f);
    m.arc = arcVoxels;
}

namespace {
// Advances a hop/flight segment; returns true when it ended this frame.
bool stepSegment(Motion& m, Transform& tr, float dt) {
    if (!m.moving) return false;
    m.t += dt;
    const float u = std::min(m.t / m.duration, 1.0f);
    tr.position = glm::mix(m.from, m.to, static_cast<double>(u)) + dvec3(0, m.arc * 4.0f * u * (1.0f - u), 0);
    if (u >= 1.0f) {
        m.moving = false;
        return true;
    }
    return false;
}
} // namespace

bool CreatureSystem::present(const SpeciesDef& sp, const CreatureContext& ctx, u64 group) const {
    // Each group has a fixed threshold: as the curve falls in autumn the groups leave one after the other, in spring
    // they come back in the same order.
    return !sp.migrates() || hashToFloat(hashCombine(group, 0x316)) < sp.presence(ctx.season);
}

bool CreatureSystem::depart(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& m = reg.get<Motion>(e);
    auto& tr = reg.get<Transform>(e);
    const double toV = 1.0 / voxelSize_;
    auto leave = [&] {
        c.caught = true; // removed at the end of the update like a catch
        caught_.push_back(e);
        return true;
    };
    if (sp.locomotor != Locomotor::Bird) // on foot: slips away where nobody sees it
        return glm::length(flat(tr.position - ctx.player)) * voxelSize_ > 40.0 ? leave() : false;
    if (m.departing == 1) {
        if (m.moving && m.mode != Motion::Mode::Air) return false; // finish the hop first
        // Up and away to the south (+z), a little to either side, out of sight.
        const double a = (hashToFloat(hashCombine(c.seed, 0x50D)) - 0.5) * 1.2;
        const dvec3 to = tr.position + dvec3(std::sin(a) * 180.0, 35.0, std::cos(a) * 180.0) * toV;
        const double dist = glm::length(to - tr.position) * voxelSize_;
        m.mode = Motion::Mode::Air;
        m.landing = Motion::Mode::Air;
        m.departing = 2;
        tr.yaw = static_cast<float>(std::atan2(to.x - tr.position.x, -(to.z - tr.position.z)));
        beginSegment(m, tr.position, to, static_cast<float>(dist / std::max(sp.speed(Gait::Fly), 1.0f)), static_cast<float>(8.0 * toV));
        playSound(reg, e, "flap");
    }
    auto& an = reg.get<CreatureAnim>(e).state;
    const dvec3 before = tr.position;
    if (stepSegment(m, tr, ctx.dt)) return leave();
    const dvec3 v = tr.position - before;
    an.bodyPitch = static_cast<float>(std::atan2(v.y, std::max(flatLen(v), 1e-6)));
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Fish (D-C25): the creature is a school. Its center moves between points in open water at a depth below the surface
// (under ice, above the bottom); every fish keeps a place in the school's shape, with its own wobble. Danger scatters
// the school and sends it deeper; a caught fish leaves the school.
// ---------------------------------------------------------------------------------------------------------------

entt::entity CreatureSystem::fishInReach(entt::registry& reg, dvec3 at, double reach) const {
    for (const Neighbor& n : neighbors_) {
        if (cfg_.species[n.species].locomotor != Locomotor::Fish || flatLen(n.pos - at) * voxelSize_ > reach + 3.0 || !reg.valid(n.e)) continue;
        const auto* s = reg.try_get<School>(n.e);
        if (!s || s->depth > 0.5f || reg.get<Creature>(n.e).caught) continue;
        if (glm::length(preyPoint(reg, n.e, at) - at) * voxelSize_ < reach) return n.e;
    }
    return entt::null;
}

dvec3 CreatureSystem::preyPoint(entt::registry& reg, entt::entity prey, dvec3 from) const {
    const auto* s = reg.try_get<School>(prey);
    if (!s || s->fish.empty()) return reg.get<Transform>(prey).position;
    dvec3 best = s->fish[0].pos;
    for (const SchoolFish& f : s->fish)
        if (glm::length(f.pos - from) < glm::length(best - from)) best = f.pos;
    return best;
}

bool CreatureSystem::fishWater(const CreatureContext& ctx, i64vec3 v) const {
    bool l = false;
    const MaterialId m = ctx.world->voxel(v, &l);
    if (!l) return false;
    if (ctx.materials->isLiquid(m)) return !(ctx.world->hasIce() && ctx.world->isIce(v, m)); // under the ice, not in it
    if (m == AIR || ctx.materials->isSolid(m)) return false;
    static const int DX[4] = {1, -1, 0, 0}, DZ[4] = {0, 0, 1, -1}; // a plant standing in the water
    for (int k = 0; k < 4; ++k)
        if (ctx.materials->isLiquid(ctx.world->voxel(v + i64vec3(DX[k], 0, DZ[k])))) return true;
    return false;
}

bool CreatureSystem::fishColumn(const CreatureContext& ctx, dvec3 p, double& surface, double& bottom) const {
    const i64vec3 v = floorToVoxel(p);
    if (!fishWater(ctx, v)) return false;
    i64 up = v.y, down = v.y;
    for (int i = 0; i < 400 && fishWater(ctx, {v.x, up + 1, v.z}); ++i) ++up; // 40 m: whales in the deep sea (D-C31)
    for (int i = 0; i < 400 && fishWater(ctx, {v.x, down - 1, v.z}); ++i) --down;
    surface = static_cast<double>(up + 1);
    bottom = static_cast<double>(down);
    return true;
}

bool CreatureSystem::pickFishTarget(const CreatureContext& ctx, const SpeciesDef& sp, dvec3 from, dvec3 around, float radius, vec2 depth,
                                    u64 seed, dvec3& target, float maxWater) const {
    Rng rng(seed ^ 0xF154);
    const double toV = 1.0 / voxelSize_;
    for (int i = 0; i < 16; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * radius * toV;
        dvec3 q = around + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        q.y = from.y;
        double s, bt;
        if (!fishColumn(ctx, q, s, bt) && !fishColumn(ctx, q + dvec3(0, 0.3 * toV, 0), s, bt) && !fishColumn(ctx, q - dvec3(0, 0.3 * toV, 0), s, bt)) continue;
        const float avail = static_cast<float>((s - bt) * voxelSize_) - 0.12f;
        if (avail < 0.1f || avail > maxWater) continue;
        const float d = std::clamp(rng.range(depth.x, depth.y), 0.08f, avail);
        const dvec3 t(q.x, sp.school.bottom ? bt + d * toV : s - d * toV, q.z); // bottom dwellers: height above the floor (D-C32)
        const double len = glm::length(t - from) * voxelSize_;
        bool ok = true;
        for (int k = 1, n = static_cast<int>(len / 0.4) + 1; k <= n && ok; ++k) ok = fishWater(ctx, floorToVoxel(glm::mix(from, t, static_cast<double>(k) / n)));
        if (!ok) continue;
        target = t;
        return true;
    }
    return false;
}

void CreatureSystem::actFish(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    auto* school = reg.try_get<School>(e);
    if (!school || !loaded(ctx, tr.position)) return;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    const bool fleeing = sp.actions[reg.get<Brain>(e).action].type == ActionType::Flee;
    m.mode = Motion::Mode::Water;
    if (sp.school.bottom && a.type == ActionType::Rest) { // in its den among the rocks (octopus, D-C32)
        m.mode = Motion::Mode::Hidden;
        m.speed = 0;
        return;
    }

    double surf = school->surface, bottom = school->bottom;
    const bool inWater = fishColumn(ctx, tr.position, surf, bottom);
    school->surface = surf;
    school->bottom = bottom;
    const vec2 depthRange = c.age == Age::Baby && !sp.sea ? vec2(0.1f, 0.35f) : sp.school.depth;
    const float swim = sp.speed(Gait::Swim);
    float speed = swim, spread = 1.0f;
    // Sea hunters (D-C47): the pod closes in on its prey, then the member closest to it lunges.
    entt::entity prey = entt::null;
    dvec3 preyAt(0);
    bool rush = false;
    const bool ball = fleeing && sp.school.ball;
    if (a.type == ActionType::Flee) {
        // Scatter and down, away from the danger; bait-ball schools crowd together and rise instead (D-C47).
        speed = swim * (ball ? 1.6f : 3.0f);
        spread = ball ? 0.5f : 1.8f;
        if (ball && school->spread > 0.9f && b.actionTime < dt * 1.5f) ++baitBalls_;
        if (!b.hasTarget || b.pauseIn <= 0) {
            const dvec3 away = flatLen(tr.position - per.threatPos) > 1e-3 ? glm::normalize(flat(tr.position - per.threatPos)) : forwardOf(tr.yaw);
            const vec2 to = ball ? vec2(std::max(0.8f, depthRange.x * 0.5f), depthRange.x + 1.5f) : vec2(depthRange.y, depthRange.y + 2.0f);
            b.hasTarget = pickFishTarget(ctx, sp, tr.position, tr.position + away * (static_cast<double>(ball ? 2.0f : std::max(a.distance, 4.0f)) * toV), 3.0f, to,
                                         rng.next(), b.target);
            b.pauseIn = ball ? 3.0f : 2.0f;
        }
        b.pauseIn -= dt;
    } else if (a.type == ActionType::Hunt) {
        if (b.eatIn > 0) { // swallowing, the pod drifts on slowly
            b.eatIn -= dt;
            speed = swim * 0.4f;
            if (b.eatIn <= 0) b.actionTime = b.actionDuration;
            b.hasTarget = false;
        } else {
            prey = per.prey;
            const bool gone = prey == entt::null || !reg.valid(prey) || reg.get<Creature>(prey).caught;
            if (gone || b.rushTime > sp.diet.rushTime) {
                b.huntPause = gone ? 6.0f : 15.0f;
                b.actionTime = b.actionDuration;
                b.rushTime = 0;
                prey = entt::null;
            } else {
                preyAt = preyPoint(reg, prey, tr.position);
                const double dist = glm::length(preyAt - tr.position) * voxelSize_;
                rush = dist < sp.diet.pounce;
                if (rush) {
                    if (b.rushTime == 0) ++seaRushes_;
                    b.rushTime += dt;
                }
                speed = swim * (rush ? 2.4f : 1.6f);
                spread = rush ? 1.3f : 0.9f;
                double s2, bt2; // the prey's water column: stay in the water below its surface
                b.target = preyAt;
                if (fishColumn(ctx, preyAt, s2, bt2)) b.target.y = std::clamp(preyAt.y, bt2 + 0.3 * toV, s2 - 0.3 * toV);
                b.hasTarget = true;
            }
        }
    } else if (a.type == ActionType::Rest) {
        // Hovering near the bottom or among plants, slow drift.
        speed = swim * 0.25f;
        spread = 0.75f;
        if (!b.hasTarget) b.hasTarget = pickFishTarget(ctx, sp, tr.position, tr.position, 1.5f, vec2(depthRange.y, depthRange.y + 1.0f), rng.next(), b.target);
    } else {
        // Cruising and feeding: legs around the home water with pauses (feeding: slower, looser).
        const bool feeding = a.type == ActionType::Forage;
        speed = swim * (feeding ? 0.5f : 1.0f);
        spread = feeding ? 1.3f : 1.0f;
        const bool follows = b.leader != entt::null && reg.valid(b.leader) && reg.all_of<School>(b.leader);
        if (follows) {
            // A calf beside its mother (D-C30): a little to her side, as fast as needed.
            const dvec3 side = rotateY(dvec3(std::max(1.0f, sp.school.radius) * toV, 0, 0), hashToFloat(c.seed) * 6.28);
            b.target = reg.get<Transform>(b.leader).position + side;
            b.hasTarget = glm::length(b.target - tr.position) * voxelSize_ > 0.6;
            speed = swim * 1.4f;
        } else if (b.pauseIn > 0) {
            b.pauseIn -= dt;
            speed *= 0.15f;
        } else if (!b.hasTarget) {
            const dvec3 center = glm::length(flat(c.home - tr.position)) * voxelSize_ > sp.homeRadius ? c.home : tr.position;
            // Feeding in the shallows along the bank (weeds, insects), cruising anywhere.
            b.hasTarget = (feeding && !sp.sea && pickFishTarget(ctx, sp, tr.position, center, std::max(a.radius, 2.0f) * 1.5f, vec2(0.12f, 0.4f), rng.next(), b.target, 0.9f)) ||
                          pickFishTarget(ctx, sp, tr.position, center, std::max(a.radius, 2.0f), depthRange, rng.next(), b.target);
            if (!b.hasTarget) b.pauseIn = 1.0f;
        }
    }
    if (!inWater && !b.hasTarget) { // stranded (the water froze over it or was edited away): back toward the home water
        b.target = c.home;
        b.hasTarget = true;
    }
    school->spread += (spread - school->spread) * std::min(1.0f, dt * 2.0f);
    dvec3 move(0);
    if (b.hasTarget) {
        const dvec3 to = b.target - tr.position;
        const double dist = glm::length(to) * voxelSize_;
        if (dist < 0.3 && prey == entt::null) {
            b.hasTarget = false;
            if (a.type != ActionType::Flee) b.pauseIn = rng.range(0.5f, a.type == ActionType::Forage ? 6.0f : 3.0f);
        } else {
            const double step = std::min(dist, static_cast<double>(speed) * dt);
            const dvec3 next = tr.position + to / glm::length(to) * step * toV;
            if (!inWater || fishWater(ctx, floorToVoxel(next))) move = next - tr.position;
            else b.hasTarget = false; // bank or bottom in the way: a new leg
        }
    }
    tr.position += move;
    m.speed = static_cast<float>(glm::length(move) * voxelSize_ / std::max(dt, 1e-4f));
    if (flatLen(move) > 1e-6) tr.yaw = turnTowards(tr.yaw, yawOf(move), 4.0f * dt);
    school->depth = static_cast<float>((surf - tr.position.y) * voxelSize_);

    // The fish: each steers to its place in the school (turned with the school), with a wobble of its own.
    const float t = static_cast<float>(ctx.time);
    const float maxSpeed = std::max(speed, swim) * 1.8f + 0.25f;
    const double top = surf - 0.06 * toV, floorY = bottom + 0.04 * toV;
    // A rushing pod (D-C47): its member closest to the prey lunges at it.
    size_t lunger = SIZE_MAX;
    if (rush)
        for (size_t i = 0; i < school->fish.size(); ++i)
            if (school->fish[i].arc < 0 && (lunger == SIZE_MAX || glm::length(school->fish[i].pos - preyAt) < glm::length(school->fish[lunger].pos - preyAt))) lunger = i;
    // Under attack (D-C47): fish near the hunter dart away from it (flash expansion), a bait ball mills around its middle.
    const bool attacked = fleeing && per.threat > 0.5f;
    const float dartRange = std::max(3.0f, sp.school.radius * 2.5f);
    const double mill = ball ? static_cast<double>(t) * 0.9 : 0.0;
    for (size_t i = 0; i < school->fish.size(); ++i) {
        SchoolFish& f = school->fish[i];
        const float w = f.phase * 0.37f;
        const vec3 wob = vec3(std::sin(t * 0.7f + w), std::sin(t * 0.5f + w * 1.7f) * 0.4f, std::cos(t * 0.6f + w * 1.3f)) * 0.25f * sp.school.radius;
        const dvec3 slot = tr.position + rotateY(dvec3(f.slot * school->spread + wob), static_cast<double>(tr.yaw) + mill) * toV;
        vec3 want = vec3((slot - f.pos) * static_cast<double>(voxelSize_)) * 1.5f;
        float cap = maxSpeed;
        if (i == lunger) { // the strike: straight at the prey, faster than cruising
            want = vec3((preyAt - f.pos) * static_cast<double>(voxelSize_)) * 4.0f;
            cap = sp.speed(Gait::Swim) * 3.5f + 1.0f;
        }
        if (attacked) {
            const vec3 off = vec3((f.pos - per.threatPos) * static_cast<double>(voxelSize_));
            const float d = glm::length(off);
            if (d < dartRange && d > 1e-3f) want += off / d * (swim * 4.0f * (1.0f - d / dartRange));
            cap = maxSpeed * 1.5f;
        }
        vec3 desired = glm::length(want) > cap ? glm::normalize(want) * cap : want;
        f.vel += (desired - f.vel) * std::min(1.0f, dt * 3.0f);
        dvec3 np = f.pos + dvec3(f.vel) * static_cast<double>(dt) * toV;
        np.y = std::clamp(np.y, floorY, std::max(top, floorY));
        // Air-breathers (D-C30): now and then up to the surface in an arc (the back and fin break the water), sometimes
        // clean out of it; the arc returns to the depth it started from.
        bool arcing = false;
        if (sp.school.breathe.y > 0) {
            if (f.arc < 0) {
                f.breathIn -= dt;
                if (f.breathIn <= 0 && inWater && fleeing == false) {
                    f.arc = 0;
                    f.leap = rng.chance(sp.school.leap);
                    f.arcFrom = f.pos.y;
                    ++breaths_;
                    if (f.leap) ++seaLeaps_;
                }
            }
            if (f.arc >= 0) {
                arcing = true;
                f.arc += dt / (sp.school.arcTime * (f.leap ? 1.3f : 1.0f));
                const float u = std::min(f.arc, 1.0f), sn = std::sin(static_cast<float>(PI) * u);
                const double peak = surf + static_cast<double>(f.leap ? sp.school.leapHeight : sp.school.crest) * toV;
                np.y = glm::mix(f.arcFrom, std::max(peak, f.arcFrom), static_cast<double>(sn));
                f.pitch = std::cos(static_cast<float>(PI) * u) * (f.leap ? 0.9f : 0.45f);
                if (f.arc >= 1.0f) {
                    f.arc = -1;
                    f.breathIn = rng.range(sp.school.breathe.x, sp.school.breathe.y);
                }
            }
        }
        if (fishWater(ctx, floorToVoxel(dvec3(np.x, std::min(np.y, top), np.z)))) f.pos = np;
        else f.vel *= -0.3f; // the bank: turn back
        const float sp2 = glm::length(vec2(f.vel.x, f.vel.z));
        if (sp2 > 0.03f) f.yaw = turnTowards(f.yaw, yawOf(dvec3(f.vel)), 6.0f * dt);
        if (!arcing) f.pitch = std::clamp(std::atan2(f.vel.y, std::max(sp2, 0.05f)), -0.6f, 0.6f);
        f.phase += dt * (5.0f + glm::length(f.vel) * 25.0f) * (sp.school.beat / 4.0f); // whales beat slowly
    }
    if (lunger != SIZE_MAX && lunger < school->fish.size() && glm::length(school->fish[lunger].pos - preyAt) * voxelSize_ < sp.diet.catchDistance) {
        const dvec3 at = school->fish[lunger].pos;
        catchPrey(reg, e, prey, &at);
        b.rushTime = 0;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Swarms in the air (D-C26): like a school of fish, but the center flies between points at a height above the ground
// and every member zigzags around its place (bats hawking for insects, fireflies drifting). Resting = in the roost or
// down in the grass: not drawn.
// Flower visitors (D-C27, bees, bumblebees): while foraging the center lingers over flowery spots and each member flies
// on its own from flower head to flower head, sits a few seconds, and after some flowers flies back to the nest (a
// hole in a trunk or in the ground), stays in it a while and comes out again. Resting: all fly home and stay inside.
// Babies of nesting species (young bees) only make orientation flights in front of the nest.
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::actSwarm(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    using Task = SchoolFish::Task;
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    auto* school = reg.try_get<School>(e);
    if (!school || !loaded(ctx, tr.position)) return;
    if (sp.school.nest == "mound") { // ants on their mound and roads (D-C38)
        actAnts(reg, ctx, e);
        return;
    }
    const ActionDef& a = sp.actions[b.action];
    const auto& sc = sp.school;
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    const bool resting = a.type == ActionType::Rest, fleeing = a.type == ActionType::Flee;
    const bool nest = !sc.nest.empty();
    if (resting && !nest) { // in the roost / in the grass
        m.mode = Motion::Mode::Hidden;
        m.speed = 0;
        return;
    }
    if (sc.babyCrawls && c.age == Age::Baby) { // caterpillars (D-C28): each sits on a plant top near its place and feeds
        m.mode = Motion::Mode::Air;
        m.speed = 0;
        int lookups = 2;
        for (SchoolFish& f : school->fish) {
            f.phase += dt * 1.5f; // slow chewing sway
            f.vel = vec3(0);
            if (f.task != Task::OnFlower && lookups-- > 0 && findFlower(ctx, f.pos, 0.6 / voxelSize_, rng, 2, f.goal, true)) {
                f.task = Task::OnFlower;
                f.pos = f.goal;
                f.yaw = rng.range(0.0f, 6.28f);
            }
            f.pitch = 0;
        }
        return;
    }
    const bool orient = nest && c.age == Age::Baby; // young bees: orientation flights in front of the nest
    const bool visiting = sc.flowers && !orient && a.type == ActionType::Forage;
    if (resting) {
        bool allIn = true;
        for (const SchoolFish& f : school->fish) allIn = allIn && f.task == Task::InNest;
        if (allIn) {
            m.mode = Motion::Mode::Hidden;
            m.speed = 0;
            return;
        }
    }
    m.mode = Motion::Mode::Air;
    const vec2 hr = c.age == Age::Baby ? sc.babyHeight : sc.height;
    const float fly = sp.speed(Gait::Fly);
    const float speed = fleeing ? fly * 2.5f : a.type == ActionType::Forage ? fly : fly * 0.6f;
    auto freeAt = [&](dvec3 p) { return !ctx.materials->isSolid(ctx.world->voxel(floorToVoxel(p))); };
    if (resting) { // the center goes home with the members
        b.target = c.home;
        b.hasTarget = glm::length(c.home - tr.position) * voxelSize_ > 0.3;
    } else if (b.pauseIn > 0) b.pauseIn -= dt;
    else if (!b.hasTarget) {
        const dvec3 away = fleeing && flatLen(tr.position - per.threatPos) > 1e-3 ? glm::normalize(flat(tr.position - per.threatPos)) : dvec3(0);
        const dvec3 center = fleeing ? tr.position + away * 8.0 * toV
                             : orient || glm::length(flat(c.home - tr.position)) * voxelSize_ > sp.homeRadius ? c.home : tr.position;
        const float radius = orient ? 1.5f : std::max(a.radius, 2.0f);
        dvec3 flower;
        for (int i = 0; i < 10 && !b.hasTarget; ++i) {
            const double ang = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * radius * toV;
            dvec3 q = center + dvec3(std::cos(ang) * r, 0, std::sin(ang) * r);
            q.y = terrainHeight(ctx, q + dvec3(0, 3.0 * toV, 0)) + rng.range(hr.x, hr.y) * toV;
            if (orient) q.y = c.home.y + rng.range(-0.3f, 0.6f) * toV;
            bool ok = freeAt(q);
            if (ok && visiting && i < 7) ok = findFlower(ctx, q, 1.2 * toV, rng, 3, flower); // a flowery spot first
            const double len = glm::length(q - tr.position) * voxelSize_;
            for (int k = 1, n = static_cast<int>(len / 0.5) + 1; k <= n && ok; ++k) ok = freeAt(glm::mix(tr.position, q, static_cast<double>(k) / n));
            if (ok) {
                b.target = q;
                b.hasTarget = true;
            }
        }
        if (!b.hasTarget) b.pauseIn = 0.5f;
    }
    dvec3 move(0);
    if (b.hasTarget) {
        const dvec3 to = b.target - tr.position;
        const double dist = glm::length(to) * voxelSize_;
        if (dist < 0.4) {
            b.hasTarget = false;
            b.pauseIn = fleeing ? 0.0f : visiting ? rng.range(4.0f, 15.0f) : rng.range(0.2f, 2.0f); // bees work a patch
        } else move = to / glm::length(to) * std::min(dist, static_cast<double>(speed) * dt) * toV;
    }
    tr.position += move;
    m.speed = static_cast<float>(glm::length(move) * voxelSize_ / std::max(dt, 1e-4f));
    if (flatLen(move) > 1e-6) tr.yaw = turnTowards(tr.yaw, yawOf(move), 3.0f * dt);
    const double ground = terrainHeight(ctx, tr.position + dvec3(0, 1.0 * toV, 0));
    school->depth = static_cast<float>((tr.position.y - ground) * voxelSize_);

    // Members: zigzag around their places, or on their own to flowers and the nest.
    const float t = static_cast<float>(ctx.time), J = sc.jitter;
    const float maxSpeed = std::max(speed, fly) * 1.6f + 0.3f;
    int lookups = 2; // flower searches per swarm and frame (each a few voxel columns)
    for (SchoolFish& f : school->fish) {
        f.phase += dt * sc.beat; // wing beats; fireflies: slow glow rhythm
        if (f.task == Task::InNest) {
            f.stay -= dt;
            f.pos = c.home;
            f.vel = vec3(0);
            if (!resting && f.stay <= 0) {
                f.task = Task::Free;
                f.visits = 0;
            }
            continue;
        }
        if (nest && (resting || (fleeing && f.task == Task::OnFlower))) f.task = Task::ToNest;
        else if (!visiting && (f.task == Task::ToFlower || f.task == Task::OnFlower)) f.task = Task::Free;
        if (f.task == Task::OnFlower) {
            f.stay -= dt;
            f.pos = f.goal;
            f.vel = vec3(0);
            f.pitch = 0;
            if (f.stay <= 0) {
                ++f.visits;
                if (f.trips == 0 && sc.trips.y > 0) f.trips = rng.rangeInt(sc.trips.x, sc.trips.y);
                f.task = nest && f.trips > 0 && f.visits >= f.trips ? Task::ToNest : Task::Free;
                f.vel = vec3(0, 0.3f, 0); // lift off
            }
            continue;
        }
        if (f.task == Task::Free && visiting && lookups > 0) {
            --lookups;
            if (findFlower(ctx, tr.position, sc.radius * 1.5 * toV, rng, 2, f.goal)) {
                f.task = Task::ToFlower;
                f.stay = 6.0f; // give up after this long
            }
        }
        if (f.task == Task::ToFlower || f.task == Task::ToNest) {
            // Straight to the goal, slowing down at the end; small insects slip through leaves and stems.
            const bool home = f.task == Task::ToNest;
            if (home) f.goal = c.home;
            const vec3 to = vec3((f.goal - f.pos) * static_cast<double>(voxelSize_));
            const float dist = glm::length(to);
            const float top = home ? fly * 1.5f : fly * 0.8f;
            const vec3 wob = vec3(std::sin(t * 7.0f + f.phase * 0.1f), std::sin(t * 5.0f + f.phase * 0.13f), std::cos(t * 6.0f + f.phase * 0.07f)) *
                             std::min(dist, 0.3f) * 2.0f * J; // butterflies tumble (wide jitter), bees dart
            vec3 want = (to + wob) * 3.0f;
            if (glm::length(want) > top) want = glm::normalize(want) * top;
            f.vel += (want - f.vel) * std::min(1.0f, dt * 6.0f);
            f.pos += dvec3(f.vel) * static_cast<double>(dt) * toV;
            f.stay -= dt;
            if (dist < (home ? 0.06f : 0.02f)) {
                f.pos = f.goal;
                f.vel = vec3(0);
                if (home) {
                    ++nestReturns_;
                    f.task = Task::InNest;
                    f.stay = rng.range(sc.inNest.x, sc.inNest.y);
                } else {
                    ++flowerVisits_;
                    f.task = Task::OnFlower;
                    f.stay = rng.range(sc.visit.x, sc.visit.y);
                }
            } else if (!home && f.stay <= 0) f.task = Task::Free;
        } else {
            const float w = f.phase * 0.37f;
            const float fq = 0.6f + J * 3.0f; // jumpier when the wobble is wide (bats)
            const vec3 wob = vec3(std::sin(t * 1.3f * fq + w), std::sin(t * 0.9f * fq + w * 1.7f) * 0.5f, std::cos(t * 1.1f * fq + w * 1.3f)) * J;
            const dvec3 slot = tr.position + rotateY(dvec3(f.slot + wob), static_cast<double>(tr.yaw)) * toV;
            const vec3 want = vec3((slot - f.pos) * static_cast<double>(voxelSize_)) * 2.0f;
            const vec3 desired = glm::length(want) > maxSpeed ? glm::normalize(want) * maxSpeed : want;
            f.vel += (desired - f.vel) * std::min(1.0f, dt * 4.0f);
            dvec3 np = f.pos + dvec3(f.vel) * static_cast<double>(dt) * toV;
            np.y = std::max(np.y, ground + 0.03 * toV);
            if (freeAt(np)) f.pos = np;
            else f.vel *= -0.3f;
        }
        const float sp2 = glm::length(vec2(f.vel.x, f.vel.z));
        if (sp2 > 0.05f) f.yaw = turnTowards(f.yaw, yawOf(dvec3(f.vel)), 8.0f * dt);
        f.pitch = std::clamp(std::atan2(f.vel.y, std::max(sp2, 0.1f)), -0.5f, 0.5f);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Ants (D-C38): a colony is a swarm on the ground. Its anthill (a prop, not voxels) stands on a sunny, fairly level spot
// near the spawn point, preferably with trees close by; 2-4 roads lead away from it along the ground and up the first
// trunk they meet (aphids in the crowns). Workers walk on the dome and along the roads, outbound on the right, homeward
// on the left, many with a load; resting (night, cold, winter) they go inside, alarmed they pour out over the dome.
// ---------------------------------------------------------------------------------------------------------------

namespace {
constexpr double TRAIL_STEP = 0.25; // m between road points
}

bool CreatureSystem::findMound(const CreatureContext& ctx, dvec3 around, u64 seed, const std::vector<dvec3>& taken, dvec3& site,
                               vec2& voxelHill) const {
    const double toV = 1.0 / voxelSize_;
    Rng rng(seed ^ 0xA27);
    auto solidAt = [&](dvec3 p) { return ctx.materials->isSolid(ctx.world->voxel(floorToVoxel(p))); };
    auto hillAt = [&](MaterialId w) { return w < anthill_.size() && anthill_[w]; };
    voxelHill = vec2(0);
    auto unclaimed = [&](dvec3 p, double m) {
        for (const dvec3& t : taken)
            if (flatLen(t - p) * voxelSize_ < m) return false;
        return true;
    };
    // An anthill the world already has (worldgen, D25): columns every metre within 14 m, nearest first; then its top
    // and extent from the columns around the hit.
    double nearest = 1e30;
    dvec3 hit(0);
    for (int ix = -14; ix <= 14; ++ix)
        for (int iz = -14; iz <= 14; ++iz) {
            const double r = std::sqrt(static_cast<double>(ix * ix + iz * iz));
            if (r > 14.0 || r >= nearest) continue;
            const dvec3 q = around + dvec3(ix, 0, iz) * toV;
            double g;
            if (!loaded(ctx, q) || !groundBelow(ctx, dvec3(q.x, around.y + 5.0 * toV, q.z), 10.0 * toV, g)) continue;
            if (!hillAt(ctx.world->voxel(floorToVoxel(dvec3(q.x, g - 0.5, q.z)))) || !unclaimed(q, 3.0)) continue;
            nearest = r;
            hit = dvec3(q.x, g, q.z);
        }
    if (nearest < 1e29) {
        // The highest anthill column within 1.5 m is the top; the hill reaches as far as anthill voxels lie on top.
        dvec3 top = hit;
        const int n = static_cast<int>(1.5 * toV);
        std::vector<dvec3> cols;
        for (int ix = -n; ix <= n; ++ix)
            for (int iz = -n; iz <= n; ++iz) {
                const dvec3 q = hit + dvec3(ix, 0, iz);
                double g;
                if (!groundBelow(ctx, dvec3(q.x, hit.y + 2.0 * toV, q.z), 4.0 * toV, g)) continue;
                if (!hillAt(ctx.world->voxel(floorToVoxel(dvec3(q.x, g - 0.5, q.z))))) continue;
                cols.push_back(dvec3(q.x, g, q.z));
                if (g > top.y) top = dvec3(q.x, g, q.z);
            }
        double R = 0.3 * toV, foot = top.y;
        for (const dvec3& c : cols)
            if (flatLen(c - top) * voxelSize_ < 1.4) R = std::max(R, flatLen(c - top) + 0.5);
        double g;
        for (int k = 0; k < 8; ++k) { // the ground around the hill: its foot
            const dvec3 q = top + dvec3(std::cos(k * PI / 4), 0, std::sin(k * PI / 4)) * (R + 0.6 * toV);
            if (groundBelow(ctx, dvec3(q.x, top.y + 1.0 * toV, q.z), 4.0 * toV, g)) foot = std::min(foot, g);
        }
        site = dvec3(std::floor(top.x) + 0.5, foot, std::floor(top.z) + 0.5);
        voxelHill = vec2(static_cast<float>(R * voxelSize_), static_cast<float>((top.y - foot) * voxelSize_));
        return true;
    }
    int bestRank = -1;
    double best = 1e30;
    for (int i = 0; i < 60; ++i) {
        const double a = rng.uniform() * 2 * PI, r = std::sqrt(rng.uniform()) * 14.0 * toV;
        const dvec3 q = around + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        double g;
        bool liquid = false;
        if (!loaded(ctx, q) || !groundBelow(ctx, dvec3(q.x, around.y + 4.0 * toV, q.z), 10.0 * toV, g, &liquid) || liquid) continue;
        const dvec3 foot(std::floor(q.x) + 0.5, g, std::floor(q.z) + 0.5);
        if (solidAt(foot + dvec3(0, 0.5, 0)) || !unclaimed(foot, 5.0)) continue;
        // Fairly level under the dome: the ground 1 m around within 0.35 m.
        bool level = true;
        for (int k = 0; k < 4 && level; ++k) {
            double g2;
            const dvec3 side = foot + dvec3(std::cos(k * PI / 2), 0, std::sin(k * PI / 2)) * toV + dvec3(0, 1.0 * toV, 0);
            level = groundBelow(ctx, side, 2.0 * toV, g2, &liquid) && !liquid && std::abs(g2 - g) * voxelSize_ < 0.35;
        }
        if (!level) continue;
        // Sun: nothing solid (crowns included) over the dome up to 15 m.
        bool open = true;
        for (double y = 1.2; y < 15.0 && open; y += 0.5) open = !solidAt(foot + dvec3(0, y * toV, 0));
        if (!open) continue;
        // Wood close by (forest edge, clearing): a trunk or crown within 2-9 m.
        bool wood = false;
        for (int k = 0; k < 12 && !wood; ++k) {
            const dvec3 dir(std::cos(k * PI / 6), 0, std::sin(k * PI / 6));
            for (double d = 2.0; d <= 9.0 && !wood; d += 1.0)
                for (double y : {0.6, 3.0, 6.0}) {
                    const MaterialId w = ctx.world->voxel(floorToVoxel(foot + dir * d * toV + dvec3(0, y * toV, 0)));
                    if ((w < trunk_.size() && trunk_[w]) || (w < foliage_.size() && foliage_[w])) {
                        wood = true;
                        break;
                    }
                }
        }
        const int rank = wood ? 1 : 0;
        if (rank < bestRank || (rank == bestRank && r >= best)) continue;
        bestRank = rank;
        best = r;
        site = foot;
    }
    return bestRank >= 0;
}

void CreatureSystem::moundSurface(const CreatureContext& ctx, dvec3 center, School& s) const {
    // One column per voxel over the dome and its litter ring: the top of the voxels (worldgen anthill) or the formula.
    const double toV = 1.0 / voxelSize_;
    const int half = static_cast<int>(std::ceil(s.moundR * 1.3 * toV));
    s.domeN = 2 * half + 1;
    s.dome.assign(static_cast<size_t>(s.domeN * s.domeN), 0.0f);
    for (int ix = -half; ix <= half; ++ix)
        for (int iz = -half; iz <= half; ++iz) {
            const dvec3 q = center + dvec3(ix, 0, iz);
            float h = 0.0f;
            if (s.voxelMound) {
                double g;
                if (groundBelow(ctx, dvec3(q.x, center.y + (s.moundH + 1.0) * toV, q.z), (s.moundH + 2.5) * toV, g))
                    h = static_cast<float>(g - center.y);
            } else {
                double g = center.y;
                groundBelow(ctx, dvec3(q.x, center.y + 1.0 * toV, q.z), 2.5 * toV, g);
                h = std::max(static_cast<float>(g - center.y), anthillHeight(static_cast<float>(std::sqrt(ix * ix + iz * iz) * voxelSize_), s.moundR, s.moundH) * static_cast<float>(toV));
            }
            s.dome[static_cast<size_t>((iz + half) * s.domeN + ix + half)] = h;
        }
}

void CreatureSystem::buildTrails(const CreatureContext& ctx, const SpeciesDef& sp, dvec3 mound, u64 seed, School& s) const {
    const double toV = 1.0 / voxelSize_;
    Rng rng(hashCombine(seed, 0x7A11));
    const int n = rng.rangeInt(sp.school.trails.x, sp.school.trails.y);
    const float start = rng.range(0.0f, 6.283f);
    auto trunkAt = [&](dvec3 p) {
        const MaterialId w = ctx.world->voxel(floorToVoxel(p));
        return w < trunk_.size() && trunk_[w];
    };
    // The first road leads to the nearest tree (aphids in its crown), the others fan out around the mound.
    dvec3 tree;
    const bool toTree = findTree(ctx, mound, sp.school.trailLength.y * toV, seed, tree);
    const double treeHeading = toTree ? std::atan2(tree.z - mound.z, tree.x - mound.x) : 0.0;
    // The ground under ferns, grass and shrubs: ants run beneath the plants.
    auto soilBelow = [&](dvec3 p, double& g, bool& liquid) {
        const i64vec3 v = floorToVoxel(p);
        for (int k = 0; k < static_cast<int>(2.8 * toV); ++k) { // 1.3 m above to 1.5 m below the last point
            const MaterialId w = ctx.world->voxel(v - i64vec3(0, k, 0));
            if (ctx.materials->isLiquid(w)) {
                liquid = true;
                return true;
            }
            if (ctx.materials->isSolid(w) && !ctx.materials->isPlant(w) && !(w < foliage_.size() && foliage_[w])) {
                g = static_cast<double>(v.y - k + 1);
                return true;
            }
        }
        return false;
    };
    s.trails.clear();
    for (int t = 0; t < n; ++t) {
        School::Trail tr;
        const bool aim = toTree && t == 0;
        const double heading = aim ? treeHeading : (toTree ? treeHeading : start) + t * 2 * PI / n + rng.range(-0.4f, 0.4f);
        const double len = aim ? flatLen(tree - mound) * voxelSize_ + 1.5 : rng.range(sp.school.trailLength.x, sp.school.trailLength.y);
        const double bend = aim ? 0.0 : rng.range(-0.25f, 0.25f), wave = rng.range(0.6f, 1.4f), phase = rng.range(0.0f, 6.283f);
        const double swing = aim ? 0.0 : 0.35;
        double prevY = mound.y;
        dvec3 prev = mound;
        for (double d = 0; d <= len; d += TRAIL_STEP) {
            // A road that wanders a little: heading bends slowly and swings to the sides.
            const double h = aim ? std::atan2(tree.z - prev.z, tree.x - prev.x) : heading + bend * d / len + swing * std::sin(d * wave * 0.5 + phase);
            const dvec3 dir(std::cos(h), 0, std::sin(h));
            const dvec3 xz = tr.pts.empty() ? mound + dvec3(std::cos(heading), 0, std::sin(heading)) * (s.moundR * 1.05 * toV)
                                            : prev + dir * (TRAIL_STEP * toV);
            if (!loaded(ctx, xz)) break;
            // A trunk ahead: up its side (the ants farm aphids in the crown).
            if (!tr.pts.empty() && trunkAt(dvec3(xz.x, prevY + 0.3 * toV, xz.z))) {
                dvec3 face = prev;
                for (int k = 1; k <= 10; ++k) { // the bark within a few cm
                    const dvec3 p = prev + dir * (k * 0.025 * toV);
                    if (trunkAt(dvec3(p.x, prevY + 0.3 * toV, p.z))) break;
                    face = p;
                }
                tr.climb = tr.pts.size();
                tr.trunkYaw = static_cast<float>(std::atan2(dir.x, -dir.z));
                const double up = rng.range(2.0f, 5.0f);
                for (double y = 0.05; y <= up; y += TRAIL_STEP) {
                    const dvec3 p(face.x, prevY + y * toV, face.z);
                    if (!trunkAt(p + dir * (0.12 * toV)) || ctx.materials->isSolid(ctx.world->voxel(floorToVoxel(p)))) break;
                    tr.pts.push_back(p);
                }
                break;
            }
            double g;
            bool liquid = false;
            if (!soilBelow(dvec3(xz.x, prevY + 1.3 * toV, xz.z), g, liquid) || liquid) break; // water, a deep drop
            const double rise = (g - prevY) * voxelSize_;
            if (std::abs(rise) > 1.2) break; // a wall or a drop
            if (!tr.pts.empty() && std::abs(rise) > 0.12) {
                // Over a log or a rock step: straight up the face (at the old column) or down it (at the new one).
                const dvec3 at = rise > 0 ? prev : dvec3(xz.x, prevY, xz.z);
                for (double y = TRAIL_STEP; y < std::abs(rise); y += TRAIL_STEP) tr.pts.push_back(at + dvec3(0, (rise > 0 ? y : -y) * toV, 0));
            }
            prevY = g;
            prev = dvec3(xz.x, g, xz.z);
            tr.pts.push_back(prev);
        }
        if (tr.pts.size() >= 4) s.trails.push_back(std::move(tr));
    }
}

void CreatureSystem::actAnts(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    using Task = SchoolFish::Task;
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    auto& s = reg.get<School>(e);
    const ActionDef& a = sp.actions[b.action];
    const auto& sc = sp.school;
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    const bool resting = a.type == ActionType::Rest, alarmed = a.type == ActionType::Flee;
    const bool roads = c.age == Age::Adult && !s.trails.empty() && a.type == ActionType::Forage; // the young stay on the mound
    const float walk = sp.speed(Gait::Walk) * (alarmed ? 2.5f : 1.0f);
    const float R = s.moundR, H = s.moundH;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    tr.position = c.home;
    auto onMound = [&](float r, float ang) { // bilinear on the surface grid
        const double x = std::cos(ang) * r * toV, z = std::sin(ang) * r * toV;
        const int half = s.domeN / 2;
        double y = anthillHeight(r, R, H) * toV;
        if (s.domeN > 1) {
            const double fx = std::clamp(x + half, 0.0, s.domeN - 1.001), fz = std::clamp(z + half, 0.0, s.domeN - 1.001);
            const int ix = static_cast<int>(fx), iz = static_cast<int>(fz);
            const double tx = fx - ix, tz = fz - iz;
            auto at = [&](int a, int b) { return static_cast<double>(s.dome[static_cast<size_t>(b * s.domeN + a)]); };
            y = glm::mix(glm::mix(at(ix, iz), at(ix + 1, iz), tx), glm::mix(at(ix, iz + 1), at(ix + 1, iz + 1), tx), tz);
        }
        return c.home + dvec3(x, y + 0.02 * toV, z);
    };
    auto onTrail = [&](const School::Trail& t, float along, float lane) {
        const double u = std::clamp(static_cast<double>(along) / TRAIL_STEP, 0.0, static_cast<double>(t.pts.size() - 1));
        const size_t i = std::min(static_cast<size_t>(u), t.pts.size() - 2);
        const dvec3 p = glm::mix(t.pts[i], t.pts[i + 1], u - static_cast<double>(i));
        if (i >= t.climb) return p;
        const dvec3 d = t.pts[i + 1] - t.pts[i];
        const dvec3 side = flatLen(d) > 1e-6 ? glm::normalize(dvec3(-d.z, 0, d.x)) : dvec3(0);
        return p + side * (static_cast<double>(lane) * toV) + dvec3(0, 0.015 * toV, 0);
    };
    bool allIn = true;
    for (SchoolFish& f : s.fish) {
        const dvec3 was = f.pos;
        bool climbing = false;
        switch (f.task) {
        case Task::InNest:
            f.stay -= dt;
            if (!resting && (f.stay <= 0 || alarmed)) { // out through an entrance near the top
                f.task = Task::Free;
                f.along = rng.range(0.05f, 0.3f) * R;
                f.angle = rng.range(0.0f, 6.283f);
                f.yaw = rng.range(0.0f, 6.283f);
                f.back = false;
                f.trail = -1;
                f.stay = rng.range(5.0f, 25.0f);
                f.pos = onMound(f.along, f.angle);
            }
            break;
        case Task::OnTrail: {
            if (f.trail < 0 || f.trail >= static_cast<int>(s.trails.size())) {
                f.task = Task::Free;
                break;
            }
            const School::Trail& t = s.trails[static_cast<size_t>(f.trail)];
            const float len = static_cast<float>((t.pts.size() - 1) * TRAIL_STEP);
            if (!roads) f.back = true; // evening, rain, alarm: everyone home
            if (f.stay > 0) f.stay -= dt; // searching at the end of the road
            else f.along += (f.back ? -1.0f : 1.0f) * walk * dt * (0.8f + 0.4f * hashToFloat(hashCombine(c.seed, static_cast<u64>(&f - s.fish.data()))));
            if (!f.back && f.along >= len) {
                f.along = len;
                f.back = true;
                f.stay = rng.range(2.0f, 10.0f);
                f.load = rng.chance(0.65f);
            }
            const float lane = (f.back ? -0.03f : 0.03f) + 0.012f * std::sin(f.phase * 0.05f);
            f.pos = onTrail(t, f.along, lane);
            if (f.along <= 0) { // at the foot of the mound: up to the top and inside
                f.task = Task::Free;
                f.along = R * 0.95f;
                f.angle = static_cast<float>(std::atan2((t.pts[0].z - c.home.z), (t.pts[0].x - c.home.x)));
                f.back = true;
                f.trail = -1;
                f.pos = onMound(f.along, f.angle);
            }
            climbing = f.task == Task::OnTrail && static_cast<size_t>(f.along / TRAIL_STEP) >= t.climb;
            if (climbing) { // on the bark: head up outbound, head down homeward, belly to the trunk
                f.yaw = t.trunkYaw + (f.back ? static_cast<float>(PI) : 0.0f);
                f.pitch = f.back ? -1.45f : 1.45f;
            }
            break;
        }
        default: { // on the mound
            f.task = Task::Free;
            f.stay -= dt;
            bool hasGoal = f.back || resting;
            float goal = f.angle + static_cast<float>(PI); // inwards
            if (!hasGoal && f.trail >= 0 && f.trail < static_cast<int>(s.trails.size())) {
                hasGoal = true;
                const dvec3 p0 = s.trails[static_cast<size_t>(f.trail)].pts[0];
                const float to = static_cast<float>(std::atan2(p0.z - c.home.z, p0.x - c.home.x));
                const dvec3 at = onMound(f.along, f.angle), want = onMound(R * 0.95f, to);
                goal = static_cast<float>(std::atan2(want.z - at.z, want.x - at.x));
                if (flatLen(want - at) * voxelSize_ < 0.06) { // the road begins here
                    f.task = Task::OnTrail;
                    f.along = 0;
                    f.back = false;
                    f.load = false;
                    f.stay = 0;
                    f.pos = onTrail(s.trails[static_cast<size_t>(f.trail)], 0, 0.03f);
                    break;
                }
            }
            // Heading in the ground plane (x = cos, z = sin, like the mound angle); ants wander in short wiggles.
            float& head = f.slot.x;
            if (hasGoal) head = head + std::clamp(wrapAngle(goal - head), -3.0f * dt, 3.0f * dt);
            else head += rng.range(-2.5f, 2.5f) * dt * 2.0f;
            if (alarmed) head += std::sin(static_cast<float>(ctx.time) * 3.0f + f.phase * 0.01f) * dt * 4.0f; // running about
            const float step = walk * dt * (alarmed ? 1.3f : 1.0f);
            float x = std::cos(f.angle) * f.along + std::cos(head) * step, z = std::sin(f.angle) * f.along + std::sin(head) * step;
            float r = std::sqrt(x * x + z * z);
            const float edge = R * (resting || f.back || f.trail >= 0 ? 0.97f : 0.85f);
            if (r > edge) { // the edge of the dome: turn back in
                x *= edge / r;
                z *= edge / r;
                r = edge;
                head = std::atan2(-z, -x) + rng.range(-0.8f, 0.8f);
            }
            f.along = r;
            f.angle = std::atan2(z, x);
            f.pos = onMound(f.along, f.angle);
            if ((f.back || resting) && r < R * 0.25f) { // in through an entrance
                f.task = Task::InNest;
                f.stay = rng.range(sc.inNest.x, sc.inNest.y);
                if (f.load) ++antLoads_;
                f.load = false;
                f.back = false;
                break;
            }
            if (f.stay <= 0 && !f.back && !alarmed) {
                f.stay = rng.range(5.0f, 25.0f);
                const float roll = rng.uniform();
                if (roads && roll < 0.4f) f.trail = rng.rangeInt(0, static_cast<int>(s.trails.size()) - 1);
                else if (roll < 0.8f) f.back = true;
                else f.trail = -1;
            }
            break;
        }
        }
        if (f.task != Task::InNest) allIn = false;
        // Pose from the movement: legs by distance, body along the slope.
        const vec3 v = vec3((f.pos - was) * static_cast<double>(voxelSize_)) / std::max(dt, 1e-4f);
        f.vel = glm::length(v) > 1.0f ? vec3(0) : v; // jumps (out of the nest, onto a road) are no movement
        const float sp2 = glm::length(vec2(f.vel.x, f.vel.z));
        if (!climbing) {
            if (sp2 > 0.003f) f.yaw = turnTowards(f.yaw, yawOf(dvec3(f.vel)), 10.0f * dt);
            f.pitch = std::clamp(std::atan2(f.vel.y, std::max(sp2, 0.005f)), -1.45f, 1.45f); // up and down logs
        }
        f.phase += dt * glm::length(f.vel) / 0.004f * 6.283f; // a stride of 4 mm
    }
    m.mode = allIn ? Motion::Mode::Hidden : Motion::Mode::Air;
    m.speed = 0;
}

// ---------------------------------------------------------------------------------------------------------------
// Moles (D-C40): a mole lives in its tunnels and is drawn only when it shows itself. Digging drives a tunnel through
// the home range (diggable soil under grass and litter, never under water, wood, rock or sand) and pushes up a hill
// every few metres; the hill grows in bursts and in some of them snout and hands come out on top. Footsteps close by
// make it keep still, a player standing still is forgotten. Resting it travels the old tunnels to the nest at the
// home point; `wander` brings it up to walk above ground (young moles leaving home), any other action down again.
// ---------------------------------------------------------------------------------------------------------------

bool CreatureSystem::moleSoil(const CreatureContext& ctx, dvec3 p, double& groundY) const {
    const double toV = 1.0 / voxelSize_;
    const i64vec3 v = floorToVoxel(p + dvec3(0, 1.0 * toV, 0));
    for (int k = 0; k < static_cast<int>(3.0 * toV); ++k) {
        bool l = false;
        const MaterialId w = ctx.world->voxel(v - i64vec3(0, k, 0), &l);
        if (!l || ctx.materials->isLiquid(w)) return false;
        if (!ctx.materials->isSolid(w) || ctx.materials->isPlant(w) || (w < foliage_.size() && foliage_[w])) continue;
        if (w >= moleSoil_.size() || !moleSoil_[w]) return false; // wood, rock, sand, a path
        groundY = static_cast<double>(v.y - k + 1);
        return true;
    }
    return false;
}

bool CreatureSystem::moleHillFree(const Mole& mo, dvec3 p, double minM) const {
    for (const MoleHill& h : mo.hills)
        if (flatLen(h.pos - p) * voxelSize_ < minM) return false;
    return true;
}

int CreatureSystem::moleHillModel(int species, u64 h, bool old) const {
    std::vector<int> kinds;
    for (int mi = 0; mi < static_cast<int>(models_[species].size()); ++mi)
        if (models_[species][mi].prop == "molehill" && models_[species][mi].propOld == old) kinds.push_back(mi);
    return kinds.empty() ? -1 : kinds[h % kinds.size()];
}

void CreatureSystem::seedMoleHills(const CreatureContext& ctx, const Creature& c, Mole& mo) const {
    // The range has been dug for a long time: hills along a few tunnels from the nest, older ones settled and grassed over.
    const SpeciesDef& sp = cfg_.species[c.species];
    const double toV = 1.0 / voxelSize_;
    const float radius = sp.mole.radius > 0 ? sp.mole.radius : sp.homeRadius;
    Rng rng(hashCombine(c.seed, 0x5EED));
    const int n = c.age == Age::Adult ? rng.rangeInt(sp.mole.start.x, sp.mole.start.y) : rng.rangeInt(0, 2);
    dvec3 p = c.home;
    float heading = rng.range(0.0f, 6.283f);
    for (int tries = 1; static_cast<int>(mo.hills.size()) < n && tries < n * 10; ++tries) {
        if (tries % 7 == 0) { // a side tunnel from an older hill
            p = mo.hills.empty() ? c.home : mo.hills[static_cast<size_t>(rng.rangeInt(0, static_cast<int>(mo.hills.size()) - 1))].pos;
            heading = rng.range(0.0f, 6.283f);
        }
        heading += rng.range(-0.7f, 0.7f);
        dvec3 q = p + forwardOf(heading) * (static_cast<double>(rng.range(sp.mole.spacing.x, sp.mole.spacing.y)) * toV);
        if (flatLen(q - c.home) * voxelSize_ > radius) {
            heading += static_cast<float>(PI);
            continue;
        }
        double g;
        if (!moleSoil(ctx, q, g) || !moleHillFree(mo, q, 0.7)) continue;
        q.y = g;
        MoleHill h;
        h.pos = q;
        h.yaw = rng.range(0.0f, 6.283f);
        h.age = static_cast<float>(n - static_cast<int>(mo.hills.size())) * rng.range(3000.0f, 30000.0f); // the last is the newest
        h.model = moleHillModel(c.species, rng.next(), h.age > 40000.0f || rng.chance(0.25f));
        if (h.model < 0) break;
        mo.hills.push_back(h);
        p = q;
    }
    mo.tunnel = mo.hills.empty() ? c.home : mo.hills.back().pos;
    mo.heading = heading;
    mo.seeded = true;
}

bool CreatureSystem::actMole(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    const auto& md = sp.mole;
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    auto& mo = reg.get<Mole>(e);
    auto& body = reg.get<CharacterBody>(e);
    auto& loco = reg.get<Locomotion>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)) ^ 0x301E);
    const float radius = md.radius > 0 ? md.radius : sp.homeRadius;
    m.digging = false;
    if (!mo.seeded && ctx.world->isLoadedAround(c.home)) {
        // The nest lies on the ground (a mole set from the air by the console comes down to it).
        auto& home = reg.get<Creature>(e).home;
        home.y = terrainHeight(ctx, home + dvec3(0, 1.0 * toV, 0));
        mo.tunnel = home;
        seedMoleHills(ctx, c, mo);
    }
    for (MoleHill& h : mo.hills)
        if (h.grown >= 1.0f) h.age += dt;
    if (static_cast<int>(mo.hills.size()) > md.maxHills) { // the oldest hill flattens, out of sight
        int oldest = -1;
        for (int i = 0; i < static_cast<int>(mo.hills.size()); ++i)
            if (i != mo.pushing && (oldest < 0 || mo.hills[i].age > mo.hills[oldest].age) && flatLen(mo.hills[i].pos - ctx.player) * voxelSize_ > 25.0) oldest = i;
        if (oldest >= 0) {
            mo.hills.erase(mo.hills.begin() + oldest);
            if (mo.pushing > oldest) --mo.pushing;
        }
    }
    // Footsteps close by: it keeps still and down; a player standing still is forgotten after a few seconds.
    const float playerSpeed = static_cast<float>(flatLen(ctx.player - mo.lastPlayer) * voxelSize_) / std::max(dt, 1e-4f);
    const bool near = flatLen(ctx.player - mo.tunnel) * voxelSize_ < md.sense;
    mo.quiet = (near && playerSpeed > 0.4f && playerSpeed < 40.0f) ? 0.0f : mo.quiet + dt;
    mo.lastPlayer = ctx.player;
    const bool scared = mo.quiet < 5.0f || reg.get<Perception>(e).predator > 0.3f;

    auto still = [&] {
        m.physics = false;
        loco.mode = Locomotion::Mode::Kinematic;
        loco.wish = dvec3(0);
        body.velocity = dvec3(0);
    };
    auto hide = [&](dvec3 at) {
        still();
        m.mode = Motion::Mode::Hidden;
        tr.position = at - dvec3(0, 0.12 * toV, 0);
        body.position = tr.position;
        an.bodyPitch = 0.0f;
    };
    auto travelTo = [&](dvec3 goal) { // along an old tunnel: true when there
        const dvec3 d = flatLen(goal - mo.tunnel) > 1e-6 ? goal - mo.tunnel : dvec3(0);
        const double len = flatLen(d), step = static_cast<double>(md.tunnel * dt) * toV;
        if (len <= step) {
            mo.tunnel = goal;
            return true;
        }
        mo.tunnel += d * (step / len);
        return false;
    };

    if (c.age == Age::Baby) { // naked and blind in the nest
        m.inHome = true;
        hide(c.home);
        return true;
    }
    const bool dig = a.type == ActionType::Dig, walkUp = a.type == ActionType::Wander;

    // Above ground: coming up, walking (the walker does it), digging in again nose first.
    if (!mo.under) {
        if (walkUp || (a.type == ActionType::Alert && mo.emerge >= 1.0f)) {
            if (mo.emerge >= 1.0f) return false;
            mo.emerge = std::min(1.0f, mo.emerge + dt / 1.5f);
            double g = mo.tunnel.y;
            moleSoil(ctx, mo.tunnel, g);
            still();
            m.mode = Motion::Mode::Ground;
            m.digging = mo.emerge < 0.8f;
            tr.position = dvec3(mo.tunnel.x, g - (1.0 - mo.emerge) * 0.07 * toV, mo.tunnel.z);
            tr.yaw = mo.heading;
            an.bodyPitch = 0.6f * (1.0f - mo.emerge);
            body.position = tr.position;
            if (mo.emerge >= 1.0f) ++moleWalks_;
            return true;
        }
        if (mo.emerge >= 1.0f) {
            mo.tunnel = tr.position;
            mo.heading = tr.yaw;
        }
        mo.emerge -= dt / (a.type == ActionType::Flee ? 0.8f : 2.0f);
        still();
        m.mode = Motion::Mode::Ground;
        m.digging = true;
        tr.position = mo.tunnel - dvec3(0, (1.0 - std::max(mo.emerge, 0.0f)) * 0.1 * toV, 0);
        an.bodyPitch = -0.7f;
        body.position = tr.position;
        if (mo.emerge <= 0.0f) {
            mo.emerge = 0.0f;
            mo.under = true;
            mo.travel = false;
        }
        return true;
    }

    // Under the ground.
    if (walkUp) {
        if (!scared && mo.pushing < 0 && !mo.travel) {
            m.inHome = false;
            mo.under = false;
            mo.emerge = 0.0f;
        }
        hide(mo.tunnel);
        return true;
    }
    if (!dig) { // resting in the nest; alarmed or anything else: keeping still where it is
        mo.wasDigging = false;
        if (a.type == ActionType::Rest && !m.inHome && travelTo(c.home)) {
            m.inHome = true;
            ++homeStats_.entered;
        }
        hide(m.inHome ? c.home : mo.tunnel);
        return true;
    }
    m.inHome = false;
    if (!mo.wasDigging) { // back to work: along the old tunnels to the hill being pushed or one of the newest
        mo.wasDigging = true;
        if (mo.pushing >= 0) mo.goal = mo.hills[static_cast<size_t>(mo.pushing)].pos;
        else if (!mo.hills.empty()) {
            const int nh = static_cast<int>(mo.hills.size());
            mo.goal = mo.hills[static_cast<size_t>(std::max(0, nh - 1 - rng.rangeInt(0, std::min(2, nh - 1))))].pos;
            mo.heading = yawOf(mo.goal - c.home) + rng.range(-1.0f, 1.0f);
        } else mo.goal = mo.tunnel;
        mo.travel = flatLen(mo.goal - mo.tunnel) * voxelSize_ > 0.3;
    }
    if (mo.travel) {
        if (travelTo(mo.goal)) mo.travel = false;
        hide(mo.tunnel);
        return true;
    }
    if (mo.pushing >= 0 && mo.pushing < static_cast<int>(mo.hills.size())) {
        MoleHill& h = mo.hills[static_cast<size_t>(mo.pushing)];
        mo.tunnel = h.pos;
        if (mo.burst > 0.0f) {
            mo.burst -= dt;
            h.grown = std::min(1.0f, h.grown + md.growth * 2.0f / (md.burst.x + md.burst.y) * dt);
            if (scared) mo.showing = false; // pulls back in at once
            if (mo.burst <= 0.0f) {
                mo.burst = 0.0f;
                mo.showing = false;
            }
        } else if (!scared && (mo.pauseIn -= dt) <= 0.0f) {
            mo.burstLen = mo.burst = rng.range(md.burst.x, md.burst.y);
            mo.pauseIn = rng.range(md.pause.x, md.pause.y);
            mo.showing = rng.chance(md.show) && h.grown > 0.15f;
            ++molePushes_;
            if (mo.showing) ++moleShows_;
        }
        if (h.grown >= 1.0f && mo.burst <= 0.0f) { // done: on to the next one
            mo.pushing = -1;
            ++moleHills_;
            mo.toNext = rng.range(md.spacing.x, md.spacing.y);
            mo.heading += rng.range(-1.0f, 1.0f);
        }
        if (mo.showing && mo.burst > 0.0f && h.model >= 0) { // snout and hands out of the top, the rest in the hill
            const float out = std::sin(std::clamp(1.0f - mo.burst / std::max(mo.burstLen, 0.1f), 0.0f, 1.0f) * static_cast<float>(PI));
            const CreatureModel& hm = models_[c.species][static_cast<size_t>(h.model)];
            const CreatureModel& me = model(c);
            const double top = h.pos.y + hm.propSize.y * moleHillScale(h.grown) * toV;
            const double pivot = me.parts.empty() ? 0.02 : me.parts[0].offset.y * me.voxel;
            still();
            m.mode = Motion::Mode::Ground;
            m.digging = true;
            tr.position = dvec3(h.pos.x, top - (pivot + 0.035 - 0.025 * out) * toV, h.pos.z);
            tr.yaw = h.yaw;
            an.bodyPitch = 1.0f;
            body.position = tr.position;
            return true;
        }
        hide(h.pos);
        return true;
    }
    mo.pushing = -1;
    // Driving the tunnel on: a slow wander through the range, back towards the nest near its edge.
    mo.heading += rng.range(-1.2f, 1.2f) * dt;
    const dvec3 fromHome = mo.tunnel - c.home;
    if (flatLen(fromHome) * voxelSize_ > radius * 0.85) mo.heading = turnTowards(mo.heading, yawOf(-fromHome), 0.8f * dt);
    const double step = static_cast<double>(md.dig * dt);
    dvec3 q = mo.tunnel + forwardOf(mo.heading) * (step * toV);
    double g;
    if (moleSoil(ctx, q, g) && std::abs(g - mo.tunnel.y) * voxelSize_ < 0.5) {
        mo.tunnel = dvec3(q.x, g, q.z);
        mo.toNext -= static_cast<float>(step);
        mo.stuck = 0.0f;
    } else { // stone, a trunk, water, the edge of the loaded world: turn
        mo.stuck += dt;
        mo.heading += 1.5f * dt * ((c.seed & 1) ? 1.0f : -1.0f);
        if (mo.stuck > 4.0f) {
            mo.heading += static_cast<float>(PI);
            mo.stuck = 0.0f;
        }
    }
    if (mo.toNext <= 0.0f && !scared && moleHillFree(mo, mo.tunnel, 0.8)) {
        MoleHill h;
        h.pos = mo.tunnel;
        h.yaw = rng.range(0.0f, 6.283f);
        h.grown = 0.0f;
        h.model = moleHillModel(c.species, rng.next(), false);
        if (h.model >= 0) {
            mo.hills.push_back(h);
            mo.pushing = static_cast<int>(mo.hills.size()) - 1;
            mo.pauseIn = rng.range(0.5f, 2.0f);
            mo.burst = 0.0f;
        }
        mo.toNext = rng.range(md.spacing.x, md.spacing.y);
    }
    hide(mo.tunnel);
    return true;
}

// ---------------------------------------------------------------------------------------------------------------
// Dispatch and shared parts
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::act(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& b = reg.get<Brain>(e);
    if (b.action < 0) return;
    if (reg.get<Motion>(e).departing && depart(reg, ctx, e)) return;
    if (ctx.world->hasIce() && (sp.swims || sp.wades || sp.locomotor == Locomotor::Hopper || sp.locomotor == Locomotor::Swimmer)) {
        // The water froze around it (D-W25): up onto the ice, which is ground now.
        auto& m = reg.get<Motion>(e);
        auto& tr = reg.get<Transform>(e);
        if (!m.moving && !m.inHome && liftOntoIce(ctx, tr.position) && m.mode != Motion::Mode::Perch && m.mode != Motion::Mode::Air) m.mode = Motion::Mode::Ground;
    }
    switch (sp.locomotor) {
    case Locomotor::Walker: actWalker(reg, ctx, e); break;
    case Locomotor::Hopper: actHopper(reg, ctx, e); break;
    case Locomotor::Climber: actClimber(reg, ctx, e); break;
    case Locomotor::Swimmer: actSwimmer(reg, ctx, e); break;
    case Locomotor::Fish: actFish(reg, ctx, e); break;
    case Locomotor::Swarm: actSwarm(reg, ctx, e); break;
    case Locomotor::Bird: sp.swims ? actWaterBird(reg, ctx, e) : sp.wades ? actWader(reg, ctx, e) : actBird(reg, ctx, e); break;
    }
    // Repeated calls of the running action (song, croaks, scolding, scratching on bark).
    const ActionDef& a = sp.actions[b.action];
    if (a.interval.y > 0 && !a.sound.empty()) {
        b.soundIn -= ctx.dt;
        if (b.soundIn <= 0) {
            const auto& m = reg.get<Motion>(e);
            bool ok = !m.moving;
            // Perch callers sing from a perch; if none was found for a while, from where they are.
            if (a.perch && sp.locomotor == Locomotor::Bird) ok = ok && (m.mode == Motion::Mode::Perch || b.actionTime > 8.0f);
            if (a.type == ActionType::Climb) ok = m.mode == Motion::Mode::Climb;
            if (a.type == ActionType::Spar) ok = m.sparring; // antlers clashing, not on the way there
            if (a.tree && sp.locomotor == Locomotor::Swimmer) ok = ok && m.hasTree; // gnawing, not on the way there
            if (m.mode == Motion::Mode::Hidden || (m.mode == Motion::Mode::Air && !m.soaring)) ok = false; // buzzards call while circling
            if (m.soaring || m.ascent > 0 || (a.type == ActionType::Mob && m.mode == Motion::Mode::Air)) ok = true; // scolding on the wing, larks singing
            if (ok) playSound(reg, e, a.sound);
            Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 100)));
            b.soundIn = ok ? rng.range(a.interval.x, a.interval.y) : 0.3f;
        }
    }
}

// Ground steering for walkers and climbers on the ground: wander/forage targets with pauses, flight from the
// threat, following the group leader, obstacle probing (steps, jumps, cliffs, water, trunks and walls).
// Returns the wish velocity (m/s, world space).
namespace {
struct GroundGoal {
    bool has = false;
    dvec3 goal{0};
    float speed = 0;   // m/s
    float arrive = 0.5f; // m
    bool face = false;   // turn towards faceDir without moving
    dvec3 faceDir{0};
};
} // namespace

void CreatureSystem::actWalker(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    auto& body = reg.get<CharacterBody>(e);
    auto& loco = reg.get<Locomotion>(e);
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float scale = sp.ageScale(c.age);
    const float dt = ctx.dt;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    if (reg.all_of<Mole>(e) && actMole(reg, ctx, e)) return; // under the ground (D-C40)

    // Physics near the player with loaded chunks, kinematic on the generator surface further out.
    const double distPlayer = flatLen(tr.position - ctx.player) * voxelSize_;
    const bool phys = distPlayer < cfg_.population.physicsRadius && ctx.world->isLoadedAround(tr.position);
    if (phys && !m.physics) {
        double g;
        if (groundBelow(ctx, tr.position + dvec3(0, 2.0 * toV, 0), 8.0 * toV, g, nullptr, false)) tr.position.y = g;
        body.velocity = dvec3(0);
    }
    m.physics = phys;
    m.mode = Motion::Mode::Ground;
    loco.mode = phys ? Locomotion::Mode::Walk : Locomotion::Mode::Kinematic;

    // Mouse leap in the air (kinematic arc): land on the spot, catch what is still there.
    if (m.moving) {
        loco.mode = Locomotion::Mode::Kinematic;
        loco.wish = dvec3(0);
        body.velocity = dvec3(0);
        const dvec3 before = tr.position;
        if (stepSegment(m, tr, dt)) {
            b.leaping = false;
            double g;
            if (groundBelow(ctx, tr.position + dvec3(0, 0.6 * toV, 0), 2.0 * toV, g, nullptr, false)) tr.position.y = g;
            const entt::entity prey = per.prey;
            const bool there = prey != entt::null && reg.valid(prey) && !reg.get<Creature>(prey).caught &&
                               reg.get<Motion>(prey).mode == Motion::Mode::Ground &&
                               flatLen(reg.get<Transform>(prey).position - tr.position) * voxelSize_ < sp.diet.catchDistance + 0.1;
            if (there) {
                ++leapCatches_;
                catchPrey(reg, e, prey);
            } else if (a.type == ActionType::Hunt) {
                b.huntPause = 10.0f; // missed: the mouse is gone
                b.actionTime = b.actionDuration;
            }
        } else if (flatLen(tr.position - before) > 1e-6) {
            tr.yaw = yawOf(tr.position - before);
        }
        body.position = tr.position;
        return;
    }
    if (a.type != ActionType::Hunt) b.listenIn = -1;

    GroundGoal gg;
    gg.arrive = std::max(0.4f, sp.colliderWidth * 1.5f * scale);
    const bool wasWallowing = m.wallowing;
    m.wallowing = false;
    m.curled = false;
    m.sparring = false;
    dvec3 push(0); // m/s, shoving while the antlers are locked

    // Home (sett, form): flee and rest actions with `home` lead there; hiding homes swallow the creature until an
    // action needs the outside again (alarmed or resting it stays in).
    Home* home = reg.try_get<Home>(e);
    const bool toHome = a.home && home && home->found;
    if (m.inHome) {
        loco.wish = dvec3(0);
        if (toHome || a.type == ActionType::Alert || a.type == ActionType::Flee || a.type == ActionType::Rest) {
            m.mode = Motion::Mode::Hidden;
            tr.position = home->entrance;
            body.position = tr.position;
            body.velocity = dvec3(0);
            loco.mode = Locomotion::Mode::Kinematic;
            return;
        }
        m.inHome = false; // out again at the entrance
        tr.position = home->entrance;
        body.position = tr.position;
    }
    if (toHome) {
        const double dist = flatLen(home->entrance - tr.position) * voxelSize_;
        if (dist < std::max(sp.home.hideDistance, 0.3f)) {
            if (sp.home.hide) {
                m.inHome = true;
                m.mode = Motion::Mode::Hidden;
                loco.wish = dvec3(0);
                ++homeStats_.entered;
                return;
            }
        } else {
            gg.has = true;
            gg.goal = home->entrance;
            gg.arrive = 0.2f;
            gg.speed = sp.speed(a.type == ActionType::Flee ? a.gait : Gait::Walk);
        }
    }
    switch (toHome ? ActionType::Idle : a.type) {
    case ActionType::Hunt: {
        // D-C9: stalk the prey slowly, rush from `pounce`, catch within `catch`, then eat on the spot.
        const DietDef& diet = sp.diet;
        if (b.eatIn > 0) {
            b.eatIn -= dt;
            if (b.eatIn <= 0) b.actionTime = b.actionDuration; // done: decide anew
            break;
        }
        const entt::entity prey = per.prey;
        const bool lost = prey == entt::null || !reg.valid(prey) || reg.get<Creature>(prey).caught;
        PackHunt* pk = diet.pack ? packOf(c) : nullptr;
        if (lost && pk && pk->killAge < diet.eatSeconds) {
            // The pack made a kill (D-C29): over there and eat with the others.
            const double dist = flatLen(pk->kill - tr.position) * voxelSize_;
            if (dist < 1.2 + sp.colliderWidth * scale) {
                b.eatIn = std::max(10.0f, diet.eatSeconds - pk->killAge);
                b.rushTime = 0;
                auto& n = reg.get<Needs>(e);
                n.hunger = std::max(0.0f, n.hunger - diet.satiety * 0.8f);
                tr.yaw = yawOf(pk->kill - tr.position);
            } else {
                gg.has = true;
                gg.goal = pk->kill + rotateY(dvec3(0.9 * toV, 0, 0), hashToFloat(hashCombine(c.seed, 0x4B1)) * 6.28); // a place around the carcass
                gg.arrive = 0.5f;
                gg.speed = sp.speed(dist > 15.0 ? Gait::Run : Gait::Trot);
            }
            break;
        }
        if (lost && b.rushTime <= 0 && b.forced > 0) {
            // Forced from the console without prey in sight: prowl about until perception finds some.
            if (!b.hasTarget || flatLen(b.target - tr.position) * voxelSize_ < 1.0) {
                b.target = c.home + rotateY(dvec3(rng.range(4.0f, sp.homeRadius * 0.4f) * toV, 0, 0), rng.uniform() * 2 * PI);
                b.hasTarget = true;
            }
            gg.has = true;
            gg.goal = b.target;
            gg.speed = sp.speed(Gait::Walk) * diet.stalk;
            break;
        }
        if (lost || (b.rushTime > 0 && b.rushTime > diet.rushTime)) {
            // Lost sight of it, it escaped up a tree or into the water, or the rush failed: give up for a while.
            if (pk && pk->prey == prey) *pk = PackHunt{entt::null, 1e9f, 0, false, pk->kill, pk->killAge}; // the whole pack gives up
            b.huntPause = b.rushTime > 0 ? 25.0f : 8.0f;
            b.rushTime = 0;
            b.actionTime = b.actionDuration;
            break;
        }
        const dvec3 pp = reg.get<Transform>(prey).position;
        const double dist = flatLen(pp - tr.position) * voxelSize_;
        if (dist < diet.catchDistance + sp.colliderWidth * 0.5 * scale && std::abs(pp.y - tr.position.y) * voxelSize_ < 0.8) {
            // Big prey (D-C29): a grown deer or boar may break free; the hunter is left behind.
            const Creature& pc = reg.get<Creature>(prey);
            float chance = 1.0f;
            for (const auto& [k, ch] : diet.overpower)
                if (k == pc.species && pc.age == Age::Adult) chance = ch;
            if (chance < 1.0f && !rng.chance(chance)) {
                ++brokeFree_;
                reg.get<Perception>(prey).alarm = 1.0f;
                b.rushTime = diet.rushTime + 1.0f; // gives up next frame
                break;
            }
            catchPrey(reg, e, prey);
            break;
        }
        if (diet.leaps(reg.get<Creature>(prey).species) && b.rushTime <= 0) {
            // Mouse leap: creep close, stand still and listen (head towards the rustling), then pounce high onto it.
            if (b.listenIn < 0 && dist <= diet.leapDistance.y) b.listenIn = rng.range(diet.leapListen.x, diet.leapListen.y);
            if (b.listenIn >= 0) {
                b.listenIn -= dt;
                gg.face = true;
                gg.faceDir = flat(pp - tr.position);
                if (dist > diet.leapDistance.y * 1.6) b.listenIn = -1; // it ran off: creep after it
                else if (b.listenIn <= 0) {
                    b.listenIn = -1;
                    b.leaping = true;
                    ++leaps_;
                    tr.yaw = yawOf(pp - tr.position);
                    const double len = flatLen(pp - tr.position) * voxelSize_;
                    beginSegment(m, tr.position, dvec3(pp.x, std::max(pp.y, tr.position.y - 0.5 * toV), pp.z), static_cast<float>(0.35 + 0.14 * len),
                                 static_cast<float>(diet.leapHeight * toV));
                }
                break;
            }
            gg.has = true;
            gg.goal = pp;
            gg.arrive = static_cast<float>(diet.leapDistance.x * 0.8);
            gg.speed = sp.speed(Gait::Walk) * diet.stalk;
            break;
        }
        if (pk && pk->prey == prey) {
            // Pack roles (D-C29): flankers circle to the far side of the prey at a trot, drivers creep to the edge of
            // the rush distance and wait there; when one rushes (or the flankers took long enough) all rush.
            const auto& pb = reg.get<Brain>(prey);
            const bool bolts = pb.action >= 0 && cfg_.species[reg.get<Creature>(prey).species].actions[pb.action].type == ActionType::Flee;
            if (b.rushTime > 0 || dist < diet.pounce * 0.4 || bolts) pk->rushing = true; // it noticed them, or one is right there
            if (pk->rushing && b.rushTime <= 0) b.rushTime = dt;
            if (!pk->rushing) {
                const u64 role = hashCombine(c.seed, 0xF1A);
                const bool flanker = (role & 1) != 0;
                if (flanker) {
                    const double side = (role & 2) ? 1.0 : -1.0;
                    const dvec3 from = flatLen(pp - tr.position) > 1e-3 ? glm::normalize(flat(pp - tr.position)) : forwardOf(tr.yaw);
                    const dvec3 spot = pp + rotateY(from, side * 1.1) * static_cast<double>(diet.flank) * toV;
                    gg.has = true;
                    gg.goal = spot;
                    gg.arrive = 2.0f;
                    gg.speed = sp.speed(Gait::Trot);
                    if (flatLen(spot - tr.position) * voxelSize_ < 3.0 && pk->stalk > 6.0f) pk->rushing = true; // in place: go
                    break;
                }
                if (dist < diet.pounce * 1.4 && pk->stalk < 15.0f) { // wait for the flankers, eyes on the prey
                    gg.face = true;
                    gg.faceDir = flat(pp - tr.position);
                    break;
                }
                if (pk->stalk >= 15.0f && dist < diet.pounce * 1.4) pk->rushing = true;
            }
        }
        if (b.rushTime > 0 || dist < diet.pounce) b.rushTime += dt;
        gg.has = true;
        gg.goal = pp;
        gg.arrive = 0.05f;
        gg.speed = b.rushTime > 0 ? sp.speed(Gait::Run) : sp.speed(Gait::Walk) * diet.stalk;
        break;
    }
    case ActionType::Rest:
    case ActionType::Idle: {
        // Lying in wait on a lookout (lynx, D-C29): the highest spot nearby, then rest there watching.
        if (!a.lookout) break;
        if (!b.hasTarget) {
            dvec3 spot;
            b.hasTarget = true;
            b.target = findLookout(ctx, tr.position, std::max(a.radius, 5.0f) * toV, hashCombine(c.seed, static_cast<u64>(ctx.time / 60.0)), spot) ? spot : tr.position;
        }
        if (flatLen(b.target - tr.position) * voxelSize_ > 0.8) {
            gg.has = true;
            gg.goal = b.target;
            gg.arrive = 0.6f;
            gg.speed = sp.speed(Gait::Walk) * (sp.diet.hunts() ? std::max(sp.diet.stalk, 0.5f) : 1.0f); // sneaks up there
        }
        break;
    }
    case ActionType::Wallow: {
        // To the wallow (D-C8), then lie down and roll in it; a spot per creature around the wet core.
        if (!m.hasMud) break;
        const double off = 0.6 * hashToFloat(hashCombine(c.seed, 11)) * toV;
        const dvec3 spot = m.mud + rotateY(dvec3(off, 0, 0), hashToFloat(hashCombine(c.seed, 12)) * 2 * PI);
        const double dist = flatLen(spot - tr.position) * voxelSize_;
        if (dist < (wasWallowing ? 1.5 : 0.7)) {
            m.wallowing = true;
            break;
        }
        gg.has = true;
        gg.goal = spot;
        gg.speed = sp.speed(a.gait);
        gg.arrive = 0.5f;
        break;
    }
    case ActionType::Forage:
    case ActionType::Wander: {
        if (b.pauseIn > 0) {
            b.pauseIn -= dt;
            break;
        }
        if (!b.hasTarget) {
            const double r = rng.range(0.35f, 1.0f) * a.radius * toV;
            dvec3 dir = rotateY(dvec3(1, 0, 0), rng.uniform() * 2 * PI);
            const dvec3 toHome = flat(c.home - tr.position);
            const double homeM = flatLen(toHome) * voxelSize_;
            if (homeM > sp.homeRadius * 0.7 || (a.travel && homeM > 30.0)) dir = rotateY(glm::normalize(toHome), rng.range(a.travel ? -0.25f : -0.5f, a.travel ? 0.25f : 0.5f));
            b.target = tr.position + dir * (a.travel ? std::min(r, homeM * toV) : r);
            b.hasTarget = true;
        }
        gg.has = true;
        gg.goal = b.target;
        gg.speed = sp.speed(a.gait) * (a.type == ActionType::Forage ? 0.6f : 1.0f);
        break;
    }
    case ActionType::Flee: {
        b.pauseIn -= dt;
        if (!b.hasTarget || b.pauseIn <= 0) {
            dvec3 away = flat(tr.position - per.threatPos);
            if (flatLen(away) < 1e-3) away = forwardOf(tr.yaw);
            if (a.zigzag > 0) {
                // Hooks: sharp turns to alternating sides, the pursuer overshoots.
                b.zigSide = -b.zigSide;
                away = rotateY(glm::normalize(away), b.zigSide * a.zigzag * rng.range(0.6f, 1.15f));
                b.pauseIn = rng.range(0.6f, 1.3f);
            } else if (a.uphill) {
                // Up the slope (chamois, D-C41): of seven directions away from the danger, the one that climbs most
                // within half the flight distance, then onwards in it.
                const dvec3 base = glm::normalize(away);
                const double here = terrainHeight(ctx, tr.position + dvec3(0, 2.0 * toV, 0)), reach = static_cast<double>(a.distance) * 0.5 * toV;
                double best = -1e30;
                dvec3 pick = base;
                for (int k = -3; k <= 3; ++k) {
                    const dvec3 dir = rotateY(base, k * 0.5 + rng.range(-0.1f, 0.1f)); // up to 1.5 rad aside: across the slope and up
                    const dvec3 q = tr.position + dir * reach;
                    const double score = (terrainHeight(ctx, q + dvec3(0, 30.0 * toV, 0)) - here) * voxelSize_ - std::abs(k) * 0.4;
                    if (score > best) {
                        best = score;
                        pick = dir;
                    }
                }
                away = pick;
                b.pauseIn = 2.5f;
            } else {
                away = rotateY(glm::normalize(away), rng.range(-0.45f, 0.45f));
                b.pauseIn = 1.5f;
            }
            b.target = tr.position + away * static_cast<double>(a.distance) * toV;
            b.hasTarget = true;
        }
        gg.has = true;
        gg.goal = b.target;
        gg.speed = sp.speed(a.gait);
        break;
    }
    case ActionType::Follow: {
        if (b.leader != entt::null && reg.valid(b.leader)) {
            const auto& lt = reg.get<Transform>(b.leader);
            const dvec3 behind = -forwardOf(lt.yaw) * (1.2 * toV * scale) + rotateY(dvec3(0.6 * toV, 0, 0), hashToFloat(c.seed) * 6.28);
            gg.has = true;
            gg.goal = lt.position + behind;
            gg.speed = sp.speed(a.gait);
            gg.arrive = 1.0f;
        }
        break;
    }
    case ActionType::Spar: {
        // Rutting stags (D-C19): walk up to each other, lock antlers, shove; the weaker one gives way and runs.
        const entt::entity r = per.rival;
        const bool ok = r != entt::null && reg.valid(r) && reg.get<Perception>(r).threat < 0.5f && reg.get<Brain>(r).action >= 0;
        auto stop = [&](Brain& x, float pause) {
            x.forced = 0;
            x.sparTime = 0;
            x.sparPause = pause;
            x.actionTime = x.actionDuration;
        };
        if (!ok) {
            stop(b, 20.0f);
            break;
        }
        auto& rb = reg.get<Brain>(r);
        if (sp.actions[rb.action].type != ActionType::Spar || reg.get<Perception>(r).rival != e) {
            if (rb.sparPause > 0 || b.sparTime > 0) { // not in the mood, or it broke off
                stop(b, 25.0f);
                break;
            }
            startAction(reg, ctx, r, b.action); // takes up the challenge
            reg.get<Perception>(r).rival = e;
            rb.forced = b.forced = 45.0f;
        }
        const auto& rt = reg.get<Transform>(r);
        dvec3 dir = flat(tr.position - rt.position);
        dir = flatLen(dir) > 1e-3 ? glm::normalize(dir) : forwardOf(tr.yaw);
        const double gap = flatLen(tr.position - rt.position) * voxelSize_, locked = sp.colliderWidth * 3.1;
        gg.face = true;
        gg.faceDir = -dir;
        if (gap > locked + 0.3) {
            gg.has = true;
            gg.goal = rt.position + dir * locked * toV;
            gg.arrive = 0.15f;
            gg.speed = sp.speed(gap > 9.0 ? Gait::Trot : Gait::Walk);
            break;
        }
        m.sparring = std::abs(wrapAngle(yawOf(-dir) - tr.yaw)) < 0.5f;
        if (!m.sparring || !reg.get<Motion>(r).sparring) break;
        b.sparTime += dt;
        // Shoved to and fro as a pair (same direction for both), kept at antler's length.
        const bool first = c.seed < reg.get<Creature>(r).seed;
        push = (first ? dir : -dir) * (0.45 * std::sin(ctx.time * 0.8 + static_cast<double>((c.seed ^ reg.get<Creature>(r).seed) % 7))) + dir * ((locked - gap) * 1.5);
        if (first && b.sparTime > 8.0f + static_cast<float>((c.seed ^ reg.get<Creature>(r).seed) % 9)) {
            auto strength = [&](entt::entity x) { return model(reg.get<Creature>(x)).height + 0.12f * hashToFloat(hashCombine(reg.get<Creature>(x).seed, 77)); };
            const entt::entity loser = strength(e) < strength(r) ? e : r, winner = loser == e ? r : e;
            stop(reg.get<Brain>(loser), 150.0f);
            stop(reg.get<Brain>(winner), 60.0f);
            ++sparFights_;
            for (int k = 0; k < static_cast<int>(sp.actions.size()); ++k) {
                if (sp.actions[k].type == ActionType::Flee) {
                    reg.get<Perception>(loser).threatPos = reg.get<Transform>(winner).position;
                    startAction(reg, ctx, loser, k);
                    reg.get<Brain>(loser).forced = 3.5f;
                }
                if (sp.actions[k].type == ActionType::Call) { // the winner roars after him
                    startAction(reg, ctx, winner, k);
                    reg.get<Brain>(winner).forced = 6.0f;
                }
            }
        }
        break;
    }
    case ActionType::Alert:
        if (a.curl) {
            m.curled = true;
            break;
        }
        gg.face = true;
        gg.faceDir = flat(per.threatPos - tr.position);
        break;
    default: break;
    }

    if (phys && body.inLiquid && gg.has) {
        // Walked into water: back to the dry home first.
        gg.goal = c.home;
        b.target = c.home;
    }
    // Path planning (D-C5): far goals go through the nav grid; waypoints replace the goal for steering.
    dvec3 steer = gg.goal;
    b.pathAge += dt;
    if (gg.has && phys) {
        const double goalDist = flatLen(gg.goal - tr.position) * voxelSize_;
        const bool goalMoved = flatLen(b.pathGoal - gg.goal) * voxelSize_ > 1.5;
        const bool stale = b.pathAge > 6.0f;
        if (goalDist > 2.5 && (goalMoved || stale || (b.path.empty() && !b.pathFailed && !b.pathPartial)) && pathBudget_ > 0) {
            --pathBudget_;
            const auto r = nav_->findPath(*ctx.world, tr.position, gg.goal, agentFor(c.species, c.age));
            if (r.status != vox::NavGrid::Status::Pending) {
                b.path = r.points;
                b.pathIndex = 0;
                b.pathGoal = gg.goal;
                b.pathAge = 0;
                b.pathFailed = r.status == vox::NavGrid::Status::Failed;
                b.pathPartial = r.status == vox::NavGrid::Status::Partial;
            }
        }
        while (b.pathIndex < b.path.size() && flatLen(b.path[b.pathIndex] - tr.position) * voxelSize_ < 0.6) ++b.pathIndex;
        if (b.pathIndex < b.path.size()) steer = b.path[b.pathIndex];
        else if (b.pathPartial && !b.path.empty() && a.type == ActionType::Wallow) {
            // The wallow is not reachable from here: close enough counts (edge of the mud), else forget it.
            b.path.clear();
            b.pathPartial = false;
            if (flatLen(m.mud - tr.position) * voxelSize_ < 4.0) m.mud = tr.position;
            else m.hasMud = false;
            gg.has = false;
        } else if (b.pathPartial && !b.path.empty() && a.type == ActionType::Flee && !toHome) {
            // Cornered (water, rocks, thicket): the flight path ended here – break out sideways or back past the threat.
            dvec3 away = flat(tr.position - per.threatPos);
            if (flatLen(away) < 1e-3) away = forwardOf(tr.yaw);
            b.zigSide = -b.zigSide;
            b.target = tr.position + rotateY(glm::normalize(away), b.zigSide * rng.range(1.6f, 2.6f)) * static_cast<double>(a.distance) * toV;
            b.hasTarget = true;
            b.pauseIn = 1.5f;
            b.path.clear();
            b.pathPartial = false;
            gg.goal = b.target;
            steer = b.target;
        } else if (b.pathPartial && !b.path.empty() && (a.type == ActionType::Forage || a.type == ActionType::Wander)) {
            // The goal was not reachable: the end of the partial path counts as arrived.
            b.hasTarget = false;
            b.path.clear();
            b.pathPartial = false;
            b.pauseIn = rng.range(0.5f, 2.0f);
            gg.has = false;
        }
    } else if (!phys) {
        b.path.clear();
    }
    dvec3 wish(0);
    float speed = 0;
    if (gg.has) {
        const dvec3 d = flat(steer - tr.position);
        const double dist = flatLen(flat(gg.goal - tr.position)) * voxelSize_;
        if (dist < gg.arrive) {
            if (a.type == ActionType::Forage || a.type == ActionType::Wander) {
                b.hasTarget = false;
                b.pauseIn = a.type == ActionType::Forage ? rng.range(2.0f, 6.0f) : rng.range(0.5f, 2.5f);
            }
        } else {
            const float want = yawOf(d);
            speed = gg.speed;
            tr.yaw = turnTowards(tr.yaw, want, sp.turnRate() * dt * (speed > 4.0f ? 0.7f : 1.0f));
            speed *= std::clamp(std::cos(wrapAngle(want - tr.yaw)) * 1.2f, 0.12f, 1.0f);
            if (phys) {
                // Probe ahead: ground height, water, obstacles at chest height.
                const dvec3 f = forwardOf(tr.yaw);
                const dvec3 p = tr.position + f * (body.halfWidth + (0.35 + speed * 0.25) * toV * scale);
                const double up = sp.jumpHeight * scale * toV + 1.0;
                double g;
                bool liquid = false;
                const bool found = groundBelow(ctx, p + dvec3(0, up, 0), up + 3.0 * toV, g, &liquid);
                const double rise = found ? g - tr.position.y : -1e9;
                bool blocked = !found || liquid || rise > sp.jumpHeight * scale * toV;
                if (!blocked) {
                    const i64vec3 chest = floorToVoxel(p + dvec3(0, std::max(rise, 0.0) + body.height * 0.6, 0));
                    blocked = ctx.materials->isSolid(ctx.world->voxel(chest));
                }
                if (blocked) {
                    // Detour: turn the goal away from the obstacle (side alternates per creature).
                    const double side = ((c.seed >> 3) & 1) ? 1.0 : -1.0;
                    if (b.pathIndex < b.path.size()) {
                        b.path.clear(); // the grid did not see this obstacle: plan again
                        b.pathAge = 1e3f;
                    } else {
                        b.target = tr.position + rotateY(glm::normalize(d), side * rng.range(0.9f, 1.6f)) * std::max(dist, 4.0) * toV;
                        b.hasTarget = true;
                    }
                    speed *= 0.3f;
                } else if (rise > body.stepHeight + 0.5 && body.onGround) {
                    loco.jump = true;
                }
            }
            wish = forwardOf(tr.yaw) * static_cast<double>(speed);
        }
    } else if (gg.face && flatLen(gg.faceDir) > 1e-3) {
        tr.yaw = turnTowards(tr.yaw, yawOf(gg.faceDir), sp.turnRate() * 0.6f * dt);
    }
    if (m.sparring) wish = push;
    // Stuck: wanted to move, hardly moved.
    if (speed > 0.3f && m.speed < speed * 0.15f) b.stuckTime += dt;
    else b.stuckTime = 0;
    if (b.stuckTime > 1.5f) {
        b.hasTarget = false;
        b.stuckTime = 0;
        tr.yaw = wrapAngle(tr.yaw + rng.range(1.5f, 3.0f));
    }

    if (phys) {
        loco.wish = wish;
    } else {
        // Far away: move on the surface without collision, avoid water.
        const dvec3 next = tr.position + wish * static_cast<double>(dt) * toV;
        const auto cl = ctx.generator->climateAt(next.x, next.z);
        if (cl.water > cl.height + 0.3 * toV) {
            // Water ahead: a detour to one side (else a target behind the lake is chosen again and again).
            const double side = ((c.seed >> 5) & 1) ? 1.0 : -1.0;
            b.target = tr.position + rotateY(forwardOf(tr.yaw), side * rng.range(1.0f, 1.8f)) * (rng.range(15.0f, 35.0f) * toV);
            b.hasTarget = true;
        } else {
            tr.position = next;
            tr.position.y = terrainHeight(ctx, tr.position + dvec3(0, 2.0 * toV, 0));
        }
        body.position = tr.position;
        body.velocity = dvec3(0);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Climber (squirrel): ground like a walker, trees as vertical trunks to climb.
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::actClimber(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    auto& body = reg.get<CharacterBody>(e);
    auto& loco = reg.get<Locomotion>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));

    const bool onTree = m.mode == Motion::Mode::Climb || m.mode == Motion::Mode::Perch;
    const bool wantTree = a.type == ActionType::Climb || (a.tree && (a.type == ActionType::Flee || a.type == ActionType::Rest)) ||
                          (a.tree && a.type == ActionType::Alert && onTree);

    if (!onTree && !wantTree) {
        actWalker(reg, ctx, e);
        return;
    }
    if (!onTree) {
        // Run to the tree, then start climbing.
        if (!m.hasTree || flatLen(m.tree - tr.position) * voxelSize_ > 15.0) m.hasTree = findTree(ctx, tr.position, 12.0 * toV, rng.next(), m.tree);
        if (!m.hasTree || !ctx.world->isLoadedAround(tr.position)) {
            actWalker(reg, ctx, e); // no tree: flee/rest on the ground
            return;
        }
        const dvec3 d = flat(m.tree - tr.position);
        // At the trunk when bark is right in front (thick trunks stop the body before their center).
        const dvec3 front = tr.position + forwardOf(yawOf(d)) * (body.halfWidth + 1.5) + dvec3(0, 2.5, 0);
        const MaterialId fm = ctx.world->voxel(floorToVoxel(front));
        const bool touching = fm < trunk_.size() && trunk_[fm];
        if (flatLen(d) * voxelSize_ > 0.45 && !touching) {
            loco.mode = Locomotion::Mode::Walk;
            m.physics = true;
            const float want = yawOf(d);
            tr.yaw = turnTowards(tr.yaw, want, sp.turnRate() * dt);
            const float speed = sp.speed(a.type == ActionType::Flee ? Gait::Run : Gait::Hop);
            loco.wish = forwardOf(tr.yaw) * static_cast<double>(speed * std::clamp(std::cos(wrapAngle(want - tr.yaw)) * 1.2f, 0.2f, 1.0f));
            return;
        }
        // At the trunk: find its axis, radius and height.
        const i64vec3 t0 = floorToVoxel(dvec3(m.tree.x, tr.position.y + 0.6 * toV, m.tree.z));
        dvec3 sum(0);
        int n = 0;
        const int R = static_cast<int>(0.8 * toV);
        for (int dz = -R; dz <= R; ++dz)
            for (int dx = -R; dx <= R; ++dx) {
                const MaterialId mm = ctx.world->voxel(t0 + i64vec3(dx, 0, dz));
                if (mm < trunk_.size() && trunk_[mm]) {
                    sum += dvec3(t0.x + dx + 0.5, 0, t0.z + dz + 0.5);
                    ++n;
                }
            }
        if (n == 0) {
            m.hasTree = false;
            return;
        }
        m.trunk = sum / static_cast<double>(n);
        m.trunk.y = std::sqrt(n / PI) + 0.4; // radius in voxels (+ fur)
        double top = tr.position.y;
        for (int k = 0; k < static_cast<int>(20.0 * toV); ++k) {
            const MaterialId mm = ctx.world->voxel(floorToVoxel(dvec3(m.trunk.x, tr.position.y + k, m.trunk.z)));
            if (mm < trunk_.size() && trunk_[mm]) top = tr.position.y + k;
            else if (!(mm < foliage_.size() && foliage_[mm])) break;
        }
        m.climbTarget = top; // remember the top in climbTarget until the goal is chosen below
        m.from = dvec3(tr.position.x, tr.position.y, tr.position.z); // ground point to come back to
        m.mode = Motion::Mode::Climb;
        m.physics = false;
        loco.mode = Locomotion::Mode::Kinematic;
        const double ground = tr.position.y;
        const double maxUp = std::max(1.0 * toV, top - ground - 0.3 * toV);
        double h;
        if (a.type == ActionType::Flee) h = rng.range(3.0f, 6.0f) * toV;
        else if (a.type == ActionType::Rest) h = maxUp;
        else h = rng.range(1.2f, 7.0f) * toV;
        m.to = dvec3(0, ground, top); // x unused, y = ground, z = top
        m.climbTarget = ground + std::min(h, maxUp);
        b.pauseIn = 0;
    }

    // On the trunk: climb towards the target height, cling there; come down when the action no longer wants the tree.
    const double ground = m.to.y, top = m.to.z;
    double target = m.climbTarget;
    if (!wantTree) target = ground;
    const double dy = target - tr.position.y;
    const float climb = sp.speed(Gait::Climb) * (a.type == ActionType::Flee ? 1.7f : 1.0f);
    loco.mode = Locomotion::Mode::Kinematic;
    if (std::abs(dy) > 0.05 * toV) {
        m.mode = Motion::Mode::Climb;
        const double step = std::min(std::abs(dy), static_cast<double>(climb * dt) * toV);
        tr.position.y += dy > 0 ? step : -step;
        an.bodyPitch = dy > 0 ? PI * 0.5f : -PI * 0.5f; // head first up and down
        // Spiral a little around the trunk.
        const double ang = std::atan2(tr.position.z - m.trunk.z, tr.position.x - m.trunk.x) + dt * 0.6 * (((c.seed >> 5) & 1) ? 1 : -1);
        tr.position.x = m.trunk.x + std::cos(ang) * m.trunk.y;
        tr.position.z = m.trunk.z + std::sin(ang) * m.trunk.y;
        tr.yaw = yawOf(dvec3(m.trunk.x, 0, m.trunk.z) - flat(tr.position));
    } else if (!wantTree) {
        // Back on the ground.
        m.mode = Motion::Mode::Ground;
        an.bodyPitch = 0;
        tr.yaw = wrapAngle(tr.yaw + PI);
        tr.position += forwardOf(tr.yaw) * (0.15 * toV);
        body.velocity = dvec3(0);
        return;
    } else {
        m.mode = Motion::Mode::Perch;
        an.bodyPitch = (a.type == ActionType::Rest) ? 0.0f : PI * 0.5f;
        if (a.type == ActionType::Climb) {
            // Explore: after a pause pick another height (or go down a bit).
            b.pauseIn -= dt;
            if (b.pauseIn <= 0) {
                b.pauseIn = rng.range(1.5f, 4.5f);
                m.climbTarget = ground + rng.range(0.8f, 1.0f) * std::max(1.0 * toV, std::min(top - ground - 0.3 * toV, 8.0 * toV)) * rng.uniform();
                m.climbTarget = std::max(m.climbTarget, ground + 0.6 * toV);
            }
        }
    }
    body.position = tr.position;
    body.velocity = dvec3(0);
}

// ---------------------------------------------------------------------------------------------------------------
// Hopper (frog): hops on the bank, swims at the surface, dives when scared.
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::actHopper(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    if (!loaded(ctx, tr.position)) return; // frozen outside the loaded world

    if (m.moving) {
        if (stepSegment(m, tr, dt)) {
            // Landed: in water or on the ground?
            double g;
            bool liquid = false;
            if (groundBelow(ctx, tr.position + dvec3(0, 0.5 * toV, 0), 2.0 * toV, g, &liquid) && liquid) {
                if (m.mode != Motion::Mode::Water) playSound(reg, e, "splash");
                m.mode = Motion::Mode::Water;
                tr.position.y = g - 0.02 * toV;
            } else {
                m.mode = Motion::Mode::Ground;
            }
        }
        an.bodyPitch = m.moving ? 0.3f * (1.0f - 2.0f * m.t / m.duration) : 0.0f;
        return;
    }

    const HopDef& hop = sp.hop;
    auto hopTo = [&](dvec3 dir, double lenM, float durScale) {
        dvec3 to = tr.position + glm::normalize(flat(dir)) * lenM * toV;
        double g;
        bool liquid = false;
        if (!groundBelow(ctx, to + dvec3(0, 0.6 * toV, 0), 2.0 * toV, g, &liquid)) return false;
        if (g - tr.position.y > hop.maxRise * toV) return false; // too high
        if (hop.set && liquid) return false;                     // scurrying animals stay out of the water
        to.y = liquid ? g - 0.02 * toV : g;
        tr.yaw = yawOf(dir);
        // Frogs: a fixed hop rhythm; others (mice) scurry at their hop speed with a flat arc.
        const float dur = hop.set ? static_cast<float>(lenM) / std::max(sp.speed(durScale < 1.0f ? Gait::Run : Gait::Hop), 0.05f) + 0.04f
                                  : static_cast<float>(0.22 + 0.25 * lenM) * durScale;
        beginSegment(m, tr.position, to, dur, static_cast<float>((0.05 + 0.2 * lenM) * toV) * hop.arc);
        m.mode = Motion::Mode::Ground;
        return true;
    };

    // Home (hole): slip in when a home action reaches the entrance, stay until the action changes, then come out.
    Home* home = reg.try_get<Home>(e);
    const bool toHome = a.home && home && home->found;
    if (m.inHome) {
        // Alarmed or resting it waits inside; only actions that need the outside (foraging ...) bring it out.
        if (toHome || a.type == ActionType::Alert || a.type == ActionType::Flee || a.type == ActionType::Rest) return;
        m.inHome = false;
        m.mode = Motion::Mode::Ground;
        tr.position = home ? home->entrance : tr.position;
        m.hopIn = rng.range(0.3f, 1.0f); // look around first
        return;
    }
    if (toHome && m.mode == Motion::Mode::Ground) {
        const dvec3 d = flat(home->entrance - tr.position);
        const double dist = flatLen(d) * voxelSize_;
        if (dist < sp.home.hideDistance) {
            if (!sp.home.hide) return; // lies in it, visible
            m.mode = Motion::Mode::Hidden;
            m.inHome = true;
            tr.position = home->entrance;
            ++homeStats_.entered;
            return;
        }
        m.hopIn -= dt;
        if (m.hopIn <= 0) {
            const bool flee = a.type == ActionType::Flee;
            const vec2 len = flee ? hop.fleeLength : hop.length;
            const double l = std::min(dist + 0.02, static_cast<double>(rng.range(len.x, len.y)));
            if (!hopTo(d, l, flee ? 0.8f : 1.0f)) hopTo(rotateY(d, rng.range(-1.2f, 1.2f)), l, 1.0f); // around the obstacle
            m.hopIn = flee ? rng.range(hop.fleePause.x, hop.fleePause.y) * 0.5f : rng.range(0.05f, 0.4f);
        }
        return;
    }

    if (m.mode == Motion::Mode::Hidden) {
        // Dived: stay under until the action changes, then resurface.
        if (a.type != ActionType::Flee || b.actionTime > b.actionDuration) {
            m.mode = Motion::Mode::Water;
            tr.position.y += 0.15 * toV;
        }
        return;
    }
    if (m.mode == Motion::Mode::Water) {
        // Floating with the head out; swim around, dive when scared, climb out to forage.
        double g;
        bool liquid = false;
        if (groundBelow(ctx, tr.position + dvec3(0, 0.3 * toV, 0), 1.5 * toV, g, &liquid) && liquid) tr.position.y = g - 0.02 * toV;
        dvec3 goal = tr.position;
        float speed = 0;
        if (a.type == ActionType::Flee) {
            m.mode = Motion::Mode::Hidden;
            tr.position.y -= 0.15 * toV;
            return;
        }
        if (a.type == ActionType::Wander) {
            if (!b.hasTarget) {
                const dvec3 center = m.hasWater ? m.water : tr.position;
                b.target = center + rotateY(dvec3(rng.range(0.3f, a.radius) * toV, 0, 0), rng.uniform() * 2 * PI);
                b.hasTarget = true;
            }
            goal = b.target;
            speed = sp.speed(Gait::Swim);
        } else if (a.type == ActionType::Forage || a.type == ActionType::Idle) {
            goal = c.home; // back to the bank
            speed = sp.speed(Gait::Swim);
        }
        const dvec3 d = flat(goal - tr.position);
        const double dist = flatLen(d) * voxelSize_;
        if (speed > 0 && dist > 0.15) {
            tr.yaw = turnTowards(tr.yaw, yawOf(d), sp.turnRate() * dt);
            const dvec3 next = tr.position + forwardOf(tr.yaw) * static_cast<double>(speed * dt) * toV;
            double g2;
            bool liq2 = false;
            if (groundBelow(ctx, next + dvec3(0, 0.3 * toV, 0), 1.5 * toV, g2, &liq2) && liq2) tr.position = dvec3(next.x, g2 - 0.02 * toV, next.z);
            else if (a.type != ActionType::Wander) hopTo(d, std::min(dist + 0.1, 0.6), 1.0f); // reached the bank
            else b.hasTarget = false;
        } else if (a.type == ActionType::Wander) {
            b.hasTarget = false;
        }
        return;
    }

    // On the ground.
    m.hopIn -= dt;
    switch (a.type) {
    case ActionType::Flee: {
        // Towards the water with long jumps, else away from the threat.
        dvec3 dir = flat(tr.position - per.threatPos);
        if (m.hasWater) dir = flat(m.water - tr.position);
        if (flatLen(dir) < 1e-3) dir = forwardOf(tr.yaw);
        if (m.hopIn <= 0) {
            hopTo(rotateY(dir, rng.range(-0.3f, 0.3f)), rng.range(hop.fleeLength.x, hop.fleeLength.y), 0.8f);
            m.hopIn = rng.range(hop.fleePause.x, hop.fleePause.y);
        }
        break;
    }
    case ActionType::Wander: {
        // Swim: hop into the water first.
        if (m.hasWater && m.hopIn <= 0) {
            hopTo(flat(m.water - tr.position), std::min(0.6, flatLen(m.water - tr.position) * voxelSize_ + 0.2), 1.0f);
            m.hopIn = rng.range(0.2f, 0.6f);
        }
        break;
    }
    case ActionType::Forage: {
        // Short hops near home now and then.
        if (m.hopIn <= 0) {
            dvec3 dir = rotateY(dvec3(1, 0, 0), rng.uniform() * 2 * PI);
            const dvec3 center = (home && home->found) ? home->entrance : c.home; // forage around the hole
            if (flatLen(center - tr.position) * voxelSize_ > a.radius) dir = flat(center - tr.position);
            if (!hopTo(dir, rng.range(hop.length.x, hop.length.y), 1.0f)) tr.yaw = wrapAngle(tr.yaw + rng.range(1.0f, 2.5f));
            m.hopIn = rng.range(hop.pause.x, hop.pause.y);
        }
        break;
    }
    case ActionType::Alert: tr.yaw = turnTowards(tr.yaw, yawOf(flat(per.threatPos - tr.position)), 2.0f * dt); break;
    default: break;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Bird (robin): hops on the ground, flies between perches in bushes and trees.
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::actBird(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    if (m.buildingPending) settleAtBuilding(ctx, reg.get<Creature>(e), m, c.home); // the tower lookup came back (D-C44)
    auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    const bool hoverAction = a.type == ActionType::Wander && a.gait == Gait::Fly && a.hover.y > 0; // kestrel (D-C39)
    const bool soarAction = a.type == ActionType::Wander && a.gait == Gait::Fly && !hoverAction;
    if (!soarAction || m.mode != Motion::Mode::Air) m.soaring = false;
    if (!hoverAction || m.mode != Motion::Mode::Air) m.hovering = false;
    if (!loaded(ctx, tr.position) && !m.soaring && !hoverAction && m.ascent == 0 && !(m.moving && m.mode == Motion::Mode::Air)) return; // flights need no voxels
    if (c.age == Age::Baby && sp.ageDef(Age::Baby).nest) { // chicks in the nest on the ground: duck, watch, beg
        if (a.type == ActionType::Alert) tr.yaw = turnTowards(tr.yaw, yawOf(flat(per.threatPos - tr.position)), 1.5f * dt);
        return;
    }

    if (m.moving) {
        const bool flying = m.mode == Motion::Mode::Air;
        const dvec3 before = tr.position;
        if (stepSegment(m, tr, dt)) {
            if (flying) m.mode = m.landing; // on a perch or on the ground
            // Swoop (D-C9): talons at the landing point.
            if (a.type == ActionType::Hunt && per.prey != entt::null && reg.valid(per.prey) && !reg.get<Creature>(per.prey).caught &&
                glm::length(reg.get<Transform>(per.prey).position - tr.position) * voxelSize_ < sp.diet.catchDistance + 0.15)
                catchPrey(reg, e, per.prey);
        } else if (flying) {
            const dvec3 v = tr.position - before;
            if (flatLen(v) > 1e-6) tr.yaw = yawOf(v);
            an.bodyPitch = static_cast<float>(std::atan2(v.y, flatLen(v)));
        }
        return;
    }

    // The free-path test starts and ends 0.9 m above ground spots: grass there would block every lower ray.
    auto flyTo = [&](dvec3 to, Motion::Mode landing) {
        const dvec3 from = tr.position + dvec3(0, 0.05 * toV, 0);
        const double startUp = m.mode == Motion::Mode::Ground ? 0.9 : 0.3, endUp = landing == Motion::Mode::Ground ? 0.9 : 0.3;
        if (!pathClear(ctx, from + dvec3(0, startUp * toV, 0), to + dvec3(0, endUp * toV, 0))) return false;
        const double dist = glm::length(to - from) * voxelSize_;
        m.mode = Motion::Mode::Air;
        m.landing = landing;
        tr.yaw = yawOf(to - from);
        beginSegment(m, tr.position, to, static_cast<float>(dist / sp.speed(Gait::Fly) + 0.25), static_cast<float>(std::max(0.3, dist * 0.18) * toV));
        return true;
    };
    auto groundSpot = [&](dvec3 around, double radiusM, dvec3& spot) {
        for (int i = 0; i < 12; ++i) {
            const dvec3 q = around + rotateY(dvec3(rng.range(0.5f, static_cast<float>(radiusM)) * toV, 0, 0), rng.uniform() * 2 * PI);
            double g;
            bool liquid = false;
            // High in the air (song flight, a high perch): search down from just above the generator ground.
            const double top = std::min(around.y + 3.0 * toV, ctx.generator->surfaceAt(q.x, q.z).height + 6.0 * toV);
            if (groundBelow(ctx, dvec3(q.x, top, q.z), 8.0 * toV, g, &liquid) && !liquid) {
                spot = dvec3(q.x, g, q.z);
                return true;
            }
        }
        return false;
    };

    // Mobbing (D-C21): pass after pass close over the owl or buzzard, calling, until it flies off.
    if (a.type == ActionType::Mob) {
        const entt::entity r = per.mob;
        if (r == entt::null || !reg.valid(r) || reg.get<Motion>(r).mode == Motion::Mode::Hidden || reg.get<Perception>(r).harass > 0.95f || b.actionTime > b.actionDuration) {
            b.huntPause = rng.range(35.0f, 70.0f); // enough for now: it leaves, or they tire of it
            b.actionTime = b.actionDuration;
            return;
        }
        if (b.pauseIn > 0) {
            b.pauseIn -= dt;
            return;
        }
        const dvec3 rp = reg.get<Transform>(r).position;
        dvec3 dir = flat(rp - tr.position);
        const double dist = flatLen(dir) * voxelSize_;
        dir = rotateY(dist > 0.1 ? glm::normalize(dir) : forwardOf(tr.yaw), rng.range(-0.7f, 0.7f));
        const dvec3 from = tr.position + dvec3(0, (m.mode == Motion::Mode::Ground ? 0.9 : 0.2) * toV, 0);
        const dvec3 to = rp + dir * (rng.range(2.0f, 4.5f) * toV) + dvec3(0, rng.range(0.7f, 2.4f) * toV, 0);
        if (!pathClear(ctx, from, to)) {
            b.pauseIn = 0.4f; // crowns in between: try another line
            return;
        }
        m.mode = Motion::Mode::Air;
        m.landing = Motion::Mode::Air;
        tr.yaw = yawOf(to - tr.position);
        const double len = glm::length(to - tr.position) * voxelSize_;
        beginSegment(m, tr.position, to, static_cast<float>(len / sp.speed(Gait::Fly) + 0.2), static_cast<float>(-std::min(len * 0.06, 0.8) * toV)); // sagging: a dive and up again
        if (dist < 12.0) {
            auto& rper = reg.get<Perception>(r);
            const bool before = rper.harass < 0.8f;
            rper.harass = std::min(1.0f, rper.harass + 0.13f);
            rper.harassPos = tr.position;
            if (before && rper.harass >= 0.8f) ++mobbings_;
        }
        return;
    }

    // Soaring on a thermal (buzzard): circle high above the home, wings still; other actions leave the circle by flying
    // to a perch, swooping onto prey (hunt) or fleeing.
    if (soarAction) {
        soar(reg, ctx, e);
        return;
    }
    if (hoverAction) {
        hoverFlight(reg, ctx, e);
        return;
    }
    // Song flight; another action (but flight from danger) first lets the lark come down the usual way.
    if (a.ascend.y > 0 || (m.ascent > 0 && a.type != ActionType::Flee)) {
        if (a.ascend.y <= 0) m.ascent = 3;
        songFlight(reg, ctx, e);
        return;
    }
    m.ascent = 0;

    // Trunk work (woodpecker): actions with `tree` are done clinging to a trunk – hitching up in jerks, hacking, drumming.
    if (a.tree && a.type != ActionType::Flee) {
        if (m.mode == Motion::Mode::Climb) {
            an.bodyPitch = 1.35f;
            tr.yaw = yawOf(flat(m.trunk - tr.position));
            m.hopIn -= dt;
            if (m.hopIn <= 0) {
                const double up = rng.range(0.06f, 0.14f) * toV;
                const dvec3 to = tr.position + dvec3(0, up, 0);
                const dvec3 inward = flatLen(m.trunk - to) > 1e-6 ? glm::normalize(flat(m.trunk - to)) : dvec3(1, 0, 0);
                const MaterialId wood = ctx.world->voxel(floorToVoxel(to + inward * 0.6));
                const bool stillTrunk = wood < trunk_.size() && trunk_[wood];
                const double above = (to.y - terrainHeight(ctx, dvec3(m.trunk.x, to.y, m.trunk.z))) * voxelSize_;
                if (stillTrunk && above < m.climbTarget) beginSegment(m, tr.position, to, 0.1f, 0.0f);
                else m.hasTree = false; // top reached or a branch: next time another trunk
                m.hopIn = a.type == ActionType::Forage ? rng.range(1.2f, 4.0f) : rng.range(3.0f, 8.0f);
            }
            if (m.hasTree) return;
            m.mode = Motion::Mode::Perch; // let go: fly on to the next trunk below
        }
        if (b.pauseIn > 0) {
            b.pauseIn -= dt;
            return;
        }
        dvec3 trunk;
        if (findTree(ctx, tr.position, 18.0 * toV, rng.next(), trunk)) {
            // Cling to the trunk surface on the side facing the bird, 1-5 m up.
            dvec3 out = flat(tr.position - trunk);
            out = flatLen(out) > 1e-6 ? glm::normalize(out) : rotateY(dvec3(1, 0, 0), rng.uniform() * 2 * PI);
            const double base = terrainHeight(ctx, trunk + dvec3(0, 2.0 * toV, 0));
            dvec3 p(trunk.x, base + rng.range(1.0f, 5.0f) * toV, trunk.z);
            for (int k = 0; k < 12; ++k) {
                const MaterialId mm = ctx.world->voxel(floorToVoxel(p));
                if (!(mm < trunk_.size() && trunk_[mm])) break;
                p += out * 0.5;
            }
            const MaterialId here = ctx.world->voxel(floorToVoxel(p - out * 0.5));
            if (here < trunk_.size() && trunk_[here] && flyTo(p, Motion::Mode::Climb)) {
                m.trunk = dvec3(trunk.x, 0, trunk.z);
                m.hasTree = true;
                m.climbTarget = rng.range(5.0f, 9.0f);
                m.hopIn = rng.range(0.5f, 1.5f);
                return;
            }
        }
        b.pauseIn = 1.0f;
        return;
    }
    if (m.mode == Motion::Mode::Climb) m.mode = Motion::Mode::Perch; // other actions start from the trunk like from a perch

    const bool wantPerch = a.type == ActionType::Perch || (a.type == ActionType::Rest && a.perch) ||
                           ((a.type == ActionType::Call || a.type == ActionType::Alert) && a.perch); // warning from a lookout
    // Ground birds (skylark) rest and call on the ground: down from the air first.
    if (!wantPerch && m.mode == Motion::Mode::Air && (a.type == ActionType::Rest || a.type == ActionType::Call || a.type == ActionType::Idle || a.type == ActionType::Alert)) {
        if (b.pauseIn > 0) {
            b.pauseIn -= dt;
            return;
        }
        dvec3 to;
        if (!(groundSpot(tr.position, 4.0, to) && flyTo(to, Motion::Mode::Ground))) b.pauseIn = 1.0f;
        return;
    }
    switch (a.type) {
    case ActionType::Flee: {
        if (b.hasTarget) break; // already fled for this action
        if (b.pauseIn > 0) {
            b.pauseIn -= dt;
            break;
        }
        b.hasTarget = true;
        const dvec3 away = flatLen(tr.position - per.threatPos) > 1e-3 ? glm::normalize(flat(tr.position - per.threatPos)) : forwardOf(tr.yaw);
        dvec3 to;
        if (findPerch(ctx, tr.position + away * static_cast<double>(a.distance) * 0.5 * toV, a.distance * 0.5 * toV, rng.next(), away, to, sp.perchHeight) && flyTo(to, Motion::Mode::Perch)) break;
        if (groundSpot(tr.position + away * static_cast<double>(a.distance) * toV, 3.0, to) && flyTo(to, Motion::Mode::Ground)) break;
        // Nowhere to go (blocked by crowns or rocks): try again in a moment, with another random direction.
        b.hasTarget = false;
        b.pauseIn = 0.8f;
        break;
    }
    case ActionType::Forage: {
        const bool carrion = per.carrion > 0.0f;
        const double toCarrion = carrion ? flatLen(per.carrionPos - tr.position) * voxelSize_ : 0.0;
        if (carrion && m.mode == Motion::Mode::Ground && toCarrion < 0.5) { // feeds on what is left
            tr.yaw = turnTowards(tr.yaw, yawOf(flat(per.carrionPos - tr.position)), 3.0f * dt);
            for (Remains& r : remains_)
                if (glm::length(r.pos - per.carrionPos) < 1.0) r.left -= 3.0f * dt;
            remainsEaten_ += dt;
            break;
        }
        if (m.mode != Motion::Mode::Ground || (carrion && toCarrion > 5.0)) {
            if (b.pauseIn > 0) {
                b.pauseIn -= dt;
                break;
            }
            dvec3 to;
            const dvec3 center = carrion ? per.carrionPos : flatLen(c.home - tr.position) * voxelSize_ > sp.homeRadius ? c.home : tr.position;
            if (groundSpot(center, carrion ? 1.5 : 4.0, to) && flyTo(to, Motion::Mode::Ground)) break;
            b.pauseIn = 1.0f;
            break;
        }
        // Hop about with pauses; the pose pecks while standing.
        m.hopIn -= dt;
        if (m.hopIn <= 0) {
            int hops = rng.rangeInt(1, 4);
            dvec3 dir = rotateY(dvec3(1, 0, 0), rng.uniform() * 2 * PI);
            if (flatLen(c.home - tr.position) * voxelSize_ > a.radius * 2) dir = glm::normalize(flat(c.home - tr.position));
            if (carrion) dir = glm::normalize(flat(per.carrionPos - tr.position));
            const double stride = std::clamp(model(c).height / 0.15f, 1.0f, 2.6f); // bigger birds take longer steps
            const dvec3 to0 = tr.position + dir * (rng.range(0.08f, 0.16f) * stride * toV);
            double g;
            bool liquid = false;
            if (groundBelow(ctx, to0 + dvec3(0, 0.3 * toV, 0), 1.0 * toV, g, &liquid) && !liquid && g - tr.position.y < 0.25 * toV) {
                tr.yaw = yawOf(dir);
                const bool walks = a.gait == Gait::Walk; // larks run in short bursts, robins hop
                beginSegment(m, tr.position, dvec3(to0.x, g, to0.z), walks ? 0.2f : 0.13f, static_cast<float>((walks ? 0.004 : 0.035) * toV));
            }
            m.hopIn = hops > 1 ? rng.range(0.08f, 0.25f) : rng.range(0.6f, 2.5f);
        }
        break;
    }
    case ActionType::Alert: tr.yaw = turnTowards(tr.yaw, yawOf(flat(per.threatPos - tr.position)), 4.0f * dt); break;
    case ActionType::Hunt: {
        // D-C9: watch from the perch, swoop onto prey on the ground; eat there, then the next action flies up again.
        if (b.eatIn > 0) {
            b.eatIn -= dt;
            if (b.eatIn <= 0) b.actionTime = b.actionDuration;
            break;
        }
        const entt::entity prey = per.prey;
        if (prey == entt::null || !reg.valid(prey) || reg.get<Creature>(prey).caught || b.rushTime > 0) {
            b.huntPause = b.rushTime > 0 ? 20.0f : 6.0f; // the swoop missed (or the prey is gone)
            b.rushTime = 0;
            b.actionTime = b.actionDuration;
            break;
        }
        if (b.pauseIn > 0) {
            b.pauseIn -= dt;
            tr.yaw = turnTowards(tr.yaw, yawOf(flat(reg.get<Transform>(prey).position - tr.position)), 3.0f * dt);
            break;
        }
        // Aim where the prey is; a short wait on the perch first (head turned towards it).
        if (flyTo(reg.get<Transform>(prey).position, Motion::Mode::Ground)) b.rushTime = 0.01f;
        else b.pauseIn = 1.0f;
        break;
    }
    default: break;
    }
    if (wantPerch && m.mode != Motion::Mode::Perch) {
        if (b.pauseIn > 0) {
            b.pauseIn -= dt;
            return;
        }
        dvec3 to;
        // Social species roost together: beside the one that sits already.
        const entt::entity lead = b.leader;
        if (a.type == ActionType::Rest && lead != entt::null && reg.valid(lead) && reg.get<Motion>(lead).mode == Motion::Mode::Perch &&
            findPerch(ctx, reg.get<Transform>(lead).position, 4.0 * toV, rng.next(), dvec3(0), to, sp.perchHeight) && flyTo(to, Motion::Mode::Perch))
            return;
        // Ledge birds (kestrel, D-C44): mostly on the tower or ruin of their range, roosting there almost always.
        if (m.hasBuilding && flatLen(m.building - tr.position) * voxelSize_ < 150.0 &&
            rng.chance(a.type == ActionType::Rest ? 0.9f : sp.ledgeShare) && findLedge(ctx, m.building, rng.next(), to) &&
            flyTo(to, Motion::Mode::Perch)) {
            ++ledgeFlights_;
            return;
        }
        if (findPerch(ctx, tr.position, std::max(8.0, sp.perchHeight.y * 1.5) * toV, rng.next(), dvec3(0), to, sp.perchHeight) &&
            flyTo(to, Motion::Mode::Perch))
            return;
        b.pauseIn = 1.5f; // nothing found: try again later (sing or rest on the ground meanwhile)
    }
}

// Song flight (skylark, D-C36): from the ground straight up in a loose widening spiral, singing all the way, a long
// hover high above the field with fluttering wings, then down in stages and a last steep drop to the ground. The
// action's duration decides when the descent begins; a threat or another action ends it like any flight.
void CreatureSystem::songFlight(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    constexpr float CLIMB = 1.6f, SINK = 1.8f, DROP = 7.0f, DROP_FROM = 7.0f; // m/s; m above the ground where it plunges
    if (m.ascent == 0) {
        if (b.pauseIn > 0) {
            b.pauseIn -= dt;
            return;
        }
        Rng hr(hashCombine(c.seed, static_cast<u64>(ctx.time * 10.0)));
        m.circle = tr.position;
        m.circleAlt = hr.range(a.ascend.x, a.ascend.y);
        m.circleRadius = 0.0f; // grows while it climbs
        m.circleAngle = hr.uniform() * 2 * PI;
        m.climbTarget = 0.0f;  // m above the ground right now
        m.mode = Motion::Mode::Air;
        m.ascent = 1;
        ++songFlights_;
        playSound(reg, e, "flap");
    }
    // The flight path: a spiral around the start point, the height from the generator ground under it.
    const float remaining = b.actionDuration - b.actionTime;
    constexpr float HOLD = 1.4f, STEP = 5.0f; // s holding still in every STEP s of the descent
    const float sink = SINK * (1.0f - HOLD / STEP) + 0.15f * HOLD / STEP;
    const float down = (m.circleAlt - DROP_FROM) / sink + DROP_FROM / DROP + 3.0f;
    if (m.ascent < 3 && remaining < down) m.ascent = 3;
    float h = static_cast<float>(m.climbTarget);
    if (m.ascent == 1) {
        h += CLIMB * dt;
        m.circleRadius = std::min(6.0f, m.circleRadius + 0.25f * dt);
        m.circleAngle += 0.35f * dt;
        if (h >= m.circleAlt) m.ascent = 2;
    } else if (m.ascent == 2) {
        // Hovering: hangs almost still against the wind, drifting a little.
        m.circleAngle += 0.05f * dt * std::sin(static_cast<float>(ctx.time) * 0.13f + static_cast<float>(c.seed % 11));
        h = m.circleAlt + 0.6f * std::sin(static_cast<float>(ctx.time) * 0.4f + static_cast<float>(c.seed % 5));
    } else {
        // Down in steps (sinking, holding, sinking again), the last meters a plunge with closed wings.
        const bool hold = std::fmod(static_cast<float>(ctx.time) + static_cast<float>(c.seed % 7), STEP) < HOLD;
        h -= (h > DROP_FROM ? (hold ? 0.15f : SINK) : DROP) * dt;
        m.circleRadius = std::max(0.0f, m.circleRadius - 0.3f * dt);
    }
    m.climbTarget = h;
    songTop_ = std::max(songTop_, h);
    const dvec3 p(m.circle.x + std::cos(m.circleAngle) * m.circleRadius * toV, 0, m.circle.z + std::sin(m.circleAngle) * m.circleRadius * toV);
    double ground = ctx.generator->surfaceAt(p.x, p.z).height;
    bool liquid = false;
    if (loaded(ctx, p) && h < 3.0f) groundBelow(ctx, dvec3(p.x, tr.position.y + 1.0 * toV, p.z), 4.0 * toV, ground, &liquid);
    const dvec3 next(p.x, ground + std::max(0.0f, h) * toV, p.z);
    const dvec3 v = next - tr.position;
    if (flatLen(v) > 1e-4) tr.yaw = turnTowards(tr.yaw, yawOf(v), 2.0f * dt);
    an.bodyPitch = m.ascent == 1 ? 0.5f : 0.0f; // climbing steeply, breast up
    tr.position = next;
    if (m.ascent == 3 && h <= 0.0f) { // landed
        m.mode = Motion::Mode::Ground;
        m.ascent = 0;
        ++songLandings_;
        if (a.ascend.y > 0) b.actionTime = b.actionDuration;
    }
}

// Soaring on a thermal (buzzard, stork): circle high above the home, wings still; other actions leave the circle by
// flying to a perch, swooping onto prey (hunt) or fleeing.
void CreatureSystem::soar(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    // Big birds circle wider and higher (stork: 1 m tall; buzzard and smaller unchanged).
    const float big = std::clamp(model(c).height / 0.6f, 1.0f, 1.6f);
    if (m.mode == Motion::Mode::Air && m.soaring) {
        const float speed = sp.speed(Gait::Fly) * 0.55f;
        m.circleAngle += speed / std::max(m.circleRadius, 5.0f) * dt;
        m.circle += dvec3(std::cos(ctx.time * 0.05 + c.seed % 7), 0, std::sin(ctx.time * 0.04 + c.seed % 5)) * (0.4 * dt * toV); // thermal drifts
        const double ground = ctx.generator->surfaceAt(m.circle.x, m.circle.z).height;
        const dvec3 next = dvec3(m.circle.x + std::cos(m.circleAngle) * m.circleRadius * toV,
                                 ground + (m.circleAlt + 2.0f * std::sin(m.circleAngle * 0.5f)) * toV,
                                 m.circle.z + std::sin(m.circleAngle) * m.circleRadius * toV);
        const dvec3 v = next - tr.position;
        if (flatLen(v) > 1e-6) tr.yaw = yawOf(v);
        an.bodyPitch = 0.0f;
        tr.position = next;
        return;
    }
    if (b.pauseIn > 0) {
        b.pauseIn -= dt;
        return;
    }
    // Take off and climb into a circle around the home.
    Rng hr(hashCombine(c.seed, 0x50A5));
    m.circleRadius = hr.range(14.0f, 28.0f) * big;
    m.circleAlt = hr.range(22.0f, 38.0f) * std::sqrt(big);
    m.circle = c.home + rotateY(dvec3(hr.range(0.0f, sp.homeRadius * 0.4f) * toV, 0, 0), hr.uniform() * 2 * PI);
    const float nearest = static_cast<float>(std::atan2(tr.position.z - m.circle.z, tr.position.x - m.circle.x));
    const double height = ctx.generator->surfaceAt(m.circle.x, m.circle.z).height + m.circleAlt * toV;
    auto entryAt = [&](float angle) {
        return dvec3(m.circle.x + std::cos(angle) * m.circleRadius * toV, height, m.circle.z + std::sin(angle) * m.circleRadius * toV);
    };
    auto climbTo = [&](dvec3 to) {
        m.mode = Motion::Mode::Air;
        m.landing = Motion::Mode::Air;
        const double dist = glm::length(to - tr.position) * voxelSize_;
        beginSegment(m, tr.position, to, static_cast<float>(dist / (sp.speed(Gait::Fly) * 0.6f) + 0.5), 0.0f);
    };
    // A free line to the circle (nearest point first, then around it); from the ground start above the grass.
    const dvec3 start = tr.position + dvec3(0, (m.mode == Motion::Mode::Air ? 0.0 : 0.9) * toV, 0);
    for (int k = 0; k < 8; ++k) {
        const float angle = nearest + (k % 2 ? 1.0f : -1.0f) * static_cast<float>((k + 1) / 2) * PI / 4;
        if (!pathClear(ctx, start, entryAt(angle))) continue;
        m.circleAngle = angle;
        m.soaring = true;
        climbTo(entryAt(angle));
        playSound(reg, e, "flap");
        return;
    }
    // Under the canopy: straight up above the treetops first, the circle follows from there.
    const dvec3 above(tr.position.x, std::max(height, tr.position.y + 1.0 * toV), tr.position.z);
    if (m.mode != Motion::Mode::Air && pathClear(ctx, start, above)) climbTo(above);
    else if (m.mode == Motion::Mode::Air) {
        m.circleAngle = nearest; // already up there: no way around is free, take the direct one
        m.soaring = true;
        climbTo(entryAt(nearest));
    } else b.pauseIn = 2.0f; // crowns above: wait (or another action takes it to a perch)
    return;
}

// Rüttelflug (kestrel, D-C39): the bird picks a spot over open ground within its home range, flies there and hangs
// still in the air at `hover` m, head steady, wings fluttering fast, body tilted up; after a few seconds it either
// drops a few metres and hovers again (it saw something) or moves on to the next spot. Prey seen from up there starts
// the hunt action, whose swoop leaves the hover like the buzzard's leaves the thermal.
void CreatureSystem::hoverFlight(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    auto groundAt = [&](dvec3 p) {
        double g = ctx.generator->surfaceAt(p.x, p.z).height;
        if (loaded(ctx, p)) groundBelow(ctx, dvec3(p.x, g + 3.0 * toV, p.z), 8.0 * toV, g);
        return g;
    };
    if (m.mode == Motion::Mode::Air && m.hovering) {
        const float t = static_cast<float>(ctx.time) + static_cast<float>(c.seed % 13);
        // Hanging in the wind: a few centimetres of drift, the head stays where it is.
        const dvec3 at = m.circle + dvec3(0.12 * std::sin(t * 0.9), 0, 0.12 * std::cos(t * 0.7)) * toV;
        tr.position = dvec3(at.x, m.circle.y + (m.circleAlt + 0.1f * std::sin(t * 1.7f)) * toV, at.z);
        tr.yaw = turnTowards(tr.yaw, m.circleAngle, 1.5f * dt); // into the wind
        an.bodyPitch = 0.55f;
        m.hoverLeft -= dt;
        if (m.hoverLeft <= 0) {
            Rng hr(hashCombine(c.seed, static_cast<u64>(ctx.time * 10.0)));
            if (m.circleAlt > a.hover.x * 0.5f + 2.0f && hr.chance(0.35f)) { // something below: down a step and look again
                m.circleAlt = std::max(a.hover.x * 0.4f, m.circleAlt - hr.range(2.5f, 5.0f));
                m.hoverLeft = hr.range(3.0f, 8.0f);
                ++hoverDrops_;
            } else {
                m.hovering = false; // on to the next spot
                m.hoverLeft = 0.0f;
            }
        }
        return;
    }
    if (m.mode == Motion::Mode::Air && m.moving) return; // still on the way (the segment moves it)
    if (b.pauseIn > 0) {
        b.pauseIn -= dt;
        return;
    }
    if (m.mode == Motion::Mode::Air && m.hoverLeft < 0) { // arrived at the spot: hover
        m.hovering = true;
        m.hoverLeft = Rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 7.0))).range(4.0f, 12.0f);
        ++hoverSpots_;
        playSound(reg, e, "call");
        return;
    }
    // The next spot: over open ground (no crown or roof up to above the hover height), not over water.
    Rng hr(hashCombine(c.seed, static_cast<u64>(ctx.time * 13.0)));
    const dvec3 start = tr.position + dvec3(0, (m.mode == Motion::Mode::Air ? 0.0 : 0.6) * toV, 0);
    for (int i = 0; i < 12; ++i) {
        // Near the last spot first (it works a field), always within the home range.
        const double ang = hr.uniform() * 2 * PI, r = hr.range(10.0f, i < 6 ? 30.0f : std::max(14.0f, sp.homeRadius)) * toV;
        const dvec3 base = (i < 6 ? tr.position : c.home) + dvec3(std::cos(ang) * r, 0, std::sin(ang) * r);
        if (glm::length(flat(base - c.home)) * voxelSize_ > sp.homeRadius) continue;
        const auto cl = ctx.generator->climateAt(base.x, base.z);
        if (cl.water > cl.height + 0.1f * static_cast<float>(toV)) continue;
        const double g = groundAt(base);
        const float h = hr.range(a.hover.x, a.hover.y);
        const dvec3 spot(base.x, g + h * toV, base.z);
        bool open = true;
        if (loaded(ctx, base))
            for (double y = 1.0; y < h + 2.0 && open; y += 1.0) open = !ctx.materials->isSolid(ctx.world->voxel(floorToVoxel(dvec3(base.x, g + y * toV, base.z))));
        if (!open || !pathClear(ctx, start, spot)) continue;
        m.circle = dvec3(base.x, g, base.z);
        m.circleAlt = h;
        m.circleAngle = hr.uniform() * 2 * static_cast<float>(PI);
        m.hoverLeft = -1.0f; // hover on arrival
        m.mode = Motion::Mode::Air;
        m.landing = Motion::Mode::Air;
        beginSegment(m, tr.position, spot, static_cast<float>(glm::length(spot - tr.position) * voxelSize_ / (sp.speed(Gait::Fly) * 0.7f) + 0.5), 0.0f);
        playSound(reg, e, "flap");
        return;
    }
    // Under or in a crown: straight up through the leaves until 2 m above the last solid voxel (like the stork, D-C36).
    double top = -1.0;
    for (double y = 0.5; y < 35.0; y += 0.5)
        if (ctx.materials->isSolid(ctx.world->voxel(floorToVoxel(tr.position + dvec3(0, y * toV, 0))))) top = y;
    const dvec3 above = tr.position + dvec3(0, (top < 0 ? 4.0 : top + 2.0) * toV, 0);
    m.mode = Motion::Mode::Air;
    m.landing = Motion::Mode::Air;
    m.hoverLeft = 0.0f;
    beginSegment(m, tr.position, above, static_cast<float>(glm::length(above - tr.position) * voxelSize_ / 3.0 + 0.5), 0.0f);
    b.pauseIn = 0.3f;
}

// ---------------------------------------------------------------------------------------------------------------
// Water birds (ducks): afloat most of the time, waddling on the bank, noisy take-off to other open water.
// ---------------------------------------------------------------------------------------------------------------

// One frame of paddling towards a point (surface height `surf` below the animal); false if the water ends there.
bool CreatureSystem::swimStep(const CreatureContext& ctx, const SpeciesDef& sp, const Creature& c, Transform& tr, double surf, dvec3 goal, float speed) const {
    const double toV = 1.0 / voxelSize_;
    const float scale = sp.ageScale(c.age), dt = ctx.dt;
    const dvec3 d = flat(goal - tr.position);
    if (flatLen(d) * voxelSize_ < 0.15) return true;
    tr.yaw = turnTowards(tr.yaw, yawOf(d), sp.turnRate() * 0.5f * dt);
    const dvec3 f = forwardOf(tr.yaw);
    double s2, d2;
    if (!waterColumn(ctx, tr.position + dvec3(0, sp.draft * scale * toV, 0) + f * (0.25 * scale * toV), s2, d2) || d2 < sp.swimDepth * scale * 0.5 || std::abs(s2 - surf) > 2.0)
        return false;
    // Turning on the spot first when the goal is behind.
    const float ahead = std::clamp(std::cos(wrapAngle(yawOf(d) - tr.yaw)) * 1.3f, 0.1f, 1.0f);
    tr.position += f * static_cast<double>(speed * ahead * dt) * toV;
    return true;
}

// One waddling step (a short flat segment); false if blocked.
bool CreatureSystem::waddleStep(const CreatureContext& ctx, const SpeciesDef& sp, const Creature& c, Transform& tr, Motion& m, dvec3 goal, float speed) {
    const double toV = 1.0 / voxelSize_;
    const float scale = sp.ageScale(c.age);
    const dvec3 d = flat(goal - tr.position);
    const double dist = flatLen(d) * voxelSize_;
    if (dist < 0.1) return true;
    for (const double turn : {0.0, 0.6, -0.6, 1.2, -1.2}) {
        const dvec3 dir = rotateY(d / flatLen(d), turn);
        dvec3 to = tr.position + dir * (std::min(dist, 0.12 + 0.1 * scale) * toV);
        double g;
        bool liquid = false;
        if (!groundBelow(ctx, to + dvec3(0, 0.55 * toV, 0), 1.6 * toV, g, &liquid)) continue;
        if (g - tr.position.y > 0.45 * toV) continue;
        to.y = liquid ? g - sp.draft * scale * toV : g;
        if (!liquid && ctx.materials->isSolid(ctx.world->voxel(floorToVoxel(dvec3(to.x, g + 0.5, to.z))))) continue;
        tr.yaw = yawOf(dir);
        const float len = static_cast<float>(glm::length(to - tr.position)) * voxelSize_;
        beginSegment(m, tr.position, to, len / std::max(speed, 0.05f), g > tr.position.y + 0.5 ? static_cast<float>(0.06 * toV) : 0.0f);
        return true;
    }
    return false;
}

// A swimming goal around `center`, shortened to what is open water on the straight way from `from` (at the surface).
bool CreatureSystem::pickSwimLeg(const CreatureContext& ctx, dvec3 center, dvec3 from, double radiusM, double minDepth, u64 seed, dvec3& target) const {
    if (!findOpenWater(ctx, center, radiusM / voxelSize_, minDepth, seed, dvec3(0), target)) return false;
    const dvec3 way = flat(target - from);
    const int n = std::max(2, static_cast<int>(flatLen(way) * voxelSize_ / 0.7));
    int reach = 0;
    for (double s2, d2; reach < n && waterColumn(ctx, from + way * (static_cast<double>(reach + 1) / n), s2, d2) && d2 >= minDepth;) ++reach;
    // Cut short by the bank: back out of its reeds if the way there was clearer.
    if (reach < n)
        for (int k = reach; k >= 2; --k)
            if (clearOfReeds(ctx, from + way * (static_cast<double>(k) / n))) {
                reach = k;
                break;
            }
    target = from + way * (static_cast<double>(reach) / n);
    return reach >= 2;
}

void CreatureSystem::actWaterBird(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    const float scale = sp.ageScale(c.age);
    const double draft = sp.draft * scale * toV, minDepth = sp.swimDepth * scale;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    // Flights over the sea, a plunge and swallowing afloat need no voxels (gannet, D-C51).
    if (!loaded(ctx, tr.position) && m.mode != Motion::Mode::Air && !sp.diet.plunges()) return;
    if (c.age == Age::Baby && sp.ageDef(Age::Baby).nest) { // chicks in the colony: sit, watch, beg (gannet)
        if (a.type == ActionType::Alert) tr.yaw = turnTowards(tr.yaw, yawOf(flat(per.threatPos - tr.position)), 1.5f * dt);
        return;
    }

    if (m.moving) {
        const bool flying = m.mode == Motion::Mode::Air;
        const dvec3 before = tr.position;
        if (stepSegment(m, tr, dt)) {
            if (flying) {
                m.mode = m.landing;
                b.hasTarget = false;
                if (m.landing == Motion::Mode::Water) {
                    playSound(reg, e, "splash");
                    m.water = dvec3(tr.position.x, tr.position.y + draft, tr.position.z);
                    m.hasWater = true;
                }
            }
        } else if (flying) {
            const dvec3 v = tr.position - before;
            if (flatLen(v) > 1e-6) tr.yaw = yawOf(v);
            an.bodyPitch = static_cast<float>(std::atan2(v.y, flatLen(v)));
        }
        return;
    }
    if (sp.diet.plunges() && seaBird(reg, ctx, e)) return;
    if (!loaded(ctx, tr.position)) return;
    // Follow the real surface (or notice that the water ended here).
    double surf = 0, depth = 0;
    const bool afloat = waterColumn(ctx, tr.position + dvec3(0, draft, 0), surf, depth) && depth >= minDepth * 0.5;
    if (afloat) {
        m.mode = Motion::Mode::Water;
        tr.position.y = surf - draft;
    } else m.mode = Motion::Mode::Ground;

    auto swim = [&](dvec3 goal, float speed) { return swimStep(ctx, sp, c, tr, surf, goal, speed); };
    auto waddle = [&](dvec3 goal, float speed) { return waddleStep(ctx, sp, c, tr, m, goal, speed); };
    auto moveTo = [&](dvec3 goal, float swimSpeed, float walkSpeed) { return afloat ? swim(goal, swimSpeed) : waddle(goal, walkSpeed); };

    const float paddle = sp.speed(Gait::Swim), walk = sp.speed(Gait::Walk);
    // Take-off to a point on open water (surface height); false if the way is blocked.
    auto flyToWater = [&](dvec3 to) {
        to.y -= draft;
        const dvec3 up = dvec3(0, 0.9 * toV, 0);
        if (!pathClear(ctx, tr.position + up, to + up)) return false;
        const double dist = glm::length(to - tr.position) * voxelSize_;
        m.mode = Motion::Mode::Air;
        m.landing = Motion::Mode::Water;
        tr.yaw = yawOf(to - tr.position);
        beginSegment(m, tr.position, to, static_cast<float>(dist / sp.speed(Gait::Fly) + 0.8), static_cast<float>(std::clamp(dist * 0.12, 0.5, 5.0) * toV));
        playSound(reg, e, "flap");
        return true;
    };
    if (b.pauseIn > 0) b.pauseIn -= dt;

    if (a.type == ActionType::Flee) {
        // Adults take off to other open water; young (and birds with nowhere to go) paddle away from the danger.
        const dvec3 away = flatLen(tr.position - per.threatPos) > 1e-3 ? glm::normalize(flat(tr.position - per.threatPos)) : forwardOf(tr.yaw);
        dvec3 to;
        if (!c.young && b.pauseIn <= 0) {
            b.pauseIn = 0.8f;
            if (findOpenWater(ctx, tr.position, a.distance * toV, minDepth, rng.next(), away, to) && flatLen(to - tr.position) * voxelSize_ > 6.0 &&
                flyToWater(to))
                return;
        }
        const dvec3 goal = !afloat && m.hasWater ? m.water : tr.position + away * 4.0 * toV;
        if (!moveTo(goal, paddle * 2.2f, sp.speed(Gait::Run))) tr.yaw = wrapAngle(tr.yaw + (((c.seed >> 4) & 1) ? 2.5f : -2.5f) * dt); // along the bank
        return;
    }
    if (a.type == ActionType::Follow && b.leader != entt::null && reg.valid(b.leader)) {
        // Ducklings in a loose line behind the mother.
        const auto& lt = reg.get<Transform>(b.leader);
        const double back = 0.35 + 0.22 * static_cast<double>(c.seed % 5);
        const dvec3 goal = lt.position - forwardOf(lt.yaw) * back * toV + rotateY(dvec3(0.12 * toV, 0, 0), hashToFloat(c.seed) * 6.28);
        const double dist = flatLen(goal - tr.position) * voxelSize_;
        if (dist > 0.12) moveTo(goal, paddle * static_cast<float>(std::clamp(dist, 0.6, 2.2)), walk * static_cast<float>(std::clamp(dist, 0.8, 2.5)));
        return;
    }
    if (a.type == ActionType::Alert) {
        const dvec3 to = flat(per.threatPos - tr.position);
        if (flatLen(to) > 1e-3) tr.yaw = turnTowards(tr.yaw, yawOf(to), 1.2f * dt);
        return;
    }
    if (a.water != afloat) {
        // To the element of the action: into the water, or out onto the bank (home) to preen and rest.
        if (a.water && !m.hasWater) return;
        const dvec3 goal = a.water ? m.water : c.home;
        // Far from the water adults fly; on foot over the bank, around what blocks the way.
        if (!afloat && !c.young && b.pauseIn <= 0 && flatLen(goal - tr.position) * voxelSize_ > 3.0) {
            if (flyToWater(goal)) return;
            b.pauseIn = 2.0f;
        }
        if (moveTo(goal, paddle, walk) || (afloat && waddle(goal, walk))) return;
        waddle(tr.position + rotateY(flat(goal - tr.position), rng.range(-2.6f, 2.6f)), walk);
        return;
    }
    if (a.type != ActionType::Wander && a.type != ActionType::Forage) return; // resting, preening, calling
    // Cruising and dabbling (afloat) or grazing on the bank: short legs with pauses; dabbling prefers shallow water.
    if (b.pauseIn > 0) return;
    if (!b.hasTarget) {
        const dvec3 center = afloat ? (m.hasWater ? m.water : tr.position) : c.home;
        if (afloat) {
            b.hasTarget = pickSwimLeg(ctx, flatLen(center - tr.position) * voxelSize_ > sp.homeRadius ? center : tr.position, tr.position + dvec3(0, draft, 0), a.radius, minDepth, rng.next(), b.target);
            b.target.y = tr.position.y;
        } else {
            b.target = center + rotateY(dvec3(rng.range(0.3f, a.radius) * toV, 0, 0), rng.uniform() * 2 * PI);
            b.hasTarget = true;
        }
        if (!b.hasTarget) {
            // Boxed in (a puddle, a narrow bay): adults move over to open water nearby.
            dvec3 to;
            b.pauseIn = 0.5f;
            if (afloat && !c.young && rng.chance(0.2f) && findOpenWater(ctx, tr.position, 40.0 * toV, minDepth, rng.next(), dvec3(0), to) &&
                flatLen(to - tr.position) * voxelSize_ > 3.0)
                flyToWater(to);
            return;
        }
    }
    const bool dabbling = a.type == ActionType::Forage;
    if (flatLen(b.target - tr.position) * voxelSize_ < 0.25 || !moveTo(b.target, paddle * (dabbling ? 0.6f : 1.0f), walk)) {
        b.hasTarget = false;
        b.pauseIn = dabbling ? rng.range(3.0f, 8.0f) : rng.range(0.5f, 3.0f);
    }
}

// Gannet (D-C51): cruises 10-35 m over the open sea, climbs above a school it sees, folds its wings and plunges
// head first; a few seconds under water (a fish with `diet.plungeCatch`), up again, swallowing afloat. Other actions
// started in the air glide down onto the sea (or back to the colony on the cliff). True if it took this frame.
bool CreatureSystem::seaBird(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    const double draft = sp.draft * sp.ageScale(c.age) * toV;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0) + 77));
    const entt::entity prey = per.prey;
    const bool preyOk = prey != entt::null && reg.valid(prey) && !reg.get<Creature>(prey).caught && reg.all_of<School>(prey);
    auto seaLevel = [&](dvec3 p) {
        const auto cl = ctx.generator->climateAt(p.x, p.z, false);
        return cl.waterKind == 0 && cl.water > cl.height + 2.0 * toV ? static_cast<double>(cl.water) : -1e30;
    };
    auto fly = [&](dvec3 to, Motion::Mode landing, float speed) {
        m.mode = Motion::Mode::Air;
        m.landing = landing;
        tr.yaw = yawOf(to - tr.position);
        const double dist = glm::length(to - tr.position) * voxelSize_;
        beginSegment(m, tr.position, to, static_cast<float>(dist / speed + 0.6), 0.0f);
    };

    if (m.plunge == 2) { // the dive ended at the school: under water now
        m.plunge = 3;
        m.mode = Motion::Mode::Water;
        m.plungeLeft = rng.range(2.0f, 5.0f);
        ++plunges_;
        if (preyOk && rng.chance(sp.diet.plungeCatch)) {
            catchPrey(reg, e, prey, &tr.position);
            ++plungeCatches_;
        }
        return true;
    }
    if (m.plunge == 3) { // swimming on with the wings, then up
        an.bodyPitch = -0.5f;
        tr.position += forwardOf(tr.yaw) * static_cast<double>(0.8f * dt) * toV;
        if ((m.plungeLeft -= dt) > 0) return true;
        const double sea = seaLevel(tr.position);
        const double top = sea > -1e29 ? sea : tr.position.y + 2.0 * toV;
        m.plunge = 4;
        m.mode = Motion::Mode::Water;
        beginSegment(m, tr.position, dvec3(tr.position.x, top - draft, tr.position.z), static_cast<float>(std::max(0.6, (top - tr.position.y) * voxelSize_ / 3.0)), 0.0f);
        return true;
    }
    if (m.plunge == 4) { // surfaced
        m.plunge = 0;
        m.water = tr.position + dvec3(0, draft, 0);
        m.hasWater = true;
        playSound(reg, e, "splash");
    }
    if (m.plunge == 1 && m.mode == Motion::Mode::Air) { // above the school: aim at the nearest fish and fold the wings
        m.plunge = 0;
        if (preyOk && b.eatIn <= 0 && a.type == ActionType::Hunt) {
            const auto& s = reg.get<School>(prey);
            const dvec3* fish = nullptr;
            for (const SchoolFish& f : s.fish)
                if (!fish || flatLen(f.pos - tr.position) < flatLen(*fish - tr.position)) fish = &f.pos;
            if (fish && flatLen(*fish - tr.position) * voxelSize_ < 14.0) {
                const double surface = s.surface;
                const double y = std::clamp(fish->y, surface - sp.diet.dive * toV, surface - 1.0 * toV);
                const dvec3 to(fish->x, y, fish->z);
                fly(to, Motion::Mode::Water, 22.0f); // about 80 km/h when it hits the water
                m.duration = static_cast<float>(std::max(0.4, glm::length(to - tr.position) * voxelSize_ / 22.0));
                m.plunge = 2;
                playSound(reg, e, "plunge");
                return true;
            }
        }
    }
    if (a.type == ActionType::Hunt) {
        if (b.actionTime < dt * 1.5f && m.plunge == 0) b.rushTime = 0; // a new hunt
        if (b.eatIn > 0) { // swallowing afloat
            b.eatIn -= dt;
            if (b.eatIn <= 0) b.actionTime = b.actionDuration;
            return m.mode == Motion::Mode::Water;
        }
        if (!preyOk || b.rushTime > 3.5f) { // gone, or too many tries
            b.huntPause = preyOk ? 25.0f : 8.0f;
            b.rushTime = 0;
            b.actionTime = b.actionDuration;
            return m.mode == Motion::Mode::Air;
        }
        // Up above the school, a little behind it, at the height it dives from.
        const auto& s = reg.get<School>(prey);
        const dvec3 sc = reg.get<Transform>(prey).position;
        const dvec3 back = flatLen(sc - tr.position) > 1e-3 ? glm::normalize(flat(sc - tr.position)) : forwardOf(tr.yaw);
        const dvec3 aim = dvec3(sc.x, s.surface + rng.range(sp.diet.plunge.x, sp.diet.plunge.y) * toV, sc.z) - back * (rng.range(1.0f, 3.0f) * toV);
        if (m.mode != Motion::Mode::Air && !pathClear(ctx, tr.position + dvec3(0, 0.9 * toV, 0), aim)) {
            b.pauseIn = 1.0f;
            b.rushTime += 1.0f;
            return false;
        }
        fly(aim, Motion::Mode::Air, sp.speed(Gait::Fly));
        m.plunge = 1;
        b.rushTime += 1.0f; // tries at this school
        playSound(reg, e, "flap");
        return true;
    }
    if (a.type == ActionType::Wander && a.seaFlight.y > 0) {
        if (b.pauseIn > 0 && m.mode != Motion::Mode::Air) return false;
        // The next leg: over open sea within the range, near the last one first (it works a stretch of water).
        for (int i = 0; i < 16; ++i) {
            const double ang = rng.uniform() * 2 * PI, r = rng.range(30.0f, i < 8 ? 150.0f : sp.homeRadius) * toV;
            const dvec3 base = (i < 8 ? tr.position : c.home) + dvec3(std::cos(ang) * r, 0, std::sin(ang) * r);
            if (flatLen(base - c.home) * voxelSize_ > sp.homeRadius) continue;
            const double sea = seaLevel(base);
            if (sea < -1e29) continue;
            const dvec3 to(base.x, sea + rng.range(a.seaFlight.x, a.seaFlight.y) * toV, base.z);
            if (m.mode != Motion::Mode::Air && !pathClear(ctx, tr.position + dvec3(0, 0.9 * toV, 0), to)) continue;
            fly(to, Motion::Mode::Air, sp.speed(Gait::Fly) * 0.8f);
            ++seaFlights_;
            if (rng.chance(0.3f)) playSound(reg, e, "call");
            return true;
        }
        if (m.mode != Motion::Mode::Air) {
            b.pauseIn = 2.0f;
            return false;
        }
    }
    if (m.mode == Motion::Mode::Air && !m.moving) {
        // Any other action started in the air: down onto the sea ahead, or home to the colony to rest on land.
        const double sea = seaLevel(tr.position + forwardOf(tr.yaw) * 20.0 * toV);
        if ((a.water || a.type != ActionType::Rest || c.young) && sea > -1e29) {
            const dvec3 to = tr.position + forwardOf(tr.yaw) * 20.0 * toV;
            fly(dvec3(to.x, sea - draft, to.z), Motion::Mode::Water, sp.speed(Gait::Fly) * 0.7f);
        } else {
            double g = c.home.y;
            if (loaded(ctx, c.home)) groundBelow(ctx, c.home + dvec3(0, 6.0 * toV, 0), 12.0 * toV, g);
            fly(dvec3(c.home.x, g, c.home.z), Motion::Mode::Ground, sp.speed(Gait::Fly) * 0.8f);
        }
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------------
// Wading birds (grey heron, D-C16): slow steps through the shallows, long motionless lurking, a stab with the beak;
// big slow flight to other banks, roost in trees at night. Chicks stay in the nest.
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::actWader(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt;
    const float scale = sp.ageScale(c.age);
    constexpr float STRIKE = 0.5f; // s from drawing back to standing again
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    const bool soarAction = a.soar && a.type == ActionType::Wander && a.gait == Gait::Fly; // stork on a thermal (D-C36)
    if (!soarAction || m.mode != Motion::Mode::Air) m.soaring = false;
    if (!loaded(ctx, tr.position) && !m.soaring && m.mode != Motion::Mode::Air) return; // high up over the loaded box: still flies

    if (c.age == Age::Baby) { // nestling: begs, watches, sleeps
        if (a.type == ActionType::Alert) tr.yaw = turnTowards(tr.yaw, yawOf(flat(per.threatPos - tr.position)), 1.5f * dt);
        return;
    }
    if (m.moving) {
        const bool flying = m.mode == Motion::Mode::Air;
        const dvec3 before = tr.position;
        if (stepSegment(m, tr, dt)) {
            if (flying) {
                m.mode = m.landing;
                double g, depth;
                if (m.mode == Motion::Mode::Ground && wadeSpot(ctx, tr.position, 1.0 * toV, 1.0 * toV, g, depth) && depth > 0.02) playSound(reg, e, "splash");
            }
        } else if (flying) {
            const dvec3 v = tr.position - before;
            if (flatLen(v) > 1e-6) tr.yaw = yawOf(v);
            an.bodyPitch = static_cast<float>(std::atan2(v.y, flatLen(v)));
        }
        return;
    }
    if (m.strike > 0) {
        // The beak reaches the prey a third into the stab.
        const bool before = m.strike > STRIKE * 0.67f;
        m.strike = std::max(0.0f, m.strike - dt);
        if (before && m.strike <= STRIKE * 0.67f) {
            double g, depth;
            if (wadeSpot(ctx, tr.position + forwardOf(tr.yaw) * 0.6 * toV, 1.0 * toV, 1.5 * toV, g, depth) && depth > 0.02) playSound(reg, e, "splash");
            const entt::entity prey = per.prey;
            const entt::entity fish = a.type == ActionType::Hunt ? entt::null : fishInReach(reg, tr.position + forwardOf(tr.yaw) * 0.3 * toV, sp.diet.catchDistance * 1.2);
            if (a.type == ActionType::Hunt && prey != entt::null && reg.valid(prey) && !reg.get<Creature>(prey).caught &&
                glm::length(preyPoint(reg, prey, tr.position) - tr.position) * voxelSize_ < sp.diet.catchDistance * 1.2 && rng.chance(0.6f))
                catchPrey(reg, e, prey);
            else if (a.type == ActionType::Hunt) b.huntPause = 12.0f; // missed, the pond is warned
            else if (fish != entt::null && rng.chance(0.6f)) catchPrey(reg, e, fish); // a fish that swam by while it lurked (D-C25)
        }
        if (m.strike <= 0 && a.type == ActionType::Hunt && b.eatIn <= 0) b.actionTime = b.actionDuration;
        return;
    }
    if (b.pauseIn > 0) b.pauseIn -= dt;

    // Tall bird: the free-path test runs 2.2 m above the ground spots, over grass and reeds.
    auto flyTo = [&](dvec3 to, Motion::Mode landing) {
        const double startUp = m.mode == Motion::Mode::Ground ? 2.2 : 0.4, endUp = landing == Motion::Mode::Ground ? 2.2 : 0.4;
        const dvec3 from = tr.position + dvec3(0, startUp * toV, 0), goal = to + dvec3(0, endUp * toV, 0);
        const dvec3 over = glm::mix(from, goal, 0.5) + dvec3(0, std::clamp(glm::length(goal - from) * 0.15, 1.0 * toV, 7.0 * toV), 0);
        if (!pathClear(ctx, from, goal) && !(pathClear(ctx, from, over) && pathClear(ctx, over, goal))) return false;
        const double dist = glm::length(to - tr.position) * voxelSize_;
        m.mode = Motion::Mode::Air;
        m.landing = landing;
        tr.yaw = yawOf(to - tr.position);
        beginSegment(m, tr.position, to, static_cast<float>(dist / sp.speed(Gait::Fly) + 1.0), static_cast<float>(std::clamp(dist * 0.15, 1.0, 7.0) * toV));
        playSound(reg, e, "flap");
        return true;
    };
    // One long step (a short flat segment) through water up to the wading depth; false if blocked.
    auto stride = [&](dvec3 goal, float speed) {
        const dvec3 d = flat(goal - tr.position);
        const double dist = flatLen(d) * voxelSize_;
        if (dist < 0.05) return true;
        for (const double turn : {0.0, 0.5, -0.5, 1.1, -1.1}) {
            const dvec3 dir = rotateY(d / flatLen(d), turn);
            dvec3 to = tr.position + dir * (std::min(dist, 0.3 * scale) * toV);
            double g, depth;
            if (!wadeSpot(ctx, dvec3(to.x, tr.position.y, to.z), 0.5 * toV, 0.6 * toV, g, depth) || depth > sp.wadeDepth.y * 1.2) continue;
            bool blocked = false;
            for (const double h : {0.5, 5.0, 9.0}) blocked |= ctx.materials->isSolid(ctx.world->voxel(floorToVoxel(dvec3(to.x, g + h, to.z))));
            if (blocked) continue;
            to.y = g;
            const float want = yawOf(dir);
            if (std::abs(wrapAngle(want - tr.yaw)) > 0.5f) { // turn on the spot first
                tr.yaw = turnTowards(tr.yaw, want, sp.turnRate() * dt);
                return true;
            }
            tr.yaw = want;
            beginSegment(m, tr.position, to, static_cast<float>(glm::length(to - tr.position)) * voxelSize_ / std::max(speed, 0.05f), 0.0f);
            return true;
        }
        return false;
    };
    const float walk = sp.speed(Gait::Walk);
    dvec3 to;
    if (soarAction) {
        soar(reg, ctx, e);
        return;
    }

    if (a.type == ActionType::Flee) {
        if (b.hasTarget || b.pauseIn > 0) return; // already flown for this action
        const dvec3 away = flatLen(tr.position - per.threatPos) > 1e-3 ? glm::normalize(flat(tr.position - per.threatPos)) : forwardOf(tr.yaw);
        b.hasTarget = (findShallow(ctx, sp, tr.position, a.distance * toV, rng.next(), away, to) && glm::length(to - per.threatPos) * voxelSize_ > a.distance * 0.4 &&
                       flyTo(to, Motion::Mode::Ground)) ||
                      (findPerch(ctx, tr.position + away * (a.distance * 0.5 * toV), a.distance * 0.5 * toV, rng.next(), away, to, sp.perchHeight) &&
                       flyTo(to, Motion::Mode::Perch));
        if (b.hasTarget) return;
        b.pauseIn = 0.5f;
        if (m.mode == Motion::Mode::Ground) stride(tr.position + away * 2.0 * toV, sp.speed(Gait::Run));
        return;
    }
    // Each bird of the pair has its own place on the nest.
    const dvec3 onNest = m.nest + rotateY(dvec3(0.22 * toV, 0, 0), (c.seed % 2 ? 0.0 : PI) + static_cast<double>(c.group % 7));
    // The nest sits on top of a crown or roof: straight in if the way is free, else first to a point above it and
    // down from there.
    auto toNest = [&] {
        if (flyTo(onNest, Motion::Mode::Perch)) return true;
        const dvec3 above = onNest + dvec3(0, 6.0 * toV, 0);
        if (glm::length(tr.position - above) * voxelSize_ > 1.0 && flyTo(above, Motion::Mode::Air)) return true;
        // Crowns in between: straight up over them first.
        const dvec3 up(tr.position.x, above.y, tr.position.z);
        return (above.y - tr.position.y) * voxelSize_ > 2.0 && flyTo(up, Motion::Mode::Air);
    };
    if (m.mode == Motion::Mode::Air) { // out of the thermal: down to the nest, a roost or the meadow
        if (b.pauseIn > 0) return;
        const bool ok = (a.nest && m.hasNest && toNest()) ||
                        (a.perch && findPerch(ctx, tr.position, 40.0 * toV, rng.next(), dvec3(0), to, sp.perchHeight) && flyTo(to, Motion::Mode::Perch)) ||
                        (findShallow(ctx, sp, c.home, sp.homeRadius * toV, rng.next(), dvec3(0), to) && flyTo(to, Motion::Mode::Ground));
        if (!ok) b.pauseIn = 1.0f;
        return;
    }
    if (a.type == ActionType::Alert) {
        tr.yaw = turnTowards(tr.yaw, yawOf(flat(per.threatPos - tr.position)), 1.0f * dt);
        return;
    }
    if (a.nest && m.hasNest) { // clattering, roosting: on the nest
        if (m.mode == Motion::Mode::Perch && glm::length(tr.position - onNest) * voxelSize_ < 0.5) {
            if (!b.hasTarget) ++nestVisits_; // counted once per action
            b.hasTarget = true;
            return;
        }
        if (b.pauseIn > 0) return;
        if (toNest()) return;
        // Under a crown: walk out to open sky first (the nearest spot with nothing overhead).
        if (m.mode == Motion::Mode::Ground)
            for (const double r : {3.0, 6.0, 10.0})
                for (int k = 0; k < 8; ++k) {
                    const dvec3 q = tr.position + rotateY(dvec3(r * toV, 0, 0), k * PI / 4 + static_cast<double>(c.seed % 8));
                    if (ctx.world->raycast(q + dvec3(0, 2.2 * toV, 0), dvec3(0, 1, 0), 30.0 * toV)) continue;
                    if (stride(q, walk)) return;
                }
        b.pauseIn = 3.0f;
        return;
    }
    if (a.perch) { // roosting tree
        if (m.mode == Motion::Mode::Perch || b.pauseIn > 0) return;
        if (!(findPerch(ctx, tr.position, 28.0 * toV, rng.next(), dvec3(0), to, sp.perchHeight) && flyTo(to, Motion::Mode::Perch))) b.pauseIn = 4.0f; // sleeps standing meanwhile
        return;
    }
    if (m.mode == Motion::Mode::Perch) {
        if (a.type != ActionType::Forage && a.type != ActionType::Wander && a.type != ActionType::Hunt) return;
        if (b.pauseIn > 0) return;
        if (!(findShallow(ctx, sp, c.home, sp.homeRadius * toV, rng.next(), dvec3(0), to) && flyTo(to, Motion::Mode::Ground))) b.pauseIn = 1.5f;
        return;
    }
    if (a.type == ActionType::Hunt) {
        // Creep up a step at a time, freeze in between, stab when in reach; standing and waiting is half of it.
        if (b.eatIn > 0) {
            b.eatIn -= dt;
            if (b.eatIn <= 0) b.actionTime = b.actionDuration;
            return;
        }
        const entt::entity prey = per.prey;
        if (prey == entt::null || !reg.valid(prey) || reg.get<Creature>(prey).caught) {
            b.huntPause = 6.0f;
            b.actionTime = b.actionDuration;
            return;
        }
        const dvec3 d = preyPoint(reg, prey, tr.position) - tr.position;
        tr.yaw = turnTowards(tr.yaw, yawOf(flat(d)), 2.0f * dt);
        if (glm::length(d) * voxelSize_ < sp.diet.catchDistance) {
            if (std::abs(wrapAngle(yawOf(flat(d)) - tr.yaw)) < 0.3f) m.strike = STRIKE;
            return;
        }
        if (b.pauseIn > 0) return;
        // Fish come and go: close to a school it stands still and waits for one to pass in reach (D-C25).
        if (reg.all_of<School>(prey) && glm::length(d) * voxelSize_ < 2.5) return;
        if (!stride(tr.position + d, walk * sp.diet.stalk)) {
            b.huntPause = 15.0f; // out of reach (deep water, reeds)
            b.actionTime = b.actionDuration;
        } else b.pauseIn = rng.chance(0.4f) ? rng.range(0.6f, 2.0f) : 0.0f;
        return;
    }
    if (a.type == ActionType::Wander && a.gait == Gait::Fly) { // on to another stretch of bank
        if (b.hasTarget || b.pauseIn > 0) return;
        b.pauseIn = 2.0f;
        b.hasTarget = findShallow(ctx, sp, tr.position, 45.0 * toV, rng.next(), dvec3(0), to) && flatLen(to - tr.position) * voxelSize_ > 12.0 && flyTo(to, Motion::Mode::Ground);
        return;
    }
    if (a.type != ActionType::Wander && a.type != ActionType::Forage) return; // standing, preening, sleeping
    // Fishing: a few steps to a new spot in the shallows, then lurk; a stab when a fish passes in reach (D-C25),
    // now and then one at small fry.
    if (a.type == ActionType::Forage && b.eatIn <= 0 && b.pauseIn > 0) {
        const dvec3 beak = tr.position + forwardOf(tr.yaw) * 0.3 * toV;
        if (const entt::entity fish = fishInReach(reg, beak, sp.diet.catchDistance * 1.5); fish != entt::null) {
            tr.yaw = turnTowards(tr.yaw, yawOf(flat(preyPoint(reg, fish, beak) - tr.position)), 3.0f * dt);
            if (std::abs(wrapAngle(yawOf(flat(preyPoint(reg, fish, beak) - tr.position)) - tr.yaw)) < 0.3f) m.strike = STRIKE;
            return;
        }
    }
    if (b.eatIn > 0) {
        b.eatIn -= dt;
        return;
    }
    if (b.pauseIn > 0) return;
    if (!b.hasTarget) {
        if (a.type == ActionType::Forage && b.actionTime > 5.0f && rng.chance(0.4f)) m.strike = STRIKE;
        dvec3 center = flatLen(c.home - tr.position) * voxelSize_ > sp.homeRadius ? c.home : tr.position;
        float radius = a.radius;
        // Where fish feed in the shallows (D-C25): wade over there.
        double nearest = 30.0;
        for (const Neighbor& n : neighbors_)
            if (cfg_.species[n.species].locomotor == Locomotor::Fish && flatLen(n.pos - tr.position) * voxelSize_ < nearest) {
                const auto* s = reg.try_get<School>(n.e);
                if (!s || s->depth > 0.6f) continue;
                nearest = flatLen(n.pos - tr.position) * voxelSize_;
                center = n.pos;
                radius = 3.0f;
            }
        b.hasTarget = findShallow(ctx, sp, center, radius * toV, rng.next(), dvec3(0), b.target);
        if (!b.hasTarget) b.pauseIn = 2.0f;
        // Far from the water (or across a deep arm): fly there.
        else if (flatLen(b.target - tr.position) * voxelSize_ > 8.0 && flyTo(b.target, Motion::Mode::Ground)) b.hasTarget = false;
        return;
    }
    if (flatLen(b.target - tr.position) * voxelSize_ < 0.2 || !stride(b.target, walk)) {
        b.hasTarget = false;
        b.pauseIn = rng.range(6.0f, 20.0f);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Swimmers (beaver, D-C17): cruise at the surface, waddle ashore to gnaw at trunks, sleep in the lodge (entered under
// water). In danger they slap the water with the tail, dive and surface at a distance or stay in the lodge.
// ---------------------------------------------------------------------------------------------------------------

// A bank to slide down: `top` on dry ground 0.4-3 m above the water, falling all the way to `end` in open water.
bool CreatureSystem::findSlide(const CreatureContext& ctx, dvec3 water, u64 seed, dvec3& top, dvec3& end) const {
    const double toV = 1.0 / voxelSize_;
    Rng rng(seed ^ 0x511DE);
    for (int i = 0; i < 40; ++i) {
        const dvec3 q = water + rotateY(dvec3(rng.range(2.5f, 10.0f) * toV, 0, 0), rng.uniform() * 2 * PI);
        double g;
        bool liquid = false;
        if (!loaded(ctx, q) || !groundBelow(ctx, dvec3(q.x, water.y + 3.0 * toV, q.z), 3.0 * toV, g, &liquid) || liquid || g < water.y + 0.4 * toV) continue;
        const dvec3 dir = glm::normalize(flat(water - q));
        double last = g;
        const int steps = static_cast<int>(flatLen(water - q) * voxelSize_ / 0.3);
        for (int k = 1; k <= steps; ++k) {
            const dvec3 p = q + dir * (k * 0.3 * toV);
            if (!groundBelow(ctx, dvec3(p.x, last + 0.5 * toV, p.z), 2.0 * toV, g, &liquid) || g > last + 0.1 * toV) break;
            if (liquid) { // reached the water without a rise or a cliff in between
                top = dvec3(q.x, 0, q.z);
                end = p + dir * 1.2 * toV;
                return k >= 4;
            }
            last = g;
        }
    }
    return false;
}

void CreatureSystem::actSwimmer(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    const ActionDef& a = sp.actions[b.action];
    const double toV = 1.0 / voxelSize_;
    const float dt = ctx.dt, scale = sp.ageScale(c.age);
    const double draft = sp.draft * scale * toV, minDepth = sp.swimDepth * scale;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    if (!loaded(ctx, tr.position)) return;
    const Home* home = reg.try_get<Home>(e);
    const bool hasHome = home && home->found;
    const bool toHome = a.home && hasHome;
    const bool lodgeHome = hasHome && sp.home.type == "lodge"; // entered from under water; others (holt) from the bank
    m.hasTree = false; // set again below while it gnaws

    if (m.inHome) {
        // In the lodge: alarmed or resting it stays, anything else brings it out through the water.
        if (toHome || a.type == ActionType::Alert || a.type == ActionType::Flee || a.type == ActionType::Rest) return;
        m.inHome = false;
        m.mode = lodgeHome ? Motion::Mode::Water : Motion::Mode::Ground;
        tr.position = lodgeHome ? home->water - dvec3(0, draft, 0) : home->entrance;
        b.pauseIn = rng.range(1.0f, 3.0f);
        return;
    }
    if (m.moving) {
        const bool wasDry = m.mode == Motion::Mode::Ground;
        double surf, depth;
        if (stepSegment(m, tr, dt) && wasDry && waterColumn(ctx, tr.position + dvec3(0, draft, 0), surf, depth) && depth >= minDepth * 0.5) playSound(reg, e, "splash");
        return;
    }
    double surf = 0, depth = 0;
    const bool afloat = waterColumn(ctx, tr.position + dvec3(0, draft + m.diveDepth * toV, 0), surf, depth) && depth >= minDepth * 0.5;
    if (m.strike > 0) { // tail slap, then under
        m.strike = std::max(0.0f, m.strike - dt);
        if (m.strike <= 0 && afloat) {
            m.mode = Motion::Mode::Hidden;
            b.rushTime = b.stuckTime = 0;
        }
        return;
    }
    const float paddle = sp.speed(Gait::Swim), walk = sp.speed(Gait::Walk);
    // A hunter of the open water (orca, shark) about: seals make for land instead of diving (D-C52).
    // Once seen it is remembered for a while: the hunter may dive out of sight, the seal stays wary.
    if (per.threatSpecies >= 0 && cfg_.species[per.threatSpecies].locomotor == Locomotor::Fish && per.threat > 0.2f) m.seaFear = 30.0f;
    else m.seaFear = std::max(0.0f, m.seaFear - dt);
    const bool seaThreat = m.seaFear > 0 && (a.type == ActionType::Flee || a.type == ActionType::Alert);
    if (seaThreat && b.actionTime < dt * 1.5f) b.hasTarget = false; // a goal of the last action may lie in the water
    if (m.mode == Motion::Mode::Hidden && seaThreat && afloat) { // up and away to the shore
        m.mode = Motion::Mode::Water;
        b.hasTarget = false;
    }
    if (m.mode == Motion::Mode::Hidden) {
        // Under water: to the lodge if it is close, else away from the danger; up again for air.
        b.rushTime += dt;
        const bool fishing = a.dive && a.type == ActionType::Forage;
        const bool lodge = lodgeHome && !fishing && b.stuckTime < 2.5f && flatLen(home->water - tr.position) * voxelSize_ < 25.0; // not if the way is blocked
        if (lodge && flatLen(home->water - tr.position) * voxelSize_ < std::max(0.5f, sp.home.hideDistance)) {
            m.inHome = true;
            ++homeStats_.entered;
            return;
        }
        const dvec3 away = flatLen(tr.position - per.threatPos) > 1e-3 ? glm::normalize(flat(tr.position - per.threatPos)) : forwardOf(tr.yaw);
        // Fleeing: open water away from the danger, a new goal whenever the bank is in the way.
        const dvec3 from = tr.position + dvec3(0, draft, 0);
        auto escape = [&] {
            b.hasTarget = afloat && (pickSwimLeg(ctx, tr.position + away * 7.0 * toV, from, 7.0, minDepth, rng.next(), b.target) ||
                                     pickSwimLeg(ctx, tr.position, from, 10.0, minDepth, rng.next(), b.target));
        };
        if (!lodge && !fishing && (!b.hasTarget || flatLen(b.target - tr.position) * voxelSize_ < 0.5)) escape();
        const dvec3 goal = lodge ? home->water : fishing ? tr.position + forwardOf(tr.yaw + std::sin(static_cast<float>(ctx.time) * 1.7f + static_cast<float>(c.seed % 7))) * 3.0 * toV
                                                         : b.hasTarget ? b.target : tr.position + away * 5.0 * toV;
        const bool swam = afloat && swimStep(ctx, sp, c, tr, surf, goal, paddle * (fishing ? 1.5f : 2.4f));
        if (!swam) {
            b.stuckTime += dt;
            if (fishing) tr.yaw = wrapAngle(tr.yaw + (((c.seed >> 4) & 1) ? 2.5f : -2.5f) * dt); // along the bank
            else if (!lodge) escape();
        }
        if (afloat) tr.position.y = surf - draft;
        if (fishing && afloat && b.rushTime > m.hopIn) { // up again, often with a fish
            m.mode = Motion::Mode::Water;
            playSound(reg, e, "splash");
            // A fish out of a school close by (D-C25); without one now and then something small (crayfish, a loach).
            entt::entity school = entt::null;
            double best = 4.0;
            for (const Neighbor& n : neighbors_) {
                if (cfg_.species[n.species].locomotor != Locomotor::Fish) continue;
                const double d = flatLen(n.pos - tr.position) * voxelSize_;
                if (d < best) {
                    best = d;
                    school = n.e;
                }
            }
            if (school != entt::null && reg.valid(school) && rng.chance(0.6f) && takeFish(reg, school, tr.position)) {
                m.chew = rng.range(7.0f, 14.0f);
                reg.get<Needs>(e).hunger = std::max(0.0f, reg.get<Needs>(e).hunger - sp.diet.satiety);
            } else if (school == entt::null && rng.chance(0.12f)) m.chew = rng.range(4.0f, 8.0f);
            b.pauseIn = m.chew + rng.range(1.0f, 4.0f);
            return;
        }
        if (!afloat || b.rushTime > 14.0f || (a.type != ActionType::Flee && !fishing && b.rushTime > 4.0f)) {
            m.mode = afloat ? Motion::Mode::Water : Motion::Mode::Ground;
            b.hasTarget = false;
        }
        return;
    }
    if (a.type == ActionType::Flee || a.type == ActionType::Alert) m.chew = 0; // drops the fish
    if (afloat) {
        m.mode = Motion::Mode::Water;
        const bool upright = m.chew > 0 || (a.type == ActionType::Hunt && b.eatIn > 0); // eating: treading water up to the chest
        tr.position.y = surf - draft * (upright ? 2.1 : 1.0);
    } else m.mode = Motion::Mode::Ground;
    // Under water after a school (D-C54): the seal is drawn below the surface, head down going down, head up coming up.
    auto& an = reg.get<CreatureAnim>(e).state;
    auto setDepth = [&](double wantM) {
        const double before = m.diveDepth;
        m.diveDepth = static_cast<float>(before + std::clamp(wantM - before, -1.6 * dt, 1.2 * dt));
        if (afloat) tr.position.y = surf - draft - m.diveDepth * toV;
        const double rate = (m.diveDepth - before) / std::max(dt, 1e-4f);
        an.bodyPitch = static_cast<float>(std::clamp(-rate * 0.8, -0.9, 0.9));
        m.diveTime = m.diveDepth > 0.3f ? m.diveTime + dt : 0.0f;
    };
    const bool schoolHunt = afloat && a.type == ActionType::Hunt && b.eatIn <= 0 && sp.diet.dive > 1.0f && per.prey != entt::null && reg.valid(per.prey) &&
                            reg.all_of<School>(per.prey) && !reg.get<Creature>(per.prey).caught && b.rushTime <= sp.diet.rushTime;
    if (!afloat) m.diveDepth = 0;
    else if (m.diveDepth > 0 && !schoolHunt) setDepth(0.0); // up again (with the catch, or another action)
    if (b.pauseIn > 0) b.pauseIn -= dt;
    auto moveTo = [&](dvec3 goal, float swimSpeed, float walkSpeed) {
        if (afloat) return swimStep(ctx, sp, c, tr, surf, goal, swimSpeed) || waddleStep(ctx, sp, c, tr, m, goal, walkSpeed);
        return waddleStep(ctx, sp, c, tr, m, goal, walkSpeed) ||
               waddleStep(ctx, sp, c, tr, m, tr.position + rotateY(flat(goal - tr.position), rng.range(-2.6f, 2.6f)), walkSpeed);
    };

    if (m.seaFear > 0 && !seaThreat && !afloat && m.mode == Motion::Mode::Ground && a.type != ActionType::Rest && a.type != ActionType::Idle &&
        a.type != ActionType::Call && a.type != ActionType::Follow)
        return; // ashore while the hunter may still be about: it stays out of the water
    if (seaThreat) { // a hunter of the open water (orca, shark): out onto land instead of diving (D-C52)
        const dvec3 away = flatLen(tr.position - per.threatPos) > 1e-3 ? glm::normalize(flat(tr.position - per.threatPos)) : forwardOf(tr.yaw);
        if (afloat || !b.hasTarget) {
            // Dry ground to haul out on: the haul-out place (home) if near, else the closest dry spot away from the hunter.
            const bool newGoal = !b.hasTarget || b.stuckTime > 1.5f;
            if (newGoal) {
                b.hasTarget = false;
                b.stuckTime = 0;
                double best = 1e30;
                auto dry = [&](dvec3 q) { // a flat shore it can crawl onto, not a cliff
                    const auto cl = ctx.generator->climateAt(q.x, q.z, false);
                    return cl.height > cl.water + 0.3 * toV && cl.height < cl.water + 2.0 * toV;
                };
                if (flatLen(c.home - tr.position) * voxelSize_ < 60.0 && dry(c.home)) {
                    b.target = c.home;
                    b.hasTarget = true;
                    best = flatLen(c.home - tr.position);
                }
                for (int i = 0; i < 32; ++i) {
                    const double ang = rng.uniform() * 2 * PI, r = rng.range(2.0f, 40.0f) * toV;
                    const dvec3 q = tr.position + dvec3(std::cos(ang) * r, 0, std::sin(ang) * r);
                    if (!dry(q)) continue;
                    const double d = flatLen(q - tr.position) * (1.6 - 0.6 * glm::dot(glm::normalize(flat(q - tr.position)), away)); // away from it counts nearer
                    if (d < best * 0.8) {
                        best = d;
                        b.target = dvec3(q.x, terrainHeight(ctx, q + dvec3(0, 3.0 * toV, 0)), q.z);
                        b.hasTarget = true;
                    }
                }
                if (b.hasTarget) ++hauledOut_;
            }
            if (b.hasTarget) {
                const double before = flatLen(b.target - tr.position);
                if (!moveTo(b.target, paddle * 2.4f, sp.speed(Gait::Run)) || flatLen(b.target - tr.position) >= before) b.stuckTime += dt;
                return;
            }
        }
        if (!afloat) { // ashore: a few body lengths up from the water's edge, then it watches
            double s2, d2;
            const bool edge = waterColumn(ctx, tr.position - away * (1.5 * toV) + dvec3(0, draft, 0), s2, d2);
            if (edge) moveTo(tr.position + away * 2.0 * toV, paddle, sp.speed(Gait::Run));
            else tr.yaw = turnTowards(tr.yaw, yawOf(flat(per.threatPos - tr.position)), 1.5f * dt);
            return;
        }
    }
    if (a.type == ActionType::Flee) {
        if (afloat) {
            // Adults warn the family with a slap of the tail; kits just go under.
            if (c.age != Age::Baby && per.sensed > 0.15f && sp.sounds.contains("slap")) {
                m.strike = 0.6f;
                playSound(reg, e, "slap");
            } else {
                m.mode = Motion::Mode::Hidden;
                b.rushTime = b.stuckTime = 0;
            }
            return;
        }
        const dvec3 away = flatLen(tr.position - per.threatPos) > 1e-3 ? glm::normalize(flat(tr.position - per.threatPos)) : forwardOf(tr.yaw);
        moveTo(m.hasWater ? m.water : tr.position + away * 4.0 * toV, paddle, sp.speed(Gait::Run));
        return;
    }
    if (toHome) {
        if (flatLen(home->water - tr.position) * voxelSize_ < std::max(0.5f, sp.home.hideDistance)) {
            if (!sp.home.hide) return;
            m.mode = Motion::Mode::Hidden;
            m.inHome = true;
            ++homeStats_.entered;
            return;
        }
        moveTo(home->water, paddle, walk);
        return;
    }
    if (a.type == ActionType::Follow && b.leader != entt::null && reg.valid(b.leader)) {
        if (reg.get<Motion>(b.leader).mode == Motion::Mode::Hidden) return;
        const auto& lt = reg.get<Transform>(b.leader);
        const double back = 0.5 + 0.3 * static_cast<double>(c.seed % 4);
        const dvec3 goal = lt.position - forwardOf(lt.yaw) * back * toV + rotateY(dvec3(0.2 * toV, 0, 0), hashToFloat(c.seed) * 6.28);
        const double dist = flatLen(goal - tr.position) * voxelSize_;
        if (dist > 0.25) moveTo(goal, paddle * static_cast<float>(std::clamp(dist, 0.6, 1.8)), walk * static_cast<float>(std::clamp(dist, 0.8, 2.0)));
        return;
    }
    if (a.type == ActionType::Alert) {
        const dvec3 to = flat(per.threatPos - tr.position);
        if (flatLen(to) > 1e-3) tr.yaw = turnTowards(tr.yaw, yawOf(to), 1.5f * dt);
        return;
    }
    if (m.chew > 0) { // treading water or sitting on the bank with the fish in the paws
        m.chew -= dt;
        return;
    }
    if (a.type == ActionType::Hunt) {
        // Frogs, ducklings, mice: swims or runs them down; what dives or hides is lost.
        if (b.eatIn > 0) {
            if (m.diveDepth > 0.05f) return; // swallowing comes after the way up
            b.eatIn -= dt;
            if (b.eatIn <= 0) b.actionTime = b.actionDuration;
            return;
        }
        if (schoolHunt) {
            const entt::entity prey = per.prey;
            const dvec3 to = preyPoint(reg, prey, tr.position);
            const double dist = flatLen(to - tr.position) * voxelSize_;
            const double fishDepth = (surf - to.y) * voxelSize_;
            const double floorDepth = std::max(0.0, depth - 0.6);
            // Down towards the fish when close (not deeper than it dives or the water is), up for air after 40 s.
            const bool breath = m.diveTime > 40.0f;
            const double want = dist < 10.0 && !breath ? std::clamp(fishDepth, 0.0, std::min<double>(sp.diet.dive, floorDepth)) : 0.0;
            const bool rush = dist < sp.diet.pounce;
            if (rush) b.rushTime += dt;
            if (!swimStep(ctx, sp, c, tr, surf, to, paddle * (rush ? 2.2f : 1.1f))) b.stuckTime += dt;
            setDepth(want);
            if (dist < sp.diet.catchDistance && std::abs(to.y - tr.position.y) * voxelSize_ < 1.0) {
                catchPrey(reg, e, prey, &tr.position);
                if (m.diveDepth > 0.3f) ++seaDives_;
            }
            if (b.stuckTime > 2.0f) b.rushTime = sp.diet.rushTime + 1.0f;
            return;
        }
        const entt::entity prey = per.prey;
        const bool gone = prey == entt::null || !reg.valid(prey) || reg.get<Creature>(prey).caught;
        if (gone || b.rushTime > sp.diet.rushTime || b.stuckTime > 2.0f) {
            b.huntPause = gone ? 8.0f : 18.0f;
            b.actionTime = b.actionDuration;
            return;
        }
        const dvec3 to = preyPoint(reg, prey, tr.position);
        const double dist = flatLen(to - tr.position) * voxelSize_;
        if (dist < sp.diet.catchDistance && std::abs(to.y - tr.position.y) < (reg.all_of<School>(prey) ? static_cast<double>(sp.diet.dive) : 1.0) * toV) { // fish: diving after them (seals deep, D-C47)
            catchPrey(reg, e, prey);
            return;
        }
        const bool rush = dist < sp.diet.pounce;
        if (rush) b.rushTime += dt;
        if (!moveTo(to, paddle * (rush ? 2.2f : 1.1f), rush ? sp.speed(Gait::Run) : walk)) b.stuckTime += dt;
        return;
    }
    if (a.slide) {
        // Up the bank, then down on the belly into the water, again and again.
        if (m.sliding) {
            if (afloat || !waddleStep(ctx, sp, c, tr, m, m.slideTo, 2.4f)) {
                m.sliding = b.hasTarget = false;
                b.pauseIn = rng.range(1.5f, 5.0f);
            }
            return;
        }
        if (b.pauseIn > 0) return;
        if (!b.hasTarget) {
            b.hasTarget = m.hasWater && findSlide(ctx, m.water, rng.next(), b.target, m.slideTo);
            b.stuckTime = 0;
            if (!b.hasTarget) b.actionTime = b.actionDuration; // flat banks here
            return;
        }
        b.stuckTime += dt;
        if (flatLen(b.target - tr.position) * voxelSize_ < 0.35) {
            m.sliding = true;
            playSound(reg, e, "slide");
        } else if (b.stuckTime > 30.0f) b.hasTarget = false;
        else moveTo(b.target, paddle, walk);
        return;
    }
    if (a.type == ActionType::Forage && a.tree) {
        // Ashore to a trunk near the water; there it sits up and gnaws until the action ends.
        if (!b.hasTarget) {
            dvec3 trunk;
            const dvec3 center = m.hasWater && !hasHome ? m.water : hasHome ? home->entrance : c.home;
            const bool close = flatLen(center - tr.position) * voxelSize_ < sp.homeRadius && findTree(ctx, tr.position, 8.0 * toV, rng.next(), trunk);
            if (!close && !findTree(ctx, center + rotateY(dvec3(rng.range(0.0f, 6.0f) * toV, 0, 0), rng.uniform() * 2 * PI), 10.0 * toV, rng.next(), trunk)) {
                b.actionTime = b.actionDuration; // nothing to gnaw here
                return;
            }
            b.target = trunk;
            b.hasTarget = true;
            b.stuckTime = 0;
        }
        const dvec3 d = flat(b.target - tr.position);
        const double reach = 0.32 + 0.35 * scale;
        b.stuckTime += dt;
        if (afloat ? b.stuckTime > 40.0f : false) {
            b.actionTime = b.actionDuration; // no way out of the water there
            return;
        }
        if (flatLen(d) * voxelSize_ > reach && (afloat || b.stuckTime < 40.0f)) {
            moveTo(b.target, paddle, walk);
            return;
        }
        if (flatLen(d) * voxelSize_ > reach + 0.6) { // did not get there: pick another trunk
            b.hasTarget = false;
            return;
        }
        tr.yaw = turnTowards(tr.yaw, yawOf(d), 3.0f * dt);
        m.hasTree = true;
        return;
    }
    if (a.water != afloat) { // into the water, or out onto the bank to groom
        const dvec3 goal = a.water ? m.water : c.home;
        if (!a.water || m.hasWater) moveTo(goal, paddle, walk);
        return;
    }
    if (a.type != ActionType::Wander && a.type != ActionType::Forage) return; // grooming, resting
    if (b.pauseIn > 0) return;
    if (!b.hasTarget) {
        if (afloat) {
            const dvec3 center = hasHome ? home->water : m.hasWater ? m.water : tr.position;
            b.hasTarget = pickSwimLeg(ctx, flatLen(center - tr.position) * voxelSize_ > sp.homeRadius ? center : tr.position,
                                      tr.position + dvec3(0, draft, 0), a.radius, minDepth, rng.next(), b.target);
        } else {
            b.target = c.home + rotateY(dvec3(rng.range(0.3f, a.radius) * toV, 0, 0), rng.uniform() * 2 * PI);
            b.hasTarget = true;
        }
        if (!b.hasTarget) b.pauseIn = 0.7f;
        return;
    }
    const bool there = flatLen(b.target - tr.position) * voxelSize_ < 0.3;
    if (there && a.dive && afloat && depth >= minDepth) {
        m.mode = Motion::Mode::Hidden;
        b.rushTime = b.stuckTime = 0;
        m.hopIn = rng.range(4.0f, 9.0f); // length of the dive
        b.hasTarget = false;
        return;
    }
    if (there || !(afloat ? swimStep(ctx, sp, c, tr, surf, b.target, paddle) : waddleStep(ctx, sp, c, tr, m, b.target, walk))) {
        b.hasTarget = false;
        b.pauseIn = rng.range(0.3f, 2.0f);
    }
}

} // namespace game::creatures
