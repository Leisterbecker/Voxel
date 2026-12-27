// Inselbergs (D-G54), worldgen.json "inselbergs": hills of bare rock that stand alone in wide plains, where a warm climate
// has rotted the land around them away. Which rock has them, and how many, stands in "geology" -> types[].forms
// ("inselbergs" = granite and gneiss, "monoliths" = sandstone); everything is a pure function of the position.
//   domes      steep, smooth, round on top, one to four of them grown together; sheets of rock have split off their flanks,
//              rain has drawn dark streaks down the walls, trees root in the clefts
//   monoliths  long tables of sandstone with ribbed walls and rounded shoulders
//   koppies    piles of rounded blocks
//   whalebacks low backs of rock that hardly rise above the grass
// Part of the base terrain like the volcanoes (D-G33): rivers run around them, the far view shows them.
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace vox {

using glm::smoothstep;

void WorldGenerator::loadInselbergs(const nlohmann::json& def, const std::function<int(const std::string&)>& biomeIndex) {
    InselbergParams& p = inselbergs_;
    if (!planet_ || !rockMap_ || !def.value("enabled", true)) return;
    const auto v2 = [&](const char* key, vec2 d) { return def.contains(key) ? vec2(def[key][0].get<float>(), def[key][1].get<float>()) : d; };
    p.mean = v2("mean", p.mean), p.top = v2("elevation", p.top);
    p.fieldScale = def.value("fieldKm", 26.0f) * 1000.0f, p.fieldShare = def.value("fieldShare", p.fieldShare);
    p.cell = def.value("cellSize", p.cell), p.radius = v2("radius", p.radius), p.steep = v2("steepness", p.steep), p.maxHeight = def.value("maxHeight", p.maxHeight);
    p.smallCell = def.value("smallCell", p.smallCell), p.smallRadius = v2("smallRadius", p.smallRadius), p.smallShare = def.value("smallShare", p.smallShare);
    p.dome = biomeIndex(def.at("biomes").at("dome").get<std::string>());
    p.foot = biomeIndex(def["biomes"].at("foot").get<std::string>());
    p.enabled = true;
}

// 0..1: how much this is a land of inselbergs. Rock, climate and height decide, a wide noise makes fields of them.
float WorldGenerator::inselbergLand(const Raw& r, double x, double z) const {
    const InselbergParams& p = inselbergs_;
    const float rock = std::max(r.rock.inselbergs, r.rock.monoliths);
    if (!p.enabled || rock <= 0.02f) return 0.0f;
    float w = smoothstep(p.mean.x, p.mean.y, r.tSea) * (1.0f - smoothstep(p.top.x, p.top.y, r.planet * voxelSize_));
    if (w <= 0.0f) return 0.0f;
    const float n = vnoise(x * voxelSize_, z * voxelSize_, p.fieldScale, 0x15B0) + 0.3f * vnoise(x * voxelSize_, z * voxelSize_, p.fieldScale * 0.3f, 0x15B1);
    const float t = shareThreshold(p.fieldShare);
    return w * smoothstep(0.1f, 0.6f, rock) * smoothstep(t - 0.12f, t + 0.3f, n);
}

namespace {
float unit(u64 k, int i) { return hashToFloat(hashCombine(k, static_cast<u64>(i))); }
} // namespace

// One body of the large raster: place, size and kind from the hash of its cell alone. Lengths in m.
bool WorldGenerator::inselbergBody(i64 cx, i64 cz, InselbergBody& b) const {
    const InselbergParams& p = inselbergs_;
    b.key = hashCombine(hash2(cx, cz, 0x15B2), static_cast<u64>(seed_));
    b.roll = unit(b.key, 0);
    if (b.roll > 0.8f) return false;
    b.center = dvec2((cx + 0.22 + 0.56 * unit(b.key, 1)) * p.cell, (cz + 0.22 + 0.56 * unit(b.key, 2)) * p.cell);
    b.radius = glm::mix(p.radius.x, p.radius.y, std::pow(unit(b.key, 3), 3.6f)); // mostly small, a few giants
    b.height = p.maxHeight * (1.0f - std::exp(-b.radius * glm::mix(p.steep.x, p.steep.y, std::pow(unit(b.key, 4), 1.5f)) / p.maxHeight));
    b.turn = 6.2832f * (0.5f * vnoise(b.center.x, b.center.y, 24000.0f, 0x15B3) + 0.12f * unit(b.key, 6)); // the joints of the region
    b.stretch = 1.0f + 0.9f * unit(b.key, 7) * unit(b.key, 8);
    return true;
}

WorldGenerator::Inselberg WorldGenerator::inselbergAt(const Raw& r, double x, double z) const {
    struct Last {
        const void* of = nullptr;
        double x = 0, z = 0;
        glm::vec4 land{0.0f}; // grids and single samples differ in the last bits: only the very same input counts
        Inselberg value;
    };
    thread_local Last last; // the ground, the biome and the face of a column ask one after the other
    const glm::vec4 land(r.tSea, r.planet, r.rock.inselbergs, r.rock.monoliths);
    if (last.of == this && last.x == x && last.z == z && last.land == land) return last.value;
    Inselberg out;
    out.land = inselbergLand(r, x, z);
    last = {this, x, z, land, out};
    if (out.land <= 0.01f) return out;
    const InselbergParams& p = inselbergs_;
    const dvec2 at(x * voxelSize_, z * voxelSize_); // m
    const auto n = [&](float scale, u64 seed) { return vnoiseTurned(at.x, at.y, scale, seed); };
    const auto offer = [&](float up, float q, float across, InselbergKind kind) {
        if (up > out.height) out.height = up, out.kind = kind, out.across = across;
        out.q = std::min(out.q, q);
    };
    const bool table = r.rock.monoliths > r.rock.inselbergs;
    // --- The large ones -------------------------------------------------------------------------------------------------
    const i64 gx = static_cast<i64>(std::floor(at.x / p.cell)), gz = static_cast<i64>(std::floor(at.y / p.cell));
    for (i64 cz = gz - 1; cz <= gz + 1; ++cz)
        for (i64 cx = gx - 1; cx <= gx + 1; ++cx) {
            InselbergBody b;
            if (!inselbergBody(cx, cz, b)) continue;
            const float reach = b.radius * (table ? 2.0f : 2.3f) + 60.0f;
            const vec2 d(at - b.center);
            if (glm::dot(d, d) > reach * reach) continue;
            const float grown = smoothstep(0.0f, 0.12f, (table ? 0.45f : 0.8f) * out.land - b.roll); // where the land ends they are smaller
            if (grown <= 0.0f) continue;
            const float ca = std::cos(b.turn), sa = std::sin(b.turn);
            const vec2 e(d.x * ca + d.y * sa, d.y * ca - d.x * sa); // along and across the joints
            if (table) {
                const float R = b.radius * 0.8f, H = std::min(0.9f * b.height, 0.62f * p.maxHeight) * grown;
                const float len = 1.25f * b.stretch, wid = 0.8f;
                const float round = std::sqrt(e.x * e.x / (len * len) + e.y * e.y / (wid * wid));
                float q = round / R + 0.13f * n(0.7f * R, b.key + 1) + 0.05f * n(0.22f * R, b.key + 2);
                const float around = std::atan2(e.y / wid, e.x / len) * R;
                // Ribs: beds that stand on end, softer ones washed out to gullies down the wall.
                const float rib = vnoise(around, 0.15f * round, 26.0f, b.key + 3) + 0.5f * vnoise(around, 0.2f * round, 9.0f, b.key + 4);
                const float edge = std::clamp((1.0f - q) * R, 0.0f, 1e6f); // m inside the foot
                const float w = (0.5f * H + 10.0f) * (1.0f + 0.55f * n(1.1f * R, b.key + 6)); // width of the wall, here steep, there a ramp
                const float s = std::clamp((edge - (3.0f + 0.02f * H) * std::max(rib, 0.0f)) / w, 0.0f, 1.0f);
                float up = H * (1.0f - std::pow(1.0f - s, 2.6f)) * (0.88f + 0.12f * std::sqrt(std::max(1.0f - q * q, 0.0f)) + 0.05f * n(0.6f * R, b.key + 7));
                up += (1.0f + 0.01f * H) * (1.0f + n(140.0f, b.key + 8)) * smoothstep(0.5f, 1.0f, s) * vnoise(e.x * 0.12f, e.y, 13.0f, b.key + 5); // furrows along the top
                offer(up * smoothstep(0.0f, 0.02f, s), q, around, InselbergKind::Monolith);
                continue;
            }
            const int lobes = 1 + static_cast<int>(3.99f * unit(b.key, 9) * unit(b.key, 10) + 0.5f);
            float best = 0.0f, bestQ = 9.0f, around = 0.0f;
            for (int i = 0; i < lobes; ++i) {
                const u64 k = hashCombine(b.key, 40 + i);
                const float R = b.radius * (i ? glm::mix(0.35f, 0.72f, unit(k, 1)) : 1.0f);
                const float H = grown * (i ? b.height * glm::mix(0.35f, 0.9f, unit(k, 2)) * std::min(1.0f, 1.3f * R / b.radius + 0.2f) : b.height);
                const float side = unit(k, 3) < 0.5f ? -1.0f : 1.0f;
                const vec2 c = i ? vec2(side * glm::mix(0.6f, 1.15f, unit(k, 4)), 0.9f * (unit(k, 5) - 0.5f)) * b.radius : vec2(0.0f);
                const vec2 o = e - c;
                const float a = i ? 1.0f + 0.5f * unit(k, 6) : b.stretch;
                // Not quite round, and steeper on one side than on the other.
                const float dist = std::sqrt(o.x * o.x / a + o.y * o.y * a);
                const float lean = 0.22f * (unit(k, 7) - 0.3f), dir = std::atan2(o.y, o.x), face = 6.2832f * unit(k, 8);
                float q = dist / R * (1.0f + 0.12f * n(0.9f * R, k + 9) + 0.045f * n(0.28f * R, k + 10));
                bestQ = std::min(bestQ, q);
                if (q >= 1.0f) continue;
                q = std::max(q - lean * std::cos(dir - face) * q * (1.0f - q) * 2.0f, 0.0f);
                const float blunt = glm::mix(1.7f, 2.7f, unit(k, 11));
                float up = H * std::pow(1.0f - std::pow(q, blunt), glm::mix(0.5f, 0.72f, unit(k, 12)));
                if (up > best) best = up, around = dir * R;
            }
            if (best > 0.0f) {
                // Sheets that have split off: scars with a sharp rim, a second one inside the first.
                const float H = b.height, thick = 0.9f + 0.011f * H;
                const float scar = n(0.55f * b.radius, b.key + 20) + 0.35f * n(0.17f * b.radius, b.key + 21);
                const float deep = thick * (smoothstep(0.12f, 0.135f, scar) + 0.8f * smoothstep(0.42f, 0.435f, scar));
                // Clefts along the joints; the trees stand in them.
                const float line = vnoise(e.x * 0.16f, e.y, 0.42f * b.radius + 8.0f, b.key + 22);
                const float cleft = 1.0f - smoothstep(0.0f, 0.055f, std::abs(line - 0.1f));
                const float part = smoothstep(-0.1f, 0.25f, vnoise(at.x, at.y, 0.5f * b.radius, b.key + 23));
                // Flutes the rain has worn into the flank.
                const float flute = std::max(vnoise(around, 0.05f * at.x, 11.0f, b.key + 24), 0.0f) * smoothstep(0.35f, 0.8f, bestQ);
                float up = best - deep - part * cleft * cleft * (1.5f + 0.035f * H) - 0.8f * flute;
                up = std::max(up, 0.0f) * 1.0f;
                offer(up, bestQ, around, InselbergKind::Dome);
                if (out.kind == InselbergKind::Dome && up == out.height) out.cleft = part * cleft, out.scar = scar;
            } else out.q = std::min(out.q, bestQ);
        }
    // --- Koppies, whalebacks and small domes between them ----------------------------------------------------------------
    const i64 sx = static_cast<i64>(std::floor(at.x / p.smallCell)), sz = static_cast<i64>(std::floor(at.y / p.smallCell));
    for (i64 cz = sz - 1; cz <= sz + 1; ++cz)
        for (i64 cx = sx - 1; cx <= sx + 1; ++cx) {
            const u64 k = hashCombine(hash2(cx, cz, 0x15B8), static_cast<u64>(seed_));
            const float roll = unit(k, 0);
            if (roll > p.smallShare) continue;
            const dvec2 c((cx + 0.2 + 0.6 * unit(k, 1)) * p.smallCell, (cz + 0.2 + 0.6 * unit(k, 2)) * p.smallCell);
            const float R = glm::mix(p.smallRadius.x, p.smallRadius.y, std::pow(unit(k, 3), 1.9f));
            const vec2 d(at - c);
            if (glm::dot(d, d) > 3.2f * R * R) continue;
            const float grown = smoothstep(0.0f, 0.12f, p.smallShare * out.land * (0.5f + 0.7f * vnoise(c.x, c.y, 1900.0f, 0x15B9)) - roll);
            if (grown <= 0.0f) continue;
            const float turn = 6.2832f * unit(k, 4), stretch = 1.0f + 1.1f * unit(k, 5);
            const vec2 e(d.x * std::cos(turn) + d.y * std::sin(turn), d.y * std::cos(turn) - d.x * std::sin(turn));
            const float q = std::sqrt(e.x * e.x / stretch + e.y * e.y * stretch) / R + 0.16f * n(0.8f * R, k + 6) + 0.06f * n(0.25f * R, k + 7);
            const float kind = unit(k, 8);
            if (q >= 1.6f) continue;
            if (kind < 0.42f) { // koppie: joints cut the rock into blocks, the weather has rounded them
                const float H = grown * std::min(R * glm::mix(0.45f, 1.0f, unit(k, 9)), 38.0f);
                const auto pile = [&](float size, u64 seed, float low, float high) {
                    const vec2 g = vec2(e.x + 0.35f * size * n(2.6f * size, seed), e.y + 0.35f * size * n(2.6f * size, seed + 1)) / size;
                    const vec2 cell = glm::floor(g);
                    const u64 b = hash2(static_cast<i64>(cell.x), static_cast<i64>(cell.y), seed);
                    const vec2 mid = (cell + 0.5f) * size;
                    const float mq = std::sqrt(mid.x * mid.x / stretch + mid.y * mid.y * stretch) / R;
                    if (mq > 1.0f || unit(b, 1) > 0.9f) return 0.0f;
                    const vec2 f = glm::abs(g - cell - 0.5f) * 2.0f; // 0 middle .. 1 joint
                    const float r2 = std::pow(f.x, 3.2f) + std::pow(f.y, 3.2f);
                    if (r2 >= 1.0f) return 0.0f;
                    const float top = H * std::pow(1.0f - mq * mq, 0.7f) * glm::mix(low, high, unit(b, 2));
                    // One block on top of the other, the lower ones wider, all of them rounded.
                    const float r = std::sqrt(r2), thick = 0.55f * size;
                    float up = 0.0f, level = top;
                    for (int j = 0; j < 3; ++j) {
                        const float wide = j == 2 ? 1.0f : glm::mix(0.5f, 0.75f, unit(b, 3)) + 0.2f * j;
                        if (r < wide) up = std::max(up, std::max(level - thick, 0.0f) + std::min(thick, level) * std::pow(1.0f - (r / wide) * (r / wide), 0.45f));
                        level -= thick * glm::mix(0.8f, 1.5f, unit(b, 4 + j));
                        if (level <= 0.0f) break;
                    }
                    return up;
                };
                const float big = pile(5.0f + 0.05f * R, k + 10, 0.8f, 1.08f), small = pile(2.7f, k + 12, 0.3f, 0.75f);
                const float heap = 0.35f * H * smoothstep(1.0f, 0.2f, q); // rubble and earth between the blocks
                offer(std::max({big, small, heap}), q, 0.0f, InselbergKind::Koppie);
                if (out.kind == InselbergKind::Koppie && out.height <= heap + 0.01f) out.cleft = 1.0f;
            } else if (kind < 0.8f) { // whaleback
                const float H = grown * R * glm::mix(0.05f, 0.17f, unit(k, 9));
                offer(q < 1.0f ? H * std::pow(1.0f - q * q, 0.8f) - 0.25f * smoothstep(0.2f, 0.22f, n(9.0f, k + 14)) : 0.0f, q, 0.0f, InselbergKind::Whaleback);
            } else { // a small dome
                const float H = grown * R * glm::mix(0.35f, 0.8f, unit(k, 9));
                const float scar = n(0.6f * R, k + 15);
                offer(q < 1.0f ? std::max(H * std::sqrt(1.0f - std::pow(std::max(q, 0.0f), 2.2f)) - 0.7f * smoothstep(0.1f, 0.12f, scar), 0.0f) : 0.0f, q, std::atan2(e.y, e.x) * R, InselbergKind::Dome);
            }
        }
    last.value = out;
    return out;
}

float WorldGenerator::awayFromInselberg(const Raw& r, double x, double z) const {
    return inselbergs_.enabled ? smoothstep(1.02f, 1.5f, inselbergAt(r, x, z).q) : 1.0f;
}

// What a column of the rock shows: bare rock in its own colour, streaks of dark lichen where the water runs down, pale scars,
// or earth (none) in clefts and hollows.
WorldGenerator::RockFace WorldGenerator::inselbergFace(const Inselberg& b, double x, double z) const {
    if (b.height < 0.35f) return RockFace::None;
    const RockFace plain = b.kind == InselbergKind::Monolith ? RockFace::Beds : RockFace::Bare;
    const dvec2 at(x * voxelSize_, z * voxelSize_);
    const auto n = [&](float scale, u64 seed) { return vnoiseTurned(at.x, at.y, scale, seed); };
    if (b.kind == InselbergKind::Koppie) return b.cleft > 0.5f ? RockFace::None : n(2.4f, 0x15C0) > 0.45f ? RockFace::Dark : plain;
    if (b.cleft > 0.55f) return RockFace::None;
    const float flat = 1.0f - smoothstep(0.25f, 0.85f, b.q); // earth stays only on the crown
    if (n(13.0f, 0x15C1) + 0.5f * n(4.0f, 0x15C2) > 0.95f - 0.5f * flat) return RockFace::None;
    if (b.across != 0.0f && b.q > 0.3f) {
        const float run = vnoise(b.across, 0.02 * at.x, 5.5f, 0x15C3) + 0.45f * vnoise(b.across, 0.05 * at.y, 1.7f, 0x15C4);
        if (run > 0.34f + 0.5f * (1.0f - smoothstep(0.3f, 0.75f, b.q)) - 0.25f * n(60.0f, 0x15C5)) return RockFace::Dark;
    }
    return b.scar > 0.44f && n(3.0f, 0x15C6) > -0.5f ? RockFace::Pale : n(3.4f, 0x15C7) > 0.62f ? RockFace::Dark : plain;
}

int WorldGenerator::inselbergBiome(const Raw& r, double x, double z) const {
    if (!inselbergs_.enabled) return -1;
    const Inselberg b = inselbergAt(r, x, z);
    if (b.height > 0.35f && b.kind != InselbergKind::Koppie) return inselbergs_.dome;
    if (b.kind == InselbergKind::Koppie && b.height > 0.2f) return inselbergs_.foot;
    // Rain that runs off the rock waters a belt of trees around its foot.
    return b.q < 1.17f + 0.14f * vnoiseTurned(x * voxelSize_, z * voxelSize_, 34.0f, 0x15C8) + 0.05f * vnoiseTurned(x * voxelSize_, z * voxelSize_, 9.0f, 0x15C9) ? inselbergs_.foot : -1;
}

std::vector<glm::dvec4> WorldGenerator::inselbergsNear(double x0, double z0, double x1, double z1) const {
    std::vector<glm::dvec4> out;
    const InselbergParams& p = inselbergs_;
    if (!p.enabled) return out;
    const auto cell = [&](double v) { return static_cast<i64>(std::floor(v * voxelSize_ / p.cell)); };
    for (i64 cz = cell(z0); cz <= cell(z1); ++cz)
        for (i64 cx = cell(x0); cx <= cell(x1); ++cx) {
            InselbergBody b;
            if (!inselbergBody(cx, cz, b)) continue;
            const dvec2 c = b.center / static_cast<double>(voxelSize_);
            const Raw r = sampleRaw(c.x, c.y, false);
            const bool table = r.rock.monoliths > r.rock.inselbergs;
            if ((table ? 0.45f : 0.8f) * inselbergLand(r, c.x, c.y) - b.roll > 0.06f) out.push_back({c.x, c.y, b.radius, table ? -b.height : b.height});
        }
    return out;
}

} // namespace vox
