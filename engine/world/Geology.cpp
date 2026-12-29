// Rock provinces (D-G32): what the ground is made of, and how that shapes the land.
//
// A second region map (LandscapeMap with its own seed, worldgen.json "geology") covers the planet with provinces of one
// rock, chosen from tectonics, height and climate: granite, gneiss, limestone, sandstone, slate, volcanic rock, moraine
// and loess ... Landscape types that need a rock (a karst plateau stands on limestone) set it with effects.rock.
//
// A province decides
//   * the strata below the soil: materials, thickness, folds; steep faces show the layers instead of one cliff material,
//   * the relief style of the uplands (RockRelief, blended over the wide borders): domes, plateaus with scarps, benches,
//     walls with towers, narrow or broad valleys, height of the hills,
//   * the water style (few streams and many springs on limestone), soil (rock, sand) and the colour of loose stones.
// Everything is a pure function of the position; only with the planet map.
#include "world/WorldGenerator.hpp"

#include "core/Log.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace vox {

void WorldGenerator::loadGeology(const nlohmann::json& def, const nlohmann::json& planetDef) {
    rockMap_ = sharedLandscapes(def, planetDef, planet_, seed_);
    if (!rockMap_) return;
    const float toVox = 1.0f / voxelSize_;
    contactScale_ = def.value("contactScale", 60.0f) * toVox;
    contactFray_ = def.value("contactFray", 0.35f);
    auto mat = [&](const nlohmann::json& j) { return mats_.id(j.get<std::string>()); };
    for (int t = 0; t < rockMap_->typeCount(); ++t) {
        const nlohmann::json& e = rockMap_->type(t).effects;
        RockType r;
        for (const auto& m : e.at("strata")) r.strata.push_back(mat(m));
        if (r.strata.empty()) throw std::runtime_error("geology: " + rockMap_->type(t).name + " has no strata");
        r.thickness = std::max(e.value("thickness", 2.5f) * toVox, 1.0f);
        r.wave = e.value("wave", 1.5f) * r.thickness;
        if (e.contains("fold")) r.fold = e["fold"].at(0).get<float>() * toVox, r.foldScale = e["fold"].at(1).get<float>() * toVox;
        if (e.contains("fault")) r.fault = e["fault"].at(0).get<float>() * toVox, r.faultScale = e["fault"].at(1).get<float>() * toVox;
        if (e.contains("badlands")) { // D-G49: which badlands, and how much of each form
            const auto& v = e["badlands"];
            r.badlands = true;
            r.badlandName = v.at("biome").get<std::string>();
            r.relief.gullies = v.value("gullies", 0.0f), r.relief.domes = v.value("domes", 0.0f), r.relief.pillars = v.value("pillars", 0.0f);
            r.relief.buttes = v.value("buttes", 0.0f), r.relief.gorges = v.value("gorges", 0.0f);
        }
        r.lime = e.value("lime", false);
        r.mesas = e.value("mesas", 0.0f);
        r.cliffSlope = e.value("cliffSlope", 1.0f);
        if (e.contains("stones"))
            for (int i = 0; i < 3; ++i) r.stones[i] = mat(e["stones"].at(i));
        else
            for (int i = 0; i < 3; ++i) r.stones[i] = r.strata[static_cast<size_t>(i) % r.strata.size()];
        if (e.contains("relief")) {
            const auto& v = e["relief"];
            RockRelief& k = r.relief;
            k.rugged = v.value("rugged", k.rugged);
            k.height = v.value("height", k.height), k.hills = v.value("hills", k.hills), k.crest = v.value("crest", k.crest);
            k.valley = v.value("valley", k.valley), k.dome = v.value("dome", k.dome), k.wall = v.value("wall", k.wall);
            k.bench = v.value("bench", k.bench), k.towers = v.value("towers", k.towers);
        }
        if (e.contains("water")) {
            const auto& v = e["water"];
            r.lakes = v.value("lakes", 1.0f), r.ponds = v.value("ponds", 1.0f), r.streams = v.value("streams", 1.0f);
            r.springs = v.value("springs", 1.0f), r.wet = v.value("wet", 1.0f), r.bog = v.value("bog", 1.0f);
            r.erosion = v.value("erosion", 1.0f), r.talus = v.value("talus", 1.0f);
        }
        if (e.contains("soil")) {
            const auto& v = e["soil"];
            r.relief.soilRock = v.value("rock", 0.0f), r.relief.soilSand = v.value("sand", 0.0f), r.relief.moisture = v.value("moisture", 0.0f);
        }
        if (e.contains("forms")) { // amounts 0..1 of the single landforms (D-G33)
            const auto& v = e["forms"];
            r.volcanoes = r.relief.volcanoes = v.value("volcanoes", 0.0f);
            r.relief.drumlins = v.value("drumlins", 0.0f), r.relief.sinkholes = v.value("sinkholes", 0.0f), r.relief.city = v.value("city", 0.0f);
            r.relief.inselbergs = v.value("inselbergs", 0.0f), r.relief.monoliths = v.value("monoliths", 0.0f); // D-G54
        }
        if (e.contains("coast")) { // shore of this rock (D-G34)
            const auto& v = e["coast"];
            r.relief.seaCliff = v.value("cliff", 0.0f), r.relief.dunes = v.value("dunes", 0.0f);
            r.relief.flats = v.value("flats", 0.0f), r.relief.skerries = v.value("skerries", 0.0f);
            if (v.contains("beach"))
                for (const auto& m : v["beach"]) r.beach.push_back(mat(m));
        }
        if (r.volcanoes > 0.0f && rocks_[volcanoRock_ < static_cast<int>(rocks_.size()) ? volcanoRock_ : 0].volcanoes <= 0.0f) volcanoRock_ = t;
        rocks_.push_back(std::move(r));
    }
    badlandsAsName_ = def.value("badlandsAs", std::string{});
    if (def.contains("form")) {
        const auto& f = def["form"];
        rockForm_.wallAt = f.value("wallAt", rockForm_.wallAt);
        rockForm_.wallSlope = f.value("wallSlope", rockForm_.wallSlope);
        rockForm_.wallFray = f.value("wallFray", rockForm_.wallFray);
        rockForm_.benchStep = f.value("benchStep", rockForm_.benchStep * voxelSize_) * toVox;
        rockForm_.benchShare = f.value("benchShare", rockForm_.benchShare);
        rockForm_.benchRiser = f.value("benchRiser", rockForm_.benchRiser);
    }
}

