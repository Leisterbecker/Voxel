// Drowned harbour towns (D-G56), worldgen.json "sunkenTowns": the land has sunk, and a walled town with it. The ring of the
// town wall starts on the beach, runs out through the surf and closes on the sea bed; towers, the church and now and then
// a gable still stand out of the water. Not a stamped model but a plan: every column of the world can tell what stands on
// it (planAt), so the town follows its bay and its bed at any size.
//
// Local frame, m: the origin lies on the shoreline, v points out to sea, u along the shore. Nothing here knows of a people;
// what is left is walls. Only the planet world has them. The sea bed itself, its plants and finds belong to Underwater*.cpp.
#include "world/RuinKit.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace vox {

using generators::kit::broken;
using generators::kit::pointedArch;
using glm::smoothstep;

namespace {
constexpr float PI2 = 6.2831853f;
float unit(u64 k, int i) { return hashToFloat(hashCombine(k, static_cast<u64>(i))); }
} // namespace

void WorldGenerator::loadSunkenTowns(const nlohmann::json& def) {
    TownDef& t = towns_;
    if (!planet_ || !def.value("enabled", true)) return;
    t.label = def.value("label", t.label);
    t.cell = def.value("cellKm", 36.0) * 1000.0 / voxelSize_;
    t.chance = def.value("chance", t.chance);
    const auto v2 = [&](const char* key, vec2 d) { return def.contains(key) ? vec2(def[key][0].get<float>(), def[key][1].get<float>()) : d; };
    t.halfWidth = v2("halfWidth", t.halfWidth), t.reach = v2("reach", t.reach), t.depth = v2("depth", t.depth);
    t.wall = def.value("wall", t.wall), t.minTemperature = def.value("minTemperature", t.minTemperature);
    t.coat = mats_.id("algae_coat"), t.mussel = mats_.id("mussel_blue"), t.red = mats_.id("red_algae"), t.moss = mats_.id("moss");
    t.cobble = mats_.id("cobblestone"), t.timber = mats_.id("timber_dark");
    for (const char* n : {"coral_orange", "coral_pink", "coral_purple", "coral_yellow"}) t.corals.push_back(mats_.id(n));
    t.chest = structures_.index("uw_treasure_chest"), t.wreck = structures_.index("uw_cog_wreck"), t.cargo = structures_.index("uw_cargo");
    t.on = true;
}

// Ground before the fine hydrology, m above the sea.
float WorldGenerator::townGround(dvec2 p) const {
    const Raw r = sampleRaw(p.x, p.y, false);
    float mm;
    float h = landforms(p.x, p.y, mesaHeight(p.x, p.y, baseHeight(r, mm)), r, false);
    if (h < seaLevel_) {
        const bool plain = tlPlainSea; // the sea bed without river mouths, which would build the hydrology around them
        tlPlainSea = true;
        h = shapeSea(h, p.x, p.y);
        tlPlainSea = plain;
    }
    return (h - seaLevel_) * voxelSize_;
}

