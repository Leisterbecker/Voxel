// Coasts (D-G34), worldgen.json "coast": the strip where the land meets the sea. Only with the planet map.
//
// The planet map places the shoreline (its smooth elevation plus the local hills crosses sea level there); this step
// keeps that line and reshapes both sides of it:
//   * sea floor: a real shelf. The depth follows the distance to the coast (PlanetMap::coastDistanceKm): a few tens of
//     meters over the first kilometers, ~150 m at the shelf edge, then the continental slope down to the tectonic depth.
//   * the shore by rock (worldgen.json geology.types[].coast): cliffs with bays between the headlands and stacks in
//     front of them (chalk, limestone, basalt ...), or wide beaches with dunes (moraine, outwash), tidal flats with
//     creeks and sand banks, and skerries, low rounded islands, off granite and gneiss.
// Heights near the shoreline serve as a measure of the distance to it: a column 2 m above the sea is close to it.
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

using glm::smoothstep;

namespace vox {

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
    p.duneHeight = def.contains("duneHeight") ? vec2(def["duneHeight"][0].get<float>(), def["duneHeight"][1].get<float>()) : p.duneHeight;
}

// How much cliff (m) and how much dune coast there is around a position: headlands and bays alternate.
WorldGenerator::CoastForm WorldGenerator::coastForm(double x, double z, const RockRelief& rock) const {
    const float mpv = 1.0f / voxelSize_;
    CoastForm f;
    const float n = vnoise(x, z, coast_.headlandScale * mpv, 0xC0A1) + 0.35f * vnoise(x, z, coast_.headlandScale * 0.3f * mpv, 0xC0A2);
    if (rock.seaCliff > 0.0f) {
        const float head = smoothstep(-0.4f, 0.05f, n);
        f.cliff = rock.seaCliff * head * (0.72f + 0.38f * vnoise(x, z, 900.0f * mpv, 0xC0A3));
        f.dunes = rock.dunes * (1.0f - head);
    } else f.dunes = rock.dunes;
    f.dunes *= smoothstep(-0.75f, -0.35f, n);
    return f;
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
    const float u = (h - seaLevel_) * voxelSize_; // m above the sea before the reshaping
    if (u < 0.0f) {
        const float t = -u, D = std::max(r.coast, 0.0f);
        const float w = glm::mix(coast_.width.x, coast_.width.y, 0.5f + 0.5f * vnoise(x, z, 140000.0f * mpv, 0xC0A4));
        // Shelf profile over the distance: fast to a few meters, then gently to the edge, then the continental slope.
        const float d = D / w;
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
        // Tectonic depth, but never steeper than a beach near the shore.
        const float deep = t * glm::mix(1.2f, oceanDepthScale_, smoothstep(8.0f, 45.0f, D));
        const float k = 0.25f * std::max(std::min(deep, c), 0.0f) + 0.01f; // smooth minimum
        const float e = std::clamp(0.5f + 0.5f * (c - deep) / k, 0.0f, 1.0f);
        float depth = glm::mix(c, deep, e) - k * e * (1.0f - e);
        if (r.rock.skerries > 0.0f && D < 9.0f) { // skerries: ice-worn domes, in swarms, most of them drowned
            const float n = vnoise(x, z, 170.0f * mpv, 0xC0A9) + 0.45f * vnoise(x, z, 65.0f * mpv, 0xC0AA) + 0.04f * vnoise(x, z, 18.0f * mpv, 0xC0AB);
            const float swarm = smoothstep(-0.35f, 0.25f, vnoise(x, z, 2600.0f * mpv, 0xC0AC)) * (1.0f - smoothstep(4.0f, 9.0f, D));
            const float top = (n - 0.46f) * 24.0f * r.rock.skerries * swarm - 6.0f * (1.0f - r.rock.skerries * swarm); // m above the sea
            depth = std::min(depth, std::max(-top, depth * 0.35f - std::max(top, 0.0f) * 2.0f));
        }
        if (r.rock.seaCliff > 0.0f && t > 0.5f && t < 6.0f && D < 2.0f) { // stacks, cut off from the cliff by the surf
            const CoastForm f = coastForm(x, z, r.rock);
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
    if (u > 130.0f || r.coast < -3.0f || (r.rock.seaCliff <= 0.0f && r.rock.dunes <= 0.0f)) return h;
    const float near = smoothstep(-3.0f, -1.6f, r.coast); // no cliffs around low ground far inland
    const CoastForm f = coastForm(x, z, r.rock);
    float v = u;
    if (f.dunes > 0.0f && u < 16.0f) {
        // Flat shore: a broad beach, then ridges of blown sand roughly along the shore, then the old land.
        v = glm::mix(u, glm::mix(0.3f * u, u, smoothstep(4.0f, 15.0f, u)), f.dunes * near);
        const float band = smoothstep(2.6f, 4.6f, u) * (1.0f - smoothstep(9.0f, 15.0f, u));
        const float ridge = 1.0f - std::abs(vnoise(x, z, 62.0f * mpv, 0xC0AD));
        const float size = glm::mix(coast_.duneHeight.x, coast_.duneHeight.y, 0.5f + 0.5f * vnoise(x, z, 1500.0f * mpv, 0xC0AE));
        v += size * band * ridge * ridge * (0.75f + 0.35f * vnoise(x, z, 17.0f * mpv, 0xC0AF)) * f.dunes * near;
    }
    if (f.cliff > 1.0f) {
        // Cliff: the ground gains the cliff height within a few steps; inland the old land catches up with it.
        const float foot = 1.0f + 0.5f * vnoise(x, z, 34.0f * mpv, 0xC0B0) + 0.25f * vnoise(x, z, 8.0f * mpv, 0xC0B1);
        const float back = 1.0f - smoothstep(0.35f * f.cliff + 8.0f, f.cliff + 60.0f, u);
        v += f.cliff * near * back * smoothstep(foot, foot + 0.9f, u);
    }
    return seaLevel_ + v * mpv;
}

} // namespace vox
