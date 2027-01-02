// Creature system: population, perception, utility AI, animation state, sounds (docs/CREATURES.md).
// Motion per locomotor and the world queries live in CreatureMotion.cpp.
#include "CreatureSystem.hpp"

#include "../Components.hpp"
#include "audio/SoundCauses.hpp"
#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "core/Profiler.hpp"
#include "physics/Locomotion.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <stdexcept>

namespace game::creatures {

namespace {

constexpr float PI = 3.14159265f;

u64 cellKey(i64vec2 c, int layer) { return hashCombine(hash2(c.x, c.y, 0xC0FFEE), static_cast<u64>(layer)); }

float wrapAngle(float a) {
    while (a > PI) a -= 2 * PI;
    while (a < -PI) a += 2 * PI;
    return a;
}

// Species that need loaded voxels to be placed (trees, pond banks) are filled in layer 1, once the cell is near.
// Layer 2: small animals with their own (short) spawn radius (crickets).
// Base of emissive palette colors (fireflies, D-C26): an existing glowing material, its color replaced.
constexpr const char* GLOW_BASE = "lantern_glow";

int layerOf(const SpeciesDef& sp) {
    if (sp.spawnRadius > 0.0f) return 2;
    if (sp.swims || sp.wades || sp.farSeen || sp.locomotor == Locomotor::Fish || sp.locomotor == Locomotor::Swarm) return 3; // seen from afar across open water: as far as the voxels are loaded
    return (sp.needsTrees || sp.pond || sp.locomotor == Locomotor::Bird) ? 1 : 0;
}

} // namespace

CreatureSystem::CreatureSystem(const nlohmann::json& config, const MaterialRegistry& materials, u64 worldSeed, float voxelSize)
    : cfg_(CreatureConfig::fromJson(config)), seed_(worldSeed), voxelSize_(voxelSize) {
    for (const SpeciesDef& sp : cfg_.species) {
        if (sp.actions.size() > MAX_ACTIONS)
            throw std::runtime_error(std::format("creatures.json: {} hat mehr als {} Aktionen", sp.id, MAX_ACTIONS));
        models_.push_back(buildSpeciesModels(sp, worldSeed));
        std::vector<std::vector<int>> buckets(sp.sexes.size() * 3);
        for (size_t i = 0; i < models_.back().size(); ++i) {
            const CreatureModel& m = models_.back()[i];
            if (!m.prop.empty() || m.winter || m.antlerStage > 0) continue; // winter coats, antler stages: twins of the summer models; lodge, stump: placed with the home
            buckets[m.sexIndex * 3 + static_cast<int>(m.age)].push_back(static_cast<int>(i));
        }
        modelBuckets_.push_back(std::move(buckets));
        soundIds_.emplace_back();
    }
    for (const SpeciesDef& sp : cfg_.species) smallRadius_ = std::max(smallRadius_, sp.spawnRadius);
    trunk_.assign(materials.count(), false);
    foliage_.assign(materials.count(), false);
    flower_.assign(materials.count(), false);
    anthill_.assign(materials.count(), false);
    moleSoil_.assign(materials.count(), false);
    for (size_t m = 0; m < materials.count(); ++m) {
        const std::string& name = materials.get(static_cast<MaterialId>(m)).name;
        for (const auto& p : cfg_.trunkPatterns)
            if (matchPattern(p, name)) trunk_[m] = true;
        for (const auto& p : cfg_.foliagePatterns)
            if (matchPattern(p, name)) foliage_[m] = true;
        for (const auto& p : cfg_.flowerPatterns)
            if (matchPattern(p, name)) flower_[m] = true;
        for (const auto& p : cfg_.anthillPatterns)
            if (matchPattern(p, name)) anthill_[m] = true;
        for (const auto& p : cfg_.moleSoilPatterns)
            if (matchPattern(p, name)) moleSoil_[m] = true;
    }
    homeNear_.assign(cfg_.species.size(), std::vector<bool>(materials.count(), false));
    for (size_t si = 0; si < cfg_.species.size(); ++si)
        for (size_t m = 0; m < materials.count(); ++m)
            for (const auto& p : cfg_.species[si].home.near)
                if (matchPattern(p, materials.get(static_cast<MaterialId>(m)).name)) homeNear_[si][m] = true;
    size_t total = 0;
    for (const auto& ms : models_) total += ms.size();
    log::info("Kreaturen: {} Arten, {} Modellvarianten", cfg_.species.size(), total);
}

void CreatureSystem::setSoundLookup(std::function<audio::EventId(const std::string&)> find) {
    findSound_ = std::move(find);
    for (auto& m : soundIds_) m.clear();
}

void CreatureSystem::clear(entt::registry& reg) {
    auto view = reg.view<Creature>();
    reg.destroy(view.begin(), view.end());
    cellRecords_.clear();
    pendingCells_.clear();
    lastCenter_ = i64vec2(INT64_MAX, INT64_MAX);
    count_ = 0;
}

// ---------------------------------------------------------------------------------------------------------------
// Update
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::update(entt::registry& reg, const CreatureContext& frame) {
    CreatureContext ctx = frame;
    if (seasonOverride >= 0.0f) ctx.season = seasonOverride;
    ctx.dt *= timeScale;
    VOX_PROFILE_SCOPE("Kreaturen");
    if (!enabled) {
        if (reg.view<Creature>().size() > 0) clear(reg);
        return;
    }
    updatePopulation(reg, ctx);
    updatePacks(reg, ctx);
    ensureNav(ctx);
    nav_->beginFrame(*ctx.world, ctx.time, 3.0);
    pathBudget_ = pathRequestsPerFrame;

    // Group alarm from the previous decisions: herd members warn each other.
    std::unordered_map<u64, float> groupAlarm, groupFlee;
    for (auto [e, c, p, b] : reg.view<Creature, Perception, Brain>().each()) {
        float& a = groupAlarm[c.group];
        a = std::max(a, p.alarm);
        // Only members that sense the danger themselves pass the flight on, else a group keeps itself fleeing.
        if (b.action >= 0 && cfg_.species[c.species].actions[b.action].type == ActionType::Flee && p.sensed > 0.3f) groupFlee[c.group] = 1.0f;
    }

    std::vector<entt::entity> list;
    for (auto e : reg.view<Creature>()) list.push_back(e);
    count_ = list.size();
    mudSlices_ = 0;
    for (Remains& r : remains_) (r.wait > 0 ? r.wait : r.left) -= ctx.dt;
    for (auto it = packs_.begin(); it != packs_.end();) {
        PackHunt& pk = it->second;
        pk.seen += ctx.dt;
        pk.killAge += ctx.dt;
        if (pk.prey != entt::null) pk.stalk += ctx.dt;
        if (pk.seen > 5.0f && pk.prey != entt::null) pk = PackHunt{entt::null, pk.seen, 0, false, pk.kill, pk.killAge}; // lost it
        if (pk.prey == entt::null && pk.killAge > 600.0f) it = packs_.erase(it);
        else ++it;
    }
    std::erase_if(remains_, [](const Remains& r) { return r.left <= 0; });
    if (!remains_.empty()) remainsSeen_ = std::max(remainsSeen_, static_cast<int>(remains_.size()));
    neighbors_.clear();
    for (entt::entity e : list) {
        const auto& c = reg.get<Creature>(e);
        const auto& m = reg.get<Motion>(e);
        neighbors_.push_back({e, c.species, reg.get<Transform>(e).position, m.mode, m.speed, model(c).eyeHeight, c.age, c.male, m.curled});
    }
    calls_.clear();
    for (entt::entity e : list) {
        const auto& b = reg.get<Brain>(e);
        const auto& c = reg.get<Creature>(e);
        if (b.action < 0) continue;
        const ActionDef& a = cfg_.species[c.species].actions[b.action];
        const auto& per = reg.get<Perception>(e);
        // Only who senses the danger itself calls (else callers would keep each other calling).
        if (a.warn > 0 && per.sensed > 0.15f && reg.get<Motion>(e).mode != Motion::Mode::Hidden)
            calls_.push_back({e, c.species, reg.get<Transform>(e).position, per.threatPos, a.warn});
    }
    if (!calls_.empty()) ++warnCalls_;
    caught_.clear();
    for (entt::entity e : list) {
        auto& c = reg.get<Creature>(e);
        if (c.caught) continue;
        const SpeciesDef& sp = cfg_.species[c.species];
        auto& per = reg.get<Perception>(e);
        auto& brain = reg.get<Brain>(e);
        auto& needs = reg.get<Needs>(e);

        per.senseIn -= ctx.dt;
        if (per.senseIn <= 0) {
            sense(reg, ctx, e);
            per.senseIn += 1.0f / cfg_.population.senseHz;
            // Contagion: alarm and flight spread through the group.
            if (sp.groupAlarm > 0) {
                const auto ga = groupAlarm.find(c.group);
                if (ga != groupAlarm.end()) per.alarm = std::max(per.alarm, ga->second * sp.groupAlarm);
                if (groupFlee.contains(c.group)) per.threat = std::max(per.threat, sp.groupAlarm);
            }
        }
        // Needs over real time.
        const ActionType at = brain.action >= 0 ? sp.actions[brain.action].type : ActionType::Idle;
        const float minutes = ctx.dt / 60.0f;
        needs.hunger = std::clamp(needs.hunger + minutes * sp.hungerPerMinute * (at == ActionType::Forage ? -4.0f : 1.0f), 0.0f, 1.0f);
        needs.fatigue = std::clamp(needs.fatigue + minutes * sp.fatiguePerMinute * (at == ActionType::Rest ? -3.0f : (at == ActionType::Flee ? 4.0f : 1.0f)), 0.0f, 1.0f);
        // Wallowing cools and cleans the coat; the need returns slowly.
        const bool wallowing = at == ActionType::Wallow && reg.get<Motion>(e).wallowing;
        needs.wallow = std::clamp(needs.wallow + minutes * sp.wallowPerMinute * (wallowing ? -12.0f : 1.0f), 0.0f, 1.0f);
        if (wallowing) needs.fatigue = std::clamp(needs.fatigue - minutes * sp.fatiguePerMinute * 2.0f, 0.0f, 1.0f);

        brain.thinkIn -= ctx.dt;
        brain.actionTime += ctx.dt;
        for (float& cd : brain.cooldown) cd = std::max(0.0f, cd - ctx.dt);
        brain.huntPause = std::max(0.0f, brain.huntPause - ctx.dt);
        brain.sparPause = std::max(0.0f, brain.sparPause - ctx.dt);
        // Danger interrupts at once; otherwise decide at thinkHz.
        const bool danger = per.threat > 0.5f && at != ActionType::Flee;
        brain.forced = std::max(0.0f, brain.forced - ctx.dt);
        if ((brain.thinkIn <= 0 && brain.forced <= 0) || danger || brain.action < 0) {
            think(reg, ctx, e);
            brain.thinkIn = 1.0f / cfg_.population.thinkHz * (0.8f + 0.4f * hashToFloat(hashCombine(c.seed, static_cast<u64>(ctx.time * 10))));
        }
        act(reg, ctx, e);
        animate(reg, ctx, e);
        if (auto* em = reg.try_get<audio::SoundEmitter>(e)) {
            const auto& tr = reg.get<Transform>(e);
            em->position = tr.position + dvec3(0, model(c).eyeHeight / voxelSize_, 0);
        }
    }
    for (entt::entity e : caught_)
        if (reg.valid(e)) {
            if (const auto* mo = reg.try_get<Mole>(e)) // its hills stay where they are (D-C40)
                for (const MoleHill& h : mo->hills) leftHills_.emplace_back(reg.get<Creature>(e).species, h);
            reg.destroy(e);
        }
}

// ---------------------------------------------------------------------------------------------------------------
// Population
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::updatePopulation(entt::registry& reg, const CreatureContext& ctx) {
    const PopulationSettings& ps = cfg_.population;
    const double toM = voxelSize_;
    const dvec2 pm = dvec2(ctx.player.x, ctx.player.z) * toM;
    const i64vec2 center(static_cast<i64>(std::floor(pm.x / ps.cellSize)), static_cast<i64>(std::floor(pm.y / ps.cellSize)));
    auto cellCenter = [&](i64vec2 c) { return (dvec2(c) + 0.5) * static_cast<double>(ps.cellSize); };

    // Despawn creatures beyond the despawn radius (their cell refills deterministically on return).
    std::vector<entt::entity> far;
    for (auto [e, cr, tr] : reg.view<Creature, Transform>().each()) {
        const double d = glm::length(dvec2(tr.position.x, tr.position.z) * toM - pm);
        const float small = cfg_.species[cr.species].spawnRadius;
        // Animals of a roaming pack (D-C37) go when their pack says so.
        if (cfg_.species[cr.species].pack.has && std::any_of(roaming_.begin(), roaming_.end(), [&](const Pack& p) { return p.present && p.id == cr.group; })) continue;
        if (d > ps.despawnRadius || (small > 0 && d > small * 1.4f + ps.cellSize)) far.push_back(e);
    }
    for (entt::entity e : far) reg.destroy(e);
    std::erase_if(leftHills_, [&](const auto& h) { return glm::length(dvec2(h.second.pos.x, h.second.pos.z) * toM - pm) > ps.despawnRadius; });

    // Cells to fill: rebuilt when the player enters a new cell (nearest first).
    if (center != lastCenter_) {
        lastCenter_ = center;
        pendingCells_.clear();
        const int r = static_cast<int>(std::ceil(ps.despawnRadius / ps.cellSize)) + 1;
        for (int dz = -r; dz <= r; ++dz)
            for (int dx = -r; dx <= r; ++dx) pendingCells_.push_back(center + i64vec2(dx, dz));
        std::sort(pendingCells_.begin(), pendingCells_.end(), [&](i64vec2 a, i64vec2 b) {
            return glm::length(cellCenter(a) - pm) > glm::length(cellCenter(b) - pm); // nearest at the back
        });
    }
    // Cell records: key -> filled. Forget records of cells beyond the despawn radius.
    std::erase_if(cellRecords_, [&](const auto& kv) {
        const double limit = kv.second.layer == 2 ? smallRadius_ * 1.4 + ps.cellSize : ps.despawnRadius;
        return glm::length(cellCenter(kv.second.cell) - pm) > limit;
    });

    int budget = ps.spawnChecksPerFrame;
    std::vector<i64vec2> keep;
    while (!pendingCells_.empty() && budget > 0) {
        const i64vec2 c = pendingCells_.back();
        pendingCells_.pop_back();
        const double d = glm::length(cellCenter(c) - pm);
        bool waiting = false;
        for (int layer = 0; layer < 4; ++layer) {
            const u64 key = cellKey(c, layer);
            if (cellRecords_.contains(key)) continue;
            const double limit = (layer == 0 || layer == 3) ? ps.spawnRadius : (layer == 1 ? ps.physicsRadius * 0.8 : smallRadius_);
            if (layer == 2 && smallRadius_ <= 0) continue;
            if (d > limit) {
                waiting |= d < ps.spawnRadius + ps.cellSize; // may come into range later
                continue;
            }
            if (static_cast<int>(reg.view<Creature>().size()) >= ps.maxCreatures) {
                waiting = true;
                continue;
            }
            if (layer >= 1 && !loaded(ctx, dvec3(cellCenter(c).x / toM, ctx.player.y, cellCenter(c).y / toM))) {
                waiting = true;
                continue;
            }
            cellRecords_[key] = {c, layer};
            fillCell(reg, ctx, c, layer);
            --budget;
        }
        if (waiting) keep.push_back(c);
    }
    // Cells not ready yet are retried after the others.
    pendingCells_.insert(pendingCells_.begin(), keep.begin(), keep.end());
    retryIn_ -= ctx.dt;
    if (retryIn_ <= 0 && pendingCells_.empty()) {
        lastCenter_ = i64vec2(INT64_MAX, INT64_MAX); // rescan now and then (loading, cap freed)
        retryIn_ = 2.0f;
    }
}

float CreatureSystem::biomeSuitability(const SpeciesDef& sp, const CreatureContext& ctx, int biome) const {
    // Named by the species, like a biome it names (creatures.json, `biomes.like`), else judged by the parent biome:
    // new biomes of the world generator are never empty of animals.
    auto rate = [&](const std::string& name, bool& known) {
        float s = 0.0f;
        if (const auto it = sp.biomes.find(name); it != sp.biomes.end()) {
            known = true;
            s = it->second;
        }
        if (const auto like = cfg_.biomeLike.find(name); like != cfg_.biomeLike.end()) {
            known = true;
            for (const auto& [other, w] : like->second)
                if (const auto it = sp.biomes.find(other); it != sp.biomes.end()) s = std::max(s, w * it->second);
        }
        return s;
    };
    bool known = false;
    const float s = rate(ctx.generator->biomeName(biome), known);
    if (known) return s;
    const int root = ctx.generator->parentBiome(biome);
    return root == biome ? 0.0f : 0.9f * rate(ctx.generator->biomeName(root), known);
}

float CreatureSystem::suitability(const SpeciesDef& sp, const CreatureContext& ctx, dvec3 pos) const {
    const int biome = ctx.generator->climateAt(pos.x, pos.z).surfaceBiome;
    float s = biomeSuitability(sp, ctx, biome);
    if (s > 0.0f && sp.edge > 1.0f) {
        // Forest edge: closed canopy on one side, open land on the other within 14 m.
        auto wooded = [&](int b) {
            return std::find(cfg_.wooded.begin(), cfg_.wooded.end(), ctx.generator->biomeName(ctx.generator->parentBiome(b))) != cfg_.wooded.end();
        };
        const bool here = wooded(biome);
        for (int k = 0; k < 4; ++k) {
            const double r = 14.0 / voxelSize_;
            if (wooded(ctx.generator->climateAt(pos.x + (k == 0 ? r : k == 1 ? -r : 0), pos.z + (k == 2 ? r : k == 3 ? -r : 0)).surfaceBiome) == here) continue;
            s *= sp.edge;
            break;
        }
    }
    if (sp.village > 0.0f && ctx.generator->surfaceAt(pos.x, pos.z).inVillage) s = std::max(s, sp.village);
    return s;
}

void CreatureSystem::fillCell(entt::registry& reg, const CreatureContext& ctx, i64vec2 cell, int layer) {
    const PopulationSettings& ps = cfg_.population;
    const double toV = 1.0 / voxelSize_;
    const double areaHa = ps.cellSize * ps.cellSize / 10000.0;
    for (int si = 0; si < static_cast<int>(cfg_.species.size()); ++si) {
        const SpeciesDef& sp = cfg_.species[si];
        if (layerOf(sp) != layer || sp.pack.has) continue; // packs place their animals themselves (D-C37)
        Rng rng(hashCombine(hash2(cell.x, cell.y, seed_ ^ 0x5EED), static_cast<u64>(si)));
        auto randomPoint = [&] {
            return dvec3((cell.x + rng.uniform()) * ps.cellSize * toV, 0, (cell.y + rng.uniform()) * ps.cellSize * toV);
        };
        auto spawnGroup = [&](dvec3 pos, int groupIndex) {
            const u64 group = hashCombine(hash2(cell.x, cell.y, static_cast<u64>(si)), static_cast<u64>(groupIndex));
            if (!present(sp, ctx, group)) return; // migrants: this group is away now (D-C24)
            int adults = rng.rangeInt(sp.group.x, sp.group.y);
            // Herds by sex and season: hinds with their calves, bachelor stags, a stag with his harem in the rut.
            std::vector<int> plan; // sex of each adult, females first (the leading hind)
            bool mothers = true;
            if (!sp.herds.empty()) {
                float total = 0;
                for (const auto& h : sp.herds) total += h.weight * h.season(ctx.season);
                float pickHerd = rng.uniform() * total;
                const SpeciesDef::HerdDef* herd = &sp.herds.back();
                for (const auto& h : sp.herds)
                    if ((pickHerd -= h.weight * h.season(ctx.season)) <= 0) {
                        herd = &h;
                        break;
                    }
                const int nf = rng.rangeInt(herd->female.x, herd->female.y), nm = rng.rangeInt(herd->male.x, herd->male.y);
                for (int k = 0; k < static_cast<int>(sp.sexes.size()); ++k)
                    if (sp.sexes[k].id == "female") plan.insert(plan.begin(), nf, k);
                    else plan.insert(plan.end(), nm, k);
                adults = nf + nm;
                mothers = nf > 0;
            }
            // At most one brood per group: babies or half-grown juveniles, then the first adult is the mother.
            Age brood = Age::Adult;
            const float roll = rng.uniform();
            if (roll < sp.ageDef(Age::Baby).chance) brood = Age::Baby;
            else if (roll < sp.ageDef(Age::Baby).chance + sp.ageDef(Age::Juvenile).chance) brood = Age::Juvenile;
            const int offspring = brood == Age::Adult || !mothers ? 0 : rng.rangeInt(sp.ageDef(brood).count.x, sp.ageDef(brood).count.y);
            entt::entity mother = entt::null;
            for (int i = 0; i < adults + offspring; ++i) {
                const Age age = i < adults ? Age::Adult : brood;
                int sex = 0;
                if (i < static_cast<int>(plan.size())) {
                    sex = plan[i];
                } else if (i == 0 && offspring > 0) {
                    for (int k = 0; k < static_cast<int>(sp.sexes.size()); ++k)
                        if (sp.sexes[k].id == "female") sex = k;
                } else {
                    float pick = rng.uniform(), acc = 0;
                    for (int k = 0; k < static_cast<int>(sp.sexes.size()); ++k) {
                        acc += sp.sexes[k].share;
                        if (pick <= acc) {
                            sex = k;
                            break;
                        }
                    }
                }
                const double spread = (sp.locomotor == Locomotor::Hopper ? 1.5 : 4.0) * (age == Age::Baby ? 0.4 : 1.0) * toV;
                dvec3 p = pos + dvec3(rng.range(-1, 1) * spread * (i > 0), 0, rng.range(-1, 1) * spread * (i > 0));
                const u64 seed = hashCombine(group, static_cast<u64>(i));
                const entt::entity e = spawn(reg, ctx, si, p, seed, group, age, sex);
                if (e == entt::null) continue;
                if (mother == entt::null) mother = e;
                else if (age == Age::Adult ? sp.group.y > 1 : sp.ageDef(age).follows) reg.get<Brain>(e).leader = mother;
            }
        };
        if (sp.pond || sp.sea) {
            // Banks of ponds and lakes: dry ground within a few meters of standing water.
            const int sites = rng.chance(sp.siteChance) ? rng.rangeInt(sp.spawnSites.x, sp.spawnSites.y) : 0;
            int groups = 0;
            for (int s = 0; s < sites * 3 && groups < sites; ++s) {
                dvec3 p = randomPoint();
                const auto cl = ctx.generator->climateAt(p.x, p.z);
                p.y = std::max(cl.height, cl.water) + 1.0; // the voxel searches below start at the ground there
                auto fits = [&](u8 kind) { return (sp.pond && ((sp.lake && kind == 2) || (sp.river && kind == 1))) || (sp.sea && kind == 0); };
                if (sp.sea) {
                    // The sea (D-C30): open water of the needed depth here, or (coast dwellers) the sea within reach.
                    const double depth = (cl.water - cl.height) * voxelSize_;
                    // Species bound to shore biomes (mangroves, D-C56) take the brackish water of the river mouth there too.
                    const bool biomeWater = !sp.biomes.empty() && sp.biomes.contains(ctx.generator->biomeName(cl.surfaceBiome));
                    bool sea = (cl.waterKind == 0 || biomeWater) && cl.water > cl.height && depth >= std::max(sp.school.minDepth, 0.3f);
                    for (int k = 0; k < 8 && !sea && sp.locomotor != Locomotor::Fish; ++k) {
                        const double a = k * PI / 4, r = sp.waterDistance * toV;
                        const auto c2 = ctx.generator->climateAt(p.x + std::cos(a) * r, p.z + std::sin(a) * r);
                        sea = (c2.waterKind == 0 || biomeWater) && c2.water > c2.height + 0.5f / voxelSize_;
                    }
                    if (!sea) continue;
                    const float temp = ctx.generator->seaTemperature(p.x, p.z); // warm-water species (D-C33)
                    if (temp < sp.seaTemp.x || temp > sp.seaTemp.y) continue;
                    if (!sp.biomes.empty() && !biomeWater) continue; // only in these biomes (mangroves, D-C56)
                    if (!sp.seaCharacters.empty()) { // kelp forest, reef ... (D-C45)
                        const int ch = ctx.generator->seaCharacter(p.x, p.z, 0.0f, static_cast<float>(cl.water - cl.height));
                        if (ch < 0 || ch >= ctx.generator->seaCharacterCount() ||
                            std::find(sp.seaCharacters.begin(), sp.seaCharacters.end(), ctx.generator->seaCharacterName(ch)) == sp.seaCharacters.end())
                            continue;
                    }
                }
                if (!sp.sea && (sp.tempMean.x > -99.0f || sp.tempMean.y < 99.0f)) {
                    // Freshwater climate (D-C57): the sea-level mean of the planet cooled by 6.5 deg C per km of height.
                    const double above = std::max(0.0, static_cast<double>(cl.height - ctx.generator->seaLevelVoxels()) * voxelSize_);
                    const float temp = ctx.generator->seaTemperature(p.x, p.z) - 0.0065f * static_cast<float>(above);
                    if (temp < sp.tempMean.x || temp > sp.tempMean.y) continue;
                }
                if (sp.needsTrees) {
                    dvec3 trunk;
                    if (!findTree(ctx, p, 14.0 * toV, rng.next(), trunk)) continue;
                }
                if (sp.sea) {
                } else if (!fits(cl.waterKind) && cl.water <= cl.height) {
                    // Not in a lake: is one close?
                    bool near = false;
                    for (int k = 0; k < 8 && !near; ++k) {
                        const double a = k * PI / 4, r = sp.waterDistance * toV;
                        const auto c2 = ctx.generator->climateAt(p.x + std::cos(a) * r, p.z + std::sin(a) * r);
                        near = fits(c2.waterKind) && c2.water > c2.height + 0.5f;
                    }
                    if (!near) continue;
                } else if (!fits(cl.waterKind)) {
                    continue;
                }
                dvec3 water;
                if (!findWater(ctx, p, sp.waterDistance * 2.0 * toV, water)) continue;
                if (sp.locomotor == Locomotor::Fish) { // schools: in the water itself (spawn finds open water)
                    spawnGroup(water, groups++);
                    continue;
                }
                if (sp.cliff > 0) {
                    // Colony on a steep coast (gannet, D-C51): dry ground at least `cliff` m above the sea close by.
                    bool top = false;
                    for (int k = 0; k < 24 && !top; ++k) {
                        const double a = rng.uniform() * 2 * PI, r = rng.range(2.0f, sp.waterDistance) * toV;
                        const dvec3 q = water + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
                        const auto cq = ctx.generator->climateAt(q.x, q.z, false);
                        if (cq.height < water.y + sp.cliff * toV || cq.water > cq.height) continue;
                        double g;
                        bool liquid = false;
                        if (!groundBelow(ctx, dvec3(q.x, cq.height + 4.0 * toV, q.z), 10.0 * toV, g, &liquid) || liquid) continue;
                        spawnGroup(dvec3(q.x, g, q.z), groups++);
                        top = true;
                    }
                    continue;
                }
                // Sit on the bank next to the water point (ground above the water level).
                dvec3 bank = p;
                bool ok = false;
                for (int k = 0; k < 12 && !ok; ++k) {
                    const double a = rng.uniform() * 2 * PI, r = rng.range(0.4f, 2.0f) * toV;
                    const dvec3 q = water + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
                    double g;
                    bool liquid = false;
                    if (groundBelow(ctx, q + dvec3(0, 2.0 * toV, 0), 4.0 * toV, g, &liquid) && !liquid && g > water.y - 1 && g < water.y + 1.5 * toV) {
                        bank = dvec3(q.x, g, q.z);
                        ok = true;
                    }
                }
                if (!ok) continue;
                spawnGroup(bank, groups++);
            }
            continue;
        }
        double perGroup = 0.5 * (sp.group.x + sp.group.y);
        for (const Age age : {Age::Baby, Age::Juvenile}) perGroup += sp.ageDef(age).chance * 0.5 * (sp.ageDef(age).count.x + sp.ageDef(age).count.y);
        const double expected = sp.density * densityScale * areaHa / perGroup;
        int groups = static_cast<int>(expected) + (rng.uniform() < expected - std::floor(expected) ? 1 : 0);
        for (int g = 0; g < groups; ++g) {
            dvec3 p = randomPoint();
            if (rng.uniform() > suitability(sp, ctx, p)) continue;
            const auto cl = ctx.generator->climateAt(p.x, p.z);
            if (cl.water > cl.height + 0.2f / voxelSize_) continue; // under water
            p.y = terrainHeight(ctx, dvec3(p.x, cl.height + 4.0 * toV, p.z));
            if (sp.needsTrees) {
                dvec3 trunk;
                if (!findTree(ctx, p, 14.0 * toV, rng.next(), trunk)) continue;
                if (sp.locomotor == Locomotor::Climber) p = dvec3(trunk.x, p.y, trunk.z) + dvec3(rng.range(-1.5f, 1.5f) * toV, 0, rng.range(-1.5f, 1.5f) * toV);
                p.y = terrainHeight(ctx, p + dvec3(0, 2.0 * toV, 0));
            }
            spawnGroup(p, g);
        }
    }
}

entt::entity CreatureSystem::spawn(entt::registry& reg, const CreatureContext& ctx, int si, dvec3 pos, u64 seed, u64 group, Age age,
                                   int sexIndex) {
    const SpeciesDef& sp = cfg_.species[si];
    const auto& bucket = modelBuckets_[si][sexIndex * 3 + static_cast<int>(age)];
    const auto& fallback = modelBuckets_[si][sexIndex * 3 + static_cast<int>(Age::Adult)];
    const auto& use = bucket.empty() ? fallback : bucket;
    if (use.empty()) return entt::null;
    const double toV = 1.0 / voxelSize_;
    // Settle on the ground (loaded voxels); creatures spawned far away use the generator height.
    double g;
    bool liquid = false;
    if (loaded(ctx, pos) && groundBelow(ctx, pos + dvec3(0, 3.0 * toV, 0), 8.0 * toV, g, &liquid)) pos.y = g;

    // Schools (D-C25): somewhere in open water near the point, deep enough for the fish.
    if (sp.locomotor == Locomotor::Fish) {
        dvec3 w;
        const double minDepth = age == Age::Baby ? 0.25 : sp.school.depth.x + 0.25;
        if (!loaded(ctx, pos) || !findOpenWater(ctx, pos, 10.0 * toV, minDepth, seed, dvec3(0), w)) return entt::null;
        pos = w;
    }
    // Heron chicks sit in a nest high in a tree near the water (without one: on the bank, like nests in the reeds).
    // Stork pairs share one nest on the highest top nearby (D-C36); their chicks sit in it.
    const bool topNest = sp.wades && sp.nestSite == "top";
    const bool nestling = sp.wades && age == Age::Baby;
    bool inTree = false;
    if ((nestling || topNest) && waterGroup_ != group) {
        waterGroup_ = group;
        groupWater_ = pos;
        groupInTree_ = topNest ? findNestTop(ctx, pos, sp.nestRadius * toV, group, groupWater_)
                               : findPerch(ctx, pos, 25.0 * toV, group, dvec3(0), groupWater_, sp.perchHeight);
    }
    if (nestling) {
        if (topNest && !groupInTree_) return entt::null; // no nest, no chicks
        inTree = groupInTree_;
        const double around = hashToFloat(hashCombine(seed, 15)) * 2 * PI;
        pos = groupWater_ + dvec3(std::cos(around), 0, std::sin(around)) * ((topNest ? 0.28 : 0.13) * toV);
        pos.y = groupWater_.y;
    }
    // Ant colonies (D-C38): one anthill per group, on a sunny spot nearby; no place, no colony.
    const bool mound = sp.locomotor == Locomotor::Swarm && sp.school.nest == "mound";
    if (mound) {
        if (moundGroup_ != group) {
            moundGroup_ = group;
            std::vector<dvec3> taken; // mounds of other colonies: one colony per hill
            for (auto [oe, oc, os] : reg.view<Creature, School>().each())
                if (oc.group != group && cfg_.species[oc.species].school.nest == "mound") taken.push_back(oc.home);
            groupHasMound_ = loaded(ctx, pos) && findMound(ctx, pos, group, taken, groupMound_, groupHill_);
        }
        if (!groupHasMound_) return entt::null;
        pos = groupMound_;
    }

    const entt::entity e = reg.create();
    auto& tr = reg.emplace<Transform>(e);
    tr.position = pos;
    tr.yaw = hashToFloat(hashCombine(seed, 3)) * 2 * PI;
    auto& c = reg.emplace<Creature>(e);
    c.species = static_cast<u16>(si);
    c.model = static_cast<u16>(use[hashCombine(seed, 7) % use.size()]);
    c.sexIndex = static_cast<u8>(sexIndex);
    c.male = sp.sexes[sexIndex].id == "male";
    c.age = bucket.empty() ? Age::Adult : age;
    c.young = c.age != Age::Adult;
    c.seed = seed;
    c.group = group;
    c.home = pos;
    auto& b = reg.emplace<Brain>(e);
    b.thinkIn = hashToFloat(hashCombine(seed, 5)) * 0.5f;
    auto& n = reg.emplace<Needs>(e);
    n.hunger = hashToFloat(hashCombine(seed, 8));
    n.fatigue = hashToFloat(hashCombine(seed, 9)) * 0.6f;
    n.wallow = hashToFloat(hashCombine(seed, 10)) * 0.8f;
    auto& per = reg.emplace<Perception>(e);
    per.senseIn = hashToFloat(hashCombine(seed, 6)) / cfg_.population.senseHz;
    auto& m = reg.emplace<Motion>(e);
    m.lastPos = pos;
    if (sp.mole.has) { // a mole (D-C40): starts in its tunnels at the home point
        auto& mo = reg.emplace<Mole>(e);
        mo.tunnel = pos;
        mo.heading = tr.yaw;
        mo.toNext = 0.5f + hashToFloat(hashCombine(seed, 0x301E)) * 1.5f;
        m.mode = Motion::Mode::Hidden;
    }
    if (liquid && !sp.wades) m.mode = Motion::Mode::Water;
    if (inTree) m.mode = Motion::Mode::Perch;
    if (topNest && groupInTree_) {
        m.nest = groupWater_;
        m.hasNest = true;
    }
    if (!sp.ledges.empty() && c.age != Age::Baby) settleAtBuilding(ctx, c, m, pos); // kestrels near a tower or ruin live at it (D-C44)
    if (sp.locomotor == Locomotor::Hopper && !sp.home.has()) m.hasWater = findWater(ctx, pos, sp.waterDistance * 2.0 * toV, m.water);
    if (sp.swims && waterGroup_ == group && glm::length(groupWater_ - pos) * voxelSize_ < 40.0) {
        m.hasWater = true;
        m.water = groupWater_;
    } else if (sp.swims) m.hasWater = findOpenWater(ctx, pos, sp.waterDistance * 3.0 * toV, sp.swimDepth, seed, dvec3(0), m.water) ||
                               findWater(ctx, pos, sp.waterDistance * 2.0 * toV, m.water);
    if (sp.swims && m.hasWater) {
        waterGroup_ = group;
        groupWater_ = m.water;
    }
    if (sp.swims && m.hasWater && !(c.age == Age::Baby && sp.ageDef(Age::Baby).nest)) { // starts afloat (chicks stay in the colony, D-C51); the spawn point on the bank stays its home (preening, resting)
        const double side = (hashToFloat(hashCombine(seed, 14)) - 0.5) * 1.2 * toV;
        dvec3 p = m.water + dvec3(side, 0, -side * 0.6);
        double surf, depth;
        if (!waterColumn(ctx, p, surf, depth) || depth < sp.swimDepth) p = m.water;
        m.mode = Motion::Mode::Water;
        tr.position = dvec3(p.x, m.water.y - sp.draft * sp.ageScale(c.age) * toV, p.z);
        m.lastPos = tr.position;
    }
    if (mound) {
        // An ant colony (D-C38): the creature sits at the mound; members inside, on the dome and on the roads.
        auto& s = reg.emplace<School>(e);
        Rng rng(hashCombine(seed, 0xA27));
        c.home = pos;
        m.hasNest = true;
        m.nest = pos;
        s.voxelMound = groupHill_.x > 0; // a worldgen anthill: no prop
        const int hill = anthillModel(si, pos);
        s.moundR = s.voxelMound ? groupHill_.x : hill >= 0 ? models_[si][hill].propSize.x : 0.7f;
        s.moundH = s.voxelMound ? groupHill_.y : hill >= 0 ? models_[si][hill].propSize.y : 0.6f;
        moundSurface(ctx, pos, s);
        if (age == Age::Adult) buildTrails(ctx, sp, pos, group, s);
        const int n = std::clamp(static_cast<int>(static_cast<float>(rng.rangeInt(sp.school.size.x, sp.school.size.y)) * (age == Age::Baby ? sp.school.fry : 1.0f)), 1, 40);
        for (int i = 0; i < n; ++i) {
            SchoolFish f;
            f.size = rng.range(0.8f, 1.2f); // workers differ a lot in size
            f.phase = rng.range(0.0f, 6.28f);
            f.slot.x = rng.range(0.0f, 6.28f); // heading on the dome
            f.along = std::sqrt(rng.uniform()) * s.moundR * 0.8f;
            f.angle = rng.range(0.0f, 6.28f);
            f.pos = pos + dvec3(std::cos(f.angle) * f.along, s.moundH * (1.0f - f.along / s.moundR), std::sin(f.angle) * f.along) * toV; // placed properly in the first frame
            f.stay = rng.range(0.0f, 20.0f);
            if (!s.trails.empty() && rng.chance(0.55f)) { // already on the roads, spread out
                f.task = SchoolFish::Task::OnTrail;
                f.trail = rng.rangeInt(0, static_cast<int>(s.trails.size()) - 1);
                f.along = rng.uniform() * static_cast<float>((s.trails[static_cast<size_t>(f.trail)].pts.size() - 1) * 0.25);
                f.back = rng.chance(0.5f);
                f.load = f.back && rng.chance(0.6f);
                f.stay = 0;
                f.pos = s.trails[static_cast<size_t>(f.trail)].pts[static_cast<size_t>(f.along / 0.25f)];
            } else if (rng.chance(0.3f)) f.task = SchoolFish::Task::InNest;
            s.fish.push_back(f);
        }
    } else if (sp.locomotor == Locomotor::Swarm) {
        // A swarm in the air (D-C26): members around a center at its height above the ground.
        auto& s = reg.emplace<School>(e);
        Rng rng(hashCombine(seed, 0xB47));
        const vec2 hr = age == Age::Baby ? sp.school.babyHeight : sp.school.height;
        s.depth = rng.range(hr.x, hr.y); // here: height above the ground (m)
        const double groundY = terrainHeight(ctx, pos + dvec3(0, 2.0 * toV, 0));
        tr.position.y = groundY + s.depth * toV;
        c.home = tr.position;
        // Flower visitors (D-C27): the nest, a hole in a nearby trunk or in the ground; young bees start in front of it.
        if (sp.school.nest == "tree" && !findTreeNest(ctx, pos, seed, c.home)) c.home = dvec3(pos.x, groundY + 0.03 * toV, pos.z);
        if (sp.school.nest == "ground") c.home = dvec3(pos.x, groundY + 0.03 * toV, pos.z);
        if (!sp.school.nest.empty() && age == Age::Baby) tr.position = c.home + dvec3(0, 0.3 * toV, 0);
        m.lastPos = tr.position;
        const int n = std::clamp(static_cast<int>(static_cast<float>(rng.rangeInt(sp.school.size.x, sp.school.size.y)) * (age == Age::Baby ? sp.school.fry : 1.0f)), 1, 40);
        for (int i = 0; i < n; ++i) {
            SchoolFish f;
            f.slot = n == 1 ? vec3(0) : vec3(rng.range(-1, 1), rng.range(-0.4f, 0.4f), rng.range(-1, 1)) * sp.school.radius;
            if (sp.school.trips.y > 0) f.trips = rng.rangeInt(sp.school.trips.x, sp.school.trips.y);
            f.pos = tr.position + dvec3(f.slot) * toV;
            f.phase = rng.range(0.0f, 6.28f);
            f.size = rng.range(0.9f, 1.1f);
            s.fish.push_back(f);
        }
    }
    if (sp.locomotor == Locomotor::Fish) {
        // The school below the surface point, its fish in an elongated cloud around the center.
        auto& s = reg.emplace<School>(e);
        double surf = pos.y, bottom = pos.y - 1.0 * toV;
        fishColumn(ctx, dvec3(pos.x, pos.y - 0.5, pos.z), surf, bottom);
        Rng rng(hashCombine(seed, 0xF15));
        const float avail = static_cast<float>((surf - bottom) * voxelSize_) - 0.15f;
        const vec2 range = age == Age::Baby && !sp.sea ? vec2(0.1f, 0.35f) : sp.school.depth;
        s.depth = std::clamp(rng.range(range.x, range.y), 0.08f, std::max(avail, 0.08f));
        s.surface = surf;
        s.bottom = bottom;
        tr.position.y = sp.school.bottom ? bottom + s.depth * toV : surf - s.depth * toV; // bottom dwellers: above the floor (D-C32)
        c.home = tr.position;
        m.mode = Motion::Mode::Water;
        m.lastPos = tr.position;
        const int n = std::clamp(static_cast<int>(static_cast<float>(rng.rangeInt(sp.school.size.x, sp.school.size.y)) * (age == Age::Baby ? sp.school.fry : 1.0f)), 1, 40);
        const float r = sp.school.radius * (age == Age::Baby ? 0.5f : age == Age::Juvenile ? 0.8f : 1.0f);
        for (int i = 0; i < n; ++i) {
            SchoolFish f;
            f.slot = n == 1 ? vec3(0) : vec3(rng.range(-1, 1), rng.range(-0.3f, 0.3f), rng.range(-1.4f, 1.4f)) * r;
            f.pos = tr.position + dvec3(f.slot) * toV;
            f.yaw = tr.yaw;
            f.phase = rng.range(0.0f, 6.28f);
            f.size = rng.range(0.85f, 1.15f);
            f.breathIn = rng.range(0.0f, sp.school.breathe.y); // air-breathers surface one after another (D-C30)
            s.fish.push_back(f);
        }
    }
    if (sp.home.has()) reg.emplace<Home>(e);
    if (sp.needsTrees || sp.locomotor == Locomotor::Climber) m.hasTree = findTree(ctx, pos, 14.0 * toV, seed, m.tree);
    reg.emplace<CreatureAnim>(e);
    reg.emplace<audio::SoundEmitter>(e).active = false;
    if (sp.locomotor == Locomotor::Walker || sp.locomotor == Locomotor::Climber) {
        auto& body = reg.emplace<CharacterBody>(e);
        const float scale = sp.ageScale(c.age);
        body.halfWidth = sp.colliderWidth * scale * 0.5 * toV;
        body.height = sp.colliderHeight * scale * toV;
        body.stepHeight = std::max(1.0, std::floor(sp.stepHeight * toV));
        body.position = pos;
        auto& loco = reg.emplace<Locomotion>(e);
        loco.mode = Locomotion::Mode::Kinematic;
        loco.jumpHeight = sp.jumpHeight * scale;
        loco.accelGround = 6.0f;
    }
    return e;
}

int CreatureSystem::spawnNear(entt::registry& reg, const CreatureContext& ctx, const std::string& id, int count, dvec3 pos, double distance,
                               float yaw, int age) {
    const int si = cfg_.find(id);
    if (si < 0) throw std::runtime_error("Unbekannte Tierart: " + id);
    const SpeciesDef& sp = cfg_.species[si];
    const double toV = 1.0 / voxelSize_;
    int placed = 0;
    Rng rng(hashCombine(static_cast<u64>(ctx.time * 1000), static_cast<u64>(si)));
    const u64 group = rng.next();
    for (int i = 0; i < count * 4 && placed < count; ++i) {
        double a = rng.uniform() * 2 * PI, r = rng.range(3.0f, 10.0f) * toV;
        if (distance > 0) {
            // In front of the viewer: forward = (sin yaw, -cos yaw) in x/z, i.e. angle yaw - pi/2.
            a = yaw - PI * 0.5 + rng.range(-0.45f, 0.45f);
            r = rng.range(0.6f, 1.0f) * distance * toV;
        }
        dvec3 p = pos + dvec3(std::cos(a) * r, 0, std::sin(a) * r);
        double seaSurface = 0;
        bool seaWater = false;
        if (sp.pond || sp.sea) {
            dvec3 w;
            if (findWater(ctx, pos, 20.0 * toV, w)) {
                p = w + dvec3(std::cos(a) * toV, 0, std::sin(a) * toV);
                seaWater = sp.sea && sp.locomotor == Locomotor::Fish;
                seaSurface = w.y;
            }
        }
        // In view: the ground from hip height (not onto a roof or a well in front of the viewer).
        p.y = terrainHeight(ctx, p + dvec3(0, (distance > 0 ? 0.8 : 4.0) * toV, 0));
        if (seaWater) // the sea: where asked, just below the surface (the floor may lie outside the loaded box)
            p = dvec3(pos.x + std::cos(a) * r, seaSurface - 1.5 * toV, pos.z + std::sin(a) * r);
        if (!sp.pond && !sp.sea) {
            // Land animals not into water (puddles, lakes).
            double g;
            bool liquid = false;
            if (loaded(ctx, p) && groundBelow(ctx, p + dvec3(0, 3.0 * toV, 0), 8.0 * toV, g, &liquid) && liquid) continue;
        }
        const int sex = rng.rangeInt(0, static_cast<int>(sp.sexes.size()) - 1);
        const float roll = rng.uniform();
        const Age stage = age >= 0 ? static_cast<Age>(age) : roll < 0.2f ? Age::Baby : roll < 0.4f ? Age::Juvenile : Age::Adult;
        if (spawn(reg, ctx, si, p, rng.next(), group, stage, sex) != entt::null) ++placed;
    }
    return placed;
}

// ---------------------------------------------------------------------------------------------------------------
// Perception
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::sense(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    // Winter coat (species with `appearance.winter`): from late autumn to early spring, some change earlier than others.
    // Antlers (D-C23): cast, growing in velvet, rubbed clean, as a model of the same animal in the coat it wears.
    {
        const auto& ms = models_[c.species];
        int worn = c.model;
        if (const int twin = ms[c.model].twin; twin >= 0) {
            const float fromMidwinter = std::min(ctx.season, 1.0f - ctx.season);
            if (fromMidwinter < 0.19f + 0.05f * hashToFloat(hashCombine(c.seed, 21))) worn = twin;
        }
        if (sp.antlers.has)
            if (const int stage = sp.antlers.stageAt(ctx.season, hashToFloat(hashCombine(c.seed, 23))); stage > 0 && ms[worn].antlers[stage - 1] >= 0)
                worn = ms[worn].antlers[stage - 1];
        reg.get<Creature>(e).coat = worn == c.model ? -1 : worn;
    }
    if (sp.migrates() && !present(sp, ctx, c.group)) {
        auto& mo = reg.get<Motion>(e);
        if (mo.departing == 0 && !mo.inHome && mo.mode != Motion::Mode::Hidden) {
            mo.departing = 1;
            ++departures_;
        }
    }
    const auto& tr = reg.get<Transform>(e);
    auto& per = reg.get<Perception>(e);
    auto& m = reg.get<Motion>(e);
    const float senseDt = 1.0f / cfg_.population.senseHz;

    // The player as a threat: distance scaled by how much noise and how visible (sneaking, light, cover).
    const dvec3 d = (ctx.player - tr.position) * static_cast<double>(voxelSize_);
    const float dist = ignorePlayer ? 1e9f : static_cast<float>(glm::length(d));
    const float speed = static_cast<float>(glm::length(dvec2(ctx.playerVelocity.x, ctx.playerVelocity.z))) * voxelSize_;
    float noise = ctx.playerSneaking ? 0.45f : (speed < 0.3f ? 0.6f : (speed > 5.5f ? 1.35f : 1.0f));
    noise *= std::sqrt(sp.hearing);
    const float light = glm::mix(sp.nightVision, 1.0f, ctx.daylight);
    float k = noise * (0.35f + 0.65f * light);
    float threat = 0.0f;
    per.threatVisible = false;
    if (dist < sp.alertDistance * k * 1.2f) {
        // Cover: a ray from the eyes to the player's head; hidden players are only heard.
        const dvec3 eye = tr.position + dvec3(0, model(c).eyeHeight / voxelSize_, 0);
        const dvec3 head = ctx.player + dvec3(0, 1.5 / voxelSize_, 0);
        const dvec3 dir = head - eye;
        const double len = glm::length(dir);
        bool visible = true;
        if (len > 1.0 && sp.school.nest != "mound") { // ants feel the steps through the ground (D-C38)
            const auto hit = ctx.world->raycast(eye, dir / len, len - 2.0);
            visible = !hit.has_value();
        }
        per.threatVisible = visible;
        if (!visible) k *= 0.55f;
        const float alert = sp.alertDistance * k, flee = sp.fleeDistance * k;
        threat = std::clamp((alert - dist) / std::max(alert - flee, 0.01f), 0.0f, 1.0f);
    }
    per.threat = threat;
    per.threatDistance = dist;
    per.threatPos = ctx.player;
    per.threatSpecies = -1;
    senseCreatures(reg, ctx, e, light); // predators may replace the player as the main threat; hunters pick prey
    if (sp.habituate > 0) {
        // Habituation: a danger that keeps still and comes no closer (a standing player, a resting fox) is feared less
        // and less; as soon as it moves or approaches, the fear is back within half a second.
        float srcSpeed = speed;
        if (per.threatSpecies >= 0)
            for (const Neighbor& n : neighbors_)
                if (n.pos == per.threatPos) srcSpeed = n.speed;
        // A switch between sources (player, fox) is not an approach.
        const bool same = per.threatSpecies == per.lastThreatSpecies;
        const bool calm = srcSpeed < 0.3f && (!same || per.threatDistance >= per.lastPlayerDistance - 0.05f);
        per.lastThreatSpecies = per.threatSpecies;
        per.habit = calm ? std::min(1.0f, per.habit + senseDt / sp.habituate) : std::max(0.0f, per.habit - senseDt * 2.0f);
        per.threat *= 1.0f - 0.8f * per.habit;
        per.predator *= 1.0f - 0.8f * per.habit;
        per.lastPlayerDistance = per.threatDistance;
    }
    // Mobbed by crows or jays: every pass adds up until it has enough and leaves.
    per.harass = std::max(0.0f, per.harass - 0.05f * senseDt);
    if (per.harass > per.threat) {
        per.threat = per.harass;
        per.threatPos = per.harassPos;
    }
    if (m.mode == Motion::Mode::Hidden) {
        per.threat *= 0.3f; // dived frogs feel safe
        per.predator *= 0.3f;
    }
    threat = per.threat;
    per.sensed = threat;
    per.alarm = std::max(per.alarm * std::exp(-senseDt / 7.0f), threat);
    // Warning calls of other animals (D-C12): raise the alarm, look where the caller looks (no flight by themselves).
    per.heard = 0.0f;
    for (const AlarmCall& call : calls_) {
        if (call.e == e) continue;
        const float d = static_cast<float>(glm::length(call.pos - tr.position) * voxelSize_);
        const float h = 1.0f - d / call.range;
        if (h <= per.heard) continue;
        per.heard = h;
        if (per.threat < 0.05f) per.threatPos = call.danger;
    }
    if (sp.heardAlarm > 0 && per.heard > 0 && m.mode != Motion::Mode::Hidden) {
        const float raised = per.heard * sp.heardAlarm;
        if (raised > per.alarm + 0.05f) ++warnHeard_;
        per.alarm = std::max(per.alarm, raised);
    }

    const auto cl = ctx.generator->climateAt(tr.position.x, tr.position.z);
    per.temperature = cl.temperature;
    if (sp.swims || sp.locomotor == Locomotor::Hopper) checkIce(ctx, sp, tr.position, m, senseDt);
    if (m.mode == Motion::Mode::Water || m.mode == Motion::Mode::Hidden) per.nearWater = 1.0f;
    else if (m.hasWater)
        per.nearWater = 1.0f - std::clamp(static_cast<float>(glm::length(m.water - tr.position) * voxelSize_) / sp.waterDistance, 0.0f, 1.0f);
    else per.nearWater = 0.0f;
    if (sp.mudDistance > 0) {
        if (!m.mudSearched) {
            // The group wallows together: members use the leader's wallow (the leader searches around its home).
            const entt::entity lead = reg.get<Brain>(e).leader;
            const dvec3 from = (lead != entt::null && reg.valid(lead) && reg.all_of<Creature>(lead)) ? reg.get<Creature>(lead).home : c.home;
            m.mudSearched = findMud(ctx, from, sp.mudDistance / voxelSize_, m.hasMud, m.mud);
        }
        per.nearMud = m.hasMud ? 1.0f - std::clamp(static_cast<float>(glm::length(dvec2(m.mud.x - tr.position.x, m.mud.z - tr.position.z)) * voxelSize_) / sp.mudDistance, 0.0f, 1.0f) : 0.0f;
    }
    if (sp.home.has()) updateHome(reg, ctx, e);
    // Slowly varying personal mood (0..1).
    const double ph = hashToFloat(c.seed) * 100.0;
    per.random = 0.5f + 0.3f * static_cast<float>(std::sin(ctx.time * 0.05 + ph)) + 0.2f * static_cast<float>(std::sin(ctx.time * 0.13 + ph * 1.7));
}

float CreatureSystem::input(entt::registry& reg, const CreatureContext& ctx, entt::entity e, Input in) const {
    const auto& c = reg.get<Creature>(e);
    const auto& per = reg.get<Perception>(e);
    const auto& n = reg.get<Needs>(e);
    const auto& m = reg.get<Motion>(e);
    switch (in) {
    case Input::Threat: return per.threat;
    case Input::Alarm: return per.alarm;
    case Input::Hunger: return n.hunger;
    case Input::Fatigue: return n.fatigue;
    case Input::Daylight: return ctx.daylight;
    case Input::Rain: return ctx.rain;
    case Input::Temperature: return per.temperature;
    case Input::InWater: return (m.mode == Motion::Mode::Water || m.mode == Motion::Mode::Hidden) ? 1.0f : 0.0f;
    case Input::NearWater: return per.nearWater;
    case Input::OnTree: return (m.mode == Motion::Mode::Climb || m.mode == Motion::Mode::Perch) ? 1.0f : 0.0f;
    case Input::OnGround: return m.mode == Motion::Mode::Ground ? 1.0f : 0.0f;
    case Input::GroupDistance: {
        const auto& b = reg.get<Brain>(e);
        if (b.leader == entt::null || !reg.valid(b.leader)) return 0.0f;
        const double d = glm::length(reg.get<Transform>(b.leader).position - reg.get<Transform>(e).position) * voxelSize_;
        const float follow = std::max(3.0f, cfg_.species[c.species].homeRadius * 0.25f);
        return std::clamp(static_cast<float>(d) / follow, 0.0f, 1.0f);
    }
    case Input::Young: return c.young ? 1.0f : 0.0f;
    case Input::Male: return c.male ? 1.0f : 0.0f;
    case Input::Random: return per.random;
    case Input::Hour: return ctx.hour;
    case Input::NearMud: return per.nearMud;
    case Input::WallowNeed: return n.wallow;
    case Input::Prey: return per.preyScore;
    case Input::Predator: return per.predator;
    case Input::HeardAlarm: return per.heard;
    case Input::Season: return ctx.season;
    case Input::Raptor: return per.mobScore;
    case Input::Carrion: return per.carrion;
    case Input::Rival: return reg.get<Brain>(e).sparPause > 0 ? 0.0f : per.rivalScore;
    default: return 0.0f;
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Decisions (utility AI)
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::senseCreatures(entt::registry& reg, const CreatureContext& ctx, entt::entity e, float light) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    const auto& tr = reg.get<Transform>(e);
    auto& per = reg.get<Perception>(e);
    const auto& m = reg.get<Motion>(e);
    per.predator = 0.0f;
    const entt::entity previousPrey = per.prey;
    per.prey = entt::null;
    per.preyScore = 0.0f;
    per.preyDistance = 1e9f;
    // Rivals: the nearest grown male of the own species, for males that spar.
    per.rival = entt::null;
    per.rivalScore = 0.0f;
    if (c.male && c.age == Age::Adult && std::any_of(sp.actions.begin(), sp.actions.end(), [](const ActionDef& a) { return a.type == ActionType::Spar; }))
        for (const Neighbor& n : neighbors_) {
            if (n.e == e || n.species != c.species || !n.male || n.age != Age::Adult) continue;
            const float score = 1.0f - static_cast<float>(glm::length(n.pos - tr.position)) * voxelSize_ / 35.0f;
            if (score > per.rivalScore) {
                per.rivalScore = score;
                per.rival = n.e;
            }
        }
    // Mobbing: owls and birds of prey in view of the flock.
    per.mob = entt::null;
    per.mobScore = 0.0f;
    if (!sp.mobs.empty() && c.age != Age::Baby)
        for (const Neighbor& n : neighbors_) {
            if (n.mode == Motion::Mode::Hidden || n.age == Age::Baby || std::find(sp.mobs.begin(), sp.mobs.end(), n.species) == sp.mobs.end()) continue;
            const float score = (1.0f - static_cast<float>(glm::length(n.pos - tr.position)) * voxelSize_ / 45.0f) * (n.mode == Motion::Mode::Air ? 0.6f : 1.0f);
            if (score > per.mobScore) {
                per.mobScore = score;
                per.mob = n.e;
            }
        }
    per.carrion = 0.0f;
    if (sp.scavenges)
        for (const Remains& r : remains_) {
            const float score = r.wait > 0 ? 0.0f : 1.0f - static_cast<float>(glm::length(r.pos - tr.position)) * voxelSize_ / 80.0f;
            if (score > per.carrion) {
                per.carrion = score;
                per.carrionPos = r.pos;
            }
        }
    if (sp.predators.empty() && !sp.diet.hunts()) return;
    const dvec3 eye = tr.position + dvec3(0, model(c).eyeHeight / voxelSize_, 0);
    auto visible = [&](dvec3 target) {
        const dvec3 dir = target - eye;
        const double len = glm::length(dir);
        return len <= 2.0 || !ctx.world->raycast(eye, dir / len, len - 2.0).has_value();
    };
    // Predators: rated like the player; a stalking predator is quiet, a running one loud.
    for (const Neighbor& n : neighbors_) {
        if (n.e == e || std::find(sp.predators.begin(), sp.predators.end(), n.species) == sp.predators.end()) continue;
        if (n.age == Age::Baby) continue; // cubs do not hunt
        const float dist = static_cast<float>(glm::length(n.pos - tr.position) * voxelSize_);
        float k = (n.speed < 0.3f ? 0.5f : (n.speed < 1.0f ? 0.6f : (n.speed > 4.0f ? 1.35f : 1.0f))) * std::sqrt(sp.hearing) * (0.35f + 0.65f * light);
        if (dist > sp.alertDistance * k * 1.2f) continue;
        if (!visible(n.pos + dvec3(0, n.eyeHeight / voxelSize_, 0))) k *= 0.55f;
        if (cfg_.species[n.species].locomotor == Locomotor::Bird) k *= 0.6f; // owls fly silently
        k *= cfg_.species[n.species].diet.stealth;
        const float alert = sp.alertDistance * k, flee = sp.fleeDistance * k;
        float t = std::clamp((alert - dist) / std::max(alert - flee, 0.01f), 0.0f, 1.0f);
        // Up a tree or on a perch, a ground hunter is only watched (squirrels scold it from above).
        if (cfg_.species[n.species].locomotor == Locomotor::Walker && m.mode != Motion::Mode::Ground && m.mode != Motion::Mode::Water) t *= 0.4f;
        if (cfg_.species[n.species].locomotor == Locomotor::Walker && sp.swims && m.mode == Motion::Mode::Water) t *= 0.6f; // safer afloat
        if (cfg_.species[n.species].locomotor == Locomotor::Fish && m.mode == Motion::Mode::Ground) t *= 0.35f; // ashore, out of reach of orca and shark (D-C52)
        per.predator = std::max(per.predator, t);
        if (t > per.threat) {
            per.threat = t;
            per.threatDistance = dist;
            per.threatPos = n.pos;
            per.threatSpecies = n.species;
        }
    }
    // Prey: preference x closeness; only reachable prey (walkers: on the ground, birds of prey: on the ground too).
    if (!sp.diet.hunts() || c.age == Age::Baby) return;
    const float range = sp.diet.huntRange * (0.35f + 0.65f * glm::mix(sp.nightVision, 1.0f, ctx.daylight));
    float best = 0.0f;
    for (const Neighbor& n : neighbors_) {
        if (n.e == e) continue;
        const auto it = std::find_if(sp.diet.prey.begin(), sp.diet.prey.end(), [&](const auto& p) { return p.first == n.species; });
        if (n.curled) continue; // a ball of spines
        if (sp.wades && cfg_.species[n.species].locomotor == Locomotor::Fish) { // herons: only fish in reach of the beak
            const auto* s = reg.try_get<School>(n.e);
            if (!s || s->depth > 0.45f) continue;
        }
        if (it == sp.diet.prey.end()) continue;
        if (sp.diet.plunges()) { // gannet (D-C51): schools in the water down to the depth of a plunge
            const auto* s = reg.try_get<School>(n.e);
            if (!s || n.mode != Motion::Mode::Water || s->depth > sp.diet.dive) continue;
        } else if (sp.locomotor == Locomotor::Fish ? n.mode != Motion::Mode::Water // sea hunters (D-C47): only what swims
                                            : (n.mode != Motion::Mode::Ground && !((sp.wades || sp.locomotor == Locomotor::Swimmer) && n.mode == Motion::Mode::Water))) continue;
        const float dist = static_cast<float>(glm::length(n.pos - tr.position) * voxelSize_);
        if (dist > range) continue;
        float score = it->second * (1.0f - dist / range);
        if (n.e == previousPrey) score *= 1.5f; // keep the chosen prey
        // Seen, or heard rustling in the grass close by (small prey hides below the blades).
        if (score > best && (m.mode == Motion::Mode::Air || dist < range * 0.4f || visible(n.pos + dvec3(0, n.eyeHeight / voxelSize_, 0)))) {
            best = score;
            per.prey = n.e;
            per.preyDistance = dist;
        }
    }
    per.preyScore = std::min(best, 1.0f);
    if (sp.diet.pack) {
        // Pack hunt (D-C29): the pack's prey becomes everyone's; a member that is hunting on its own starts one.
        PackHunt& pk = packs_[c.group];
        const bool shared = pk.prey != entt::null && reg.valid(pk.prey) && !reg.get<Creature>(pk.prey).caught;
        const auto& b = reg.get<Brain>(e);
        const bool hunting = b.action >= 0 && sp.actions[b.action].type == ActionType::Hunt && b.huntPause <= 0;
        if (shared) {
            const float dist = static_cast<float>(glm::length(reg.get<Transform>(pk.prey).position - tr.position) * voxelSize_);
            if (per.prey == pk.prey) pk.seen = 0;
            if (dist < range * 3.0f) {
                per.prey = pk.prey;
                per.preyDistance = dist;
                per.preyScore = std::max(per.preyScore, 0.9f);
            }
        } else if (hunting && per.prey != entt::null) {
            pk.prey = per.prey;
            pk.seen = 0;
            pk.stalk = 0;
            pk.rushing = false;
        }
        // A fresh kill: the hungry come to eat.
        if (!shared && pk.killAge < sp.diet.eatSeconds && reg.get<Needs>(e).hunger > 0.25f) per.preyScore = 1.0f;
    }
}

bool CreatureSystem::takeFish(entt::registry& reg, entt::entity school, dvec3 near) {
    auto* s = reg.try_get<School>(school);
    auto& c = reg.get<Creature>(school);
    if (!s || c.caught || s->fish.empty()) return false;
    size_t best = 0;
    for (size_t i = 1; i < s->fish.size(); ++i)
        if (glm::length(s->fish[i].pos - near) < glm::length(s->fish[best].pos - near)) best = i;
    s->fish.erase(s->fish.begin() + static_cast<long>(best));
    ++fishTaken_;
    if (s->fish.empty()) {
        c.caught = true;
        caught_.push_back(school);
    }
    reg.get<Perception>(school).alarm = 1.0f; // the others scatter
    return true;
}

void CreatureSystem::catchPrey(entt::registry& reg, entt::entity hunter, entt::entity prey, const dvec3* at) {
    auto& pc = reg.get<Creature>(prey);
    if (pc.caught) return;
    if (reg.all_of<School>(prey)) {
        takeFish(reg, prey, at ? *at : reg.get<Transform>(hunter).position); // one fish of the school (D-C25)
    } else {
        pc.caught = true;
        caught_.push_back(prey);
    }
    const SpeciesDef& hs = cfg_.species[reg.get<Creature>(hunter).species];
    const SpeciesDef& ps = cfg_.species[pc.species];
    auto& n = reg.get<Needs>(hunter);
    n.hunger = std::max(0.0f, n.hunger - hs.diet.satiety);
    auto& b = reg.get<Brain>(hunter);
    b.eatIn = hs.diet.eatSeconds;
    b.rushTime = 0;
    auto cc = std::find_if(catchCounts_.begin(), catchCounts_.end(), [&](const CatchCount& x) { return x.hunter == hs.id && x.prey == ps.id; });
    if (cc == catchCounts_.end()) cc = catchCounts_.insert(catchCounts_.end(), CatchCount{hs.id, ps.id, 0});
    ++cc->count;
    if (hs.sounds.contains("catch")) playSound(reg, hunter, "catch");
    if (hs.diet.pack) { // the pack eats at the kill (D-C29)
        PackHunt& pk = packs_[reg.get<Creature>(hunter).group];
        pk.prey = entt::null;
        pk.rushing = false;
        pk.kill = reg.get<Transform>(prey).position;
        pk.killAge = 0;
        ++packKills_;
    }
    if (ps.body != "cricket" && ps.locomotor != Locomotor::Fish) remains_.push_back({reg.get<Transform>(prey).position, hs.diet.eatSeconds + 3.0f, 240.0f});
    if (onCatch) onCatch(hs, ps, reg.get<Transform>(prey).position);
    // The prey's group saw it: everyone nearby panics.
    for (auto [o, oc, op] : reg.view<Creature, Perception>().each())
        if (o != prey && oc.group == pc.group) op.alarm = 1.0f;
}

void CreatureSystem::think(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& b = reg.get<Brain>(e);
    const auto& m = reg.get<Motion>(e);
    const auto& per = reg.get<Perception>(e);
    // A catch is eaten up unless danger comes.
    if (b.eatIn > 0 && b.action >= 0 && sp.actions[b.action].type == ActionType::Hunt && per.threat < 0.5f) return;
    if (b.action < 0 || sp.actions[b.action].type != ActionType::Hunt) b.eatIn = 0;
    int best = -1;
    float bestScore = 0.0f;
    for (int i = 0; i < static_cast<int>(sp.actions.size()); ++i) {
        const ActionDef& a = sp.actions[i];
        // Applicability.
        bool ok = true;
        if (a.type == ActionType::Climb) ok = sp.locomotor == Locomotor::Climber && m.hasTree;
        if (a.type == ActionType::Perch) ok = sp.locomotor == Locomotor::Bird;
        if (a.type == ActionType::Hunt)
            ok = sp.diet.hunts() && c.age != Age::Baby && (b.eatIn > 0 || b.huntPause <= 0) && (b.eatIn > 0 || (per.prey != entt::null && reg.valid(per.prey))) &&
                 (sp.locomotor == Locomotor::Walker || sp.locomotor == Locomotor::Bird || sp.locomotor == Locomotor::Swimmer || sp.locomotor == Locomotor::Fish);
        if (a.type == ActionType::Mob) ok = b.huntPause <= 0 && per.mob != entt::null && reg.valid(per.mob);
        if (a.type == ActionType::Spar) ok = b.sparPause <= 0 && per.rival != entt::null && reg.valid(per.rival) && sp.locomotor == Locomotor::Walker;
        if (a.type == ActionType::Wallow) ok = m.hasMud && sp.locomotor == Locomotor::Walker;
        if (a.type == ActionType::Follow) ok = b.leader != entt::null && reg.valid(b.leader) && b.leader != e;
        if (a.water && (sp.locomotor == Locomotor::Hopper || sp.swims) && a.type != ActionType::Flee) ok = m.hasWater || m.mode == Motion::Mode::Water;
        if (c.age < a.minAge || c.age > a.maxAge) ok = false;
        if (a.type == ActionType::Dig) ok = ok && sp.mole.has;
        float s = ok ? a.weight : 0.0f;
        for (const auto& [in, curve] : a.considerations) {
            if (s <= 0.0f) break;
            s *= curve(input(reg, ctx, e, in));
        }
        if (b.cooldown[i] > 0.0f && a.type != ActionType::Flee && a.type != ActionType::Alert) s *= 0.25f; // danger never cools down
        if (i == b.action) s *= b.actionTime < b.actionDuration ? 1.3f : 0.5f; // commit, then let go
        s *= 0.94f + 0.12f * hashToFloat(hashCombine(c.seed, static_cast<u64>(ctx.time * 3.0) * 31 + i));
        b.score[i] = s;
        if (s > bestScore) {
            bestScore = s;
            best = i;
        }
    }
    if (best < 0) best = 0;
    if (best != b.action) startAction(reg, ctx, e, best);
    else if (b.actionTime >= b.actionDuration) {
        // Same action again: new duration and target.
        startAction(reg, ctx, e, best);
    }
}

int CreatureSystem::forceAction(entt::registry& reg, const CreatureContext& ctx, const std::string& actionId, const std::string& species,
                                float seconds) {
    int n = 0;
    for (auto [e, c, b] : reg.view<Creature, Brain>().each()) {
        const SpeciesDef& sp = cfg_.species[c.species];
        if (!species.empty() && sp.id != species) continue;
        for (int i = 0; i < static_cast<int>(sp.actions.size()); ++i)
            if (sp.actions[i].id == actionId) {
                if (sp.actions[i].type == ActionType::Wallow) reg.get<Needs>(e).wallow = 1.0f;
                startAction(reg, ctx, e, i);
                b.actionDuration = seconds;
                b.forced = seconds;
                ++n;
                break;
            }
    }
    return n;
}

void CreatureSystem::startAction(entt::registry& reg, const CreatureContext& ctx, entt::entity e, int action) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    auto& b = reg.get<Brain>(e);
    if (b.action >= 0 && b.action != action) b.cooldown[b.action] = 6.0f;
    const ActionDef& a = sp.actions[action];
    const bool repeat = b.action == action;
    b.action = action;
    b.actionTime = 0;
    Rng rng(hashCombine(c.seed, static_cast<u64>(ctx.time * 1000.0)));
    b.actionDuration = rng.range(a.duration.x, a.duration.y);
    if (!repeat || a.type == ActionType::Flee) b.hasTarget = false;
    if (!repeat) reg.get<Motion>(e).sliding = false;
    if (!repeat) b.rushTime = 0;
    b.pauseIn = a.type == ActionType::Hunt && sp.locomotor == Locomotor::Bird && !repeat ? rng.range(1.0f, 3.0f) : 0.0f;
    b.stuckTime = 0;
    b.soundIn = a.interval.y > 0 ? rng.range(0.2f, 0.6f) * a.interval.x : 0.0f;
    if (!a.sound.empty() && a.soundChance > 0 && !repeat && rng.chance(a.soundChance)) playSound(reg, e, a.sound);
}

void CreatureSystem::playSound(entt::registry& reg, entt::entity e, const std::string& key) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    const auto it = sp.sounds.find(key);
    if (it == sp.sounds.end()) return;
    auto sc = std::find_if(soundCounts_.begin(), soundCounts_.end(), [&](const SoundCount& x) { return x.species == sp.id && x.sound == key; });
    if (sc == soundCounts_.end()) sc = soundCounts_.insert(soundCounts_.end(), SoundCount{sp.id, key, 0});
    ++sc->count;
    if (!findSound_) return;
    auto& ids = soundIds_[c.species];
    auto idIt = ids.find(key);
    if (idIt == ids.end()) idIt = ids.emplace(key, findSound_(it->second)).first;
    if (idIt->second == audio::NO_EVENT) {
        if (missingSounds_.insert(it->second).second)
            log::info("Kreaturen: Klang '{}' fehlt in sounds.json (Bereich Sound) – {} bleibt stumm", it->second, sp.label);
        return;
    }
    auto& em = reg.get<audio::SoundEmitter>(e);
    em.event = idIt->second;
    em.loop = false;
    em.trigger = true;
    em.pitch = c.age == Age::Baby ? 1.3f : c.age == Age::Juvenile ? 1.12f : 1.0f;
}

