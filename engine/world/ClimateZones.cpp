// Climate zones (D-G42, worldgen.json planet.biomes.zones): regions whose climate differs from the temperate one the biome
// windows were tuned for get biomes of their own. A zone is a soft window on the climate at the spot and lists which biome
// becomes which; the soft edge turns into a mosaic of patches, so savanna and dry forest interlock over tens of kilometres.
#include "core/Hash.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace vox {

namespace {

float window(const vec3& w, float v) {
    const float soft = std::max(w.z, 1e-4f);
    return std::min(std::clamp((v - w.x) / soft + 1.0f, 0.0f, 1.0f), std::clamp((w.y - v) / soft + 1.0f, 0.0f, 1.0f));
}

} // namespace

void WorldGenerator::loadClimateZones(const nlohmann::json& zones, const std::function<int(const std::string&)>& biomeIndex) {
    zonesOf_.assign(surface_.size(), {});
    for (const auto& j : zones) {
        ClimateZone z;
        const auto read = [&](const char* key, vec3& w) {
            if (!j.contains(key)) return;
            const auto& a = j[key];
            if (!a.is_array() || a.size() < 2) throw std::runtime_error(std::string("climate zone: ") + key + ": expected [lo, hi(, soft)]");
            w = vec3(a[0].get<float>(), a[1].get<float>(), a.size() > 2 ? a[2].get<float>() : w.z);
        };
        read("mean", z.mean), read("coldest", z.coldest), read("warmest", z.warmest), read("humidity", z.humidity);
        read("precipitation", z.precipitation), read("aboveSea", z.aboveSea), read("coastKm", z.coastKm);
        z.scale = j.value("scale", 1500.0f) / voxelSize_;
        z.seed = std::hash<std::string>{}(j.at("name").get<std::string>()) ^ 0xC71A;
        const int id = static_cast<int>(zones_.size());
        for (const auto& [from, to] : j.at("swaps").items()) zonesOf_[biomeIndex(from)].push_back({id, biomeIndex(to.get<std::string>())});
        zones_.push_back(z);
    }
}

float WorldGenerator::zoneWeight(const ClimateZone& z, const Raw& r, float t, float hReal) const {
    const float w = std::min(window(z.coldest, t - r.tAmp), window(z.mean, t));
    if (w <= 0.0f) return 0.0f;
    return std::min({w, window(z.warmest, t + r.tAmp), window(z.precipitation, r.precip), window(z.humidity, r.precip / (20.0f * std::max(t, 0.0f) + 200.0f)),
                     window(z.aboveSea, (hReal - seaLevel_) * voxelSize_), window(z.coastKm, -r.coast)});
}

int WorldGenerator::zoneSwap(int biome, const Raw& r, float hReal, float jitter) const {
    if (zones_.empty() || zonesOf_[biome].empty()) return biome;
    const float t = r.tSea - lapseVox_ * std::max(hReal, 0.0f) + jitter / 0.03f * climBorder_ * 0.5f;
    for (const auto& [id, to] : zonesOf_[biome]) {
        const ClimateZone& z = zones_[id];
        const float w = zoneWeight(z, r, t, hReal);
        if (w >= 1.0f) return to;
        if (w <= 0.0f) continue;
        const float n = vnoise(r.x, r.z, z.scale, z.seed) + 0.3f * vnoise(r.x, r.z, z.scale * 0.2f, z.seed + 1);
        if (n > shareThreshold(w)) return to;
    }
    return biome;
}

} // namespace vox
