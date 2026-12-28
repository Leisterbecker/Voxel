// Trails (D-H30, D-H31): signs along the ways that lead to a wonder, a mine or catacombs. They follow the net of passages
// (CaveForms.cpp) from the goal outwards, first of all to the entrances of the caves, else to the ends of the net nearest to
// the surface. A mine or catacombs meet some cave through a hole in the wall: from there one walks to the next passage of
// the net first. Smugglers' caves have no way into the caves; theirs are signs on the land around the hidden way out.
// Each kind of goal has signs of its own; they stand closer together the nearer one gets, and arrows on the floor where
// passages meet point the way. Laid out once per goal, so no passage changes for them.
// Data: assets/caves.json "trails".
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <unordered_map>

namespace vox {
namespace {
constexpr float TAU = 6.2831853f;
using Cell = std::array<i64, 3>;
Cell key(i64vec3 c) { return {c.x, c.y, c.z}; }
} // namespace

void WorldGenerator::loadCaveTrails(const nlohmann::json& j) {
    static const char* names[CaveTrails::GOALS] = {"bridge", "rootHeart", "mirrorLake", "titanHand", "mine", "catacomb", "smugglers", "shrine", "forge"};
    const float v = 1.0f / voxelSize_;
    trails_.spacing = vec2(j.at("spacing")[0].get<float>(), j.at("spacing")[1].get<float>()) * v;
    for (const auto& [name, e] : j.at("signs").items()) {
        const auto it = std::find(std::begin(names), std::end(names), name);
        if (it == std::end(names)) throw std::runtime_error("caves.json trails: unknown goal " + name);
        CaveTrails::Look& look = trails_.looks[static_cast<size_t>(it - std::begin(names))];
        look.reach = e.value("reach", j.value("reach", 420.0f)) * v, look.arms = e.value("arms", j.value("arms", 3));
        trails_.reach = std::max(trails_.reach, look.reach);
        look.kind.name = "trail_" + name, look.kind.label = e.at("label").get<std::string>();
        look.kind.mark = true, look.kind.radius = 0.5f * v;
        if (e.contains("styles") && e["styles"].is_array()) look.styles = e["styles"].get<std::vector<std::string>>();
        const int styles = look.styles.empty() ? e.value("styles", 1) : static_cast<int>(look.styles.size());
        for (const auto& s : e.at("signs")) {
            CaveTrails::Sign g;
            for (int style = 0; style < styles; ++style) {
                std::string id = s.at("structure").get<std::string>();
                if (const size_t at = id.find('#'); at != std::string::npos) id.replace(at, 1, look.styles.empty() ? std::to_string(style) : look.styles[static_cast<size_t>(style)]);
                g.structures.push_back(structures_.index(id));
                if (g.structures.back() < 0) throw std::runtime_error("caves.json trails: unknown structure " + id);
            }
            g.weight = s.value("weight", 1.0f);
            g.near = s.contains("near") ? vec2(s["near"][0].get<float>(), s["near"][1].get<float>()) : vec2(1.0f); // weight factor far .. near
            g.side = s.value("side", 0.6f);
            look.signs.push_back(std::move(g));
        }
        // Arrows where passages meet: chalk on the floor (like the way marks, D-H13).
        look.arrow = look.kind;
        look.arrow.name = "trail_arrow";
        if (const auto mark = std::find_if(placeKinds_.begin(), placeKinds_.end(), [](const CavePlaceKind& k) { return k.mark && !k.patterns.empty(); }); mark != placeKinds_.end()) {
            look.arrow.patterns = mark->patterns, look.arrow.paint = mark->paint, look.arrow.pixel = mark->pixel, look.arrow.onFloor = true;
        }
    }
}

// Middle of the floor of a passage, e = 0 at `origin` .. 1 at `to` (the same curves as in formAt).
dvec3 WorldGenerator::linkSpot(const CaveForm& c, float e) {
    const vec3 to(c.to - c.origin);
    if (c.type == CaveForm::Type::Spiral) {
        const float pitch = 75.0f + 20.0f * c.k[1], a0 = TAU * c.k[2], a1 = a0 + TAU * c.h / pitch;
        const vec2 centre = glm::mix(vec2(std::cos(a0), std::sin(a0)) * -c.a, vec2(to.x, to.z) - vec2(std::cos(a1), std::sin(a1)) * c.a, e);
        const float a = a0 + TAU * c.h * e / pitch;
        return c.origin + dvec3(centre.x + std::cos(a) * c.a, c.h * e - 0.55f * c.w, centre.y + std::sin(a) * c.a);
    }
    const float l = std::hypot(to.x, to.z), env = std::min({1.0f, 6.0f * e, 6.0f * (1.0f - e)});
    const float side = env * (0.09f * l * std::sin(e * 7.0f + 6.0f * c.k[0]) + 0.035f * l * std::sin(e * 19.0f + 6.0f * c.k[1]));
    const float level = to.y * e + env * std::min(9.0f, 0.009f * l) * std::sin(e * 11.0f + 6.0f * c.k[2]);
    return c.origin + dvec3(to.x * e - to.z / l * side, level, to.z * e + to.x / l * side);
}

// From a hole in the wall of some cave on foot to the nearest passage of the net: floor under each step, empty if there is
// none within reach. `link` and `e` = where one gets into it (`owner` = the cell it belongs to).
std::vector<dvec3> WorldGenerator::wayToNet(dvec3 door, const CaveForm*& link, float& e, i64vec3& owner) const {
    constexpr double S = 6.0;       // voxels per cell
    constexpr int R = 90, UP = 2;   // reach in cells; highest step (one can jump that far)
    link = nullptr;
    const i64vec3 base(glm::floor(door / S));
    // Where the passages around are, by cell of the ground.
    struct Goal {
        double y;
        const CaveForm* link;
        float e;
        i64vec3 owner;
    };
    std::unordered_map<i64, std::vector<Goal>> goals;
    auto flat = [](i64 x, i64 z) { return (x + 512) * 1024 + z + 512; };
    const i64vec3 at(glm::floor(door / netSize_));
    for (i64 z = -2; z <= 1; ++z)
        for (i64 y = -3; y <= 2; ++y)
            for (i64 x = -2; x <= 1; ++x)
                for (const CaveForm& l : netLinks(at + i64vec3(x, y, z))) {
                    const int n = std::max(static_cast<int>(glm::length(l.to - l.origin) / 5.0), 4);
                    for (int i = 0; i <= n; ++i) {
                        const float t = static_cast<float>(i) / static_cast<float>(n);
                        const dvec3 p = linkSpot(l, t);
                        const i64vec3 c = i64vec3(glm::floor(p / S)) - base;
                        if (std::abs(c.x) <= R && std::abs(c.z) <= R && std::abs(c.y) <= 60) goals[flat(c.x, c.z)].push_back({p.y, &l, t, at + i64vec3(x, y, z)});
                    }
                }
    if (goals.empty()) return {};
    // Flood over the floors, a ring of steps at a time.
    std::unordered_map<i64, u8> what;
    auto id = [&](i64vec3 c) { return flat(c.x, c.z) * 512 + c.y + 256; };
    std::vector<dvec3> pts;
    std::vector<i64> ids;
    RockProbe probe;
    auto want = [&](i64vec3 c) {
        if (what.try_emplace(id(c), static_cast<u8>(3)).second) ids.push_back(id(c)), pts.push_back((dvec3(base + c) + 0.5) * S);
    };
    auto ask = [&] {
        if (pts.empty()) return;
        probeRock(pts, probe);
        for (size_t i = 0; i < ids.size(); ++i) what[ids[i]] = probe.what[i];
        pts.clear(), ids.clear();
    };
    auto is = [&](i64vec3 c, u8 v) {
        const auto it = what.find(id(c));
        return it != what.end() && it->second == v;
    };
    auto stands = [&](i64vec3 c) { return is(c, 1) && is(c + i64vec3(0, 1, 0), 1) && is(c + i64vec3(0, 2, 0), 1) && is(c - i64vec3(0, 1, 0), 0); };
    struct Step {
        i64vec3 at;
        int from;
    };
    std::vector<Step> steps;
    std::unordered_map<i64, int> seen;
    for (i64 x = -3; x <= 3; ++x)
        for (i64 z = -3; z <= 3; ++z)
            for (i64 y = -9; y <= 5; ++y) want({x, y, z});
    ask();
    i64 best = 1 << 20;
    i64vec3 first(0);
    for (i64 x = -3; x <= 3; ++x)
        for (i64 z = -3; z <= 3; ++z)
            for (i64 y = -8; y <= 3; ++y)
                if (const i64 d = x * x + z * z + y * y; d < best && stands({x, y, z})) best = d, first = {x, y, z};
    if (best == 1 << 20) return {};
    steps.push_back({first, -1}), seen[id(first)] = 0;
    const i64vec3 dirs[4] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
    for (size_t begin = 0; begin < steps.size() && steps.size() < 12000;) {
        const size_t end = steps.size();
        for (size_t i = begin; i < end; ++i) {
            const i64vec3 c = steps[i].at;
            if (const auto it = goals.find(flat(c.x, c.z)); it != goals.end())
                for (const Goal& g : it->second)
                    if (std::abs(static_cast<double>(base.y + c.y) * S - g.y) < 2.0 * S) {
                        link = g.link, e = g.e, owner = g.owner;
                        std::vector<dvec3> way;
                        for (int k = static_cast<int>(i); k >= 0; k = steps[static_cast<size_t>(k)].from) {
                            const dvec3 p = (dvec3(base + steps[static_cast<size_t>(k)].at) + dvec3(0.5, 0.0, 0.5)) * S;
                            way.push_back(p);
                        }
                        // From the net to the door, without the corners of the grid.
                        std::vector<dvec3> smooth(way);
                        for (size_t k = 1; k + 1 < way.size(); ++k) {
                            const size_t r = std::min({k, way.size() - 1 - k, static_cast<size_t>(3)});
                            dvec3 sum(0.0);
                            for (size_t q = k - r; q <= k + r; ++q) sum += way[q];
                            smooth[k] = sum / static_cast<double>(2 * r + 1);
                        }
                        return smooth;
                    }
            for (const i64vec3& d : dirs)
                if (const i64vec3 q = c + d; std::abs(q.x) <= R && std::abs(q.z) <= R && std::abs(q.y) < 200)
                    for (i64 y = -UP - 1; y <= UP + 2; ++y) want(q + i64vec3(0, y, 0));
        }
        ask();
        for (size_t i = begin; i < end; ++i)
            for (const i64vec3& d : dirs)
                for (i64 y = UP; y >= -UP; --y) {
                    const i64vec3 q = steps[i].at + d + i64vec3(0, y, 0);
                    if (std::abs(q.x) > R || std::abs(q.z) > R || !stands(q)) continue;
                    if (seen.try_emplace(id(q), 0).second) steps.push_back({q, static_cast<int>(i)});
                    break;
                }
        begin = end;
    }
    return {};
}

WorldGenerator::CavePlace WorldGenerator::trailSign(const TrailGoal& goal, const CaveTrails::Sign* sign, dvec3 at, vec2 along, Rng& rng) const {
    const CaveTrails::Look& look = trails_.looks[static_cast<size_t>(goal.look)];
    CavePlace c;
    c.pos = at, c.seed = rng.next(), c.valid = true;
    c.normal = vec3(along.x, 0.0f, along.y);
    c.kind = sign ? &look.kind : &look.arrow;
    c.picture = !sign && !look.arrow.patterns.empty();
    if (sign) {
        CavePlace::Item i;
        i.at.structure = sign->structures[std::min(static_cast<size_t>(goal.style), sign->structures.size() - 1)];
        const Structure& s = structures_.get(i.at.structure);
        i.at.variant = static_cast<int>(rng.next() % s.variants.size());
        const vec2 a = glm::abs(along); // front (-z) towards the goal
        i.at.rotation = a.y > a.x ? (along.y < 0.0f ? 0 : 2) : (along.x > 0.0f ? 1 : 3);
        i.at.anchor = i64vec3(glm::floor(dvec3(at.x, at.y + 0.01, at.z)));
        i.radius = 0.7f * s.radiusMeters / voxelSize_;
        c.items.push_back(i);
    }
    return c;
}

namespace {
const CaveTrails::Sign* pickSign(const CaveTrails::Look& look, float near, Rng& rng) {
    const CaveTrails::Sign* sign = nullptr;
    float total = 0.0f;
    auto weight = [&](const CaveTrails::Sign& s) { return s.weight * glm::mix(s.near.x, s.near.y, near); };
    for (const auto& s : look.signs) total += weight(s);
    float roll = rng.uniform() * total;
    for (const auto& s : look.signs) {
        sign = &s;
        if ((roll -= weight(s)) < 0.0f) break;
    }
    return sign;
}
} // namespace

std::vector<WorldGenerator::CavePlace> WorldGenerator::buildTrail(const TrailGoal& w) const {
    std::vector<CavePlace> out;
    const CaveTrails::Look& look = trails_.looks[static_cast<size_t>(w.look)];
    if (look.signs.empty() || netSize_.x <= 0.0) return out;
    struct Node {
        i64vec3 cell;
        dvec3 at;
        float way = 1e9f;                 // to the goal, along the passages
        const CaveForm* link = nullptr;   // passage towards the goal
        Cell next{};                      // node at its other end
        bool done = false, entrance = false, used = false;
        std::vector<dvec3> path;          // or the way there, if it is not a whole passage
        float width = 0.0f;               // half width of it
        bool leads() const { return link || !path.empty(); }
    };
    std::map<Cell, Node> nodes;
    for (const dvec3& end : w.ends) {
        const i64vec3 c(glm::floor(end / netSize_));
        const dvec3 n = netNode(c);
        if (std::isnan(n.y) || glm::length(n - end) > 1.0) continue; // the cell belongs to an entrance
        Node& s = nodes[key(c)];
        s.cell = c, s.at = n, s.way = 0.0f;
    }
    // Holes in the wall of a cave: on foot to a passage, then along it to both of its ends.
    const auto length = [](const std::vector<dvec3>& p) {
        double l = 0.0;
        for (size_t i = 1; i < p.size(); ++i) l += glm::length(p[i] - p[i - 1]);
        return static_cast<float>(l);
    };
    for (size_t i = 0; i < w.doors.size(); ++i) {
        const CaveForm* link = nullptr;
        float e = 0.0f;
        i64vec3 owner(0);
        const std::vector<dvec3> walk = wayToNet(w.doors[i], link, e, owner);
        if (!link) continue;
        constexpr i64 NOWHERE = std::numeric_limits<i64>::min();
        const Cell door{NOWHERE, static_cast<i64>(i), 0}, junction{NOWHERE, static_cast<i64>(i), 1};
        Node& d = nodes[door];
        d.at = w.doors[i], d.way = 0.0f, d.done = true;
        Node& j = nodes[junction];
        j.at = walk.front(), j.way = length(walk) + 30.0f, j.done = true, j.next = door, j.path = walk, j.width = 14.0f;
        if (j.path.size() < 2) j.path = {walk.front(), w.doors[i]};
        const i64vec3 axes[3] = {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}};
        for (const float end : {0.0f, 1.0f}) {
            const i64vec3 c = end == 0.0f ? owner : owner + axes[link->axis];
            const dvec3 n = netNode(c);
            if (std::isnan(n.y)) continue;
            std::vector<dvec3> path;
            const int steps = std::max(static_cast<int>(std::abs(end - e) * static_cast<float>(glm::length(link->to - link->origin)) / 8.0f), 1);
            for (int k = 0; k <= steps; ++k) path.push_back(linkSpot(*link, glm::mix(end, e, static_cast<float>(k) / static_cast<float>(steps))));
            Node& s = nodes[key(c)];
            if (const float way = j.way + length(path) + 30.0f; way < s.way) s.cell = c, s.at = n, s.way = way, s.next = junction, s.path = std::move(path), s.width = link->w, s.link = nullptr;
        }
    }
    if (nodes.empty()) return out;
    // Shortest ways over the net, the nearest nodes first.
    int settled = 0;
    while (settled < 260) {
        Node* best = nullptr;
        for (auto& [k, n] : nodes)
            if (!n.done && n.way < look.reach && (!best || n.way < best->way)) best = &n;
        if (!best) break;
        best->done = true, ++settled;
        const i64vec3 from = best->cell;
        const float sofar = best->way;
        auto step = [&](i64vec3 owner, i64vec3 other, int axis) {
            for (const CaveForm& l : netLinks(owner)) {
                if (l.axis != axis) continue;
                const dvec3 at = netNode(other);
                if (std::isnan(at.y)) return;
                const dvec3 d = l.to - l.origin;
                float length = static_cast<float>(glm::length(d)) * 1.08f;
                if (l.type == CaveForm::Type::Spiral) length = std::hypot(l.h, TAU * l.a * l.h / (75.0f + 20.0f * l.k[1]));
                Node& n = nodes[key(other)];
                n.cell = other, n.at = at;
                if (const float way = sofar + length + 30.0f; !n.done && way < n.way) n.way = way, n.link = &l, n.next = key(from), n.path.clear();
            }
        };
        const i64vec3 axes[3] = {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}};
        for (int i = 0; i < 3; ++i) step(from, from + axes[i], i), step(from - axes[i], from - axes[i], i);
    }
    // Which of them lie at the end of an entrance?
    std::vector<const CaveEntrance*> es;
    const double r = look.reach + (w.doors.empty() ? 0.0 : 2200.0); // a mine is wide
    entrancesNear(w.origin.x - r, w.origin.z - r, w.origin.x + r, w.origin.z + r, es);
    for (const CaveEntrance* e : es) {
        if (e->nodes.empty()) continue;
        const dvec3 end = e->origin + dvec3(vec3(e->nodes.back())) - dvec3(0.0, 0.4 * e->nodes.back().w, 0.0);
        for (auto& [k, n] : nodes) n.entrance = n.entrance || (n.done && glm::length(n.at - end) < 2.0);
    }
    // Arms of the trail: to the nearest entrances, then to the highest ends, far from what is already marked.
    std::vector<Node*> way; // every node that is on the trail
    const float shortest = std::min(900.0f, 0.4f * look.reach);
    for (int arm = 0; arm < look.arms; ++arm) {
        Node* pick = nullptr;
        float most = -1e9f;
        for (auto& [k, n] : nodes) {
            if (!n.done || n.used || !n.leads()) continue;
            const Node* join = &n;
            while (!join->used && join->leads()) join = &nodes[join->next];
            const float fresh = n.way - (join->used ? join->way : 0.0f);
            // People come from above: the end nearest to the surface is worth the most.
            const float worth = n.entrance ? 1e6f - n.way : fresh + 4.0f * static_cast<float>(n.at.y - w.origin.y);
            if ((n.entrance || fresh > shortest) && worth > most) most = worth, pick = &n;
        }
        if (!pick) break;
        for (Node* n = pick; n->leads() && !n->used; n = &nodes[n->next]) n->used = true, way.push_back(n);
    }

    Rng rng(hashCombine(w.seed, 0x7A11));
    std::vector<const CavePlace*> others;
    auto put = [&](dvec3 axis, vec2 along, float halfWidth, float dist, bool arrow) {
        const CaveTrails::Sign* sign = arrow ? nullptr : pickSign(look, std::clamp(1.0f - dist / look.reach, 0.0f, 1.0f), rng);
        const float hand = rng.chance(0.5f) ? 1.0f : -1.0f;
        for (int t = 0; t < 6; ++t) {
            const float off = arrow ? rng.range(-0.2f, 0.2f) * static_cast<float>(t) * halfWidth : hand * (t % 2 ? -1.0f : 1.0f) * halfWidth * sign->side * (1.0f - 0.12f * static_cast<float>(t));
            const dvec3 p(std::floor(axis.x - along.y * off) + 0.5, axis.y, std::floor(axis.z + along.x * off) + 0.5);
            const double y = caveFloorAt(p, 9, 12, 12);
            if (y < -1e29) continue;
            // Fairly level ground, the whole sign on it.
            const double wide = sign ? 0.6 * structures_.get(sign->structures[0]).radiusMeters / voxelSize_ : 6.0;
            bool level = true;
            for (int q = 0; q < 4 && level; ++q) {
                const double f = caveFloorAt(dvec3(p.x + (q == 0 ? wide : q == 1 ? -wide : 0.0), y, p.z + (q == 2 ? wide : q == 3 ? -wide : 0.0)), 4, 5, 6);
                level = std::abs(f - y) < 4.0;
            }
            if (!level) continue;
            const dvec3 at(p.x, y, p.z);
            others.clear();
            cavePlacesNear(at - 45.0, at + 45.0, others, 0);
            if (!others.empty()) return; // that spot has a story of its own
            out.push_back(trailSign(w, sign, at, along, rng));
            return;
        }
    };
    for (const Node* n : way) {
        const Node& next = nodes[n->next];
        const CaveForm* l = n->link;
        const bool forward = l && glm::length(l->to - next.at) < glm::length(l->origin - next.at); // e grows towards the goal
        const float length = std::max(n->way - next.way - 30.0f, 1.0f), width = l ? l->w : n->width;
        auto spot = [&](float s) { // s = 0 far .. 1 near
            if (l) return linkSpot(*l, forward ? s : 1.0f - s);
            const double q = static_cast<double>(std::clamp(s, 0.0f, 1.0f)) * static_cast<double>(n->path.size() - 1);
            const size_t i = std::min(static_cast<size_t>(q), n->path.size() - 2);
            return glm::mix(n->path[i], n->path[i + 1], q - static_cast<double>(i));
        };
        auto dir = [&](float s) {
            const dvec3 d = spot(std::min(s + 0.02f, 1.0f)) - spot(std::max(s - 0.02f, 0.0f));
            return glm::normalize(vec2(static_cast<float>(d.x), static_cast<float>(d.z)) + vec2(1e-4f, 0.0f));
        };
        put(spot(std::min(12.0f / length, 0.4f)), dir(0.05f), width, n->way, true); // into the right passage
        for (float d = rng.range(25.0f, 60.0f); d < length - 10.0f;) {
            const float s = d / length, dist = n->way - d;
            put(spot(s), dir(s), width, dist, false);
            d += glm::mix(trails_.spacing.x, trails_.spacing.y, std::clamp(dist / look.reach, 0.0f, 1.0f)) * rng.range(0.75f, 1.25f);
        }
    }
    return out;
}

