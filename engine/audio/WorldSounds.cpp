#include "audio/WorldSounds.hpp"

#include "audio/Acoustics.hpp"
#include "audio/AudioSystem.hpp"
#include "audio/ChamberSounds.hpp"
#include "core/Hash.hpp"
#include "core/JobSystem.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace vox::audio {

// ---------------------------------------------------------------------------------------------------------------
// Flowing water
// ---------------------------------------------------------------------------------------------------------------

WaterFlowSounds::WaterFlowSounds(const SoundBank& bank, const nlohmann::json& cfg)
    : stream_(bank.id(cfg.value("stream", "water.stream"))), river_(bank.id(cfg.value("river", "water.river"))) {
    radius_ = cfg.value("radius", radius_);
    cellSize_ = cfg.value("cellSize", cellSize_);
    binSize_ = cfg.value("binSize", binSize_);
    minFlow_ = cfg.value("minFlow", minFlow_);
    deepWater_ = cfg.value("deepWater", deepWater_);
    maxSources_ = cfg.value("maxSources", maxSources_);
    lap_ = bank.id(cfg.value("lap", "water.lap"));
    surf_ = bank.id(cfg.value("surf", "water.surf"));
    waveMinWind_ = cfg.value("waveMinWind", waveMinWind_);
    surfFetch_ = cfg.value("surfFetch", surfFetch_);
    surfWind_ = cfg.value("surfWind", surfWind_);
    maxShore_ = cfg.value("maxShoreSources", maxShore_);
    underIce_ = cfg.value("underIce", underIce_);
    caveReach_ = cfg.value("caveReach", caveReach_);
    caveGain_ = cfg.value("caveGain", caveGain_);
    boom_ = bank.find(cfg.value("boom", "ice.boom"));
    boomTemperature_ = cfg.value("boomTemperature", boomTemperature_);
    boomIce_ = cfg.value("boomIce", boomIce_);
    if (cfg.contains("boomPeriod")) boomPeriod_ = vec2(cfg["boomPeriod"][0].get<float>(), cfg["boomPeriod"][1].get<float>());
}

WaterFlowSounds::~WaterFlowSounds() {
    // A running scan job keeps its own reference to the shared state.
    pending_.reset();
}

float WaterFlowSounds::openWater(const CauseContext& ctx, MaterialId water, double level) const {
    const float carry = std::max(ctx.world->frost().carry, 0.01f);
    const float t = std::clamp(ctx.world->iceThickness(water, level) / carry, 0.0f, 1.0f);
    return 1.0f - t * t * (3.0f - 2.0f * t);
}

// A frozen lake sings: its sheet contracts in the cold and cracks run through it, heard as falling tones from
// somewhere out on the ice (D-W29).
void WaterFlowSounds::updateIce(const CauseContext& ctx, AudioSystem& audio) {
    if (boom_ == NO_EVENT || !shoreScan_ || !ctx.environment || ctx.environment->temperature > boomTemperature_) {
        nextBoom_ = -1.0;
        return;
    }
    if (nextBoom_ < 0.0) nextBoom_ = ctx.time + iceRng_.range(0.3f, 1.0f) * boomPeriod_.x;
    if (ctx.time < nextBoom_) return;
    nextBoom_ = ctx.time + iceRng_.range(boomPeriod_.x, boomPeriod_.y);
    const Scan& sc = *shoreScan_;
    const int side = 2 * sc.n + 1;
    for (int tries = 0; tries < 24; ++tries) {
        const int i = static_cast<int>(iceRng_.uniform() * side), j = static_cast<int>(iceRng_.uniform() * side);
        const size_t k = static_cast<size_t>(std::min(j, side - 1)) * side + std::min(i, side - 1);
        if (k >= sc.still.size() || !sc.still[k]) continue;
        const double level = sc.level[k];
        const dvec3 p(sc.center.x + (i - sc.n) * sc.cell, level, sc.center.z + (j - sc.n) * sc.cell);
        if (ctx.world->iceThickness(ctx.materials->find("water"), level) < boomIce_) return;
        audio.playOneShot(boom_, p, iceRng_.range(0.5f, 1.0f));
        ++booms_;
        return;
    }
}

void WaterFlowSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.generator) return;
    if (pending_ && pending_->done.load(std::memory_order_acquire)) {
        apply(ctx, audio, *pending_);
        shoreScan_ = pending_;
        pending_.reset();
        nextShoreUpdate_ = 0.0;
    }
    updateShore(ctx, audio);
    updateIce(ctx, audio);
    const double moved = glm::length(dvec2(ctx.listener.x - lastScanPos_.x, ctx.listener.z - lastScanPos_.z)) * ctx.voxelSize;
    if (pending_ || (moved < rescanDistance_ && ctx.time - lastScanTime_ < rescanSeconds_)) return;
    lastScanPos_ = ctx.listener;
    lastScanTime_ = ctx.time;

    // Scan on a worker: only the (pure, thread-safe) generator is read there.
    auto scan = std::make_shared<Scan>();
    scan->center = ctx.listener;
    pending_ = scan;
    const WorldGenerator* gen = ctx.generator;
    const float vs = ctx.voxelSize, radius = radius_ / vs, cell = cellSize_ / vs, minFlow = minFlow_, caveReach = caveReach_ / vs, caveGain = caveGain_;
    auto job = [scan, gen, vs, radius, cell, minFlow, caveReach, caveGain] {
        const int n = static_cast<int>(std::ceil(radius / cell));
        const int side = 2 * n + 1;
        const double cx = std::floor(scan->center.x / cell) * cell, cz = std::floor(scan->center.z / cell) * cell;
        // Pass 1: water surface of river cells (lakes and the sea are still water: no flow sound without wind).
        std::vector<float> level(static_cast<size_t>(side) * side, -1e30f), depth(level.size(), 0.0f), river(level.size(), 0.0f);
        std::vector<float> stillLevel(level.size(), 0.0f); // moved to scan->level
        std::vector<u8> wet(level.size(), 0); // any water (river or still)
        std::vector<u8> sea(level.size(), 0);
        scan->still.assign(level.size(), 0);
        scan->n = n;
        scan->cell = cell;
        const float seaLevel = gen->seaNow();
        for (int j = -n; j <= n; ++j)
            for (int i = -n; i <= n; ++i) {
                if (i * i + j * j > n * n) continue;
                const WorldGenerator::ClimateInfo c = gen->climateAt(cx + i * cell, cz + j * cell);
                const float d = (c.water - c.height) * vs;
                const size_t k = static_cast<size_t>(j + n) * side + (i + n);
                if (d >= 0.05f) wet[k] = 1;
                if (d >= 0.05f && c.waterKind != 1) { // lake, pond or sea: still water
                    scan->still[k] = 1;
                    stillLevel[k] = c.water;
                    sea[k] = c.waterKind == 0 && c.water <= seaLevel + 0.01f ? 1 : 0;
                }
                if (c.waterKind != 1 || d < 0.05f) continue;
                level[k] = c.water;
                depth[k] = d;
                river[k] = c.river;
            }
        // Pass 2: flow from the slope of the water surface (the river drops downstream; cascades are steep steps).
        for (int j = -n; j <= n; ++j)
            for (int i = -n; i <= n; ++i) {
                const size_t k = static_cast<size_t>(j + n) * side + (i + n);
                if (level[k] < -1e29f || river[k] < minFlow) continue;
                float slope = 0.0f;
                const int di[4] = {1, -1, 0, 0}, dj[4] = {0, 0, 1, -1};
                for (int q = 0; q < 4; ++q) {
                    const int ii = i + di[q], jj = j + dj[q];
                    if (ii < -n || ii > n || jj < -n || jj > n) continue;
                    const float l2 = level[static_cast<size_t>(jj + n) * side + (ii + n)];
                    if (l2 > -1e29f) slope = std::max(slope, std::abs(level[k] - l2) / cell);
                }
                const float turbulence = std::clamp(slope / 0.03f, 0.0f, 1.0f) + (slope > 0.15f ? 0.5f : 0.0f);
                const float flow = std::clamp(river[k], 0.0f, 1.0f) * (0.35f + 0.65f * turbulence);
                scan->cells.push_back({static_cast<float>(cx + i * cell), static_cast<float>(cz + j * cell), flow, depth[k],
                                       level[k], slope});
            }
        // Pass 3: shore cells = still water next to dry land.
        for (int j = -n + 1; j < n; ++j)
            for (int i = -n + 1; i < n; ++i) {
                const size_t k = static_cast<size_t>(j + n) * side + (i + n);
                if (!scan->still[k] || i * i + j * j > (n - 1) * (n - 1)) continue;
                const size_t nb[4] = {k + 1, k - 1, k + side, k - side};
                bool dry = false;
                for (size_t q : nb) dry |= !wet[q];
                if (dry)
                    scan->shore.push_back({static_cast<float>(cx + i * cell), static_cast<float>(cz + j * cell), stillLevel[k], i, j,
                                           sea[k] != 0});
            }
        // Brooks and rivers of the caves around (D-H40): spots along their bed, always the same ones.
        for (const CaveForm& c : gen->caveBrooksNear(scan->center, radius, caveReach)) {
            const bool gallery = c.type == CaveForm::Type::Gallery;
            const vec2 to(static_cast<float>(c.to.x - c.origin.x), static_cast<float>(c.to.z - c.origin.z));
            const float from = gallery ? 0.0f : -c.a, till = gallery ? glm::length(to) : c.a;
            for (float at = from + 0.5f * cell; at < till; at += cell) {
                dvec3 p;
                CaveFlow f;
                if (!gen->brookSpot(c, at, p, f) || std::abs(p.y - scan->center.y) > caveReach || glm::length(dvec2(p.x - scan->center.x, p.z - scan->center.z)) > radius) continue;
                const float flow = caveGain * glm::length(f.v) * (0.6f + 0.9f * f.rapid);
                scan->cells.push_back({static_cast<float>(p.x), static_cast<float>(p.z), flow, f.deep * vs, static_cast<float>(f.level), 0.06f * f.rapid, static_cast<u32>(c.seed) | 1u});
            }
        }
        scan->level = std::move(stillLevel);
        scan->done.store(true, std::memory_order_release);
    };
    if (ctx.jobs) ctx.jobs->submit(5.0f, job);
    else job();
}

