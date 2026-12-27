// Blue holes (D-U18): deep round shafts in the shallow floor of warm seas – lagoons of atolls and barrier reefs, reef flats,
// shallow banks. Data in assets/underwater.json → "sea.blueHoles".
//
// underwater owns where a hole is and the open shaft as part of the sea floor (shapeSea): a raised rim, a short funnel, a
// vertical wall down to a flat floor with a debris mound, all a height field. The caves area adds what a height field
// cannot hold (the bell widening under the rim, side passages, halls, dripstones of the dry past), reading the holes from
// `blueHolesNear`.
//
// At most one hole per cell of `cell` m. The cell hashes a few candidate points; the first whose shaped bed (without
// holes) lies in the `bed` window, with water of at most `ringMax` all around, carries the hole. A candidate is checked
// with `compose` only when a column within its reach asks, and the result is cached per cell. While a cell is checked the
// holes are switched off on this thread, so the check never asks for its own hole. Pure functions of the seed.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace vox {

namespace {
constexpr float PI = 3.14159265f;
i64 floorDiv(double v, double cell) { return static_cast<i64>(std::floor(v / cell)); }
u64 cellKey(i64 ci, i64 cj) { return hash2(ci, cj, 0xB1E50); }
thread_local bool tlHoleCheck = false; // a cell is being checked on this thread: no holes in compose
} // namespace


void WorldGenerator::loadBlueHoles(const nlohmann::json& sea) {
    auto& b = uw_.blueHoles;
    b = UnderwaterDef::BlueHoles{};
    {
        std::lock_guard lock(blueHoleMutex_);
        blueHoleCells_.clear();
    }
    if (!sea.contains("blueHoles") || !planet_) return; // warm seas come from the planet map
    const auto& j = sea["blueHoles"];
    const float toVox = 1.0f / voxelSize_;
    auto v2 = [&](const char* k, vec2 def, float f) { return j.contains(k) ? vec2(j[k][0].get<float>(), j[k][1].get<float>()) * f : def; };
    b.enabled = j.value("enabled", true);
    b.cell = j.value("cell", 4000.0) / voxelSize_;
    b.chance = j.value("chance", b.chance);
    b.tries = std::clamp(j.value("tries", b.tries), 1, 16);
    b.temperature = v2("temperature", b.temperature, 1.0f);
    b.bed = v2("bed", vec2(2.0f, 25.0f), toVox);
    b.radius = v2("radius", vec2(15.0f, 150.0f), toVox);
    b.radiusPow = j.value("radiusPow", b.radiusPow);
    b.depth = v2("depth", vec2(60.0f, 200.0f), toVox);
    b.minShaft = j.value("minShaft", 0.6f);
    b.ringMax = j.value("ringMax", 60.0f) * toVox;
    b.funnel = j.value("funnel", b.funnel);
    b.funnelDrop = j.value("funnelDrop", 5.0f) * toVox;
    b.lip = j.value("lip", 1.2f) * toVox;
    b.lipWidth = j.value("lipWidth", b.lipWidth);
    b.lobes = j.value("lobes", b.lobes);
    b.rough = j.value("rough", 0.5f) * toVox;
    b.roughScale = j.value("roughScale", 2.5f) * toVox;
    b.floorRough = j.value("floorRough", 1.5f) * toVox;
    b.mound = j.value("mound", b.mound);
    b.moundRadius = j.value("moundRadius", b.moundRadius);
    b.inner = j.value("inner", b.inner);
    const std::string n = j.at("character").get<std::string>();
    for (size_t i = 0; i < uw_.sea.size(); ++i)
        if (uw_.sea[i].name == n) b.character = static_cast<int>(i);
    if (b.character < 0) throw std::runtime_error("underwater.json: sea.blueHoles.character: unknown sea character '" + n + "'");
    b.reach = b.radius.y * (1.0f + b.lobes + b.lipWidth) + 4.0f * b.rough;
    if (b.cell < 4.0 * b.reach) throw std::runtime_error("underwater.json: sea.blueHoles.cell is too small for the largest radius");
    if (j.contains("karst") && rockMap_) { // D-U20
        const auto& kj = j["karst"];
        auto& k = b.karst;
        auto kv2 = [&](const char* key, vec2 def, float f) { return kj.contains(key) ? vec2(kj[key][0].get<float>(), kj[key][1].get<float>()) * f : def; };
        k.enabled = kj.value("enabled", true);
        k.chance = kj.value("chance", k.chance);
        k.coastKm = kj.value("coastKm", k.coastKm);
        k.bed = kv2("bed", vec2(3.0f, 40.0f), toVox);
        k.radius = kv2("radius", vec2(10.0f, 80.0f), toVox);
        k.radiusPow = kj.value("radiusPow", k.radiusPow);
        k.depth = kv2("depth", vec2(30.0f, 120.0f), toVox);
        k.ringMax = kj.value("ringMax", 60.0f) * toVox;
        k.funnel = kj.value("funnel", k.funnel);
        k.funnelDrop = kj.value("funnelDrop", 3.0f) * toVox;
        k.lip = kj.value("lip", 0.3f) * toVox;
        k.lobes = kj.value("lobes", k.lobes);
        k.mound = kj.value("mound", k.mound);
        k.rock.assign(rockMap_->typeCount(), 0);
        for (const auto& r : kj.at("rocks")) {
            const std::string rn = r.get<std::string>();
            bool found = false;
            for (int i = 0; i < rockMap_->typeCount(); ++i)
                if (rockMap_->type(i).name == rn) k.rock[i] = 1, found = true;
            if (!found) throw std::runtime_error("underwater.json: sea.blueHoles.karst.rocks: unknown rock '" + rn + "'");
        }
        const std::string kn = kj.at("character").get<std::string>();
        for (size_t i = 0; i < uw_.sea.size(); ++i)
            if (uw_.sea[i].name == kn) k.character = static_cast<int>(i);
        if (k.character < 0) throw std::runtime_error("underwater.json: sea.blueHoles.karst.character: unknown sea character '" + kn + "'");
        // Warm holes keep their candidate points (they depend on the reach): karst holes must fit into it.
        if (k.radius.y * (1.0f + k.lobes + b.lipWidth) + 4.0f * b.rough > b.reach)
            throw std::runtime_error("underwater.json: sea.blueHoles.karst reaches further than the warm holes");
    }
}

