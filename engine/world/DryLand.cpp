// Badlands (D-G49): dry, soft, layered rock that rain has cut to pieces. Each rock has its own badlands (worldgen.json
// "geology" -> types[].badlands: the biome and the amount of each form), the forms take turns over some kilometers:
//   gullies   knife-edged ridges with spurs and rills above flat, sandy washes
//   domes     round clay hills, painted in bands
//   pillars   rims of plateaus that dissolve into fins and hoodoos
//   buttes    lone towers with a cliff, a flat top and a skirt of rubble
//   gorges    loess: flat tops cut by ravines with upright walls
// Everything is raised above the ground of the hydrology, never cut into it, and fades out towards water, the border of the
// climate and other rocks: nothing dams a river, no lake hangs above a ravine.
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

using glm::smoothstep;

namespace vox {

void WorldGenerator::loadDryLand(const nlohmann::json& def, const std::function<int(const std::string&)>& biomeIndex) {
    DryParams& p = dry_;
    if (!planet_ || !rockMap_ || !def.value("enabled", true)) return;
    p.source = biomeIndex(def.at("source").get<std::string>());
    p.parts.assign(surface_.size(), {});
    for (const auto& [name, parts] : def.at("parts").items()) {
        auto& q = p.parts[biomeIndex(name)];
        const char* keys[] = {"wash", "dome", "pillar", "top"};
        for (int i = 0; i < 4; ++i)
            if (parts.contains(keys[i])) q[i] = biomeIndex(parts[keys[i]].get<std::string>());
    }
    const auto v2 = [&](const char* key, vec2 d) { return def.contains(key) ? vec2(def[key][0].get<float>(), def[key][1].get<float>()) : d; };
    if (def.contains("yardangs")) p.yardang = biomeIndex(def["yardangs"].get<std::string>());
    if (def.contains("basins")) {
        const auto& b = def["basins"];
        p.basinScale = b.value("scaleKm", 16.0f) * 1000.0f / voxelSize_, p.basinFrom = shareThreshold(b.value("share", 0.5f));
        p.basinClimate = vec2(b.value("mean", 9.0f), b.value("humidity", 0.5f));
    }
    p.patchy = def.value("patchy", p.patchy);
    p.ridge = v2("ridge", p.ridge), p.dome = v2("dome", p.dome), p.pillar = v2("pillar", p.pillar), p.butte = v2("butte", p.butte), p.gorge = v2("gorge", p.gorge);
    for (RockType& t : rocks_) {
        if (t.badlandName.empty()) continue;
        t.badlandBiome = biomeIndex(t.badlandName);
    }
    p.enabled = true;
}

// 0 outside .. 1 in the heart of badlands; the same windows as the biome, soft on their inner side.
float WorldGenerator::badlandShare(const Raw& r, float h) const {
    const RockRelief& k = r.rock;
    if (!dry_.enabled || k.gullies + k.domes + k.pillars + k.buttes + k.gorges <= 0.02f) return 0.0f;
    // The climate of the region with little of the local noise: whole badlands instead of a sprinkling of patches.
    const SurfaceBiome& b = surface_[dry_.source];
    const float mean = r.tSea - lapseVox_ * std::max(r.planet, 0.0f), keep = dry_.patchy;
    const float temp = 0.5f + 0.5f * glm::mix((mean - climTempRef_) / climTempScale_, r.temp, keep);
    const float humid = 0.5f + 0.5f * glm::mix(std::log(std::max(r.precip, 20.0f) / climPrecipRef_) / std::log(climPrecipScale_), r.humid, keep);
    float w = std::min({(temp - b.temperature.x) / 0.05f, (b.humidity.y - humid) / 0.05f, 1.0f});
    if (w <= 0.0f) return 0.0f;
    w *= smoothstep(seaLevel_ + 6.0f / voxelSize_, seaLevel_ + 25.0f / voxelSize_, h);
    if (dunes_.enabled) w *= 1.0f - std::min(8.0f * duneSea(r, r.x, r.z), 1.0f);
    if (w <= 0.0f) return 0.0f;
    float taken = 0.0f; // climates that turn the badlands into something else (savanna, rain forest)
    const float t = r.tSea - lapseVox_ * std::max(h, 0.0f);
    for (const auto& [id, to] : zonesOf_[dry_.source]) taken = std::max(taken, zoneWeight(zones_[id], r, t, h));
    return w * std::clamp(1.0f - 3.0f * taken, 0.0f, 1.0f) * awayFromInselberg(r, r.x, r.z);
}

// Where the air is cold and dry the ranges stand around wide basins filled up with their own rubble. Regional climate only.
float WorldGenerator::dryBasin(const Raw& r, double x, double z) const {
    const DryParams& p = dry_;
    if (!p.enabled || p.basinFrom > 1.5f || r.coast > -4.0f) return 0.0f;
    const float t = r.tSea - lapseVox_ * std::max(r.planet, 0.0f), dry = r.precip / (20.0f * std::max(t, 0.0f) + 200.0f);
    float w = (1.0f - smoothstep(p.basinClimate.x - 1.5f, p.basinClimate.x + 1.0f, t)) * (1.0f - smoothstep(p.basinClimate.y - 0.06f, p.basinClimate.y + 0.06f, dry));
    if (w <= 0.0f) return 0.0f;
    const float n = vnoise(x, z, p.basinScale, 0xD970) + 0.35f * vnoise(x, z, p.basinScale * 0.25f, 0xD971) + 0.1f * vnoise(x, z, p.basinScale * 0.05f, 0xD972);
    return w * smoothstep(p.basinFrom, p.basinFrom + 0.3f, n);
}

// Rain on a slope (m, gradient `g` in m per m): gullies run down it side by side and join, each octave follows the slope the
// ones before it have made, so rills lead into gullies and gullies into ravines. Returns the depth cut away, >= 0.
float WorldGenerator::rainGullies(dvec2 at, vec2 g, float wave, int octaves, float depth, u64 seed) {
    float cut = 0.0f;
    for (int o = 0; o < octaves; ++o, wave *= 0.46f) {
        const float s = glm::length(g);
        if (s < 0.03f) break;
        const vec2 along(-g.y / s, g.x / s);
        const i64 cx = static_cast<i64>(std::floor(at.x / wave)), cz = static_cast<i64>(std::floor(at.y / wave));
        const vec2 f(static_cast<float>(at.x - static_cast<double>(cx) * wave) / wave, static_cast<float>(at.y - static_cast<double>(cz) * wave) / wave);
        float sum = 0.0f, value = 0.0f, turn = 0.0f;
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i) {
                const u64 h = hash2(cx + i, cz + j, seed + static_cast<u64>(o));
                const vec2 d = f - vec2(static_cast<float>(i) + 0.15f + 0.7f * hashToFloat(h), static_cast<float>(j) + 0.15f + 0.7f * hashToFloat(hashCombine(h, 1)));
                float w = 1.0f - glm::dot(d, d) / 1.3f;
                if (w <= 0.0f) continue;
                w *= w;
                const float phase = 6.2832f * glm::dot(d, along);
                sum += w, value += w * std::cos(phase), turn -= w * std::sin(phase);
            }
        if (sum <= 1e-4f) continue;
        const float amp = depth * wave * std::min(s, 1.0f);
        cut += 0.5f * amp * (1.0f - value / sum);
        g += along * (0.5f * amp * 6.2832f / wave * turn / sum);
    }
    return cut;
}