// The town of a cell: from a random point to the coast, then along it to the best bay.
const WorldGenerator::SunkenTown& WorldGenerator::sunkenTown(i64 cx, i64 cz) const {
    const u64 key = hash3(cx, 0x70A2, cz, 0x5EA);
    {
        std::lock_guard lock(townMutex_);
        if (auto it = townCells_.find(key); it != townCells_.end()) return *it->second;
    }
    auto town = std::make_unique<SunkenTown>();
    const TownDef& d = towns_;
    const u64 seed = hashCombine(key, static_cast<u64>(seed_));
    const double m = 1.0 / voxelSize_;
    const dvec2 lo = dvec2(cx + 0.03, cz + 0.03) * d.cell, hi = dvec2(cx + 0.97, cz + 0.97) * d.cell;
    const auto coast = [&](dvec2 p) { return static_cast<double>(planetSample(p.x, p.y, false).coast); }; // km, > 0 at sea
    const auto toCoast = [&](dvec2 p, dvec2& out) {
        for (int k = 0; k < 7; ++k) {
            const double c = coast(p), e = 700.0 * m;
            const dvec2 g(coast(p + dvec2(e, 0)) - coast(p - dvec2(e, 0)), coast(p + dvec2(0, e)) - coast(p - dvec2(0, e)));
            if (glm::length(g) < 1e-3) return false;
            out = glm::normalize(g);
            p -= out * std::clamp(c, -12.0, 12.0) * 1000.0 * m;
            if (std::abs(c) < 0.05) break;
        }
        town->origin = p;
        return std::abs(coast(p)) < 0.4;
    };
    if (unit(seed, 0) < d.chance) {
        dvec2 out(0.0);
        const dvec2 start = (dvec2(cx, cz) + 0.2 + 0.6 * dvec2(unit(seed, 1), unit(seed, 2))) * d.cell;
        struct Bay { float score; dvec2 at, out; };
        std::vector<Bay> bays;
        if (toCoast(start, out)) {
            const dvec2 first = town->origin;
            for (const double way : {1.0, -1.0}) {
                dvec2 p = first, o = out;
                for (int k = 0; k < 12; ++k) {
                    if (k || way > 0.0) {
                        if (!toCoast(p + dvec2(-o.y, o.x) * way * (k ? 800.0 * m : 0.0), o)) break;
                        p = town->origin;
                    }
                    if (p.x < lo.x || p.y < lo.y || p.x > hi.x || p.y > hi.y) break;
                    // Which way is the sea here, and where exactly does it begin?
                    dvec2 sea(0.0);
                    for (int i = 0; i < 12; ++i) {
                        const dvec2 q(std::cos(i * 0.5235988), std::sin(i * 0.5235988));
                        for (const double r : {120.0, 260.0}) sea += q * static_cast<double>(townGround(p + q * r * m) < 0.0f ? 1.0 : -1.0);
                    }
                    if (glm::length(sea) < 5.0) continue;
                    sea = glm::normalize(sea);
                    double shore = 1e9;
                    float before = townGround(p - sea * 500.0 * m);
                    for (double s = -475.0; s <= 500.0; s += 25.0) {
                        const float h = townGround(p + sea * s * m);
                        if (before >= 0.0f && h < 0.0f) shore = s - 25.0 * h / (h - before);
                        before = h;
                    }
                    if (shore > 1e8) continue;
                    const dvec2 at = p + sea * shore * m, along(-sea.y, sea.x);
                    const auto deep = [&](double u, double v) { return -townGround(at + (along * u + sea * v) * m); };
                    float score = 0.0f;
                    bool fits = true;
                    for (const double u : {-110.0, 0.0, 110.0}) {
                        const float a = deep(u, 60), b = deep(u, 130), c = deep(u, 210), land = -deep(u, -70);
                        fits &= a > (u == 0.0 ? 0.3f : -2.5f) && b > d.depth.x && b < d.depth.y && c > d.depth.x && c < 1.4f * d.depth.y && land < 14.0f && land > -1.0f;
                        score += std::abs(a - 2.2f) + 0.7f * std::abs(b - 4.5f) + 0.4f * std::abs(c - 6.5f) + 0.3f * std::max(land - 5.0f, 0.0f);
                    }
                    if (fits) bays.push_back({score, at, sea});
                }
            }
        }
        std::sort(bays.begin(), bays.end(), [](const Bay& a, const Bay& b) { return a.score < b.score; });
        for (const Bay& b : bays) {
            const Raw r = sampleRaw(b.at.x, b.at.y, false);
            if (r.tSea < d.minTemperature) break; // ice would have ground it down
            const bool dry = !greatRivers_ || greatRivers_->farFrom(planetPosition(b.at.x, b.at.y), 1200.0); // no great river through the streets
            if (!dry) continue;
            town->valid = true;
            town->origin = glm::floor(b.at) + 0.5, town->out = b.out, town->along = dvec2(-b.out.y, b.out.x);
            town->seed = hashCombine(seed, 9);
            town->warm = smoothstep(18.0f, 23.0f, r.tSea);
            town->a = glm::mix(d.halfWidth.x, d.halfWidth.y, unit(seed, 3));
            const float reach = glm::mix(d.reach.x, d.reach.y, unit(seed, 4));
            town->b = 0.5f * (reach + 26.0f), town->cv = 0.5f * (reach - 26.0f);
            town->rock = rockMap_ ? static_cast<u8>(rockTypeAt(town->origin.x, town->origin.y)) : 255;
            for (int i = 0; i < SunkenTown::BED; ++i) { // the bed off the middle of the town, smoothed across it
                const double v = SunkenTown::BED0 + i * 10.0;
                float h = 0.0f;
                for (const double u : {-0.7, -0.35, 0.0, 0.35, 0.7}) h += 0.2f * townGround(town->origin + (town->along * (u * town->a) + town->out * v) * m);
                town->bed[i] = h;
            }
            const int n = std::max(8, static_cast<int>(std::lround(PI2 * std::sqrt(0.5f * (town->a * town->a + town->b * town->b)) / 40.0f)));
            for (int i = 0; i < n; ++i) { // towers around the ring, none in the two gates
                const float at = (i + 0.5f + 0.3f * (unit(town->seed, 100 + i) - 0.5f)) / n * PI2;
                if (std::min(std::abs(std::remainder(at - 0.25f * PI2, PI2)), std::abs(std::remainder(at + 0.25f * PI2, PI2))) < 0.2f) continue;
                town->towers.push_back(at);
            }
            break;
        }
    }
    std::lock_guard lock(townMutex_);
    auto [it, inserted] = townCells_.emplace(key, std::move(town));
    return *it->second;
}

const WorldGenerator::SunkenTown* WorldGenerator::townNear(double x0, double z0, double x1, double z1) const {
    if (!towns_.on) return nullptr;
    const dvec2 mid((x0 + x1) * 0.5, (z0 + z1) * 0.5);
    const double half = 0.5 * std::max(x1 - x0, z1 - z0);
    const dvec2 onMap = planetPosition(mid.x, mid.y);
    if (std::abs(planet_->coastDistanceKm(onMap.x, onMap.y)) > 9.0f) return nullptr; // cheap; bays are moved by up to 6 km (D-G38)
    if (std::abs(planetSample(mid.x, mid.y, false).coast) > 1.6 + half * voxelSize_ * 1.5e-3) return nullptr; // nearly everywhere
    const i64 cx = static_cast<i64>(std::floor(mid.x / towns_.cell)), cz = static_cast<i64>(std::floor(mid.y / towns_.cell));
    for (i64 j = cz - 1; j <= cz + 1; ++j)
        for (i64 i = cx - 1; i <= cx + 1; ++i) {
            const double r = half * 1.42 + (towns_.reach.y + towns_.halfWidth.y + 90.0) / voxelSize_;
            if (mid.x + r < i * towns_.cell || mid.x - r > (i + 1) * towns_.cell || mid.y + r < j * towns_.cell || mid.y - r > (j + 1) * towns_.cell) continue;
            const SunkenTown& t = sunkenTown(i, j);
            if (t.valid && glm::length(t.origin - mid) < r) return &t;
        }
    return nullptr;
}

