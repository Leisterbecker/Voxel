// Small spots (D-G44): patches of a few to some thirty meters that differ from the biome around them - a mossy hollow
// with a pool, a thicket, an island of one flower, a heap of stones. Unlike the micro-biomes (thresholds in a noise
// field) each one is a single shape with its own size, outline, ground, plants and often a slight rise or hollow.
//
// One spot at most per cell of three grids (small, medium, large cells); it lies wholly inside its cell, so a position
// only looks at three cells. What grows where is decided at the centre: biome, site, slope. Spots lie on top of
// compose(): places, caves and the hydrology see the land without them, and spots keep clear of places and cave mouths.
// Data: biomes.json "spots". Only with the planet map.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace vox {

namespace {
float smooth(float a, float b, float v) {
    const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
vec2 pairOf(const nlohmann::json& j, const char* key, vec2 fallback) {
    if (!j.contains(key)) return fallback;
    const auto& v = j[key];
    return v.is_array() ? vec2(v[0].get<float>(), v[1].get<float>()) : vec2(v.get<float>());
}
constexpr float FRAY = 1.3f; // the outline wanders up to this many radii out
} // namespace

void WorldGenerator::loadSpots(const nlohmann::json& j, const std::function<int(const std::string&)>& biomeIndex) {
    const double toVox = 1.0 / voxelSize_;
    static std::atomic<u64> generation{1};
    spotGeneration_ = generation.fetch_add(1);
    const auto& cells = j.at("cells");
    if (cells.size() != spotCells_.size()) throw std::runtime_error("spots: three cell sizes expected");
    for (size_t i = 0; i < spotCells_.size(); ++i) {
        spotCells_[i].size = cells[i].at("size").get<double>() * toVox;
        spotCells_[i].cover = cells[i].value("cover", 0.7f);
        spotCells_[i].density = cells[i].value("density", 1.0f);
    }
    spotFlowers_ = j.value("flowersAround", 1.0f);
    const auto structure = [&](const std::string& id) {
        const int i = structures_.index(id);
        if (i < 0) throw std::runtime_error("spots: unknown structure " + id);
        return i;
    };
    for (const auto& k : j.at("kinds")) {
        SpotKind s;
        s.name = k.at("name").get<std::string>();
        s.label = k.value("label", s.name);
        const std::string where = k.value("cell", "small");
        s.cell = where == "large" ? 2 : where == "medium" ? 1 : where == "small" ? 0 : -1;
        if (s.cell < 0) throw std::runtime_error("spots: " + s.name + ": unknown cell " + where);
        s.chance = k.at("chance").get<float>();
        s.groups = k.value("groups", 400.0f) * static_cast<float>(toVox);
        s.seed = std::hash<std::string>{}(s.name) ^ 0x5B07;
        s.radius = pairOf(k, "radius", {2.0f, 4.0f}) * static_cast<float>(toVox);
        s.skew = k.value("skew", 1.6f);
        s.stretch = pairOf(k, "stretch", {1.0f, 1.7f});
        if (s.radius.y * FRAY * 2.0f > spotCells_[s.cell].size) throw std::runtime_error("spots: " + s.name + " is larger than its cell");
        s.slope = k.value("slope", 0.45f);
        s.rise = pairOf(k, "rise", {0.0f, 0.0f}) * static_cast<float>(toVox);
        s.water = pairOf(k, "water", {0.0f, 0.0f}) * static_cast<float>(toVox);
        if (k.contains("bed")) s.bed = k["bed"] == "@rock" ? SPOT_ROCK : mats_.id(k["bed"].get<std::string>());
        if (k.contains("site")) s.site.parse(k["site"]);
        s.nearWater = k.value("nearWater", false);
        s.flora = k.value("flora", true);
        s.grass = k.value("grass", 1.0f);
        s.grassHeight = k.value("grassHeight", 1.0f);
        if (k.contains("flowers")) {
            s.flowerDensity = k["flowers"].value("density", 0.1f);
            for (const auto& m : k["flowers"].at("materials")) s.flowers.push_back(mats_.id(m.get<std::string>()));
        }
        if (k.contains("keep")) {
            const auto& v = k["keep"];
            s.keep = vec3(v.value("floor", 1.0f), v.value("canopy", 1.0f), v.value("understory", 1.0f)); // by layer role
        }
        if (k.contains("ground"))
            for (const auto& g : k["ground"]) {
                SpotKind::Ground p;
                p.material = g.at("material").get<std::string>() == "@rock" ? SPOT_ROCK : mats_.id(g["material"].get<std::string>());
                p.threshold = shareThreshold(g.value("share", 1.0f));
                p.all = g.value("share", 1.0f) >= 1.0f;
                p.scale = g.value("scale", 1.5f) * static_cast<float>(toVox);
                p.range = pairOf(g, "ring", {0.0f, 1.0f});
                s.ground.push_back(p);
            }
        if (k.contains("plants"))
            for (const auto& v : k["plants"]) {
                SpotKind::Plant p;
                const std::string layer = v.value("layer", "floor");
                for (size_t i = 0; i < layers_.size(); ++i)
                    if (layers_[i].name == layer) p.layer = static_cast<int>(i);
                if (p.layer < 0) throw std::runtime_error("spots: " + s.name + ": unknown layer " + layer);
                p.structure = structure(v.at("structure").get<std::string>());
                p.density = v.at("density").get<float>();
                p.range = pairOf(v, "ring", {0.0f, 1.0f});
                s.layers |= 1u << p.layer;
                s.plants.push_back(p);
                const Structure& st = structures_.get(p.structure);
                double needed = st.radiusMeters * toVox + 2.0;
                for (const auto& comp : st.companions)
                    needed = std::max(needed, (comp.distance.y + structures_.get(comp.structure).radiusMeters) * toVox + 2.0);
                if (layers_[p.layer].maxRadius < needed) {
                    log::info("Vegetation layer '{}': maxRadius raised to {:.1f} m for '{}' (spot {})", layers_[p.layer].name, needed * voxelSize_, st.id, s.name);
                    layers_[p.layer].maxRadius = needed;
                }
            }
        for (const char* key : {"centre", "around"}) {
            if (!k.contains(key)) continue;
            for (const auto& v : k[key]) {
                SpotKind::Piece p;
                for (const auto& n : v.at("structures")) p.structures.push_back(structure(n.get<std::string>()));
                p.chance = v.value("chance", 1.0f);
                const vec2 count = pairOf(v, "count", {1.0f, 1.0f});
                p.count = ivec2(static_cast<int>(count.x), static_cast<int>(count.y));
                p.distance = pairOf(v, "distance", std::string(key) == "centre" ? vec2(0.0f) : vec2(0.3f, 0.9f));
                p.clear = v.value("clear", 0.0f) * static_cast<float>(toVox);
                for (int st : p.structures) {
                    const float r = structures_.get(st).radiusMeters;
                    p.maxLevel = std::max(p.maxLevel, r < 0.7f ? 1 : r < 1.5f ? 2 : r < 3.0f ? 3 : 5);
                    double reach = r * toVox * 1.42 + 2.0;
                    for (const auto& comp : structures_.get(st).companions) reach = std::max(reach, (comp.distance.y + structures_.get(comp.structure).radiusMeters) * toVox * 1.42);
                    spotCells_[s.cell].pieceReach = std::max(spotCells_[s.cell].pieceReach, reach);
                }
                s.pieces.push_back(std::move(p));
            }
        }
        s.shaped = s.water.y > 0.0f || s.rise != vec2(0.0f) || !s.pieces.empty();
        // Biomes: by name, micro-biome of it, or akin to it; "only" = this very biome.
        s.biomes.assign(surface_.size(), 0);
        const auto mark = [&](const char* key, u8 value) {
            if (!k.contains(key)) return;
            for (const auto& n : k[key]) {
                const int b = biomeIndex(n.get<std::string>());
                for (size_t i = 0; i < surface_.size(); ++i)
                    if (static_cast<int>(i) == b || rootBiome(static_cast<int>(i)) == b || surface_[i].variantOf == b) s.biomes[i] = value;
            }
        };
        mark("biomes", 1);
        mark("notIn", 0);
        spotKinds_.push_back(std::move(s));
    }
    if (spotKinds_.size() > 65534) throw std::runtime_error("spots: at most 65534 kinds"); // Column::spot
    // Kinds per cell size and biome, the largest first look at the chance.
    for (size_t c = 0; c < spotCells_.size(); ++c) {
        spotCells_[c].kinds.resize(surface_.size());
        for (size_t b = 0; b < surface_.size(); ++b)
            for (size_t i = 0; i < spotKinds_.size(); ++i)
                if (spotKinds_[i].cell == static_cast<int>(c) && spotKinds_[i].biomes[b]) spotCells_[c].kinds[b].push_back(static_cast<int>(i));
    }
    log::info("Small spots: {} kinds", spotKinds_.size());
}

// The spot of a cell, remembered per thread: every column asks for the same few cells again and again.
const WorldGenerator::SpotCell& WorldGenerator::spotCell(int size, i64 cx, i64 cz) const {
    const SandScope still(0.0f); // D-G51
    struct Entry {
        u64 generation = 0;
        int size = -1;
        i64 cx = 0, cz = 0;
        SpotCell cell;
    };
    constexpr size_t SLOTS = 2048;
    thread_local std::vector<Entry> cache(SLOTS);
    Entry& e = cache[hash3(cx, size, cz, 0x5B0C) % SLOTS];
    if (e.generation != spotGeneration_ || e.size != size || e.cx != cx || e.cz != cz) {
        const SpotCell made = makeSpot(size, cx, cz); // may look at other cells and move entries around
        e.generation = spotGeneration_, e.size = size, e.cx = cx, e.cz = cz, e.cell = made;
    }
    return e.cell;
}

WorldGenerator::SpotCell WorldGenerator::makeSpot(int size, i64 cx, i64 cz) const {
    const SpotGrid& grid = spotCells_[size];
    SpotCell out;
    Rng rng(hash3(cx, 0x5B00 + size, cz, static_cast<u64>(seed_)));
    const float roll = rng.uniform();
    if (roll >= grid.cover) return out;
    // A first centre anywhere in the cell decides the kind; the spot is then moved to fit.
    dvec2 p((static_cast<double>(cx) + 0.2 + 0.6 * rng.uniform()) * grid.size, (static_cast<double>(cz) + 0.2 + 0.6 * rng.uniform()) * grid.size);
    const Raw raw = sampleRaw(p.x, p.y);
    const Composed c = compose(raw, p.x, p.y, false);
    const std::vector<int>& kinds = grid.kinds[c.biome];
    if (kinds.empty() || c.river > 0.0f || c.crag != 0.0f || c.rawHeight < std::max(seaLevel_, c.water) + 0.3f / voxelSize_) return out;
    const float slope = glm::length(c.gradient);
    SiteInfo si = site(raw, c, p.x, p.y);
    bool edge = false;
    thread_local std::vector<std::pair<float, int>> weights;
    weights.clear();
    float sum = 0.0f;
    for (int i : kinds) {
        const SpotKind& k = spotKinds_[i];
        if (slope > k.slope) continue;
        if (k.site.usesEdge && !edge) si.edge = edgeAt(raw, c.biome, p.x, p.y, c.rawHeight - c.lift), edge = true;
        // Each kind has its own districts: common in one valley, missing in the next.
        const float g = std::clamp(1.0f + 1.5f * vnoise(p.x, p.y, k.groups, k.seed), 0.0f, 2.5f);
        const float w = k.chance * grid.density * g * k.site.factor(si);
        if (w > 0.0f) sum += w, weights.emplace_back(w, i);
    }
    if (sum <= 0.0f) return out;
    float u = roll / grid.cover * std::max(1.0f, sum); // below 1 some cells stay empty
    int kind = -1;
    for (const auto& [w, i] : weights)
        if ((u -= w) < 0.0f) {
            kind = i;
            break;
        }
    if (kind < 0) return out;
    const SpotKind& k = spotKinds_[kind];
    out.radius = glm::mix(k.radius.x, k.radius.y, std::pow(rng.uniform(), k.skew));
    const float stretch = glm::mix(k.stretch.x, k.stretch.y, rng.uniform()), az = rng.range(0.0f, 3.14159f);
    const double reach = out.radius * FRAY;
    out.center = glm::clamp(p, dvec2(cx, cz) * grid.size + reach, dvec2(cx + 1, cz + 1) * grid.size - reach);
    out.along = vec2(std::cos(az), std::sin(az));
    out.squeeze = std::sqrt(stretch);
    out.hash = rng.next();
    out.rise = glm::mix(k.rise.x, k.rise.y, rng.uniform());
    // Clear of places, their tracks, cave mouths and the border wall.
    const double free = reach + 1.5 / voxelSize_;
    std::vector<dvec3> places;
    reservedCircles(out.center.x - free, out.center.y - free, out.center.x + free, out.center.y + free, places);
    for (const dvec3& r : places)
        if (glm::length(dvec2(r.x, r.y) - out.center) < r.z + free) return SpotCell{};
    std::vector<const CaveEntrance*> mouths;
    entrancesNear(out.center.x - free, out.center.y - free, out.center.x + free, out.center.y + free, mouths);
    if (!mouths.empty()) return SpotCell{};
    if (wallLine(out.center, free + 12.0 / voxelSize_).near) return SpotCell{};
    if (k.shaped) {
        if (onGroundFeature(out.center.x, out.center.y, c.biome, slope)) return SpotCell{};
        Segments paths;
        poiPathsNear(out.center.x - free, out.center.y - free, out.center.x + free, out.center.y + free, paths);
        if (!paths.empty() && poiPathDistance(paths, out.center.x, out.center.y) < free) return SpotCell{};
        if ((k.water.y > 0.0f || out.rise != 0.0f) && !k.nearWater && c.waterDist < free + 2.0 / voxelSize_) return SpotCell{};
        // Pools and centre pieces don't lie in the pool of a larger spot.
        for (int s = size + 1; s < static_cast<int>(spotCells_.size()); ++s)
            for (int q = 0; q < 4; ++q) {
                const dvec2 at = out.center + dvec2(q & 1 ? reach : -reach, q & 2 ? reach : -reach);
                const SpotCell big = spotCell(s, static_cast<i64>(std::floor(at.x / spotCells_[s].size)), static_cast<i64>(std::floor(at.y / spotCells_[s].size)));
                if (big.kind >= 0 && (spotKinds_[big.kind].water.y > 0.0f || !spotKinds_[big.kind].pieces.empty()) &&
                    glm::length(big.center - out.center) < reach + big.radius * FRAY) return SpotCell{};
            }
    }
    if (k.water.y > 0.0f) {
        // The pool stands level with the lowest point of its rim; on ground that falls too much there is none.
        float low = 1e30f, high = -1e30f;
        for (int i = 0; i < 16; ++i) {
            const double a = i * 0.3927, d = out.radius * (i & 1 ? 1.15 : 1.0);
            const dvec2 q = out.center + dvec2(std::cos(a), std::sin(a)) * d;
            const Composed e = compose(sampleRaw(q.x, q.y, false), q.x, q.y, false);
            if (e.water > -1e29f) return SpotCell{};
            low = std::min(low, e.rawHeight), high = std::max(high, e.rawHeight);
        }
        if (high - low > std::min(0.3f * out.radius, 1.3f / voxelSize_) || low <= seaLevel_ + 0.5f / voxelSize_) return SpotCell{};
        out.level = std::floor(low - 0.1f / voxelSize_) + 0.4f;
        out.depth = glm::mix(k.water.x, k.water.y, rng.uniform());
    }
    out.kind = kind;
    return out;
}

WorldGenerator::SpotHit WorldGenerator::applySpots(Composed& c, double x, double z, int level) const {
    SpotHit hit;
    if (spotKinds_.empty() || c.rawHeight < std::max(seaLevel_, c.water)) return hit;
    for (int s = 0; s < static_cast<int>(spotCells_.size()); ++s) {
        const double size = spotCells_[s].size;
        if (static_cast<double>(1 << level) * 5.0 > size) continue; // too small to see on this level
        const SpotCell& cell = spotCell(s, static_cast<i64>(std::floor(x / size)), static_cast<i64>(std::floor(z / size)));
        if (cell.kind < 0) continue;
        const vec2 d(static_cast<float>(x - cell.center.x), static_cast<float>(z - cell.center.y));
        const float reach = cell.radius * FRAY;
        if (glm::dot(d, d) >= reach * reach) continue;
        // Ragged ellipse: 0 in the middle, 1 at the rim.
        const vec2 q(glm::dot(d, cell.along) / cell.squeeze, (d.y * cell.along.x - d.x * cell.along.y) * cell.squeeze);
        float t = glm::length(q) / cell.radius;
        t *= 1.0f + 0.32f * vnoise(x, z, cell.radius * 0.75f + 3.0f, cell.hash) + 0.14f * vnoise(x, z, cell.radius * 0.2f + 2.0f, cell.hash + 1);
        t = std::max(t, glm::length(d) / reach); // never beyond the cell
        if (c.sandMoved != 0.0f) t = std::max(t, smooth(0.3f, 1.2f, std::abs(c.sandMoved) * voxelSize_)); // a dune went over it (D-G51)
        if (t >= 1.0f) continue;
        const SpotKind& k = spotKinds_[cell.kind];
        if (cell.rise != 0.0f) c.rawHeight += cell.rise * (1.0f - smooth(0.15f, 1.0f, t)) * (1.0f + 0.35f * vnoise(x, z, cell.radius * 0.35f + 3.0f, cell.hash + 2));
        if (cell.depth > 0.0f && c.water <= -1e29f) {
            const float rim = cell.level + 0.7f;
            if (t < 0.8f) c.rawHeight = std::min(rim, cell.level - cell.depth * (1.0f - smooth(0.25f, 0.8f, t)) * (1.0f + 0.3f * vnoise(x, z, cell.radius * 0.4f + 3.0f, cell.hash + 3)) + 0.7f * smooth(0.72f, 0.8f, t));
            else c.rawHeight = std::max(rim, glm::mix(rim, c.rawHeight, smooth(0.8f, 1.0f, t)));
            if (c.rawHeight < cell.level) c.water = cell.level, c.waterKind = 2;
            c.waterDist = std::min(c.waterDist, std::max(0.0f, (t - 0.7f) * cell.radius));
        }
        if (hit.kind < 0) hit = {cell.kind, t, cell.hash, glm::length(d)};
    }
    c.height = c.rawHeight;
    return hit;
}

MaterialId WorldGenerator::spotGround(const SpotHit& hit, double x, double z, bool wet) const {
    const SpotKind& k = spotKinds_[hit.kind];
    if (wet) return k.bed;
    // The rim breaks up into crumbs instead of ending at a line.
    if (hit.t > 0.82f && hashToFloat(hash2(static_cast<i64>(std::floor(x)), static_cast<i64>(std::floor(z)), hit.hash)) < (hit.t - 0.82f) * 5.0f) return AIR;
    for (size_t i = 0; i < k.ground.size(); ++i) {
        const SpotKind::Ground& g = k.ground[i];
        if (hit.t < g.range.x || hit.t > g.range.y) continue;
        if (g.all || vnoise(x, z, g.scale, k.seed + i) + 0.25f * vnoise(x, z, g.scale * 0.3f, k.seed + 32 + i) > g.threshold) return g.material;
    }
    return AIR;
}

// Pieces of the spots around: a fallen tree, a boulder, an ant hill in the middle, stones in a ring.
void WorldGenerator::collectSpotPieces(Column& col, int level, i64 x0, i64 z0, i64 extent) const {
    for (int s = 0; s < static_cast<int>(spotCells_.size()); ++s) {
        const SpotGrid& g = spotCells_[s];
        if (g.pieceReach <= 0.0) continue;
        const auto at = [&](double v) { return static_cast<i64>(std::floor(v / g.size)); };
        const double r = g.pieceReach;
        for (i64 cz = at(z0 - r); cz <= at(z0 + extent + r); ++cz)
            for (i64 cx = at(x0 - r); cx <= at(x0 + extent + r); ++cx) {
                const SpotCell cell = spotCell(s, cx, cz);
                if (cell.kind < 0) continue;
                Rng rng(hashCombine(cell.hash, 0x91EC));
                for (const SpotKind::Piece& p : spotKinds_[cell.kind].pieces) {
                    const bool here = rng.chance(p.chance);
                    const int n = rng.rangeInt(p.count.x, p.count.y);
                    const float az0 = rng.range(0.0f, 6.2832f);
                    for (int i = 0; i < n; ++i) {
                        Placement pl;
                        pl.structure = p.structures[rng.next() % p.structures.size()];
                        const Structure& st = structures_.get(pl.structure);
                        pl.variant = static_cast<int>(rng.next() % st.variants.size());
                        pl.rotation = rng.rangeInt(0, 3);
                        const float az = az0 + (static_cast<float>(i) + rng.range(-0.35f, 0.35f)) * 6.2832f / static_cast<float>(n);
                        const float d = rng.range(p.distance.x, p.distance.y) * cell.radius;
                        if (!here || level > p.maxLevel) continue;
                        const double x = cell.center.x + std::cos(az) * d, z = cell.center.y + std::sin(az) * d;
                        const double reach = r;
                        if (x + reach < x0 || x - reach > x0 + extent || z + reach < z0 || z - reach > z0 + extent) continue;
                        const Raw raw = sampleRaw(x, z);
                        Composed c = compose(raw, x, z, false);
                        applySpots(c, x, z, 0);
                        const bool wet = c.rawHeight < std::max(seaLevel_, c.water) + 0.3f / voxelSize_;
                        if (wet && !st.inWater && p.clear <= 0.0f && p.distance.x > 0.0f) continue;
                        const float ground = settledGround(c.rawHeight, st, x, z);
                        pl.anchor = i64vec3(static_cast<i64>(x), static_cast<i64>(std::ceil(ground - 0.5f)) - st.sink, static_cast<i64>(z));
                        const SiteInfo si = site(raw, c, x, z);
                        if (mossOn_ != AIR) pl.moss = mossStrength(si), pl.hang = hangStrength(si, x, z, ground, st);
                        pl.dry = st.localRock && dunes_.enabled && sandDrift(c.biome, 0, 0) > 0.0f;
                        col.placements.push_back(pl);
                        if (!st.companions.empty()) addCompanions(col, pl, level, si);
                    }
                }
            }
    }
}

// Ground a structure stands on: on a slope the lowest point under its foot.
float WorldGenerator::settledGround(float ground, const Structure& s, double x, double z, bool* sandy) const {
    if (s.settle > 0.0f)
        for (int k = 0; k < 8; ++k) {
            const double px = x + std::cos(k * 0.7854) * s.settle / voxelSize_, pz = z + std::sin(k * 0.7854) * s.settle / voxelSize_;
            Composed c = compose(sampleRaw(px, pz, false), px, pz, false);
            applySpots(c, px, pz, 0);
            ground = std::min(ground, c.rawHeight);
            if (sandy) *sandy |= c.dunes;
        }
    return ground;
}

bool WorldGenerator::spotsUse(int layer, double x, double z) const {
    for (int s = 0; s < static_cast<int>(spotCells_.size()) && !spotKinds_.empty(); ++s) {
        const double g = spotCells_[s].size;
        const SpotCell& c = spotCell(s, static_cast<i64>(std::floor(x / g)), static_cast<i64>(std::floor(z / g)));
        if (c.kind >= 0 && spotKinds_[c.kind].layers >> layer & 1 && glm::length(c.center - dvec2(x, z)) < c.radius * FRAY) return true;
    }
    return false;
}

float WorldGenerator::spotClear(const SpotHit& hit) const {
    float r = 0.0f;
    for (const SpotKind::Piece& p : spotKinds_[hit.kind].pieces)
        if (p.distance.y <= 0.0f) r = std::max(r, p.clear);
    return r;
}

std::vector<WorldGenerator::SpotInfo> WorldGenerator::spotsNear(double x, double z, double radius) const {
    std::vector<SpotInfo> out;
    if (spotKinds_.empty()) return out;
    for (int s = 0; s < static_cast<int>(spotCells_.size()); ++s) {
        const double g = spotCells_[s].size;
        for (i64 cz = static_cast<i64>(std::floor((z - radius) / g)); cz <= static_cast<i64>(std::floor((z + radius) / g)); ++cz)
            for (i64 cx = static_cast<i64>(std::floor((x - radius) / g)); cx <= static_cast<i64>(std::floor((x + radius) / g)); ++cx)
                if (const SpotCell c = spotCell(s, cx, cz); c.kind >= 0 && glm::length(c.center - dvec2(x, z)) <= radius)
                    out.push_back({spotKinds_[c.kind].name, spotKinds_[c.kind].label, c.center, c.radius});
    }
    return out;
}

std::string WorldGenerator::spotLabelAt(double x, double z) const {
    if (spotKinds_.empty()) return {};
    Composed c = compose(sampleRaw(x, z), x, z, false);
    const SpotHit hit = applySpots(c, x, z, 0);
    return hit.kind < 0 ? std::string() : spotKinds_[hit.kind].label;
}

} // namespace vox
