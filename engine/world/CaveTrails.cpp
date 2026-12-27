// Trails to the wonders (D-H30): signs along the passages that lead to a wonder. They follow the net of passages
// (CaveForms.cpp) from both ends of the wonder outwards, first of all to the entrances of the caves, else to the ends of the net nearest to the surface. Each
// kind of wonder has signs of its own; they stand closer together the nearer one gets, and arrows on the floor where
// passages meet point the way. Laid out once per wonder, from the net alone, so no passage changes for them.
// Data: assets/caves.json "trails".
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>

namespace vox {
namespace {
constexpr float TAU = 6.2831853f;
using Cell = std::array<i64, 3>;
Cell key(i64vec3 c) { return {c.x, c.y, c.z}; }
} // namespace

void WorldGenerator::loadCaveTrails(const nlohmann::json& j) {
    static const char* names[4] = {"bridge", "rootHeart", "mirrorLake", "titanHand"};
    const float v = 1.0f / voxelSize_;
    trails_.reach = j.value("reach", 420.0f) * v;
    trails_.arms = j.value("arms", 3);
    trails_.spacing = vec2(j.at("spacing")[0].get<float>(), j.at("spacing")[1].get<float>()) * v;
    for (const auto& [name, e] : j.at("signs").items()) {
        const auto it = std::find(std::begin(names), std::end(names), name);
        if (it == std::end(names)) throw std::runtime_error("caves.json trails: unknown wonder " + name);
        CaveTrails::Look& look = trails_.looks[static_cast<size_t>(it - std::begin(names))];
        look.kind.name = "trail_" + name, look.kind.label = e.at("label").get<std::string>();
        look.kind.mark = true, look.kind.radius = 0.5f * v;
        for (const auto& s : e.at("signs")) {
            CaveTrails::Sign g;
            for (int style = 0; style < e.value("styles", 1); ++style) {
                std::string id = s.at("structure").get<std::string>();
                if (const size_t at = id.find('#'); at != std::string::npos) id.replace(at, 1, std::to_string(style));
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

std::vector<WorldGenerator::CavePlace> WorldGenerator::buildTrail(const Wonder& w) const {
    std::vector<CavePlace> out;
    const CaveTrails::Look& look = trails_.looks[static_cast<size_t>(w.kind)];
    if (look.signs.empty() || netSize_.x <= 0.0) return out;
    struct Node {
        i64vec3 cell;
        dvec3 at;
        float way = 1e9f;                 // to the wonder, along the passages
        const CaveForm* link = nullptr;   // passage towards the wonder
        Cell next{};                      // node at its other end
        bool done = false, entrance = false, used = false;
    };
    std::map<Cell, Node> nodes;
    for (const dvec3& end : {w.form->port, w.form->to}) {
        const i64vec3 c(glm::floor(end / netSize_));
        const dvec3 n = netNode(c);
        if (std::isnan(n.y) || glm::length(n - end) > 1.0) continue; // the cell belongs to an entrance
        Node& s = nodes[key(c)];
        s.cell = c, s.at = n, s.way = 0.0f;
    }
    // Shortest ways over the net, the nearest nodes first.
    int settled = 0;
    while (settled < 260) {
        Node* best = nullptr;
        for (auto& [k, n] : nodes)
            if (!n.done && n.way < trails_.reach && (!best || n.way < best->way)) best = &n;
        if (!best) break;
        best->done = true, ++settled;
        const Node from = *best;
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
                if (const float way = from.way + length + 30.0f; !n.done && way < n.way) n.way = way, n.link = &l, n.next = key(from.cell);
            }
        };
        const i64vec3 axes[3] = {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}};
        for (int i = 0; i < 3; ++i) step(from.cell, from.cell + axes[i], i), step(from.cell - axes[i], from.cell - axes[i], i);
    }
    // Which of them lie at the end of an entrance?
    std::vector<const CaveEntrance*> es;
    const double r = trails_.reach;
    entrancesNear(w.origin.x - r, w.origin.z - r, w.origin.x + r, w.origin.z + r, es);
    for (const CaveEntrance* e : es) {
        if (e->nodes.empty()) continue;
        const dvec3 end = e->origin + dvec3(vec3(e->nodes.back())) - dvec3(0.0, 0.4 * e->nodes.back().w, 0.0);
        for (auto& [k, n] : nodes) n.entrance = n.entrance || (n.done && glm::length(n.at - end) < 2.0);
    }
    // Arms of the trail: to the nearest entrances, then to the highest ends, far from what is already marked.
    std::vector<Node*> way; // every node that is on the trail
    for (int arm = 0; arm < trails_.arms; ++arm) {
        Node* pick = nullptr;
        float most = -1e9f;
        for (auto& [k, n] : nodes) {
            if (!n.done || n.used || !n.link) continue;
            const Node* join = &n;
            while (!join->used && join->link) join = &nodes[join->next];
            const float fresh = n.way - (join->used ? join->way : 0.0f);
            // People come from above: the end nearest to the surface is worth the most.
            const float worth = n.entrance ? 1e6f - n.way : fresh + 4.0f * static_cast<float>(n.at.y - w.origin.y);
            if ((n.entrance || fresh > 900.0f) && worth > most) most = worth, pick = &n;
        }
        if (!pick) break;
        for (Node* n = pick; n->link && !n->used; n = &nodes[n->next]) n->used = true, way.push_back(n);
    }

    Rng rng(hashCombine(w.seed, 0x7A11));
    const int style = w.style;
    std::vector<const CavePlace*> others;
    auto put = [&](dvec3 axis, vec2 along, float halfWidth, float dist, bool arrow) {
        const float near = std::clamp(1.0f - dist / trails_.reach, 0.0f, 1.0f);
        const CaveTrails::Sign* sign = nullptr;
        if (!arrow) {
            float total = 0.0f;
            auto weight = [&](const CaveTrails::Sign& s) { return s.weight * glm::mix(s.near.x, s.near.y, near); };
            for (const auto& s : look.signs) total += weight(s);
            float roll = rng.uniform() * total;
            for (const auto& s : look.signs) {
                sign = &s;
                if ((roll -= weight(s)) < 0.0f) break;
            }
        }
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
            CavePlace c;
            c.pos = at, c.seed = rng.next(), c.valid = true;
            c.normal = vec3(along.x, 0.0f, along.y);
            c.kind = arrow ? &look.arrow : &look.kind;
            c.picture = arrow && !look.arrow.patterns.empty();
            if (sign) {
                CavePlace::Item i;
                i.at.structure = sign->structures[std::min(static_cast<size_t>(style), sign->structures.size() - 1)];
                const Structure& s = structures_.get(i.at.structure);
                i.at.variant = static_cast<int>(rng.next() % s.variants.size());
                const vec2 a = glm::abs(along); // front (-z) towards the wonder
                i.at.rotation = a.y > a.x ? (along.y < 0.0f ? 0 : 2) : (along.x > 0.0f ? 1 : 3);
                i.at.anchor = i64vec3(glm::floor(dvec3(at.x, y + 0.01, at.z)));
                i.radius = 0.7f * s.radiusMeters / voxelSize_;
                c.items.push_back(i);
            }
            out.push_back(std::move(c));
            return;
        }
    };
    for (const Node* n : way) {
        const Node& next = nodes[n->next];
        const CaveForm& l = *n->link;
        const bool forward = glm::length(l.to - next.at) < glm::length(l.origin - next.at); // e grows towards the wonder
        const float length = std::max(n->way - next.way - 30.0f, 1.0f);
        auto spot = [&](float s) { return linkSpot(l, forward ? s : 1.0f - s); }; // s = 0 far .. 1 near
        auto dir = [&](float s) {
            const dvec3 d = spot(std::min(s + 0.02f, 1.0f)) - spot(std::max(s - 0.02f, 0.0f));
            return glm::normalize(vec2(static_cast<float>(d.x), static_cast<float>(d.z)) + vec2(1e-4f, 0.0f));
        };
        put(spot(std::min(12.0f / length, 0.4f)), dir(0.05f), l.w, n->way, true); // into the right passage
        for (float d = rng.range(25.0f, 60.0f); d < length - 10.0f;) {
            const float s = d / length, dist = n->way - d;
            put(spot(s), dir(s), l.w, dist, false);
            d += glm::mix(trails_.spacing.x, trails_.spacing.y, std::clamp(dist / trails_.reach, 0.0f, 1.0f)) * rng.range(0.75f, 1.25f);
        }
    }
    return out;
}

const std::vector<WorldGenerator::CavePlace>& WorldGenerator::trailOf(const Wonder& w) const {
    Trail* trail = nullptr;
    {
        std::lock_guard lock(trailMutex_);
        auto& known = trailCache_[w.seed];
        if (!known) known = std::make_unique<Trail>();
        trail = known.get();
    }
    std::call_once(trail->once, [&] { trail->signs = buildTrail(w); }); // laid out by one thread only, the others wait
    return trail->signs;
}

void WorldGenerator::trailSignsNear(dvec3 lo, dvec3 hi, std::vector<const CavePlace*>& out) const {
    if (trails_.reach <= 0.0f) return;
    const dvec3 far(trails_.reach + 200.0, trails_.reach + 200.0, trails_.reach + 200.0);
    std::vector<const Wonder*> wonders;
    wondersNear(lo - far, hi + far, wonders);
    for (const Wonder* w : wonders)
        for (const CavePlace& p : trailOf(*w))
            if (glm::all(glm::greaterThanEqual(p.pos, lo)) && glm::all(glm::lessThanEqual(p.pos, hi))) out.push_back(&p);
}

void WorldGenerator::trailSigns(const Wonder& w, std::vector<CavePlaceInfo>& out) const {
    if (trails_.reach <= 0.0f) return;
    for (const CavePlace& p : trailOf(w)) out.push_back({p.kind->name, p.kind->label, p.pos, p.normal, p.pos, p.kind->mark, p.state, p.stateLabel});
}

} // namespace vox