float WorldGenerator::SunkenTown::bedAt(float v) const {
    const float f = std::clamp((v - static_cast<float>(BED0)) / 10.0f, 0.0f, static_cast<float>(BED - 1) - 0.001f);
    const int i = static_cast<int>(f);
    return glm::mix(bed[i], bed[i + 1], f - static_cast<float>(i));
}

// Anything of the town at all here?
bool WorldGenerator::SunkenTown::reaches(vec2 p) const { return p.y > -40.0f && p.y < cv + b + 90.0f && std::abs(p.x) < a * 1.25f + 12.0f; }

// Distance to the line of the wall, m (< 0 inside), and the angle around the town.
float WorldGenerator::SunkenTown::ring(vec2 p, float& angle) const {
    const vec2 q(p.x / a, (p.y - cv) / b);
    const float r = std::max(glm::length(q), 1e-3f);
    angle = std::atan2(q.y, q.x);
    const vec3 c(std::cos(angle) * 1.6f, 0.5f, std::sin(angle) * 1.6f);
    const float edge = 1.0f + 0.11f * valueNoise3(c, seed) + 0.05f * valueNoise3(c * 2.7f, seed + 1);
    return (r - edge) / r * glm::length(vec2(p.x, p.y - cv));
}

// What stands on a point of the plan. Heights in m above the ground there; `grow` widens thin walls for coarse voxels.
WorldGenerator::TownCell WorldGenerator::townPlan(const SunkenTown& t, vec2 p, float grow) const {
    TownCell c;
    float angle;
    const float d = t.ring(p, angle);
    const u64 s = t.seed;
    const auto n2 = [&](float scale, u64 k) { return valueNoise3(vec3(p.x / scale, 0.5f, p.y / scale), s + k); };
    const auto put = [&](TownPart part, float top, float along, float across, u32 id = 0) {
        if (top > c.top) c.part = part, c.top = top, c.along = along, c.across = across, c.id = id;
    };
    // The surf takes the most, on land people carried the stones away, down in quiet water most is left.
    const float deep = -t.bedAt(p.y);
    const float left = deep < -0.6f ? 0.42f : 0.42f + 0.58f * smoothstep(1.0f, 4.0f, deep) - 0.16f * std::exp(-(deep - 0.6f) * (deep - 0.6f));
    const float radius = std::sqrt(0.5f * (t.a * t.a + t.b * t.b)), along = angle * radius;
    const float H = towns_.wall;
    // --- Town wall with its towers and two gates --------------------------------------------------------------------------
    const bool seaSide = p.y > t.cv;
    const float gate = std::abs(p.x);
    if (std::abs(d) < 14.0f) {
        const float half = 1.15f + grow;
        if (std::abs(d) < half) {
            const float full = broken((along + 400.0f) * 10.0f, H * 1.5f * left, H * 10.0f * std::min(left + 0.25f, 1.0f), 210.0f, s + 5) * 0.1f;
            const bool breach = n2(27.0f, 6) > 0.5f + 0.25f * left; // whole stretches lie on the ground
            float top = breach ? 0.5f + 0.9f * std::max(n2(1.3f, 7), 0.0f) : full;
            if (!breach && top > H - 0.5f && d > half - 0.5f) top += static_cast<int>(std::floor(along + 400.0f)) % 2 ? 0.3f : 1.1f;
            if (gate < 7.0f) top = std::max(top, seaSide ? 8.2f * left : 5.0f * left + 1.0f);
            put(TownPart::Wall, top, along, d);
            if (gate < 2.3f && c.part == TownPart::Wall) c.part = TownPart::Gate, c.along = p.x;
        } else if (std::abs(d) < 6.0f && n2(27.0f, 6) > 0.42f + 0.25f * left) { // stones of a fallen stretch
            const float heap = (1.0f - std::abs(d) / 6.0f) * 1.3f * (0.35f + std::max(n2(1.1f, 8) + 0.4f * n2(3.0f, 9), 0.0f));
            if (heap > 0.35f) put(TownPart::Rubble, heap, p.x, p.y);
        }
        const auto tower = [&](vec2 at, float R, float tall, u64 k) {
            const vec2 q = p - at;
            const float r = glm::length(q);
            if (r > R + 5.0f) return;
            const float fa = PI2 * unit(k, 1), loss = std::pow(unit(k, 2), 1.4f) * (1.15f - 0.55f * left);
            const vec2 fallen(std::cos(fa), std::sin(fa));
            if (r > R + grow) {
                const float heap = (1.0f - (r - R) / 5.0f) * 1.5f * loss * std::max(glm::dot(q, fallen) / r + 0.3f, 0.0f) * (0.5f + std::max(n2(1.2f, 10), -0.4f));
                if (heap > 0.35f) put(TownPart::Rubble, heap, p.x, p.y);
                return;
            }
            const float lost = smoothstep(-0.35f, 0.9f, glm::dot(q, fallen) / R) * loss;
            float top = tall * (1.0f - lost) + 0.6f * n2(1.4f, 11);
            const float a = std::atan2(q.y, q.x);
            if (lost < 0.05f && r > R - 0.5f) top = tall + (static_cast<int>(std::floor((a + PI2) * R)) % 2 ? 0.2f : 1.1f);
            if (top <= c.top && r > R - 1.3f - grow) return;
            c = {};
            if (r < R - 1.3f - grow) { // the room inside: earth and stones, a floor of rotten beams higher up
                c.part = TownPart::Room, c.top = 0.3f + 0.5f * std::max(n2(1.0f, 12), 0.0f), c.along = p.x, c.across = p.y;
                return;
            }
            c.part = TownPart::Tower, c.top = top, c.along = (a + PI2) * R, c.across = R - r, c.id = static_cast<u32>(k), c.turn = a;
        };
        for (const float at : t.towers) {
            if (std::abs(std::remainder(at - angle, PI2)) * radius > 14.0f) continue;
            // On the line of the wall in the direction `at`.
            const vec3 e(std::cos(at) * 1.6f, 0.5f, std::sin(at) * 1.6f);
            const float edge = 1.0f + 0.11f * valueNoise3(e, s) + 0.05f * valueNoise3(e * 2.7f, s + 1);
            const vec2 on(std::cos(at) * edge * t.a, std::sin(at) * edge * t.b + t.cv);
            const u64 k = hashCombine(s, static_cast<u64>(at * 1000.0f));
            if (unit(k, 0) < 0.16f) continue; // gone
            tower(on, glm::mix(3.4f, 4.8f, unit(k, 3)), glm::mix(10.0f, 14.5f, unit(k, 4)) * (0.55f + 0.45f * left), k);
        }
        for (const float side : {-1.0f, 1.0f}) // the gates have a pair each, the harbour the stronger one
            if (std::abs(p.x - side * 6.6f) < 12.0f) {
                float lo = seaSide ? t.cv : t.cv - 1.5f * t.b, hi = seaSide ? t.cv + 1.5f * t.b : t.cv; // line of the wall at this u
                for (int i = 0; i < 12; ++i) {
                    float dummy;
                    const float mid = 0.5f * (lo + hi);
                    ((t.ring(vec2(side * 6.6f, mid), dummy) < 0.0f) == seaSide ? lo : hi) = mid;
                }
                tower(vec2(side * 6.6f, 0.5f * (lo + hi)), seaSide ? 4.6f : 3.6f, (seaSide ? 16.0f : 10.0f) * (0.55f + 0.45f * left), hashCombine(s, (seaSide ? 21 : 23) + (side > 0.0f)));
            }
        if (c.part != TownPart::None) return c;
    }
    // --- Mole of the harbour ----------------------------------------------------------------------------------------------
    if (d > 3.0f && p.y > t.cv && p.y < t.cv + t.b + 70.0f) {
        const float bend = 6.0f * std::sin(p.y * 0.021f + PI2 * unit(s, 30)), w = std::abs(p.x - 14.0f - bend);
        const float end = t.cv + t.b + 34.0f + 30.0f * unit(s, 31);
        if (w < 5.5f && p.y < end) {
            const float top = deep + 0.7f - 0.09f * w * w + 1.1f * n2(9.0f, 31) + 0.8f * n2(1.7f, 32) - 2.4f * smoothstep(end - 24.0f, end, p.y);
            if (top > 0.3f) put(TownPart::Mole, top, p.x, p.y);
        }
        return c;
    }
    if (d > -5.0f) return c;
    // --- Church on the market place ---------------------------------------------------------------------------------------
    const vec2 church(unit(s, 40) < 0.5f ? -21.0f : 21.0f, t.cv * (0.75f + 0.35f * unit(s, 41)));
    const vec2 q = p - church;
    const float half = 0.55f + 0.5f * grow;
    if (std::abs(q.x) < 22.0f && std::abs(q.y) < 15.0f) {
        const float side = church.x > 0.0f ? 1.0f : -1.0f; // the tower stands towards the main street
        const vec2 e(q.x * side, q.y);
        const vec2 tw = glm::abs(e - vec2(-13.0f, 0.0f));
        const float te = std::max(tw.x, tw.y);
        const float tall = glm::mix(20.0f, 27.0f, unit(s, 42));
        if (te < 3.7f + grow) {
            if (te < 2.4f - grow) c.part = TownPart::Room, c.top = 0.5f, c.along = p.x, c.across = p.y;
            else {
                const float lost = unit(s, 43) < 0.35f ? smoothstep(-1.0f, 4.0f, e.x + 13.0f + 0.5f * e.y) * 0.4f : 0.0f;
                c.part = TownPart::Belfry, c.along = (tw.x > tw.y ? e.y : e.x + 13.0f), c.across = 3.7f - te;
                c.top = tall * (1.0f - lost) + (lost > 0.0f ? 0.8f * n2(1.2f, 44) : std::max(0.0f, 2.6f - 0.75f * std::abs(c.along)));
                c.id = static_cast<u32>(tall * 10.0f);
            }
            return c;
        }
        const float nx = std::abs(e.x - 3.5f) - 12.7f, nz = std::abs(e.y) - 5.6f, wall = std::max(nx, nz);
        if (std::abs(wall) < half) {
            const bool gable = nx > nz;
            float top = broken((gable ? e.y : e.x) * 10.0f + (nz > nx && e.y > 0.0f ? 977.0f : 0.0f), 16.0f * left, 82.0f * left, 60.0f, s + 45) * 0.1f;
            if (gable && e.x > 0.0f) top = std::max(top, (7.0f + std::max(0.0f, 5.6f - std::abs(e.y)) * 0.9f) * left - 1.5f * std::max(n2(2.0f, 46), 0.0f));
            put(TownPart::Church, top, gable ? e.y : e.x, wall, gable ? 1 : 0);
        } else if (wall < 0.0f) c.part = TownPart::Floor, c.top = 0.08f, c.along = p.x, c.across = p.y;
        if (wall < 7.0f) return c;
    }
    // --- Streets, market place, houses ------------------------------------------------------------------------------------
    // Grown, not drawn: lanes and plots bend with the ground, only around the church they stand square.
    const float calm = smoothstep(16.0f, 42.0f, glm::length(p - church));
    p += calm * vec2(5.5f * n2(58.0f, 60) + 2.0f * n2(21.0f, 61), 7.5f * n2(64.0f, 62) + 2.0f * n2(23.0f, 63));
    const float main = std::abs(p.x + 3.0f * std::sin(p.y * 0.035f + PI2 * unit(s, 50)));
    const float block = 27.0f, w = p.y + 2.5f * std::sin(p.x * 0.03f + PI2 * unit(s, 51));
    const int lane = static_cast<int>(std::floor((w - church.y) / block + 0.5f));
    const float across = w - church.y - lane * block; // -13.5 .. 13.5, lanes in the middle
    const bool market = std::abs(p.x) < 15.0f && std::abs(p.y - church.y) < 17.0f;
    if (main < 2.4f || std::abs(across) < 1.6f || market) {
        c.part = TownPart::Street, c.top = 0.04f, c.along = p.x, c.across = p.y;
        if (market && std::abs(glm::length(p - vec2(church.x > 0.0f ? -5.0f : 5.0f, church.y + 4.0f)) - 1.3f) < 0.35f + grow) c.part = TownPart::Wall, c.top = 0.9f; // the well
        return c;
    }
    const float row = across > 0.0f ? 1.0f : -1.0f, back = std::abs(across) - 1.6f; // m behind the front of the row
    const int plot = static_cast<int>(std::floor((p.x - (p.x > 0.0f ? 3.6f : -3.6f)) / 8.6f));
    const u64 k = hashCombine(hash3(plot, lane, static_cast<i64>(row), 0x70A7), s);
    const float x0 = (p.x > 0.0f ? 3.6f : -3.6f) + plot * 8.6f, wide = glm::mix(6.2f, 8.3f, unit(k, 1)), depth = glm::mix(6.5f, 10.8f, unit(k, 2));
    if (unit(k, 0) > 0.84f || d > -8.0f) { // empty plot, garden wall at the back
        if (std::abs(back - 11.4f) < 0.3f + 0.5f * grow && d < -8.0f) put(TownPart::House, 0.9f * left * (0.5f + 0.5f * unit(k, 3)) + 0.3f * n2(1.0f, 52), p.x, 0.0f);
        return c;
    }
    const float hx = std::abs(p.x - x0 - 4.3f) - 0.5f * wide, hz = std::abs(back - 0.4f - 0.5f * depth) - 0.5f * depth, wall = std::max(hx, hz);
    const float stands = unit(k, 4) * unit(k, 5); // few houses have more than their footings
    if (std::abs(wall) < 0.4f + 0.5f * grow) {
        const bool end = hx > hz;
        const float len = end ? back : p.x - x0;
        float top = (0.35f + 5.2f * stands) * left + 0.55f * valueNoise3(vec3(len * 0.8f, 1.5f, wall > 0 ? 0.3f : 0.7f), k) + 0.3f * n2(0.7f, 53);
        if (end && stands > 0.42f) top += std::max(0.0f, 0.5f * depth - std::abs(back - 0.4f - 0.5f * depth)) * 0.75f * left; // gable
        if (!end && back < 2.0f && std::abs(p.x - x0 - 4.3f - (unit(k, 6) - 0.5f) * 2.5f) < 0.6f) top = std::min(top, 0.12f); // door
        put(TownPart::House, std::max(top, 0.15f), len, wall, static_cast<u32>(k & 0xFFFF));
        return c;
    }
    if (wall < 0.0f) {
        const vec2 hearth(p.x - x0 - 4.3f, back - depth + 1.0f);
        if (std::max(std::abs(hearth.x), std::abs(hearth.y)) < 0.8f) put(TownPart::House, unit(k, 7) < 0.3f ? 4.6f * left : 0.5f, hearth.x, 0.2f, 7); // hearth, some with their chimney
        else {
            const float fall = n2(0.9f, 54) + 0.6f * n2(2.6f, 55) - 0.55f + 0.5f * stands;
            c.part = TownPart::Floor, c.top = 0.05f, c.along = p.x, c.across = p.y;
            if (fall > 0.0f) c.part = TownPart::Rubble, c.top = std::min(0.25f + 1.1f * fall, 1.2f);
        }
        return c;
    }
    if (const float fall = n2(0.8f, 56) - 0.62f; fall > 0.0f && wall < 2.5f) put(TownPart::Rubble, 0.25f + fall, p.x, p.y);
    return c;
}

