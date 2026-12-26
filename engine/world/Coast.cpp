// Coasts (D-G34), worldgen.json "coast": the strip where the land meets the sea. Only with the planet map.
//
// The planet map places the shoreline (its smooth elevation plus the local hills crosses sea level there); this step
// keeps that line and reshapes both sides of it:
//   * sea floor: a real shelf. The depth follows the distance to the coast (PlanetMap::coastDistanceKm): a few tens of
//     meters over the first kilometers, ~150 m at the shelf edge, then the continental slope down to the tectonic depth.
//   * the shore by rock (worldgen.json geology.types[].coast): cliffs with bays between the headlands and stacks in
//     front of them (chalk, limestone, basalt ...), or wide beaches with dunes (moraine, outwash), tidal flats with
//     creeks and sand banks, and skerries, low rounded islands, off granite and gneiss.
//   * by region (D-G38): fjord coasts with drowned valleys and high walls, and swarms of islets in archipelago waters.
// Heights near the shoreline serve as a measure of the distance to it: a column 2 m above the sea is close to it.
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

using glm::smoothstep;

namespace vox {

// Value noise on a turned grid: outlines made of it do not line up with the axes.
float WorldGenerator::vnoiseTurned(double x, double z, float scale, u64 seed) {
    const double a = 0.35 + 0.61 * static_cast<double>(seed % 7), c = std::cos(a), s = std::sin(a);
    return vnoise(c * x - s * z, s * x + c * z, scale, seed);
}

dvec2 WorldGenerator::shoreWarp(double x, double z) const {
    if (!coast_.enabled || coast_.warp <= 0.0f) return dvec2(0.0);
    const dvec2 p = planetPosition(x, z);
    const float near = 1.0f - smoothstep(12.0f, 30.0f, std::abs(planet_->coastDistanceKm(p.x, p.y))); // the inland keeps the map
    if (near <= 0.0f) return dvec2(0.0);
    const float mpv = 1.0f / voxelSize_;
    // How ragged a coast is changes along it: long even stretches between broken ones.
    const float rough = near * coast_.warp * (0.55f + 0.7f * smoothstep(-0.45f, 0.35f, vnoiseTurned(x, z, 38000.0f * mpv, 0xC0E0)));
    const auto axis = [&](u64 seed) {
        return rough * (1900.0f * vnoiseTurned(x, z, 7000.0f * mpv, seed) + 950.0f * vnoiseTurned(x, z, 2200.0f * mpv, seed + 1) + 330.0f * vnoiseTurned(x, z, 720.0f * mpv, seed + 2));
    };
    return dvec2(axis(0xC0E1), axis(0xC0E8));
}

void WorldGenerator::loadCoast(const nlohmann::json& def) {
    CoastParams& p = coast_;
    p.enabled = def.value("enabled", true);
    if (def.contains("shelf")) {
        const auto& s = def["shelf"];
        p.nearDepth = s.value("nearDepth", p.nearDepth), p.nearKm = s.value("nearKm", p.nearKm);
        p.edgeDepth = s.value("edgeDepth", p.edgeDepth), p.edgeKm = s.value("edgeKm", p.edgeKm);
        p.slopePerKm = s.value("slopePerKm", p.slopePerKm);
        p.width = s.contains("width") ? vec2(s["width"][0].get<float>(), s["width"][1].get<float>()) : p.width;
    }
    p.headlandScale = def.value("headlandScale", p.headlandScale);
    p.stackCell = def.value("stackCell", p.stackCell), p.stackChance = def.value("stackChance", p.stackChance);
    const auto v2 = [](const nlohmann::json& j, const char* key, vec2 d) { return j.contains(key) ? vec2(j[key][0].get<float>(), j[key][1].get<float>()) : d; };
    p.warp = def.value("warp", p.warp);
    p.cliffRange = v2(def, "cliffRange", p.cliffRange);
    p.cliffScale = def.value("cliffScale", p.cliffScale), p.cliffMax = def.value("cliffMax", p.cliffMax);
    if (def.contains("fjord")) {
        const auto& f = def["fjord"];
        p.fjordWall = v2(f, "wall", p.fjordWall), p.fjordDepth = v2(f, "depth", p.fjordDepth), p.fjordInland = f.value("inlandKm", p.fjordInland);
    }
    if (def.contains("islets")) {
        const auto& f = def["islets"];
        p.isletShare = f.value("share", p.isletShare), p.isletScale = f.value("scale", p.isletScale), p.isletHeight = f.value("height", p.isletHeight);
    }
    p.duneHeight = def.contains("duneHeight") ? vec2(def["duneHeight"][0].get<float>(), def["duneHeight"][1].get<float>()) : p.duneHeight;
}

// How much cliff (m) and how much dune coast there is around a position: headlands and bays alternate.
WorldGenerator::CoastForm WorldGenerator::coastForm(double x, double z, const Raw& r) const {
    const float mpv = 1.0f / voxelSize_;
    const RockRelief& rock = r.rock;
    CoastForm f;
    const float n = vnoise(x, z, coast_.headlandScale * mpv, 0xC0A1) + 0.35f * vnoise(x, z, coast_.headlandScale * 0.3f * mpv, 0xC0A2);
    if (rock.seaCliff > 0.0f) {
        const float head = smoothstep(-0.4f, 0.05f, n);
        // Tall and low stretches alternate over kilometers (D-G38): mostly the usual height, some coasts with great walls.
        const float s = 0.5f + 0.5f * std::clamp(1.25f * (vnoise(x, z, coast_.cliffScale * mpv, 0xC0B6) + 0.35f * vnoise(x, z, coast_.cliffScale * 0.27f * mpv, 0xC0B7)), -1.0f, 1.0f);
        const float size = s < 0.5f ? glm::mix(coast_.cliffRange.x, 1.0f, 2.0f * s) : glm::mix(1.0f, coast_.cliffRange.y, (2.0f * s - 1.0f) * (2.0f * s - 1.0f));
        f.cliff = std::min(rock.seaCliff * size, coast_.cliffMax) * head * (0.72f + 0.38f * vnoise(x, z, 900.0f * mpv, 0xC0A3));
        f.dunes = rock.dunes * (1.0f - head);
    } else f.dunes = rock.dunes;
    f.dunes *= smoothstep(-0.75f, -0.35f, n);
    if (r.isles > 0.0f && r.tSea > 18.0f) {
        // Warm archipelagos: groups of low, sandy cays between groups of rocky islands.
        f.cay = smoothstep(0.1f, 0.5f, r.isles) * smoothstep(18.5f, 21.5f, r.tSea) * smoothstep(-0.25f, 0.1f, vnoise(x, z, 14000.0f * mpv, 0xC0B8));
        f.cliff *= 1.0f - f.cay, f.dunes = std::max(f.dunes, 0.75f * f.cay);
    }
    return f;
}

// Fjord coasts (D-G38). The valley network of the upland relief reaches the sea there: near the coast its floors were
// scoured far below sea level and drowned; inland the bottom rises, passes sea level at the head of the fjord and goes on
// as the old valley.
float WorldGenerator::drownValleys(const Raw& r, float h) const {
    const CoastParams& p = coast_;
    const float mpv = 1.0f / voxelSize_;
    const float reach = p.fjordInland * (0.6f + 0.55f * vnoise(r.x, r.z, 21000.0f * mpv, 0xF10D)); // km, one valley longer than the next
    float along = smoothstep(0.1f, 0.45f, r.fjord) * smoothstep(-reach, -0.35f * reach, r.coast);
    if (along <= 0.0f) return h;
    // Stretches the ice did not scour stay dry: necks of land that turn the network into arms with an end.
    along *= smoothstep(-0.42f, -0.12f, vnoiseTurned(r.x, r.z, 6500.0f * mpv, 0xF115) + 0.4f * smoothstep(-3.0f, 0.0f, r.coast));
    if (along <= 0.0f) return h;
    if (std::abs(r.massif) > 0.75f * relief_.noiseRange) return h;
    // Coves, ledges and buttresses along the shore instead of a smooth canal.
    const float u = std::max(std::abs(r.massif) / relief_.noiseRange + 0.034f * vnoiseTurned(r.x, r.z, 640.0f * mpv, 0xF11B) +
                             0.017f * vnoiseTurned(r.x, r.z, 210.0f * mpv, 0xF11C) + 0.007f * vnoiseTurned(r.x, r.z, 60.0f * mpv, 0xF11D), 0.0f);
    const float w = 0.1f + 0.055f * vnoiseTurned(r.x, r.z, 4500.0f * mpv, 0xF10E) + 0.015f * vnoiseTurned(r.x, r.z, 900.0f * mpv, 0xF114); // wide pools and narrows
    const float rim = w * (4.3f + 2.4f * vnoiseTurned(r.x, r.z, 2600.0f * mpv, 0xF11A)); // steep here, a gentle flank there
    if (u >= rim) return h;
    const float across = 1.0f - smoothstep(w * 0.55f, rim, u);
    const float depth = glm::mix(p.fjordDepth.x, p.fjordDepth.y, std::clamp(0.5f + 0.6f * vnoise(r.x, r.z, 7000.0f * mpv, 0xF10F), 0.0f, 1.0f)) * along;
    return std::min(h, glm::mix(h, seaLevel_ - depth * mpv, across * along));
}

float WorldGenerator::coastHeight(double x, double z, float h, const Raw& r) const {
    const float mpv = 1.0f / voxelSize_;
    // Calmer hills near the shore: on gently sloping ground they would fray the coast into thousands of specks. Cliff
    // coasts run smoothest, skerry coasts stay ragged.
    if (r.coast > -4.0f && r.coast < 6.0f) {
        const float land = smoothstep(-30.0f / voxelSize_, 20.0f / voxelSize_, r.planet);
        const float calm = std::clamp(0.62f + r.rock.seaCliff * 0.006f - 0.6f * r.rock.skerries, 0.0f, 0.88f);
        const float at = std::abs(h - seaLevel_) * voxelSize_;
        h -= calm * smoothstep(-4.0f, -2.0f, r.coast) * (1.0f - smoothstep(22.0f, 60.0f, at)) * r.hills * hillAmp_ * (0.35f + 0.65f * land) * r.rock.hills;
    }
    // Bays, points and spits: the smooth shoreline of the map swings by some hundred meters, on island coasts by a
    // kilometer and more (D-G38). Where the ground is steep the same swell moves the shore only a little.
    if (r.coast > -5.0f && r.coast < 5.0f) {
        const float ground = r.planet * voxelSize_;
        const float a = (2.5f + 9.0f * r.isles) * (1.0f - smoothstep(18.0f, 75.0f, std::abs(ground))) * (1.0f - 0.6f * r.rock.flats) * (1.0f - r.fjord);
        if (a > 0.05f)
            h += a * mpv * (vnoiseTurned(x, z, 3100.0f * mpv, 0xC0D1) + 0.5f * vnoiseTurned(x, z, 1150.0f * mpv, 0xC0D2) + 0.2f * vnoiseTurned(x, z, 330.0f * mpv, 0xC0D3));
    }
    float u = (h - seaLevel_) * voxelSize_; // m above the sea before the reshaping
    float islet = -1e9f;
    if (u < 0.0f && r.isles > 0.05f) {
        // Islets (D-G38): swarms of small islands between the large ones of the map, from bare rocks to some hundred
        // meters across. Their shores are shaped below like any other: cliffs, beaches, or both.
        const float s = coast_.isletScale * mpv;
        const float n = vnoiseTurned(x, z, s, 0xC0C1) + 0.45f * vnoiseTurned(x, z, s * 0.41f, 0xC0C2) + 0.2f * vnoiseTurned(x, z, s * 0.15f, 0xC0C3) + 0.06f * vnoiseTurned(x, z, s * 0.05f, 0xC0C4);
        const float swarm = r.isles * smoothstep(-0.5f, 0.35f, vnoise(x, z, 5200.0f * mpv, 0xC0C5));
        islet = (n - shareThreshold(coast_.isletShare) - 1.1f * (1.0f - swarm)) * coast_.isletHeight; // m above the sea
        if (islet > 0.0f) u = islet;
    }
    if (u < 0.0f) {
        const float t = -u, D = std::max(r.coast, 0.0f);
        const float w = glm::mix(coast_.width.x, coast_.width.y, 0.5f + 0.5f * vnoise(x, z, 140000.0f * mpv, 0xC0A4));
        // Shelf profile over the distance: fast to a few meters, then gently to the edge, then the continental slope.
        const float d = D / w;
        const float fj = r.fjord * (1.0f - smoothstep(2.0f, 8.0f, D)); // fjords are deep right at the shore
        float c = 2.0f + (coast_.nearDepth - 2.0f) * std::min(d / coast_.nearKm, 1.0f);
        c += (coast_.edgeDepth - coast_.nearDepth) * std::clamp((d - coast_.nearKm) / (coast_.edgeKm - coast_.nearKm), 0.0f, 1.0f);
        c += coast_.slopePerKm * w * std::max(d - coast_.edgeKm, 0.0f);
        // Banks and hollows: the local hills, much flatter than on land.
        c *= 1.0f - 0.38f * std::clamp(r.hills * 1.4f, -1.0f, 1.0f) * (1.0f - smoothstep(60.0f, 250.0f, c));
        if (r.rock.flats > 0.0f && D < 4.0f) { // tidal flats: knee-deep water, sand banks just above it, winding creeks
            const float n = vnoise(x, z, 420.0f * mpv, 0xC0A5) + 0.4f * vnoise(x, z, 110.0f * mpv, 0xC0A6);
            const float creek = 1.0f - smoothstep(0.03f, 0.11f, std::abs(vnoise(x, z, 650.0f * mpv, 0xC0A7) + 0.3f * vnoise(x, z, 160.0f * mpv, 0xC0A8)));
            const float flat = std::max(0.45f - 1.1f * n, -0.5f) + 2.2f * creek;
            const float a = r.rock.flats * (1.0f - smoothstep(1.2f, 2.8f, D / w)) * smoothstep(0.3f, 1.2f, t);
            c = glm::mix(c, flat, a);
        }
        c = glm::mix(c, std::max(c, 0.95f * t), fj);
        // Tectonic depth, but never steeper than a beach near the shore.
        const float deep = t * glm::mix(1.2f, oceanDepthScale_, smoothstep(8.0f, 45.0f, D));
        const float k = 0.25f * std::max(std::min(deep, c), 0.0f) + 0.01f; // smooth minimum
        const float e = std::clamp(0.5f + 0.5f * (c - deep) / k, 0.0f, 1.0f);
        float depth = glm::mix(c, deep, e) - k * e * (1.0f - e);
        if (r.rock.skerries > 0.0f && D < 9.0f) { // skerries: ice-worn domes, in swarms, most of them drowned
            const float n = vnoise(x, z, 170.0f * mpv, 0xC0A9) + 0.45f * vnoise(x, z, 65.0f * mpv, 0xC0AA) + 0.04f * vnoise(x, z, 18.0f * mpv, 0xC0AB);
            const float swarm = smoothstep(-0.35f, 0.25f, vnoise(x, z, 2600.0f * mpv, 0xC0AC)) * (1.0f - smoothstep(4.0f, 9.0f, D)) *
                                (1.0f - r.fjord * smoothstep(1.0f, -1.5f, r.coast)); // the inner fjords are open water
            const float top = (n - 0.46f) * 24.0f * r.rock.skerries * swarm - (6.0f + 1.5f * depth) * (1.0f - r.rock.skerries * swarm); // m above the sea
            depth = std::min(depth, std::max(-top, depth * 0.35f - std::max(top, 0.0f) * 2.0f));
        }
        // Submerged foot and banks of the islets; towards the rim of the archipelago the bed returns to its own depth.
        if (islet > -400.0f) depth = std::min(depth, std::max(-1.6f * islet, depth * 0.1f) + depth * (1.0f - smoothstep(0.15f, 0.75f, r.isles)));
        if (r.rock.seaCliff > 0.0f && t > 0.5f && t < 6.0f && D < 2.0f) { // stacks, cut off from the cliff by the surf
            const CoastForm f = coastForm(x, z, r);
            if (f.cliff > 6.0f) {
                const double s = coast_.stackCell * mpv;
                const i64 gx = static_cast<i64>(std::floor(x / s)), gz = static_cast<i64>(std::floor(z / s));
                for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
                    for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
                        const u64 key = hashCombine(hash2(cx, cz, 0x57AC5), static_cast<u64>(seed_));
                        if (hashToFloat(key) > coast_.stackChance) continue;
                        const dvec2 at((cx + 0.2 + 0.6 * hashToFloat(hashCombine(key, 1))) * s, (cz + 0.2 + 0.6 * hashToFloat(hashCombine(key, 2))) * s);
                        const float rad = glm::mix(4.0f, 12.0f, hashToFloat(hashCombine(key, 3))) * mpv;
                        const float q = static_cast<float>(glm::length(dvec2(x, z) - at)) / (rad * (1.0f + 0.22f * vnoise(x, z, rad * 0.9f, key) + 0.07f * vnoise(x, z, rad * 0.25f, key + 1)));
                        if (q >= 1.0f) continue;
                        const float top = f.cliff * glm::mix(0.3f, 0.95f, hashToFloat(hashCombine(key, 4)));
                        depth = std::min(depth, glm::mix(-top * (1.0f - 0.12f * q * q), depth, smoothstep(0.78f, 1.0f, q)));
                    }
            }
        }
        return seaLevel_ - depth * mpv;
    }
    const bool walls = r.fjord > 0.2f && u < 1300.0f && r.coast > -1.35f * coast_.fjordInland;
    if (!walls && islet <= 0.0f && (u > 2.0f * coast_.cliffMax + 60.0f || r.coast < -8.0f || (r.rock.seaCliff <= 0.0f && r.rock.dunes <= 0.0f))) return h;
    const CoastForm f = coastForm(x, z, r);
    const float near = smoothstep(-3.0f - 0.02f * f.cliff, -1.6f - 0.008f * f.cliff, r.coast); // no cliffs around low ground far inland
    float v = u;
    if (islet > 0.0f && f.cay > 0.0f) v = glm::mix(u, std::min(u, 1.5f + 0.13f * u), f.cay); // cays: a few meters of sand
    if (walls) {
        // Fjord walls: the land gains up to hundreds of meters over the first steps above the water; the gain is used up
        // by the high ground behind. Sheer faces take turns with slopes that carry forest; buttresses and gullies stand
        // out of the face, terraces interrupt it, and here and there a strip of shore lies at its foot.
        const float s1 = vnoiseTurned(x, z, 1900.0f * mpv, 0xF111) + 0.4f * vnoiseTurned(x, z, 600.0f * mpv, 0xF116);
        const float wall = smoothstep(0.2f, 0.7f, r.fjord) * smoothstep(-1.35f * coast_.fjordInland, -0.6f * coast_.fjordInland, r.coast) * glm::mix(coast_.fjordWall.x, coast_.fjordWall.y, smoothstep(-0.5f, 0.8f, s1));
        float part = 1.0f;
        if (u < 290.0f) { // above, the wall is climbed
            const float rib = 26.0f * vnoiseTurned(x, z, 360.0f * mpv, 0xF112) + 13.0f * vnoiseTurned(x, z, 120.0f * mpv, 0xF113) + 5.0f * vnoiseTurned(x, z, 34.0f * mpv, 0xF117);
            const float strip = 20.0f * smoothstep(0.0f, 0.55f, vnoiseTurned(x, z, 850.0f * mpv, 0xF118));
            const float at = u - strip + rib * smoothstep(1.0f, 30.0f, u);
            const float mid = 78.0f + 30.0f * vnoiseTurned(x, z, 1300.0f * mpv, 0xF119);
            part = 0.45f * smoothstep(1.5f, 34.0f, at) + 0.33f * smoothstep(mid, mid + 34.0f, at) + 0.22f * smoothstep(mid + 70.0f, mid + 130.0f, at);
        }
        v += wall * part * (1.0f - smoothstep(300.0f, 1250.0f, u));
    }
    if (f.dunes > 0.0f && u < 16.0f) {
        // Flat shore: a broad beach, then ridges of blown sand roughly along the shore, then the old land.
        v = glm::mix(v, glm::mix(0.3f * u, u, smoothstep(4.0f, 15.0f, u)), f.dunes * near * (1.0f - (islet > 0.0f ? f.cay : 0.0f)));
        const float band = smoothstep(2.6f, 4.6f, u) * (1.0f - smoothstep(9.0f, 15.0f, u));
        const float ridge = 1.0f - std::abs(vnoise(x, z, 62.0f * mpv, 0xC0AD));
        const float size = glm::mix(coast_.duneHeight.x, coast_.duneHeight.y, 0.5f + 0.5f * vnoise(x, z, 1500.0f * mpv, 0xC0AE));
        v += (1.0f - r.fjord) * (1.0f - 0.7f * f.cay) * size * band * ridge * ridge * (0.75f + 0.35f * vnoise(x, z, 17.0f * mpv, 0xC0AF)) * f.dunes * near;
    }
    if (u < 9.0f) // marshes behind tidal flats (D-G47): the tide levels the ground just above its high water
        if (const float marsh = marshCoast(x, z, r) * near; marsh > 0.0f) {
            v = glm::mix(v, 0.3f + 0.16f * u + 0.2f * vnoise(x, z, 60.0f * mpv, 0xC0BC), marsh * (1.0f - smoothstep(3.5f, 9.0f, u)));
            const float creek = std::abs(vnoiseTurned(x, z, 310.0f * mpv, 0xC0BD) + 0.45f * vnoiseTurned(x, z, 105.0f * mpv, 0xC0BE));
            v -= marsh * 1.5f * (1.0f - smoothstep(0.012f, 0.075f, creek)) * (1.0f - smoothstep(2.0f, 5.0f, u));
        }
    if (f.cliff > 1.0f && r.fjord < 0.5f) {
        // Cliff: the ground gains the cliff height within a few steps; inland the old land catches up with it.
        const float foot = 1.0f + 0.5f * vnoise(x, z, 34.0f * mpv, 0xC0B0) + 0.25f * vnoise(x, z, 8.0f * mpv, 0xC0B1);
        const float back = 1.0f - smoothstep(0.35f * f.cliff + 8.0f, 1.9f * f.cliff + 60.0f, u);
        // Some tall cliffs stand in two tiers, with a wooded undercliff or a ledge between them (D-G38).
        const float tier = smoothstep(35.0f, 60.0f, f.cliff) * smoothstep(0.1f, 0.35f, vnoise(x, z, 1500.0f * mpv, 0xC0B9)) * (0.4f + 0.2f * vnoise(x, z, 300.0f * mpv, 0xC0BA));
        const float top = foot + 2.4f + 1.2f * vnoise(x, z, 60.0f * mpv, 0xC0BB);
        v += f.cliff * (1.0f - 2.0f * r.fjord) * near * back * ((1.0f - tier) * smoothstep(foot, foot + 0.9f, u) + tier * smoothstep(top, top + 0.9f, u));
    }
    return seaLevel_ + v * mpv;
}

} // namespace vox