float WorldGenerator::dryForm(const Raw& r, double x, double z, float h, float waterDist, DryPart& part) const {
    part = DryPart::None;
    const float share = badlandShare(r, h);
    if (share <= 0.01f) return 0.0f;
    const float w = share * smoothstep(12.0f, 55.0f, waterDist * voxelSize_);
    if (w <= 0.01f) return 0.0f;
    const DryParams& p = dry_;
    const float mpv = 1.0f / voxelSize_;
    const auto n = [&](float scale, u64 seed) { return vnoiseTurned(x, z, scale * mpv, seed); };
    const auto where = [&](float scale, u64 seed, float lo, float hi) { return smoothstep(lo, hi, n(scale, seed) + 0.3f * n(scale * 0.3f, seed + 1)); };
    const auto pick = [](vec2 v, float t) { return glm::mix(v.x, v.y, std::clamp(t, 0.0f, 1.0f)); };
    const float grand = 0.5f + 0.6f * n(1500.0f, 0xD901) + 0.2f * n(420.0f, 0xD902); // size of the forms here, 0..1
    // Towards the border the bodies shrink and end in walls of their own instead of being flattened.
    const float less = 1.0f - w;
    float best = 0.0f; // m
    const auto offer = [&](float raise, DryPart as) {
        if (raise > best) best = raise, part = as;
    };
    const float ridges = r.rock.gullies * where(3100.0f, 0xD903, -0.6f, -0.1f), ridgeH = pick(p.ridge, grand);
    const float domes = r.rock.domes * where(2300.0f, 0xD910, 0.0f, 0.4f), domeH = pick(p.dome, grand);
    const float rims = r.rock.pillars * where(2700.0f, 0xD920, 0.0f, 0.3f), rimH = pick(p.pillar, grand);
    float floor = 0.0f; // how much this is the flat ground between the forms

    // --- Tables, walls and round hills: a smooth body first, then the rain ----------------------------------------------
    if (ridges + domes + rims > 0.02f) {
        struct Body { float height = 0, wall = 0, dome = 0, rim = 0, edge = -1; };
        const auto body = [&](double dx, double dz) {
            Body b;
            const auto q = [&](float scale, u64 seed) { return vnoiseTurned(x + dx, z + dz, scale * mpv, seed); };
            if (ridges > 0.02f) b.wall = ridges * ridgeH * smoothstep(-0.3f, 0.42f, q(300.0f, 0xD905) + 0.45f * q(112.0f, 0xD906) + 0.17f * q(43.0f, 0xD907) - 1.1f * less);
            if (domes > 0.02f) {
                const float u = std::clamp((q(128.0f, 0xD912) + 0.4f * q(52.0f, 0xD913) + 0.12f - less) / 0.9f, 0.0f, 1.0f);
                b.dome = domes * domeH * (1.0f - (1.0f - u) * (1.0f - u));
            }
            if (rims > 0.02f) {
                b.edge = q(330.0f, 0xD922) + 0.45f * q(115.0f, 0xD923) + 0.16f * q(40.0f, 0xD924) - 1.1f * less;
                const float talus = smoothstep(-0.45f, 0.1f, b.edge);
                b.rim = rims * rimH * std::max(smoothstep(0.02f, 0.13f, b.edge), 0.45f * talus * talus);
            }
            b.height = std::max({b.wall, b.dome, b.rim});
            return b;
        };
        const Body b = body(0, 0);
        const double e = 3.0 * mpv;
        const vec2 g = vec2(body(e, 0).height - b.height, body(0, e).height - b.height) / 3.0f;
        const dvec2 at(x * voxelSize_, z * voxelSize_);
        const bool round = b.dome >= b.height, rim = !round && b.rim >= b.height;
        float cut = 0.0f;
        if (glm::length(g) > 0.03f) cut = round ? rainGullies(at, g, 17.0f, 3, 0.28f, 0xD950) : rainGullies(at, g, rim ? 44.0f : 98.0f, 5, rim ? 0.5f : 0.4f, 0xD954);
        const float raise = std::max(b.height - cut, 0.1f * b.height);
        const float full = std::max({ridges * ridgeH, rims * rimH, 1.0f});
        offer(raise, round ? DryPart::Dome : raise > 0.9f * full && glm::length(g) < 0.3f ? DryPart::Top : DryPart::Slope);
        floor = std::max({ridges, domes, rims}) * (1.0f - std::min(raise / 1.4f, 1.0f));
        if (rims > 0.02f && b.edge > -0.42f && b.edge < 0.12f) {
            // The rim dissolves into fins and hoodoos: needles between the gullies, thinning out down the slope.
            const float cell = 7.2f * mpv, top = rims * rimH;
            const double wx = x + 2.2 * mpv * n(15.0f, 0xD926), wz = z + 2.2 * mpv * n(15.0f, 0xD927);
            const i64 gx = static_cast<i64>(std::floor(wx / cell)), gz = static_cast<i64>(std::floor(wz / cell));
            const float dense = smoothstep(-0.42f, -0.02f, b.edge);
            float tall = 0.0f;
            for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
                for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
                    const u64 k = hashCombine(hash2(cx, cz, 0xD928), static_cast<u64>(seed_));
                    if (hashToFloat(k) > 0.92f * dense) continue;
                    const dvec2 c((cx + 0.2 + 0.6 * hashToFloat(hashCombine(k, 1))) * cell, (cz + 0.2 + 0.6 * hashToFloat(hashCombine(k, 2))) * cell);
                    const float radius = cell * glm::mix(0.17f, 0.46f, hashToFloat(hashCombine(k, 3)));
                    const float q = static_cast<float>(glm::length(dvec2(wx, wz) - c)) / radius;
                    if (q >= 1.0f) continue;
                    const float height = glm::mix(0.35f, 1.02f, dense * (0.45f + 0.55f * hashToFloat(hashCombine(k, 4))));
                    tall = std::max(tall, height * std::pow(1.0f - q * q * q * q, 0.6f));
                }
            offer(top * tall, DryPart::Pillar);
        }
    }
    // --- Buttes and needles -------------------------------------------------------------------------------------------
    if (const float a = r.rock.buttes; a > 0.02f) {
        const float field = where(5200.0f, 0xD930, -0.05f, 0.4f);
        const float cell = 430.0f * mpv;
        const i64 gx = static_cast<i64>(std::floor(x / cell)), gz = static_cast<i64>(std::floor(z / cell));
        for (i64 cz = gz - 1; field > 0.0f && cz <= gz + 1; ++cz)
            for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
                const u64 k = hashCombine(hash2(cx, cz, 0xD932), static_cast<u64>(seed_));
                if (hashToFloat(k) > 0.5f) continue;
                const dvec2 at((cx + 0.2 + 0.6 * hashToFloat(hashCombine(k, 1))) * cell, (cz + 0.2 + 0.6 * hashToFloat(hashCombine(k, 2))) * cell);
                const float size = hashToFloat(hashCombine(k, 3));
                const float radius = glm::mix(6.0f, 88.0f, size * size * size); // m; mostly slender
                const float tall = pick(p.butte, 0.25f + 0.5f * hashToFloat(hashCombine(k, 4)) + 0.35f * std::min(size * 1.3f, 1.0f));
                const float apron = 0.36f * tall;                         // height of the skirt
                const vec2 d = vec2(dvec2(x, z) - at) * voxelSize_;
                const float turn = 6.2832f * hashToFloat(hashCombine(k, 5)), stretch = 1.0f + 0.9f * hashToFloat(hashCombine(k, 6));
                const float u = d.x * std::cos(turn) + d.y * std::sin(turn), v = d.y * std::cos(turn) - d.x * std::sin(turn);
                const float reach = radius * stretch + 2.3f * apron;
                if (d.x * d.x + d.y * d.y > reach * reach * 1.3f) continue;
                const float out = std::sqrt(u * u / stretch + v * v * stretch) - radius * (1.0f + 0.3f * n(std::max(radius * 0.7f, 7.0f), k) + 0.12f * n(std::max(radius * 0.2f, 3.0f), k + 1));
                if (out > 2.3f * apron) continue;
                float up;
                if (out < 0.0f) { // cliff with a ledge or two, flat top
                    const float in = -out, wide = 1.4f + 0.05f * tall;
                    const float ledge = 0.62f + 0.1f * hashToFloat(hashCombine(k, 7));
                    up = apron + (tall - apron) * (ledge * smoothstep(0.0f, wide, in) + (1.0f - ledge) * smoothstep(1.9f * wide, 2.7f * wide, in));
                    if (radius < 13.0f) up = apron + (tall - apron) * std::pow(std::min(in / (radius * 0.75f), 1.0f), 0.4f);
                    up += 0.8f * n(9.0f, 0xD935);
                } else {
                    const float s = 1.0f - out / (2.3f * apron);
                    up = apron * std::pow(s, 1.45f) * (1.0f + 0.12f * n(12.0f, 0xD936));
                }
                offer(a * smoothstep(0.0f, 0.5f, field) * smoothstep(0.1f, 0.6f, w) * up, out < 0.0f ? DryPart::Pillar : DryPart::Slope);
            }
    }
    // --- Loess ravines ------------------------------------------------------------------------------------------------
    if (const float a = r.rock.gorges * where(3600.0f, 0xD940, -0.7f, -0.15f); a > 0.02f) {
        const float deep = pick(p.gorge, grand);
        const float c = std::min(std::abs(n(290.0f, 0xD942) + 0.42f * n(98.0f, 0xD943) + 0.15f * n(30.0f, 0xD944) + 0.03f * n(8.0f, 0xD945)), 0.5f * w + 0.06f * n(26.0f, 0xD94A));
        const float side = std::abs(n(92.0f, 0xD946) + 0.4f * n(33.0f, 0xD947) + 0.06f * n(8.0f, 0xD948));
        const float wall = 0.12f * smoothstep(0.04f, 0.09f, c) + 0.88f * smoothstep(0.09f, 0.125f, c);
        const float gully = (1.0f - smoothstep(0.05f, 0.11f, side)) * (1.0f - smoothstep(0.2f, 0.42f, c));
        // The tops are not quite flat, and fall in broad steps to the rim.
        const float step = 0.85f + 0.09f * smoothstep(0.2f, 0.23f, c) + 0.06f * smoothstep(0.34f, 0.37f, c);
        const float raise = a * deep * wall * step * (1.0f - 0.8f * gully) + a * wall * 1.2f * n(60.0f, 0xD949);
        offer(raise, wall * (1.0f - gully) > 0.9f ? DryPart::Top : DryPart::Slope);
        floor = std::max(floor, a * (1.0f - std::min(raise / 1.5f, 1.0f)));
    }
    if (best < 1.6f && floor * share > 0.35f) part = DryPart::Wash;
    if (best < 0.8f && part != DryPart::Wash) part = DryPart::None;
    return smoothstep(0.0f, 0.2f, w) * std::max(best, 0.0f) * mpv;
}