std::unique_ptr<WorldGenerator::TownColumn> WorldGenerator::townColumn(int level, i64 x0, i64 z0, const float* height) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const double extent = N * step;
    const SunkenTown* t = townNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0) + extent, static_cast<double>(z0) + extent);
    if (!t) return nullptr;
    auto w = std::make_unique<TownColumn>();
    w->town = t;
    bool any = false;
    const float grow = 0.28f * static_cast<float>(step - 1) * voxelSize_;
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const dvec2 at = (dvec2(static_cast<double>(x0 + i * step), static_cast<double>(z0 + j * step)) + 0.5 * step - t->origin) * static_cast<double>(voxelSize_);
            const vec2 p(static_cast<float>(glm::dot(at, t->along)), static_cast<float>(glm::dot(at, t->out)));
            TownCell& c = w->cells[i + j * N];
            if (p.y < -40.0f || p.y > t->cv + t->b + 90.0f || std::abs(p.x) > t->a * 1.25f + 12.0f) continue;
            c = townPlan(*t, p, grow);
            if (c.part == TownPart::None) continue;
            const float ground = height[i + j * N];
            // Tall walls keep a level top over bumps of the bed, what is low follows them.
            const float bed = t->bedAt(p.y) / voxelSize_ + seaLevel_;
            const float share = smoothstep(1.0f, 4.0f, c.top) * (1.0f - smoothstep(2.0f / voxelSize_, 5.0f / voxelSize_, std::abs(bed - ground)));
            c.base = glm::mix(ground, bed, share);
            c.above = c.base + c.top / voxelSize_;
            if (c.above <= ground && c.part != TownPart::Street && c.part != TownPart::Floor) {
                c.part = TownPart::None;
                continue;
            }
            w->top = std::max(w->top, c.above);
            any = true;
        }
    if (!any) return nullptr;
    return w;
}