// ---------------------------------------------------------------------------------------------------------------
// Animation state
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::animate(entt::registry& reg, const CreatureContext& ctx, entt::entity e) {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    const auto& tr = reg.get<Transform>(e);
    auto& m = reg.get<Motion>(e);
    const auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    auto& an = reg.get<CreatureAnim>(e).state;
    const float dt = std::max(ctx.dt, 1e-4f);
    const dvec3 delta = tr.position - m.lastPos;
    m.lastPos = tr.position;
    const float speed = static_cast<float>(glm::length(dvec2(delta.x, delta.z))) * voxelSize_ / dt;
    m.speed = glm::mix(m.speed, speed, std::min(1.0f, dt * 8.0f));
    const ActionType at = b.action >= 0 ? sp.actions[b.action].type : ActionType::Idle;

    PoseKind pose = PoseKind::Stand;
    switch (m.mode) {
    case Motion::Mode::Air: pose = PoseKind::Fly; break;
    case Motion::Mode::Climb: pose = (sp.locomotor == Locomotor::Climber || sp.locomotor == Locomotor::Bird) ? PoseKind::Climb : PoseKind::Stand; break;
    case Motion::Mode::Water:
    case Motion::Mode::Hidden: pose = (m.speed > 0.03f || m.mode == Motion::Mode::Hidden) ? PoseKind::Swim : (at == ActionType::Call ? PoseKind::Call : PoseKind::Stand);
        if (sp.swims && pose != PoseKind::Swim) {
            if (sp.locomotor == Locomotor::Swimmer) pose = at == ActionType::Call ? PoseKind::Call : PoseKind::Swim; // calls afloat: hippo yawn, beaver whine
            else if (at == ActionType::Rest) pose = PoseKind::Rest;
            else if (at == ActionType::Forage) pose = PoseKind::Dabble;
            else if (at == ActionType::Alert) pose = PoseKind::Alert;
            else if (at != ActionType::Call) pose = PoseKind::Swim; // drifting, feet paddling slowly
        }
        if (m.strike > 0) pose = PoseKind::Jump; // tail slap (beaver)
        if (m.mode == Motion::Mode::Water && (m.chew > 0 || (at == ActionType::Hunt && b.eatIn > 0))) pose = PoseKind::Forage; // otter with a catch
        break;
    default:
        if (m.curled) pose = PoseKind::Curl;
        else if (m.digging) pose = PoseKind::Dig; // mole on its hill (D-C40)
        else if (m.sparring) pose = PoseKind::Spar;
        else if (m.strike > 0) pose = PoseKind::Jump; // stab with the beak (heron)
        else if (m.sliding) pose = PoseKind::Wallow;
        else if (m.chew > 0) pose = PoseKind::Forage;
        else if (sp.locomotor == Locomotor::Swimmer && m.moving) pose = PoseKind::Move;
        else if (m.moving && (sp.locomotor == Locomotor::Hopper || sp.locomotor == Locomotor::Walker)) pose = PoseKind::Jump; // hops, mouse leap
        else if (at == ActionType::Hunt && b.listenIn >= 0) pose = PoseKind::Alert; // listening for the mouse
        else if (m.moving && sp.locomotor == Locomotor::Bird) pose = PoseKind::Move;
        else if (at == ActionType::Hunt && b.rushTime > 0 && per.preyDistance < 1.6f && sp.locomotor == Locomotor::Walker) pose = PoseKind::Jump; // pounce
        else if (m.speed > 0.12f) pose = PoseKind::Move;
        else if (at == ActionType::Forage || (at == ActionType::Hunt && b.eatIn > 0)) pose = PoseKind::Forage;
        else if (at == ActionType::Alert && sp.actions[b.action].crouch) pose = PoseKind::Rest; // pressed flat (hare)
        else if (at == ActionType::Alert || at == ActionType::Flee) pose = PoseKind::Alert;
        else if (at == ActionType::Wallow && m.wallowing) pose = PoseKind::Wallow;
        else if (at == ActionType::Rest) pose = PoseKind::Rest;
        else if (at == ActionType::Call) pose = PoseKind::Call;
        break;
    }
    if (m.plunge == 2 || m.plunge == 3) pose = PoseKind::Stand; // plunge diving: wings folded back (gannet, D-C51)
    if (m.mode == Motion::Mode::Perch) {
        pose = at == ActionType::Call ? PoseKind::Call : at == ActionType::Rest ? PoseKind::Rest : at == ActionType::Alert ? PoseKind::Alert : PoseKind::Stand;
        if (sp.locomotor == Locomotor::Climber) pose = at == ActionType::Rest ? PoseKind::Rest : PoseKind::Alert;
    }
    if (pose != an.pose) {
        an.pose = pose;
        an.time = 0;
        an.blend = 0;
    }
    an.time += dt;
    an.blend = std::min(1.0f, an.blend + dt / 0.6f);
    const float walk = sp.speed(Gait::Walk), run = sp.speed(Gait::Run);
    an.gaitAmount = std::clamp((m.speed - walk) / std::max(run - walk, 0.1f), 0.0f, 1.0f);
    an.speed = m.speed;
    const float h = std::max(model(c).height, 0.02f);
    if (pose == PoseKind::Fly && m.soaring && !m.moving) an.phase = 0.0f; // gliding: wings spread and still
    else if (pose == PoseKind::Fly && m.hovering) an.phase += dt * 2 * PI * 9.0f; // Rüttelflug: fast shallow beats (D-C39)
    else if (pose == PoseKind::Fly) an.phase += dt * 2 * PI * (sp.wingBeat > 0 ? sp.wingBeat : 13.0f);
    else if (pose == PoseKind::Swim) an.phase += dt * 2 * PI * 1.6f;
    else if (pose == PoseKind::Climb) an.phase += dt * 2 * PI * 4.0f;
    else an.phase += dt * 2 * PI * m.speed / (h * (1.3f + 2.0f * an.gaitAmount));
    // Footsteps: one per footfall of the gait cycle while walking on the ground.
    if (sp.stepsPerCycle > 0 && pose == PoseKind::Move && m.mode == Motion::Mode::Ground && m.speed > sp.stepMinSpeed) {
        const int fall = static_cast<int>(std::floor(an.phase / (2 * PI) * sp.stepsPerCycle));
        auto& ca = reg.get<CreatureAnim>(e);
        if (fall != ca.footfall) {
            ca.footfall = fall;
            const float gain = sp.stepGain * (c.young ? 0.5f : 1.0f) * (0.6f + 0.8f * an.gaitAmount);
            const float pitch = sp.stepPitch * (c.young ? 1.25f : 1.0f) * (0.95f + 0.1f * hashToFloat(hashCombine(c.seed, static_cast<u64>(fall))));
            MaterialId ground = AIR, plant = AIR;
            if (ctx.world) {
                ground = ctx.world->voxel(floorToVoxel(tr.position - dvec3(0, 0.5, 0)));
                const MaterialId legs = ctx.world->voxel(floorToVoxel(tr.position + dvec3(0, 0.2 / voxelSize_, 0)));
                if (ctx.materials && ctx.materials->isPlant(legs)) plant = legs;
            }
            auto sc = std::find_if(soundCounts_.begin(), soundCounts_.end(), [&](const SoundCount& x) { return x.species == sp.id && x.sound == "step"; });
            if (sc == soundCounts_.end()) sc = soundCounts_.insert(soundCounts_.end(), SoundCount{sp.id, "step", 0});
            ++sc->count;
            if (footstep && ground != AIR) footstep(ground, plant != AIR && sp.stepRustle > 0 ? plant : AIR, tr.position, gain, pitch);
        }
    }
    if (an.phase > 2 * PI * 64) {
        an.phase -= 2 * PI * 64;
        reg.get<CreatureAnim>(e).footfall = static_cast<int>(std::floor(an.phase / (2 * PI) * std::max(1, sp.stepsPerCycle)));
    }
    // Look at the threat (head yaw in the creature's frame; positive turns left).
    if (per.threat > 0.0f || per.alarm > 0.2f) {
        const dvec3 d = per.threatPos - tr.position;
        const float want = static_cast<float>(std::atan2(d.x, -d.z));
        an.headYaw = glm::mix(an.headYaw, -wrapAngle(want - tr.yaw), std::min(1.0f, dt * 6.0f));
    } else {
        an.headYaw *= std::max(0.0f, 1.0f - dt * 2.0f);
    }
    if (pose != PoseKind::Climb && pose != PoseKind::Fly) an.bodyPitch *= std::max(0.0f, 1.0f - dt * 8.0f);
}

