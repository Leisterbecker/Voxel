// Roaming packs (D-C37): the middle stage of the creature simulation (D10) for wolves. A pack is a light record on a
// coarse grid around the player: a territory, a point that travels between waypoints in it and howls at night. Only
// when the point comes near the player do its animals exist as entities; their leader then walks to the same waypoint
// (its home is moved there, the roaming action does the rest) and the pack point follows the leader. When the animals
// are far again they become a point where the leader was, and the pack travels on.
#include "CreatureSystem.hpp"

#include "../Components.hpp"
#include "audio/SoundCauses.hpp"
#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "world/FarField.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>

namespace game::creatures {

namespace {
constexpr double PI_D = 3.14159265358979;
double flatDist(dvec3 a, dvec3 b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }

// The land far away without the fine hydrology (D-R27): `climateAt` would compute a hydrology tile for every new
// 2 km, which takes seconds; packs look up to 36 km around. Height in voxels without the woods, woods in m.
struct Far {
    double height = 0;
    float woods = 0;
    bool wet = false;
};
Far farAt(const WorldGenerator& gen, const MaterialRegistry& mats, double x, double z) {
    FarSample s;
    gen.farGrid(static_cast<i64>(std::floor(x)), static_cast<i64>(std::floor(z)), 1, 4096, &s); // a wide step: no lake tiles
    return {s.height - s.trees / gen.voxelSize(), s.trees, mats.isLiquid(s.ground)};
}
} // namespace

// Waypoint `leg` of a pack: a point on dry land in its territory, from the pack key alone (deterministic). In the
// pup season every other waypoint is the den, a fixed place near the middle, so the pack keeps coming back to it.
dvec3 CreatureSystem::packWaypoint(const CreatureContext& ctx, const Pack& p, u32 leg) const {
    const bool pups = ctx.season > 0.33f && ctx.season < 0.72f;
    const u64 key = pups && leg % 2 == 0 ? hashCombine(p.id, 0xDE7) : hashCombine(p.id, leg);
    const double reach = pups && leg % 2 == 0 ? 0.25 : 1.0;
    Rng rng(key);
    dvec3 best = p.center;
    for (int i = 0; i < 8; ++i) {
        const double a = rng.uniform() * 2 * PI_D, r = std::sqrt(rng.uniform()) * p.radius * reach;
        const dvec3 q(p.center.x + std::cos(a) * r, 0, p.center.z + std::sin(a) * r);
        const Far f = farAt(*ctx.generator, *ctx.materials, q.x, q.z);
        best = dvec3(q.x, f.height, q.z);
        if (!f.wet) break; // dry
    }
    return best;
}

void CreatureSystem::spawnPack(entt::registry& reg, const CreatureContext& ctx, Pack& p) {
    const SpeciesDef& sp = cfg_.species[p.species];
    Rng rng(hashCombine(p.id, static_cast<u64>(p.visits)));
    // The same family every time it is met: parents and yearlings from the pack key, pups only in their season.
    Rng fam(p.id);
    const int adults = fam.rangeInt(sp.group.x, sp.group.y);
    const int yearlings = fam.chance(sp.ageDef(Age::Juvenile).chance) ? fam.rangeInt(sp.ageDef(Age::Juvenile).count.x, sp.ageDef(Age::Juvenile).count.y) : 0;
    const bool pupTime = ctx.season > 0.33f && ctx.season < 0.8f;
    const int pups = pupTime && fam.chance(sp.ageDef(Age::Baby).chance) ? fam.rangeInt(sp.ageDef(Age::Baby).count.x, sp.ageDef(Age::Baby).count.y) : 0;
    int female = 0, male = 0;
    for (int k = 0; k < static_cast<int>(sp.sexes.size()); ++k) (sp.sexes[k].id == "female" ? female : male) = k;
    entt::entity mother = entt::null;
    const double toV = 1.0 / voxelSize_;
    for (int i = 0; i < adults + yearlings + pups; ++i) {
        const Age age = i < adults ? Age::Adult : i < adults + yearlings ? Age::Juvenile : Age::Baby;
        const int sex = i == 0 ? female : i == 1 ? male : static_cast<int>(hashCombine(p.id, 50 + i) % sp.sexes.size());
        const dvec3 at = p.pos + dvec3(rng.range(-4.0f, 4.0f) * toV, 0, rng.range(-4.0f, 4.0f) * toV);
        const entt::entity e = spawn(reg, ctx, p.species, at, hashCombine(p.id, static_cast<u64>(i)), p.id, age, sex);
        if (e == entt::null) continue;
        if (mother == entt::null) mother = e;
        else reg.get<Brain>(e).leader = mother;
    }
    p.present = mother != entt::null;
    if (p.present) ++p.visits;
}

bool CreatureSystem::callPack(const std::string& species, dvec3 pos, dvec3 around) {
    const int si = cfg_.find(species);
    Pack* best = nullptr;
    for (Pack& p : roaming_)
        if (p.species == si && !p.present && (!best || flatDist(p.pos, pos) < flatDist(best->pos, pos))) best = &p;
    if (!best) return false;
    // Put it on a line through `around`, heading there; afterwards it goes on along its own route.
    best->pos = pos;
    best->goal = around;
    return true;
}

// One cell of the pack grid: a pack lives there if the dice say so and the territory is wooded enough.
void CreatureSystem::scanPackCell(const CreatureContext& ctx, const PackCell& pc) {
    const int si = pc.species;
    const SpeciesDef& sp = cfg_.species[si];
    const double toV = 1.0 / voxelSize_, cell = sp.pack.cell;
    const i64vec2 c = pc.cell;
    if (std::any_of(roaming_.begin(), roaming_.end(), [&](const Pack& p) { return p.species == si && p.cell == c; })) return;
    const u64 key = hashCombine(hash2(c.x, c.y, seed_ ^ 0xBACC), static_cast<u64>(si));
    Rng rng(key);
    if (!rng.chance(sp.pack.chance)) return;
    Pack p;
    p.id = key;
    p.species = si;
    p.cell = c;
    p.radius = rng.range(sp.pack.territory.x, sp.pack.territory.y) * toV;
    const double mx = (static_cast<double>(c.x) + rng.range(0.25f, 0.75f)) * cell, mz = (static_cast<double>(c.y) + rng.range(0.25f, 0.75f)) * cell;
    p.center = dvec3(mx * toV, 0, mz * toV);
    // Woods: land counts 0.3, woods 8 m high and more 1 (3 x 3 points over the territory).
    const i64 stepV = static_cast<i64>(p.radius * 0.6);
    FarSample grid[9];
    ctx.generator->farGrid(static_cast<i64>(p.center.x) - stepV, static_cast<i64>(p.center.z) - stepV, 3, static_cast<int>(stepV), grid);
    float suit = 0.0f;
    for (const FarSample& f : grid)
        if (!ctx.materials->isLiquid(f.ground)) suit += (0.3f + 0.7f * std::min(f.trees / 8.0f, 1.0f)) / 9.0f;
    if (suit < sp.pack.woods) return;
    p.leg = static_cast<u32>(rng.next() % 1000);
    p.pos = packWaypoint(ctx, p, p.leg);
    p.goal = packWaypoint(ctx, p, ++p.leg);
    p.howlIn = rng.range(sp.pack.howlEvery.x, sp.pack.howlEvery.y);
    roaming_.push_back(p);
}

void CreatureSystem::updatePacks(entt::registry& reg, const CreatureContext& ctx) {
    const double toV = 1.0 / voxelSize_, toM = voxelSize_;
    const dvec2 pm = dvec2(ctx.player.x, ctx.player.z) * toM;

    // The pack grid around the player: rescanned after 1 km of travel. Packs further than two cells are forgotten
    // (unless their animals are out); on return they are there again, at the start of their route.
    if (glm::length(pm - packScanAt_) > 1000.0) {
        packScanAt_ = pm;
        packCells_.clear();
        for (int si = 0; si < static_cast<int>(cfg_.species.size()); ++si) {
            const SpeciesDef& sp = cfg_.species[si];
            if (!sp.pack.has) continue;
            const double cell = sp.pack.cell;
            std::erase_if(roaming_, [&](const Pack& p) {
                const bool forget = p.species == si && !p.present && glm::length(dvec2(p.center.x, p.center.z) * toM - pm) > cell * 2.2;
                if (forget && p.voice != entt::null && reg.valid(p.voice)) reg.destroy(p.voice);
                return forget;
            });
            // Nearest cells last: they are taken from the back.
            const i64vec2 c0(static_cast<i64>(std::floor(pm.x / cell)), static_cast<i64>(std::floor(pm.y / cell)));
            for (i64 dz = -2; dz <= 2; ++dz)
                for (i64 dx = -2; dx <= 2; ++dx) packCells_.push_back({c0 + i64vec2(dx, dz), si});
            std::stable_sort(packCells_.begin(), packCells_.end(), [&](const PackCell& a, const PackCell& b) {
                return std::abs(a.cell.x - c0.x) + std::abs(a.cell.y - c0.y) > std::abs(b.cell.x - c0.x) + std::abs(b.cell.y - c0.y);
            });
        }
    }
    // One cell of the pack grid per frame (a few ms of terrain sampling each).
    if (!packCells_.empty()) {
        const PackCell pc = packCells_.back();
        packCells_.pop_back();
        scanPackCell(ctx, pc);
    }

    for (Pack& p : roaming_) {
        const SpeciesDef& sp = cfg_.species[p.species];
        const double toPlayer = flatDist(p.pos, ctx.player) * toM;
        if (p.present) {
            // The animals walk; the pack point is their leader (the one the others follow; if it is gone, a grown one).
            entt::entity lead = entt::null;
            for (auto [e, c, b] : reg.view<Creature, Brain>().each()) {
                if (c.group != p.id || c.caught) continue;
                const bool leads = b.leader == entt::null || !reg.valid(b.leader);
                if (lead == entt::null || (leads && c.age == Age::Adult)) lead = e;
            }
            if (lead == entt::null) { // all gone (taken, or cleared from the console): the pack is a point again
                p.present = false;
                continue;
            }
            p.pos = reg.get<Transform>(lead).position;
            if (flatDist(p.pos, p.goal) * toM < 25.0) p.goal = packWaypoint(ctx, p, ++p.leg);
            // Travelling hours: the whole family heads for the waypoint (wandering pulls them home); else the rest
            // place is where they are.
            const bool travel = sp.pack.active(ctx.hour) > 0.5f;
            for (auto [e, c] : reg.view<Creature>().each())
                if (c.group == p.id) c.home = travel ? p.goal : p.pos;
            // The leader out of reach: the family goes with it (a straggler left behind would be a wolf without a pack).
            if (flatDist(p.pos, ctx.player) * toM > sp.pack.far) {
                std::vector<entt::entity> gone;
                for (auto [e, c] : reg.view<Creature>().each())
                    if (c.group == p.id) gone.push_back(e);
                for (entt::entity e : gone) reg.destroy(e);
                p.present = false;
            }
            continue;
        }
        // A point on its route: on towards the waypoint as fast as the hour lets it.
        const double step = sp.pack.speed * sp.pack.active(ctx.hour) * ctx.dt * toV;
        const dvec3 d(p.goal.x - p.pos.x, 0, p.goal.z - p.pos.z);
        const double len = std::sqrt(d.x * d.x + d.z * d.z);
        if (len <= step) {
            p.pos = p.goal;
            p.goal = packWaypoint(ctx, p, ++p.leg);
        } else p.pos += d / len * step;
        p.travelled += std::min(step, len) * toM;
        // Near enough: its animals appear on dry ground (beyond the loaded voxels on the generator surface, like
        // every walker far from the player). Here, close to the player, the full climate costs nothing extra.
        if (toPlayer < sp.pack.near) {
            const auto cl = ctx.generator->climateAt(p.pos.x, p.pos.z);
            p.pos.y = cl.height;
            if (cl.water <= cl.height + 0.2 * toV) spawnPack(reg, ctx, p);
            if (p.present) continue;
        }
        // Howling in the night, heard far away: a bare emitter at the pack point.
        const float howl = sp.pack.howl.points.empty() ? 0.0f : sp.pack.howl(ctx.hour);
        if (toPlayer < sp.pack.howlRange && howl > 0.0f) {
            p.howlIn -= ctx.dt * howl;
            if (p.howlIn <= 0) {
                Rng rng(hashCombine(p.id, static_cast<u64>(ctx.time * 10.0)));
                p.howlIn = rng.range(sp.pack.howlEvery.x, sp.pack.howlEvery.y);
                ++farHowls_;
                const auto it = sp.sounds.find("howl");
                if (it != sp.sounds.end() && findSound_) {
                    if (p.voice == entt::null || !reg.valid(p.voice)) p.voice = reg.create();
                    auto& em = reg.get_or_emplace<audio::SoundEmitter>(p.voice);
                    em.event = findSound_(it->second);
                    em.position = dvec3(p.pos.x, farAt(*ctx.generator, *ctx.materials, p.pos.x, p.pos.z).height + 0.8 * toV, p.pos.z);
                    em.loop = false;
                    em.trigger = em.event != audio::NO_EVENT;
                }
            }
        } else if (p.voice != entt::null && reg.valid(p.voice) && toPlayer > sp.pack.howlRange * 1.2) {
            reg.destroy(p.voice);
            p.voice = entt::null;
        }
    }
}

} // namespace game::creatures
