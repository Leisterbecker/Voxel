// Water entrances (D-H3): streams and lakes that run into the underground. Part of WorldGenerator.
//
//   Ponor       a side arm of a stream runs through a rock gate into a hillside
//   Swallet     on flat ground a side arm ends in a funnel and falls down a shaft
//   LakeGrotto  a half flooded gate in a steep lake shore, with a chamber behind it
//   Siphon      an opening below the water; the flooded passage rises into a hidden chamber with air
//
// Behind a ponor or swallet the water runs on as a cave stream: level basins, one below the other, joined by falls,
// down to a cave lake. The stream outside keeps flowing (a partial sink, like many real ones), so the hydrology does
// not have to know about the caves.
//
// Watertight (like D-G3 outside): a basin is a set of capsules with one water level. Water fills it only up to that
// level and only as far as its lip; a rock bed around everything below the level closes noise caves, dry entrances and
// lower basins that come too close. Basins are tested in flow order, so an upper bed is never cut by the shaft below.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
using Basin = CaveEntrance::Basin;
constexpr double REACH_M = 130.0;  // longest horizontal reach of a water cave from its cell
constexpr float FLOOR = 0.55f;     // flat floor of a capsule: this share of the radius below its axis
constexpr float WOBBLE = 0.18f;    // relative roughness of the walls

vec2 turned(vec2 d, float a) { return {d.x * std::cos(a) - d.y * std::sin(a), d.x * std::sin(a) + d.y * std::cos(a)}; }

