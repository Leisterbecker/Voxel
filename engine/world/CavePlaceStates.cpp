// What became of a small place in a cave (D-H29): just left, overgrown the way its cave grows, half buried by a fall of
// rock, or drowned (in ice caves: frozen in). The place itself is found as before (CavePlaces.cpp); its state is drawn
// from its own seed and only changes what stands there, so no place moves. All shapes are functions of the world
// position around the middle of the place, so chunks agree about them.
// Data: assets/caves.json "places" -> "states", "growth".
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vox {
namespace {
constexpr double MAX_REACH = 44.0; // voxels around the middle that a state may change
constexpr float FOOT = 6.0f;       // heaps and basins close gaps in the floor down to here

// Outline of a heap or pool: 1 = its edge, uneven all around.
float outline(vec2 q, float radius, u64 seed) {
    const float a = std::atan2(q.y, q.x), p = 6.2831853f * hashToFloat(seed), p2 = 6.2831853f * hashToFloat(hashCombine(seed, 1));
    return glm::length(q) / (radius * (1.0f + 0.13f * std::sin(2.0f * a + p) + 0.08f * std::sin(5.0f * a + p2)));
}
} // namespace

void WorldGenerator::loadCavePlaceStates(const nlohmann::json& j) {
    static const char* names[CavePlaceKind::STATES] = {"left", "fresh", "overgrown", "buried", "flooded"};
    const float v = 1.0f / voxelSize_;
    auto biome = [&](const std::string& name) {
        const auto it = std::find_if(underground_.begin(), underground_.end(), [&](const UndergroundBiome& u) { return u.name == name; });
        if (it == underground_.end()) throw std::runtime_error("caves.json places: unknown underground biome " + name);
        return static_cast<size_t>(it - underground_.begin());
    };
    auto state = [&](const std::string& name) {
        const auto it = std::find(std::begin(names), std::end(names), name);
        if (it == std::end(names)) throw std::runtime_error("caves.json places: unknown state " + name);
        return static_cast<size_t>(it - std::begin(names));
    };
    const auto& st = j.at("states");
    std::array<float, CavePlaceKind::STATES> usual{};
    for (const auto& [name, s] : st.items()) {
        if (name == "//") continue;
        PlaceState& o = placeStates_[state(name)];
        o.label = s.value("label", std::string());
        usual[state(name)] = s.value("weight", 1.0f);
        o.biomes.assign(underground_.size(), 1.0f);
        for (const auto& n : s.value("not", nlohmann::json::array())) o.biomes[biome(n.get<std::string>())] = 0.0f;
        const nlohmann::json swap = s.value("swap", nlohmann::json::object());
        for (const auto& [from, to] : swap.items()) {
            const int a = structures_.index(from), b = structures_.index(to.get<std::string>());
            if (a < 0 || b < 0) throw std::runtime_error("caves.json places: unknown structure in swap " + from);
            o.swap.emplace_back(a, b);
        }
        for (const auto& n : s.value("frozen", nlohmann::json::array())) o.frozen.push_back(static_cast<int>(biome(n.get<std::string>())));
        o.frozenLabel = s.value("frozenLabel", o.label);
        if (s.contains("bed")) o.bed = mats_.id(s["bed"].get<std::string>());
        if (s.contains("ice")) o.ice = mats_.id(s["ice"].get<std::string>());
    }
    for (CavePlaceKind& k : placeKinds_) k.states = usual;
    for (const auto& e : j.at("kinds")) {
        const nlohmann::json own = e.value("states", nlohmann::json::object());
        for (const auto& [name, w] : own.items())
            for (CavePlaceKind& k : placeKinds_)
                if (k.name == e.at("name").get<std::string>()) k.states[state(name)] = w.get<float>();
    }

    placeGrowth_.assign(underground_.size(), PlaceGrowth{});
    for (const auto& [name, g] : j.at("growth").items()) {
        if (name == "//") continue;
        PlaceGrowth& o = placeGrowth_[biome(name)];
        o.label = g.at("label").get<std::string>();
        o.share = g.value("share", 0.5f);
        for (const auto& m : g.at("skin")) o.skin.push_back(mats_.id(m.get<std::string>()));
        if (g.contains("drift")) o.drift = mats_.id(g["drift"].get<std::string>());
        for (const auto& f : g.value("features", nlohmann::json::array())) {
            o.features.push_back(loadCaveFeature(f, 20.0f));
            if (o.features.back().surface != CaveFeature::FLOOR) throw std::runtime_error("caves.json places: growth must stand on the floor: " + name);
        }
        if (g.contains("count")) o.count = ivec2(g["count"][0].get<int>(), g["count"][1].get<int>());
    }
    // Blocks of a rock fall are of the rock around it.
    for (size_t i = 0; i < underground_.size(); ++i) {
        const CaveRoom& r = underground_[i].rooms.front();
        placeGrowth_[i].blocks = r.rock.layers;
        if (r.rock.layers.empty()) placeGrowth_[i].blocks = {r.wall != AIR ? r.wall : stone_};
        const nlohmann::json own = j.at("growth").value(underground_[i].name, nlohmann::json::object());
        if (own.contains("blocks")) {
            placeGrowth_[i].blocks.clear();
            for (const auto& m : own["blocks"]) placeGrowth_[i].blocks.push_back(mats_.id(m.get<std::string>()));
        }
        placeGrowth_[i].floor = r.floor != AIR ? r.floor : placeGrowth_[i].blocks.front();
        CaveFeature& f = placeGrowth_[i].rubble;
        f.type = CaveFeature::Type::Rubble, f.surface = CaveFeature::FLOOR;
        f.materials = {placeGrowth_[i].blocks.front(), placeGrowth_[i].blocks[placeGrowth_[i].blocks.size() / 2], AIR};
        f.size = vec2(0.15f, 0.45f) * v;
    }
}

// Chooses the state of a finished place. floorAt(x, z, y, up, down, room) as in buildCavePlace.
void WorldGenerator::settleCavePlace(CavePlace& p, const std::function<double(double, double, double, int, int, int)>& floorAt) const {
    if (placeGrowth_.empty()) return;
    Rng rng(hashCombine(p.seed, 0x57A7E));
    const CavePlaceKind& k = *p.kind;
    const PlaceGrowth& g = placeGrowth_[static_cast<size_t>(p.biome)];
    double reach = k.radius;
    for (const CavePlace::Item& i : p.items) reach = std::max(reach, glm::length(dvec2(static_cast<double>(i.at.anchor.x) - p.pos.x, static_cast<double>(i.at.anchor.z) - p.pos.z)) + i.radius);
    std::array<float, CavePlaceKind::STATES> w = k.states;
    for (size_t s = 0; s < w.size(); ++s)
        if (!placeStates_[s].biomes.empty()) w[s] *= placeStates_[s].biomes[static_cast<size_t>(p.biome)];
    const bool swaps = std::any_of(p.items.begin(), p.items.end(), [&](const CavePlace::Item& i) {
        return std::any_of(placeStates_[CavePlaceKind::FRESH].swap.begin(), placeStates_[CavePlaceKind::FRESH].swap.end(), [&](const auto& e) { return e.first == i.at.structure; });
    });
    if (!swaps) w[CavePlaceKind::FRESH] = 0.0f; // nothing there that could still burn
    if (g.label.empty()) w[CavePlaceKind::OVERGROWN] = 0.0f;
    if (reach + 6.0 > MAX_REACH) w[CavePlaceKind::FLOODED] = 0.0f;
    // A fall of rock needs headroom, or it would close the passage.
    const float height = rng.range(8.0f, 14.0f);
    if (w[CavePlaceKind::BURIED] > 0.0f && floorAt(p.pos.x, p.pos.z, p.pos.y, 2, 2, static_cast<int>(height) + 22) < -1e29) w[CavePlaceKind::BURIED] = 0.0f;
    // Water must not cut into the way down of an entrance (as for pools, D-H3).
    std::vector<const CaveEntrance*> es;
    entrancesNear(p.pos.x - MAX_REACH, p.pos.z - MAX_REACH, p.pos.x + MAX_REACH, p.pos.z + MAX_REACH, es);
    for (const CaveEntrance* e : es)
        if (p.pos.y + 20.0 > e->lo.y && p.pos.y - 20.0 < e->hi.y) w[CavePlaceKind::FLOODED] = 0.0f;
    float total = 0.0f;
    for (const float x : w) total += x;
    if (total <= 0.0f) return;
    float roll = rng.uniform() * total;
    size_t s = 0;
    while (s + 1 < w.size() && (roll -= w[s]) >= 0.0f) ++s;
    if (w[s] <= 0.0f) return;
    p.state = static_cast<CavePlaceKind::State>(s);
    p.stateLabel = placeStates_[s].label;

    auto scatter = [&](const CaveFeature& f, float from, float to) {
        for (int t = 0; t < 5; ++t) {
            const float a = rng.range(0.0f, 6.2831853f), d = rng.range(from, to);
            const double x = std::floor(p.pos.x + std::cos(a) * d) + 0.5, z = std::floor(p.pos.z + std::sin(a) * d) + 0.5;
            const float size = glm::mix(f.size.x, f.size.y, rng.uniform() * rng.uniform());
            const double y = floorAt(x, z, p.pos.y, 6, 7, static_cast<int>(size) + 3);
            if (y < -1e29) continue;
            bool clear = true; // beside the things, not through them
            for (const CavePlace::Item& i : p.items)
                clear = clear && glm::length(dvec2(static_cast<double>(i.at.anchor.x) - x, static_cast<double>(i.at.anchor.z) - z)) > 0.55f * i.radius;
            if (!clear) continue;
            p.sprouts.push_back({dvec3(x, y, z), &f, size, rng.next()});
            return;
        }
    };
    switch (p.state) {
    case CavePlaceKind::FRESH:
        for (CavePlace::Item& i : p.items)
            for (const auto& [from, to] : placeStates_[s].swap)
                if (i.at.structure == from) {
                    i.at.structure = to, i.at.variant %= static_cast<int>(structures_.get(to).variants.size());
                    break;
                }
        break;
    case CavePlaceKind::OVERGROWN: {
        p.stateLabel = g.label;
        p.reach = static_cast<float>(std::min(reach + rng.range(4.0f, 10.0f), MAX_REACH));
        if (g.drift != AIR) { // blown in from one side
            const float a = rng.range(0.0f, 6.2831853f);
            p.heap = vec2(std::cos(a), std::sin(a)) * (0.45f * static_cast<float>(reach));
            p.heapRadius = std::min(static_cast<float>(reach) * rng.range(0.8f, 1.0f), 26.0f), p.heapHeight = rng.range(4.0f, 7.0f);
        }
        if (!g.features.empty())
            for (int n = rng.rangeInt(g.count.x, g.count.y); n > 0; --n) scatter(g.features[static_cast<size_t>(rng.rangeInt(0, static_cast<int>(g.features.size()) - 1))], 4.0f, 0.95f * p.reach);
        break;
    }
    case CavePlaceKind::BURIED: {
        const float a = rng.range(0.0f, 6.2831853f);
        p.heap = vec2(std::cos(a), std::sin(a)) * (0.42f * static_cast<float>(reach));
        p.heapRadius = std::min(static_cast<float>(reach) * rng.range(0.8f, 1.0f), 22.0f), p.heapHeight = height;
        for (int n = rng.rangeInt(4, 8); n > 0; --n) scatter(g.rubble, 6.0f, static_cast<float>(reach) + 12.0f);
        break;
    }
    case CavePlaceKind::FLOODED: {
        const auto& cold = placeStates_[s].frozen;
        const bool ice = placeStates_[s].ice != AIR && std::find(cold.begin(), cold.end(), p.biome) != cold.end();
        if (ice) p.stateLabel = placeStates_[s].frozenLabel;
        p.liquid = ice ? placeStates_[s].ice : pools_.water;
        p.depth = ice ? rng.rangeInt(2, 3) : rng.rangeInt(3, 5);
        p.reach = static_cast<float>(std::min(reach + 5.0, MAX_REACH));
        for (CavePlace::Item& i : p.items) i.at.anchor.y = static_cast<i64>(std::floor(p.pos.y + 0.01)) - p.depth;
        break;
    }
    default: break;
    }
}

// Before the things are set down: the basin of a flooded place.
void WorldGenerator::digCavePlace(MaterialId* ws, int level, i64vec3 origin, const CavePlace& p) const {
    if (p.state != CavePlaceKind::FLOODED || p.liquid == AIR) return;
    const float s = static_cast<float>(1 << level);
    const vec3 rel(dvec3(origin) - p.pos);
    const MaterialId rock = placeGrowth_[static_cast<size_t>(p.biome)].blocks.front();
    const MaterialId ground = placeGrowth_[static_cast<size_t>(p.biome)].floor;
    const MaterialId mud = placeStates_[CavePlaceKind::FLOODED].bed;
    constexpr float RIM = 4.0f; // solid rim around the water, then sloping down
    for (int z = 0; z < CHUNK_SIZE; ++z)
        for (int x = 0; x < CHUNK_SIZE; ++x) {
            const vec2 q(rel.x + (static_cast<float>(x) + 0.5f) * s, rel.z + (static_cast<float>(z) + 0.5f) * s);
            const float d = outline(q, p.reach, p.seed), out = (d - 1.0f) * p.reach;
            if (out > RIM + FOOT) continue;
            const float bed = -static_cast<float>(p.depth) * std::clamp((1.0f - d) * 5.0f, 0.0f, 1.0f); // rounded shore
            const float top = d < 1.0f ? bed : -std::max(out - RIM, 0.0f);                               // of the ground
            for (int y = 0; y < CHUNK_SIZE; ++y) {
                const float h = rel.y + (static_cast<float>(y) + 0.5f) * s;
                if (h > 0.0f || h < -static_cast<float>(p.depth) - FOOT) continue;
                MaterialId& m = ws[voxelIndex(x, y, z)];
                if (d < 1.0f && h < top && h > top - s && mud != AIR && p.liquid == pools_.water) m = mud; // settled silt
                else if (h < top) {
                    if (m == AIR || mats_.isPlant(m)) m = h > top - 1.6f * s ? ground : rock;
                } else if (d < 1.0f)
                    m = AIR;
            }
        }
}

// Afterwards: water, heaps, and what has grown over it all.
void WorldGenerator::weatherCavePlace(MaterialId* ws, int level, i64vec3 origin, const CavePlace& p) const {
    if (p.state == CavePlaceKind::LEFT || p.state == CavePlaceKind::FRESH) return;
    const PlaceGrowth& g = placeGrowth_[static_cast<size_t>(p.biome)];
    const int step = 1 << level;
    const float s = static_cast<float>(step);
    const vec3 rel(dvec3(origin) - p.pos);
    auto each = [&](vec3 lo, vec3 hi, auto&& f) { // voxels of the chunk in [lo, hi] around the place
        const ivec3 a = glm::max(ivec3(glm::floor((lo - rel) / s)), ivec3(0)), b = glm::min(ivec3(glm::floor((hi - rel) / s)), ivec3(CHUNK_SIZE - 1));
        for (int z = a.z; z <= b.z; ++z)
            for (int y = a.y; y <= b.y; ++y)
                for (int x = a.x; x <= b.x; ++x) f(ws[voxelIndex(x, y, z)], ivec3(x, y, z), rel + (vec3(x, y, z) + 0.5f) * s);
    };
    if (p.state == CavePlaceKind::FLOODED && p.liquid != AIR) {
        const float r = 1.25f * p.reach;
        each(vec3(-r, -static_cast<float>(p.depth) - 0.5f, -r), vec3(r, 0.0f, r), [&](MaterialId& m, ivec3, vec3 q) {
            if (m != AIR && !mats_.isPlant(m)) return;
            // The ground is solid down here: any air below the level is water, also what the things have pressed out of the shore.
            if (q.y < 0.0f && outline(vec2(q.x, q.z), p.reach, p.seed) < 1.0f) m = p.liquid;
        });
        return;
    }
    if (p.heapHeight > 0.0f) {
        const vec3 c(p.heap.x, 0.0f, p.heap.y);
        const float r = 1.25f * p.heapRadius;
        const bool blocks = p.state == CavePlaceKind::BURIED;
        auto top = [&](vec2 q) {
            const float d = std::min(outline(q - p.heap, p.heapRadius, p.seed), 1.0f);
            return blocks ? p.heapHeight * (1.0f - d * d) - 1.5f : p.heapHeight * (1.0f - d * d) * (1.0f - 0.5f * d);
        };
        each(c - vec3(r, FOOT, r), c + vec3(r, p.heapHeight + 6.0f, r), [&](MaterialId& m, ivec3, vec3 q) {
            if (m != AIR && !mats_.isPlant(m)) return; // the things stay where they are, up to their necks
            if (outline(vec2(q.x, q.z) - p.heap, p.heapRadius, p.seed) >= 1.0f) return;
            if (!blocks) {
                const float ripple = 0.5f * std::sin(0.8f * (q.x * p.heap.x + q.z * p.heap.y) / std::max(glm::length(p.heap), 1.0f) + 2.0f * valueNoise3(q * 0.12f, p.seed));
                if (q.y < top(vec2(q.x, q.z)) + ripple) m = g.drift;
                return;
            }
            // Broken blocks: cells of a jittered grid, whole or not at all, with gaps between them.
            constexpr float CELL = 5.5f;
            const vec3 e = q / CELL;
            const ivec3 b(glm::floor(e));
            float d1 = 1e9f, d2 = 1e9f;
            vec3 mid(0.0f);
            u64 id = 0;
            for (int dz = -1; dz <= 1; ++dz)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const ivec3 o = b + ivec3(dx, dy, dz);
                        const u64 h = hash3(o.x, o.y, o.z, p.seed);
                        const vec3 at = vec3(o) + vec3(hashToFloat(h), hashToFloat(hashCombine(h, 1)), hashToFloat(hashCombine(h, 2)));
                        const float d = glm::length((at - e) * vec3(1.0f, 1.35f, 1.0f));
                        if (d < d1) d2 = d1, d1 = d, mid = at * CELL, id = h;
                        else d2 = std::min(d2, d);
                    }
            const float t = top(vec2(mid.x, mid.z));
            if (mid.y > t) return;
            if (d2 - d1 < 0.16f && mid.y > t - CELL) return; // a gap; deeper down it is filled up
            m = g.blocks[hashCombine(id, 3) % g.blocks.size()];
        });
    }
    if (p.state == CavePlaceKind::OVERGROWN && level <= 1 && !g.skin.empty()) {
        const float r = p.reach;
        each(vec3(-r, -12.0f, -r), vec3(r, 22.0f, r), [&](MaterialId& m, ivec3 v, vec3 q) {
            if (m == AIR || mats_.isPlant(m) || mats_.isLiquid(m)) return;
            const float d = glm::length(vec2(q.x, q.z)) / r;
            if (d > 1.0f) return;
            if (v.y + 1 < CHUNK_SIZE) { // only what lies open (unknown beyond the chunk: assume so)
                const MaterialId over = ws[voxelIndex(v.x, v.y + 1, v.z)];
                if (over != AIR && !mats_.isPlant(over)) return;
            }
            const u64 h = hash3(static_cast<i64>(std::floor(q.x)), static_cast<i64>(std::floor(q.y)), static_cast<i64>(std::floor(q.z)), p.seed);
            const float cover = 0.5f + 0.75f * valueNoise3(q * 0.17f, p.seed) + 0.3f * (hashToFloat(h) - 0.5f);
            if (cover < g.share * (1.15f - 0.8f * d * d)) m = g.skin[hashCombine(h, 1) % g.skin.size()];
        });
    }
    for (const CavePlace::Sprout& f : p.sprouts)
        drawCaveFeature(ws, vec3(dvec3(origin) - f.pos), step, *f.feature, vec3(0, 1, 0), f.size, f.size * 2.0f, false, f.seed);
}

} // namespace vox