void WorldGenerator::drawTown(MaterialId* ws, const TownColumn& w, const Column& col, int level, i64vec3 origin) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const SunkenTown& t = *w.town;
    const MaterialId plain[3] = {stone_, stoneDark_, stoneLight_};
    const MaterialId* stones = t.rock != 255 ? rocks_[t.rock].stones : plain;
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            const int ci = x + z * N;
            const TownCell& c = w.cells[ci];
            if (c.part == TownPart::None) continue;
            const float ground = col.height[ci];
            const i64 wx = origin.x + x * step, wz = origin.z + z * step;
            const bool flat = c.part == TownPart::Street || c.part == TownPart::Floor;
            if (flat) { // paving under a drift of sand
                const int y = static_cast<int>(std::ceil((ground - static_cast<float>(origin.y)) / step - 0.5f)) - 1;
                if (y < 0 || y >= N || ws[voxelIndex(x, y, z)] == AIR || mats_.isLiquid(ws[voxelIndex(x, y, z)])) continue;
                const float sand = valueNoise3(vec3(c.along * 0.21f, 0.5f, c.across * 0.21f), t.seed + 70) + 0.5f * valueNoise3(vec3(c.along * 0.9f, 0.5f, c.across * 0.9f), t.seed + 71);
                if (sand > 0.16f) continue;
                ws[voxelIndex(x, y, z)] = c.part == TownPart::Street ? towns_.cobble : stones[hash2(static_cast<i64>(std::floor(c.along * 1.6f)), static_cast<i64>(std::floor(c.across * 1.6f)), 0x70F1) % 3];
                continue;
            }
            const float bottom = ground - 1.2f / voxelSize_;
            const bool loose = c.part == TownPart::Rubble || c.part == TownPart::Mole || c.part == TownPart::Room;
            for (int y = 0; y < N; ++y) {
                const float wy = static_cast<float>(origin.y) + (static_cast<float>(y) + 0.5f) * step;
                if (wy < bottom) continue;
                if (wy >= c.above) break;
                const float up = (wy - c.base) * voxelSize_; // m above the footing
                // Openings.
                if (up > 0.0f && !loose) {
                    bool open = false;
                    const float a = std::abs(c.along);
                    if (c.part == TownPart::Gate) open = pointedArch(c.along, up, 2.0f, 0.0f, 3.0f);
                    else if (c.part == TownPart::Tower) {
                        const float slit = std::remainder(c.turn, PI2 / 6.0f) * (c.along / (c.turn + PI2));
                        open = std::fmod(up, 4.2f) > 1.6f && std::fmod(up, 4.2f) < 2.9f && std::abs(slit) < 0.14f + 0.12f * c.across;
                        if (up < 2.1f && std::abs(std::remainder(c.turn - PI2 * unit(c.id, 5), PI2)) < 0.2f) open = true; // door
                    } else if (c.part == TownPart::Belfry) {
                        const float tall = static_cast<float>(c.id) * 0.1f;
                        open = pointedArch(a - 1.35f, up, 0.62f, tall - 5.6f, tall - 3.4f) || (a < 0.16f + 0.1f * c.across && std::fmod(up, 5.0f) > 3.0f && std::fmod(up, 5.0f) < 4.3f && up < tall - 7.0f) ||
                               (up < 2.6f && pointedArch(c.along, up, 0.85f, 0.0f, 1.6f));
                    } else if (c.part == TownPart::Church) {
                        open = c.id ? pointedArch(c.along, up, 1.5f, 1.6f, 4.0f) : pointedArch(std::remainder(c.along, 4.2f), up, 0.62f, 1.7f, 3.7f);
                    } else if (c.part == TownPart::House && c.id != 7) {
                        open = std::abs(std::remainder(c.along + 0.1f * static_cast<float>(c.id % 9), 2.6f)) < 0.42f && std::fmod(up, 2.9f) > 1.0f && std::fmod(up, 2.9f) < 2.0f;
                    }
                    if (open) continue;
                }
                const MaterialId was = ws[voxelIndex(x, y, z)];
                if (wy < ground && was != AIR && !mats_.isLiquid(was)) continue; // footings show only where the bed is hollow
                MaterialId m;
                if (loose) {
                    const float h = hashToFloat(hash3(static_cast<i64>(std::floor(wx / 4.0)), static_cast<i64>(std::floor(wy / 3.0f)), static_cast<i64>(std::floor(wz / 4.0)), 0x70F2));
                    if (h < 0.08f && wy > ground && wy > c.above - 4.0f) continue; // gaps between the blocks
                    m = h < 0.35f ? stones[1] : h > 0.86f ? stones[2] : stones[0];
                } else {
                    const i64 row = static_cast<i64>(std::floor(wy / 3.0f));
                    const i64 brick = static_cast<i64>(std::floor((c.along * 10.0f + 9000.0f + static_cast<float>(hash2(row, 7, 0x70F3) % 6)) / static_cast<float>(5 + (row & 1))));
                    const float h = hashToFloat(hash3(row, brick, static_cast<i64>(std::floor(c.across * 1.7f)), t.seed + 72));
                    m = h < 0.16f ? stones[1] : h > 0.9f ? stones[2] : stones[0];
                }
                // What has grown on it: moss on land, mussels where the tide falls, algae on everything the light reaches.
                const float depth = (seaLevel_ - wy) * voxelSize_;
                const float grown = hashToFloat(hash3(wx, static_cast<i64>(wy), wz, 0x70F4)), patch = vnoise(static_cast<double>(wx + wz), static_cast<double>(wy) * 1.3 + static_cast<double>(wx - wz) * 0.4, 0.9f / voxelSize_, 0x70F5);
                const bool crown = wy + step >= c.above;
                if (depth < -0.7f) {
                    if (crown && patch > 0.1f && t.warm < 0.9f) m = towns_.moss;
                } else if (depth < 0.9f) {
                    if (patch + 0.5f * grown > 0.25f) m = grown < 0.6f ? towns_.mussel : towns_.coat;
                } else if (patch + 0.6f * grown + (crown ? 0.55f : 0.0f) > 0.62f + 0.02f * depth) {
                    m = t.warm > 0.5f && grown > 0.93f ? towns_.corals[hash2(static_cast<i64>(std::floor(wx / 6.0)), static_cast<i64>(std::floor(wz / 6.0)), 0x70F6) % towns_.corals.size()] : grown > 0.88f ? towns_.red : towns_.coat;
                }
                ws[voxelIndex(x, y, z)] = m;
            }
        }
}