// Signed distance (voxels, < 0 inside) of p to a capsule with a flat floor.
float capsuleDistance(const Basin::Capsule& c, vec3 p, float wobble) {
    const vec3 ab = c.b - c.a;
    const float t = std::clamp(glm::dot(p - c.a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
    const vec3 off = p - (c.a + ab * t);
    const float r = glm::mix(c.ra, c.rb, t);
    return std::max(glm::length(off) - r * wobble, -FLOOR * r - off.y);
}
} // namespace

const CaveEntrance& WorldGenerator::waterEntrance(i64 cellX, i64 cellZ) const {
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    const u64 key = hash3(cellX, 0x3A7E2, cellZ, 0xE47B);
    {
        std::lock_guard lock(settlementMutex_);
        if (auto it = entrances_.find(key); it != entrances_.end()) return *it->second;
    }
    auto e = std::make_unique<CaveEntrance>(buildWaterEntrance(cellX, cellZ)); // built outside the lock
    std::lock_guard lock(settlementMutex_);
    auto [it, inserted] = entrances_.emplace(key, std::move(e));
    return *it->second;
}

void WorldGenerator::waterEntrancesNear(double x0, double z0, double x1, double z1, std::vector<const CaveEntrance*>& out) const {
    if (waterEntranceCell_ <= 0 || !hydro_->enabled()) return;
    const double margin = REACH_M / voxelSize_;
    const i64 cx0 = static_cast<i64>(std::floor((x0 - margin) / waterEntranceCell_));
    const i64 cx1 = static_cast<i64>(std::floor((x1 + margin) / waterEntranceCell_));
    const i64 cz0 = static_cast<i64>(std::floor((z0 - margin) / waterEntranceCell_));
    const i64 cz1 = static_cast<i64>(std::floor((z1 + margin) / waterEntranceCell_));
    for (i64 cz = cz0; cz <= cz1; ++cz)
        for (i64 cx = cx0; cx <= cx1; ++cx) {
            const CaveEntrance& e = waterEntrance(cx, cz);
            if (!e.valid || e.hi.x < x0 || e.lo.x > x1 || e.hi.z < z0 || e.lo.z > z1) continue;
            out.push_back(&e);
        }
}

CaveEntrance WorldGenerator::buildWaterEntrance(i64 cellX, i64 cellZ) const {
    using T = CaveEntrance::Type;
    CaveEntrance e;
    Rng rng(hash2(cellX, cellZ, static_cast<u64>(seed_) ^ 0x3A7E2C4ull));
    if (!rng.chance(waterEntranceChance_)) return e;
    const float m = 1.0f / voxelSize_; // voxels per metre
    auto at = [&](dvec2 p) { return compose(sampleRaw(p.x, p.y), p.x, p.y, false); };

    // Places near water from the coarse water distance (cheap), in random order.
    const double probe = 16.0 * m;
    const int n = static_cast<int>(waterEntranceCell_ / probe);
    std::vector<dvec2> shores;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const dvec2 p((cellX * waterEntranceCell_) + (i + 0.5) * probe, (cellZ * waterEntranceCell_) + (j + 0.5) * probe);
            if (hydro_->sample(p.x, p.y, 0.0f).waterDist < 9.0f * m) shores.push_back(p);
        }
    for (size_t i = shores.size(); i > 1; --i) std::swap(shores[i - 1], shores[rng.next() % i]);
    if (shores.size() > 28) shores.resize(28);

    // Candidates: water point, direction to the bank, distance to it, and which kind of entrance fits the ground.
    struct Site {
        T type;
        dvec2 water;    // in the water
        vec2 dir;       // towards the land
        float bank;     // distance from `water` to the bank (voxels)
        float level;    // water surface (voxels)
        float room;     // ground above the water where the chamber goes (voxels)
        float bed;      // lake bed below the surface at `water` (voxels)
    };
    std::vector<Site> sites;
    for (const dvec2& q : shores) {
        if (sites.size() >= 10) break;
        dvec2 w = q;
        Composed c = at(w);
        auto wet = [&](const Composed& s) {
            return s.waterKind != 0 && s.water > seaLevel_ + 1.0f * m && s.water - s.rawHeight > 0.25f * m && s.foam <= 0.0f && s.wet < 0.45f;
        };
        for (int k = 0; k < 16 && !wet(c); ++k) {
            const float a = k * 0.785398f + (k >= 8 ? 0.39f : 0.0f);
            w = q + dvec2(std::cos(a), std::sin(a)) * static_cast<double>((k < 8 ? 4.0f : 8.0f) * m);
            c = at(w);
        }
        if (!wet(c)) continue;
        const float level = c.water;
        const bool lake = c.waterKind == 2;
        const float turn = rng.range(0.0f, 0.785f);
        for (int k = 0; k < 8; ++k) {
            const vec2 dir = turned(vec2(1, 0), turn + k * 0.785398f);
            auto ground = [&](float d) { return at(w + dvec2(dir) * static_cast<double>(d)).rawHeight - level; };
            float bank = -1.0f;
            for (float d = 1.0f * m; d <= 14.0f * m; d += 1.0f * m)
                if (ground(d) > 0.1f * m) {
                    bank = d;
                    break;
                }
            if (bank < 0.0f) continue;
            const float h3 = ground(bank + 3 * m), h6 = ground(bank + 6 * m), h11 = ground(bank + 11 * m), h18 = ground(bank + 18 * m);
            if (!lake) {
                if (h6 > 3.2f * m && h11 > 4.5f * m && h18 > 4.5f * m)
                    sites.push_back({T::Ponor, w, dir, bank, level, h11, 0.0f});
                else if (std::min({h3, h6, h11}) > 0.2f * m && std::max({h3, h6, h11}) < 1.8f * m && h18 > -0.5f * m)
                    sites.push_back({T::Swallet, w, dir, bank, level, h11, 0.0f});
            } else if (h11 > 6.4f * m && h18 > 6.4f * m) {
                const float room = std::min(h11, h18);
                if (h3 > 1.5f * m && h6 > 3.5f * m) sites.push_back({T::LakeGrotto, w, dir, bank, level, room, 0.0f});
                // Siphon: deep enough water within reach of the same bank.
                for (float d = 0.0f; d <= 12.0f * m; d += 2.0f * m) {
                    const dvec2 p = w - dvec2(dir) * static_cast<double>(d);
                    const Composed s = at(p);
                    if (s.waterKind != 2 || std::abs(s.water - level) > 1.0f) break;
                    if (level - s.rawHeight < 3.0f * m) continue;
                    sites.push_back({T::Siphon, p, dir, bank + d, level, room, level - s.rawHeight});
                    break;
                }
            }
        }
    }
    // Pick a kind by weight among those that fit, then one of its sites.
    float total = 0.0f;
    bool has[4] = {};
    for (const Site& s : sites) has[static_cast<int>(s.type) - static_cast<int>(T::Ponor)] = true;
    for (int i = 0; i < 4; ++i) total += has[i] ? waterEntranceWeights_[i] : 0.0f;
    if (total <= 0.0f) return e;
    float roll = rng.range(0.0f, total);
    int kind = -1;
    for (int i = 0; i < 4; ++i)
        if (has[i] && waterEntranceWeights_[i] > 0.0f) {
            kind = i;
            if (roll < waterEntranceWeights_[i]) break;
            roll -= waterEntranceWeights_[i];
        }
    if (!rng.chance(waterEntranceWeights_[kind])) return e; // kinds whose ground is common stay rare
    const T type = static_cast<T>(static_cast<int>(T::Ponor) + kind);
    std::erase_if(sites, [&](const Site& s) { return s.type != type; });
    const Site site = sites[rng.next() % sites.size()];
    {
        const dvec2 bank = site.water + dvec2(site.dir) * static_cast<double>(site.bank + 6 * m);
        bool inVillage = false;
        settleVillages(site.level, bank.x, bank.y, nullptr, &inVillage);
        if (inVillage || reserved(site.water.x, site.water.y) || reserved(bank.x, bank.y)) return e;
    }

    e.type = type;
    e.seed = rng.next();
    e.origin = dvec3(site.water.x, site.level, site.water.y);
    vec2 dir = site.dir;
    auto p3 = [](vec2 p, float y) { return vec3(p.x, y, p.y); };
    // Axis height of a capsule whose flat floor lies `depth` below y.
    auto axis = [](float y, float depth, float r) { return y - depth + FLOOR * r; };
    // Rock (voxels) between the surface and the roof of a cavity at p (relative to the origin).
    auto cover = [&](vec2 p, float roof) { return at(site.water + dvec2(p)).rawHeight - site.level - roof; };

    // Dry passage from a chamber wall down to a small dry room: links the water cave with the cave layer.
    auto dryPassage = [&](vec2 from, float level, float chamberR, vec2 heading) {
        Basin b;
        const float r = rng.range(1.5f, 1.8f) * m;
        vec3 p = p3(from, axis(level + 0.4f * m, 0.0f, r));
        vec3 q = p + p3(heading * (chamberR + 2.5f * m), 0.3f * m);
        if (cover({q.x, q.z}, q.y + r) < 2.0f * m) return false;
        b.parts.push_back({p, q, r, r});
        const int steps = rng.rangeInt(4, 7);
        for (int i = 0; i < steps; ++i) {
            heading = turned(heading, rng.range(-0.5f, 0.5f));
            p = q;
            q = p + p3(heading * (5.0f * m), -rng.range(1.4f, 2.4f) * m);
            if (cover({q.x, q.z}, q.y + r) < 2.0f * m) break;
            b.parts.push_back({p, q, r, r});
        }
        const float R = rng.range(3.0f, 4.5f) * m;
        if (cover({q.x, q.z}, q.y + R) > 2.0f * m) b.parts.push_back({q, q + p3(heading * (2.0f * m), 0.0f), r, R});
        e.basins.push_back(std::move(b));
        return true;
    };

    if (type == T::LakeGrotto || type == T::Siphon) {
        // Everything flooded shares the lake's level; the chamber needs rock above its vault.
        const float R = std::min(rng.range(4.5f, 7.5f) * m, site.room / 1.6f);
        Basin b;
        b.level = 0.0f;
        const float cd = site.bank + 7.0f * m + R; // distance of the chamber
        const vec2 chamber = dir * cd;
        if (type == T::LakeGrotto) {
            const float r = std::min(rng.range(2.3f, 3.6f) * m, R * 0.7f);
            const vec3 a = p3(vec2(0.0f), axis(0.0f, 1.3f * m, r));
            b.parts.push_back({a, p3(dir * (site.bank + 6.0f * m), a.y), r, r * 0.9f});
            b.parts.push_back({p3(dir * (site.bank + 6.0f * m), a.y), p3(chamber, axis(0.0f, 1.7f * m, R)), r * 0.9f, R});
            e.name = "Seegrotte";
        } else {
            const float r = rng.range(1.4f, 1.8f) * m;
            const float y0 = std::min(-site.bed + 1.0f * m, -r - 0.8f * m); // just above the lake bed
            const vec3 a = p3(vec2(0.0f), y0);
            const vec3 c1 = p3(dir * (site.bank + 2.0f * m), std::min(y0, -4.2f * m));
            const vec3 c2 = p3(dir * (site.bank + 6.0f * m), -3.4f * m); // roof stays below the water: no air until the chamber
            b.parts.push_back({a, c1, r * 1.15f, r});
            b.parts.push_back({c1, c2, r, r});
            b.parts.push_back({c2, p3(chamber, axis(0.0f, 1.6f * m, R)), r, r});
            b.parts.push_back({p3(chamber, axis(0.0f, 1.6f * m, R)), p3(chamber + dir * (1.0f * m), axis(0.0f, 1.6f * m, R)), R, R});
            e.name = "Unterwasserhöhle";
        }
        if (cover(chamber, axis(0.0f, 1.7f * m, R) + R) < 1.5f * m) return e;
        e.basins.push_back(std::move(b));
        for (int k = 0; k < 5; ++k)
            if (dryPassage(chamber, 0.0f, R, turned(dir, rng.range(-1.2f, 1.2f)))) break;
    } else {
        // Side arm from the stream to the first lip.
        const float depth = rng.range(waterEntranceDepth_.x, waterEntranceDepth_.y);
        const bool swallet = type == T::Swallet;
        float r = (swallet ? rng.range(1.2f, 1.6f) : rng.range(1.7f, 2.6f)) * m;
        Basin b;
        b.level = 0.0f;
        vec2 lip = dir * (site.bank + (swallet ? rng.range(5.0f, 9.0f) : rng.range(6.0f, 9.0f)) * m);
        b.parts.push_back({p3(vec2(0.0f), axis(0.0f, 0.5f * m, r)), p3(lip, axis(0.0f, 0.5f * m, r)), r, r});
        b.lip = true, b.lipPos = lip, b.lipDir = dir, b.lipHalf = r;
        e.basins.push_back(b);
        e.name = swallet ? "Schluckloch" : "Bachschwinde";

        vec2 end(0.0f);
        float level = 0.0f, chamberR = 0.0f;
        for (int i = 0;; ++i) {
            const bool first = i == 0;
            const bool last = -level > depth * 0.75f || i >= 6 || glm::length(lip) > 75.0f * m;
            Basin next;
            bool placed = false;
            for (int attempt = 0; attempt < 6 && !placed; ++attempt) {
                const float drop = (first && swallet ? rng.range(8.0f, 14.0f) : (last ? rng.range(4.0f, 8.0f) : rng.range(2.2f, 6.5f))) * m;
                const float R = (first && swallet ? rng.range(3.2f, 5.0f) : (last ? rng.range(5.0f, 8.0f) : rng.range(2.0f, 3.2f))) * m;
                const vec2 heading = first ? dir : turned(dir, rng.range(-0.25f, 0.25f) * (1 + attempt));
                const float y = level - drop;
                const vec2 foot = lip + dir * (std::min(R, 4.0f * m) * 0.6f);
                const float shaft = std::min(R, 3.4f * m);
                next = Basin{};
                next.level = y;
                if (first && swallet) {
                    // Open funnel: wide at the surface, narrowing into the shaft.
                    next.parts.push_back({p3(foot, 2.5f * m), p3(foot, -R * 0.6f), R * 1.25f, R * 0.7f});
                    next.parts.push_back({p3(foot, -R * 0.6f), p3(foot, axis(y, 1.2f * m, R)), R * 0.7f, R});
                } else {
                    const float top = level + 0.3f * m;
                    if (cover(foot, top + shaft) < (first ? 0.5f : 2.5f) * m) continue;
                    next.parts.push_back({p3(lip, axis(level, 0.5f * m, r)), p3(foot, top), r, shaft * 0.9f});
                    next.parts.push_back({p3(foot, top), p3(foot, axis(y, 1.2f * m, shaft)), shaft * 0.9f, shaft});
                }
                if (last) {
                    // Cave lake: a wide chamber, deep enough to swim.
                    const vec2 c = foot + heading * (R * 0.6f);
                    if (cover(c, axis(y, 2.0f * m, R) + R) < 3.0f * m) continue;
                    next.parts.push_back({p3(foot, axis(y, 1.6f * m, R * 0.8f)), p3(c, axis(y, 2.0f * m, R)), R * 0.8f, R});
                    end = c;
                    chamberR = R;
                } else {
                    const float nr = rng.range(1.5f, 2.5f) * m;
                    const float len = std::min(R, 4.0f * m) + rng.range(3.0f, 8.0f) * m;
                    const vec2 mid = foot + heading * (len * 0.5f);
                    const vec2 dir2 = turned(heading, rng.range(-0.4f, 0.4f));
                    const vec2 lip2 = mid + dir2 * (len * 0.5f);
                    const float ay = axis(y, 0.55f * m, nr);
                    if (cover(mid, ay + nr) < 2.5f * m || cover(lip2, ay + nr) < 2.5f * m) continue;
                    next.parts.push_back({p3(foot, ay), p3(mid, ay), nr, nr});
                    next.parts.push_back({p3(mid, ay), p3(lip2, ay), nr, nr});
                    next.lip = true, next.lipPos = lip2, next.lipDir = dir2, next.lipHalf = nr;
                    r = nr;
                }
                placed = true;
            }
            if (!placed) return e; // no room under this ground: no entrance
            level = next.level;
            if (next.lip) lip = next.lipPos, dir = next.lipDir;
            e.basins.push_back(next);
            if (last) break;
        }
        for (int k = 0; k < 5; ++k)
            if (dryPassage(end, level, chamberR, turned(dir, rng.range(-1.4f, 1.4f)))) break;
    }

    // Axis chain for the shared queries (inspector, vegetation keeps off the opening) and the bounding box.
    vec3 lo(1e30f), hi(-1e30f);
    for (const Basin& b : e.basins)
        for (const Basin::Capsule& c : b.parts) {
            if (e.nodes.empty()) e.nodes.push_back(vec4(c.a, c.ra));
            e.nodes.push_back(vec4(c.b, c.rb));
            const float pad = std::max(c.ra, c.rb) * (1.0f + WOBBLE) + 2.0f * m;
            lo = glm::min(lo, glm::min(c.a, c.b) - pad);
            hi = glm::max(hi, glm::max(c.a, c.b) + pad);
        }
    e.lo = e.origin + dvec3(lo);
    e.hi = e.origin + dvec3(hi);
    e.valid = true;
    return e;
}