void WaterFlowSounds::apply(const CauseContext& ctx, AudioSystem& audio, const Scan& scan) {
    lastCells_ = static_cast<int>(scan.cells.size());
    lastCave_ = static_cast<int>(std::count_if(scan.cells.begin(), scan.cells.end(), [](const Cell& c) { return c.cave != 0; }));
    maxSlope_ = 0.0f;
    for (const Cell& c : scan.cells) maxSlope_ = std::max(maxSlope_, c.slope);
    const float vs = ctx.voxelSize, bin = binSize_ / vs;
    struct Bin {
        double x = 0, z = 0, w = 0;
        float flow = 0, depth = 0, level = -1e30f, slope = 0;
        int n = 0;
        const Cell* loudest = nullptr; // in caves: the middle of a winding brook lies in the rock
    };
    std::unordered_map<u64, Bin> bins;
    for (const Cell& c : scan.cells) {
        const i64 bx = static_cast<i64>(std::floor(c.x / bin)), bz = static_cast<i64>(std::floor(c.z / bin));
        Bin& b = bins[hash2(bx, bz, 0x3A7E2 + static_cast<u64>(c.cave))];
        if (c.cave && (!b.loudest || c.flow > b.loudest->flow)) b.loudest = &c;
        b.level = std::max(b.level, c.level);
        b.slope = std::max(b.slope, c.slope);
        b.x += c.x * c.flow;
        b.z += c.z * c.flow;
        b.w += c.flow;
        b.flow += c.flow;
        b.depth += c.depth;
        b.n++;
    }
    struct Candidate {
        u64 key;
        dvec3 pos;
        float gain, score;
        bool deep;
    };
    std::vector<Candidate> cands;
    const float cellsPerBin = (binSize_ / cellSize_) * (binSize_ / cellSize_);
    for (auto& [key, b] : bins) {
        if (b.w <= 0.0) continue;
        dvec3 p(b.x / b.w, std::floor(b.level) - 0.5, b.z / b.w);
        if (b.loudest) p.x = b.loudest->x, p.z = b.loudest->z;
        // Only where the water really is there (edits can drain it); unloaded chunks trust the generator.
        bool loaded = false;
        const MaterialId m = ctx.world->voxel(floorToVoxel(p), &loaded);
        if (loaded && !ctx.materials->isLiquid(m)) continue;
        p.y += 0.6; // sound sits on the surface
        // Under a closed sheet only a muffled gurgle is left (D-W29).
        const float open = openWater(ctx, loaded ? m : ctx.materials->find("water_flow"), b.level);
        const float gain = std::clamp(b.flow / (b.loudest ? 0.5f * cellsPerBin : 0.6f * cellsPerBin), 0.15f, 1.0f) * (underIce_ + (1.0f - underIce_) * open);
        const double dist = glm::length(p - ctx.listener) * vs;
        // Deep, calm water rushes; shallow or steep water (rapids, cascades) babbles and splashes.
        const bool deep = b.depth / b.n > deepWater_ && b.slope < 0.05f;
        cands.push_back({key, p, gain, static_cast<float>(gain / (1.0 + dist * dist / 100.0)), deep});
    }
    std::sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    if (static_cast<int>(cands.size()) > maxSources_) cands.resize(maxSources_);
    for (auto& [k, e] : emitters_) e.seen = false;
    for (const Candidate& c : cands) {
        auto it = emitters_.find(c.key);
        if (it == emitters_.end()) {
            Emitter e;
            e.handle = audio.createLoop(c.deep ? river_ : stream_, c.pos, c.gain);
            e.seen = true;
            emitters_[c.key] = e;
        } else {
            audio.setLoop(it->second.handle, c.pos, c.gain);
            it->second.seen = true;
        }
    }
    for (auto it = emitters_.begin(); it != emitters_.end();) {
        if (it->second.seen) {
            ++it;
            continue;
        }
        audio.destroyLoop(it->second.handle, 1500.0f);
        it = emitters_.erase(it);
    }
}