// Chests and cargo that went down with the town, a cog that ran onto its mole.
void WorldGenerator::townFinds(std::vector<Placement>& out, i64 x0, i64 z0, i64 extent) const {
    const SunkenTown* t = townNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + extent), static_cast<double>(z0 + extent));
    if (!t) return;
    const auto place = [&](int structure, vec2 at, u64 k) {
        if (structure < 0) return;
        const dvec2 p = t->origin + (t->along * static_cast<double>(at.x) + t->out * static_cast<double>(at.y)) / static_cast<double>(voxelSize_);
        const Structure& s = structures_.get(structure);
        const double r = s.radiusMeters / voxelSize_ * 1.42 + 2.0;
        if (p.x + r < static_cast<double>(x0) || p.x - r > static_cast<double>(x0 + extent) || p.y + r < static_cast<double>(z0) || p.y - r > static_cast<double>(z0 + extent)) return;
        const Composed c = compose(sampleRaw(p.x, p.y), p.x, p.y, false);
        if (c.rawHeight > seaLevel_ - (s.radiusMeters > 3.0f ? 2.5f : 0.8f) / voxelSize_) return;
        Placement pl;
        pl.structure = structure, pl.variant = static_cast<int>(hashCombine(k, 1) % s.variants.size()), pl.rotation = static_cast<int>(hashCombine(k, 2) & 3);
        pl.anchor = i64vec3(static_cast<i64>(p.x), static_cast<i64>(std::ceil(c.rawHeight - 0.5f)) - s.sink, static_cast<i64>(p.y));
        out.push_back(pl);
    };
    const u64 s = t->seed;
    const float side = unit(s, 40) < 0.5f ? -1.0f : 1.0f, cv = t->cv * (0.75f + 0.35f * unit(s, 41));
    if (unit(s, 80) < 0.7f) place(towns_.chest, vec2(side * 33.0f, cv + 2.0f), hashCombine(s, 81)); // before the altar of the church
    if (unit(s, 82) < 0.45f) place(towns_.wreck, vec2(-20.0f - 20.0f * unit(s, 83), t->cv + t->b + 22.0f + 16.0f * unit(s, 84)), hashCombine(s, 85));
    for (int i = 0; i < 5; ++i) place(towns_.cargo, vec2((unit(s, 90 + i) - 0.5f) * 1.2f * t->a, t->cv + (unit(s, 95 + i) - 0.3f) * 0.9f * t->b), hashCombine(s, 100 + i));
}

