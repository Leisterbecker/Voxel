// Single landforms of the rock provinces (D-G33), worldgen.json "landforms". Which rock has which form, and how much of
// it, stands in "geology" -> types[].forms; everything is a pure function of the position, only with the planet map.
//
// Part of the base terrain, seen by the hydrology (landforms):
//   * volcanoes (basalt): cones with or without a crater, and maars, explosion craters with a low ring of tuff that hold
//     round lakes. One candidate per cell, like the table mountains (D-G11).
//   * drumlins (moraine): swarms of streamlined hills, all aligned with the ice flow of their region.
// Added after the hydrology, on dry ground away from rivers and lakes (crags), so nothing dams or drains the water:
//   * sinkholes (limestone, chalk): fields of bowls and a few collapse shafts,
//   * rock cities (block sandstone): plateaus cut by joints into blocks and towers with narrow alleys between them.
// Rock piles, block fields and basalt columns are structures (pointsOfInterest with "rocks").
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace vox {

using glm::smoothstep;

namespace {
u64 volcanoKey(i64 cx, i64 cz) { return hash3(cx, 0x701CA0, cz, 0x5EED); }
} // namespace

void WorldGenerator::loadLandforms(const nlohmann::json& def) {
    const float toVox = 1.0f / voxelSize_;
    auto range = [&](const nlohmann::json& j, const char* key, vec2 d) {
        return j.contains(key) ? vec2(j[key][0].get<float>(), j[key][1].get<float>()) : d;
    };
    LandformParams& p = landforms_;
    if (def.contains("volcanoes")) {
        const auto& v = def["volcanoes"];
        p.volcanoCell = v.value("cellSize", 2600.0) * toVox;
        p.volcanoScale = v.value("fieldScale", 9000.0f) * toVox, p.volcanoShare = v.value("fieldShare", 0.4f);
        p.maarShare = v.value("maarShare", 0.4f), p.craterShare = v.value("craterShare", 0.35f);
        p.coneRadius = range(v, "coneRadius", {260, 700}) * toVox, p.coneSlope = range(v, "coneSlope", {0.24f, 0.42f});
        p.maarRadius = range(v, "maarRadius", {110, 380}) * toVox, p.maarDepth = range(v, "maarDepth", {35, 80}) * toVox;
        p.maarRim = range(v, "maarRim", {6, 20}) * toVox;
    }
    if (def.contains("drumlins")) {
        const auto& d = def["drumlins"];
        p.drumlinCell = d.value("cellSize", 480.0) * toVox;
        p.drumlinHeight = range(d, "height", {8, 32}) * toVox, p.drumlinLength = range(d, "length", {220, 640}) * toVox;
        p.drumlinWidth = range(d, "width", {0.26f, 0.42f});
        p.swarmScale = d.value("swarmScale", 6000.0f) * toVox, p.swarmShare = d.value("swarmShare", 0.45f);
    }
    if (def.contains("sinkholes")) {
        const auto& d = def["sinkholes"];
        p.holeCell = d.value("cellSize", 58.0) * toVox;
        p.holeRadius = range(d, "radius", {3, 26}) * toVox, p.holeDepth = range(d, "depth", {0.3f, 0.6f});
        p.shaftShare = d.value("shaftShare", 0.12f);
        p.holeScale = d.value("fieldScale", 1100.0f) * toVox, p.holeShare = d.value("fieldShare", 0.35f);
    }
    if (def.contains("rockCity")) {
        const auto& c = def["rockCity"];
        p.cityScale = c.value("scale", 620.0f) * toVox, p.cityShare = c.value("share", 0.12f);
        p.cityHeight = range(c, "height", {10, 30}) * toVox;
        p.cityBlock = range(c, "block", {15, 24}) * toVox, p.cityAlley = range(c, "alley", {0.7f, 2.2f}) * toVox;
    }
}

// ---------------------------------------------------------------------------------- before the hydrology

// Centre and reach from the cell hash alone: the cheap test before the rock map is asked.
bool WorldGenerator::volcanoCandidate(i64 cx, i64 cz, dvec2& center) const {
    const u64 h = hashCombine(volcanoKey(cx, cz), static_cast<u64>(seed_));
    center = dvec2((cx + 0.3 + 0.4 * hashToFloat(hashCombine(h, 1))) * landforms_.volcanoCell, (cz + 0.3 + 0.4 * hashToFloat(hashCombine(h, 2))) * landforms_.volcanoCell);
    return true;
}

const WorldGenerator::Volcano& WorldGenerator::volcano(i64 cx, i64 cz) const {
    const u64 key = volcanoKey(cx, cz);
    {
        std::lock_guard lock(settlementMutex_);
        if (auto it = volcanoes_.find(key); it != volcanoes_.end()) return *it->second;
    }
    auto v = std::make_unique<Volcano>();
    const LandformParams& p = landforms_;
    if (volcanoCandidate(cx, cz, v->center)) {
        Rng rng(hashCombine(volcanoKey(cx, cz) ^ static_cast<u64>(seed_), 7));
        const float share = rocks_[rockTypeAt(v->center.x, v->center.y)].volcanoes;
        // Volcanic fields: many vents close together, single ones far apart in between.
        const float n = vnoise(v->center.x, v->center.y, p.volcanoScale, 0x701D) + 0.3f * vnoise(v->center.x, v->center.y, p.volcanoScale * 0.35f, 0x701E);
        const float t = shareThreshold(p.volcanoShare);
        if (rng.uniform() < share * (0.08f + 0.92f * smoothstep(t - 0.1f, t + 0.25f, n))) {
            const Raw raw = sampleRaw(v->center.x, v->center.y, false);
            float mm;
            v->base = baseHeight(raw, mm);
            v->valid = v->base > seaLevel_ + 8.0f / voxelSize_;
            v->maar = rng.chance(p.maarShare);
            v->seed = rng.next();
            if (v->maar) { // mostly small ones, a few large
                v->radius = glm::mix(p.maarRadius.x, p.maarRadius.y, std::pow(rng.uniform(), 1.6f));
                v->depth = rng.range(p.maarDepth.x, p.maarDepth.y) * std::sqrt(v->radius / p.maarRadius.y) * 1.2f;
                v->height = rng.range(p.maarRim.x, p.maarRim.y);
                v->reach = v->radius * 2.1f;
            } else {
                v->radius = glm::mix(p.coneRadius.x, p.coneRadius.y, std::pow(rng.uniform(), 1.4f));
                v->height = v->radius * rng.range(p.coneSlope.x, p.coneSlope.y);
                v->crater = rng.chance(p.craterShare) ? v->radius * rng.range(0.1f, 0.19f) : 0.0f;
                v->reach = v->radius * 1.2f;
            }
        }
    }
    std::lock_guard lock(settlementMutex_);
    auto [it, inserted] = volcanoes_.emplace(key, std::move(v));
    return *it->second;
}

namespace {
struct LastRiver {
    const void* of = nullptr;
    double x = 0.0, z = 0.0;
    bool near = false;
    GreatRivers::Site site;
};
thread_local LastRiver lastRiver; // of landforms(): compose() asks for the same column again
} // namespace

float WorldGenerator::landforms(double x, double z, float h, const Raw& r, bool rivers) const {
    if (!rockMap_) return h;
    h = singleForms(x, z, h, r);
    if (!rivers || !greatRivers_) return rivers && fens_.enabled ? fenGround(x, z, h, r, 0.0f) : h;
    GreatRivers::Site s; // valleys and channels of the great rivers cut through everything (D-G47)
    const bool near = greatRiverAt(x, z, h, s);
    if (near) h = s.ground / voxelSize_ + seaLevel_;
    if (fens_.enabled) h = fenGround(x, z, h, r, near ? s.plain : 0.0f); // level basins full of peat beside them (D-G58)
    lastRiver = {this, x, z, near, s};
    return h;
}

bool WorldGenerator::lastGreatRiver(double x, double z, GreatRivers::Site& s) const {
    if (!greatRivers_ || !lastRiver.near || lastRiver.of != this || lastRiver.x != x || lastRiver.z != z) return false;
    s = lastRiver.site;
    return true;
}

bool WorldGenerator::greatRiverAt(double x, double z, float h, GreatRivers::Site& s, float minHalf) const {
    return greatRivers_ && greatRivers_->at(planetPosition(x, z), (h - seaLevel_) * voxelSize_, s, minHalf);
}

float WorldGenerator::greatRiverLevel(double x, double z, int step) const {
    // Coarse grids would miss a channel between two samples.
    const float level = greatRivers_ ? greatRivers_->levelAt(planetPosition(x, z), step * voxelSize_ > 30.0f ? 0.55f * step * voxelSize_ : 0.0f) : -1e30f;
    return level <= -1e29f ? -1e30f : level / voxelSize_ + seaLevel_;
}

float WorldGenerator::singleForms(double x, double z, float h, const Raw& r) const {
    const RockRelief& rock = r.rock;
    if (coast_.enabled) h = coastHeight(x, z, h, r); // shelf, cliffs, beaches (D-G34)
    if (cold_.enabled) // glaciers in the valleys of high ranges (D-G45)
        if (const ValleyIce v = valleyIce(r); v.ice > 0.0f || v.moraine > 0.0f) h += v.ice + v.moraine;
    if (dunes_.enabled) // sand seas fill wide basins: the hills under them are low (D-G43)
        if (const float sea = duneSea(r, x, z); sea > 0.0f) h = glm::mix(h, r.planet, smoothstep(0.0f, 0.6f, sea));
    if (const float basin = dryBasin(r, x, z); basin > 0.0f) // wide level basins between the ranges of the cold deserts (D-G49)
        h = glm::mix(h, r.planet + 0.12f * (h - r.planet), smoothstep(0.0f, 0.7f, basin));
    if (!volcanic_.great.empty()) h = greatVolcanoHeight(x, z, h, r.planet); // D-G49
    const LandformParams& p = landforms_;
    if (rock.volcanoes > 0.0f && p.volcanoCell > 0.0) {
        const float ground = h;
        const i64 gx = static_cast<i64>(std::floor(x / p.volcanoCell)), gz = static_cast<i64>(std::floor(z / p.volcanoCell));
        for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
            for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
                dvec2 c;
                volcanoCandidate(cx, cz, c);
                const float d = static_cast<float>(glm::length(dvec2(x, z) - c));
                if (d > std::max(p.coneRadius.y * 1.2f, p.maarRadius.y * 2.1f)) continue;
                const Volcano& v = volcano(cx, cz);
                if (!v.valid || d >= v.reach) continue;
                // Outline: a little out of round.
                const float q = d / (v.radius * (1.0f + 0.1f * vnoise(x, z, v.radius * 0.9f, v.seed) + 0.03f * vnoise(x, z, v.radius * 0.2f, v.seed + 1)));
                if (v.maar) {
                    if (q < 1.0f) { // steep funnel with a flat floor; the ground water fills it
                        const float wall = smoothstep(0.62f, 1.0f, q);
                        h = glm::mix(v.base - v.depth, h + v.height, wall);
                    } else h += v.height * (1.0f - smoothstep(1.0f, 2.0f, q)); // low ring of tuff
                } else if (q < 1.15f) {
                    // Concave flank, furrowed by rain; the top is a rounded plug or a crater.
                    const float s = std::clamp(1.0f - q / 1.15f, 0.0f, 1.0f);
                    float rise = v.height * std::pow(s, 1.55f) * 1.2f;
                    const vec2 dir = vec2(dvec2(x, z) - c) / std::max(d, 1.0f);
                    rise *= 1.0f + 0.1f * smoothstep(0.05f, 0.4f, q) * vnoise(dir.x * 900.0, dir.y * 900.0, 160.0f, v.seed + 2);
                    if (v.crater > 0.0f && d < v.crater * 1.6f) {
                        const float top = v.height * std::pow(1.0f - v.crater / (v.radius * 1.15f), 1.55f) * 1.2f;
                        const float cq = d / v.crater;
                        rise = std::min(rise, glm::mix(top - v.crater * 0.55f, top, smoothstep(0.15f, 1.0f, cq)));
                    } else if (v.crater <= 0.0f) rise = std::min(rise, v.height * 1.02f + 0.1f * (rise - v.height));
                    h += rise;
                }
            }
        h = glm::mix(ground, h, smoothstep(0.0f, 0.25f, rock.volcanoes)); // no cut edge where another rock begins
    }
    if (rock.drumlins > 0.0f && p.drumlinCell > 0.0) {
        const float n = vnoise(x, z, p.swarmScale, 0xD201) + 0.3f * vnoise(x, z, p.swarmScale * 0.3f, 0xD202);
        const float t = shareThreshold(p.swarmShare);
        const float swarm = rock.drumlins * smoothstep(t - 0.12f, t + 0.12f, n);
        if (swarm > 0.02f) {
            const i64 gx = static_cast<i64>(std::floor(x / p.drumlinCell)), gz = static_cast<i64>(std::floor(z / p.drumlinCell));
            float top = 0.0f;
            for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
                for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
                    const u64 k = hashCombine(hash2(cx, cz, 0xD203), static_cast<u64>(seed_));
                    if (hashToFloat(k) > 0.8f) continue;
                    const dvec2 c((cx + 0.25 + 0.5 * hashToFloat(hashCombine(k, 1))) * p.drumlinCell, (cz + 0.25 + 0.5 * hashToFloat(hashCombine(k, 2))) * p.drumlinCell);
                    const float len = 0.5f * glm::mix(p.drumlinLength.x, p.drumlinLength.y, hashToFloat(hashCombine(k, 3)));
                    const vec2 d(dvec2(x, z) - c);
                    if (glm::dot(d, d) > len * len) continue;
                    const float wid = len * glm::mix(p.drumlinWidth.x, p.drumlinWidth.y, hashToFloat(hashCombine(k, 4)));
                    // Ice flow: turns slowly over tens of kilometres, a few degrees of scatter per hill.
                    const float a = 3.5f * vnoise(c.x, c.y, 45000.0f / voxelSize_, 0xD204) + 0.25f * (hashToFloat(hashCombine(k, 5)) - 0.5f);
                    const vec2 flow(std::cos(a), std::sin(a));
                    const float u = glm::dot(d, flow) / len, w = (d.y * flow.x - d.x * flow.y) / wid;
                    // Streamlined: blunt towards the ice (u < 0), a long tail in its lee.
                    const float uu = u < -0.35f ? (u + 0.35f) / 0.65f : (u + 0.35f) / 1.35f;
                    const float r2 = uu * uu + w * w / std::max(1.0f - 0.55f * std::max(u, 0.0f), 0.3f);
                    if (r2 >= 1.0f) continue;
                    const float height = glm::mix(p.drumlinHeight.x, p.drumlinHeight.y, hashToFloat(hashCombine(k, 6))) * (0.6f + 0.4f * len / (0.5f * p.drumlinLength.y));
                    top = std::max(top, height * (1.0f - r2) * (1.0f - 0.35f * r2));
                }
            h += (top - 0.8f * r.hills * hillAmp_ * rock.hills) * swarm; // the ice smoothed the ground between them
        }
    }
    if (inselbergs_.enabled) // bare rocks in a plain worn down around them (D-G54)
        if (const Inselberg b = inselbergAt(r, x, z); b.land > 0.01f) {
            const float dry = smoothstep(-14.0f, -4.0f, (h - seaLevel_) * voxelSize_); // they stand in shallow water, too
            if (h > r.planet) h = glm::mix(h, r.planet + 0.16f * (h - r.planet), smoothstep(0.0f, 0.75f, b.land));
            h += b.height * dry / voxelSize_;
        }
    return h;
}