// ---------------------------------------------------------------------------------------------------------------
// Debug and rendering interface
// ---------------------------------------------------------------------------------------------------------------

std::string CreatureSystem::describe(entt::registry& reg, entt::entity e) const {
    const auto& c = reg.get<Creature>(e);
    const SpeciesDef& sp = cfg_.species[c.species];
    const auto& b = reg.get<Brain>(e);
    const auto& per = reg.get<Perception>(e);
    const auto& m = reg.get<Motion>(e);
    const auto& n = reg.get<Needs>(e);
    static const char* modes[] = {"Boden", "Luft", "Klettert", "sitzt", "Wasser", "abgetaucht"};
    const std::string act = b.action >= 0 ? sp.actions[b.action].id : "-";
    const std::string path = b.path.empty() ? "" : std::format(" Pfad {}/{}{}", b.pathIndex, b.path.size(), b.pathPartial ? " (teilweise)" : "");
    std::string hunt;
    if (b.eatIn > 0) hunt = std::format(" frisst ({:.0f} s)", b.eatIn);
    else if (per.prey != entt::null && reg.valid(per.prey))
        hunt = std::format(" Beute {} {:.1f} m{}", cfg_.species[reg.get<Creature>(per.prey).species].label, per.preyDistance, b.rushTime > 0 ? " (Sprint)" : "");
    if (sp.diet.pack && b.eatIn <= 0 && b.action >= 0 && sp.actions[b.action].type == ActionType::Hunt)
        if (const auto it = packs_.find(c.group); it != packs_.end() && it->second.prey != entt::null && it->second.prey == per.prey)
            hunt += it->second.rushing ? " Rudel greift an" : (hashCombine(c.seed, 0xF1A) & 1) ? " Rudel: Flanke" : " Rudel: Treiber";
    if (per.threatSpecies >= 0 && per.threat > 0.05f) hunt += std::format(" Gefahr durch {}", cfg_.species[per.threatSpecies].label);
    std::string mud;
    if (sp.mudDistance > 0)
        mud = m.hasMud ? std::format(" Suhle {:.0f} m{} Suhlbedarf {:.2f}", glm::length(dvec2(m.mud.x - reg.get<Transform>(e).position.x, m.mud.z - reg.get<Transform>(e).position.z)) * voxelSize_,
                                     m.wallowing ? " (suhlt)" : "", n.wallow)
                       : " keine Suhle";
    if (const auto* h = reg.try_get<Home>(e); h && sp.home.has()) {
        if (!h->found) mud += h->searched ? std::format(" kein {}", sp.home.label) : "";
        else mud += std::format(" {} {:.1f} m{}{}", sp.home.label, glm::length(h->entrance - reg.get<Transform>(e).position) * voxelSize_,
                                h->covered ? "" : " (offen)", m.inHome ? " (drin)" : "");
    }
    if (b.listenIn >= 0) hunt += " lauscht";
    if (m.chew > 0) hunt += " frisst Fisch";
    if (m.sliding) hunt += " rutscht";
    if (b.leaping) hunt += " springt";
    if (const auto* s = reg.try_get<School>(e); s && sp.school.nest == "mound") { // ant colony (D-C38)
        int in = 0, dome = 0, road = 0, loads = 0, climbing = 0;
        for (const SchoolFish& f : s->fish) {
            if (f.task == SchoolFish::Task::InNest) ++in;
            else if (f.task == SchoolFish::Task::OnTrail) {
                ++road;
                loads += f.load;
                climbing += f.trail >= 0 && static_cast<size_t>(f.along / 0.25f) >= s->trails[static_cast<size_t>(f.trail)].climb;
            } else ++dome;
        }
        std::string lens;
        for (const auto& t : s->trails) lens += std::format("{}{:.1f}{}", lens.empty() ? "" : "/", (t.pts.size() - 1) * 0.25, t.climb != SIZE_MAX ? "B" : "");
        hunt += std::format(" Volk {} Tiere: {} im Haufen, {} auf der Kuppel, {} auf Strassen ({} mit Last, {} am Stamm); {}Haufen {:.2f}x{:.2f} m bei ({:.1f}, {:.1f}), Strassen {} m",
                            s->fish.size(), in, dome, road, loads, climbing, s->voxelMound ? "Voxel-" : "", s->moundR * 2, s->moundH, c.home.x * voxelSize_, c.home.z * voxelSize_,
                            lens.empty() ? "-" : lens);
    } else if (const auto* s = reg.try_get<School>(e))
        hunt += sp.locomotor == Locomotor::Swarm ? std::format(" Schwarm {} Tiere, {:.1f} m hoch", s->fish.size(), s->depth)
                                                 : std::format(" Schwarm {} {}, {:.1f} m tief", s->fish.size(), sp.sea ? "Tiere" : "Fische", s->depth);
    return std::format("{} ({}) {} [{}] Gefahr {:.2f} Alarm {:.2f} Hunger {:.2f} Muede {:.2f} {:.1f} m/s{}{}", sp.label, model(c).label, act,
                       modes[static_cast<int>(m.mode)], per.threat, per.alarm, n.hunger, n.fatigue, m.speed, path, mud + hunt);
}

