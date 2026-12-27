// Volcanic land (D-G49): where the basalt is young, nothing has grown over it yet. Settings: worldgen.json "volcanic".
//   great volcanoes  a few dozen on the whole planet, 900 to 2500 m high, visible from far away; part of the base terrain
//   young land       a share of every volcanic province, 0..1 (`volcanicYouth`): the rest is old and green (D-G33)
//   lava flows       two generations of flows with steep fronts on top of the ground after the hydrology: blocky lava with
//                    pressure ridges, smooth lava with swells, pits and cracks; islands of old land stay between them
//   ash and cinder   black sand between the flows, bare red and black slag on the young cones
// The climate decides what grows on the lava (planet.biomes.zones: moss, heath, ferns).
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

using glm::smoothstep;

namespace vox {

void WorldGenerator::loadVolcanic(const nlohmann::json& def, const std::function<int(const std::string&)>& biomeIndex) {
    VolcanicParams& p = volcanic_;
    if (!planet_ || !rockMap_ || !def.value("enabled", true)) return;
    const auto biome = [&](const char* key) { return biomeIndex(def.at("biomes").at(key).get<std::string>()); };
    p.fresh = biome("fresh"), p.old = biome("old"), p.ash = biome("ash"), p.cinder = biome("cinder"), p.smooth = biome("smooth");
    const auto v2 = [&](const char* key, vec2 d) { return def.contains(key) ? vec2(def[key][0].get<float>(), def[key][1].get<float>()) : d; };
    p.share = def.value("share", p.share), p.provinceKm = def.value("provinceKm", p.provinceKm);
    p.thickness = v2("thickness", p.thickness);
    if (def.contains("great")) {
        const auto& g = def["great"];
        const double cell = g.value("cellKm", 60.0) * 1000.0, size = planet_->width() * planet_->cellMeters();
        const vec2 radius(g.at("radiusKm")[0].get<float>(), g.at("radiusKm")[1].get<float>()), slope(g.at("slope")[0].get<float>(), g.at("slope")[1].get<float>());
        const float chance = g.value("chance", 0.5f), active = g.value("active", 0.5f);
        p.greatCells = std::max(1, static_cast<int>(size / cell)), p.greatSize = size;
        p.greatAt.assign(static_cast<size_t>(p.greatCells) * p.greatCells, -1);
        for (int j = 0; j < p.greatCells; ++j)
            for (int i = 0; i < p.greatCells; ++i) {
                Rng rng(hashCombine(hash3(i, 0x57A7, j, 0x60D), static_cast<u64>(seed_)));
                if (!rng.chance(chance)) continue;
                GreatVolcano v;
                v.center = dvec2(i + 0.25 + 0.5 * rng.uniform(), j + 0.25 + 0.5 * rng.uniform()) * (size / p.greatCells);
                v.radius = glm::mix(radius.x, radius.y, std::pow(rng.uniform(), 1.4f)) * 1000.0f;
                v.height = v.radius * rng.range(slope.x, slope.y);
                v.crater = v.radius * (rng.chance(0.3f) ? rng.range(0.15f, 0.24f) : rng.range(0.05f, 0.09f)); // caldera or summit crater
                v.active = rng.chance(active);
                v.seed = rng.next();
                const LandMix rock = rockMap_->at(v.center.x, v.center.y);
                if (rocks_[rock.type[0]].volcanoes <= 0.0f || rock.w[0] < 0.6f) continue;
                const float ground = planet_->elevationAt(v.center.x, v.center.y);
                if (ground < 40.0f || ground > 1800.0f || (greatRivers_ && !greatRivers_->farFrom(v.center, v.radius * 1.15))) continue;
                p.greatAt[i + static_cast<size_t>(j) * p.greatCells] = static_cast<int>(p.great.size());
                p.great.push_back(v);
            }
    }
    p.enabled = true;
}

// The great volcano whose foot reaches here; q = distance from its axis, 1 at the foot. Nothing but tables: no locks.
const WorldGenerator::GreatVolcano* WorldGenerator::greatVolcano(double x, double z, float& q, vec2& dir) const {
    const VolcanicParams& p = volcanic_;
    if (p.great.empty()) return nullptr;
    const dvec2 at = planetPosition(x, z);
    const double cell = p.greatSize / p.greatCells;
    const int ci = static_cast<int>(std::floor(at.x / cell - 0.5)), cj = static_cast<int>(std::floor(at.y / cell - 0.5));
    const GreatVolcano* best = nullptr;
    q = 1.0f;
    for (int j = cj; j <= cj + 1; ++j)
        for (int i = ci; i <= ci + 1; ++i) {
            const int N = p.greatCells;
            const int k = p.greatAt[((i % N) + N) % N + static_cast<size_t>(((j % N) + N) % N) * N];
            if (k < 0) continue;
            const GreatVolcano& v = p.great[k];
            dvec2 d = at - v.center;
            d -= glm::floor(d / p.greatSize + 0.5) * p.greatSize;
            const double far = glm::length(d);
            if (far > v.radius * 1.25) continue;
            const vec2 to = far > 1.0 ? vec2(d / far) : vec2(1, 0);
            // Not quite round: long, uneven spurs.
            const float round = 1.0f + 0.12f * vnoise(to.x * 5.0, to.y * 5.0, 3.0f, v.seed) + 0.05f * vnoise(to.x * 5.0, to.y * 5.0, 0.8f, v.seed + 1);
            const float t = static_cast<float>(far) / (v.radius * round);
            if (t < q) q = t, best = &v, dir = to;
        }
    return best;
}

// The ground `h` (voxels) with the volcano on it. Its own lava has buried the hills of the land underneath.
float WorldGenerator::greatVolcanoHeight(double x, double z, float h, float plain) const {
    float q;
    vec2 dir;
    const GreatVolcano* v = greatVolcano(x, z, q, dir);
    if (!v) return h;
    h = glm::mix(h, plain + 0.12f * (h - plain), smoothstep(1.0f, 0.62f, q));
    const float s = 1.0f - q;
    const auto cone = [&](float t) { return v->height * (0.86f * std::pow(1.0f - t, 1.9f) + 0.14f * (1.0f - t) * (1.0f - t) * (1.0f + 2.0f * t)); };
    float up = cone(q);
    // Ravines run down the flanks and join on their way, deepest halfway up.
    const float mid = smoothstep(0.05f, 0.25f, q) * smoothstep(0.0f, 0.4f, s);
    if (mid > 0.0f) up -= mid * rainGullies(planetPosition(x, z), dir * ((cone(q) - cone(std::min(q + 0.01f, 1.0f))) / (-0.01f * v->radius)), v->radius * 0.13f, 4, v->active ? 0.3f : 0.52f, v->seed + 2);
    const float rim = v->crater / v->radius;
    if (q < rim * 1.25f) { // the summit has fallen in: ring wall, flat floor, sometimes a young cone in it
        const float t = q / rim * (1.0f + 0.06f * vnoise(x, z, v->crater * 0.7f / voxelSize_, v->seed + 4));
        const float wall = cone(rim) * (1.0f + 0.03f * vnoise(x, z, v->crater * 0.9f / voxelSize_, v->seed + 5));
        const float depth = std::min(0.42f * v->crater, 0.3f * v->height);
        const float inside = glm::mix(wall - depth, wall, smoothstep(0.55f, 1.0f, t));
        up = std::min(up, inside);
        if (rim > 0.14f && v->active) up = std::max(up, wall - depth + 0.3f * v->crater * (1.0f - glm::length(vec2(dir * (q / rim)) - vec2(0.2f, 0.1f)) / 0.3f)); // a cone on the floor
    }
    return h + up / voxelSize_;
}

// How young the volcanic land is, 0 = old and overgrown .. 1 = nothing but lava and ash.
float WorldGenerator::volcanicYouth(const Raw& r, double x, double z) const {
    const VolcanicParams& p = volcanic_;
    if (!p.enabled || r.rock.volcanoes <= 0.05f) return 0.0f;
    const dvec2 at = planetPosition(x, z);
    const float mpv = 1.0f / voxelSize_;
    const float age = vnoise(at.x, at.y, p.provinceKm * 1000.0f, 0x701B) + 0.25f * vnoise(at.x, at.y, p.provinceKm * 260.0f, 0x701C);
    const float n = 0.75f * age + 0.45f * vnoiseTurned(x, z, 7000.0f * mpv, 0x7020) + 0.2f * vnoiseTurned(x, z, 1900.0f * mpv, 0x7021);
    float y = smoothstep(p.threshold(), p.threshold() + 0.45f, n);
    float q;
    vec2 dir;
    if (const GreatVolcano* v = greatVolcano(x, z, q, dir); v && v->active) y = std::max(y, smoothstep(1.0f, 0.55f, q));
    else if (v) y *= smoothstep(0.7f, 1.0f, q); // asleep for a long time: woods up to the tree line
    return y * smoothstep(0.35f, 0.75f, r.rock.volcanoes / 0.8f + 0.22f * vnoiseTurned(x, z, 700.0f * mpv, 0x7022) + 0.1f * vnoiseTurned(x, z, 190.0f * mpv, 0x7023));
}

WorldGenerator::Lava WorldGenerator::lavaAt(const Raw& r, double x, double z) const {
    Lava out;
    out.youth = volcanicYouth(r, x, z);
    if (out.youth <= 0.02f) return out;
    const VolcanicParams& p = volcanic_;
    const float mpv = 1.0f / voxelSize_;
    const auto n = [&](float scale, u64 seed) { return vnoiseTurned(x, z, scale * mpv, seed); };
    float q = 2.0f;
    vec2 dir(1, 0);
    const GreatVolcano* v = greatVolcano(x, z, q, dir);
    for (int k = 0; k < 2; ++k) { // the older flow first, the younger one on top of it
        const u64 s = 0x7100 + 16ull * k;
        const float fray = 0.2f * n(120.0f, s + 2) + 0.09f * n(37.0f, s + 3) + 0.04f * n(11.0f, s + 4);
        float field = n(k ? 1300.0f : 1700.0f, s) + 0.5f * n(410.0f, s + 1) + fray;
        float limit = glm::mix(1.15f, k ? 0.28f : -0.28f, out.youth);
        if (v && q < 0.95f) { // on a great volcano the flows run straight down
            const float R = v->radius * mpv;
            const float down = vnoise(dir.x * R, dir.y * R, 700.0f * mpv, v->seed + 8 + k) + 0.4f * vnoise(dir.x * R, dir.y * R, 230.0f * mpv, v->seed + 10 + k) + fray;
            const float t = smoothstep(0.95f, 0.8f, q);
            field = glm::mix(field, down, t), limit = glm::mix(limit, glm::mix(k ? 0.1f : -0.25f, 0.75f, q), t);
        }
        const float e = field - limit;
        if (e <= 0.0f) continue;
        const float thick = glm::mix(p.thickness.x, p.thickness.y, std::clamp(0.5f + 0.7f * n(900.0f, s + 5), 0.0f, 1.0f));
        const float body = smoothstep(0.0f, 0.035f, e) * (0.75f + 0.25f * smoothstep(0.0f, 0.3f, e));
        const bool rough = n(620.0f, s + 6) + 0.3f * n(170.0f, s + 7) + 1.2f * fray > -0.12f;
        float top = out.height + thick * body;
        if (rough) { // blocks and clinker, ridges where the crust was pushed together
            const float ridge = std::sin(52.0f * field + 2.0f * n(60.0f, s + 8));
            top += body * (0.8f * ridge * smoothstep(-0.3f, 0.3f, n(230.0f, s + 9)) + 0.75f * std::abs(n(3.1f, s + 10)) + 0.3f * n(1.2f, s + 11));
        } else { // smooth lava: swells with a crack along the back, pits where the crust fell in, plates
            const float swell = n(34.0f, s + 8) + 0.35f * n(14.0f, s + 9);
            top += body * (2.3f * std::max(swell - 0.25f, 0.0f) + 0.12f * n(2.4f, s + 10));
            if (const float pit = n(71.0f, s + 12) + 0.3f * n(22.0f, s + 13); pit < -0.62f) top -= body * std::min(0.7f * thick, 3.5f) * smoothstep(-0.62f, -0.68f, pit);
            const float crack = polygonBorder(x, z, 5.5f * mpv, s + 14) * voxelSize_;
            if (crack < 0.22f) top -= body * glm::mix(0.25f, 0.9f, std::clamp(swell, 0.0f, 1.0f)) * (1.0f - crack / 0.22f);
        }
        out.height = std::max(out.height, top);
        out.kind = !k ? 1 : rough ? 2 : 3;
        out.edge = e;
    }
    return out;
}

// Biome of young volcanic land, -1 elsewhere. A function of the column alone, so the far field shows it too.
int WorldGenerator::volcanicBiome(const Raw& r, double x, double z) const {
    const Lava l = lavaAt(r, x, z);
    if (l.youth <= 0.02f) return -1;
    if (l.kind == 2) return volcanic_.fresh;
    if (l.kind == 3) return volcanic_.smooth;
    float q;
    vec2 dir;
    const GreatVolcano* v = greatVolcano(x, z, q, dir);
    if (l.kind == 0 && ((v && v->active && q < 0.34f + 0.12f * vnoiseTurned(x, z, 260.0f / voxelSize_, 0x7131)) || (l.youth > 0.25f && onYoungCone(x, z)))) return volcanic_.cinder;
    if (l.kind == 1) return volcanic_.old;
    const float mpv = 1.0f / voxelSize_;
    const float sand = vnoiseTurned(x, z, 520.0f * mpv, 0x7130) + 0.3f * vnoiseTurned(x, z, 130.0f * mpv, 0x7132) + 0.1f * vnoiseTurned(x, z, 24.0f * mpv, 0x7133);
    return sand < 2.1f * l.youth - 1.25f ? volcanic_.ash : -1;
}

float WorldGenerator::lavaForm(const Raw& r, double x, double z, float h, float waterDist) const {
    if (!volcanic_.enabled || r.rock.volcanoes <= 0.05f) return 0.0f;
    const float dry = smoothstep(6.0f, 26.0f, waterDist * voxelSize_) * smoothstep(seaLevel_ + 1.0f / voxelSize_, seaLevel_ + 6.0f / voxelSize_, h);
    if (dry <= 0.0f) return 0.0f;
    const Lava l = lavaAt(r, x, z);
    return l.kind ? std::max(l.height, 0.0f) * dry / voxelSize_ : 0.0f;
}

} // namespace vox
