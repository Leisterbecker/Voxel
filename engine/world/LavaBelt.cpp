// Climate above and lava belt below (D-H8, D-H9): which climate the biomes of a cave region live under, how deep the lava belt
// lies, and the cold windows through it. Part of WorldGenerator, data in assets/caves.json ("belt", "climates").
//
// The belt is a layer of the underground whose depth wanders: broad waves, higher along plate borders, and hot spots where
// it nearly reaches the surface. Below it lies a crust without any caves. Only cold windows lead through: a wide shaft with a
// winding ledge, in the middle of a few regions without lava.
#include "world/CavesInline.hpp"

#include "core/Hash.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>

#include <atomic>
#include <cmath>
#include <stdexcept>

namespace vox {

namespace {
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
    memo = {instance_, x, z, {top, thick}};
    return memo.v;
}

int WorldGenerator::beltSide(dvec3 p) const {
    if (!belt_.enabled) return -1;
    const float depth = (compose(sampleRaw(p.x, p.z), p.x, p.z, false).rawHeight - static_cast<float>(p.y)) * voxelSize_;
    const float d = layerDepth(depth, beltAt(p.x, p.z)), margin = layerWarp_ * 0.5f;
    const float top = caveLayers_[belt_.crust].top, bottom = belt_.crust + 1 < static_cast<int>(caveLayers_.size()) ? caveLayers_[belt_.crust + 1].top : 1e9f;
    return d < top - margin ? -1 : d > bottom + margin ? 1 : 0;
}

u8 WorldGenerator::regionClimate(i64 cx, i64 cz) const {
    const u64 key = hash3(cx, 0x11, cz, 0xC11A);
    {
        std::shared_lock lock(regionMutex_);
        if (auto it = regionClimates_.find(key); it != regionClimates_.end()) return it->second;
    }
    u8 c = 4; // temperate without the planet map
    if (planet_) {
        const double x = (static_cast<double>(cx) + 0.5) * regionSize_.x, z = (static_cast<double>(cz) + 0.5) * regionSize_.z;
        const Raw raw = sampleRaw(x, z);
        const float height = std::max(compose(raw, x, z, false).rawHeight, 0.0f);
        const dvec2 p = planetPosition(x, z);
        c = static_cast<u8>(PlanetMap::climateClass(raw.tSea - lapseVox_ * height, raw.tAmp, planet_->climateAt(p.x, p.y).precip));
    }
    for (i64 k = 0; k < 9; ++k)
        if (windowCell(cx + k % 3 - 1, cz + k / 3 - 1)) c |= 0x80;
    std::unique_lock lock(regionMutex_);
    regionClimates_.emplace(key, c);
    return c;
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