// Smugglers: signs on the land, on ways that people find without climbing or wading, towards the boulders over the ladder.
std::vector<WorldGenerator::CavePlace> WorldGenerator::buildLandTrail(const TrailGoal& w) const {
    std::vector<CavePlace> out;
    const CaveTrails::Look& look = trails_.looks[static_cast<size_t>(w.look)];
    if (look.signs.empty()) return out;
    Rng rng(hashCombine(w.seed, 0x7A12));
    const float base = std::atan2(w.out.y, w.out.x);
    std::vector<Placement> plants;
    for (int arm = 0; arm < look.arms; ++arm) {
        constexpr float STEP = 25.0f;
        // Away from the boulders, over even dry ground; the way bends around what is steep.
        float yaw = base + TAU * static_cast<float>(arm) / static_cast<float>(look.arms) + rng.range(-0.3f, 0.3f);
        const float aim = yaw;
        dvec2 p(w.origin.x, w.origin.z);
        double y = w.origin.y;
        std::vector<dvec3> way{w.origin};
        while (static_cast<float>(way.size()) * STEP < look.reach) {
            float best = 1e9f, turn = 0.0f;
            dvec3 to(0.0);
            for (int k = -4; k <= 4; ++k) {
                const float a = yaw + 0.22f * static_cast<float>(k);
                const dvec2 q = p + dvec2(std::cos(a), std::sin(a)) * static_cast<double>(STEP);
                const SurfaceInfo s = surfaceAt(q.x, q.y);
                const float rise = std::abs(static_cast<float>(s.height - y));
                if (s.water > s.height - 2.0f || s.inVillage || rise > 0.6f * STEP) continue;
                const float cost = 2.5f * rise + 5.0f * std::abs(a - aim) + 1.5f * static_cast<float>(std::abs(k));
                if (cost < best) best = cost, turn = a, to = dvec3(q.x, s.height, q.y);
            }
            if (best > 1e8f) break;
            yaw = turn, p = {to.x, to.z}, y = to.y;
            way.push_back(to);
        }
        for (float d = rng.range(90.0f, 130.0f); d < STEP * static_cast<float>(way.size() - 1);) {
            const size_t i = static_cast<size_t>(d / STEP);
            const dvec3 at = glm::mix(way[i], way[i + 1], static_cast<double>(d / STEP) - static_cast<double>(i));
            const vec2 along = -glm::normalize(vec2(dvec2(way[i + 1].x - way[i].x, way[i + 1].z - way[i].z)));
            const CaveTrails::Sign* sign = pickSign(look, 1.0f - d / look.reach, rng);
            const float hand = rng.chance(0.5f) ? 1.0f : -1.0f, r = structures_.get(sign->structures[0]).radiusMeters / voxelSize_;
            placementsNear(at, 90.0, 2).swap(plants);
            for (int t = 0; t < 8; ++t) {
                const float off = hand * (t % 2 ? -1.0f : 1.0f) * (4.0f + 5.0f * static_cast<float>(t)), ahead = 3.0f * static_cast<float>(t);
                const dvec2 q(std::floor(at.x - along.y * off + along.x * ahead) + 0.5, std::floor(at.z + along.x * off + along.y * ahead) + 0.5);
                const float h = surfaceAt(q.x, q.y).height;
                bool ok = surfaceAt(q.x, q.y).water < h - 2.0f;
                for (int c = 0; c < 4 && ok; ++c) {
                    const float wide = 0.7f * r;
                    ok = std::abs(surfaceAt(q.x + (c == 0 ? wide : c == 1 ? -wide : 0.0f), q.y + (c == 2 ? wide : c == 3 ? -wide : 0.0f)).height - h) < 4.0f;
                }
                // Not in a trunk or a rock; herbs and grass may stand there.
                for (const Placement& o : plants) {
                    const Structure& s = structures_.get(o.structure);
                    const VoxelModel& m = s.variants[static_cast<size_t>(o.variant)].mips[0];
                    if (static_cast<float>(m.size().y - m.anchor().y) < 9.0f) continue;
                    const float body = s.sway > 0.0f ? 7.0f : 0.5f * static_cast<float>(std::max(m.size().x, m.size().z)); // trunk or all of it
                    ok = ok && glm::length(dvec2(o.anchor.x, o.anchor.z) - q) > body + 0.7f * r;
                }
                if (!ok) continue;
                out.push_back(trailSign(w, sign, dvec3(q.x, std::floor(h + 0.5f), q.y), along, rng));
                break;
            }
            d += glm::mix(trails_.spacing.x, trails_.spacing.y, d / look.reach) * rng.range(0.75f, 1.25f);
        }
    }
    return out;
}

