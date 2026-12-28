// Portal shrines in the caves (D-H32) for the portal shrines of the player (D-P5, game/player/Shrines.hpp). One per cell of
// the planet (250 km) with land above it, the first one near the start. Each has a hall of its own on the net of passages:
// it is a wonder of the caves (Wonders.hpp), so the net, the trails, the search and the labels know it already.
//
// Everything is a pure function of the seed, cached per cell. Which cells of the wonders come into question is known from the
// map of the planet alone (caveShrineSpots); only near them, or when somebody asks by name, the ground is looked at, which
// builds the hydrology there (seconds: ask by name from a job). Names come from two word lists and a permutation of the
// cells, so a name leads to its cell without searching. Fixed partners: the cells with land in a shuffled order, two and two.
// Portal stones: in the hall on a table built in the way of the land shrine it leads to; at the other wonders and at
// places of offering (CavePlaces.cpp) those that lead to the shrine in the caves of that cell.
// Data: assets/caves.json "shrines".
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <numbers>
#include <numeric>
#include <stdexcept>

namespace vox {

namespace {
constexpr float PI = std::numbers::pi_v<float>;
constexpr float GATE = 6.0f;                                          // floor of the gate above the hall (voxels at 0.1 m)
constexpr float RING_Y = 104.0f, RING_R = 58.0f;                      // the floating ring
constexpr float TABLE = 0.6f;                                         // where the stone lies: share of the radius, towards +z
constexpr float INNER = 0.74f;                                        // even floor up to here
constexpr float STONES[5] = {0.21f, 0.79f, 1.21f, 1.5f, 1.79f};       // angles of the standing stones / pi
constexpr float STANDS = 0.6f;

float sq(float x) { return x * x; }
i64 wrapCell(i64 c, int n) { return ((c % n) + n) % n; }
i64 nearCell(i64 c, int n) { return c >= (n + 1) / 2 ? c - n : c; }
u64 cellKey(i64 ci, i64 cj) { return hash2(ci, cj, 0xCA5E5); }
dvec3 world(const Wonder& w, vec3 q) { return w.origin + dvec3(q.x * w.along.x - q.z * w.along.y, q.y, q.x * w.along.y + q.z * w.along.x); }
// Rotation of a model whose front (-z) shall look towards `dir`.
int facing(vec2 dir) { return std::abs(dir.y) > std::abs(dir.x) ? (dir.y < 0.0f ? 0 : 2) : (dir.x > 0.0f ? 1 : 3); }
} // namespace

void WorldGenerator::loadCaveShrines(const nlohmann::json& j) {
    CaveShrineSettings& s = caveShrines_;
    if (!planet_ || !j.value("enabled", true)) return;
    const float v = 1.0f / voxelSize_;
    auto range = [&](const char* key, float unit) { return vec2(j.at(key)[0].get<float>(), j.at(key)[1].get<float>()) * unit; };
    s.label = j.value("label", "Portalschrein (Höhle)"), s.prefix = j.value("prefix", "Schrein im ");
    s.first = j.at("names")[0].get<std::vector<std::string>>(), s.second = j.at("names")[1].get<std::vector<std::string>>();
    s.cells = std::max(2, static_cast<int>(std::lround(planet_->sizeMeters() / (j.value("cellKm", 250.0) * 1000.0))));
    s.candidates = j.value("candidates", 40), s.land = j.value("land", 40.0f);
    s.start = dvec2(range("start", v)), s.depth = range("depth", v), s.radius = range("radius", v), s.height = range("height", v);
    const u64 n2 = static_cast<u64>(s.cells) * s.cells;
    if (s.first.size() * s.second.size() < n2) throw std::runtime_error("caves.json shrines: not enough names");
    if (s.radius.x < 180.0f || s.height.x < 150.0f || s.radius.y + 300.0 > 0.25 * wonders_.cell) throw std::runtime_error("caves.json shrines: hall too small or too large");
    for (const auto& e : j.at("styles")) {
        ShrineHallStyle t;
        auto id = [&](const char* n) { return mats_.id(e.at(n).get<std::string>()); };
        t.name = e.at("name").get<std::string>(), t.mossy = e.value("mossy", 0.0f);
        t.stone = id("stone"), t.dark = id("dark"), t.light = id("light"), t.crystal = id("crystal"), t.glow = id("glow"), t.rune = id("rune"), t.lamp = id("lamp"), t.moss = id("moss");
        for (int k = 0; k < 3; ++k) {
            const std::string name = "cave_shrine_" + t.name + "_" + std::to_string(k + 1);
            if ((t.gates[k] = structures_.index(name)) < 0) throw std::runtime_error("caves.json shrines: unknown structure " + name);
        }
        for (const auto& b : e.value("biomes", nlohmann::json::array())) {
            const auto it = std::find_if(underground_.begin(), underground_.end(), [&](const UndergroundBiome& u) { return u.name == b.get<std::string>(); });
            if (it == underground_.end()) throw std::runtime_error("caves.json shrines: unknown underground biome " + b.get<std::string>());
            t.biomes.push_back(static_cast<int>(it - underground_.begin()));
        }
        s.styles.push_back(std::move(t));
    }
    if (s.styles.empty()) throw std::runtime_error("caves.json shrines: styles missing");
    s.offerings = j.value("offerings", 0.0f);
    for (size_t i = 0; i < placeKinds_.size(); ++i)
        if (placeKinds_[i].name == j.value("offering", std::string("offering"))) s.offering = static_cast<int>(i);
    const u64 h = hash2(static_cast<i64>(seed_), 0, 0xCA5E6);
    s.permB = h % n2, s.permA = 1 + (h >> 20) % (n2 - 1);
    while (std::gcd(s.permA, n2) != 1) s.permA = s.permA % n2 + 1;
    s.cell = planet_->sizeMeters() / s.cells / voxelSize_;
}

std::string WorldGenerator::caveShrineName(i64 ci, i64 cj) const {
    const auto& s = caveShrines_;
    const u64 n = static_cast<u64>(s.cells), k = static_cast<u64>(wrapCell(ci, s.cells)) + n * static_cast<u64>(wrapCell(cj, s.cells));
    const u64 p = (s.permA * k + s.permB) % (n * n);
    return s.prefix + s.first[p % s.first.size()] + s.second[p / s.first.size()];
}

// The first shrine lies around the start: that is a corner of four cells, it belongs to (0, 0).
dvec2 WorldGenerator::caveShrineSpot(i64 ci, i64 cj, int k) const {
    const auto& s = caveShrines_;
    const u64 h = hash3(wrapCell(ci, s.cells), wrapCell(cj, s.cells), k, static_cast<u64>(seed_) ^ 0xCA5E7);
    if (ci == 0 && cj == 0) {
        const double a = 0.05 + 1.47 * hashToFloat(h), r = glm::mix(s.start.x, s.start.y, static_cast<double>(k) / s.candidates);
        return dvec2(std::cos(a), std::sin(a)) * r;
    }
    return (dvec2(static_cast<double>(ci), static_cast<double>(cj)) + dvec2(0.05 + 0.9 * hashToFloat(h), 0.05 + 0.9 * hashToFloat(hashCombine(h, 1)))) * s.cell;
}

// Cells of the wonders in which the shrine may lie, the best first; asks the map of the planet only.
WorldGenerator::CaveShrineSpots WorldGenerator::caveShrineSpots(i64 ci, i64 cj) const {
    CaveShrineSpots out;
    for (int k = 0; k < caveShrines_.candidates && out.n < static_cast<int>(out.at.size()); ++k) {
        const dvec2 at = caveShrineSpot(ci, cj, k), p = planetPosition(at.x, at.y);
        if (planet_->elevationAt(p.x, p.y) < caveShrines_.land || chasms_.near(at.x, at.y, 6000.0 + wonders_.cell)) continue;
        const i64vec2 c(static_cast<i64>(std::floor(at.x / wonders_.cell)), static_cast<i64>(std::floor(at.y / wonders_.cell)));
        if (std::find(out.at.begin(), out.at.begin() + out.n, c) == out.at.begin() + out.n) out.at[static_cast<size_t>(out.n++)] = c;
    }
    return out;
}

const std::vector<std::pair<i64, i64>>& WorldGenerator::caveShrinePairs() const {
    std::call_once(caveShrineOnce_, [&] {
        const int n = caveShrines_.cells;
        std::vector<std::pair<u64, i64>> land;
        for (i64 k = 0; k < static_cast<i64>(n) * n; ++k)
            if (caveShrineSpots(nearCell(k % n, n), nearCell(k / n, n)).n > 0) land.push_back({hash2(k, 5, static_cast<u64>(seed_) ^ 0xCA5E8), k});
        std::sort(land.begin(), land.end());
        caveShrinePairs_.assign(static_cast<size_t>(n) * n, {-1, 0}); // partner, has land
        for (size_t i = 0; i < land.size(); ++i) {
            const size_t other = i ^ 1;
            caveShrinePairs_[static_cast<size_t>(land[i].second)] = {other < land.size() ? land[other].second : -1, 1};
        }
    });
    return caveShrinePairs_;
}

std::unique_ptr<WorldGenerator::WonderSite> WorldGenerator::buildShrineHall(i64 cx, i64 cz, u64 seed) const {
    const auto& set = caveShrines_;
    Rng rng(seed);
    for (int attempt = 0; attempt < 40; ++attempt) {
        auto site = std::make_unique<WonderSite>();
        Wonder& w = site->wonder;
        CaveForm& f = site->form;
        w.kind = Wonder::Kind::Shrine, w.seed = rng.next() >> 8;
        const dvec2 at = glm::floor((dvec2(static_cast<double>(cx), static_cast<double>(cz)) + dvec2(rng.range(0.25f, 0.75f), rng.range(0.25f, 0.75f))) * wonders_.cell);
        w.along = rng.chance(0.5f) ? vec2(1, 0) : vec2(0, 1);
        f.type = CaveForm::Type::RootHall, f.label = &set.label, f.wonder = true;
        f.a = std::floor(rng.range(set.radius.x, set.radius.y)), f.h = std::floor(rng.range(set.height.x, set.height.y));
        const float depth = rng.range(set.depth.x, set.depth.y);
        w.origin = f.origin = dvec3(at.x, 4.0 * std::floor((compose(sampleRaw(at.x, at.y), at.x, at.y, false).rawHeight - depth) / 4.0), at.y);
        f.dir = w.along;
        for (float& k : f.k) k = rng.uniform();
        f.seed = rng.next() >> 8;
        const double end = f.a + 150.0, far = 1.12 * f.a;
        const dvec3 dir(w.along.x, 0.0, w.along.y);
        f.port = w.origin + dir * end + dvec3(0, 5, 0), f.to = w.origin - dir * end + dvec3(0, 5, 0);
        const dvec3 reach(w.along.x > 0 ? end + 60.0 : far, 0.0, w.along.x > 0 ? far : end + 60.0);
        w.lo = f.lo = w.origin - reach - dvec3(0, 45, 0), w.hi = f.hi = w.origin + reach + dvec3(0, f.h + 50.0f, 0);
        int biome = 0;
        if (!wonderGround(w, biome)) continue;
        w.style = 0;
        for (size_t i = 0; i < set.styles.size(); ++i)
            if (std::find(set.styles[i].biomes.begin(), set.styles[i].biomes.end(), biome) != set.styles[i].biomes.end()) w.style = static_cast<int>(i);
        w.form = &f;
        return site;
    }
    return nullptr;
}

std::string WorldGenerator::nearestLandShrine(dvec3 p, std::string* style) const {
    std::string name;
    double best = 1e30;
    const double size = planet_->sizeMeters() / voxelSize_;
    for (const PortalShrinePlanInfo& i : portalShrinePlan()) {
        dvec2 d = glm::abs(i.at - dvec2(p.x, p.z));
        d = glm::min(d, dvec2(size) - d);
        if (const double l = glm::length(d); l < best) best = l, name = i.name, style ? void(*style = i.style) : void();
    }
    return name;
}

const WorldGenerator::CaveShrineCell& WorldGenerator::caveShrineCell(i64 ci, i64 cj) const {
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    const u64 key = cellKey(ci, cj);
    {
        std::lock_guard lock(caveShrineMutex_);
        if (auto it = caveShrineCells_.find(key); it != caveShrineCells_.end()) return *it->second;
    }
    auto cell = std::make_unique<CaveShrineCell>();
    const auto& set = caveShrines_;
    const int n = set.cells;
    const i64 number = wrapCell(ci, n) + n * wrapCell(cj, n);
    const i64 partner = caveShrinePairs()[static_cast<size_t>(number)].first;
    const CaveShrineSpots spots = caveShrineSpots(ci, cj);
    for (int k = 0; k < spots.n && !cell->site; ++k) {
        cell->at = spots.at[static_cast<size_t>(k)];
        cell->site = buildShrineHall(cell->at.x, cell->at.y, hash3(cell->at.x, k, cell->at.y, static_cast<u64>(seed_) ^ 0xCA5E9));
    }
    if (cell->site) {
        Wonder& w = cell->site->wonder;
        const ShrineHallStyle& style = set.styles[static_cast<size_t>(w.style)];
        PortalShrine& s = cell->shrine;
        const double v = 1.0 / voxelSize_;
        s.id = hash3(wrapCell(ci, n), 0xCA5E, wrapCell(cj, n), static_cast<u64>(seed_)) | 1;
        s.name = w.label = caveShrineName(ci, cj), s.style = style.name;
        s.sockets = 1 + static_cast<int>(hashCombine(w.seed, 2) % 3);
        const vec2 front = -w.along; // towards the passage at -x, its back to the other one
        const int turn = facing(front);
        s.yaw = static_cast<float>(turn) * 0.5f * PI;
        s.pos = w.origin + dvec3(0.0, GATE, 0.0);
        s.exit = world(w, {-6.9f / voxelSize_, 0.5f, 0.0f});
        const dvec2 ahead(front), right(-front.y, front.x);
        for (int i = 0; i < s.sockets; ++i) {
            const dvec2 q = (right * SHRINE_SOCKETS[i].x - ahead * SHRINE_SOCKETS[i].z) * v;
            s.socketPos.push_back(s.pos + dvec3(q.x, std::round(SHRINE_SOCKETS[i].y * v), q.y));
        }
        if (partner >= 0) s.link = caveShrineName(partner % n, partner / n);
        auto add = [&](int structure, int turn, dvec3 at, u64 salt) {
            w.stamps.push_back({structure, static_cast<int>(hashCombine(w.seed, salt) % structures_.get(structure).variants.size()), turn, i64vec3(glm::floor(at + 0.01))});
        };
        add(style.gates[s.sockets - 1], turn, w.origin, 3);
        std::string build;
        const std::string target = nearestLandShrine(w.origin, &build);
        for (const auto& t : portalShrines_.styles)
            if (!target.empty() && t.name == build) {
                const dvec3 at = world(w, {0.0f, 0.0f, TABLE * w.form->a});
                const vec2 to(w.along.y, -w.along.x); // -z of the hall: it looks to the middle
                add(t.stonePlace, facing(to), at, 4);
                const i64vec3 foot = w.stamps.back().anchor;
                const dvec2 lies = dvec2(foot.x, foot.z) + dvec2(to) * (SHRINE_STONE.z * v);
                cell->stone.id = hashCombine(s.id, 11) | 1, cell->stone.target = target;
                cell->stone.pos = dvec3(lies.x, static_cast<double>(foot.y) + std::round(SHRINE_STONE.y * v), lies.y);
            }
    }
    std::lock_guard lock(caveShrineMutex_);
    return *caveShrineCells_.emplace(key, std::move(cell)).first->second;
}

// The shrine as the wonder of a cell of theirs, null if there is none in it.
std::unique_ptr<WorldGenerator::WonderSite> WorldGenerator::shrineHallOf(i64 cx, i64 cz) const {
    if (caveShrines_.cell <= 0.0) return nullptr;
    const double c = wonders_.cell / caveShrines_.cell;
    for (i64 cj = static_cast<i64>(std::floor(cz * c)); cj <= static_cast<i64>(std::floor((cz + 1) * c)); ++cj)
        for (i64 ci = static_cast<i64>(std::floor(cx * c)); ci <= static_cast<i64>(std::floor((cx + 1) * c)); ++ci) {
            const CaveShrineSpots spots = caveShrineSpots(ci, cj);
            if (std::find(spots.at.begin(), spots.at.begin() + spots.n, i64vec2(cx, cz)) == spots.at.begin() + spots.n) continue;
            const CaveShrineCell& s = caveShrineCell(ci, cj);
            if (!s.site || s.at != i64vec2(cx, cz)) continue;
            auto copy = std::make_unique<WonderSite>(*s.site);
            copy->wonder.form = &copy->form;
            return copy;
        }
    return nullptr;
}

void WorldGenerator::caveShrinesNear(dvec3 center, double radius, std::vector<PortalShrine>& out) const {
    if (caveShrines_.cell <= 0.0) return;
    const dvec2 lo = glm::floor((dvec2(center.x, center.z) - radius) / caveShrines_.cell), hi = glm::floor((dvec2(center.x, center.z) + radius) / caveShrines_.cell);
    for (i64 cj = static_cast<i64>(lo.y); cj <= static_cast<i64>(hi.y); ++cj)
        for (i64 ci = static_cast<i64>(lo.x); ci <= static_cast<i64>(hi.x); ++ci) {
            const CaveShrineSpots spots = caveShrineSpots(ci, cj);
            bool close = false;
            for (int k = 0; k < spots.n; ++k) {
                const dvec2 lo(dvec2(spots.at[static_cast<size_t>(k)]) * wonders_.cell), p(center.x, center.z);
                close = close || glm::length(p - glm::clamp(p, lo, lo + wonders_.cell)) <= radius;
            }
            if (!close) continue;
            if (const CaveShrineCell& c = caveShrineCell(ci, cj); c.site && glm::length(c.shrine.pos - center) <= radius) out.push_back(c.shrine);
        }
}

bool WorldGenerator::isCaveShrine(const std::string& name) const {
    const auto& s = caveShrines_;
    if (s.cell <= 0.0 || name.rfind(s.prefix, 0) != 0) return false;
    const auto& pairs = caveShrinePairs();
    for (i64 k = 0; k < static_cast<i64>(pairs.size()); ++k)
        if (pairs[static_cast<size_t>(k)].second && caveShrineName(k % s.cells, k / s.cells) == name) return true;
    return false;
}

std::optional<WorldGenerator::PortalShrine> WorldGenerator::caveShrineByName(const std::string& name) const {
    if (!isCaveShrine(name)) return std::nullopt;
    const int n = caveShrines_.cells;
    for (i64 k = 0; k < static_cast<i64>(n) * n; ++k)
        if (caveShrineName(k % n, k / n) == name)
            if (const CaveShrineCell& c = caveShrineCell(nearCell(k % n, n), nearCell(k / n, n)); c.site) return c.shrine;
    return std::nullopt;
}

// Where a stone from this place leads: to the shrine in the caves of its cell, else to the nearest one on land.
std::string WorldGenerator::caveStoneTarget(dvec3 p, bool land) const {
    const i64 ci = static_cast<i64>(std::floor(p.x / caveShrines_.cell)), cj = static_cast<i64>(std::floor(p.z / caveShrines_.cell));
    return !land && caveShrineSpots(ci, cj).n > 0 ? caveShrineName(ci, cj) : nearestLandShrine(p);
}

// The game asks for the stones around the player in every frame: each is worked out once. A place of offering counts from
// the moment its cave is made (asking for it would lay out hundreds of places at once).
void WorldGenerator::caveStonesNear(dvec3 center, double radius, std::vector<PortalStone>& out) const {
    if (caveShrines_.cell <= 0.0) return;
    auto known = [&](u64 id, auto&& find) {
        {
            std::lock_guard lock(caveStoneMutex_);
            if (const auto it = caveStones_.find(id); it != caveStones_.end()) {
                if (!it->second.target.empty() && glm::length(it->second.pos - center) <= radius) out.push_back(it->second);
                return;
            }
        }
        PortalStone s = find();
        s.id = id;
        if (!s.target.empty() && glm::length(s.pos - center) <= radius) out.push_back(s);
        std::lock_guard lock(caveStoneMutex_);
        caveStones_.emplace(id, std::move(s));
    };
    std::vector<const Wonder*> wonders;
    wondersNear(center - radius, center + radius, wonders);
    for (const Wonder* w : wonders) {
        dvec3 at;
        switch (w->kind) {
        case Wonder::Kind::Shrine: {
            const CaveShrineCell& c = caveShrineCell(static_cast<i64>(std::floor(w->origin.x / caveShrines_.cell)), static_cast<i64>(std::floor(w->origin.z / caveShrines_.cell)));
            if (c.site && !c.stone.target.empty() && glm::length(c.stone.pos - center) <= radius) out.push_back(c.stone);
            continue;
        }
        case Wonder::Kind::Bridge: at = world(*w, {w->gap + 18.0f, 0.0f, 62.0f}); break; // forecourt of the gate, behind the bowl of coals
        case Wonder::Kind::RootHeart: at = rootHeartSpot(*w, 0.93f); break;              // just before the door
        case Wonder::Kind::MirrorLake: at = mirrorLakeStone(*w); break;                  // between the roots of the tree
        case Wonder::Kind::TitanHand: at = titanHandSpot(*w, 1.0f); break;               // in the garden
        case Wonder::Kind::Forge: at = forgeStone(*w); break;                            // beside the great anvil
        }
        known(hashCombine(w->seed, 0x570E) | 1, [&] { return PortalStone{0, at, caveStoneTarget(at, false)}; });
    }
    if (caveShrines_.offering < 0 || caveShrines_.offerings <= 0.0f) return;
    std::vector<const CavePlace*> places;
    {
        const dvec3 r(std::min(radius, 40.0 / voxelSize_)); // the places are many: only those near
        const i64vec3 a(glm::floor((center - r) / placeCell_[0])), b(glm::floor((center + r) / placeCell_[0]));
        std::lock_guard lock(placeMutex_);
        for (i64 z = a.z; z <= b.z; ++z)
            for (i64 y = a.y; y <= b.y; ++y)
                for (i64 x = a.x; x <= b.x; ++x)
                    if (const auto it = cavePlaces_.find(hash3(x, y, z, 0x7ACEull)); it != cavePlaces_.end() && it->second->kind == &placeKinds_[static_cast<size_t>(caveShrines_.offering)]) places.push_back(it->second.get());
    }
    for (const CavePlace* p : places) {
        if (p->state != CavePlaceKind::LEFT && p->state != CavePlaceKind::FRESH) continue;
        const u64 h = hashCombine(p->seed, 0x570F);
        if (hashToFloat(h) >= caveShrines_.offerings) continue;
        known(hashCombine(h, 2) | 1, [&]() -> PortalStone {
            for (int k = 0; k < 8; ++k) { // on even ground beside the gifts
                const float a = 2.0f * PI * (hashToFloat(hashCombine(h, 1)) + 0.125f * static_cast<float>(k));
                const dvec3 at = p->pos + dvec3(std::cos(a), 0.0, std::sin(a)) * (0.95 / voxelSize_);
                const double y = caveFloorAt(at, 3, 3, 8);
                bool clear = y > -1e29;
                for (const CavePlace::Item& i : p->items) clear = clear && (&i == &p->items[0] || glm::length(dvec2(i.at.anchor.x - at.x, i.at.anchor.z - at.z)) > i.radius + 2.0);
                if (clear) return {0, dvec3(at.x, y, at.z), caveStoneTarget(at, hashToFloat(hashCombine(h, 3)) < 0.4f)};
            }
            return {};
        });
    }
}

// The hall: even floor with a circle of runes and paved ways from both passages, five standing stones, crystals at the
// walls, above the gate a broken ring of stones that floats around a glowing core. Frame: x towards the passages, front of
// the gate at -x, the table with the stone at +z.
void drawShrineHall(MaterialId* ws, int level, i64vec3 origin, const Wonder& w, const ShrineHallStyle& m, const MaterialRegistry& mats) {
    constexpr int N = CHUNK_SIZE;
    const CaveForm& f = *w.form;
    const float step = static_cast<float>(1 << level), half = 0.5f * N * step;
    const vec3 center = w.local(dvec3(origin) + dvec3(half));
    if (std::abs(center.y - 0.5f * f.h) > 0.5f * f.h + half + 12.0f || std::abs(center.x) > f.a + 60.0f + half || std::abs(center.z) > 1.1f * f.a + half) return;
    const u64 seed = w.seed;
    auto rnd = [&](i64 a, i64 b) { return hashToFloat(hash2(a, b, seed)); };
    // Coursed blocks.
    auto stone = [&](float u, float y) {
        const float row = std::floor(y / 6.0f), col = std::floor((u + 5.0f * rnd(static_cast<i64>(row), 1)) / 10.0f), r = rnd(static_cast<i64>(col) * 37 + 5, static_cast<i64>(row));
        return r < 0.2f ? m.dark : r > 0.9f ? m.light : m.stone;
    };
    struct Spike { vec3 at, dir; float len, r; };
    thread_local std::vector<Spike> spikes;
    spikes.clear();
    for (int c = 0; c < 9; ++c) { // clusters at the foot of the wall, clear of the passages
        const float a = PI * (static_cast<float>(c < 5 ? c : c - 5) * (c < 5 ? 0.155f : 0.2f) + (c < 5 ? 0.19f : 1.2f)) + 0.12f * (rnd(c, 11) - 0.5f);
        const float d = 0.9f * hallRadius(f, a);
        for (int i = 0; i < 6; ++i) {
            const float b = 2.0f * PI * rnd(c * 8 + i, 12), off = i ? 9.0f + 9.0f * rnd(c * 8 + i, 13) : 0.0f, lean = i ? 0.35f + 0.35f * rnd(c * 8 + i, 14) : 0.2f;
            const vec3 at(std::cos(a) * d + std::cos(b) * off, -4.0f, std::sin(a) * d + std::sin(b) * off);
            const vec3 dir = glm::normalize(vec3(-std::cos(a) * 0.25f + std::cos(b) * lean, 1.0f, -std::sin(a) * 0.25f + std::sin(b) * lean));
            spikes.push_back({at, dir, (i ? 16.0f + 18.0f * rnd(c * 8 + i, 15) : 40.0f + 24.0f * rnd(c, 15)), i ? 3.0f + 2.0f * rnd(c * 8 + i, 16) : 6.5f});
        }
    }
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            const vec3 foot = w.local(dvec3(origin) + (dvec3(x, 0, z) + 0.5) * static_cast<double>(step));
            const float d = std::sqrt(sq(foot.x) + sq(foot.z)), ang = std::atan2(foot.z, foot.x), wall = d / (hallRadius(f, ang) - 12.0f);
            const bool way = std::abs(foot.z) < 13.0f && std::abs(foot.x) > 40.0f && std::abs(foot.x) < f.a + 40.0f; // paved
            if (wall > 1.0f && !way) continue;
            const float even = INNER * f.a;
            for (int y = 0; y < N; ++y) {
                const vec3 p(foot.x, foot.y + static_cast<float>(y) * step, foot.z);
                if (p.y < -12.0f || p.y > f.h) continue;
                MaterialId& v = ws[voxelIndex(x, y, z)];
                if (p.y < 0.0f) { // floor
                    if (d < even && (v == AIR || mats.isPlant(v) || mats.isLiquid(v))) v = m.dark;
                    if (v == AIR || p.y < -std::max(1.0f, step)) continue;
                    if (way) {
                        const float slab = std::floor(p.x / 14.0f), gap = p.x - slab * 14.0f, r = rnd(static_cast<i64>(slab), p.z > 0.0f ? 21 : 20);
                        const float worn = glm::smoothstep(0.7f * f.a, f.a + 60.0f, std::abs(p.x));
                        if (r < 0.06f + 0.6f * worn) continue;
                        if (std::abs(p.z) < 0.8f || gap < 1.0f) v = m.dark;
                        else if (std::abs(std::abs(p.z) - 6.5f) < 1.0f && std::abs(gap - 7.5f) < 3.0f && r > 0.7f) v = m.rune;
                        else v = r > 0.5f ? m.stone : m.light;
                        continue;
                    }
                    if (d > even) continue;
                    const float worn = valueNoise3(vec3(p.x * 0.05f, 0.5f, p.z * 0.05f), seed + 31);
                    const float turn = (ang / PI + 1.0f) * 18.0f, part = turn - std::floor(turn); // the circle has 36 signs
                    if (std::abs(d - 96.0f) < 1.1f || std::abs(d - 116.0f) < 1.1f) v = worn > 0.45f ? m.dark : m.rune;
                    else if (d > 98.0f && d < 114.0f) {
                        const u64 sign = hash2(static_cast<i64>(std::floor(turn)), 22, seed);
                        const int gx = static_cast<int>(part * 7.0f), gy = static_cast<int>((d - 99.0f) / 3.0f);
                        v = gx >= 2 && gx <= 4 && gy < 5 && ((sign >> (gy * 3 + gx - 2)) & 1) ? m.rune : m.stone;
                    } else if (d < 118.0f) v = stone(p.x + 400.0f, p.z + 400.0f);
                    else if (worn > 0.3f && m.mossy > 0.0f && rnd(static_cast<i64>(p.x) * 91, static_cast<i64>(p.z)) < m.mossy) v = m.moss;
                    continue;
                }
                // Nothing of the cave grows into the hall; at its edge the ground rises.
                if (v != AIR && ((way && p.y < 24.0f) || (d < even && sq(d / even) + sq(p.y / (0.86f * f.h)) < 1.0f)) && (d < 0.62f * f.a || p.y >= 14.0f * glm::smoothstep(0.62f, 0.8f, d / f.a) || way)) v = AIR;
                // Standing stones, bent towards the gate.
                if (d > 100.0f && p.y < 92.0f)
                    for (int i = 0; i < 5; ++i) {
                        const float a = STONES[i] * PI, h = 58.0f + 30.0f * rnd(i, 41);
                        const vec2 c(std::cos(a), std::sin(a));
                        const float out = p.x * c.x + p.z * c.y - STANDS * f.a - 0.02f * f.a + sq(p.y / 92.0f) * 20.0f, side = -p.x * c.y + p.z * c.x;
                        const float taper = 1.0f - 0.35f * p.y / h, worn = 0.9f * valueNoise3(p * 0.16f, seed + 40);
                        if (std::abs(out) > 7.0f * taper + worn || std::abs(side) > 10.0f * taper + worn || p.y > h + 0.5f * side + 3.0f * worn) continue;
                        v = stone(side + 90.0f, p.y);
                        const float line = p.y - 12.0f - 13.0f * std::floor((p.y - 12.0f) / 13.0f);
                        if (out < -7.0f * taper + 1.5f + 0.5f * step && p.y > 12.0f && p.y < h - 9.0f && std::abs(side) < 3.0f && line < 10.0f) {
                            const u64 sign = hash2(i, static_cast<i64>(p.y - 12.0f) / 13, seed + 42);
                            const int gx = static_cast<int>(std::floor((side + 3.0f) / 2.0f)), gy = static_cast<int>(line / 2.0f);
                            if (gx == 1 ? gy == 2 || (sign >> gy & 1) : (sign >> (gy + 5) & 1)) v = m.rune;
                        } else if (m.mossy > 0.0f && p.y > h - 6.0f && valueNoise3(p * 0.2f, seed + 43) > 0.6f - m.mossy) v = m.moss;
                        break;
                    }
                // Four lights around the steps of the gate.
                if (p.y < 40.0f && std::abs(std::abs(p.x) - 58.0f) < 6.0f && std::abs(std::abs(p.z) - 44.0f) < 6.0f) {
                    const float px = std::abs(std::abs(p.x) - 58.0f), pz = std::abs(std::abs(p.z) - 44.0f), r = std::max(px, pz), wide = std::max(p.y < 4.0f ? 5.0f : p.y < 24.0f ? 2.6f : 4.0f, 0.5f * step);
                    if (p.y < 27.0f && r < wide) v = p.y >= 4.0f && p.y < 24.0f ? stone(p.x + p.z + 300.0f, p.y) : m.dark;
                    else if ((px + pz) / 3.4f + std::abs(p.y - 33.0f) / 6.5f < 1.0f + 0.1f * (step - 1.0f)) v = std::abs(p.y - 33.0f) < 2.6f ? m.lamp : m.crystal;
                }
                // Ring of seven pieces, each hanging a little askew.
                if (d > RING_R - 14.0f && d < RING_R + 14.0f && std::abs(p.y - RING_Y) < 22.0f) {
                    const float part = (ang / PI + 1.0f) * 3.5f + rnd(1, 51), k = std::floor(part), u = part - k - 0.5f;
                    const i64 id = static_cast<i64>(k) % 7;
                    const float gap = 0.06f + 0.05f * rnd(id, 52), tilt = 16.0f * (rnd(id, 53) - 0.5f), lift = 13.0f * (rnd(id, 54) - 0.5f);
                    const float r = d - RING_R - 6.0f * (rnd(id, 55) - 0.5f), h = p.y - RING_Y - lift - tilt * u, worn = 1.1f * valueNoise3(p * 0.15f, seed + 50);
                    if (std::abs(u) < 0.5f - gap - 0.012f * worn && std::abs(r) < std::max(4.6f + worn, 0.6f * step) && std::abs(h) < std::max(6.4f + worn, 0.6f * step)) {
                        v = stone(ang * RING_R + 200.0f, h + 60.0f);
                        if (r < -4.0f + worn * 0.5f + 0.3f * step && std::abs(h) < 3.0f && (static_cast<int>(std::floor((u + 0.5f) * 18.0f)) & 1)) v = m.rune; // inside
                        if (h < -5.0f && std::abs(r) < 1.6f) v = m.glow;                                                                                // below
                    } else if (level == 0 && std::abs(u) >= 0.5f - gap && std::abs(r) < 7.0f && std::abs(h) < 8.0f && hashToFloat(hash3(static_cast<i64>(std::floor(p.x / 2.0f)), static_cast<i64>(std::floor(p.y / 2.0f)), static_cast<i64>(std::floor(p.z / 2.0f)), seed)) < 0.035f)
                        v = m.stone; // crumbs between them
                }
                // The core.
                const float core = (std::abs(p.x) + std::abs(p.z)) / 6.0f + std::abs(p.y - RING_Y) / 13.0f;
                if (core < 1.0f + 0.08f * (step - 1.0f)) v = std::abs(p.y - RING_Y) < 3.6f + 0.5f * step ? m.lamp : m.crystal; // lit from its middle
                if (v != AIR || d < 0.7f * f.a || p.y > 80.0f) continue;
                for (const Spike& s : spikes) {
                    const vec3 q = p - s.at;
                    const float t = glm::dot(q, s.dir);
                    if (t < 0.0f || t > s.len) continue;
                    const float r = std::max(s.r * std::min(1.0f, (s.len - t) / (2.6f * s.r)), 0.5f * step);
                    const vec3 e = glm::abs(q - s.dir * t);
                    if (std::max({e.x, e.z, (e.x + e.z) * 0.72f}) < r) { v = m.crystal; break; }
                }
            }
        }
}

} // namespace vox