// Trees and bushes keep off the walls and streets on the beach, weeds off those under water.
bool WorldGenerator::townBlocks(int role, dvec2 p) const {
    const SunkenTown* t = townNear(p.x, p.y, p.x, p.y);
    if (!t) return false;
    const dvec2 at = (p - t->origin) * static_cast<double>(voxelSize_);
    const vec2 q(static_cast<float>(glm::dot(at, t->along)), static_cast<float>(glm::dot(at, t->out)));
    float angle;
    const float d = t->ring(q, angle);
    if (d > 6.0f) return false;
    if (q.y > 0.0f) { // under water: nothing grows through the walls, the streets stay half open
        const TownPart part = townPlan(*t, q, 0.0f).part;
        return part >= TownPart::Mole || (part == TownPart::Street && hashToFloat(hash2(static_cast<i64>(p.x), static_cast<i64>(p.y), 0x70F8)) < 0.7f);
    }
    if (role == 1) return d > -4.0f || hashToFloat(hash2(static_cast<i64>(p.x), static_cast<i64>(p.y), 0x70F7)) < 0.75f;
    return townPlan(*t, q, 0.2f).part != TownPart::None;
}

// Water depths (m) for the surf: what lies under water takes its height off them, so waves break over fallen walls. What rises
// out of the sea stops them instead (seaWalls).
void WorldGenerator::shelterTown(float* depths, i64 x0, i64 z0, int n, int step) const {
    const float cell = static_cast<float>(step) * voxelSize_;
    if (cell > 16.0f) return; // the look around for the open sea
    const double extent = static_cast<double>(n) * step;
    const SunkenTown* t = townNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0) + extent, static_cast<double>(z0) + extent);
    if (!t) return;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const dvec2 at = (dvec2(static_cast<double>(x0) + static_cast<double>(i) * step, static_cast<double>(z0) + static_cast<double>(j) * step) - t->origin) * static_cast<double>(voxelSize_);
            const vec2 p(static_cast<float>(glm::dot(at, t->along)), static_cast<float>(glm::dot(at, t->out)));
            if (!t->reaches(p)) continue;
            const TownCell c = townPlan(*t, p, 0.45f * cell);
            float& depth = depths[i + static_cast<size_t>(j) * n];
            if (c.part >= TownPart::Rubble && t->bedAt(p.y) + c.top < 0.0f && depth > 0.0f) depth = std::max(depth - c.top, std::min(depth, 0.2f));
        }
}