bool WorldGenerator::onYoungCone(double x, double z) const {
    if (landforms_.volcanoCell <= 0.0) return false;
    const i64 gx = static_cast<i64>(std::floor(x / landforms_.volcanoCell)), gz = static_cast<i64>(std::floor(z / landforms_.volcanoCell));
    for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
        for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
            dvec2 c;
            volcanoCandidate(cx, cz, c);
            const double d = glm::length(dvec2(x, z) - c);
            if (d > landforms_.coneRadius.y) continue;
            const Volcano& v = volcano(cx, cz);
            if (v.valid && !v.maar && d < v.radius * (0.86f + 0.12f * vnoise(x, z, v.radius * 0.3f, v.seed + 7))) return true;
        }
    return false;
}

// Maars keep their water: the water style asks for it (D-G26). So do the craters of the great volcanoes (D-G49).
bool WorldGenerator::inMaar(double x, double z) const {
    if (!rockMap_ || landforms_.volcanoCell <= 0.0) return false;
    float q;
    vec2 dir;
    if (const GreatVolcano* v = greatVolcano(x, z, q, dir); v && q < 1.3f * v->crater / v->radius) return true;
    const i64 gx = static_cast<i64>(std::floor(x / landforms_.volcanoCell)), gz = static_cast<i64>(std::floor(z / landforms_.volcanoCell));
    for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
        for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
            dvec2 c;
            volcanoCandidate(cx, cz, c);
            const double d = glm::length(dvec2(x, z) - c);
            if (d > landforms_.maarRadius.y * 1.5) continue;
            const Volcano& v = volcano(cx, cz);
            if (v.valid && v.maar && d < v.radius * 1.4) return true;
        }
    return false;
}

