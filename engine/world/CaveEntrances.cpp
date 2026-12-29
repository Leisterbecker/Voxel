// Cave entrances (D-G1): deliberate openings from the surface into the cave layer.
//
// The cave noise stays sealed near the surface (fade), so entrances are carved explicitly. One candidate per
// `caves.entrances.cellSize` cell; the terrain at the candidate picks the type:
//   steep slope near the sea     -> sea cave (partly flooded tunnel at sea level)
//   steep slope                  -> cave mouth at the foot of the slope, or an old mine adit with timber frames
//   (almost) flat ground          -> sinkhole (funnel + shaft) or a root cave under an ancient tree
// Each entrance is a chain of nodes (position + radius) that descends 15-35 m and ends in a chamber, so it usually
// meets the noise caves. Carving happens after terrain, grass and structures; the rim turns to rock.
#include "world/WorldGenerator.hpp"

#include <format>

#include "world/VoxelModel.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <numbers>

namespace vox {

namespace {
constexpr float PI = std::numbers::pi_v<float>;
u64 entranceKey(i64 cx, i64 cz) { return hash3(cx, 0x0CA7E, cz, 0xE47A); }
} // namespace

const CaveEntrance& WorldGenerator::entrance(i64 cellX, i64 cellZ) const {
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    const u64 key = entranceKey(cellX, cellZ);
    {
        std::lock_guard lock(settlementMutex_);
        if (auto it = entrances_.find(key); it != entrances_.end()) return *it->second;
    }
    auto e = std::make_unique<CaveEntrance>(buildEntrance(cellX, cellZ)); // built outside the lock (uses villages)
    std::lock_guard lock(settlementMutex_);
    auto [it, inserted] = entrances_.emplace(key, std::move(e));
    return *it->second;
}

CaveEntrance WorldGenerator::buildEntrance(i64 cellX, i64 cellZ) const {
    CaveEntrance e;
    if (entranceCell_ <= 0) return e;
    Rng rng(hash2(cellX, cellZ, static_cast<u64>(seed_) ^ 0xCA7E0ull));
    if (!rng.chance(entranceChance_)) return e;
    const double x = (cellX + rng.range(0.15f, 0.85f)) * entranceCell_;
    const double z = (cellZ + rng.range(0.15f, 0.85f)) * entranceCell_;
    const Composed c = compose(sampleRaw(x, z), x, z, false);
    const float toVox = 1.0f / voxelSize_;
    const float waterTop = std::max(seaLevel_, c.water);
    if (reserved(x, z)) return e;
    {
        bool inVillage = false;
        settleVillages(c.rawHeight, x, z, nullptr, &inVillage);
        if (inVillage) return e;
    }
    // Local slope (m per m) and the uphill direction from four samples 4 m apart.
    const double d = 4.0 * toVox;
    const float hx0 = compose(sampleRaw(x - d, z), x - d, z, false).rawHeight;
    const float hx1 = compose(sampleRaw(x + d, z), x + d, z, false).rawHeight;
    const float hz0 = compose(sampleRaw(x, z - d), x, z - d, false).rawHeight;
    const float hz1 = compose(sampleRaw(x, z + d), x, z + d, false).rawHeight;
    const vec2 grad((hx1 - hx0) / (2.0f * static_cast<float>(d)), (hz1 - hz0) / (2.0f * static_cast<float>(d)));
    const float slope = glm::length(grad);
    const vec2 uphill = slope > 1e-4f ? grad / slope : vec2(1, 0);
    const bool nearSea = c.rawHeight < seaLevel_ + 4.0f * toVox && c.water <= seaLevel_;
    if (c.rawHeight < waterTop + 0.5f * toVox && !nearSea) return e;

    if (planet_ && rootBiome(c.biome) == dunes_.biome && dunes_.enabled) return e; // drifting sand keeps no mouth open (D-G43)

    // Type by terrain, weighted (caves.entrances.weights).
    using T = CaveEntrance::Type;
    std::vector<std::pair<T, float>> options;
    if (nearSea && slope > 0.5f) options.push_back({T::SeaCave, entranceWeights_[4]});
    else if (slope > 0.45f) {
        options.push_back({T::Hillside, entranceWeights_[0]});
        options.push_back({T::Mine, entranceWeights_[3]});
    } else if (slope < 0.25f && !nearSea) {
        options.push_back({T::Sinkhole, entranceWeights_[1]});
        // An old oak needs a climate for it: none on firn, in the tundra, in the krummholz belt or in badlands (D-G38).
        const bool bare = planet_ && (c.biome == nivalBiome_ || c.biome == alpineBiome_ || c.biome == subalpineBiome_ || surface_[c.biome].ownRock || surface_[c.biome].rootTree.empty());
        if (oldTreeStructure_ >= 0 && !bare) options.push_back({T::Roots, entranceWeights_[2]});
    }
    float total = 0;
    for (auto& o : options) total += o.second;
    if (total <= 0) return e;
    float roll = rng.range(0.0f, total);
    T type = options.front().first;
    for (auto& o : options) {
        if (roll < o.second) {
            type = o.first;
            break;
        }
        roll -= o.second;
    }

    e.valid = true;
    e.type = type;
    e.seed = rng.next();
    e.origin = dvec3(x, c.rawHeight, z);
    const float depth = rng.range(entranceDepthMin_, entranceDepthMax_);
    auto node = [&](vec3 p, float r) { e.nodes.push_back(vec4(p, r)); };
    // Descend from `p` along `dir` (horizontal), wandering, until `depth` below the origin; then a chamber.
    auto descend = [&](vec3 p, vec2 dir, float r, float stepLen, float drop, float turn) {
        while (p.y > -depth) {
            const float a = std::atan2(dir.y, dir.x) + rng.range(-turn, turn);
            dir = vec2(std::cos(a), std::sin(a));
            p += vec3(dir.x, 0, dir.y) * stepLen + vec3(0, -drop * rng.range(0.6f, 1.4f), 0);
            r *= rng.range(0.92f, 1.05f);
            node(p, std::max(r, 1.3f * toVox));
        }
        node(p + vec3(dir.x, -0.3f, dir.y) * (3.0f * toVox), rng.range(4.5f, 7.5f) * toVox); // chamber
    };

    switch (type) {
    case T::Hillside: {
        // Mouth at the slope, tunnel into the hill (uphill direction), then down.
        const vec2 in = uphill;
        const float r = rng.range(2.0f, 3.4f) * toVox;
        node(vec3(-in.x, 0, -in.y) * (3.0f * toVox) + vec3(0, r * 0.4f, 0), r * 1.15f);
        node(vec3(in.x, 0, in.y) * (5.0f * toVox) + vec3(0, r * 0.3f, 0), r);
        descend(vec3(in.x, 0, in.y) * (5.0f * toVox), in, r * 0.85f, 6.0f * toVox, 2.5f * toVox, 0.5f);
        e.name = "Höhle";
        break;
    }
    case T::Mine: {
        const vec2 in = uphill;
        const float r = 1.4f * toVox;
        e.square = true;
        vec3 p = vec3(-in.x, 0, -in.y) * (2.0f * toVox) + vec3(0, r * 0.7f, 0);
        node(p, r);
        const int segs = rng.rangeInt(4, 8);
        for (int i = 0; i < segs; ++i) {
            p += vec3(in.x, 0, in.y) * (7.0f * toVox) + vec3(0, -0.7f * toVox, 0); // gentle slope for carts
            node(p, r);
        }
        e.name = "Alter Stollen";
        break;
    }
    case T::Sinkhole: {
        const float R = rng.range(4.0f, 9.0f) * toVox;
        e.flatFloor = false;
        node(vec3(0, 2.5f * toVox, 0), R * 1.1f);
        node(vec3(0, -R * 0.5f, 0), R * 0.6f);
        const vec2 drift = vec2(rng.range(-1, 1), rng.range(-1, 1)) * (R * 0.3f);
        node(vec3(drift.x, -depth * 0.85f, drift.y), R * 0.45f);
        node(vec3(drift.x, -depth, drift.y), R * 0.95f); // chamber at the bottom
        e.name = "Doline";
        break;
    }
    case T::Roots: {
        // Narrow sloping hole next to an old tree; the tree is placed on the uphill side of the opening.
        const float a = rng.range(0, 2 * PI);
        const vec2 dir(std::cos(a), std::sin(a));
        const float r = rng.range(1.0f, 1.4f) * toVox;
        node(vec3(-dir.x, 0, -dir.y) * (1.5f * toVox) + vec3(0, 0.8f * toVox, 0), r * 1.2f);
        node(vec3(dir.x, 0, dir.y) * (4.0f * toVox) + vec3(0, -3.0f * toVox, 0), r);
        descend(vec3(dir.x, 0, dir.y) * (4.0f * toVox) + vec3(0, -3.0f * toVox, 0), dir, r * 1.2f, 5.0f * toVox, 3.0f * toVox, 0.6f);
        e.hasTree = true;
        const std::string& own = surface_[c.biome].rootTree; // a baobab in the savanna, an olive by the Mediterranean (D-G43)
        const int tree = own == "-" ? oldTreeStructure_ : structures_.index(own);
        if (tree < 0) throw std::runtime_error("rootTree: unknown structure " + own);
        e.tree.structure = tree;
        e.tree.variant = static_cast<int>(rng.next() % structures_.get(tree).variants.size());
        e.tree.rotation = rng.rangeInt(0, 3);
        const dvec2 tp = dvec2(x, z) - dvec2(dir) * ((tree == oldTreeStructure_ ? 3.2 : 4.6) * toVox);
        const float th = compose(sampleRaw(tp.x, tp.y), tp.x, tp.y, false).rawHeight;
        e.tree.anchor = i64vec3(static_cast<i64>(tp.x), static_cast<i64>(std::ceil(th - 0.5f)) - structures_.get(tree).sink,
                                static_cast<i64>(tp.y));
        e.name = "Wurzelhöhle";
        break;
    }
    case T::SeaCave: {
        // Horizontal tunnel at sea level into the cliff (downhill = towards the sea).
        const vec2 in = uphill;
        const float r = rng.range(3.0f, 5.0f) * toVox;
        const float y = seaLevel_ - static_cast<float>(e.origin.y) + rng.range(-0.5f, 1.5f) * toVox;
        vec3 p = vec3(-in.x, 0, -in.y) * (4.0f * toVox) + vec3(0, y, 0);
        node(p, r);
        for (int i = rng.rangeInt(3, 6); i > 0; --i) {
            const float a = std::atan2(in.y, in.x) + rng.range(-0.4f, 0.4f);
            p += vec3(std::cos(a), 0, std::sin(a)) * (6.0f * toVox) + vec3(0, rng.range(-0.3f, 0.6f) * toVox, 0);
            node(p, r * rng.range(0.8f, 1.1f));
        }
        node(p + vec3(in.x, 0.5f, in.y) * (4.0f * toVox), r * 1.6f);
        e.name = "Meereshöhle";
        break;
    }
    default: break; // water entrances: WaterCaves.cpp
    }
    vec3 lo(1e30f), hi(-1e30f);
    for (const vec4& n : e.nodes) {
        lo = glm::min(lo, vec3(n) - n.w * 1.4f - 2.0f);
        hi = glm::max(hi, vec3(n) + n.w * 1.4f + 2.0f);
    }
    if (e.hasTree) { // the tree must reach every column it covers
        const float tr = structures_.get(e.tree.structure).radiusMeters * toVox + 2.0f;
        const vec3 t = vec3(dvec3(e.tree.anchor) - e.origin);
        lo = glm::min(lo, t - vec3(tr, 0, tr));
        hi = glm::max(hi, t + vec3(tr, 0, tr));
    }
    e.lo = e.origin + dvec3(lo);
    e.hi = e.origin + dvec3(hi);
    return e;
}

void WorldGenerator::entrancesNear(double x0, double z0, double x1, double z1, std::vector<const CaveEntrance*>& out) const {
    if (entranceCell_ <= 0) return waterEntrancesNear(x0, z0, x1, z1, out);
    const double margin = 60.0 / voxelSize_; // longest tunnel reach
    const i64 cx0 = static_cast<i64>(std::floor((x0 - margin) / entranceCell_));
    const i64 cx1 = static_cast<i64>(std::floor((x1 + margin) / entranceCell_));
    const i64 cz0 = static_cast<i64>(std::floor((z0 - margin) / entranceCell_));
    const i64 cz1 = static_cast<i64>(std::floor((z1 + margin) / entranceCell_));
    for (i64 cz = cz0; cz <= cz1; ++cz)
        for (i64 cx = cx0; cx <= cx1; ++cx) {
            const CaveEntrance& e = entrance(cx, cz);
            if (!e.valid || e.hi.x < x0 || e.lo.x > x1 || e.hi.z < z0 || e.lo.z > z1) continue;
            out.push_back(&e);
        }
    waterEntrancesNear(x0, z0, x1, z1, out); // last: their beds seal whatever the dry ones opened
}

bool WorldGenerator::nearEntrance(double x, double z, double margin) const {
    std::vector<const CaveEntrance*> es;
    entrancesNear(x - margin, z - margin, x + margin, z + margin, es);
    for (const CaveEntrance* e : es) {
        const vec4& n = e->nodes.front(); // only the opening matters for surface placements
        const dvec2 p = dvec2(e->origin.x + n.x, e->origin.z + n.z);
        if (glm::length(p - dvec2(x, z)) < n.w + margin) return true;
        if (e->nodes.size() > 1) {
            const vec4& m = e->nodes[1];
            if (glm::length(dvec2(e->origin.x + m.x, e->origin.z + m.z) - dvec2(x, z)) < m.w + margin) return true;
        }
    }
    return false;
}

// Carves all entrances touching this chunk. Inside: air (water below the column's water level); a thin shell of
// rock around the opening replaces soil, grass and plants, so the mouth reads as a rock opening, not a hole in turf.
void WorldGenerator::carveEntrances(MaterialId* ws, const Column& col, int level, i64vec3 origin) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const double s = static_cast<double>(N * step);
    for (const CaveEntrance* e : col.entrances) {
        if (e->hi.y < origin.y || e->lo.y > origin.y + s || e->hi.x < origin.x || e->lo.x > origin.x + s ||
            e->hi.z < origin.z || e->lo.z > origin.z + s)
            continue;
        if (!e->basins.empty()) {
            carveWaterEntrance(ws, col, level, origin, *e);
            continue;
        }
        const float shell = 1.2f / voxelSize_;
        auto inChunk = [&](double v, i64 o) { return std::clamp(static_cast<int>(std::floor((v - o) / step)), 0, N - 1); };
        const int x0 = inChunk(e->lo.x, origin.x), x1 = inChunk(e->hi.x, origin.x);
        const int y0 = inChunk(e->lo.y, origin.y), y1 = inChunk(e->hi.y, origin.y);
        const int z0 = inChunk(e->lo.z, origin.z), z1 = inChunk(e->hi.z, origin.z);
        for (int z = z0; z <= z1; ++z)
            for (int x = x0; x <= x1; ++x) {
                const int ci = x + z * N;
                for (int y = y0; y <= y1; ++y) {
                    const vec3 p = vec3(dvec3(origin) + (dvec3(x, y, z) + 0.5) * static_cast<double>(step) - e->origin);
                    // Normalized distance to the node chain (min over segments), with a wobbly wall.
                    float q = 1e9f, along = 0.0f;
                    for (size_t i = 0; i + 1 < e->nodes.size(); ++i) {
                        const vec3 a(e->nodes[i]), b(e->nodes[i + 1]);
                        const vec3 ab = b - a;
                        const float t = std::clamp(glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
                        const vec3 cpt = a + ab * t;
                        const float r = glm::mix(e->nodes[i].w, e->nodes[i + 1].w, t);
                        const vec3 off = p - cpt;
                        float dist;
                        if (e->square) {
                            // Square adit: Chebyshev distance in the tunnel frame, flat floor and ceiling.
                            const vec3 f = glm::normalize(vec3(ab.x, 0, ab.z) + vec3(1e-6f));
                            const vec3 side(-f.z, 0, f.x);
                            dist = std::max(std::abs(glm::dot(off, side)), std::abs(off.y + r * 0.2f) * 0.9f);
                        } else {
                            dist = glm::length(off);
                            if (e->flatFloor && off.y < -r * 0.55f) dist = std::max(dist, r * 1.5f); // flat floor
                        }
                        const float qi = dist / r;
                        if (qi < q) {
                            q = qi;
                            along = glm::length(cpt - vec3(e->nodes.front()));
                        }
                    }
                    if (!e->square) q /= 1.0f + 0.18f * valueNoise3(p * (0.12f * voxelSize_ / 0.1f), e->seed);
                    MaterialId& dst = ws[voxelIndex(x, y, z)];
                    const float wy = static_cast<float>(origin.y) + (y + 0.5f) * step;
                    const bool flooded = e->type == CaveEntrance::Type::SeaCave && seaRise_ > 0.0f && wy < seaNow(); // D-W55
                    const float waterTop = waterNow(col, ci);
                    if (q < 1.0f) {
                        dst = flooded || wy < waterTop ? waterOf(col, ci) : AIR;
                        continue;
                    }
                    const float rMax = std::max(e->nodes.front().w, 1.0f);
                    if (q < 1.0f + shell / rMax && dst != AIR && !mats_.isLiquid(dst)) {
                        if (e->square) {
                            // Timber frames every 3 m along the adit: posts and a cap beam around the opening.
                            const float spacing = 3.0f / voxelSize_;
                            if (std::fmod(along, spacing) < 0.35f / voxelSize_ + step) dst = timberMat_;
                            else if (mats_.isPlant(dst)) dst = flooded || (wy < waterTop && wy > col.height[ci]) ? waterOf(col, ci) : AIR;
                            else dst = rimMat_;
                        } else if (mats_.isPlant(dst)) {
                            dst = flooded || (wy < waterTop && wy > col.height[ci]) ? waterOf(col, ci) : AIR; // plants under water (D-U4) leave water, not an air pocket
                        } else {
                            const bool nearSurface = wy > col.height[ci] - 3.0f / voxelSize_;
                            dst = nearSurface && (hash3(static_cast<i64>(p.x), static_cast<i64>(p.y), static_cast<i64>(p.z), e->seed) & 3) == 0
                                      ? mossMat_
                                      : rimMat_;
                        }
                    }
                }
            }
    }
}

// Inspector query (D-G2): built on the shared point queries climateAt / undergroundBiomeAt (sound uses the same),
// plus what only the inspector needs (ground feature, village, depth, cave entrance).
WorldGenerator::Probe WorldGenerator::probe(dvec3 pos) const {
    Probe p;
    const ClimateInfo c = climateAt(pos.x, pos.z);
    p.surfaceY = c.height * voxelSize_;
    p.waterY = c.water * voxelSize_;
    p.surfaceBiome = surface_[c.surfaceBiome].name;
    p.climateBiome = surface_[c.biome].name;
    p.temperature = c.temperature;
    p.humidity = c.humidity;
    p.river = c.river;
    if (c.height < c.water) p.waterKind = c.waterKind == 1 ? "river" : (c.waterKind == 2 ? "lake" : "sea");
    bool inVillage = false;
    settleVillages(c.height, pos.x, pos.z, nullptr, &inVillage);
    p.inVillage = inVillage;
    const SurfaceInfo si = surfaceAt(pos.x, pos.z);
    p.spot = spotLabelAt(pos.x, pos.z);
    if (si.ground & COL_WET) p.ground = "wallow";
    else if (si.ground & COL_MUD) p.ground = "mud";
    else if (si.ground & COL_COBBLE) p.ground = "cobbles";
    else if (si.ground & COL_OLDPATH) p.ground = "old path";
    else if (si.ground & COL_TRAIL) p.ground = "trail";
    p.depth = (c.height - pos.y) * voxelSize_;
    p.site = siteAt(pos.x, pos.z);
    if (rockMap_) { // rock (D-G32): what crops out here, then the mix
        const LandMix m = rockMix(pos.x, pos.z);
        p.rock = rockMap_->type(rockPick(m, pos.x, pos.z)).label + ":";
        for (int i = 0; i < m.n; ++i)
            p.rock += std::format("{}{} {:.0f} %", i ? ", " : " ", rockMap_->type(m.type[i]).name, m.w[i] * 100.0f);
    }
    if (land_) { // landscape region (D-G23): "label (region 1234, 70 %), label2 30 %"
        const LandMix m = landscapeAt(pos.x, pos.z);
        for (int i = 0; i < m.n; ++i)
            p.landscape += std::format("{}{} {:.0f} %", i ? ", " : "", land_->type(m.type[i]).label, m.w[i] * 100.0f);
        p.landscape += std::format(" (Raum {})", m.region);
    }
    float standAge = 0.0f;
    if (const StandType* st = standAt(pos.x, pos.z, compose(sampleRaw(pos.x, pos.z), pos.x, pos.z, false).biome, &standAge))
        p.stand = std::format("{} ({}), Alter {:.2f}", st->label, st->name, standAge);
    if (const int ub = undergroundBiomeAt(pos); ub >= 0) p.undergroundBiome = underground_[ub].name;
    if (const int l = caveLayerAt(pos); l >= 0) p.caveLayer = caveLayers_[l].label;
    if (const CaveForm* f = caveFormAt(pos)) p.caveForm = *f->label + (f->sky ? " mit " + f->sky->label : "");
    if (std::string mine = mineLabelAt(pos); !mine.empty()) p.caveForm = std::move(mine);
    if (std::string grave = catacombLabelAt(pos); !grave.empty()) p.caveForm = std::move(grave);
    if (std::string sea = seaCaveLabelAt(pos); !sea.empty()) p.caveForm = std::move(sea);
    if (std::string wonder = wonderLabelAt(pos); !wonder.empty()) p.caveForm = std::move(wonder);
    if (std::string chamber = chamberLabelAt(pos); !chamber.empty()) p.caveForm = std::move(chamber);
    p.ore = oreLabelAt(pos);
    if (const CaveRoom* r = caveRoomAt(pos)) p.caveRoom = r->label;
    if (const Chasms::Zone* z = chasms_.zoneAt(pos)) p.chasm = z->label;
    {
        std::vector<CavePlaceInfo> places;
        cavePlacesNear(pos, 4.0 / voxelSize_, places);
        double best = 1e300;
        for (const CavePlaceInfo& i : places)
            if (const double d = glm::length(i.position - pos); d < best) best = d, p.cavePlace = i.label + (i.stateLabel.empty() ? "" : " (" + i.stateLabel + ")");
    }
    std::vector<const CaveEntrance*> es;
    entrancesNear(pos.x - 1, pos.z - 1, pos.x + 1, pos.z + 1, es);
    for (const CaveEntrance* e : es) {
        const vec3 q = vec3(pos - e->origin);
        for (size_t i = 0; i + 1 < e->nodes.size(); ++i) {
            const vec3 a(e->nodes[i]), b(e->nodes[i + 1]);
            const vec3 ab = b - a;
            const float t = std::clamp(glm::dot(q - a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
            if (glm::length(q - (a + ab * t)) < glm::mix(e->nodes[i].w, e->nodes[i + 1].w, t) * 1.3f) p.caveEntrance = e->name;
        }
    }
    return p;
}

} // namespace vox