// Candidate k of a cell: a point far enough inside that a hole there never reaches into a neighbouring cell.
dvec2 WorldGenerator::blueHoleCandidate(i64 ci, i64 cj, int k) const {
    const auto& b = uw_.blueHoles;
    const u64 h = hash2(ci, cj, static_cast<u64>(seed_) ^ (0xB1E51 + static_cast<u64>(k)));
    const double m = b.reach / b.cell;
    return dvec2((static_cast<double>(ci) + m + (1.0 - 2.0 * m) * hashToFloat(h)) * b.cell,
                 (static_cast<double>(cj) + m + (1.0 - 2.0 * m) * hashToFloat(hashCombine(h, 1))) * b.cell);
}

const std::optional<WorldGenerator::BlueHole>& WorldGenerator::blueHoleCell(i64 ci, i64 cj) const {
    const u64 key = cellKey(ci, cj);
    // The columns of a chunk ask for the same cell again and again: without the memo the threads queue for the lock (D-H23).
    struct Memo {
        u64 instance = 0, key = 0;
        const std::optional<BlueHole>* hole = nullptr;
    };
    thread_local Memo memo;
    if (memo.hole && memo.instance == instance_ && memo.key == key) return *memo.hole;
    {
        std::lock_guard lock(blueHoleMutex_);
        if (auto it = blueHoleCells_.find(key); it != blueHoleCells_.end()) {
            memo = {instance_, key, &it->second}; // entries stay where they are
            return it->second;
        }
    }
    const auto& b = uw_.blueHoles;
    std::optional<BlueHole> res;
    const u64 hc = hash2(ci, cj, static_cast<u64>(seed_) ^ 0xB1E52);
    const float roll = hashToFloat(hc);
    if (roll < b.chance || (b.karst.enabled && roll < b.karst.chance)) {
        const bool outer = tlHoleCheck;
        tlHoleCheck = true;
        auto bedDepth = [&](double x, double z, bool& sea) {
            const Composed c = compose(sampleRaw(x, z, false), x, z, false);
            sea = c.waterKind == 0 && c.rawHeight < seaLevel_;
            return seaLevel_ - c.rawHeight;
        };
        for (int k = 0; k < b.tries && !res && roll < b.chance; ++k) {
            const dvec2 p = blueHoleCandidate(ci, cj, k);
            const u64 h = hash2(ci, cj, static_cast<u64>(seed_) ^ (0xB1E60 + static_cast<u64>(k)));
            // Warm water only, faded in over the temperature window.
            if (seaTemperature(p.x, p.y) < glm::mix(b.temperature.x, b.temperature.y, hashToFloat(hashCombine(h, 1)))) continue;
            bool sea = false;
            const float rim = bedDepth(p.x, p.y, sea);
            if (!sea || rim < b.bed.x || rim > b.bed.y) continue;
            const float R = glm::mix(b.radius.x, b.radius.y, std::pow(hashToFloat(hashCombine(h, 2)), b.radiusPow));
            // All around: still sea, not too deep (no hole on the brink of a wall or beside an island).
            bool ok = true;
            for (int i = 0; i < 8 && ok; ++i) {
                const double a = i * PI * 0.25 + hashToFloat(hashCombine(h, 3));
                const float d = bedDepth(p.x + 1.5 * R * std::cos(a), p.y + 1.5 * R * std::sin(a), sea);
                ok = sea && d > b.lip + b.funnelDrop * 0.5f && d < b.ringMax;
            }
            if (!ok) continue;
            BlueHole hole;
            hole.id = h | 1;
            hole.radius = R;
            hole.rimDepth = rim;
            hole.floorDepth = std::max(glm::mix(b.depth.x, b.depth.y, hashToFloat(hashCombine(h, 4))), rim + b.funnelDrop + b.minShaft * 2.0f * R);
            hole.center = dvec3(p.x, seaLevel_ - rim, p.y);
            res = hole;
        }
        // Karst holes (D-U20): only where no warm hole was found, on cooler coasts over karst rock.
        const auto& kd = b.karst;
        for (int k = 0; k < b.tries && !res && kd.enabled && roll < kd.chance; ++k) {
            const dvec2 p = blueHoleCandidate(ci, cj, k);
            const u64 h = hash2(ci, cj, static_cast<u64>(seed_) ^ (0xB1E70 + static_cast<u64>(k)));
            if (seaTemperature(p.x, p.y) >= b.temperature.x) continue; // warm water belongs to the warm holes
            const int rt = rockTypeAt(p.x, p.y);
            if (rt < 0 || !kd.rock[rt]) continue;
            const dvec2 pp = planetPosition(p.x, p.y);
            if (planet_->coastDistanceKm(pp.x, pp.y) > kd.coastKm) continue;
            bool sea = false;
            const float rim = bedDepth(p.x, p.y, sea);
            if (!sea || rim < kd.bed.x || rim > kd.bed.y) continue;
            const float R = glm::mix(kd.radius.x, kd.radius.y, std::pow(hashToFloat(hashCombine(h, 2)), kd.radiusPow));
            bool ok = true;
            for (int i = 0; i < 8 && ok; ++i) {
                const double a = i * PI * 0.25 + hashToFloat(hashCombine(h, 3));
                const float d = bedDepth(p.x + 1.5 * R * std::cos(a), p.y + 1.5 * R * std::sin(a), sea);
                ok = sea && d > kd.lip + kd.funnelDrop * 0.5f && d < kd.ringMax;
            }
            if (!ok) continue;
            BlueHole hole;
            hole.id = h | 1;
            hole.karst = true;
            hole.radius = R;
            hole.rimDepth = rim;
            hole.floorDepth = std::max(glm::mix(kd.depth.x, kd.depth.y, hashToFloat(hashCombine(h, 4))), rim + kd.funnelDrop + b.minShaft * 2.0f * R);
            hole.center = dvec3(p.x, seaLevel_ - rim, p.y);
            res = hole;
        }
        tlHoleCheck = outer;
    }
    std::lock_guard lock(blueHoleMutex_);
    auto [it, inserted] = blueHoleCells_.emplace(key, res);
    return it->second;
}

