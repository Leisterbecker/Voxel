// Climate above and lava belt below (D-H8, D-H9): which climate the biomes of a cave region live under, how deep the lava belt
// lies, and the cold windows through it. Part of WorldGenerator, data in assets/caves.json ("belt", "climates").
//
// The belt is a layer of the underground whose depth wanders: broad waves, higher along plate borders, and hot spots where
// it nearly reaches the surface. Below it lies a crust without any caves. Only cold windows lead through: a wide shaft with a
// winding ledge, in the middle of a few regions without lava.
//
// Lava (D-H10) is a liquid: lakes with one level over many regions, held by banks of rock, streams along lava tubes and
// falls from the ceiling.
#include "world/CavesInline.hpp"

#include "core/Hash.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>

#include <atomic>
#include <cmath>
#include <stdexcept>

namespace vox {

namespace {
constexpr float PI2 = 6.2831853f;
float smooth01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

u64 WorldGenerator::nextInstance() {
    static std::atomic<u64> count{0};
    return ++count;
}

void WorldGenerator::loadBelt(const nlohmann::json& j, const std::function<int(const std::string&)>& layerIndex) {
    auto range = [&](const nlohmann::json& o, const char* key, vec2 v) { return o.contains(key) ? vec2(o[key][0].get<float>(), o[key][1].get<float>()) : v; };
    Belt& b = belt_;
    b.enabled = j.value("enabled", true);
    b.layer = layerIndex(j.at("layer").get<std::string>());
    b.crust = layerIndex(j.at("crust").get<std::string>());
    b.fixed = caveLayers_[layerIndex(j.at("fixedAbove").get<std::string>())].top;
    if (b.crust <= b.layer || caveLayers_[b.layer].top <= b.fixed) throw std::runtime_error("caves.json belt: layers must be ordered fixedAbove, layer, crust");
    b.top = range(j, "top", b.top), b.thickness = range(j, "thickness", b.thickness);
    b.scale = j.value("scale", b.scale);
    if (j.contains("plates")) b.plateKm = j["plates"].value("km", b.plateKm), b.plateLift = j["plates"].value("lift", b.plateLift);
    if (j.contains("hotSpots")) {
        const auto& h = j["hotSpots"];
        b.spotCellKm = h.value("cellKm", b.spotCellKm), b.spotKm = h.value("radiusKm", b.spotKm);
        b.spotTop = h.value("top", b.spotTop), b.spotChance = h.value("chance", b.spotChance);
    }
    if (j.contains("windows")) {
        const auto& w = j["windows"];
        b.windowCells = std::max(w.value("cells", b.windowCells), 4), b.windowChance = w.value("chance", b.windowChance);
        b.windowRadius = range(w, "radius", b.windowRadius);
    }
    if (j.contains("lava")) { // D-H10
        const auto& l = j["lava"];
        b.lakeBlock = std::max(l.value("block", b.lakeBlock), 1), b.lakeShare = l.value("share", b.lakeShare);
        b.lakeRich = l.value("rich", b.lakeRich), b.lakePoor = l.value("poor", b.lakePoor);
        b.bank = l.value("bank", 1.6f) / voxelSize_;
        b.streamChance = l.value("streams", b.streamChance);
        b.fallCell = l.value("fallCell", 34.0) / voxelSize_, b.fallChance = l.value("falls", b.fallChance);
    }
    lavaFallMat_ = mats_.id("lava_fall"), magmaRock_ = mats_.id("magma_rock"), obsidian_ = mats_.id("obsidian");
    if (std::min(b.top.x, b.spotTop) < b.fixed + 10.0f) throw std::runtime_error("caves.json belt: top must be deeper than the fixed layers");
}

vec2 WorldGenerator::beltAt(double x, double z) const {
    if (!belt_.enabled) return vec2(0.0f);
    struct Memo {
        u64 instance = 0;
        double x = 0.0, z = 0.0;
        vec2 v{0.0f};
    };
    thread_local Memo memo; // points of a column come one after the other
    if (memo.instance == instance_ && memo.x == x && memo.z == z) return memo.v;
    const Belt& b = belt_;
    const float scale = b.scale / voxelSize_;
    const u64 seed = static_cast<u64>(seed_) ^ 0xBE17ull;
    const float wave = 0.7f * vnoise(x, z, scale, seed) + 0.3f * vnoise(x, z, scale * 0.27f, seed + 1);
    float top = glm::mix(b.top.x, b.top.y, smooth01(0.5f + 0.75f * wave));
    const float thick = glm::mix(b.thickness.x, b.thickness.y, smooth01(0.5f + 0.6f * vnoise(x, z, scale * 0.6f, seed + 2)));
    if (planet_ && b.plateKm > 0.0f) { // magma rises along plate borders
        const dvec2 g = planetPosition(x, z) / planet_->cellMeters() - 0.5;
        const dvec2 c = glm::floor(g);
        const vec2 f(g - c);
        const int i = static_cast<int>(c.x), k = static_cast<int>(c.y);
        const float km = glm::mix(glm::mix(planet_->boundaryDistanceKm(i, k), planet_->boundaryDistanceKm(i + 1, k), f.x),
                                  glm::mix(planet_->boundaryDistanceKm(i, k + 1), planet_->boundaryDistanceKm(i + 1, k + 1), f.x), f.y);
        top *= 1.0f - b.plateLift * (1.0f - smooth01(km / b.plateKm));
    }
    top = std::max(top, b.fixed + 10.0f);
    if (b.spotKm > 0.0f) { // hot spots
        const double cell = b.spotCellKm * 1000.0 / voxelSize_;
        const i64 cx = static_cast<i64>(std::floor(x / cell)), cz = static_cast<i64>(std::floor(z / cell));
        const u64 h = hash3(cx, 0, cz, seed + 3);
        if (hashToFloat(h) < b.spotChance) { // well inside its cell: neighbours cannot reach over
            const float r = b.spotKm * 1000.0f / voxelSize_ * (0.6f + 0.7f * hashToFloat(hashCombine(h, 1)));
            const double px = (static_cast<double>(cx) + 0.3 + 0.4 * hashToFloat(hashCombine(h, 2))) * cell, pz = (static_cast<double>(cz) + 0.3 + 0.4 * hashToFloat(hashCombine(h, 3))) * cell;
            const float d = static_cast<float>(glm::length(dvec2(x - px, z - pz))) / r * (1.0f + 0.25f * vnoise(x, z, r * 0.4f, seed + 4));
            if (d < 2.2f) top = glm::mix(std::min(b.spotTop, top), top, smooth01(d / 2.2f));
        }
    }
    float height = thick;
    if (chasmBelt_.x > 0.0f && !chasms_.sites().empty())
        if (const float d = chasms_.rimDistance(x, z); d < 4000.0f) { // around a chasm the belt lies where its zones expect it (D-H11)
            const float t = smooth01(std::max(d, 0.0f) / 3900.0f);
            top = glm::mix(chasmBelt_.x, top, t), height = glm::mix(chasmBelt_.y, thick, t);
        }
    memo = {instance_, x, z, {top, height}};
    return memo.v;
}

void WorldGenerator::placeChasms() {
    auto ground = [&](double x, double z) {
        float m;
        return baseHeight(sampleRaw(x, z, false), m);
    };
    // Calm, moderately high land in a climate with plants, away from ice and desert.
    auto suits = [&](double x, double z) {
        const float up = planetSample(x, z, false).elevation * voxelSize_;
        if (up < 180.0f || up > 900.0f) return false;
        const int climate = climateClassAt(x, z);
        if (climate < 2 || climate == 6 || climate == 7) return false;
        // First the planet map decides, so that small work on the terrain does not move the two places.
        for (int k = 0; k < 8; ++k) {
            const double a = k * 0.7853981;
            if (std::abs(planetSample(x + std::cos(a) * 30000.0, z + std::sin(a) * 30000.0, false).elevation * voxelSize_ - up) > 120.0f) return false;
        }
        // The rim itself has to be fairly level: no hole in the flank of a mountain (D-G38).
        const float mid = ground(x, z);
        for (int k = 0; k < 16; ++k) {
            const double a = k * 0.7853981, r = (k < 8 ? 450.0 : 800.0) / voxelSize_;
            if (std::abs(ground(x + std::cos(a) * r, z + std::sin(a) * r) - mid) * voxelSize_ > 90.0f) return false;
        }
        return true;
    };
    chasms_.place(static_cast<u64>(seed_) ^ 0xC4A5ull, planet_->sizeMeters() / voxelSize_, ground, suits);
}

int WorldGenerator::beltSide(dvec3 p) const {
    if (!belt_.enabled) return -1;
    const float depth = (compose(sampleRaw(p.x, p.z), p.x, p.z, false).rawHeight - static_cast<float>(p.y)) * voxelSize_;
    const float d = layerDepth(depth, beltAt(p.x, p.z)), margin = layerWarp_ * 0.5f;
    const float top = caveLayers_[belt_.crust].top, bottom = belt_.crust + 1 < static_cast<int>(caveLayers_.size()) ? caveLayers_[belt_.crust + 1].top : 1e9f;
    return d < top - margin ? -1 : d > bottom + margin ? 1 : 0;
}

WorldGenerator::RegionColumn WorldGenerator::regionColumn(i64 cx, i64 cz) const {
    const u64 key = hash3(cx, 0x11, cz, 0xC11A);
    {
        std::shared_lock lock(regionMutex_);
        if (auto it = regionColumns_.find(key); it != regionColumns_.end()) return it->second;
    }
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    RegionColumn c;
    const double x = (static_cast<double>(cx) + 0.5) * regionSize_.x, z = (static_cast<double>(cz) + 0.5) * regionSize_.z;
    const Raw raw = sampleRaw(x, z);
    c.ground = compose(raw, x, z, false).rawHeight;
    c.beltTop = c.ground - beltAt(x, z).x / voxelSize_;
    c.low = c.ground;
    if (pools_.enabled)
        for (int k = 0; k < 8; ++k) { // valleys beside it count too (D-H14)
            const double a = k * 0.7853982, r = (k & 1 ? 0.95 : 0.6) * regionSize_.x, px = x + std::cos(a) * r, pz = z + std::sin(a) * r;
            c.low = std::min(c.low, compose(sampleRaw(px, pz), px, pz, false).rawHeight);
        }
    c.dry = !chasms_.sites().empty() && chasms_.near(x, z, 2500.0) != nullptr;
    if (planet_) {
        const dvec2 p = planetPosition(x, z);
        c.climate = static_cast<u8>(PlanetMap::climateClass(raw.tSea - lapseVox_ * std::max(c.ground, 0.0f), raw.tAmp, planet_->climateAt(p.x, p.y).precip));
    }
    for (i64 k = 0; k < 9; ++k)
        if (windowCell(cx + k % 3 - 1, cz + k / 3 - 1)) c.climate |= 0x80;
    std::unique_lock lock(regionMutex_);
    regionColumns_.emplace(key, c);
    return c;
}

// Lava stands level (D-H10): where the region of a lake meets one without lava or with another level, a bank of rock holds it.
// q = warped position in cell units, as nearestRegion sees it.
bool WorldGenerator::lavaBank(const CaveRegion* cand, int n, const CaveRegion& own, dvec3 q, dvec3 p) const {
    if (own.pool != AIR && own.pool == pools_.water && lakeGround(own.lavaY, p)) return true;
    const dvec3 d0 = q - own.q;
    const double own2 = glm::dot(d0, d0);
    double near = 1e9;
    for (int i = 0; i < n; ++i) {
        if (cand[i].lavaY == own.lavaY) continue;
        const dvec3 d = q - cand[i].q, way = (own.q - cand[i].q) / regionSize_;
        near = std::min(near, (glm::dot(d, d) - own2) / (2.0 * std::max(glm::length(way), 1e-9))); // distance to the border
    }
    if (near > 1.5 * belt_.bank) return false;
    const vec3 v(dvec3(static_cast<i64>(p.x) & 0xFFFFF, static_cast<i64>(p.y) & 0xFFFFF, static_cast<i64>(p.z) & 0xFFFFF));
    return near < belt_.bank * (1.0f + 0.45f * valueNoise3(v * 0.05f, 0x1A7C));
}

// Lava falling from the ceiling into a lake: one per cell at most, where a lake lies open below a ceiling 5 to 42 m above it.
WorldGenerator::LavaFall WorldGenerator::buildLavaFall(i64vec3 cell) const {
    LavaFall f;
    const u64 h = hash3(cell.x, cell.y, cell.z, static_cast<u64>(seed_) ^ 0xFA11Aull);
    Rng rng(h);
    const float luck = rng.uniform();
    const double x = std::floor((static_cast<double>(cell.x) + rng.range(0.15f, 0.85f)) * belt_.fallCell) + 0.5, z = std::floor((static_cast<double>(cell.z) + rng.range(0.15f, 0.85f)) * belt_.fallCell) + 0.5;
    const double y0 = static_cast<double>(cell.y) * regionSize_.y;
    CaveRegion cand[MAX_REGION_CANDIDATES];
    const int n = regionCandidates(dvec3(x, y0, z), dvec3(x, y0 + regionSize_.y, z), cand, MAX_REGION_CANDIDATES);
    float level = -1e30f;
    MaterialId pool = AIR;
    for (int i = 0; i < n; ++i)
        if (cand[i].lavaY >= y0 && cand[i].lavaY < y0 + regionSize_.y) {
            const dvec3 p(x, cand[i].lavaY, z);
            if (nearestRegion(cand, n, p, vec3(nUgA_.point3D(p.x, p.y, p.z), 0.5f * nUgC_.point3D(p.x, p.y, p.z), nUgB_.point3D(p.x, p.y, p.z))).hash == cand[i].hash) level = cand[i].lavaY, pool = cand[i].pool;
        }
    const bool wet = pool != AIR && pool == pools_.water;
    if (level < -1e29f || luck > (wet ? pools_.falls : belt_.fallChance)) return f;
    constexpr int S = 112;
    std::array<double, S> xs, ys, zs;
    std::array<float, S> hs;
    std::array<BiomeId, S> bs;
    std::array<CaveSample, S> out;
    const Composed c = compose(sampleRaw(x, z), x, z, false);
    xs.fill(x), zs.fill(z), hs.fill(c.rawHeight), bs.fill(static_cast<BiomeId>(c.biome));
    for (int i = 0; i < S; ++i) ys[i] = level - 6.0 + 4.0 * i;
    sampleCaves(S, xs.data(), ys.data(), zs.data(), hs.data(), bs.data(), out.data());
    if (wet && pools_.frozen[out[0].underground] != 0) return f;
    if (out[0].state != CaveSample::LIQUID || out[2].state != CaveSample::AIR) return f;
    int i = 2;
    while (i < S && out[i].state == CaveSample::AIR) ++i;
    if (i == S || out[i].state != CaveSample::ROCK || i < 14) return f;
    f.foot = dvec3(x, level, z);
    f.height = static_cast<float>(ys[i] - level) + 2.0f;
    f.width = rng.range(8.0f, 44.0f);
    f.turn = rng.range(0.0f, PI2);
    f.seed = rng.next() >> 8;
    f.pool = pool;
    return f;
}

const WorldGenerator::LavaFall& WorldGenerator::lavaFallOf(i64vec3 cell) const {
    const u64 key = hash3(cell.x, cell.y, cell.z, 0xFA11B);
    {
        std::shared_lock lock(regionMutex_);
        if (auto it = lavaFalls_.find(key); it != lavaFalls_.end()) return it->second; // nodes of the map never move
    }
    const LavaFall f = buildLavaFall(cell);
    std::unique_lock lock(regionMutex_);
    return lavaFalls_.emplace(key, f).first->second;
}

std::vector<WorldGenerator::LavaFall> WorldGenerator::lavaFallsNear(dvec3 center, double radius) const {
    std::vector<LavaFall> out;
    if (!belt_.enabled) return out;
    const dvec3 size(belt_.fallCell, regionSize_.y, belt_.fallCell);
    const i64vec3 c0(glm::floor((center - radius) / size)), c1(glm::floor((center + radius) / size));
    for (i64 z = c0.z; z <= c1.z; ++z)
        for (i64 y = c0.y; y <= c1.y; ++y)
            for (i64 x = c0.x; x <= c1.x; ++x)
                if (const LavaFall& f = lavaFallOf({x, y, z}); f.height > 0.0f && glm::length(f.foot - center) <= radius) out.push_back(f);
    return out;
}

void WorldGenerator::drawLavaFalls(MaterialId* ws, int level, i64vec3 origin) const {
    if (!belt_.enabled || belt_.fallChance <= 0.0f || lavaFallMat_ == AIR) return;
    const int step = 1 << level;
    const dvec3 lo(origin), hi = lo + dvec3(CHUNK_SIZE * step);
    const RegionColumn col = regionColumn(static_cast<i64>(std::floor(lo.x / regionSize_.x)), static_cast<i64>(std::floor(lo.z / regionSize_.z)));
    if (lo.y > (pools_.enabled ? col.low - pools_.depth + 500.0f : col.beltTop + 1500.0f)) return; // well above any lake
    constexpr double SIDE = 40.0, TALL = 470.0;
    for (i64 cz = static_cast<i64>(std::floor((lo.z - SIDE) / belt_.fallCell)); cz <= static_cast<i64>(std::floor((hi.z + SIDE) / belt_.fallCell)); ++cz)
        for (i64 cy = static_cast<i64>(std::floor((lo.y - TALL) / regionSize_.y)); cy <= static_cast<i64>(std::floor(hi.y / regionSize_.y)); ++cy)
            for (i64 cx = static_cast<i64>(std::floor((lo.x - SIDE) / belt_.fallCell)); cx <= static_cast<i64>(std::floor((hi.x + SIDE) / belt_.fallCell)); ++cx) {
                const LavaFall& f = lavaFallOf({cx, cy, cz});
                if (f.height <= 0.0f) continue;
                const bool wet = f.pool == pools_.water && f.pool != AIR;
                const float top = f.height + 14.0f; // it comes out of a hole in the ceiling
                const vec3 a(lo - f.foot), dir(std::cos(f.turn), 0.0f, std::sin(f.turn));
                const float s = static_cast<float>(step);
                const ivec3 v0 = glm::clamp(ivec3(glm::floor((vec3(-SIDE, 0.0f, -SIDE) - a) / s)), ivec3(0), ivec3(CHUNK_SIZE));
                const ivec3 v1 = glm::clamp(ivec3(glm::ceil((vec3(SIDE, top + 6.0f, SIDE) - a) / s)), ivec3(0), ivec3(CHUNK_SIZE));
                const int strands = 1 + static_cast<int>(f.width / 8.0f);
                for (int z = v0.z; z < v1.z; ++z)
                    for (int y = v0.y; y < v1.y; ++y)
                        for (int x = v0.x; x < v1.x; ++x) {
                            const vec3 p = a + (vec3(x, y, z) + 0.5f) * s;
                            const float along = p.x * dir.x + p.z * dir.z, across = -p.x * dir.z + p.z * dir.x;
                            float d = 1e9f; // distance outside the nearest strand
                            for (int i = 0; i < strands; ++i) {
                                const u64 h = hashCombine(f.seed, static_cast<u64>(i));
                                const float mid = f.width * ((static_cast<float>(i) + 0.5f) / static_cast<float>(strands) - 0.5f) + 1.6f * valueNoise3(vec3(p.y * 0.035f, static_cast<float>(i) * 7.3f, 0.5f), f.seed);
                                const float r = (2.4f + 3.2f * hashToFloat(h)) * (1.0f + 0.25f * valueNoise3(vec3(p.y * 0.07f, static_cast<float>(i) * 3.1f, 2.5f), f.seed)) + 0.5f * std::max(7.0f - p.y, 0.0f) * 0.6f;
                                const float e = std::sqrt((along - mid) * (along - mid) + 1.7f * across * across);
                                d = std::min(d, e - std::max(r, 0.7f * s));
                            }
                            MaterialId& m = ws[voxelIndex(x, y, z)];
                            if (d < 0.0f && p.y < top) {
                                if (m != AIR && p.y <= f.height - 8.0f) continue;
                                m = !wet ? lavaFallMat_ : p.y < 5.0f + 3.0f * hashToFloat(hash3(x, z, y, f.seed)) ? pools_.foam : pools_.fall;
                            } else if (wet) continue;
                            else if (d < 5.0f && p.y > f.height - 10.0f && m != AIR && !mats_.isLiquid(m)) m = d < 2.0f ? magmaRock_ : obsidian_;
                        }
            }
}

int WorldGenerator::climateClassAt(double x, double z) const {
    if (!planet_) return -1;
    const PlanetSample s = planetSample(x, z, false);
    return s.elevation <= 0.0f ? -1 : PlanetMap::climateClass(s.tSea - lapseVox_ * s.elevation, s.tAmp, s.precip);
}

bool WorldGenerator::windowCell(i64 cx, i64 cz) const {
    if (!belt_.enabled) return false;
    const i64 n = belt_.windowCells, sx = floorDiv(cx, n), sz = floorDiv(cz, n);
    const u64 h = hash3(sx, 0x33, sz, static_cast<u64>(seed_) ^ 0x3173ull);
    if (hashToFloat(h) >= belt_.windowChance) return false;
    // Not at the edge, so windows keep a distance.
    return cx - sx * n == 1 + static_cast<i64>(hashToFloat(hashCombine(h, 1)) * static_cast<float>(n - 2)) &&
           cz - sz * n == 1 + static_cast<i64>(hashToFloat(hashCombine(h, 2)) * static_cast<float>(n - 2));
}

const CaveForm* WorldGenerator::windowShaft(i64 sx, i64 sz) const {
    static const std::string label = "Kaltes Fenster";
    const u64 key = hash3(sx, 0x34, sz, 0x3173);
    {
        std::lock_guard lock(formMutex_);
        if (auto it = windows_.find(key); it != windows_.end()) return it->second.get();
    }
    std::unique_ptr<CaveForm> f;
    const i64 n = belt_.windowCells;
    for (i64 k = 0; k < n * n && !f; ++k) {
        const i64 cx = sx * n + k % n, cz = sz * n + k / n;
        if (!windowCell(cx, cz)) continue;
        const float m = 1.0f / voxelSize_;
        const dvec2 at = glm::floor(dvec2(static_cast<double>(cx) + 0.5, static_cast<double>(cz) + 0.5) * dvec2(regionSize_.x, regionSize_.z));
        const vec2 belt = beltAt(at.x, at.y);
        const int next = std::min(belt_.crust + 1, static_cast<int>(caveLayers_.size()) - 1);
        const float crust = caveLayers_[next].top - caveLayers_[belt_.crust].top;
        const float ground = compose(sampleRaw(at.x, at.y), at.x, at.y, false).rawHeight;
        Rng rng(hash3(cx, 0x35, cz, static_cast<u64>(seed_)));
        f = std::make_unique<CaveForm>();
        f->type = CaveForm::Type::Shaft;
        f->label = &label;
        const float top = belt.x - rng.range(14.0f, 26.0f), bottom = belt.x + belt.y + crust + rng.range(18.0f, 34.0f);
        f->origin = glm::floor(dvec3(at.x, ground - bottom * m, at.y));
        f->h = (bottom - top) * m;
        f->w = rng.range(belt_.windowRadius.x, belt_.windowRadius.y) * m;
        for (float& v : f->k) v = rng.uniform();
        f->seed = rng.next() >> 8;
        const double reach = 2.8 * f->w + 16.0;
        f->lo = f->origin - dvec3(reach, 60.0, reach), f->hi = f->origin + dvec3(reach, f->h + 16.0, reach);
        // Where passages arrive: on the floor, and on the ledge near the top.
        f->port = f->origin + dvec3(0.0, 5.0, 0.0);
        const float pitch = 58.0f + 40.0f * f->k[1]; // see formAt
        f->to = f->origin + dvec3(f->w - 10.0, std::floor(0.84 * f->h / pitch + f->k[2] - 1.0) * pitch - f->k[2] * pitch + 3.0, 0.0);
    }
    std::lock_guard lock(formMutex_);
    return windows_.emplace(key, std::move(f)).first->second.get();
}

void WorldGenerator::windowsNear(dvec3 lo, dvec3 hi, std::vector<const CaveForm*>& out) const {
    if (!belt_.enabled) return;
    const double cell = regionSize_.x * static_cast<double>(belt_.windowCells), reach = 500.0;
    const size_t before = out.size();
    for (i64 sz = static_cast<i64>(std::floor((lo.z - reach) / cell)); sz <= static_cast<i64>(std::floor((hi.z + reach) / cell)); ++sz)
        for (i64 sx = static_cast<i64>(std::floor((lo.x - reach) / cell)); sx <= static_cast<i64>(std::floor((hi.x + reach) / cell)); ++sx)
            if (const CaveForm* f = windowShaft(sx, sz); f && glm::all(glm::lessThanEqual(f->lo, hi)) && glm::all(glm::greaterThanEqual(f->hi, lo))) out.push_back(f);
    if (out.size() != before) std::sort(out.begin(), out.end(), [](const CaveForm* a, const CaveForm* b) { return a->seed < b->seed; });
}

} // namespace vox
