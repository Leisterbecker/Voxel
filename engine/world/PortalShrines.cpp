// Portal shrines on land (D-G39) for the portal shrines of the player (D-P5, game/player/Shrines.hpp): one shrine per
// planet cell of about 200 km where there is land, the primal pair start <-> north, shrines at the extremes of the
// planet (coldest, driest, highest ...), a fixed partner for each and one find spot with the stone to another shrine.
// Data in assets/worldgen.json -> "shrines"; the sunken ones are in UnderwaterShrines.cpp (D-U9).
//
// Two steps, both pure functions of the seed:
//  1. The plan (planPortalShrines, once at the start, planet map only): which cell has a shrine, roughly where, its
//     style by climate, name, partner, and whose stone lies near it.
//  2. The place (buildShrinePoi, when somebody comes near or asks by name): a point of interest like any other
//     (D-G36: levelled ground, rubble, path, clear of trees) that looks for a good spot around the planned point.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "world/Planet.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <numeric>
#include <stdexcept>
#include <unordered_set>

namespace vox {

namespace {
constexpr double PI = 3.14159265358979;
constexpr double TRY_REACH = 3000.0; // m: farthest second choice from the planned point (it may lie in a large lake)
i64 wrapCell(i64 c, int n) { return ((c % n) + n) % n; }
i64 nearCell(i64 c, int n) { return c >= (n + 1) / 2 ? c - n : c; } // representative nearest to the world origin
vec2 range2(const nlohmann::json& j, const char* key, vec2 fallback) {
    return j.contains(key) ? vec2(j[key][0].get<float>(), j[key][1].get<float>()) : fallback;
}
} // namespace

// Reads worldgen.json "shrines" (before the points of interest, which use its cell size and structures).
void WorldGenerator::loadPortalShrines(const nlohmann::json& j) {
    ShrinePlan& s = portalShrines_;
    if (!planet_ || !j.value("enabled", true)) return;
    s.cells = std::max(3, static_cast<int>(std::lround(planet_->sizeMeters() / (j.value("cellKm", 200.0) * 1000.0))));
    s.cell = planet_->sizeMeters() / s.cells / voxelSize_;
    s.config = std::make_shared<const nlohmann::json>(j);
    for (const auto& t : j.at("styles")) {
        ShrineStyle st;
        st.name = t.at("name").get<std::string>();
        st.temperature = range2(t, "temperature", vec2(-1e9f, 1e9f));
        st.precipitation = range2(t, "precipitation", vec2(-1e9f, 1e9f));
        st.elevation = range2(t, "elevation", vec2(-1e9f, 1e9f));
        for (int k = 0; k < 3; ++k) {
            const std::string id = t.at("gates").at(k).get<std::string>();
            if ((st.gates[k] = structures_.index(id)) < 0) throw std::runtime_error("worldgen.json: shrines: unknown structure " + id);
        }
        const std::string cache = t.at("stonePlace").get<std::string>();
        if ((st.stonePlace = structures_.index(cache)) < 0) throw std::runtime_error("worldgen.json: shrines: unknown structure " + cache);
        st.floor = t.value("floor", 0.6f);
        st.exit = t.value("exit", 5.0f);
        for (const auto& w : t.at("names")) st.names.push_back(w.get<std::string>());
        s.styles.push_back(std::move(st));
    }
    if (s.styles.empty()) throw std::runtime_error("worldgen.json: shrines needs styles");
}

void WorldGenerator::planPortalShrines() {
    ShrinePlan& s = portalShrines_;
    if (!s.config) return;
    const auto& j = *s.config;
    const int n = s.cells;
    const u64 seed = static_cast<u64>(seed_) ^ 0x5A1F0;
    s.sites.assign(static_cast<size_t>(n) * n, ShrineSitePlan{});
    const double size = planet_->sizeMeters();
    const auto apartKm = [&](dvec2 a, dvec2 b) { // world meters, across the seam of the torus
        dvec2 d = glm::abs(a - b);
        d = glm::min(d, dvec2(size) - d);
        return glm::length(d) / 1000.0;
    };
    struct Candidate {
        int cell;
        dvec2 at; // world meters
        PlanetMap::ClimateSample c;
        float coast, isles;
    };
    const auto look = [&](int cell, dvec2 at) {
        const dvec2 p = planetPosition(at.x / voxelSize_, at.y / voxelSize_);
        Candidate k{cell, at, planet_->climateAt(p.x, p.y), -planet_->coastDistanceKm(p.x, p.y), planet_->islesAt(p.x, p.y)};
        k.c.elevation = planet_->elevationAt(p.x, p.y);
        return k;
    };
    const vec2 elevation = range2(j, "elevation", vec2(12, 2600));
    const float coastKm = j.value("coastKm", 3.0f);
    const int tries = j.value("candidates", 24);
    const double cellM = size / n;
    std::vector<Candidate> all;
    for (int cz = 0; cz < n; ++cz)
        for (int cx = 0; cx < n; ++cx)
            for (int k = 0; k < tries; ++k) {
                const u64 h = hash3(cx, cz, k, seed);
                const dvec2 f(0.03 + 0.94 * hashToFloat(h), 0.03 + 0.94 * hashToFloat(hashCombine(h, 1)));
                const Candidate q = look(cx + cz * n, (dvec2(nearCell(cx, n), nearCell(cz, n)) + f) * cellM);
                const bool isle = q.isles > 0.35f && q.coast > 0.4f && q.c.elevation > 8.0f;
                if (q.c.elevation >= elevation.x && q.c.elevation <= elevation.y && (q.coast >= coastKm || isle)) all.push_back(q);
            }

    std::vector<const Candidate*> chosen(s.sites.size(), nullptr);
    std::vector<int> order; // cells in the order they got their shrine
    const double apart = j.value("apartKm", 100.0);
    const auto roomFor = [&](const Candidate& q) {
        if (chosen[q.cell]) return false;
        for (const int o : order)
            if (apartKm(chosen[o]->at, q.at) < apart) return false;
        return true;
    };
    const auto choose = [&](const Candidate& q) { chosen[q.cell] = &q, order.push_back(q.cell); };

    // The primal pair: near the start, and the nearest land of ice to the north of it.
    const vec2 near = range2(j, "startDistance", vec2(500, 1000));
    const u64 hs = hash2(0, 0, seed ^ 0x57A);
    const double a = glm::radians(18.0 + 54.0 * hashToFloat(hs)), r = near.x + (near.y - near.x) * hashToFloat(hashCombine(hs, 1));
    const Candidate start = look(0, dvec2(std::cos(a), std::sin(a)) * r); // the cell (0, 0) lies south-east of the origin
    choose(start);
    const float ice = j.value("northTemperature", -5.0f);
    const Candidate* north = nullptr;
    double best = 1e30;
    for (const Candidate& q : all) {
        if (q.c.tempMean > ice || q.at.y > -200e3 || q.c.elevation > 1200.0f) continue;
        const double score = glm::length(q.at) + std::abs(q.at.x) * 0.7;
        if (score < best && roomFor(q)) best = score, north = &q;
    }
    if (north) choose(*north);

    // The ends of the world: the best land for each rule.
    for (const auto& key : j.value("extremes", nlohmann::json::array())) {
        const std::string what = key.get<std::string>();
        const Candidate* top = nullptr;
        float most = -1e30f;
        for (const Candidate& q : all) {
            float v;
            if (what == "coldest") v = -q.c.tempMean;
            else if (what == "highest") v = q.c.elevation;
            else if (what == "desert") v = q.c.tempMean > 18.0f ? -q.c.precip : -1e30f;
            else if (what == "rainforest") v = q.c.tempMean > 21.0f ? q.c.precip : -1e30f;
            else if (what == "islands") v = q.c.tempMean > 20.0f ? q.isles * 10.0f - q.coast : -1e30f;
            else throw std::runtime_error("worldgen.json: shrines: unknown extreme " + what);
            if (v > most && roomFor(q)) most = v, top = &q;
        }
        if (top) choose(*top);
    }
    // One in every other cell with land, in hashed order, so that no side of the map is preferred.
    std::vector<int> cells(s.sites.size());
    std::iota(cells.begin(), cells.end(), 0);
    std::sort(cells.begin(), cells.end(), [&](int x, int y) { return hash2(x, 1, seed) < hash2(y, 1, seed); });
    std::vector<size_t> first(s.sites.size() + 1, all.size());
    for (size_t i = all.size(); i-- > 0;) first[all[i].cell] = i;
    for (const int cell : cells)
        for (size_t i = first[cell]; i < all.size() && all[i].cell == cell; ++i)
            if (roomFor(all[i])) {
                choose(all[i]);
                break;
            }

    // Style, name, sockets.
    std::unordered_set<std::string> used;
    std::vector<std::string> ends;
    for (const auto& w : j.at("places")) ends.push_back(w.get<std::string>());
    const std::string prefix = j.value("prefix", std::string("Schrein am "));
    for (const int cell : order) {
        const Candidate& q = *chosen[cell];
        ShrineSitePlan& p = s.sites[cell];
        const u64 h = hash2(cell, 2, seed);
        p.valid = true;
        p.id = h | 1;
        p.at = q.at / static_cast<double>(voxelSize_) - dvec2(nearCell(cell % n, n), nearCell(cell / n, n)) * s.cell;
        const auto in = [](vec2 w, float v) { return v >= w.x && v < w.y; };
        p.style = static_cast<int>(s.styles.size()) - 1;
        for (size_t t = s.styles.size(); t-- > 0;) // the first that fits
            if (const ShrineStyle& st = s.styles[t]; in(st.temperature, q.c.tempMean) && in(st.precipitation, q.c.precip) && in(st.elevation, q.c.elevation))
                p.style = static_cast<int>(t);
        p.sockets = 1 + static_cast<int>(hashCombine(h, 3) % 3);
        const auto& names = s.styles[p.style].names;
        for (u64 k = 0;; ++k) {
            const u64 hn = hash3(cell, 4, static_cast<i64>(k), seed);
            p.name = prefix + names[hn % names.size()] + ends[hashCombine(hn, 1) % ends.size()];
            if (k > 400) p.name += " " + std::to_string(cell);
            if (used.insert(p.name).second) break;
        }
        s.byName.emplace(p.name, cell);
    }

    // Fixed partners: the primal pair, then each with one of another climate some hundred kilometres away.
    const auto join = [&](int x, int y, bool primal) {
        s.sites[x].link = y, s.sites[y].link = x;
        s.sites[x].primal = s.sites[y].primal = primal;
    };
    if (north) {
        join(start.cell, north->cell, true);
        for (const int c : {start.cell, north->cell}) s.sites[c].sockets = std::max(s.sites[c].sockets, 2);
    }
    const vec2 linkKm = range2(j, "linkKm", vec2(300, 1400));
    for (const int x : order) {
        if (s.sites[x].link >= 0) continue;
        int partner = -1;
        double low = 1e30;
        for (const int y : order) {
            if (y == x || s.sites[y].link >= 0) continue;
            const double d = apartKm(chosen[x]->at, chosen[y]->at);
            if (d < linkKm.x) continue;
            const double score = d + (d > linkKm.y ? 2000.0 : 0.0) + (s.sites[x].style == s.sites[y].style ? 700.0 : 0.0) + 500.0 * hashToFloat(hash3(x, y, 5, seed));
            if (score < low) low = score, partner = y;
        }
        if (partner >= 0) join(x, partner, false);
    }

    // The chain: near every shrine lies the stone of exactly one other. In the north the one for the warm south, near
    // the start the one for a neighbour, elsewhere the one for the nearest shrine whose stone has no place yet.
    std::vector<int> hostOf(s.sites.size(), -1);
    const auto lay = [&](int host, int target) { s.sites[host].stoneFor = target, hostOf[target] = host; };
    const float warm = j.value("southTemperature", 18.0f);
    if (north) {
        int south = -1;
        double low = 1e30;
        for (const int y : order)
            if (chosen[y]->c.tempMean >= warm && glm::length(chosen[y]->at) < low) low = glm::length(chosen[y]->at), south = y;
        if (south >= 0) lay(north->cell, south);
    }
    for (const int host : order) {
        if (s.sites[host].stoneFor >= 0) continue;
        int target = -1;
        double low = 1e30;
        for (const int y : order) {
            if (y == host || hostOf[y] >= 0 || s.sites[host].link == y) continue;
            const double d = apartKm(chosen[host]->at, chosen[y]->at) * (0.8 + 0.6 * hashToFloat(hash3(host, y, 6, seed)));
            if (d < low) low = d, target = y;
        }
        if (target >= 0) lay(host, target);
    }
    // The last ones got what was left, far away: exchange stones where that makes both ways shorter together.
    const auto way = [&](int host, int target) {
        const double d = apartKm(chosen[host]->at, chosen[target]->at);
        return host == target || s.sites[host].link == target ? 1e12 : d * d;
    };
    for (int pass = 0; pass < 4; ++pass)
        for (const int x : order)
            for (const int y : order) {
                const int a = s.sites[x].stoneFor, b = s.sites[y].stoneFor;
                if (x == y || a < 0 || b < 0 || s.sites[x].primal || s.sites[y].primal) continue;
                if (way(x, b) + way(y, a) < way(x, a) + way(y, b)) lay(x, b), lay(y, a);
            }
    // Where the find spot lies: some hundred meters from the shrine.
    const vec2 walk = range2(j, "stoneDistance", vec2(350, 1600));
    for (const int cell : order) {
        ShrineSitePlan& p = s.sites[cell];
        const u64 h = hash2(cell, 7, seed);
        for (int k = 0; k < 32; ++k) {
            const u64 hk = hashCombine(h, static_cast<u64>(k));
            const double b = 2.0 * PI * hashToFloat(hk), d = (walk.x + (walk.y - walk.x) * hashToFloat(hashCombine(hk, 1))) / voxelSize_;
            const dvec2 at = p.at + dvec2(std::cos(b), std::sin(b)) * d;
            const double edge = 100.0 / voxelSize_;
            if (std::min(at.x, at.y) < edge || std::max(at.x, at.y) > s.cell - edge) continue;
            p.stoneAt = at;
            break;
        }
    }
    log::info("Portal shrines: {} on land in {} cells of {:.0f} km, primal pair {} - {}", order.size(), n * n, cellM / 1000.0, s.sites[start.cell].name,
              north ? s.sites[north->cell].name : std::string("none"));
}

const WorldGenerator::ShrineSitePlan& WorldGenerator::shrineSitePlan(i64 cx, i64 cz) const {
    const int n = portalShrines_.cells;
    return portalShrines_.sites[static_cast<size_t>(wrapCell(cx, n) + wrapCell(cz, n) * n)];
}

// The planned point of a shrine (d.shrine 1) or find spot (2) in this cell; false if there is none.
bool WorldGenerator::shrineStart(const PoiDef& d, i64 cx, i64 cz, dvec2& at) const {
    if (portalShrines_.sites.empty()) return false;
    const ShrineSitePlan& p = shrineSitePlan(cx, cz);
    if (!p.valid || (d.shrine == 2 && (p.stoneFor < 0 || p.stoneAt.x < 0.0))) return false;
    at = dvec2(static_cast<double>(cx), static_cast<double>(cz)) * portalShrines_.cell + (d.shrine == 2 ? p.stoneAt : p.at);
    return true;
}

// The general rules of a place (water, slope, distance to others) can reject a spot, but a planned shrine has to stand
// somewhere: several spots around the planned point, less demanding each time.
WorldGenerator::Poi WorldGenerator::buildShrinePoi(const PoiDef& def, int type, i64 cx, i64 cz) const {
    dvec2 at;
    if (!shrineStart(def, cx, cz, at)) return {};
    const ShrineSitePlan& plan = shrineSitePlan(cx, cz);
    const u64 h = hashCombine(plan.id, static_cast<u64>(def.shrine));
    PoiDef d = def;
    if (def.shrine == 1) {
        d.structures = {portalShrines_.styles[plan.style].gates[plan.sockets - 1]};
    } else {
        // Built like the shrine it leads to, and looking its way.
        const ShrineSitePlan& target = portalShrines_.sites[plan.stoneFor];
        const int n = portalShrines_.cells;
        d.structures = {portalShrines_.styles[target.style].stonePlace};
        const i64 tx = plan.stoneFor % n, tz = plan.stoneFor / n;
        dvec2 to = (dvec2(static_cast<double>(tx - wrapCell(cx, n)), static_cast<double>(tz - wrapCell(cz, n)))) * portalShrines_.cell + target.at - plan.stoneAt;
        const double turn = portalShrines_.cell * n;
        to -= glm::round(to / turn) * turn;
        d.turned = std::abs(to.x) > std::abs(to.y) ? (to.x > 0.0 ? 1 : 3) : (to.y > 0.0 ? 2 : 0);
    }
    const auto ground = [&](dvec2 q) { return compose(sampleRaw(q.x, q.y), q.x, q.y, false).rawHeight; };
    const float level = def.shrine == 2 ? ground(dvec2(static_cast<double>(cx), static_cast<double>(cz)) * d.cellSize + plan.at) : 0.0f;
    const bool high = def.shrine == 1 && hashToFloat(hashCombine(h, 1)) < 0.5f; // on a hilltop or on level ground
    constexpr int TRIES = 18, NEARBY = 10;
    for (int k = 0; k < TRIES; ++k) {
        const double a = 2.39996 * k + 6.2831853 * hashToFloat(hashCombine(h, 2)), r = k == 0 ? 0.0 : (k < NEARBY ? 60.0 + 60.0 * k : 600.0 + (TRY_REACH - 600.0) * (k + 1 - NEARBY) / (TRIES - NEARBY)) / voxelSize_;
        const dvec2 p = at + dvec2(std::cos(a), std::sin(a)) * r;
        const double edge = 60.0 / voxelSize_;
        const dvec2 in = p - dvec2(static_cast<double>(cx), static_cast<double>(cz)) * d.cellSize;
        if (std::min(in.x, in.y) < edge || std::max(in.x, in.y) > d.cellSize - edge) continue;
        if (def.shrine == 2 && k < 15 && std::abs(ground(p) - level) > 160.0f / voxelSize_) continue; // not at the foot of the shrine's mountain
        d.seek = high && k < 3 ? PoiDef::Seek::Summit : PoiDef::Seek::Flat;
        d.prominence = def.prominence;
        d.slope = vec2(-1.0f, k < 6 ? def.slope.y : 0.9f);
        d.apart = k < 9 || (k >= NEARBY && k < 15) ? def.apart : 0.0;
        Rng rng(hashCombine(h, 16 + static_cast<u64>(k)));
        Poi poi = buildPoiAt(d, type, cx, cz, p, 0.0f, rng);
        if (!poi.valid) continue;
        // No rubble where travellers arrive, or before the table with the stone.
        const Placement& m = poi.members[0];
        const double yaw = m.rotation * PI * 0.5, ahead = (def.shrine == 1 ? portalShrines_.styles[plan.style].exit : 1.6) / voxelSize_;
        const dvec2 free = dvec2(m.anchor.x, m.anchor.z) + dvec2(std::sin(yaw), -std::cos(yaw)) * ahead;
        std::erase_if(poi.apron, [&](const Placement& a) {
            return glm::length(dvec2(a.anchor.x, a.anchor.z) - free) < (1.4 + structures_.get(a.structure).radiusMeters) / voxelSize_;
        });
        return poi;
    }
    return {};
}

double WorldGenerator::shrineReach() { return TRY_REACH; }

std::optional<WorldGenerator::PortalShrine> WorldGenerator::portalShrineAt(i64 cx, i64 cz) const {
    const ShrinePlan& s = portalShrines_;
    if (s.sites.empty() || s.gatePoi < 0) return std::nullopt;
    const ShrineSitePlan& p = shrineSitePlan(cx, cz);
    if (!p.valid) return std::nullopt;
    const Poi& place = poi(s.gatePoi, cx, cz);
    if (!place.valid) return std::nullopt;
    const Placement& m = place.members[0];
    const ShrineStyle& st = s.styles[p.style];
    const double vs = voxelSize_;
    PortalShrine o;
    o.id = p.id, o.name = p.name, o.sockets = p.sockets, o.primal = p.primal, o.style = st.name;
    if (p.link >= 0) o.link = s.sites[p.link].name;
    o.yaw = static_cast<float>(m.rotation * PI * 0.5);
    o.pos = dvec3(m.anchor.x, static_cast<double>(m.anchor.y) + std::round(st.floor / vs), m.anchor.z);
    const dvec2 front(std::sin(o.yaw), -std::cos(o.yaw)), right(std::cos(o.yaw), std::sin(o.yaw));
    const auto at = [&](double x, double z) { return dvec2(o.pos.x, o.pos.z) + (right * x - front * z) / vs; }; // meters in the model
    const dvec2 e = at(0.0, -st.exit);
    const Composed c = compose(sampleRaw(e.x, e.y), e.x, e.y, false);
    o.exit = dvec3(e.x, applyPads(c.rawHeight, e.x, e.y, place.pads) + 0.3 / vs, e.y);
    for (int i = 0; i < p.sockets; ++i) { // the pedestals beside the steps (ShrineModels.cpp)
        const dvec2 q = at(SHRINE_SOCKETS[i].x, SHRINE_SOCKETS[i].z);
        o.socketPos.push_back(dvec3(q.x, o.pos.y + std::round(SHRINE_SOCKETS[i].y / vs), q.y));
    }
    return o;
}

void WorldGenerator::portalShrinesNear(dvec3 center, double radius, std::vector<PortalShrine>& out) const {
    const ShrinePlan& s = portalShrines_;
    if (s.sites.empty() || s.gatePoi < 0) return;
    const double m = radius + poiDefs_[s.gatePoi].reach;
    for (i64 cz = static_cast<i64>(std::floor((center.z - m) / s.cell)); cz <= static_cast<i64>(std::floor((center.z + m) / s.cell)); ++cz)
        for (i64 cx = static_cast<i64>(std::floor((center.x - m) / s.cell)); cx <= static_cast<i64>(std::floor((center.x + m) / s.cell)); ++cx) {
            if (!poiReaches(s.gatePoi, cx, cz, center.x - radius, center.z - radius, center.x + radius, center.z + radius)) continue;
            if (const auto p = portalShrineAt(cx, cz); p && glm::length(p->pos - center) <= radius) out.push_back(*p);
        }
}

std::optional<WorldGenerator::PortalShrine> WorldGenerator::portalShrineByName(const std::string& name) const {
    const auto it = portalShrines_.byName.find(name);
    if (it == portalShrines_.byName.end()) return std::nullopt;
    const int n = portalShrines_.cells;
    return portalShrineAt(nearCell(it->second % n, n), nearCell(it->second / n, n));
}

bool WorldGenerator::isPortalShrine(const std::string& name) const { return portalShrines_.byName.contains(name); }

void WorldGenerator::portalStonesNear(dvec3 center, double radius, std::vector<PortalStone>& out) const {
    const ShrinePlan& s = portalShrines_;
    if (s.sites.empty() || s.stonePoi < 0) return;
    const double m = radius + poiDefs_[s.stonePoi].reach;
    for (i64 cz = static_cast<i64>(std::floor((center.z - m) / s.cell)); cz <= static_cast<i64>(std::floor((center.z + m) / s.cell)); ++cz)
        for (i64 cx = static_cast<i64>(std::floor((center.x - m) / s.cell)); cx <= static_cast<i64>(std::floor((center.x + m) / s.cell)); ++cx) {
            if (!poiReaches(s.stonePoi, cx, cz, center.x - radius, center.z - radius, center.x + radius, center.z + radius)) continue;
            const Poi& place = poi(s.stonePoi, cx, cz);
            if (!place.valid) continue;
            const Placement& pl = place.members[0];
            const ShrineSitePlan& p = shrineSitePlan(cx, cz);
            const double yaw = pl.rotation * PI * 0.5;
            const dvec2 at = dvec2(pl.anchor.x, pl.anchor.z) + dvec2(std::sin(yaw), -std::cos(yaw)) * (SHRINE_STONE.z / static_cast<double>(voxelSize_));
            PortalStone st;
            st.id = hashCombine(p.id, 11) | 1;
            st.pos = dvec3(at.x, static_cast<double>(pl.anchor.y) + std::round(SHRINE_STONE.y / voxelSize_), at.y);
            st.target = s.sites[p.stoneFor].name;
            if (glm::length(st.pos - center) <= radius) out.push_back(std::move(st));
        }
}

std::vector<WorldGenerator::PortalShrinePlanInfo> WorldGenerator::portalShrinePlan() const {
    std::vector<PortalShrinePlanInfo> out;
    const ShrinePlan& s = portalShrines_;
    const int n = s.cells;
    for (size_t i = 0; i < s.sites.size(); ++i) {
        const ShrineSitePlan& p = s.sites[i];
        if (!p.valid) continue;
        const i64 ci = static_cast<i64>(i);
        out.push_back({p.name, s.styles[p.style].name, dvec2(nearCell(ci % n, n), nearCell(ci / n, n)) * s.cell + p.at,
                       p.link >= 0 ? s.sites[p.link].name : "", p.stoneFor >= 0 ? s.sites[p.stoneFor].name : "", p.primal});
    }
    return out;
}

} // namespace vox