void CreatureSystem::instances(entt::registry& reg, dvec3 camera, double maxDistance, std::vector<CreatureInstance>& out) const {
    out.clear();
    for (auto [e, c, tr, an] : reg.view<Creature, Transform, CreatureAnim>().each()) {
        if (reg.get<Motion>(e).mode == Motion::Mode::Hidden) continue;
        if (glm::length(tr.position - camera) * voxelSize_ > maxDistance) continue;
        CreatureInstance inst;
        inst.model = &model(c);
        inst.position = tr.position;
        inst.yaw = tr.yaw;
        inst.modelVoxel = inst.model->voxel;
        computePose(cfg_.species[c.species], *inst.model, an.state, inst.parts);
        out.push_back(std::move(inst));
    }
}

} // namespace game::creatures

namespace game::creatures {

// ---------------------------------------------------------------------------------------------------------------
// Rendering through voxel instances (D-R3)
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::addMaterials(MaterialRegistry& materials, const nlohmann::json& config, u64 seed) {
    const CreatureConfig cfg = CreatureConfig::fromJson(config);
    size_t before = materials.count();
    for (const SpeciesDef& sp : cfg.species)
        for (const CreatureModel& m : buildSpeciesModels(sp, seed))
            for (size_t i = 1; i < m.palette.colors.size(); ++i) materials.addColorMaterial(m.palette.glow[i] ? GLOW_BASE : "vox_default", m.palette.colors[i]);
    log::info("Kreaturen: {} Farbmaterialien", materials.count() - before);
}

void CreatureSystem::bindRenderer(MaterialRegistry& materials, std::function<int(const VoxelModel&)> registerModel) {
    registerModel_ = std::move(registerModel);
    paletteMaterials_.assign(models_.size(), {});
    partIds_.assign(models_.size(), {});
    for (size_t s = 0; s < models_.size(); ++s)
        for (const CreatureModel& m : models_[s]) {
            std::vector<MaterialId> map(m.palette.colors.size(), AIR);
            for (size_t i = 1; i < map.size(); ++i) map[i] = materials.addColorMaterial(m.palette.glow[i] ? GLOW_BASE : "vox_default", m.palette.colors[i]);
            paletteMaterials_[s].push_back(std::move(map));
            partIds_[s].push_back(std::vector<int>(m.parts.size(), -1));
        }
    registeredParts_ = 0;
    rendererFull_ = false;
}

int CreatureSystem::renderVariant(int species, int model) {
    auto ready = [&](int mi) {
        for (int id : partIds_[species][mi])
            if (id < 0) return false;
        return true;
    };
    if (ready(model)) return model;
    if (!rendererFull_) {
        const CreatureModel& m = models_[species][model];
        bool ok = true;
        for (size_t p = 0; p < m.parts.size() && ok; ++p) {
            int& id = partIds_[species][model][p];
            if (id >= 0) continue;
            const VoxelModel& src = m.parts[p].model;
            if (src.empty()) {
                id = -2;
                ok = false;
                break;
            }
            // Palette indices -> material ids.
            const ivec3 sz = src.size();
            std::vector<MaterialId> dense(static_cast<size_t>(sz.x) * sz.y * sz.z, AIR);
            for (int z = 0; z < sz.z; ++z)
                for (int y = 0; y < sz.y; ++y)
                    for (int x = 0; x < sz.x; ++x) {
                        const MaterialId v = src.get(x, y, z);
                        if (v != AIR) dense[x + static_cast<size_t>(y) * sz.x + static_cast<size_t>(z) * sz.x * sz.y] = paletteMaterials_[species][model][v];
                    }
            try {
                id = registerModel_(VoxelModel(sz, src.anchor(), dense));
            } catch (const std::exception& e) {
                log::warn("Kreaturen: Teil {} von {} nicht darstellbar: {}", m.parts[p].name, cfg_.species[species].id, e.what());
                id = -2;
            }
            if (id == -1) {
                rendererFull_ = true;
                log::warn("Kreaturen: Modellspeicher des Renderers voll ({} Teile), weitere Varianten nutzen schon geladene", registeredParts_);
            }
            if (id < 0) ok = false;
            else ++registeredParts_;
        }
        if (ok) return model;
    }
    // Fallback: a variant of the same sex and age that is already uploaded.
    const CreatureModel& want = models_[species][model];
    for (int mi = 0; mi < static_cast<int>(models_[species].size()); ++mi) {
        const CreatureModel& o = models_[species][mi];
        if (o.sexIndex == want.sexIndex && o.age == want.age && o.winter == want.winter && o.antlerStage == want.antlerStage && o.prop == want.prop && ready(mi)) return mi;
    }
    return -1;
}

// Props at a nest site, chosen by position: stork nests by the hash `h`, anthills by the mound (D-C38).
int CreatureSystem::nestModel(int species, u64 h) const {
    std::vector<int> kinds;
    for (int mi = 0; mi < static_cast<int>(models_[species].size()); ++mi)
        if (models_[species][mi].prop == "nest") kinds.push_back(mi);
    return kinds.empty() ? -1 : kinds[h % kinds.size()];
}

int CreatureSystem::anthillModel(int species, dvec3 at) const {
    std::vector<int> kinds;
    for (int mi = 0; mi < static_cast<int>(models_[species].size()); ++mi)
        if (models_[species][mi].prop == "anthill") kinds.push_back(mi);
    const u64 h = hashCombine(static_cast<u64>(static_cast<i64>(at.x)) * 0x9E37ull, static_cast<u64>(static_cast<i64>(at.z)));
    return kinds.empty() ? -1 : kinds[h % kinds.size()];
}

void CreatureSystem::renderInstances(entt::registry& reg, dvec3 camera, double maxDistance, std::vector<VoxelInstance>& out) {
    out.clear();
    if (!registerModel_) return;
    std::vector<std::pair<double, entt::entity>> list;
    for (auto [e, c, tr] : reg.view<Creature, Transform>().each()) {
        if (reg.get<Motion>(e).mode == Motion::Mode::Hidden) continue;
        const double d = glm::length(tr.position - camera) * voxelSize_;
        if (d <= maxDistance) list.emplace_back(d, e);
    }
    std::sort(list.begin(), list.end());
    std::vector<mat4> parts;
    for (const auto& [d, e] : list) {
        const auto& c = reg.get<Creature>(e);
        const auto& tr = reg.get<Transform>(e);
        const int mi = renderVariant(c.species, drawModel(c));
        if (mi < 0) continue;
        const CreatureModel& m = models_[c.species][mi];
        if (const auto* school = reg.try_get<School>(e)) {
            // A school (D-C25): every fish with its own tail beat, turn and tilt.
            const float toWorld = m.voxel / voxelSize_;
            const SpeciesDef& ssp = cfg_.species[c.species];
            if (ssp.school.drawDistance > 0 && d > ssp.school.drawDistance) continue; // tiny (ants): only close by
            const auto& brain = reg.get<Brain>(e);
            const bool alarm = brain.action >= 0 && ssp.actions[brain.action].type == ActionType::Flee;
            for (size_t k = 0; k < school->fish.size() && out.size() + m.parts.size() <= 1024; ++k) {
                const SchoolFish& f = school->fish[k];
                if (f.task == SchoolFish::Task::InNest) continue; // inside the nest (D-C27)
                AnimState an;
                an.pose = alarm && (ssp.body == "ant" || ssp.body == "fish") ? PoseKind::Alert : PoseKind::Swim;
                an.gaitAmount = f.load ? 1.0f : 0.0f; // ants carrying (D-C38)
                an.phase = f.phase;
                an.speed = glm::length(f.vel);
                an.bodyPitch = f.pitch;
                an.time = f.arc >= 0.3f && f.arc <= 0.8f ? std::sin((f.arc - 0.3f) / 0.5f * PI) : 0.0f; // whales: the blow (D-C30)
                computePose(cfg_.species[c.species], m, an, parts);
                const glm::quat yawQ = glm::angleAxis(-f.yaw, vec3(0, 1, 0));
                for (size_t p = 0; p < m.parts.size(); ++p) {
                    const int id = partIds_[c.species][mi][p];
                    if (id < 0) continue;
                    const glm::mat3 m3(parts[p]);
                    const float det = glm::determinant(m3);
                    if (det <= 1e-9f) continue;
                    VoxelInstance vi;
                    vi.model = static_cast<u32>(id);
                    vi.pos = f.pos + dvec3(yawQ * (vec3(parts[p][3]) * toWorld * f.size));
                    vi.rot = yawQ * glm::quat_cast(glm::mat3(glm::normalize(m3[0]), glm::normalize(m3[1]), glm::normalize(m3[2])));
                    vi.scale = std::cbrt(det) * toWorld * f.size;
                    vi.id = 0x20000000u | ((static_cast<u32>(entt::to_integral(e)) * 512u + static_cast<u32>(k) * 8u + static_cast<u32>(p)) & 0x1FFFFFFFu); // up to 8 parts (whales: 6)
                    out.push_back(vi);
                }
            }
            continue;
        }
        computePose(cfg_.species[c.species], m, reg.get<CreatureAnim>(e).state, parts);
        const glm::quat yawQ = glm::angleAxis(-tr.yaw, vec3(0, 1, 0)); // creature -> world (forward -z -> yaw)
        const float toWorld = m.voxel / voxelSize_;                       // level-0 voxels per model voxel
        for (size_t p = 0; p < m.parts.size(); ++p) {
            const int id = partIds_[c.species][mi][p];
            if (id < 0) continue;
            // Part matrix = translation * rotation * uniform scale (non-uniform pose scales are approximated).
            const glm::mat3 m3(parts[p]);
            const float det = glm::determinant(m3);
            if (det <= 1e-9f) continue;
            const float s = std::cbrt(det);
            const glm::quat r = glm::quat_cast(glm::mat3(glm::normalize(m3[0]), glm::normalize(m3[1]), glm::normalize(m3[2])));
            const vec3 t = vec3(parts[p][3]);
            VoxelInstance vi;
            vi.model = static_cast<u32>(id);
            vi.pos = tr.position + dvec3(yawQ * (t * toWorld));
            vi.rot = yawQ * r;
            vi.scale = s * toWorld;
            vi.id = static_cast<u32>(entt::to_integral(e)) * 16u + static_cast<u32>(p) + 1u;
            out.push_back(vi);
        }
    }
    // Remains of kills: feathers and bones (props of the crow).
    if (const int crow = cfg_.find("carrion_crow"); crow >= 0)
        for (const Remains& r : remains_) {
            if (r.wait > 0 || glm::length(r.pos - camera) * voxelSize_ > maxDistance) continue;
            const u64 h = hashCombine(static_cast<u64>(static_cast<i64>(r.pos.x)), static_cast<u64>(static_cast<i64>(r.pos.z)));
            int pick = static_cast<int>(h % 2);
            for (int mi = 0; mi < static_cast<int>(models_[crow].size()); ++mi) {
                if (models_[crow][mi].prop != "remains" || pick-- > 0 || renderVariant(crow, mi) != mi) continue;
                VoxelInstance vi;
                vi.model = static_cast<u32>(partIds_[crow][mi][0]);
                vi.pos = r.pos;
                vi.rot = glm::angleAxis(static_cast<float>(h % 628) * 0.01f, vec3(0, 1, 0));
                vi.scale = models_[crow][mi].voxel / voxelSize_;
                vi.id = 0x40000000u | static_cast<u32>(h & 0x3FFFFFFFu);
                out.push_back(vi);
                break;
            }
        }
    // Lodges and gnawed stumps: once per home, whoever of the family is around (or inside).
    std::vector<dvec3> drawn;
    for (auto [e, c, h] : reg.view<Creature, Home>().each()) {
        if (!h.found || h.propCount == 0 || std::find(drawn.begin(), drawn.end(), h.entrance) != drawn.end()) continue;
        drawn.push_back(h.entrance);
        for (int i = 0; i < h.propCount; ++i) {
            const Home::Prop& pr = h.props[i];
            if (glm::length(pr.pos - camera) * voxelSize_ > maxDistance + 20.0) continue; // big: visible a bit further
            if (renderVariant(c.species, pr.model) != pr.model) continue;
            VoxelInstance vi;
            vi.model = static_cast<u32>(partIds_[c.species][pr.model][0]);
            vi.pos = pr.pos;
            vi.rot = glm::angleAxis(-pr.yaw, vec3(0, 1, 0));
            vi.scale = models_[c.species][pr.model].voxel / voxelSize_;
            vi.id = 0x80000000u | static_cast<u32>(hashCombine(static_cast<u64>(static_cast<i64>(pr.pos.x)) * 73856093ull, static_cast<u64>(static_cast<i64>(pr.pos.z))) & 0x7FFFFFFFu);
            out.push_back(vi);
        }
    }
    // Stork nests (D-C36): once per pair, on its top, whether the storks are at home or not; anthills (D-C38) the same.
    std::vector<dvec3> nests;
    for (auto [e, c, m] : reg.view<Creature, Motion>().each()) {
        if (!m.hasNest || std::find(nests.begin(), nests.end(), m.nest) != nests.end()) continue;
        nests.push_back(m.nest);
        if (glm::length(m.nest - camera) * voxelSize_ > maxDistance + 20.0) continue;
        const u64 h = hashCombine(static_cast<u64>(static_cast<i64>(m.nest.x)) * 73856093ull, static_cast<u64>(static_cast<i64>(m.nest.z)));
        const bool hill = cfg_.species[c.species].school.nest == "mound"; // anthills (D-C38)
        if (const auto* sc = reg.try_get<School>(e); hill && sc && sc->voxelMound) continue; // the world's own anthill
        const int mi = hill ? anthillModel(c.species, m.nest) : nestModel(c.species, h);
        if (mi < 0 || renderVariant(c.species, mi) != mi) continue;
        VoxelInstance vi;
        vi.model = static_cast<u32>(partIds_[c.species][mi][0]);
        vi.pos = m.nest + dvec3(0, hill ? 0.0 : 0.09 / voxelSize_, 0); // the stork's cup floor lies 9 cm under the anchor
        vi.rot = glm::angleAxis(static_cast<float>(h % 628) * 0.01f, vec3(0, 1, 0));
        vi.scale = models_[c.species][mi].voxel / voxelSize_;
        vi.id = 0x80000000u | static_cast<u32>((h ^ 0x5707) & 0x7FFFFFFFu);
        out.push_back(vi);
    }
    // Molehills (D-C40): every hill of every mole, growing ones smaller; those of caught moles stay.
    auto hill = [&](int species, const MoleHill& h) {
        if (h.grown <= 0.0f || h.model < 0 || glm::length(h.pos - camera) * voxelSize_ > maxDistance) return;
        const int mi = renderVariant(species, h.model);
        if (mi != h.model) return;
        VoxelInstance vi;
        vi.model = static_cast<u32>(partIds_[species][mi][0]);
        vi.pos = h.pos;
        vi.rot = glm::angleAxis(h.yaw, vec3(0, 1, 0));
        vi.scale = models_[species][mi].voxel / voxelSize_ * moleHillScale(h.grown);
        vi.id = 0x80000000u | static_cast<u32>(hashCombine(static_cast<u64>(static_cast<i64>(h.pos.x * 8.0)) * 73856093ull, static_cast<u64>(static_cast<i64>(h.pos.z * 8.0)) ^ 0x301E) & 0x7FFFFFFFu);
        out.push_back(vi);
    };
    for (auto [e, c, mo] : reg.view<Creature, Mole>().each())
        for (const MoleHill& h : mo.hills) hill(c.species, h);
    for (const auto& [species, h] : leftHills_) hill(species, h);
}

} // namespace game::creatures