void WorldGenerator::seaWalls(u8* out, i64 x0, i64 z0, int n, int step) const {
    const double extent = static_cast<double>(n) * step;
    const SunkenTown* t = townNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0) + extent, static_cast<double>(z0) + extent);
    if (!t) return;
    const auto stands = [&](vec2 p) {
        const float bed = t->bedAt(p.y);
        if (bed >= 0.0f || !t->reaches(p)) return false;
        const TownCell c = townPlan(*t, p, 0.3f);
        return c.part >= TownPart::Rubble && c.part != TownPart::Gate && bed + c.top >= 0.0f; // the gates are open
    };
    // A point on a wall belongs to the free water beside it.
    const size_t count = static_cast<size_t>(n) * n;
    std::vector<vec2> at(count);
    std::vector<u8> near(count);
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const dvec2 w = (dvec2(static_cast<double>(x0) + static_cast<double>(i) * step, static_cast<double>(z0) + static_cast<double>(j) * step) - t->origin) * static_cast<double>(voxelSize_);
            const size_t k = i + static_cast<size_t>(j) * n;
            vec2& p = at[k] = vec2(static_cast<float>(glm::dot(w, t->along)), static_cast<float>(glm::dot(w, t->out)));
            near[k] = t->reaches(p);
            if (!near[k] || !stands(p)) continue;
            for (int a = 0; a < 16; ++a) {
                const float r = a < 8 ? 1.6f : 3.0f, turn = static_cast<float>(a % 8) * 0.7854f;
                const vec2 q = p + r * vec2(std::cos(turn), std::sin(turn));
                if (stands(q)) continue;
                p = q;
                break;
            }
        }
    const int parts = std::max(static_cast<int>(std::ceil(static_cast<float>(step) * voxelSize_)), 1); // every metre: walls are 2.3 m thick
    const auto between = [&](size_t a, size_t b) {
        if (!near[a] && !near[b]) return false;
        for (int s = 0; s <= parts; ++s)
            if (stands(glm::mix(at[a], at[b], static_cast<float>(s) / static_cast<float>(parts)))) return true;
        return false;
    };
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const size_t k = i + static_cast<size_t>(j) * n;
            if (i + 1 < n && between(k, k + 1)) out[k] |= 1;
            if (j + 1 < n && between(k, k + n)) out[k] |= 2;
        }
}

std::vector<WorldGenerator::TownInfo> WorldGenerator::sunkenTownsNear(double x0, double z0, double x1, double z1) const {
    std::vector<TownInfo> out;
    if (!towns_.on) return out;
    const auto cell = [&](double v) { return static_cast<i64>(std::floor(v / towns_.cell)); };
    for (i64 j = cell(z0); j <= cell(z1); ++j)
        for (i64 i = cell(x0); i <= cell(x1); ++i) {
            const SunkenTown& t = sunkenTown(i, j);
            if (!t.valid) continue;
            const dvec2 p = t.origin - t.out * (45.0 / voxelSize_); // on the beach in front of the land gate
            if (p.x >= x0 && p.x < x1 && p.y >= z0 && p.y < z1) out.push_back({dvec3(p.x, townGround(p) / voxelSize_ + seaLevel_, p.y), towns_.label, t.out});
        }
    return out;
}

} // namespace vox