// Waves: wind blowing over still water builds waves that break at the downwind shores. The longer the stretch of
// open water upwind of a shore (fetch) and the stronger the wind, the bigger the waves.
void WaterFlowSounds::updateShore(const CauseContext& ctx, AudioSystem& audio) {
    const float vs = ctx.voxelSize, dt = ctx.dt;
    if (ctx.time >= nextShoreUpdate_) {
        nextShoreUpdate_ = ctx.time + 0.5;
        for (auto& [k, e] : shoreEmitters_) e.target = 0.0f;
        const float wind = ctx.environment ? ctx.environment->windSpeed : 0.0f;
        if (shoreScan_ && wind >= waveMinWind_) {
            const Scan& sc = *shoreScan_;
            const int n = sc.n, side = 2 * n + 1;
            const vec3 up = ctx.environment ? -ctx.environment->windDirection : vec3(0); // waves come from upwind
            const float bin = binSize_ / vs;
            struct Bin {
                double x = 0, z = 0, w = 0;
                float level = 0, energy = 0, fetch = 0;
            };
            std::unordered_map<u64, Bin> bins;
            for (const ShoreCell& c : sc.shore) {
                // March upwind across the water.
                float fetch = 0.0f;
                bool open = false;
                for (int step = 1; step <= 2 * n; ++step) {
                    const int i = c.i + static_cast<int>(std::lround(up.x * step)), j = c.j + static_cast<int>(std::lround(up.z * step));
                    if (i < -n || i > n || j < -n || j > n || i * i + j * j > n * n) {
                        open = true;
                        break;
                    }
                    if (!sc.still[static_cast<size_t>(j + n) * side + (i + n)]) break;
                    fetch = step * sc.cell * vs;
                }
                if (open) fetch = c.sea ? 2000.0f : std::max(fetch, radius_) * 2.0f; // the water goes on beyond the scan
                if (fetch < sc.cell * vs * 1.5f) continue; // upwind shore: no waves arrive here
                const float energy = std::pow(std::clamp((wind - waveMinWind_) / 12.0f, 0.0f, 1.0f), 0.7f) * std::clamp(std::sqrt(fetch / 200.0f), 0.15f, 1.0f);
                const i64 bx = static_cast<i64>(std::floor(c.x / bin)), bz = static_cast<i64>(std::floor(c.z / bin));
                Bin& b = bins[hash2(bx, bz, 0x5E0)];
                b.x += c.x * energy;
                b.z += c.z * energy;
                b.w += energy;
                b.energy += energy;
                b.level = c.level;
                b.fetch = std::max(b.fetch, fetch);
            }
            struct Cand {
                u64 key;
                dvec3 pos;
                float gain, score;
                bool surf;
            };
            std::vector<Cand> cands;
            for (auto& [key, b] : bins) {
                if (b.w <= 0.0) continue;
                const dvec3 p(b.x / b.w, std::floor(b.level) + 0.2, b.z / b.w);
                const float open = openWater(ctx, ctx.materials->find("water"), b.level); // no waves under ice (D-W29)
                if (open < 0.05f) continue;
                const float gain = std::clamp(b.energy / 3.0f, 0.05f, 1.0f) * open;
                const double dist = glm::length(p - ctx.listener) * vs;
                const bool surf = b.fetch >= surfFetch_ && wind >= surfWind_;
                cands.push_back({key ^ (surf ? 1ull : 0ull), p, gain, static_cast<float>(gain / (1.0 + dist * dist / 100.0)), surf});
            }
            std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });
            if (static_cast<int>(cands.size()) > maxShore_) cands.resize(maxShore_);
            for (const Cand& c : cands) {
                ShoreEmitter& e = shoreEmitters_[c.key];
                e.loop.event = c.surf ? surf_ : lap_;
                e.target = c.gain;
                e.position = c.pos;
            }
        }
    }
    for (auto it = shoreEmitters_.begin(); it != shoreEmitters_.end();) {
        it->second.loop.update(audio, it->second.target, it->second.position, dt, 1.5f);
        if (it->second.target <= 0.0f && !it->second.loop.handle) it = shoreEmitters_.erase(it);
        else ++it;
    }
}