std::vector<std::pair<dvec3, bool>> WorldGenerator::volcanoesNear(double x0, double z0, double x1, double z1) const {
    std::vector<std::pair<dvec3, bool>> out;
    if (!rockMap_ || landforms_.volcanoCell <= 0.0) return out;
    const double s = landforms_.volcanoCell;
    for (i64 cz = static_cast<i64>(std::floor(z0 / s)); cz <= static_cast<i64>(std::floor(z1 / s)); ++cz)
        for (i64 cx = static_cast<i64>(std::floor(x0 / s)); cx <= static_cast<i64>(std::floor(x1 / s)); ++cx) {
            const Volcano& v = volcano(cx, cz);
            if (v.valid) out.push_back({dvec3(v.center.x, v.maar ? v.base : v.base + v.height, v.center.y), v.maar});
        }
    return out;
}

// ---------------------------------------------------------------------------------- after the hydrology

float WorldGenerator::crags(double x, double z, float h, const RockRelief& rock, float waterDist) const {
    if (rock.sinkholes <= 0.0f && rock.city <= 0.0f) return 0.0f;
    const float dry = smoothstep(22.0f / voxelSize_, 55.0f / voxelSize_, waterDist) * smoothstep(seaLevel_ + 12.0f / voxelSize_, seaLevel_ + 25.0f / voxelSize_, h);
    if (dry <= 0.0f) return 0.0f;
    float out = 0.0f;
    if (rock.sinkholes > 0.0f && landforms_.holeCell > 0.0) out += dry * sinkholes(x, z, rock.sinkholes);
    if (rock.city > 0.0f && landforms_.cityScale > 0.0f) out += rockCity(x, z, rock.city * dry);
    return out;
}