// Names of biomes and landscape types, resolved once both are loaded. Landscape types may stand on a certain rock
// (effects.rock).
void WorldGenerator::linkGeology() {
    if (!rockMap_) return;
    if (!badlandsAsName_.empty()) {
        for (size_t i = 0; i < surface_.size(); ++i)
            if (surface_[i].name == badlandsAsName_) badlandsAs_ = static_cast<int>(i);
        if (badlandsAs_ < 0) throw std::runtime_error("geology.badlandsAs: unknown biome " + badlandsAsName_);
    }
    if (!land_) return;
    landRock_.assign(land_->typeCount(), -1);
    for (int t = 0; t < land_->typeCount(); ++t) {
        const nlohmann::json e = land_->type(t).effects.value("effects", nlohmann::json::object());
        if (!e.contains("rock")) continue;
        const std::string name = e["rock"].get<std::string>();
        for (int i = 0; i < rockMap_->typeCount(); ++i)
            if (rockMap_->type(i).name == name) landRock_[t] = i;
        if (landRock_[t] < 0) throw std::runtime_error("landscapes: unknown rock " + name);
    }
}

LandMix WorldGenerator::rockMix(double x, double z) const {
    if (!rockMap_) return {};
    if (float q; !volcanic_.great.empty()) { // a great volcano is one pile of its own lava (D-G49)
        vec2 dir;
        if (greatVolcano(x, z, q, dir) && q < 0.97f) {
            LandMix m;
            m.n = 1, m.type[0] = static_cast<u8>(volcanoRock_), m.w[0] = 1.0f;
            return m;
        }
    }
    const dvec2 p = planetPosition(x, z);
    LandMix m = rockMap_->at(p.x, p.y);
    if (landRock_.empty()) return m;
    const LandMix l = land_->at(p.x, p.y);
    bool any = false;
    for (int i = 0; i < l.n; ++i) any |= landRock_[l.type[i]] >= 0;
    if (!any) return m;
    // The landscape's own rock takes its share of the weight, the province keeps the rest; not where the rock cannot
    // be (no outwash sands high in the mountains).
    const dvec2 q = p + shoreWarp(x, z); // the same ground as in planetSample
    const float elevation = planet_->elevationAt(q.x, q.y);
    float w[6];
    u8 t[6];
    int n = 0;
    auto add = [&](int type, float weight) {
        for (int i = 0; i < n; ++i)
            if (t[i] == type) {
                w[i] += weight;
                return;
            }
        t[n] = static_cast<u8>(type), w[n++] = weight;
    };
    float rest = 0.0f;
    for (int i = 0; i < l.n; ++i) {
        const int k = landRock_[l.type[i]];
        float share = 0.0f;
        if (k >= 0) {
            const vec3 e = rockMap_->type(k).elevation;
            share = 1.0f - glm::smoothstep(e.y, e.y + e.z * 2.0f, elevation);
            if (share > 0.0f) add(k, l.w[i] * share);
        }
        rest += l.w[i] * (1.0f - share);
    }
    if (rest > 0.0f)
        for (int i = 0; i < m.n; ++i) add(m.type[i], m.w[i] * rest);
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
            if (w[j] > w[i]) std::swap(w[i], w[j]), std::swap(t[i], t[j]);
    m.n = std::min(n, 3);
    float sum = 0.0f;
    for (int i = 0; i < m.n; ++i) sum += w[i];
    for (int i = 0; i < m.n; ++i) m.type[i] = t[i], m.w[i] = w[i] / sum;
    return m;
}

