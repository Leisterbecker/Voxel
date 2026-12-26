// Cold country (D-G45, worldgen.json "coldLand"): glaciers that flow out of the firn down the valleys of high ranges, their
// crevasses and moraines, and the patterned ground of the tundra (ice wedge polygons, stone rings).
#include "core/Hash.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>

namespace vox {

namespace {

float smooth(float a, float b, float v) {
    const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

void WorldGenerator::loadColdLand(const nlohmann::json& j, const std::function<int(const std::string&)>& biomeIndex) {
    ColdParams& c = cold_;
    const float vox = 1.0f / voxelSize_;
    const auto& g = j.at("glaciers");
    c.thickness = g.value("thickness", 75.0f) * vox;
    c.width = g.value("width", 2.1f);
    c.warmest = vec2(g.at("warmest")[0].get<float>(), g.at("warmest")[1].get<float>());
    c.rugged = vec2(g.at("ruggedness")[0].get<float>(), g.at("ruggedness")[1].get<float>());
    c.moraine = g.value("moraine", 9.0f) * vox;
    c.tongue = biomeIndex(g.at("biome")), c.till = biomeIndex(g.at("moraineBiome")), c.crack = biomeIndex(g.at("crevasseBiome"));
    c.crackCell = g.value("crevasseCell", 26.0f) * vox;
    c.crackShare = shareThreshold(g.value("crevasseShare", 0.35f));
    for (const auto& p : j.value("patterns", nlohmann::json::array())) {
        Pattern q;
        q.biome = biomeIndex(p.at("biome")), q.edge = biomeIndex(p.at("edge"));
        q.cell = p.at("cell").get<float>() * vox, q.width = p.at("width").get<float>() * vox, q.depth = p.at("depth").get<float>() * vox;
        q.salt = std::hash<std::string>{}(p.at("biome").get<std::string>()) ^ 0x70E1; // by name: more biomes don't move the pattern
        c.patterns.push_back(q);
    }
    c.enabled = true;
}

// Ice in the valleys: a function of the raw sample alone, so terrain, biome and far view agree. The valley floor lies about
// at the regional height, its climate decides how far down the tongue reaches.
WorldGenerator::ValleyIce WorldGenerator::valleyIce(const Raw& r) const {
    ValleyIce out;
    const ColdParams& c = cold_;
    if (!c.enabled || !relief_.enabled || r.coast > -0.5f) return out;
    const float warm = r.tSea - lapseVox_ * std::max(r.planet, 0.0f) + r.tAmp;
    if (warm > c.warmest.y + 1.5f) return out;
    const float rug = std::min(ruggedness(r.planet * voxelSize_, r.upland) + r.rock.rugged, 1.0f);
    const float high = smooth(c.rugged.x, c.rugged.y, rug);
    if (high <= 0.0f) return out;
    const float cold = 1.0f - smooth(c.warmest.x, c.warmest.y, warm + 1.2f * vnoise(r.x, r.z, 2600.0f / voxelSize_, 0x61A1));
    if (cold <= 0.0f) return out;
    const float w = glm::mix(relief_.valleyFloor.x, relief_.valleyFloor.y, rug) * r.rock.valley;
    const float wide = w * c.width * (1.0f + 0.25f * vnoise(r.x, r.z, 900.0f / voxelSize_, 0x61A2)) * (0.45f + 0.55f * high) * std::sqrt(std::min(cold * 2.5f, 1.0f));
    const float q = std::abs(r.massif) / relief_.noiseRange / std::max(wide, 1e-4f);
    if (q > 1.4f) return out;
    // Steep snout, slightly arched back.
    const float full = std::sqrt(std::min(cold * 3.0f, 1.0f)) * high;
    if (q < 1.0f) out.ice = c.thickness * full * std::pow(1.0f - q * q, 0.45f);
    // Side moraines: ridges of rubble the ice has pushed up; ribbons of debris on its back where two tongues have met.
    const float side = std::exp(-(q - 1.1f) * (q - 1.1f) * 90.0f) * (0.65f + 0.5f * vnoise(r.x, r.z, 130.0f / voxelSize_, 0x61A3));
    out.moraine = c.moraine * full * std::max(side, 0.0f);
    const float line = 0.22f + 0.3f * (0.5f + 0.5f * vnoise(r.x, r.z, 5200.0f / voxelSize_, r.massif > 0.0f ? 0x61A4 : 0x61A5));
    const float ribbon = 0.035f * (1.0f + 0.7f * vnoise(r.x, r.z, 260.0f / voxelSize_, 0x61A6)) * smooth(0.0f, 0.5f, full);
    out.debris = q > 0.93f || std::abs(q - line) < ribbon;
    if (out.debris && q < 0.93f) out.moraine = 1.4f / voxelSize_ * (1.0f - std::abs(q - line) / ribbon);
    return out;
}

// Depth of a crevasse at (x, z), 0 on whole ice. Cracks are lenses across the flow, in fields where the ice is under strain.
float WorldGenerator::crevasse(const Raw& r, double x, double z, bool tongue) const {
    const ColdParams& c = cold_;
    const float vox = 1.0f / voxelSize_;
    const float field = vnoise(x, z, 420.0f * vox, 0xC2E1) + 0.35f * vnoise(x, z, 120.0f * vox, 0xC2E2);
    if (field < c.crackShare - 0.1f) return 0.0f;
    const i64 gx = static_cast<i64>(std::floor(x / c.crackCell)), gz = static_cast<i64>(std::floor(z / c.crackCell));
    float axis;
    if (tongue) { // across the valley
        const double d = 60.0 * vox;
        const float mx = nMassif_.point2D(x + d, z) - r.massif, mz = nMassif_.point2D(x, z + d) - r.massif;
        axis = std::atan2(mz, mx);
    } else axis = 3.1f * vnoise(x, z, 1500.0f * vox, 0xC2E3);
    float deepest = 0.0f;
    for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
        for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
            const u64 h = hashCombine(hash2(cx, cz, 0xC2E4), static_cast<u64>(seed_));
            if (hashToFloat(h) > 0.3f + 1.6f * (field - c.crackShare)) continue;
            const dvec2 at((cx + 0.15 + 0.7 * hashToFloat(hashCombine(h, 1))) * c.crackCell, (cz + 0.15 + 0.7 * hashToFloat(hashCombine(h, 2))) * c.crackCell);
            const vec2 p(dvec2(x, z) - at);
            const float a = axis + 0.5f * (hashToFloat(hashCombine(h, 3)) - 0.5f);
            const float len = c.crackCell * glm::mix(0.45f, 1.1f, hashToFloat(hashCombine(h, 4)));
            const float u = (p.x * std::cos(a) + p.y * std::sin(a)) / len;
            if (std::abs(u) >= 1.0f) continue;
            const float bow = 0.12f * len * (1.0f - u * u) + 0.35f * vox * vnoise(x, z, 3.0f * vox, 0xC2E5);
            const float v = std::abs(p.y * std::cos(a) - p.x * std::sin(a) - bow);
            const float wide = vox * glm::mix(0.35f, 1.9f, std::pow(hashToFloat(hashCombine(h, 5)), 2.0f)) * std::pow(1.0f - u * u, 0.7f);
            if (v >= wide) continue;
            const float s = v / wide;
            deepest = std::max(deepest, vox * glm::mix(4.0f, 17.0f, hashToFloat(hashCombine(h, 6))) * std::pow(1.0f - u * u, 0.5f) * std::pow(1.0f - s * s, 0.35f));
        }
    return deepest;
}

// Patterned ground: cells of irregular polygons, 0 on their border. Returns the distance to the border in voxels.
float WorldGenerator::polygonBorder(double x, double z, float cell, u64 salt) const {
    const double wx = x + 0.22 * cell * vnoise(x, z, 0.9f * cell, salt + 1), wz = z + 0.22 * cell * vnoise(x, z, 0.9f * cell, salt + 2);
    const i64 gx = static_cast<i64>(std::floor(wx / cell)), gz = static_cast<i64>(std::floor(wz / cell));
    std::array<dvec2, 9> pts;
    double best = 1e300;
    int near = 0, n = 0;
    for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
        for (i64 cx = gx - 1; cx <= gx + 1; ++cx, ++n) {
            const u64 h = hash2(cx, cz, salt);
            pts[n] = dvec2((cx + 0.12 + 0.76 * hashToFloat(h)) * cell, (cz + 0.12 + 0.76 * hashToFloat(hashCombine(h, 1))) * cell);
            const dvec2 d = pts[n] - dvec2(wx, wz);
            if (const double q = glm::dot(d, d); q < best) best = q, near = n;
        }
    double border = 1e300;
    for (int i = 0; i < 9; ++i) {
        if (i == near) continue;
        const dvec2 ab = pts[i] - pts[near];
        border = std::min(border, glm::dot((pts[i] + pts[near]) * 0.5 - dvec2(wx, wz), ab) / std::max(glm::length(ab), 1e-6));
    }
    return static_cast<float>(border);
}

// Fine forms on dry ground after the hydrology: changes the height (voxels) and the biome of the column.
void WorldGenerator::coldForms(const Raw& r, double x, double z, float slope, float& h, int& biome) const {
    const ColdParams& c = cold_;
    if (!c.enabled) return;
    const int b = rootBiome(biome);
    if (b == c.tongue || b == nivalBiome_) {
        const float d = crevasse(r, x, z, b == c.tongue);
        if (d > 0.0f) h -= d, biome = c.crack;
        return;
    }
    if (slope > 0.12f) return; // patterned ground lies flat
    for (const Pattern& p : c.patterns) {
        if (biome != p.biome) continue;
        const float d = polygonBorder(x, z, p.cell, p.salt);
        if (d >= p.width) return;
        const float t = 1.0f - d / p.width;
        h -= p.depth * t * (2.0f - t);
        if (t > 0.25f) biome = p.edge;
        return;
    }
}

} // namespace vox