// Distance from the hole's center relative to its outline (1 on the outline; lobed and slightly rough), 1e30 when the
// column is beyond its reach. Ask only after `blueHoleCell` gave a hole.
float WorldGenerator::blueHoleDistance(const BlueHole& hole, double x, double z) const {
    const auto& b = uw_.blueHoles;
    const double dx = x - hole.center.x, dz = z - hole.center.z;
    const double r = std::sqrt(dx * dx + dz * dz);
    if (r > b.reach) return 1e30f;
    // Lobes: a noise field sampled on the outline circle, so the outline is smooth and closed.
    const double a = std::atan2(dz, dx);
    const u64 s = hole.id;
    const double ox = hole.center.x + hole.radius * std::cos(a), oz = hole.center.z + hole.radius * std::sin(a);
    const float lobe = vnoise(ox, oz, hole.radius * 0.9f, s ^ 0xB1E7) + 0.4f * vnoise(ox, oz, hole.radius * 0.35f, s ^ 0xB1E8);
    const float out = hole.radius * (1.0f + (hole.karst ? b.karst.lobes : b.lobes) * lobe);
    const float rough = b.rough * (vnoise(x, z, b.roughScale, s ^ 0xB1E9) + 0.5f * vnoise(x, z, b.roughScale * 0.4f, s ^ 0xB1EA));
    return static_cast<float>((r + rough) / out);
}