float WorldGenerator::sinkholes(double x, double z, float amount) const {
    const LandformParams& p = landforms_;
    const float t = shareThreshold(p.holeShare);
    const i64 gx = static_cast<i64>(std::floor(x / p.holeCell)), gz = static_cast<i64>(std::floor(z / p.holeCell));
    float deepest = 0.0f;
    for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
        for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
            const u64 k = hashCombine(hash2(cx, cz, 0x51C3), static_cast<u64>(seed_));
            const float roll = hashToFloat(k);
            if (roll > 0.75f) continue;
            const float us = hashToFloat(hashCombine(k, 1));
            const float r = glm::mix(p.holeRadius.x, p.holeRadius.y, us * us * us); // mostly small
            const dvec2 c((cx + 0.2 + 0.6 * hashToFloat(hashCombine(k, 2))) * p.holeCell, (cz + 0.2 + 0.6 * hashToFloat(hashCombine(k, 3))) * p.holeCell);
            const vec2 d(dvec2(x, z) - c);
            if (glm::dot(d, d) > r * r * 1.7f) continue;
            const float a = 6.2832f * hashToFloat(hashCombine(k, 4)), stretch = 1.0f + 0.35f * hashToFloat(hashCombine(k, 5));
            const float u = d.x * std::cos(a) + d.y * std::sin(a), w = d.y * std::cos(a) - d.x * std::sin(a);
            const float q = std::sqrt(u * u / stretch + w * w * stretch) / (r * (1.0f + 0.14f * vnoise(x, z, r * 0.8f, k)));
            if (q >= 1.0f) continue;
            // Fields: many holes close together where the limestone is most jointed, single ones around them.
            const float n = vnoise(c.x, c.y, p.holeScale, 0x51C1) + 0.3f * vnoise(c.x, c.y, p.holeScale * 0.3f, 0x51C2);
            if (roll > 0.05f + 0.65f * smoothstep(t - 0.15f, t + 0.3f, n)) continue;
            const bool shaft = hashToFloat(hashCombine(k, 6)) < p.shaftShare && r > 4.0f / voxelSize_;
            const float depth = r * glm::mix(p.holeDepth.x, p.holeDepth.y, hashToFloat(hashCombine(k, 7))) * (shaft ? 1.9f : 1.0f);
            const float bowl = shaft ? 1.0f - smoothstep(0.72f, 0.9f, q) + 0.12f * (1.0f - q) : 0.5f * (1.0f + std::cos(3.1416f * q));
            deepest = std::max(deepest, depth * std::min(bowl, 1.05f));
        }
    return -deepest * std::min(amount * 1.5f, 1.0f); // shallower towards the border of the province
}

