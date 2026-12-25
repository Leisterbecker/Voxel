// Dune seas (D-G43, worldgen.json "dunes"): in hot deserts sand gathers in fields tens of kilometres wide. Large ridges carry
// smaller dunes, both across the prevailing wind: a long, gentle windward side, a sharp crest, a slip face at the angle of
// repose. The crest lines wander, part and end, so the dunes read as crescents and chains instead of a corrugated sheet.
#include "core/Hash.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace vox {

namespace {

float smooth(float a, float b, float v) {
    const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Cross-section of a dune over one wave, 0..1: windward side up to the crest, then the slip face.
float profile(float phase, float crest) {
    const float s = phase - std::floor(phase);
    if (s < crest) {
        const float t = s / crest;
        return t * t * (1.7f - 0.7f * t);
    }
    const float t = (1.0f - s) / (1.0f - crest);
    return t * (0.6f + 0.4f * t); // foot runs out a little
}

} // namespace

void WorldGenerator::loadDunes(const nlohmann::json& j, int sandBiome) {
    DuneParams& d = dunes_;
    const float vox = 1.0f / voxelSize_;
    d.biome = sandBiome;
    d.fieldScale = j.value("fieldKm", 26.0f) * 1000.0f * vox;
    d.threshold = shareThreshold(j.value("share", 0.4f));
    d.warmFrom = j.value("mean", 14.0f), d.dryTo = j.value("humidity", 0.42f);
    d.windAngle = j.value("windDeg", 25.0f) * 0.01745329f;
    d.ridge = vec2(j.at("ridge")[0].get<float>(), j.at("ridge")[1].get<float>()) * vox;
    d.dune = vec2(j.at("dune")[0].get<float>(), j.at("dune")[1].get<float>()) * vox;
    d.ripple = vec2(j.at("ripple")[0].get<float>(), j.at("ripple")[1].get<float>()) * vox;
    d.drift = vec2(j.value("drift", std::vector<float>{0.8f, 2.6f})[0], j.value("drift", std::vector<float>{0.8f, 2.6f})[1]) * vox;
    for (size_t i = 0; i < surface_.size(); ++i)
        if (surface_[i].name == j.value("stone", std::string())) d.stone = static_cast<int>(i);
    d.withers.assign(mats_.count(), 0);
    for (size_t i = 1; i < d.withers.size(); ++i) {
        const std::string& n = mats_.get(static_cast<MaterialId>(i)).name;
        d.withers[i] = mats_.isPlant(static_cast<MaterialId>(i)) || n.find("moss") != std::string::npos || n.find("vine") != std::string::npos || n.find("ivy") != std::string::npos ||
                       n.find("fern") != std::string::npos;
    }
    d.enabled = true;
}

// 0 outside .. 1 in the heart of a dune sea; a function of the regional climate only, so every caller agrees.
float WorldGenerator::duneSea(const Raw& r, double x, double z) const {
    const DuneParams& d = dunes_;
    if (!d.enabled || r.tSea < d.warmFrom || r.coast > -0.5f) return 0.0f;
    const float t = r.tSea - lapseVox_ * std::max(r.planet, 0.0f), dry = r.precip / (20.0f * std::max(t, 0.0f) + 200.0f);
    float w = std::min(smooth(d.warmFrom - 1.0f, d.warmFrom + 2.0f, t), 1.0f - smooth(d.dryTo - 0.08f, d.dryTo + 0.04f, dry));
    if (w <= 0.0f) return 0.0f;
    const float n = vnoise(x, z, d.fieldScale, 0xD0E1) + 0.35f * vnoise(x, z, d.fieldScale * 0.22f, 0xD0E2) + 0.08f * vnoise(x, z, d.fieldScale * 0.03f, 0xD0E3);
    w *= smooth(d.threshold, d.threshold + 0.22f, n);
    // The sand comes to rest in the lowlands, not on plateaus and jagged ranges.
    return w * (1.0f - smooth(0.25f, 0.6f, r.rock.rugged)) * (1.0f - smooth(500.0f, 1000.0f, r.planet * voxelSize_));
}

// Height of the sand (voxels) on top of the ground.
float WorldGenerator::duneHeight(double x, double z, float sea) const {
    if (sea <= 0.0f) return 0.0f;
    const DuneParams& d = dunes_;
    const double ca = std::cos(d.windAngle), sa = std::sin(d.windAngle);
    const double u = x * ca + z * sa, v = z * ca - x * sa; // along and across the wind
    // Ridges: long, rounded waves, bent by large noise; their height varies along the crest.
    const float R = d.ridge.x, D = d.dune.x;
    const double bend = 0.9 * R * vnoise(x, z, 3.2f * R, 0xD0E4) + 0.22 * R * vnoise(x, z, 1.1f * R, 0xD0E5);
    const float along = 0.5f + 0.5f * vnoise(x, z, 2.6f * R, 0xD0E6);
    const float ridge = smooth(0.0f, 1.0f, profile(static_cast<float>(std::fmod((u + bend) / R, 4096.0)), 0.62f)) * smooth(0.1f, 0.75f, along);
    // Dunes: where they are low the wind drives them faster, so the crest bends into horns there, thins out and ends. In
    // the lanes between them the hard ground looks through.
    const float size = 0.5f + 0.5f * vnoise(u, v, 2.1f * D, 0xD0E9);
    const double wander = 0.95 * D * vnoise(x, z, 3.0f * D, 0xD0E7) + 0.55 * D * (1.0f - size);
    const float dune = profile(static_cast<float>(std::fmod((u + wander) / D, 65536.0)), 0.72f) * smooth(0.12f, 0.7f, size) * (0.35f + 0.65f * smooth(0.0f, 0.7f, ridge) + 0.35f * along);
    float h = d.ridge.y * ridge * sea * sea + d.dune.y * dune * std::sqrt(sea);
    // Wind ripples on the sand.
    const float P = d.ripple.x;
    const float wave = std::sin(6.2832f * static_cast<float>(std::fmod((u + 2.6 * P * vnoise(x, z, 7.0f * P, 0xD0EA) + 0.5 * P * vnoise(x, z, 1.6f * P, 0xD0EB)) / P, 65536.0)));
    const float where = vnoise(x, z, 24.0f * P, 0xD0EC) + 0.4f * vnoise(x, z, 5.0f * P, 0xD0ED); // only in patches
    h += d.ripple.y * (0.5f + 0.5f * wave) * smooth(0.1f, 0.5f, where) * smooth(0.05f, 0.3f, sea);
    return h;
}

float WorldGenerator::sandDrift(int biome, i64 x, i64 z) const {
    const int b = rootBiome(biome);
    if (b != dunes_.biome && b != dunes_.stone) return 0.0f;
    const float r = hashToFloat(hash2(x, z, static_cast<u64>(seed_) ^ 0xD21E));
    return glm::mix(dunes_.drift.x, dunes_.drift.y, r) * (b == dunes_.stone ? 0.55f : 1.0f);
}

} // namespace vox