namespace game::creatures {

// ---------------------------------------------------------------------------------------------------------------
// Navigation (D-C5)
// ---------------------------------------------------------------------------------------------------------------

void CreatureSystem::ensureNav(const CreatureContext& ctx) {
    if (nav_ && navMaterials_ == ctx.materials) return;
    // (Re)created with the material table (it is replaced when the assets are reloaded).
    nav_ = std::make_unique<vox::NavGrid>(*ctx.materials, voxelSize_);
    navMaterials_ = ctx.materials;
    std::vector<bool> obstacle(ctx.materials->count(), false);
    for (size_t m = 0; m < obstacle.size() && m < trunk_.size(); ++m) obstacle[m] = trunk_[m] || foliage_[m];
    nav_->setObstacleMaterials(std::move(obstacle));
}

vox::NavAgent CreatureSystem::agentFor(int species, Age age) const {
    const SpeciesDef& sp = cfg_.species[species];
    const float scale = sp.ageScale(age);
    vox::NavAgent a;
    a.height = std::max(0.1f, sp.colliderHeight * scale * 0.9f);
    a.maxStep = std::max(0.1f, std::min(sp.jumpHeight, 1.0f) * scale);
    a.maxDrop = sp.locomotor == Locomotor::Walker ? 2.5f : 1.5f;
    a.avoidWater = true;
    return a;
}

} // namespace game::creatures
