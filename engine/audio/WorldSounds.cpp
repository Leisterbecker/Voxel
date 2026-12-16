#include "audio/WorldSounds.hpp"

#include "audio/Acoustics.hpp"
#include "audio/AudioSystem.hpp"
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
}

WaterFlowSounds::~WaterFlowSounds() {
    // A running scan job keeps its own reference to the shared state.
    pending_.reset();
}

void WaterFlowSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.generator) return;
    if (pending_ && pending_->done.load(std::memory_order_acquire)) {
        apply(ctx, audio, *pending_);
        pending_.reset();
    }
    const double moved = glm::length(dvec2(ctx.listener.x - lastScanPos_.x, ctx.listener.z - lastScanPos_.z)) * ctx.voxelSize;
    if (pending_ || (moved < rescanDistance_ && ctx.time - lastScanTime_ < rescanSeconds_)) return;
    lastScanPos_ = ctx.listener;
    lastScanTime_ = ctx.time;

    // Scan on a worker: only the (pure, thread-safe) generator is read there.
    auto scan = std::make_shared<Scan>();
    scan->center = ctx.listener;
    pending_ = scan;
    const WorldGenerator* gen = ctx.generator;
    const float vs = ctx.voxelSize, radius = radius_ / vs, cell = cellSize_ / vs, minFlow = minFlow_;
    auto job = [scan, gen, vs, radius, cell, minFlow] {
        const float sea = gen->seaLevelVoxels();
        const int n = static_cast<int>(std::ceil(radius / cell));
        const double cx = std::floor(scan->center.x / cell) * cell, cz = std::floor(scan->center.z / cell) * cell;
        for (int j = -n; j <= n; ++j)
            for (int i = -n; i <= n; ++i) {
                if (i * i + j * j > n * n) continue;
                const double x = cx + i * cell, z = cz + j * cell;
                const WorldGenerator::ClimateInfo c = gen->climateAt(x, z);
                const float depth = (sea - c.height) * vs;
                if (depth < 0.05f || c.river < minFlow) continue; // dry, or still water (lake, sea)
                // The water surface is flat (sea level), so the flow is estimated from the channel: strongest in the
                // middle of the channel and where the valley around it is steep (mountain streams).
                const float bankRise = std::max(0.0f, (gen->climateAt(x + 12.0 / vs, z).height +
                                                      gen->climateAt(x - 12.0 / vs, z).height +
                                                      gen->climateAt(x, z + 12.0 / vs).height +
                                                      gen->climateAt(x, z - 12.0 / vs).height) * 0.25f - sea) * vs;
                const float steep = std::clamp(bankRise / 6.0f, 0.0f, 1.0f);
                const float flow = std::clamp(c.river, 0.0f, 1.0f) * (0.45f + 0.55f * steep);
                scan->cells.push_back({static_cast<float>(x), static_cast<float>(z), flow, depth});
            }
        scan->done.store(true, std::memory_order_release);
    };
    if (ctx.jobs) ctx.jobs->submit(5.0f, job);
    else job();
}

void WaterFlowSounds::apply(const CauseContext& ctx, AudioSystem& audio, const Scan& scan) {
    lastCells_ = static_cast<int>(scan.cells.size());
    const float vs = ctx.voxelSize, bin = binSize_ / vs;
    struct Bin {
        double x = 0, z = 0, w = 0;
        float flow = 0, depth = 0;
        int n = 0;
    };
    std::unordered_map<u64, Bin> bins;
    for (const Cell& c : scan.cells) {
        const i64 bx = static_cast<i64>(std::floor(c.x / bin)), bz = static_cast<i64>(std::floor(c.z / bin));
        Bin& b = bins[hash2(bx, bz, 0x3A7E2)];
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
    const float sea = ctx.generator->seaLevelVoxels();
    for (auto& [key, b] : bins) {
        if (b.w <= 0.0) continue;
        dvec3 p(b.x / b.w, std::floor(sea) - 0.5, b.z / b.w);
        // Only where the water really is there (edits can drain it); unloaded chunks trust the generator.
        bool loaded = false;
        const MaterialId m = ctx.world->voxel(floorToVoxel(p), &loaded);
        if (loaded && !ctx.materials->isLiquid(m)) continue;
        p.y += 0.6; // sound sits on the surface
        const float gain = std::clamp(b.flow / (cellsPerBin * 0.6f), 0.15f, 1.0f);
        const double dist = glm::length(p - ctx.listener) * vs;
        cands.push_back({key, p, gain, static_cast<float>(gain / (1.0 + dist * dist / 100.0)), b.depth / b.n > deepWater_});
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

std::string WaterFlowSounds::status() const {
    return std::format("{} Quellen, {} fliessende Zellen", emitters_.size(), lastCells_);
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
        p.pool = ctx.materials->isLiquid(floor.material);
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
}

} // namespace vox::audio