WorldGenerator::RockRelief WorldGenerator::rockRelief(const LandMix& m) const {
    if (!m.n) return {};
    RockRelief r = RockRelief::zero();
    for (int i = 0; i < m.n; ++i) r.add(rocks_[m.type[i]].relief, m.w[i]);
    return r;
}

// The rock that crops out at a position: the province border is a ragged contact, not a blend.
int WorldGenerator::rockPick(const LandMix& m, double x, double z) const {
    if (m.n <= 1) return m.n ? m.type[0] : -1;
    int best = 0;
    float bw = -1e9f;
    for (int i = 0; i < m.n; ++i) {
        const u64 s = 0x6E01 + m.type[i] * 2ull;
        const float w = m.w[i] + contactFray_ * (0.7f * vnoise(x, z, contactScale_, s) + 0.3f * vnoise(x, z, contactScale_ * 0.17f, s + 1));
        if (w > bw) bw = w, best = i;
    }
    return m.type[best];
}

int WorldGenerator::rockTypeAt(double x, double z) const { return rockMap_ ? rockPick(rockMix(x, z), x, z) : -1; }

// Vertical offset of the layers (voxels): gentle waves everywhere, folds in rocks that went through a mountain building.
float WorldGenerator::rockShift(const RockType& r, float strataNoise, double x, double z) const {
    float s = strataNoise * r.wave;
    if (r.fold > 0.0f) s += r.fold * (0.8f * vnoise(x, z, r.foldScale, 0xF01D) + 0.2f * vnoise(x, z, r.foldScale * 0.3f, 0xF01E));
    if (r.fault > 0.0f) {
        // Faults: blocks of crust slipped against each other, the layers break off and go on higher or lower.
        const double wx = x + 0.12 * r.faultScale * vnoise(x, z, r.faultScale * 0.6f, 0xFA17), wz = z + 0.12 * r.faultScale * vnoise(x, z, r.faultScale * 0.6f, 0xFA18);
        const i64 a = static_cast<i64>(std::floor((wx * 0.927 + wz * 0.375) / r.faultScale));
        const i64 b = static_cast<i64>(std::floor((wz * 0.848 - wx * 0.53) / (r.faultScale * 1.9)));
        s += r.fault * 2.0f * (hashToFloat(hash2(a, b, 0xFA19)) - 0.5f);
    }
    return s;
}