// Yardangs: hulls of old lake clay, all pointing downwind, blunt in front and tapering behind. Height in voxels.
float WorldGenerator::yardangs(int biome, double x, double z, const LandMix& land) const {
    if (biome != dry_.yardang || biome < 0) return 0.0f;
    const float mpv = 1.0f / voxelSize_;
    double px = x, pz = z;
    patchWarp(px, pz);
    float inside = 0.0f; // from the edge of the micro-biome, so the hulls grow out of the plain
    for (const auto& p : surface_[rootBiome(biome)].patches) {
        if (p.biome != biome) continue;
        const float f = land.n ? landBlend(land, [&](const LandFx& fx) { return fx.patch[p.biome]; }) : 1.0f;
        inside = vnoise(px, pz, p.scale, p.seed) + 0.2f * vnoise(px, pz, p.scale * 0.2f, p.seed + 1) - (f != 1.0f ? shareThreshold(p.share * f) : p.threshold);
    }
    const float ca = std::cos(dunes_.windAngle), sa = std::sin(dunes_.windAngle);
    const double bend = 9.0 * mpv * vnoiseTurned(x, z, 260.0f * mpv, 0xD960);
    const double u = x * ca + z * sa, v = z * ca - x * sa + bend;
    const float n = vnoise(u / 6.0, v, 15.0f * mpv, 0xD961) + 0.35f * vnoise(u / 5.0, v, 6.0f * mpv, 0xD962);
    const float ahead = vnoise((u - 7.0 * mpv) / 6.0, v, 15.0f * mpv, 0xD961) - vnoise((u + 7.0 * mpv) / 6.0, v, 15.0f * mpv, 0xD961); // < 0 on the windward end
    const float hull = smoothstep(0.05f, ahead < 0.0f ? 0.2f : 0.42f, n);
    const float tall = glm::mix(2.0f, 9.0f, std::clamp(0.5f + 0.7f * vnoiseTurned(x, z, 190.0f * mpv, 0xD963), 0.0f, 1.0f));
    return smoothstep(0.0f, 0.12f, inside) * tall * hull * (1.0f + 0.1f * vnoise(u / 3.0, v, 3.0f * mpv, 0xD964)) * mpv;
}

int WorldGenerator::dryBiome(int biome, DryPart part) const {
    if (part == DryPart::None || part == DryPart::Slope || !dry_.enabled) return biome;
    const int to = dry_.parts[rootBiome(biome)][static_cast<int>(part) - 2];
    return to >= 0 ? to : biome;
}

} // namespace vox