void WorldGenerator::trailGoalsNear(dvec3 lo, dvec3 hi, bool below, bool above, std::vector<TrailGoal>& out) const {
    out.clear();
    using Goal = CaveTrails;
    if (below) {
        const dvec3 far(trails_.reach + 200.0);
        std::vector<const Wonder*> wonders;
        wondersNear(lo - far, hi + far, wonders);
        for (const Wonder* w : wonders) out.push_back({w->kind == Wonder::Kind::Shrine ? static_cast<int>(Goal::SHRINE) : w->kind == Wonder::Kind::Forge ? static_cast<int>(Goal::FORGE) : static_cast<int>(w->kind), w->style, w->seed, w->origin, {w->form->port, w->form->to}, {}});
        if (const auto& look = trails_.looks[Goal::MINE]; look.reach > 0.0f && minePoi_ >= 0) {
            const dvec3 r(look.reach + 600.0); // and the walk to the net
            std::vector<const Mine*> mines;
            minesNear(lo - r, hi + r, mines);
            for (const Mine* m : mines) {
                if (m->doors.empty()) continue;
                const auto style = std::find(look.styles.begin(), look.styles.end(), mines_.ores[static_cast<size_t>(m->ore)].name);
                TrailGoal g{Goal::MINE, style == look.styles.end() ? 0 : static_cast<int>(style - look.styles.begin()), hashCombine(m->seed, Goal::MINE), m->origin, {}, {}};
                for (const vec3& d : m->doors) g.doors.push_back(m->origin + dvec3(d));
                out.push_back(std::move(g));
            }
        }
        if (const auto& look = trails_.looks[Goal::CATACOMB]; look.reach > 0.0f && catacombPoi_ >= 0) {
            const dvec3 r(look.reach + 600.0);
            std::vector<const Catacomb*> graves;
            catacombsNear(lo - r, hi + r, graves);
            for (const Catacomb* c : graves) {
                if (c->doors.empty()) continue;
                TrailGoal g{Goal::CATACOMB, 0, hashCombine(c->seed, Goal::CATACOMB), c->origin, {}, {}};
                for (const vec3& d : c->doors) g.doors.push_back(c->world(d));
                out.push_back(std::move(g));
            }
        }
    }
    if (const auto& look = trails_.looks[Goal::SMUGGLERS]; above && look.reach > 0.0f && seaCaves_.cell > 0 && hi.y > seaLevel_) {
        const dvec3 r(look.reach + 60.0, 1e5, look.reach + 60.0);
        std::vector<const SeaCaveSite*> sites;
        seaCavesNear(lo - r, hi + r, sites);
        for (const SeaCaveSite* s : sites)
            if (const auto& h = s->cave.hideout) out.push_back({Goal::SMUGGLERS, 0, hashCombine(h->seed, Goal::SMUGGLERS), s->cave.origin + dvec3(h->exit), {}, {}, h->exitU});
    }
}