MaterialId WorldGenerator::bedAt(Bedding& b, float y) const {
    const RockType& r = *b.rock;
    if (y < b.lo || y >= b.hi) {
        const float F = r.thickness * 6.0f;
        // Border below formation i: uneven spacing, drifting sideways so that formations swell and thin out.
        auto border = [&](i64 i) {
            return F * (static_cast<float>(i) + 0.6f * (hashToFloat(hash2(i, 1, 0xBED1)) - 0.5f) +
                        0.17f * vnoise(b.x, b.z, 130.0f / voxelSize_, 0xBED2 + static_cast<u64>(i) * 7));
        };
        i64 i = static_cast<i64>(std::floor(y / F));
        if (y < border(i)) --i;
        else if (y >= border(i + 1)) ++i;
        b.id = i, b.lo = border(i), b.hi = border(i + 1);
        const u64 h = hash2(i, 2, 0xBED3);
        const float u = hashToFloat(h);
        // One in five is a single massive bank, most have a few beds, some are finely banded.
        b.beds = u < 0.2f ? 1 : u < 0.72f ? 2 + static_cast<int>(hashToFloat(hashCombine(h, 1)) * 5.0f) : 8 + static_cast<int>(hashToFloat(hashCombine(h, 1)) * 14.0f);
        b.beds = std::clamp(b.beds, 1, std::max(1, static_cast<int>((b.hi - b.lo) / (1.5f * static_cast<float>(b.step)))));
        b.main = r.strata[hashCombine(h, 2) % r.strata.size()], b.other = r.strata[hashCombine(h, 3) % r.strata.size()];
    }
    if (b.beds == 1) return b.main;
    const float t = (y - b.lo) / (b.hi - b.lo) * static_cast<float>(b.beds);
    i64 j = static_cast<i64>(std::floor(t));
    if (t - static_cast<float>(j) < 0.75f * hashToFloat(hash2(b.id, j, 0xBED4))) --j; // beds between a quarter and almost two units thick
    const float k = hashToFloat(hash2(b.id, j, 0xBED5));
    return k < 0.52f ? b.main : k < 0.93f ? b.other : r.strata[hash2(b.id, j, 0xBED6) % r.strata.size()];
}

// Rock per column of a chunk: the mix at the corners (shared with the neighbours), bilinear weights in between.
void WorldGenerator::rockColumns(Column& col, i64 x0, i64 z0, int step) const {
    constexpr int N = CHUNK_SIZE;
    std::fill(std::begin(col.rock), std::end(col.rock), static_cast<u8>(255));
    if (!rockMap_) return;
    const double x1 = static_cast<double>(x0 + N * step), z1 = static_cast<double>(z0 + N * step);
    const LandMix c[4] = {rockMix(static_cast<double>(x0), static_cast<double>(z0)), rockMix(x1, static_cast<double>(z0)),
                          rockMix(static_cast<double>(x0), z1), rockMix(x1, z1)};
    bool one = true;
    for (const LandMix& m : c) one = one && m.n == 1 && m.type[0] == c[0].type[0];
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const int o = i + j * N;
            const double x = static_cast<double>(x0 + i * step), z = static_cast<double>(z0 + j * step);
            int t = c[0].type[0];
            if (!one) {
                const float tx = static_cast<float>(i) / N, tz = static_cast<float>(j) / N;
                const float cw[4] = {(1 - tx) * (1 - tz), tx * (1 - tz), (1 - tx) * tz, tx * tz};
                LandMix m;
                for (int k = 0; k < 4; ++k)
                    for (int a = 0; a < c[k].n; ++a) {
                        int s = 0;
                        while (s < m.n && m.type[s] != c[k].type[a]) ++s;
                        if (s == m.n) {
                            if (m.n == 3) continue; // more than three rocks meet: the rest is dropped
                            m.type[m.n++] = c[k].type[a];
                        }
                        m.w[s] += cw[k] * c[k].w[a];
                    }
                t = rockPick(m, x, z);
            }
            col.rock[o] = static_cast<u8>(t);
            col.strata[o] = rockShift(rocks_[t], col.strata[o], x, z);
        }
}

} // namespace vox