void WorldGenerator::carveWaterEntrance(MaterialId* ws, const Column& col, int level, i64vec3 origin, const CaveEntrance& e) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const float m = 1.0f / voxelSize_;
    const float bed = std::max(0.8f * m, static_cast<float>(step));     // thickness of the rock around water
    const float freeboard = 0.3f * m;                                    // the bed reaches this far above the water
    const float shell = 1.2f * m;                                        // rock rim of the opening near the surface
    const float curtain = std::max(0.5f * m, static_cast<float>(step)); // thickness of falling water
    // Capsules that can touch this chunk, by basin.
    struct Part {
        int basin;
        const Basin::Capsule* c;
    };
    std::vector<Part> parts;
    const vec3 lo = vec3(dvec3(origin) - e.origin), hi = lo + static_cast<float>(N * step);
    vec3 boxLo(1e30f), boxHi(-1e30f);
    for (size_t i = 0; i < e.basins.size(); ++i)
        for (const Basin::Capsule& c : e.basins[i].parts) {
            const float pad = std::max(c.ra, c.rb) * (1.0f + WOBBLE) + std::max(shell, bed);
            const vec3 a = glm::min(c.a, c.b) - pad, b = glm::max(c.a, c.b) + pad;
            if (b.x < lo.x || b.y < lo.y || b.z < lo.z || a.x > hi.x || a.y > hi.y || a.z > hi.z) continue;
            parts.push_back({static_cast<int>(i), &c});
            boxLo = glm::min(boxLo, a), boxHi = glm::max(boxHi, b);
        }
    if (parts.empty()) return;
    const ivec3 v0 = glm::clamp(ivec3(glm::floor((boxLo - lo) / static_cast<float>(step))), ivec3(0), ivec3(N - 1));
    const ivec3 v1 = glm::clamp(ivec3(glm::floor((boxHi - lo) / static_cast<float>(step))), ivec3(0), ivec3(N - 1));

    // A cave at the sea falls with the tide (D-W56).
    const auto lowered = [&, rise = seaRise()](float level) {
        if (rise >= 0.0f) return level;
        return WaterStage::ebb(level + static_cast<float>(e.origin.y), seaLevel_, rise, voxelSize_) - static_cast<float>(e.origin.y);
    };
    for (int z = v0.z; z <= v1.z; ++z)
        for (int x = v0.x; x <= v1.x; ++x) {
            const int ci = x + z * N;
            const bool openWater = col.height[ci] < col.water[ci]; // in the stream or lake outside
            const float waterTop = waterNow(col, ci); // D-W56
            for (int y = v0.y; y <= v1.y; ++y) {
                const vec3 p = lo + (vec3(x, y, z) + 0.5f) * static_cast<float>(step);
                const float wy = static_cast<float>(origin.y) + (y + 0.5f) * step;
                MaterialId& dst = ws[voxelIndex(x, y, z)];
                float wobble = 0.0f, rim = 1e9f;
                bool done = false;
                for (size_t k = 0; k < parts.size() && !done;) {
                    const int bi = parts[k].basin;
                    const Basin& b = e.basins[bi];
                    size_t end = k;
                    while (end < parts.size() && parts[end].basin == bi) ++end;
                    const bool beyond = b.lip && glm::dot(vec2(p.x, p.z) - b.lipPos, b.lipDir) > 0.0f;
                    float d = 1e9f;
                    if (!beyond) {
                        for (size_t i = k; i < end; ++i) d = std::min(d, capsuleDistance(*parts[i].c, p, 1.0f + WOBBLE));
                        if (d < std::max(shell, bed)) { // close: again with the rough wall
                            if (wobble == 0.0f) wobble = 1.0f + WOBBLE * valueNoise3(p * (0.12f * voxelSize_ / 0.1f), e.seed);
                            d = 1e9f;
                            for (size_t i = k; i < end; ++i) d = std::min(d, capsuleDistance(*parts[i].c, p, wobble));
                        }
                    }
                    k = end;
                    if (d < 0.0f) {
                        done = true;
                        // Next to the stream or lake its own surface counts, so both meet without a step.
                        const float surface = bi == 0 && openWater ? waterTop - static_cast<float>(e.origin.y) : lowered(b.level);
                        // The open water keeps its kind (freezes, D-W25), the cave's own water does not freeze.
                        dst = p.y >= surface ? AIR : mats_.isLiquid(dst) ? dst : waterWarm_;
                        if (bi == 0 || !e.basins[bi - 1].lip || fallMat_ == AIR) break;
                        const Basin& up = e.basins[bi - 1];
                        const vec2 q = vec2(p.x, p.z) - up.lipPos;
                        const float along = glm::dot(q, up.lipDir), side = std::abs(q.x * up.lipDir.y - q.y * up.lipDir.x);
                        if (dst == AIR && p.y < lowered(up.level) && along >= 0.0f && along < curtain && side < up.lipHalf * wobble + 1.5f * step) {
                            // Falling water in vertical strands, like the falls outside (D-G13).
                            const i64 w = std::max(step, 2);
                            const u64 hs = hash2((origin.x + x * step) / w, (origin.z + z * step) / w, 0xFA11);
                            const float streak = hashToFloat(hs) + 0.25f * std::sin(wy * voxelSize_ * 1.7f + hashToFloat(hashCombine(hs, 1)) * 6.28f);
                            dst = streak < 0.3f ? fallMat2_ : fallMat_;
                        } else if (mats_.isLiquid(dst) && p.y + step >= surface && along > -1.0f * m && along < 3.5f * m && side < up.lipHalf + 1.0f * m) {
                            const float fade = std::clamp(1.0f - std::abs(along - 0.8f * m) / (3.0f * m), 0.0f, 1.0f);
                            if (hashToFloat(hash3(origin.x + x * step, 7, origin.z + z * step, 0xF0A3)) < fade) dst = foamMat_;
                        }
                    } else if (d < bed && p.y < b.level + freeboard && !(bi == 0 && openWater)) {
                        done = true;
                        const bool soft = dst == AIR || mats_.isLiquid(dst) || mats_.isPlant(dst);
                        if (soft || wy > col.height[ci] - 3.0f * m) dst = d < 1.5f * step ? riverbedMat_ : rimMat_;
                    } else {
                        rim = std::min(rim, d);
                    }
                }
                if (done || rim > shell || dst == AIR || mats_.isLiquid(dst)) continue;
                // Around the opening the turf gives way to rock; deeper down the cave biome's walls stay.
                if (mats_.isPlant(dst)) dst = (wy < waterTop && wy > col.height[ci]) ? waterOf(col, ci) : AIR; // plants under water (D-U4) leave water, not an air pocket
                else if (wy > col.height[ci] - 5.0f * m)
                    dst = (hash3(static_cast<i64>(p.x), static_cast<i64>(p.y), static_cast<i64>(p.z), e.seed) & 3) == 0 ? mossMat_ : rimMat_;
            }
        }
}

} // namespace vox
