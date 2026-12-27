// Sunken portal shrines (D-U9) for the portal shrines of the player (D-P5, game/player/Shrines.hpp): at most one shrine
// per planet cell (`underwater.json` → `shrines.cellKm`), on the shelf of the sea, overgrown by its water; the stone that
// leads to it lies at a sunken chest in a neighbouring cell. Data in assets/underwater.json → "shrines".
//
// Everything is a pure function of the seed, cached per cell. The place is chosen from the planet map only (first
// hashed candidate whose planet elevation lies in `planetDepth`), so building one cell never needs the hydrology of
// another; the real bed is checked only at that one point (`depth` window, else the cell has no shrine).
// Names come from two word lists and a permutation of the cells (unique on the torus), so `underwaterShrineByName`
// finds the cell without searching.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/Planet.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <numeric>
#include <stdexcept>

namespace vox {

namespace {
constexpr double PI = 3.14159265358979;
i64 floorDiv(double v, double cell) { return static_cast<i64>(std::floor(v / cell)); }
i64 wrapCell(i64 c, int n) { return ((c % n) + n) % n; }
u64 cellKey(i64 ci, i64 cj) { return hash2(ci, cj, 0x5A1E5); }
} // namespace

void WorldGenerator::loadUnderwaterShrines(const nlohmann::json& uw) {
    auto& d = uw_.shrines;
    d = UnderwaterDef::Shrines{};
    {
        std::lock_guard lock(shrineMutex_);
        shrineCells_.clear();
        shrineChests_.clear();
        shrineCandidates_.clear();
    }
    if (!uw.contains("shrines") || !planet_) return; // the old world without the planet map has no shrines
    const auto& j = uw["shrines"];
    d.enabled = j.value("enabled", true);
    if (!d.enabled) return;
    const double cellM = j.value("cellKm", 250.0) * 1000.0;
    d.cellsPerAxis = std::max(1, static_cast<int>(std::lround(planet_->sizeMeters() / cellM)));
    d.cell = planet_->sizeMeters() / d.cellsPerAxis / voxelSize_;
    if (j.contains("planetDepth")) d.planetDepth = vec2(j["planetDepth"][0].get<float>(), j["planetDepth"][1].get<float>());
    if (j.contains("depth")) d.depth = vec2(j["depth"][0].get<float>(), j["depth"][1].get<float>()) / voxelSize_;
    d.candidates = j.value("candidates", 24);
    d.prefix = j.value("prefix", std::string("Schrein der "));
    for (const auto& w : j.at("first")) d.first.push_back(w.get<std::string>());
    for (const auto& w : j.at("second")) d.second.push_back(w.get<std::string>());
    if (d.first.empty() || d.second.empty()) throw std::runtime_error("underwater.json: shrines needs first and second names");
    d.warmFrom = j.value("warmFrom", 20.0f);
    auto structure = [&](const std::string& id) {
        const int s = structures_.index(id);
        if (s < 0) throw std::runtime_error("underwater.json: shrines: unknown structure " + id);
        // A shrine wider than a column's search margin would be cut at chunk borders.
        return s;
    };
    for (int w = 0; w < 2; ++w)
        for (int k = 0; k < 3; ++k) {
            const auto& list = j.at(w ? "warm" : "cool");
            d.structures[w][k] = structure(list.at(k).get<std::string>());
        }
    d.chest = structure(j.value("chest", std::string("uw_treasure_chest")));
    // Name permutation p = (a * k + b) mod n² with a coprime to n².
    const u64 n2 = static_cast<u64>(d.cellsPerAxis) * d.cellsPerAxis;
    const u64 h = hash2(seed_, 0, 0x5A1E6);
    d.permB = h % n2;
    d.permA = 1 + (h >> 20) % (n2 - 1 > 0 ? n2 - 1 : 1);
    while (std::gcd(d.permA, n2) != 1) d.permA = d.permA % n2 + 1;
}

bool WorldGenerator::shrineCandidate(i64 ci, i64 cj, u64 salt, dvec2& out) const {
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    // Asked for every column of every level: cached per cell and salt.
    const u64 key = hashCombine(cellKey(ci, cj), salt);
    {
        std::lock_guard lock(shrineMutex_);
        if (auto it = shrineCandidates_.find(key); it != shrineCandidates_.end()) {
            out = it->second.second;
            return it->second.first;
        }
    }
    const bool found = shrineCandidateSearch(ci, cj, salt, out);
    std::lock_guard lock(shrineMutex_);
    shrineCandidates_.emplace(key, std::make_pair(found, out));
    return found;
}

bool WorldGenerator::shrineCandidateSearch(i64 ci, i64 cj, u64 salt, dvec2& out) const {
    const auto& d = uw_.shrines;
    const i64 wi = wrapCell(ci, d.cellsPerAxis), wj = wrapCell(cj, d.cellsPerAxis);
    for (int k = 0; k < d.candidates; ++k) {
        const u64 h = hash3(wi, wj, k, static_cast<u64>(seed_) ^ salt);
        const double fx = 0.1 + 0.8 * hashToFloat(h), fz = 0.1 + 0.8 * hashToFloat(hashCombine(h, 1));
        const double x = (static_cast<double>(ci) + fx) * d.cell, z = (static_cast<double>(cj) + fz) * d.cell;
        const dvec2 p = planetPosition(x, z);
        const float e = planet_->elevationAt(p.x, p.y);
        if (e >= d.planetDepth.x && e <= d.planetDepth.y) {
            out = dvec2(std::floor(x), std::floor(z));
            return true;
        }
    }
    return false;
}

const WorldGenerator::ShrineCell& WorldGenerator::shrineCell(i64 ci, i64 cj) const {
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    const u64 key = cellKey(ci, cj);
    {
        std::lock_guard lock(shrineMutex_);
        if (auto it = shrineCells_.find(key); it != shrineCells_.end()) return *it->second;
    }
    auto cell = std::make_unique<ShrineCell>();
    const auto& d = uw_.shrines;
    dvec2 p;
    if (d.enabled && shrineCandidate(ci, cj, 0x5A1E7, p)) {
        const Composed c = compose(sampleRaw(p.x, p.y, false), p.x, p.y, false);
        const float depth = seaLevel_ - c.rawHeight;
        if (c.waterKind == 0 && depth >= d.depth.x && depth <= d.depth.y) {
            const int n = d.cellsPerAxis;
            const u64 k = static_cast<u64>(wrapCell(ci, n) + static_cast<i64>(n) * wrapCell(cj, n));
            const u64 n2 = static_cast<u64>(n) * n;
            const u64 perm = (d.permA * k + d.permB) % n2;
            const size_t L1 = d.first.size(), L2 = d.second.size();
            UnderwaterShrine& s = cell->shrine;
            s.name = d.prefix + d.first[perm % L1] + d.second[(perm / L1) % L2];
            if (perm >= L1 * L2) s.name += " " + std::to_string(perm / (L1 * L2) + 1);
            const u64 h = hash2(wrapCell(ci, n), wrapCell(cj, n), static_cast<u64>(seed_) ^ 0x5A1E8);
            s.id = h | 1;
            s.sockets = 1 + static_cast<int>(hashCombine(h, 2) % 3);
            s.warm = seaTemperature(p.x, p.y) >= d.warmFrom;
            const int rotation = static_cast<int>(hashCombine(h, 3) % 4);
            s.yaw = static_cast<float>(rotation * PI * 0.5); // the model's front (-z) turned by rotateXZ
            const i64 ground = static_cast<i64>(std::ceil(c.rawHeight - 0.5f));
            s.pos = dvec3(p.x, static_cast<double>(ground) + 0.3 / voxelSize_, p.y); // top of the platform
            const dvec3 front(std::sin(s.yaw), 0.0, -std::cos(s.yaw));
            s.exit = s.pos + front * (4.5 / voxelSize_);
            cell->placement = Placement{d.structures[s.warm ? 1 : 0][s.sockets - 1], static_cast<int>(hashCombine(h, 4) % 3), rotation,
                                        i64vec3(static_cast<i64>(p.x), ground, static_cast<i64>(p.y))};
            cell->valid = true;
        }
    }
    std::lock_guard lock(shrineMutex_);
    auto [it, inserted] = shrineCells_.emplace(key, std::move(cell));
    return *it->second;
}

bool WorldGenerator::shrineChestHost(i64 ci, i64 cj, i64& hi, i64& hj) const {
    // The stone of a shrine lies in a neighbouring cell with shelf sea, the first in a hashed order of the eight.
    static const int dirs[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    const int n = uw_.shrines.cellsPerAxis;
    const u64 h = hash2(wrapCell(ci, n), wrapCell(cj, n), static_cast<u64>(seed_) ^ 0x5A1E9);
    const int start = static_cast<int>(h % 8);
    dvec2 p;
    for (int k = 0; k < 8; ++k) {
        const int* dd = dirs[(start + k) % 8];
        if (shrineCandidate(ci + dd[0], cj + dd[1], 0x5A1EA, p)) {
            hi = ci + dd[0], hj = cj + dd[1];
            return true;
        }
    }
    return false;
}

const std::optional<std::pair<Placement, WorldGenerator::UnderwaterStone>>& WorldGenerator::shrineChest(i64 ci, i64 cj) const {
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    const u64 key = cellKey(ci, cj);
    {
        std::lock_guard lock(shrineMutex_);
        if (auto it = shrineChests_.find(key); it != shrineChests_.end()) return *it->second;
    }
    auto res = std::make_unique<std::optional<std::pair<Placement, UnderwaterStone>>>();
    const ShrineCell& sc = shrineCell(ci, cj);
    i64 hi, hj;
    dvec2 p;
    if (sc.valid && shrineChestHost(ci, cj, hi, hj) && shrineCandidate(hi, hj, 0x5A1EA, p)) {
        const Composed c = compose(sampleRaw(p.x, p.y, false), p.x, p.y, false);
        const float depth = seaLevel_ - c.rawHeight;
        if (c.waterKind == 0 && depth >= uw_.shrines.depth.x * 0.5f) {
            const u64 h = hashCombine(sc.shrine.id, 5);
            const int rotation = static_cast<int>(h % 4);
            const i64 ground = static_cast<i64>(std::ceil(c.rawHeight - 0.5f));
            Placement pl{uw_.shrines.chest, static_cast<int>(hashCombine(h, 6) % structures_.get(uw_.shrines.chest).variants.size()), rotation,
                         i64vec3(static_cast<i64>(p.x), ground, static_cast<i64>(p.y))};
            UnderwaterStone st;
            st.id = hashCombine(sc.shrine.id, 7) | 1;
            const double a = hashToFloat(hashCombine(h, 8)) * 2.0 * PI; // beside the chest, on the bed
            const dvec2 off = dvec2(std::cos(a), std::sin(a)) * (1.6 / voxelSize_);
            st.pos = dvec3(p.x + off.x, static_cast<double>(ground), p.y + off.y);
            st.target = sc.shrine.name;
            *res = std::make_pair(pl, st);
        }
    }
    std::lock_guard lock(shrineMutex_);
    auto [it, inserted] = shrineChests_.emplace(key, std::move(res));
    return *it->second;
}

void WorldGenerator::underwaterShrinesNear(dvec3 center, double radius, std::vector<UnderwaterShrine>& out) const {
    const auto& d = uw_.shrines;
    if (!d.enabled) return;
    for (i64 cj = floorDiv(center.z - radius, d.cell); cj <= floorDiv(center.z + radius, d.cell); ++cj)
        for (i64 ci = floorDiv(center.x - radius, d.cell); ci <= floorDiv(center.x + radius, d.cell); ++ci) {
            // Only cells whose candidate is in reach (so the shrine of a cell is computed only near it).
            dvec2 p;
            if (!shrineCandidate(ci, cj, 0x5A1E7, p)) continue;
            if (glm::length(dvec2(p.x - center.x, p.y - center.z)) > radius + 20.0 / voxelSize_) continue;
            const ShrineCell& c = shrineCell(ci, cj);
            if (c.valid && glm::length(c.shrine.pos - center) <= radius) out.push_back(c.shrine);
        }
}

std::optional<WorldGenerator::UnderwaterShrine> WorldGenerator::underwaterShrineByName(const std::string& name) const {
    const auto& d = uw_.shrines;
    if (!d.enabled || name.rfind(d.prefix, 0) != 0) return std::nullopt;
    const std::string rest = name.substr(d.prefix.size());
    const int n = d.cellsPerAxis;
    const u64 n2 = static_cast<u64>(n) * n, L1 = d.first.size(), L2 = d.second.size();
    // Invert the name: perm = i1 + L1 * i2 (+ L1 * L2 * (suffix - 1)), then the permutation.
    for (u64 i2 = 0; i2 < L2; ++i2)
        for (u64 i1 = 0; i1 < L1; ++i1) {
            const std::string base = d.first[i1] + d.second[i2];
            if (rest.rfind(base, 0) != 0) continue;
            u64 perm = i1 + L1 * i2;
            const std::string suffix = rest.substr(base.size());
            if (!suffix.empty()) perm += L1 * L2 * (std::stoull(suffix.substr(1)) - 1);
            if (perm >= n2) continue;
            u64 k = 0; // a * k + b = perm (mod n2): try all, n2 is small (400)
            for (; k < n2 && (d.permA * k + d.permB) % n2 != perm; ++k) {}
            // The representative cell nearest to the world origin.
            const i64 wi = static_cast<i64>(k % n), wj = static_cast<i64>(k / n);
            const i64 ci = wi >= (n + 1) / 2 ? wi - n : wi, cj = wj >= (n + 1) / 2 ? wj - n : wj;
            const ShrineCell& c = shrineCell(ci, cj);
            if (c.valid && c.shrine.name == name) return c.shrine;
        }
    return std::nullopt;
}

void WorldGenerator::underwaterStonesNear(dvec3 center, double radius, std::vector<UnderwaterStone>& out) const {
    const auto& d = uw_.shrines;
    if (!d.enabled) return;
    static const int dirs[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    for (i64 hj = floorDiv(center.z - radius, d.cell); hj <= floorDiv(center.z + radius, d.cell); ++hj)
        for (i64 hi = floorDiv(center.x - radius, d.cell); hi <= floorDiv(center.x + radius, d.cell); ++hi) {
            dvec2 p;
            if (!shrineCandidate(hi, hj, 0x5A1EA, p)) continue; // the chest spot of this cell
            if (glm::length(dvec2(p.x - center.x, p.y - center.z)) > radius + 20.0 / voxelSize_) continue;
            for (const auto& dd : dirs) { // shrines around whose stone lies here
                const i64 ci = hi + dd[0], cj = hj + dd[1];
                i64 a, b;
                if (!shrineChestHost(ci, cj, a, b) || a != hi || b != hj) continue;
                const auto& chest = shrineChest(ci, cj);
                if (chest && glm::length(chest->second.pos - center) <= radius) out.push_back(chest->second);
            }
        }
}

void WorldGenerator::addUnderwaterShrines(std::vector<Placement>& out, int level, i64 x0, i64 z0, i64 extent) const {
    const auto& d = uw_.shrines;
    if (!d.enabled || level > 5) return;
    const double margin = 12.0 / voxelSize_; // shrine and chest radius
    const dvec3 mid(static_cast<double>(x0) + extent * 0.5, 0.0, static_cast<double>(z0) + extent * 0.5);
    const double r = extent * 0.7072 + margin;
    for (i64 cj = floorDiv(mid.z - r, d.cell); cj <= floorDiv(mid.z + r, d.cell); ++cj)
        for (i64 ci = floorDiv(mid.x - r, d.cell); ci <= floorDiv(mid.x + r, d.cell); ++ci) {
            auto inBox = [&](const i64vec3& a) {
                return a.x + margin >= x0 && a.x - margin <= x0 + extent && a.z + margin >= z0 && a.z - margin <= z0 + extent;
            };
            dvec2 p;
            if (shrineCandidate(ci, cj, 0x5A1E7, p) && inBox(i64vec3(static_cast<i64>(p.x), 0, static_cast<i64>(p.y)))) {
                const ShrineCell& c = shrineCell(ci, cj);
                if (c.valid) out.push_back(c.placement);
            }
            if (shrineCandidate(ci, cj, 0x5A1EA, p) && inBox(i64vec3(static_cast<i64>(p.x), 0, static_cast<i64>(p.y)))) {
                static const int dirs[8][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
                for (const auto& dd : dirs) {
                    i64 a, b;
                    if (!shrineChestHost(ci + dd[0], cj + dd[1], a, b) || a != ci || b != cj) continue;
                    const auto& chest = shrineChest(ci + dd[0], cj + dd[1]);
                    if (chest) out.push_back(chest->first);
                }
            }
        }
}

} // namespace vox
