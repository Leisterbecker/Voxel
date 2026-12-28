#include "WorldSearch.hpp"

#include "core/Profiler.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <thread>

namespace game {

namespace {

constexpr int TILE_SAMPLES = 64;   // samples per tile side
constexpr double SAMPLE_M = 8.0;   // raster; micro-biome patches are 50-100 m wide
constexpr double DRY_MARGIN_M = 0.1;
// Structures (D-T10): placements come from generator columns, which cost far more per area than map samples.
constexpr double STRUCTURE_TILE_M = 64.0, SMALL_STRUCTURE_TILE_M = 32.0, STRUCTURE_MAX_RADIUS_M = 400.0;
constexpr double TOWN_TILE_M = 12000.0, TOWN_RADIUS_M = 400000.0; // drowned towns (D-G56) are rare and cheap to ask for
constexpr double ORE_TILE_M = 160.0, ORE_MAX_RADIUS_M = 2400.0;
constexpr double CHAMBER_TILE_M = 400.0, CHAMBER_MAX_RADIUS_M = 6000.0;

std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

std::vector<SearchTarget> searchTargets(const WorldGenerator& gen) {
    std::vector<SearchTarget> out;
    for (int i = 0; i < gen.surfaceBiomeCount(); ++i) {
        const auto& b = gen.surfaceBiome(i);
        if (b.parent < 0) out.push_back({SearchTarget::Kind::Biome, i, b.name, b.label, {}});
    }
    for (int i = 0; i < gen.surfaceBiomeCount(); ++i) {
        const auto& b = gen.surfaceBiome(i);
        if (b.parent >= 0)
            out.push_back({SearchTarget::Kind::MicroBiome, i, b.name, b.label, gen.surfaceBiome(b.parent).label});
    }
    for (const auto& [kind, label] : gen.pointOfInterestKinds())
        out.push_back({SearchTarget::Kind::Poi, -1, kind, label, {}});
    const auto wonders = gen.wonderKinds();
    for (size_t i = 0; i < wonders.size(); ++i) out.push_back({SearchTarget::Kind::Wonder, static_cast<int>(i), wonders[i].first, wonders[i].second, {}});
    const auto seaCaves = gen.seaCaveKinds(); // D-H23
    for (size_t i = 0; i < seaCaves.size(); ++i) out.push_back({SearchTarget::Kind::SeaCave, static_cast<int>(i), seaCaves[i].first, seaCaves[i].second, {}});
    if (const std::string town = gen.sunkenTownLabel(); !town.empty()) out.push_back({SearchTarget::Kind::Town, 0, "sunken_town", town, {}}); // D-G56
    const auto ores = gen.oreKinds(); // D-H25
    for (size_t i = 0; i < ores.size(); ++i) out.push_back({SearchTarget::Kind::Ore, static_cast<int>(i), ores[i].first, ores[i].second, {}});
    const auto chambers = gen.chamberKinds(); // D-H34
    for (size_t i = 0; i < chambers.size(); ++i) out.push_back({SearchTarget::Kind::Chamber, static_cast<int>(i), chambers[i].first, chambers[i].second, {}});
    const StructureLibrary& lib = gen.structureLibrary();
    const size_t first = out.size();
    for (size_t i = 0; i < lib.count(); ++i)
        out.push_back({SearchTarget::Kind::Structure, static_cast<int>(i), lib.get(static_cast<int>(i)).id,
                       lib.get(static_cast<int>(i)).id, {}});
    std::sort(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    return out;
}

const SearchTarget* findSearchTarget(const std::vector<SearchTarget>& targets, const std::string& query) {
    const std::string q = lowerAscii(query);
    for (const SearchTarget& t : targets)
        if (lowerAscii(t.name) == q || lowerAscii(t.label) == q) return &t;
    for (const SearchTarget& t : targets)
        if (lowerAscii(t.name).find(q) != std::string::npos || lowerAscii(t.label).find(q) != std::string::npos) return &t;
    return nullptr;
}

void WorldSearch::start(const WorldGenerator& gen, const SearchTarget& target, dvec3 from, double maxRadiusM) {
    cancel();
    gen_ = &gen;
    target_ = target;
    from_ = from;
    maxRadiusM_ = maxRadiusM;
    searchedM_ = 0;
    result_ = {};
    shared_ = std::make_shared<Shared>();
    running_ = true;
    const double vs = gen.voxelSize();

    match_.assign(static_cast<size_t>(gen.surfaceBiomeCount()), 0);
    if (target.kind == SearchTarget::Kind::Biome || target.kind == SearchTarget::Kind::MicroBiome) {
        for (int i = 0; i < gen.surfaceBiomeCount(); ++i) {
            const int parent = gen.surfaceBiome(i).parent;
            match_[i] = target.kind == SearchTarget::Kind::MicroBiome ? i == target.biome
                                                                       : (parent >= 0 ? parent : i) == target.biome;
        }
    }
    stepVox_ = std::max<i64>(1, std::llround(SAMPLE_M / vs));
    tileVox_ = stepVox_ * TILE_SAMPLES;
    if (target.kind == SearchTarget::Kind::Structure) {
        // Small ground cover (ferns, mushrooms) only exists in the finest columns.
        const VoxelModel& m = gen.structureLibrary().get(target.biome).variants[0].mips[0];
        structureLevel_ = m.size().y * vs < 1.5 ? 0 : 1;
        tileVox_ = std::max<i64>(1, std::llround((structureLevel_ == 0 ? SMALL_STRUCTURE_TILE_M : STRUCTURE_TILE_M) / vs));
        maxRadiusM_ = std::min(maxRadiusM_, STRUCTURE_MAX_RADIUS_M);
    }
    if (target.kind == SearchTarget::Kind::Town) {
        tileVox_ = std::max<i64>(1, std::llround(TOWN_TILE_M / vs));
        maxRadiusM_ = std::max(maxRadiusM_, TOWN_RADIUS_M);
    }
    if (target.kind == SearchTarget::Kind::Ore) { // deposits (D-H25) are small, and there are many of them
        tileVox_ = std::max<i64>(1, std::llround(ORE_TILE_M / vs));
        maxRadiusM_ = std::min(maxRadiusM_, ORE_MAX_RADIUS_M);
    }
    if (target.kind == SearchTarget::Kind::Chamber) { // laying out a cell takes a while, and most kinds are near
        tileVox_ = std::max<i64>(1, std::llround(CHAMBER_TILE_M / vs));
        maxRadiusM_ = std::min(maxRadiusM_, CHAMBER_MAX_RADIUS_M);
    }
    tileX_ = static_cast<i64>(std::floor(from.x / static_cast<double>(tileVox_)));
    tileZ_ = static_cast<i64>(std::floor(from.z / static_cast<double>(tileVox_)));
    ring_ = -1;
    planned_ = target.kind == SearchTarget::Kind::Poi && (target.name == "portal_shrine" || target.name == "portal_stone_place") && !gen.portalShrinePlan().empty();
    if (!planned_) {
        submitRing();
        return;
    }
    shared_->pending++;
    jobs_.submit(
        -1.0f,
        [sh = shared_, g = gen_, stone = target.name == "portal_stone_place", from] {
            VOX_PROFILE_SCOPE("Suche: Portalschrein");
            auto plan = g->portalShrinePlan();
            std::sort(plan.begin(), plan.end(), [&](const auto& a, const auto& b) { return glm::length(a.at - dvec2(from.x, from.z)) < glm::length(b.at - dvec2(from.x, from.z)); });
            Best best;
            const double south = 6.0 / g->voxelSize(); // finish() stands the player this far south of a place
            for (const auto& p : plan) {
                if (sh->cancelled || best.d2 < 1e299) break;
                const auto s = g->portalShrineByName(p.name);
                if (!s) continue;
                dvec3 at = s->exit;
                std::string name = s->name;
                if (stone) {
                    std::vector<WorldGenerator::PortalStone> stones;
                    g->portalStonesNear(s->pos, 3000.0 / g->voxelSize(), stones);
                    if (stones.empty()) continue;
                    at = stones[0].pos + dvec3(0.0, 0.0, south * 0.5), name = "Portalstein (" + stones[0].target + ")";
                }
                const dvec2 d(at.x - from.x, at.z - from.z);
                best = {glm::dot(d, d), at - dvec3(0.0, 0.0, south), name};
            }
            {
                std::lock_guard lock(sh->mutex);
                sh->dry = best;
            }
            sh->pending--;
        },
        "Suche");
}

void WorldSearch::submitRing() {
    ++ring_;
    const double vs = gen_->voxelSize();
    const float dryMargin = static_cast<float>(DRY_MARGIN_M / vs);
    auto match = std::make_shared<const std::vector<u8>>(match_);
    for (i64 dz = -ring_; dz <= ring_; ++dz)
        for (i64 dx = -ring_; dx <= ring_; ++dx) {
            if (std::max(std::abs(dx), std::abs(dz)) != ring_) continue;
            shared_->pending++;
            const i64 x0 = (tileX_ + dx) * tileVox_, z0 = (tileZ_ + dz) * tileVox_;
            if (target_.kind == SearchTarget::Kind::Structure) {
                jobs_.submit(
                    -1.0f,
                    [sh = shared_, g = gen_, structure = target_.biome, level = structureLevel_, x0, z0, size = tileVox_,
                     from = from_] {
                        if (!sh->cancelled) {
                            VOX_PROFILE_SCOPE("Suche: Struktur-Kachel");
                            const double half = 0.5 * static_cast<double>(size);
                            const dvec3 c(static_cast<double>(x0) + half, from.y, static_cast<double>(z0) + half);
                            Best best;
                            for (const Placement& p : g->placementsNear(c, half * 1.415, level)) {
                                if (p.structure != structure || p.anchor.x < x0 || p.anchor.x >= x0 + size ||
                                    p.anchor.z < z0 || p.anchor.z >= z0 + size)
                                    continue;
                                const double d2 = (static_cast<double>(p.anchor.x) - from.x) * (static_cast<double>(p.anchor.x) - from.x) +
                                                  (static_cast<double>(p.anchor.z) - from.z) * (static_cast<double>(p.anchor.z) - from.z);
                                if (d2 < best.d2) best = {d2, dvec3(p.anchor), {}};
                            }
                            std::lock_guard lock(sh->mutex);
                            if (best.d2 < sh->dry.d2) sh->dry = best;
                        }
                        sh->pending--;
                    },
                    "Suche");
                continue;
            }
            if (target_.kind == SearchTarget::Kind::Wonder) {
                jobs_.submit(
                    -1.0f,
                    [sh = shared_, g = gen_, x0, z0, size = tileVox_, from = from_, kind = target_.biome] {
                        if (!sh->cancelled) {
                            VOX_PROFILE_SCOPE("Suche: Wunder-Kachel");
                            const double half = 0.5 * static_cast<double>(size);
                            std::vector<WonderInfo> found;
                            g->wondersNear(dvec3(static_cast<double>(x0) + half, 0.0, static_cast<double>(z0) + half), half, found);
                            Best best;
                            for (const WonderInfo& w : found) {
                                if (static_cast<int>(w.wonder->kind) != kind || w.position.x < x0 || w.position.x >= x0 + size || w.position.z < z0 || w.position.z >= z0 + size) continue;
                                const dvec2 d(w.position.x - from.x, w.position.z - from.z);
                                if (const double d2 = glm::dot(d, d); d2 < best.d2) best = {d2, w.entry, w.label};
                            }
                            std::lock_guard lock(sh->mutex);
                            if (best.d2 < sh->dry.d2) sh->dry = best;
                        }
                        sh->pending--;
                    },
                    "Suche");
                continue;
            }
            if (target_.kind == SearchTarget::Kind::SeaCave) {
                jobs_.submit(
                    -1.0f,
                    [sh = shared_, g = gen_, x0, z0, size = tileVox_, from = from_, kind = target_.biome] {
                        if (!sh->cancelled) {
                            VOX_PROFILE_SCOPE("Suche: Meereshoehlen-Kachel");
                            const double half = 0.5 * static_cast<double>(size);
                            std::vector<SeaCaveInfo> found;
                            g->seaCavesNear(dvec3(static_cast<double>(x0) + half, 0.0, static_cast<double>(z0) + half), half, found);
                            Best best;
                            for (const SeaCaveInfo& w : found) {
                                const bool hideout = kind == 4; // the smugglers (D-H24) follow the kinds of SeaCave
                                if ((hideout ? !w.cave->hideout : static_cast<int>(w.cave->kind) != kind) || w.cave->origin.x < x0 || w.cave->origin.x >= x0 + size || w.cave->origin.z < z0 || w.cave->origin.z >= z0 + size) continue;
                                const dvec2 d(w.cave->origin.x - from.x, w.cave->origin.z - from.z);
                                if (const double d2 = glm::dot(d, d); d2 < best.d2) best = {d2, hideout ? w.hideout : w.entry, hideout ? g->seaCaveKinds()[4].second : w.label};
                            }
                            std::lock_guard lock(sh->mutex);
                            if (best.d2 < sh->dry.d2) sh->dry = best;
                        }
                        sh->pending--;
                    },
                    "Suche");
                continue;
            }
            if (target_.kind == SearchTarget::Kind::Chamber) {
                jobs_.submit(
                    -1.0f,
                    [sh = shared_, g = gen_, x0, z0, size = tileVox_, from = from_, kind = target_.biome] {
                        if (!sh->cancelled) {
                            VOX_PROFILE_SCOPE("Suche: Kammer-Kachel");
                            // As deep as one gets on foot, or around a player who is deeper than that.
                            const double half = 0.5 * static_cast<double>(size), v = 1.0 / g->voxelSize();
                            const double top = static_cast<double>(g->surfaceAt(x0 + size / 2, z0 + size / 2).height) + 50.0 * v, low = std::min(top - 650.0 * v, from.y - 250.0 * v);
                            std::vector<ChamberInfo> found;
                            g->chambersNear(dvec3(static_cast<double>(x0) + half, 0.5 * (top + low), static_cast<double>(z0) + half), dvec3(half, 0.5 * (top - low), half), found);
                            Best best;
                            for (const ChamberInfo& w : found) {
                                if (w.chamber->type != kind) continue;
                                const dvec2 d(w.entry.x - from.x, w.entry.z - from.z);
                                if (const double d2 = glm::dot(d, d); d2 < best.d2) best = {d2, w.entry, w.label};
                            }
                            std::lock_guard lock(sh->mutex);
                            if (best.d2 < sh->dry.d2) sh->dry = best;
                        }
                        sh->pending--;
                    },
                    "Suche");
                continue;
            }
            if (target_.kind == SearchTarget::Kind::Town) {
                jobs_.submit(
                    -1.0f,
                    [sh = shared_, g = gen_, x0, z0, size = tileVox_, from = from_] {
                        if (!sh->cancelled) {
                            VOX_PROFILE_SCOPE("Suche: Staedte-Kachel");
                            Best best;
                            for (const auto& t : g->sunkenTownsNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + size), static_cast<double>(z0 + size))) {
                                const dvec2 d(t.position.x - from.x, t.position.z - from.z);
                                if (const double d2 = glm::dot(d, d); d2 < best.d2) best = {d2, dvec3(t.position.x, g->surfaceAt(t.position.x, t.position.z).height, t.position.z), t.label};
                            }
                            std::lock_guard lock(sh->mutex);
                            if (best.d2 < sh->dry.d2) sh->dry = best;
                        }
                        sh->pending--;
                    },
                    "Suche");
                continue;
            }
            if (target_.kind == SearchTarget::Kind::Ore) {
                jobs_.submit(
                    -1.0f,
                    [sh = shared_, g = gen_, x0, z0, size = tileVox_, from = from_, kind = target_.biome] {
                        if (!sh->cancelled) {
                            VOX_PROFILE_SCOPE("Suche: Erz-Kachel");
                            const double half = 0.5 * static_cast<double>(size);
                            const dvec3 c(static_cast<double>(x0) + half, 0.0, static_cast<double>(z0) + half);
                            const double y = std::min(from.y, static_cast<double>(g->surfaceAt(c.x, c.z).height)); // as deep as one stands
                            const double reach = 150.0 / g->voxelSize(), at = g->oreHeight(kind, c.x, c.z); // some kinds lie far below (D-H28)
                            std::vector<OreInfo> found, deep;
                            g->oresNear(dvec3(c.x, y, c.z), dvec3(half, reach, half), found);
                            if (!std::isnan(at) && std::abs(at - y) > 0.5 * reach) {
                                g->oresNear(dvec3(c.x, at, c.z), dvec3(half, reach, half), deep);
                                found.insert(found.end(), deep.begin(), deep.end());
                            }
                            Best best;
                            for (const OreInfo& o : found) {
                                if (o.kind != kind || o.position.x < x0 || o.position.x >= x0 + size || o.position.z < z0 || o.position.z >= z0 + size) continue;
                                const dvec2 d(o.position.x - from.x, o.position.z - from.z);
                                if (const double d2 = glm::dot(d, d); d2 < best.d2) best = {d2, o.position, o.label};
                            }
                            std::lock_guard lock(sh->mutex);
                            if (best.d2 < sh->dry.d2) sh->dry = best;
                        }
                        sh->pending--;
                    },
                    "Suche");
                continue;
            }
            if (target_.kind == SearchTarget::Kind::Poi) {
                jobs_.submit(
                    -1.0f,
                    [sh = shared_, g = gen_, kind = target_.name, x0, z0, size = tileVox_, from = from_] {
                        if (!sh->cancelled) {
                            VOX_PROFILE_SCOPE("Suche: Orte-Kachel");
                            // Circle around the tile, keep what lies in the tile (each place is found once).
                            const double half = 0.5 * static_cast<double>(size);
                            const dvec3 c(static_cast<double>(x0) + half, from.y, static_cast<double>(z0) + half);
                            Best best;
                            for (const PointOfInterest& p : g->pointsOfInterest(c, half * 1.415)) {
                                if (p.kind != kind || p.position.x < x0 || p.position.x >= x0 + size ||
                                    p.position.z < z0 || p.position.z >= z0 + size)
                                    continue;
                                const double d2 = (p.position.x - from.x) * (p.position.x - from.x) +
                                                  (p.position.z - from.z) * (p.position.z - from.z);
                                if (d2 < best.d2) best = {d2, p.position, p.name};
                            }
                            std::lock_guard lock(sh->mutex);
                            if (best.d2 < sh->dry.d2) sh->dry = best;
                        }
                        sh->pending--;
                    },
                    "Suche");
                continue;
            }
            jobs_.submit(
                -1.0f,
                [sh = shared_, g = gen_, match, x0, z0, step = stepVox_, from = from_, dryMargin] {
                    if (!sh->cancelled) {
                        VOX_PROFILE_SCOPE("Suche: Biom-Kachel");
                        thread_local std::vector<MapSample> samples;
                        samples.resize(static_cast<size_t>(TILE_SAMPLES) * TILE_SAMPLES);
                        g->sampleSurfaceGrid(x0, z0, TILE_SAMPLES, TILE_SAMPLES, static_cast<int>(step), samples.data());
                        Best dry, any;
                        for (int j = 0; j < TILE_SAMPLES; ++j)
                            for (int i = 0; i < TILE_SAMPLES; ++i) {
                                const MapSample& s = samples[static_cast<size_t>(i) + static_cast<size_t>(j) * TILE_SAMPLES];
                                if (!(*match)[s.biome]) continue;
                                const double x = static_cast<double>(x0 + i * step), z = static_cast<double>(z0 + j * step);
                                const double d2 = (x - from.x) * (x - from.x) + (z - from.z) * (z - from.z);
                                const dvec3 pos(x, std::max(s.height, s.water), z);
                                if (d2 < any.d2) any = {d2, pos, {}};
                                if (s.height >= s.water - dryMargin && d2 < dry.d2) dry = {d2, pos, {}};
                            }
                        std::lock_guard lock(sh->mutex);
                        if (dry.d2 < sh->dry.d2) sh->dry = dry;
                        if (any.d2 < sh->any.d2) sh->any = any;
                    }
                    sh->pending--;
                },
                "Suche");
        }
}

bool WorldSearch::update() {
    if (!running_ || shared_->pending > 0) return false;
    Best dry, any;
    {
        std::lock_guard lock(shared_->mutex);
        dry = shared_->dry;
        any = shared_->any;
    }
    if (planned_) {
        finish(dry);
        return true;
    }
    // All points of the next ring are at least ring_ tiles away from the start.
    const double vs = gen_->voxelSize();
    const double safe = static_cast<double>(ring_) * static_cast<double>(tileVox_);
    searchedM_ = safe * vs;
    if (dry.d2 <= safe * safe) {
        finish(dry);
        return true;
    }
    if (searchedM_ >= maxRadiusM_) {
        finish(dry.d2 < 1e299 ? dry : any); // under water only if there is no dry spot at all
        return true;
    }
    submitRing();
    return false;
}

void WorldSearch::finish(const Best& best) {
    running_ = false;
    result_ = {};
    if (best.d2 >= 1e299) return;
    result_.found = true;
    result_.position = best.pos;
    if (target_.kind == SearchTarget::Kind::Poi || target_.kind == SearchTarget::Kind::Structure) {
        // Next to the place on the ground, not inside its well or tower (like `tp <ort>`); structures: south of
        // their footprint, so the camera (looking north) sees them.
        double offsetM = 6.0;
        if (target_.kind == SearchTarget::Kind::Structure) {
            const VoxelModel& m = gen_->structureLibrary().get(target_.biome).variants[0].mips[0];
            const ivec3 sz = m.size(), a = m.anchor();
            offsetM = std::max({a.x, sz.x - a.x, a.z, sz.z - a.z}) * gen_->voxelSize() + 2.0;
        }
        const dvec2 xz(best.pos.x, best.pos.z + offsetM / gen_->voxelSize());
        const auto s = gen_->surfaceAt(xz.x, xz.y);
        result_.position = dvec3(xz.x, std::max<double>(s.height, gen_->seaLevelVoxels()), xz.y);
    }
    result_.distanceM = std::sqrt(best.d2) * gen_->voxelSize();
    result_.name = best.name.empty() ? target_.label : best.name;
}

void WorldSearch::cancel() {
    if (shared_) {
        shared_->cancelled = true; // queued jobs return immediately, running ones finish their tile
        while (shared_->pending > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    running_ = false;
}

WorldSearch::Result WorldSearch::run(const WorldGenerator& gen, const SearchTarget& target, dvec3 from, double maxRadiusM) {
    start(gen, target, from, maxRadiusM);
    while (!update()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return result_;
}

} // namespace game