const std::vector<WorldGenerator::CavePlace>& WorldGenerator::trailOf(const TrailGoal& w) const {
    Trail* trail = nullptr;
    {
        std::lock_guard lock(trailMutex_);
        auto& known = trailCache_[w.seed];
        if (!known) known = std::make_unique<Trail>();
        trail = known.get();
    }
    std::call_once(trail->once, [&] { trail->signs = w.look == CaveTrails::SMUGGLERS ? buildLandTrail(w) : buildTrail(w); }); // laid out by one thread only, the others wait
    return trail->signs;
}

void WorldGenerator::trailSignsNear(dvec3 lo, dvec3 hi, bool below, bool above, std::vector<const CavePlace*>& out) const {
    if (trails_.reach <= 0.0f) return;
    constexpr double APART = 25.0; // where two trails share a passage, only one of them has a sign in one spot
    std::vector<TrailGoal> goals;
    trailGoalsNear(lo - APART, hi + APART, below, above, goals);
    std::sort(goals.begin(), goals.end(), [](const TrailGoal& a, const TrailGoal& b) { return a.look != b.look ? a.look < b.look : a.seed < b.seed; });
    std::vector<std::pair<const CavePlace*, size_t>> found;
    for (size_t g = 0; g < goals.size(); ++g)
        for (const CavePlace& p : trailOf(goals[g])) {
            if (glm::any(glm::lessThan(p.pos, lo - APART)) || glm::any(glm::greaterThan(p.pos, hi + APART))) continue;
            found.push_back({&p, g});
            if (glm::any(glm::lessThan(p.pos, lo)) || glm::any(glm::greaterThan(p.pos, hi))) continue;
            if (std::none_of(found.begin(), found.end(), [&](const auto& o) { return o.second < g && glm::length(o.first->pos - p.pos) < APART; })) out.push_back(&p);
        }
}

void WorldGenerator::trailsNear(dvec3 center, double radius, std::vector<TrailInfo>& out) const {
    out.clear();
    if (trails_.reach <= 0.0f) return;
    std::vector<TrailGoal> goals;
    trailGoalsNear(center - dvec3(radius, 1e5, radius), center + dvec3(radius, 1e5, radius), true, true, goals);
    for (const TrailGoal& g : goals) {
        if (glm::length(dvec2(g.origin.x - center.x, g.origin.z - center.z)) > radius) continue;
        TrailInfo& i = out.emplace_back();
        i.label = trails_.looks[static_cast<size_t>(g.look)].kind.label, i.goal = g.origin, i.doors = static_cast<int>(g.ends.size() + g.doors.size());
        for (const CavePlace& p : trailOf(g)) i.signs.push_back({p.kind->name, p.kind->label, p.pos, p.normal, p.pos, p.kind->mark, p.state, p.stateLabel});
    }
}

} // namespace vox