std::string WaterFlowSounds::status() const {
    int waves = 0;
    for (const auto& [k, e] : shoreEmitters_) waves += e.loop.handle ? 1 : 0;
    return std::format("{} Quellen, {} fliessende Zellen, {} in Hoehlen (max. Gefaelle {:.3f}), Wellen {} Quellen an {} Uferzellen, Eisrufe {}",
                       emitters_.size(), lastCells_, lastCave_, maxSlope_, waves, shoreScan_ ? shoreScan_->shore.size() : 0, booms_);
}

// ---------------------------------------------------------------------------------------------------------------
// Cave drips
// ---------------------------------------------------------------------------------------------------------------

CaveDripSounds::CaveDripSounds(const SoundBank& bank, const nlohmann::json& cfg)
    : pool_(bank.id(cfg.value("pool", "drip.pool"))), rock_(bank.id(cfg.value("rock", "drip.rock"))) {
    searchRadius_ = cfg.value("searchRadius", searchRadius_);
    keepRadius_ = cfg.value("keepRadius", keepRadius_);
    minDepth_ = cfg.value("minDepth", minDepth_);
    maxSkyOpen_ = cfg.value("maxSkyOpen", maxSkyOpen_);
    if (cfg.contains("period")) period_ = vec2(cfg["period"][0].get<float>(), cfg["period"][1].get<float>());
    spotChance_ = cfg.value("spotChance", spotChance_);
    maxPoints_ = cfg.value("maxPoints", maxPoints_);
    raysPerUpdate_ = cfg.value("raysPerUpdate", raysPerUpdate_);
}

void CaveDripSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.generator || !ctx.rays) return;
    const float vs = ctx.voxelSize;
    if (ctx.time >= nextEnvCheck_) {
        nextEnvCheck_ = ctx.time + 1.0;
        const WorldGenerator::ClimateInfo c = ctx.generator->climateAt(ctx.listener.x, ctx.listener.z);
        const bool deep = (c.height - ctx.listener.y) * vs > minDepth_;
        biome_ = deep ? ctx.generator->undergroundBiomeAt(ctx.listener) : -1;
        if (biome_ >= 0) {
            const UndergroundBiome& ub = ctx.generator->undergroundBiomeDef(biome_);
            biomeName_ = ub.name;
            // Water that seeps through the rock; more under humid land, frozen when the surface is cold.
            const float frozen = std::clamp((0.25f - c.temperature) / 0.15f, 0.0f, 1.0f);
            wetness_ = std::clamp(ub.seepage * (0.5f + c.humidity) * (1.0f - 0.8f * frozen), 0.0f, 1.0f);
        } else {
            biomeName_.clear();
            wetness_ = 0.0f;
        }
    }
    // Drips need a ceiling: deep enough below the surface and (almost) no sky above.
    const bool inCave = biome_ >= 0 && ctx.acoustics && ctx.acoustics->skyOpen <= maxSkyOpen_ && wetness_ > 0.0f;
    points_.erase(std::remove_if(points_.begin(), points_.end(),
                                 [&](const DripPoint& p) {
                                     return !inCave || glm::length(p.ceiling - ctx.listener) * vs > keepRadius_;
                                 }),
                  points_.end());
    if (!inCave) return;

    // Look for dripping spots on the ceiling.
    for (int k = 0; k < raysPerUpdate_ && static_cast<int>(points_.size()) < maxPoints_; ++k) {
        rng_ = splitmix64(rng_);
        const float u = hashToFloat(rng_), v = hashToFloat(hashCombine(rng_, 1));
        const float y = 0.3f + 0.7f * u, r = std::sqrt(1.0f - y * y), a = v * 6.2831853f;
        const Acoustics::Hit h = ctx.rays->cast(*ctx.world, ctx.listener, dvec3(std::cos(a) * r, y, std::sin(a) * r),
                                                searchRadius_ / vs);
        if (!h.hit || h.normal.y != -1 || !ctx.materials->isSolid(h.material)) continue;
        // Whether a ceiling spot drips is a property of the spot (same spots every visit), scaled by wetness.
        const u64 spot = hash3(h.voxel.x, h.voxel.y, h.voxel.z, 0xD819);
        if (hashToFloat(spot) > spotChance_ * wetness_) continue;
        const dvec3 ceiling(h.voxel.x + 0.5, static_cast<double>(h.voxel.y), h.voxel.z + 0.5);
        bool near = false;
        for (const DripPoint& p : points_) near |= glm::length(p.ceiling - ceiling) * vs < 1.0;
        if (near) continue;
        const Acoustics::Hit floor = ctx.rays->cast(*ctx.world, ceiling - dvec3(0, 0.5, 0), dvec3(0, -1, 0), 40.0 / vs);
        if (!floor.hit) continue;
        DripPoint p;
        p.ceiling = ceiling;
        p.impact = dvec3(ceiling.x, static_cast<double>(floor.voxel.y + 1), ceiling.z);
        p.pool = ctx.materials->isWater(floor.material);
        p.seed = spot;
        const float rate = std::clamp(wetness_ * (0.4f + 0.6f * hashToFloat(hashCombine(spot, 2))), 0.0f, 1.0f);
        p.period = period_.y + (period_.x - period_.y) * rate;
        p.next = ctx.time + p.period * hashToFloat(hashCombine(spot, 3));
        points_.push_back(p);
    }
    for (DripPoint& p : points_) {
        if (ctx.time < p.next) continue;
        audio.playOneShot(p.pool ? pool_ : rock_, p.impact);
        p.count++;
        // Real drips are nearly periodic per spot, with a little wobble.
        p.next += p.period * (0.85 + 0.3 * hashToFloat(hashCombine(p.seed, p.count)));
        if (p.next < ctx.time) p.next = ctx.time + p.period;
    }
}

std::string CaveDripSounds::status() const {
    if (biome_ < 0) return "keine Hoehle";
    return std::format("{} Naesse {:.2f}, {} Tropfstellen", biomeName_, wetness_, points_.size());
}

void addWorldSoundCauses(AudioSystem& audio) {
    audio.addProvider(std::make_unique<WaterFlowSounds>(audio.bank(), audio.bank().section("water")));
    audio.addProvider(std::make_unique<CaveDripSounds>(audio.bank(), audio.bank().section("caves")));
    audio.addProvider(std::make_unique<ChamberSounds>(audio.bank(), audio.bank().section("chambers")));
    addWeatherSoundCauses(audio);
}

} // namespace vox::audio