float WorldGenerator::rockCity(double x, double z, float amount) const {
    const LandformParams& p = landforms_;
    const float mpv = 1.0f / voxelSize_; // voxels per meter
    const float n = vnoise(x, z, p.cityScale, 0xC171) + 0.35f * vnoise(x, z, p.cityScale * 0.27f, 0xC172);
    const float thr = shareThreshold(p.cityShare);
    const float t = amount * smoothstep(thr - 0.02f, thr + 0.3f, n); // 0 outside .. 1 heart of the city
    if (t <= 0.03f) return 0.0f;
    // Two sets of joints, a little curved, crossing at right angles (rotated against the grid).
    const float bx = 11.0f * mpv * vnoise(x, z, 85.0f * mpv, 0xC173) + 0.9f * mpv * vnoise(x, z, 7.0f * mpv, 0xC174);
    const float bz = 11.0f * mpv * vnoise(x, z, 85.0f * mpv, 0xC175) + 0.9f * mpv * vnoise(x, z, 7.0f * mpv, 0xC176);
    constexpr double CA = 0.8290375, SA = 0.5591929; // 34 degrees
    const double u = (x * CA + z * SA) + bx, v = (z * CA - x * SA) + bz;
    struct Strip {
        i64 id;
        float dist; // to the edge of the block (voxels), negative in the alley
    };
    auto strip = [&](double c, float size, u64 salt) {
        auto line = [&](i64 i) { return (static_cast<double>(i) + 0.4 * (hashToFloat(hash2(i, 0, salt)) - 0.5) * 2.0) * size; };
        auto half = [&](i64 i) {
            const float r = hashToFloat(hash2(i, 1, salt));
            // Joints open and close along their length: alleys, dead ends, places where two blocks grew together.
            const float open = smoothstep(-0.55f, 0.05f, vnoise(x, z, 38.0f * mpv, hash2(i, 2, salt)));
            return open * glm::mix(p.cityAlley.x, p.cityAlley.y, r * r) * 0.5f + (1.0f - t) * (1.0f - t) * size * 0.32f; // the rim dissolves into single towers
        };
        i64 i = static_cast<i64>(std::floor(c / size));
        if (c < line(i)) --i;
        else if (c >= line(i + 1)) ++i;
        return Strip{i, std::min(static_cast<float>(c - line(i)) - half(i), static_cast<float>(line(i + 1) - c) - half(i + 1))};
    };
    const Strip a = strip(u, p.cityBlock.x, 0xC177), b = strip(v, p.cityBlock.y, 0xC178);
    const float d = std::min(a.dist, b.dist);
    if (d <= 0.0f) return 0.0f;
    const u64 k = hashCombine(hash2(a.id, b.id, 0xC179), static_cast<u64>(seed_));
    if (hashToFloat(k) > 0.4f + 0.55f * t) return 0.0f; // clearing where a tower fell
    const float top = glm::mix(p.cityHeight.x, p.cityHeight.y, 0.5f + 0.5f * vnoise(x, z, 260.0f * mpv, 0xC17A)) *
                      glm::mix(0.55f, 1.12f, hashToFloat(hashCombine(k, 1))) * (0.55f + 0.45f * t);
    // Nearly vertical walls with a rounded, uneven crown.
    const float wall = smoothstep(0.0f, 1.1f * mpv, d);
    const float crown = 1.0f - 0.16f * std::exp(-d / (1.6f * mpv));
    return top * wall * crown + wall * 0.7f * mpv * vnoise(x, z, 5.0f * mpv, 0xC17B);
}

} // namespace vox
