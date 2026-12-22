// Table mountains (Tafelberge, D-G11): flat-topped plateaus with a cliff band and a talus apron, landmarks seen from
// kilometres away. They are part of the base terrain (applied right after baseHeight, before relief and hydrology),
// so rivers flow around them, erosion notches their edges, the scree rule (D-G8) finds their feet and the biome
// selection sees their height (a mesa in the badlands gets a "mesa_peaks" top).
//
// One candidate per `mesas.cellSize` cell. Its centre and radius come from the cell hash alone, so a column can reject
// far cells without any noise lookup; only cells in reach build (and cache) the full description, which needs the
// base height and climate at the centre.
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace vox {

namespace {
u64 mesaKey(i64 cx, i64 cz) { return hash3(cx, 0x7AFE1, cz, 0x3E5A); }
} // namespace

void WorldGenerator::loadMesas(const nlohmann::json& m) {
    const float toVox = 1.0f / voxelSize_;
    auto range = [&](const char* key, vec2 fallback) {
        return m.contains(key) ? vec2(m[key][0].get<float>(), m[key][1].get<float>()) : fallback;
    };
    MesaParams& p = mesaParams_;
    p.cellSize = m.value("cellSize", 1500.0) * toVox;
    p.chance = m.value("chance", 0.3f);
    p.radius = range("radius", {120.0f, 300.0f}) * toVox;
    p.rise = range("rise", {35.0f, 80.0f}) * toVox;
    p.cliffShare = range("cliffShare", {0.55f, 0.75f});
    p.cliffSlope = m.value("cliffSlope", 2.5f);
    p.apronSlope = m.value("apronSlope", 0.55f);
    p.ledge = m.value("ledge", 4.0f) * toVox;
    p.ragged = m.value("ragged", 0.22f);
    p.stretch = std::max(1.0f, m.value("stretch", 1.6f));
    p.temperature = range("temperature", {-1.0f, 2.0f});
    p.humidity = range("humidity", {-1.0f, 2.0f});
    p.minHeight = m.value("minHeight", 3.0f) * toVox;
    p.maxMountain = m.value("maxMountain", 0.15f);
    // Largest horizontal reach from the centre: ragged outline + cliff + apron.
    const float cliffW = p.rise.y * p.cliffShare.y / p.cliffSlope;
    const float apronW = p.rise.y * (1.0f - p.cliffShare.x) / p.apronSlope;
    p.reach = p.radius.y * p.stretch * (1.0f + p.ragged * 1.3f) + cliffW + apronW;
    p.enabled = m.value("enabled", true) && p.chance > 0.0f && 2.0 * p.reach < p.cellSize * 1.9;
}

// Centre and radius of a cell's candidate from its hash only (no noise): the cheap reach test.
bool WorldGenerator::mesaCandidate(i64 cx, i64 cz, dvec2& center, float& radius) const {
    Rng rng(mesaKey(cx, cz) ^ static_cast<u64>(seed_));
    if (!rng.chance(mesaParams_.chance)) return false;
    center = dvec2((cx + rng.range(0.3f, 0.7f)) * mesaParams_.cellSize, (cz + rng.range(0.3f, 0.7f)) * mesaParams_.cellSize);
    radius = rng.range(mesaParams_.radius.x, mesaParams_.radius.y);
    return true;
}

const WorldGenerator::Mesa& WorldGenerator::mesa(i64 cx, i64 cz) const {
    const u64 key = mesaKey(cx, cz);
    {
        std::lock_guard lock(settlementMutex_);
        if (auto it = mesas_.find(key); it != mesas_.end()) return *it->second;
    }
    auto m = std::make_unique<Mesa>();
    const MesaParams& p = mesaParams_;
    if (mesaCandidate(cx, cz, m->center, m->radius)) {
        Rng rng(hashCombine(mesaKey(cx, cz) ^ static_cast<u64>(seed_), 1));
        const Raw raw = sampleRaw(m->center.x, m->center.y);
        float mm;
        const float base = baseHeight(raw, mm);
        const float temp = raw.temp * 0.5f + 0.5f, humid = raw.humid * 0.5f + 0.5f;
        m->valid = base > seaLevel_ + p.minHeight && mm <= p.maxMountain;
        if (rockMap_) { // the rock decides (D-G32): flat layers of sandstone and lava make table mountains; badlands keep theirs
            const SurfaceBiome& b = surface_[climateBiome(selectBiome(baseHeight_, temp, humid, 0.0f), raw, base, 0.0f)];
            const float share = b.ownRock ? 1.0f : rocks_[rockTypeAt(m->center.x, m->center.y)].mesas;
            // Not on the flanks of high mountains.
            m->valid = m->valid && ruggedness(raw.planet * voxelSize_, raw.upland) < 0.4f && hashToFloat(hashCombine(mesaKey(cx, cz) ^ static_cast<u64>(seed_), 0x60C)) < share;
        } else {
            m->valid = m->valid && temp >= p.temperature.x && temp <= p.temperature.y && humid >= p.humidity.x && humid <= p.humidity.y;
        }
        m->rise = rng.range(p.rise.x, p.rise.y);
        m->top = base + m->rise;
        m->cliffDrop = m->rise * rng.range(p.cliffShare.x, p.cliffShare.y);
        m->cliffWidth = m->cliffDrop / p.cliffSlope;
        m->apronWidth = (m->rise - m->cliffDrop) / p.apronSlope + m->cliffDrop * 0.15f;
        m->seed = rng.next();
        const float a = rng.range(0.0f, 6.2831853f);
        m->axis = vec2(std::cos(a), std::sin(a));
        m->elong = std::sqrt(rng.range(1.0f, p.stretch * p.stretch)); // radius = geometric mean of both half axes
    }
    std::lock_guard lock(settlementMutex_);
    auto [it, inserted] = mesas_.emplace(key, std::move(m));
    return *it->second;
}

// Height of the table mountains at (x, z) over the base terrain `h` (voxels): max(h, plateau profile).
float WorldGenerator::mesaHeight(double x, double z, float h) const {
    if (!mesaParams_.enabled) return h;
    const MesaParams& p = mesaParams_;
    const i64 cx0 = static_cast<i64>(std::floor((x - p.reach) / p.cellSize));
    const i64 cz0 = static_cast<i64>(std::floor((z - p.reach) / p.cellSize));
    const i64 cx1 = static_cast<i64>(std::floor((x + p.reach) / p.cellSize));
    const i64 cz1 = static_cast<i64>(std::floor((z + p.reach) / p.cellSize));
    float out = h;
    for (i64 cz = cz0; cz <= cz1; ++cz)
        for (i64 cx = cx0; cx <= cx1; ++cx) {
            dvec2 c;
            float r;
            if (!mesaCandidate(cx, cz, c, r)) continue;
            const double far = glm::length(dvec2(x, z) - c);
            if (far > r * p.stretch * (1.0f + p.ragged * 1.3f) + p.rise.y * p.cliffShare.y / p.cliffSlope +
                          p.rise.y * (1.0f - p.cliffShare.x) / p.apronSlope)
                continue;
            const Mesa& m = mesa(cx, cz);
            if (!m.valid) continue;
            // Elongated outline (along m.axis), ragged with bays and spurs (large octave) and smaller notches.
            const dvec2 d = dvec2(x, z) - c;
            const double along = d.x * m.axis.x + d.y * m.axis.y, across = -d.x * m.axis.y + d.y * m.axis.x;
            const double dist = std::sqrt(along * along / (m.elong * m.elong) + across * across * m.elong * m.elong);
            const float n = p.ragged * (0.6f * vnoise(x, z, m.radius * 0.8f, m.seed) + 0.28f * vnoise(x, z, m.radius * 0.3f, m.seed + 1) +
                                        0.12f * vnoise(x, z, m.radius * 0.1f, m.seed + 3));
            const float out0 = static_cast<float>(dist) - m.radius * (1.0f + n); // < 0 on the plateau
            float prof;
            if (out0 <= 0.0f) {
                // Plateau: almost flat, a slight dome and gentle undulation (no hills on top).
                const float e = std::clamp(-out0 / m.radius, 0.0f, 1.0f);
                prof = m.top - 0.04f * m.rise * (1.0f - e) + 0.03f * m.rise * vnoise(x, z, m.radius * 0.3f, m.seed + 2);
            } else if (out0 < m.cliffWidth) {
                // Cliff band: drop in ledges (vertical steps with narrow shelves), like the badland terraces.
                const float t = out0 / m.cliffWidth;
                const float drop = m.cliffDrop * t;
                float hc = m.top - 0.04f * m.rise - drop;
                if (p.ledge > 0.0f) {
                    const float k = hc / p.ledge, f = k - std::floor(k);
                    hc = std::min((std::floor(k) + glm::smoothstep(0.7f, 1.0f, f)) * p.ledge, m.top - 0.04f * m.rise);
                }
                prof = hc;
            } else {
                // Talus apron: concave fall from the foot of the cliff to the surrounding terrain.
                const float foot = m.top - 0.04f * m.rise - m.cliffDrop;
                const float s = std::min(1.0f, (out0 - m.cliffWidth) / m.apronWidth);
                prof = foot + (h - foot) * (1.0f - (1.0f - s) * (1.0f - s));
            }
            out = std::max(out, prof);
        }
    return out;
}

std::vector<dvec3> WorldGenerator::mesasNear(double x0, double z0, double x1, double z1) const {
    std::vector<dvec3> out;
    if (!mesaParams_.enabled) return out;
    const MesaParams& p = mesaParams_;
    for (i64 cz = static_cast<i64>(std::floor(z0 / p.cellSize)); cz <= static_cast<i64>(std::floor(z1 / p.cellSize)); ++cz)
        for (i64 cx = static_cast<i64>(std::floor(x0 / p.cellSize)); cx <= static_cast<i64>(std::floor(x1 / p.cellSize)); ++cx) {
            dvec2 c;
            float r;
            if (!mesaCandidate(cx, cz, c, r)) continue;
            const Mesa& m = mesa(cx, cz);
            if (m.valid) out.push_back(dvec3(m.center.x, m.top, m.center.y));
        }
    return out;
}

} // namespace vox
