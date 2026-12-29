// Traces and small places in caves (D-H13): camps, a last rest, dens, offerings, cave paintings, fossils, way marks.
// One candidate per cell of a world-wide grid. It looks for a level bit of cave floor (or a wall) with the exact cave
// fields, then every part of the place finds its own floor, so nothing floats. Pictures are painted onto the rock
// itself from small bitmaps. A second, finer grid holds way marks that point to a place nearby.
// Data: assets/caves.json "places".
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vox {
namespace {
constexpr double PLACE_REACH = 64.0; // voxels: parts and pictures lie within this distance of the place's middle
constexpr int FOOTING = 5;           // voxels a prop's ground is levelled (up and down)

ivec2 turn(int x, int z, int r) { // like rotateXZ in WorldGenerator.cpp
    switch (r & 3) {
    case 0: return {x, z};
    case 1: return {-z, x};
    case 2: return {-x, -z};
    default: return {z, -x};
    }
}
// Rotation that turns the front of a model (-z) towards `dir`.
int facing(vec2 dir) {
    int best = 0;
    float most = -1e9f;
    for (int r = 0; r < 4; ++r) {
        const ivec2 f = turn(0, -1, r);
        if (const float d = glm::dot(vec2(f), dir); d > most) most = d, best = r;
    }
    return best;
}
} // namespace

void WorldGenerator::loadCavePlaces(const nlohmann::json& j) {
    const float v = 1.0f / voxelSize_;
    auto range = [&](const nlohmann::json& o, const char* key, vec2 f) { return o.contains(key) ? vec2(o[key][0].get<float>(), o[key][1].get<float>()) * v : f; };
    for (int g = 0; g < 2; ++g) {
        const auto& c = j.at(g ? "markCell" : "cell");
        placeCell_[g] = dvec3(c[0].get<double>(), c[1].get<double>(), c[0].get<double>()) * static_cast<double>(v);
        placeChance_[g] = j.value(g ? "markChance" : "chance", 0.5f);
        if (placeCell_[g].x < 2.0 * PLACE_REACH) throw std::runtime_error("caves.json places: cells must be at least 12.8 m wide");
    }
    std::unordered_map<std::string, int> patterns;
    for (const auto& [name, rows] : j.at("patterns").items()) {
        CavePattern p;
        for (const auto& row : rows) p.rows.push_back(row.get<std::string>()), p.width = std::max(p.width, static_cast<int>(p.rows.back().size()));
        patterns[name] = static_cast<int>(cavePatterns_.size());
        cavePatterns_.push_back(std::move(p));
    }
    for (const auto& e : j.at("kinds")) {
        CavePlaceKind k;
        k.name = e.at("name").get<std::string>(), k.label = e.value("label", k.name);
        k.weight = e.value("weight", 1.0f), k.mark = e.value("mark", false), k.wall = e.value("wall", false), k.flood = e.value("flood", false);
        k.depth = range(e, "depth", vec2(4.0f, 1e6f) * v), k.radius = e.value("radius", 1.2f) * v, k.room = e.value("room", 2.0f) * v;
        k.biomes.assign(underground_.size(), e.contains("biomes") ? 0.0f : 1.0f);
        const nlohmann::json only = e.value("biomes", nlohmann::json::object());
        for (const auto& [name, w] : only.items()) {
            const auto it = std::find_if(underground_.begin(), underground_.end(), [&](const UndergroundBiome& u) { return u.name == name; });
            if (it == underground_.end()) throw std::runtime_error("caves.json places: unknown underground biome " + name);
            k.biomes[static_cast<size_t>(it - underground_.begin())] = w.get<float>();
        }
        for (const auto& name : e.value("not", nlohmann::json::array()))
            for (size_t i = 0; i < underground_.size(); ++i)
                if (underground_[i].name == name.get<std::string>()) k.biomes[i] = 0.0f;
        for (const auto& p : e.value("parts", nlohmann::json::array())) {
            CavePlaceKind::Part q;
            for (const auto& s : p.at("structures")) {
                q.structures.push_back(structures_.index(s.get<std::string>()));
                if (q.structures.back() < 0) throw std::runtime_error("caves.json places: unknown structure " + s.get<std::string>());
            }
            q.chance = p.value("chance", 1.0f), q.distance = range(p, "distance", vec2(0.0f)), q.wall = p.value("wall", false);
            if (p.contains("count")) q.count = ivec2(p["count"][0].get<int>(), p["count"][1].get<int>());
            k.parts.push_back(std::move(q));
        }
        if (e.contains("picture")) {
            const auto& p = e["picture"];
            for (const auto& s : p.at("patterns")) {
                if (!patterns.contains(s.get<std::string>())) throw std::runtime_error("caves.json places: unknown pattern " + s.get<std::string>());
                k.patterns.push_back(patterns[s.get<std::string>()]);
            }
            for (size_t i = 0; i < p.at("materials").size() && i < 3; ++i) k.paint[i] = mats_.id(p["materials"][i].get<std::string>());
            if (p.contains("count")) k.pictures = ivec2(p["count"][0].get<int>(), p["count"][1].get<int>());
            k.pixel = p.contains("pixel") ? ivec2(p["pixel"][0].get<int>(), p["pixel"][1].get<int>()) : ivec2(1);
            k.height = range(p, "height", vec2(0.6f, 1.2f) * v), k.pictureChance = p.value("chance", 1.0f), k.onFloor = p.value("onFloor", false);
        }
        placeKinds_.push_back(std::move(k));
    }
    if (j.contains("states")) loadCavePlaceStates(j); // D-H29
}

// Exact cave field on a column: 1 = air, 0 = rock, 2 = liquid, 3 = above the ground.
static u8 stateOf(const CaveSample& s) {
    return s.state == CaveSample::ROCK ? 0 : s.state == CaveSample::AIR ? 1 : s.state == CaveSample::LIQUID ? 2 : 3;
}

double WorldGenerator::caveFloorAt(dvec3 p, int up, int down, int room) const {
    const int n = up + down + room + 1;
    const double x = std::floor(p.x) + 0.5, z = std::floor(p.z) + 0.5, y0 = std::floor(p.y) + up + room + 0.5;
    const Composed c = compose(sampleRaw(x, z), x, z, false);
    std::vector<double> ys(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) ys[static_cast<size_t>(i)] = y0 - i;
    const std::vector<double> xs(ys.size(), x), zs(ys.size(), z);
    const std::vector<float> ground(ys.size(), c.rawHeight);
    const std::vector<BiomeId> top(ys.size(), static_cast<BiomeId>(c.biome));
    std::vector<CaveSample> got(ys.size());
    sampleBuiltCaves(n, xs.data(), ys.data(), zs.data(), ground.data(), top.data(), got.data());
    int open = 0;
    for (size_t i = 0; i < got.size(); ++i) {
        const u8 s = stateOf(got[i]);
        if (s == 1) ++open;
        else if (s == 0 && open >= room) return ys[i] + 0.5;
        else open = 0;
    }
    return -1e30;
}

WorldGenerator::CavePlace WorldGenerator::buildCavePlace(int grid, i64vec3 cell) const {
    CavePlace out;
    const u64 h = hash3(cell.x, cell.y, cell.z, static_cast<u64>(seed_) ^ (0x7ACEull + static_cast<u64>(grid)));
    Rng rng(h);
    if (rng.uniform() > placeChance_[grid]) return out;
    const dvec3 size = placeCell_[grid], lo = dvec3(cell) * size;

    std::vector<double> xs, ys, zs;
    std::vector<float> ground;
    std::vector<BiomeId> top;
    std::vector<CaveSample> got;
    auto ask = [&](const std::vector<dvec3>& p) {
        xs.clear(), ys.clear(), zs.clear(), ground.clear(), top.clear();
        double cx = 1e300, cz = 1e300;
        Composed c;
        for (const dvec3& q : p) {
            if (q.x != cx || q.z != cz) cx = q.x, cz = q.z, c = compose(sampleRaw(cx, cz), cx, cz, false);
            xs.push_back(q.x), ys.push_back(q.y), zs.push_back(q.z), ground.push_back(c.rawHeight), top.push_back(static_cast<BiomeId>(c.biome));
        }
        got.resize(p.size());
        sampleBuiltCaves(static_cast<int>(p.size()), xs.data(), ys.data(), zs.data(), ground.data(), top.data(), got.data());
    };
    std::vector<dvec3> pts;
    auto floorAt = [&](double x, double z, double y, int up, int down, int room) { return caveFloorAt(dvec3(x, y, z), up, down, room); };
    // Wall around p, looked for level at the height of p: where it is and which way it faces.
    auto wallAt = [&](dvec3 p, float reach, dvec3& at, vec3& normal) {
        constexpr int RAYS = 16;
        const int n = static_cast<int>(reach / 2.0f);
        pts.clear();
        for (int r = 0; r < RAYS; ++r)
            for (int i = 1; i <= n; ++i) {
                const double a = r * 6.2831853 / RAYS;
                pts.push_back(p + dvec3(std::cos(a) * 2.0 * i, 0.0, std::sin(a) * 2.0 * i));
            }
        ask(pts);
        std::array<int, RAYS> hit;
        int best = -1;
        for (int r = 0; r < RAYS; ++r) {
            hit[r] = n + 1;
            for (int i = 0; i < n && hit[r] > n; ++i)
                if (stateOf(got[r * n + i]) == 0) hit[r] = i + 1;
            if (best < 0 || hit[r] < hit[best]) best = r;
        }
        if (hit[best] > n) return false;
        // Plane through the neighbouring hits.
        const int a = (best + RAYS - 1) % RAYS, b = (best + 1) % RAYS;
        auto point = [&](int r) { return vec2(std::cos(r * 6.2831853f / RAYS), std::sin(r * 6.2831853f / RAYS)) * (2.0f * static_cast<float>(hit[r])); };
        vec2 dir = -point(best);
        if (hit[a] <= n && hit[b] <= n) {
            const vec2 along = point(b) - point(a);
            dir = vec2(-along.y, along.x);
            if (glm::dot(dir, point(best)) > 0.0f) dir = -dir;
        }
        if (glm::length(dir) < 0.5f) return false;
        dir = glm::normalize(dir);
        at = p + dvec3(point(best).x, 0.0, point(best).y);
        normal = vec3(dir.x, 0.0f, dir.y);
        return true;
    };

    const int n = static_cast<int>(size.y / 2.0);
    for (int attempt = 0; attempt < 7 && !out.kind; ++attempt) {
        const double x = std::floor(lo.x + rng.uniform() * size.x) + 0.5, z = std::floor(lo.z + rng.uniform() * size.z) + 0.5;
        pts.clear();
        for (int i = 0; i < n; ++i) pts.push_back(dvec3(x, std::floor(lo.y) + 2.0 * i + 0.5, z));
        ask(pts);
        const std::vector<CaveSample> column = got;
        const float surface = ground[0];
        for (int i = 1; i < n && !out.kind; ++i) {
            if (stateOf(column[i]) != 1 || stateOf(column[i - 1]) != 0) continue;
            const float depth = surface - static_cast<float>(pts[i].y);
            const dvec3 rough = dvec3(x, std::floor(lo.y) + 2.0 * i, z);
            const int biome = column[i].underground;
            float total = 0.0f;
            const bool flood = grid == 0 && genesis_.enabled && onFloodedFloor(rough);
            for (const CavePlaceKind& k : placeKinds_)
                if (k.mark == (grid == 1) && (flood || !k.flood) && depth >= k.depth.x && depth <= k.depth.y) total += k.weight * k.biomes[biome];
            if (total <= 0.0f) continue;
            float roll = rng.uniform() * total;
            const CavePlaceKind* kind = nullptr;
            for (const CavePlaceKind& k : placeKinds_) {
                if (k.mark != (grid == 1) || (k.flood && !flood) || depth < k.depth.x || depth > k.depth.y || k.biomes[biome] <= 0.0f) continue;
                kind = &k, roll -= k.weight * k.biomes[biome];
                if (roll < 0.0f) break;
            }
            if (!kind) continue;
            const CavePlaceKind& k = *kind;
            const double y = floorAt(x, z, rough.y, 3, 4, static_cast<int>(k.room));
            if (y < -1e29 || !mineLabelAt(dvec3(x, y + 4.0, z)).empty() || !wonderLabelAt(dvec3(x, y + 4.0, z)).empty() || !catacombLabelAt(dvec3(x, y + 4.0, z)).empty() || !seaCaveLabelAt(dvec3(x, y + 4.0, z)).empty()) continue; // they have their own things (D-H15, D-H17)
            // Level enough all around?
            bool level = true;
            for (int q = 0; q < 6 && level; ++q) {
                const double a = q * 1.0471976 + 0.3, fy = floorAt(x + std::cos(a) * k.radius, z + std::sin(a) * k.radius, y, 4, 4, 8);
                level = fy > -1e29;
            }
            if (!level) continue;
            CavePlace p;
            p.pos = dvec3(x, y, z), p.seed = rng.next(), p.biome = biome;
            const bool picture = !k.patterns.empty() && rng.uniform() < k.pictureChance;
            if (k.wall || (picture && !k.onFloor)) {
                if (!wallAt(p.pos + dvec3(0, 11.5, 0), 46.0f, p.wall, p.normal)) continue;
                // The wall must stand behind the whole place, not only at one height.
                dvec3 w2;
                vec3 n2;
                if (!wallAt(p.pos + dvec3(0, 4.5, 0), 50.0f, w2, n2) || glm::dot(n2, p.normal) < 0.6f) continue;
                if (picture && k.pictures.y > 1) { // pictures need a fairly even, upright face
                    const vec3 side(-p.normal.z, 0.0f, p.normal.x);
                    bool even = std::abs(glm::dot(vec3(w2 - p.wall), p.normal)) < 6.0f;
                    for (const vec3& o : {vec3(0, 19, 0), side * 13.0f + vec3(0, 11.5f, 0), side * -13.0f + vec3(0, 11.5f, 0)})
                        even = even && wallAt(p.pos + dvec3(o), 50.0f, w2, n2) && glm::dot(n2, p.normal) > 0.55f && std::abs(glm::dot(vec3(w2 - p.wall), p.normal)) < 7.0f;
                    if (!even) continue;
                }
            }
            bool whole = true; // parts that always belong to it must find a place
            for (const CavePlaceKind::Part& part : k.parts) {
                if (rng.uniform() > part.chance) continue;
                const size_t before = p.items.size();
                for (int c = rng.rangeInt(part.count.x, part.count.y); c > 0; --c) {
                    for (int t = 0; t < 8; ++t) {
                        const Structure& s = structures_.get(part.structures[static_cast<size_t>(rng.rangeInt(0, static_cast<int>(part.structures.size()) - 1))]);
                        const float a = rng.range(0.0f, 6.2831853f), d = rng.range(part.distance.x, part.distance.y);
                        dvec3 at = p.pos + dvec3(std::cos(a) * d, 0.0, std::sin(a) * d);
                        vec2 dir(-std::cos(a), -std::sin(a)); // towards the middle
                        if (part.wall) {
                            const vec3 side(-p.normal.z, 0.0f, p.normal.x);
                            const float back = 0.35f * s.radiusMeters / voxelSize_ + 1.0f;
                            at = p.wall + dvec3(side * ((rng.chance(0.5f) ? d : -d) + 1.5f * static_cast<float>(t) * rng.range(-1.0f, 1.0f))) + dvec3(p.normal * back);
                            dir = vec2(p.normal.x, p.normal.z);
                        } else if (d < 1.0f)
                            dir = vec2(std::cos(a), std::sin(a));
                        // Floor under it: the middle of five spots, which must not differ much.
                        std::array<double, 5> f;
                        const double w = std::max(0.5 * s.radiusMeters / voxelSize_, 1.0);
                        for (int q = 0; q < 5; ++q) f[q] = floorAt(at.x + (q == 1 ? w : q == 2 ? -w : 0.0), at.z + (q == 3 ? w : q == 4 ? -w : 0.0), p.pos.y, 5, 6, 9);
                        std::sort(f.begin(), f.end());
                        if (f[part.wall ? 1 : 0] < -1e29 || f[4] - f[part.wall ? 1 : 0] > 3.5) continue; // one side may be in the wall
                        const double fy = f[part.wall ? 2 : 1];
                        // Not on top of another part.
                        bool clear = true;
                        for (const CavePlace::Item& o : p.items) clear = clear && glm::length(vec2(dvec2(o.at.anchor.x - at.x, o.at.anchor.z - at.z))) > o.radius + 0.7f * s.radiusMeters / voxelSize_;
                        if (!clear) continue;
                        CavePlace::Item item;
                        item.at.structure = static_cast<int>(&s - &structures_.get(0));
                        item.at.variant = static_cast<int>(rng.next() % s.variants.size());
                        item.at.rotation = facing(dir);
                        item.at.anchor = i64vec3(glm::floor(dvec3(at.x, fy + 0.01, at.z)));
                        item.radius = 0.7f * s.radiusMeters / voxelSize_;
                        p.items.push_back(item);
                        break;
                    }
                }
                whole = whole && (part.chance < 1.0f || p.items.size() > before);
            }
            if (!whole) continue;
            p.picture = picture, p.kind = &k, p.valid = true;
            settleCavePlace(p, floorAt);
            out = std::move(p);
        }
    }
    if (grid == 1 && out.kind) { // a way mark is only worth something if it leads somewhere
        const CavePlace* goal = nullptr;
        std::vector<const CavePlace*> near;
        cavePlacesNear(out.pos - 700.0, out.pos + 700.0, near, 0);
        for (const CavePlace* p : near)
            if (const double d = glm::length(p->pos - out.pos); d > 90.0 && (!goal || d < glm::length(goal->pos - out.pos))) goal = p;
        if (!goal) return CavePlace{};
        out.normal = vec3(glm::normalize(vec2(goal->pos.x - out.pos.x, goal->pos.z - out.pos.z) + vec2(1e-3f, 0.0f)), 0.0f);
        out.normal = vec3(out.normal.x, 0.0f, out.normal.y);
    }
    return out;
}

const WorldGenerator::CavePlace& WorldGenerator::cavePlace(int grid, i64vec3 cell) const {
    const u64 key = hash3(cell.x, cell.y, cell.z, 0x7ACEull + static_cast<u64>(grid));
    {
        std::lock_guard lock(placeMutex_);
        if (const auto it = cavePlaces_.find(key); it != cavePlaces_.end()) return *it->second;
    }
    auto made = std::make_unique<CavePlace>(buildCavePlace(grid, cell));
    std::lock_guard lock(placeMutex_);
    return *cavePlaces_.emplace(key, std::move(made)).first->second;
}

void WorldGenerator::cavePlacesNear(dvec3 lo, dvec3 hi, std::vector<const CavePlace*>& out, int only) const {
    if (placeKinds_.empty()) return;
    for (int g = 0; g < 2; ++g) {
        if (only >= 0 && g != only) continue;
        const i64vec3 a(glm::floor(lo / placeCell_[g])), b(glm::floor(hi / placeCell_[g]));
        for (i64 z = a.z; z <= b.z; ++z)
            for (i64 y = a.y; y <= b.y; ++y)
                for (i64 x = a.x; x <= b.x; ++x)
                    if (const CavePlace& p = cavePlace(g, {x, y, z}); p.kind && glm::all(glm::greaterThanEqual(p.pos, lo)) && glm::all(glm::lessThanEqual(p.pos, hi))) out.push_back(&p);
    }
}

void WorldGenerator::cavePlacesNear(dvec3 center, double radius, std::vector<CavePlaceInfo>& out) const {
    std::vector<const CavePlace*> found;
    cavePlacesNear(center - radius, center + radius, found, -1);
    trailSignsNear(center - radius, center + radius, true, true, found);
    for (const CavePlace* p : found)
        if (glm::length(p->pos - center) <= radius) out.push_back({p->kind->name, p->kind->label, p->pos, p->kind->wall || (p->picture && !p->kind->onFloor) ? p->normal : vec3(0.0f), p->wall, p->kind->mark, p->state, p->stateLabel});
}

void WorldGenerator::drawCavePlace(MaterialId* ws, int level, i64vec3 origin, const CavePlace& p) const {
    const int step = 1 << level;
    const i64 size = static_cast<i64>(CHUNK_SIZE) * step;
    auto voxel = [&](i64 x, i64 y, i64 z) -> MaterialId* {
        if (x < origin.x || y < origin.y || z < origin.z || x >= origin.x + size || y >= origin.y + size || z >= origin.z + size) return nullptr;
        return &ws[voxelIndex(static_cast<int>(x - origin.x) >> level, static_cast<int>(y - origin.y) >> level, static_cast<int>(z - origin.z) >> level)];
    };
    const i64vec3 originL = floorDiv(origin, static_cast<i64>(step));
    digCavePlace(ws, level, origin, p);
    for (const CavePlace::Item& it : p.items) {
        const VoxelModel& m = structures_.get(it.at.structure).variants[it.at.variant].mips[0];
        const ivec3 a = m.anchor(), sz = m.size();
        if (level == 0) {
            // Level the ground under the prop: clear what bulges into it, fill what sags below it.
            for (int z = 0; z < sz.z; ++z)
                for (int x = 0; x < sz.x; ++x) {
                    int foot = -1;
                    for (int y = a.y; y < std::min(a.y + 3, sz.y) && foot < 0; ++y)
                        if (m.get(x, y, z) != AIR) foot = y - a.y;
                    if (foot < 0) continue;
                    const ivec2 o = turn(x - a.x, z - a.z, it.at.rotation);
                    const i64 wx = it.at.anchor.x + o.x, wz = it.at.anchor.z + o.y;
                    for (int y = 0; y < FOOTING; ++y)
                        if (MaterialId* v = voxel(wx, it.at.anchor.y + y, wz)) *v = AIR;
                    MaterialId under = AIR;
                    for (int y = 1; y <= FOOTING + 1 && under == AIR; ++y)
                        if (const MaterialId* v = voxel(wx, it.at.anchor.y - y, wz); v && !mats_.isPlant(*v) && !mats_.isLiquid(*v)) under = *v;
                    if (under == AIR) under = stoneDark_;
                    if (foot == 0)
                        for (int y = 1; y <= FOOTING; ++y)
                            if (MaterialId* v = voxel(wx, it.at.anchor.y - y, wz); v && (*v == AIR || mats_.isPlant(*v))) *v = under;
                }
        }
        stamp(ws, level, originL, it.at);
    }
    weatherCavePlace(ws, level, origin, p);
    if (!p.picture || level > 1) return;
    // Pictures: bitmaps side by side on the wall (or a sign on the floor), drawn into the rock surface.
    const CavePlaceKind& k = *p.kind;
    Rng rng(p.seed);
    const vec3 n = k.onFloor ? vec3(0, 1, 0) : p.normal;
    const vec3 u = k.onFloor ? p.normal : vec3(-n.z, 0.0f, n.x), v = k.onFloor ? vec3(-p.normal.z, 0.0f, p.normal.x) : vec3(0, 1, 0);
    const int count = rng.rangeInt(k.pictures.x, k.pictures.y);
    float at = 0.0f;
    struct Shot {
        const CavePattern* p;
        float left, bottom, px;
        bool flip;
    };
    std::vector<Shot> shots;
    for (int i = 0; i < count; ++i) {
        const CavePattern& q = cavePatterns_[k.patterns[static_cast<size_t>(rng.rangeInt(0, static_cast<int>(k.patterns.size()) - 1))]];
        const float px = static_cast<float>(rng.rangeInt(k.pixel.x, k.pixel.y));
        shots.push_back({&q, at, rng.range(k.height.x, k.height.y), px, !k.onFloor && rng.chance(0.5f)});
        at += (static_cast<float>(q.width) + rng.range(1.0f, 3.0f)) * px;
    }
    const float half = std::min(0.5f * at, static_cast<float>(PLACE_REACH) - 14.0f);
    const dvec3 base = k.onFloor ? p.pos + dvec3(p.normal) * 2.0 : dvec3(p.wall.x, p.pos.y, p.wall.z);
    const vec3 rel(dvec3(origin) - base);
    constexpr float RELIEF = 9.0f; // voxels the wall may bulge or recede within a picture
    const i64vec3 face = glm::abs(n.y) > 0.5f ? i64vec3(0, 1, 0) : std::abs(n.x) > std::abs(n.z) ? i64vec3(n.x > 0 ? 1 : -1, 0, 0) : i64vec3(0, 0, n.z > 0 ? 1 : -1);
    for (int z = 0; z < CHUNK_SIZE; ++z)
        for (int y = 0; y < CHUNK_SIZE; ++y)
            for (int x = 0; x < CHUNK_SIZE; ++x) {
                const vec3 q = rel + (vec3(x, y, z) + 0.5f) * static_cast<float>(step);
                const float d = glm::dot(q, n), s = glm::dot(q, u), t = glm::dot(q, v);
                if (std::abs(d) > RELIEF || std::abs(s) > half) continue;
                MaterialId& m = ws[voxelIndex(x, y, z)];
                if (m == AIR || mats_.isPlant(m) || mats_.isLiquid(m)) continue;
                for (const Shot& e : shots) {
                    const float rows = static_cast<float>(e.p->rows.size());
                    const int cx = static_cast<int>(std::floor((s + half - e.left) / e.px)), cy = static_cast<int>(std::floor((t - (k.onFloor ? -0.5f * rows * e.px : e.bottom)) / e.px));
                    if (cx < 0 || cx >= e.p->width || cy < 0 || cy >= static_cast<int>(rows)) continue;
                    const std::string& row = e.p->rows[e.p->rows.size() - 1 - static_cast<size_t>(cy)];
                    const int c = e.flip ? e.p->width - 1 - cx : cx;
                    const char ch = c < static_cast<int>(row.size()) ? row[static_cast<size_t>(c)] : '.';
                    if (ch < '1' || ch > '3' || k.paint[static_cast<size_t>(ch - '1')] == AIR) continue;
                    // Only what one sees: air in front of it (unknown beyond the chunk: assume so).
                    const i64vec3 o = i64vec3(x, y, z) + face;
                    if (o.x >= 0 && o.y >= 0 && o.z >= 0 && o.x < CHUNK_SIZE && o.y < CHUNK_SIZE && o.z < CHUNK_SIZE) {
                        const MaterialId f = ws[voxelIndex(static_cast<int>(o.x), static_cast<int>(o.y), static_cast<int>(o.z))];
                        if (f != AIR && !mats_.isPlant(f)) continue;
                    }
                    // Faded with age.
                    const i64vec3 w = origin + i64vec3(x, y, z) * static_cast<i64>(step);
                    if (hashToFloat(hash3(w.x, w.y, w.z, p.seed)) > 0.08f) m = k.paint[static_cast<size_t>(ch - '1')];
                }
            }
}

void WorldGenerator::drawCavePlaces(MaterialId* ws, int level, i64vec3 origin, std::vector<const CavePlace*>& near) const {
    near.clear();
    const dvec3 lo(origin), hi = lo + dvec3(CHUNK_SIZE << level);
    cavePlacesNear(lo - PLACE_REACH, hi + PLACE_REACH, near, -1);
    trailSignsNear(lo - PLACE_REACH, hi + PLACE_REACH, true, false, near);
    for (const CavePlace* p : near) drawCavePlace(ws, level, origin, *p);
}

} // namespace vox