bool WorldGenerator::blueHoleNear(double x, double z, BlueHole& out, float& dist) const {
    const auto& b = uw_.blueHoles;
    if (!b.enabled || tlHoleCheck || tlPlainSea) return false;
    const i64 ci = floorDiv(x, b.cell), cj = floorDiv(z, b.cell);
    // Cheap test first: is any candidate of the cell in reach? (Most columns of the sea are not.)
    bool near = false;
    for (int k = 0; k < b.tries && !near; ++k) {
        const dvec2 p = blueHoleCandidate(ci, cj, k);
        near = (p.x - x) * (p.x - x) + (p.y - z) * (p.y - z) < static_cast<double>(b.reach) * b.reach;
    }
    if (!near) return false;
    const std::optional<BlueHole>& hole = blueHoleCell(ci, cj);
    if (!hole) return false;
    dist = blueHoleDistance(*hole, x, z);
    if (dist >= 1e29f) return false;
    out = *hole;
    return true;
}

// New bed depth (voxels below sea level) of a column whose shaped bed lies at `depth`.
float WorldGenerator::blueHoleDepth(double x, double z, float depth) const {
    BlueHole hole;
    float d = 0.0f;
    if (!blueHoleNear(x, z, hole, d)) return depth;
    const auto& b = uw_.blueHoles;
    // Karst holes (D-U20) have their own funnel, rim and mound.
    const float funnel = hole.karst ? b.karst.funnel : b.funnel, drop = hole.karst ? b.karst.funnelDrop : b.funnelDrop;
    const float lip = hole.karst ? b.karst.lip : b.lip, mound = hole.karst ? b.karst.mound : b.mound;
    const float lipOuter = 1.0f + b.lipWidth, funnelInner = 1.0f - funnel;
    if (d >= lipOuter) return depth;
    if (d >= 1.0f) { // a low rim around the mouth (reef rubble, or broken rock on karst), never up into the untouched top
        const float t = (d - 1.0f) / b.lipWidth;
        const float up = lip * std::sin(PI * std::pow(t, 0.6f)); // 0 at the mouth, highest a third of the way out
        return std::max(depth - up, std::min(depth, uw_.keepTop));
    }
    if (d >= funnelInner) { // a short funnel from the rim down to the brink of the wall
        const float t = (1.0f - d) / funnel;
        return depth + drop * t * t * (3.0f - 2.0f * t);
    }
    // The shaft: a vertical wall (the step from the funnel), a flat floor of fine sediment with a mound of fallen debris.
    float floor = hole.floorDepth + b.floorRough * vnoise(x, z, 6.0f / voxelSize_, hole.id ^ 0xB1EB);
    const float m = d / b.moundRadius;
    if (m < 1.0f) floor -= mound * (hole.floorDepth - hole.rimDepth) * std::pow(1.0f - m * m, 1.5f);
    return std::max(floor, depth + drop);
}

int WorldGenerator::blueHoleCharacter(double x, double z) const {
    const auto& b = uw_.blueHoles;
    if (!b.enabled || b.character < 0) return -1;
    BlueHole hole;
    float d = 0.0f;
    if (!blueHoleNear(x, z, hole, d) || d >= 1.0f - (hole.karst ? b.karst.funnel : b.funnel) * b.inner) return -1;
    return hole.karst ? b.karst.character : b.character;
}

void WorldGenerator::blueHolesNear(dvec2 center, double radius, std::vector<BlueHole>& out) const {
    const auto& b = uw_.blueHoles;
    if (!b.enabled) return;
    for (i64 cj = floorDiv(center.y - radius - b.reach, b.cell); cj <= floorDiv(center.y + radius + b.reach, b.cell); ++cj)
        for (i64 ci = floorDiv(center.x - radius - b.reach, b.cell); ci <= floorDiv(center.x + radius + b.reach, b.cell); ++ci) {
            // Only cells with a candidate in reach, so far cells are never checked.
            bool near = false;
            for (int k = 0; k < b.tries && !near; ++k) {
                const dvec2 p = blueHoleCandidate(ci, cj, k);
                near = glm::length(p - center) <= radius + b.reach;
            }
            if (!near) continue;
            const std::optional<BlueHole>& hole = blueHoleCell(ci, cj);
            if (hole && glm::length(dvec2(hole->center.x, hole->center.z) - center) <= radius + hole->radius) out.push_back(*hole);
        }
}

} // namespace vox
