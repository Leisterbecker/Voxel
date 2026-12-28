// Chambers (D-H34): placement and queries. See CaveChambers.hpp; what stands in them is in ChamberModels.cpp. Part of
// WorldGenerator. Lengths in voxels.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vox {
namespace {
using Kind = CaveChamber::Kind;
constexpr float SHELL = 12.0f;   // rock around a chamber that no cave opens
constexpr float SEAL = 10.0f, CORRIDOR = 30.0f; // rock and masonry before the corridor of a treasury, its length
} // namespace

void WorldGenerator::loadChambers(const nlohmann::json& j) {
    ChamberSettings s;
    const float v = 1.0f / voxelSize_;
    s.chance = j.at("chance").get<float>(), s.roof = j.at("roof").get<float>() * v, s.holes = j.at("holes").get<float>();
    static const char* names[5] = {"treasury", "mushroom_garden", "ice_tomb", "cave_hermitage", "buried_forest"};
    for (const auto& t : j.at("types")) {
        ChamberType c;
        c.name = t.at("name").get<std::string>(), c.label = t.at("label").get<std::string>();
        const auto kind = std::find(std::begin(names), std::end(names), c.name);
        if (kind == std::end(names)) throw std::runtime_error("caves.json chambers: unknown type " + c.name);
        c.kind = static_cast<Kind>(kind - std::begin(names));
        for (const auto& n : t.at("states")) c.states.push_back(n.get<std::string>());
        c.size = vec3(t.at("size")[0].get<float>(), t.at("size")[2].get<float>(), t.at("size")[1].get<float>()) * v;
        c.vary = t.value("vary", 0.0f), c.insist = t.value("insist", false);
        c.biomes.assign(underground_.size(), t.value("others", 0.0f));
        for (const auto& [name, w] : t.at("biomes").items()) {
            const auto it = std::find_if(underground_.begin(), underground_.end(), [&](const UndergroundBiome& u) { return u.name == name; });
            if (it == underground_.end()) throw std::runtime_error("caves.json chambers: unknown underground biome " + name);
            c.biomes[static_cast<size_t>(it - underground_.begin())] = w.get<float>();
        }
        for (const auto& st : t.at("styles")) c.styles.push_back(loadChamberStyle(c.kind, st, mats_));
        if (c.styles.empty() || c.states.empty()) throw std::runtime_error("caves.json chambers: styles or states missing: " + c.name);
        s.types.push_back(std::move(c));
    }
    if (netSize_.x > 0.0) s.cell = {j.at("cell")[0].get<i64>(), j.at("cell")[1].get<i64>(), j.at("cell")[0].get<i64>()};
    chambers_ = std::move(s);
}

CaveChamber WorldGenerator::buildChamber(i64vec3 cell) const {
    CaveChamber none;
    const u64 h = hash3(cell.x, cell.y, cell.z, static_cast<u64>(seed_) ^ 0xC4A3ull);
    Rng rng(h);
    if (!rng.chance(chambers_.chance)) return none;
    const dvec3 size = dvec3(chambers_.cell) * netSize_;
    const dvec3 mid = (dvec3(cell) + 0.5) * size;
    if (static_cast<double>(cell.y) * size.y > compose(sampleRaw(mid.x, mid.z), mid.x, mid.z, false).rawHeight + 600.0) return none; // in the sky
    RockProbe probe;
    std::vector<dvec3> pts;
    std::vector<const CaveForm*> forms;
    int only = -1; // the cell has settled on a type that insists
    for (int attempt = 0; attempt < 22; ++attempt) {
        const i64vec3 at = cell * chambers_.cell + i64vec3(static_cast<i64>(rng.uniform() * 0.999f * static_cast<float>(chambers_.cell.x)), static_cast<i64>(rng.uniform() * 0.999f * static_cast<float>(chambers_.cell.y)),
                                                           static_cast<i64>(rng.uniform() * 0.999f * static_cast<float>(chambers_.cell.z)));
        const u64 seed = rng.next();
        for (const CaveForm& g : netLinks(at)) {
            if (g.type != CaveForm::Type::Gallery) continue;
            const dvec3 half = 0.5 * (g.origin + g.to);
            if (compose(sampleRaw(half.x, half.z), half.x, half.z, false).rawHeight - half.y < chambers_.roof + 40.0f) continue;
            Rng r(hashCombine(seed, static_cast<u64>(g.axis)));
            // What belongs here?
            const int biome = undergroundBiomeAt(half);
            if (biome < 0) continue;
            float total = 0.0f;
            for (const ChamberType& t : chambers_.types) total += t.biomes[static_cast<size_t>(biome)];
            if (total <= 0.0f) continue;
            float roll = r.uniform() * std::max(total, 1.0f); // weights below 1 together: often nothing
            int type = -1;
            for (size_t i = 0; i < chambers_.types.size(); ++i) {
                const float w = chambers_.types[i].biomes[static_cast<size_t>(biome)];
                if (w <= 0.0f) continue;
                type = static_cast<int>(i);
                if ((roll -= w) < 0.0f) break;
            }
            if (roll >= 0.0f && only < 0) return none;
            if (only >= 0 && chambers_.types[static_cast<size_t>(only)].biomes[static_cast<size_t>(biome)] <= 0.0f) continue;
            if (only >= 0) type = only;
            const ChamberType& t = chambers_.types[static_cast<size_t>(type)];
            if (t.insist) only = type;
            CaveChamber c;
            c.type = type, c.kind = t.kind, c.depth = chamberDepth(t.kind), c.seed = r.next() >> 8;
            c.half = glm::floor(t.size * (1.0f + t.vary * r.uniform()));
            c.state = std::min(static_cast<int>(r.uniform() * static_cast<float>(t.states.size())), static_cast<int>(t.states.size()) - 1);
            float sum = 0.0f;
            for (const ChamberStyle& s : t.styles) sum += s.weight;
            float pick = r.uniform() * sum;
            for (size_t i = 0; i < t.styles.size(); ++i) {
                c.style = static_cast<int>(i);
                if ((pick -= t.styles[i].weight) < 0.0f) break;
            }
            const float shift = r.uniform();
            for (int k = 0; k < 14; ++k) { // places along the passage that run square to an axis, both sides
                const float e = 0.2f + 0.6f * (static_cast<float>(k / 2) + shift) / 7.0f;
                const dvec3 p = galleryFloor(g, e), d = galleryFloor(g, e + 0.01f) - galleryFloor(g, e - 0.01f);
                const dvec2 dir = glm::normalize(dvec2(d.x, d.z));
                if (std::max(std::abs(dir.x), std::abs(dir.y)) < 0.93) continue;
                const float side = k & 1 ? 1.0f : -1.0f;
                c.along = std::abs(dir.x) > std::abs(dir.y) ? vec2(0.0f, side) : vec2(side, 0.0f);
                // Where does the wall begin? At the height of the chest, then solid all the way.
                const dvec3 out(c.along.x, 0.0, c.along.y);
                pts.clear();
                for (int i = 0; i < 20; ++i) pts.push_back(p + dvec3(0.0, 9.0, 0.0) + out * (4.0 * i));
                probeRock(pts, probe, 160.0);
                int first = 0;
                while (first < 20 && probe.what[static_cast<size_t>(first)] == 1) ++first;
                if (first < 3 || first > 11) continue;
                c.wall = 4.0f * static_cast<float>(first) - 2.0f;
                c.neck = c.wall + (c.kind == Kind::Treasury ? SEAL + CORRIDOR : c.kind == Kind::IceTomb ? 40.0f : 26.0f);
                c.origin = glm::floor(p + out * static_cast<double>(c.neck + c.half.x));
                c.origin.y = std::floor(p.y + 0.5);
                if (beltSide(c.origin) == 0 || beltSide(c.origin) != beltSide(p) || chasms_.near(c.origin.x, c.origin.z, 1200.0)) continue;
                const vec3 q0(-c.half.x - c.neck + c.wall + 6.0f, -SHELL - c.depth, -c.half.z - SHELL), q1(c.half.x + SHELL, c.half.y + SHELL, c.half.z + SHELL);
                const dvec3 a = c.world(q0), b = c.world(q1);
                c.lo = glm::min(a, b), c.hi = glm::max(a, b);
                const dvec3 door = c.world({-c.half.x - c.neck, 0.0f, -20.0f}), door1 = c.world({-c.half.x - c.neck, 40.0f, 20.0f}); // the mouth in the passage
                const dvec3 lo = glm::min(c.lo, glm::min(door, door1)), hi = glm::max(c.hi, glm::max(door, door1));
                if (glm::any(glm::lessThan(lo, dvec3(cell) * size)) || glm::any(glm::greaterThan(hi, dvec3(cell + i64(1)) * size))) continue; // two never touch
                {
                    std::vector<const Mine*> mines;
                    std::vector<const Catacomb*> graves;
                    std::vector<const SeaCaveSite*> seas;
                    minesNear(c.lo, c.hi, mines), catacombsNear(c.lo, c.hi, graves);
                    if (seaCaves_.cell > 0) seaCavesNear(c.lo, c.hi, seas);
                    if (!mines.empty() || !graves.empty() || !seas.empty()) continue;
                }
                // No placed form or passage may be cut, and most of it has to be sound, dry rock.
                formsNear(c.lo, c.hi, forms);
                bool ok = true;
                for (const float raster : {44.0f, 14.0f}) {
                    pts.clear();
                    const ivec3 n = glm::max(ivec3(glm::ceil((q1 - q0) / raster)), ivec3(2));
                    for (int z = 0; z <= n.z && ok; ++z)
                        for (int x = 0; x <= n.x && ok; ++x)
                            for (int y = 0; y <= n.y && ok; ++y) {
                                const vec3 q = glm::mix(q0, q1, vec3(x, y, z) / vec3(n));
                                if (q.x < -c.half.x - SHELL && (std::abs(q.z) > 30.0f || q.y < -SHELL)) continue; // beside the neck
                                pts.push_back(c.world(q));
                                if (!forms.empty() && formField(forms.data(), forms.size(), pts.back()).x > -3.0f) ok = false;
                            }
                    if (!ok) break;
                    probeRock(pts, probe, 160.0);
                    int holes = 0;
                    for (size_t i = 0; i < pts.size() && ok; ++i) {
                        ok = probe.what[i] < 2 && probe.cover[i] > chambers_.roof;
                        holes += probe.what[i] == 1;
                    }
                    ok = ok && static_cast<float>(holes) <= chambers_.holes * static_cast<float>(pts.size());
                    if (!ok) break;
                }
                if (!ok) continue;
                c.rock = rockMap_ ? rockTypeAt(c.origin.x, c.origin.z) : -1;
                c.lo = lo, c.hi = hi, c.valid = true;
                return c;
            }
        }
    }
    return none;
}

const CaveChamber& WorldGenerator::chamberOf(i64vec3 cell) const {
    const u64 key = hash3(cell.x, cell.y, cell.z, 0xC4A2ull);
    {
        std::lock_guard lock(mineMutex_);
        if (const auto it = chamberCache_.find(key); it != chamberCache_.end()) return *it->second;
    }
    auto made = std::make_unique<CaveChamber>(buildChamber(cell));
    std::lock_guard lock(mineMutex_);
    return *chamberCache_.emplace(key, std::move(made)).first->second;
}

void WorldGenerator::chambersNear(dvec3 lo, dvec3 hi, std::vector<const CaveChamber*>& out) const {
    out.clear();
    if (chambers_.cell.x <= 0) return;
    const dvec3 size = dvec3(chambers_.cell) * netSize_;
    if (hi.x - lo.x > 14.0 * size.x) return; // maps of whole regions
    const i64vec3 c0(glm::floor(lo / size)), c1(glm::floor(hi / size));
    for (i64 z = c0.z; z <= c1.z; ++z)
        for (i64 y = c0.y; y <= c1.y; ++y)
            for (i64 x = c0.x; x <= c1.x; ++x)
                if (const CaveChamber& c = chamberOf({x, y, z}); c.valid && glm::all(glm::lessThanEqual(c.lo, hi)) && glm::all(glm::greaterThanEqual(c.hi, lo))) out.push_back(&c);
}

void WorldGenerator::chambersNear(dvec3 center, dvec3 radius, std::vector<ChamberInfo>& out) const {
    std::vector<const CaveChamber*> found;
    chambersNear(center - radius, center + radius, found);
    out.clear();
    for (const CaveChamber* c : found) {
        const ChamberType& t = chambers_.types[static_cast<size_t>(c->type)];
        const float x = -c->half.x - (c->kind == Kind::Treasury ? c->neck : 0.0f);
        out.push_back({c, c->world({x, 1.0f, 0.0f}), t.label + " (" + t.states[static_cast<size_t>(c->state)] + ")"});
    }
}

void WorldGenerator::chamberVoicesNear(dvec3 center, dvec3 radius, std::vector<ChamberVoice>& out) const {
    std::vector<const CaveChamber*> found;
    chambersNear(center - radius, center + radius, found);
    out.clear();
    for (const CaveChamber* c : found) chamberVoices(*c, chambers_.types[static_cast<size_t>(c->type)].styles[static_cast<size_t>(c->style)], out);
}

std::vector<std::pair<std::string, std::string>> WorldGenerator::chamberKinds() const {
    std::vector<std::pair<std::string, std::string>> out;
    if (chambers_.cell.x > 0)
        for (const ChamberType& t : chambers_.types) out.push_back({t.name, t.label});
    return out;
}

std::string WorldGenerator::chamberLabelAt(dvec3 p) const {
    std::vector<const CaveChamber*> near;
    chambersNear(p, p, near);
    for (const CaveChamber* c : near)
        if (const vec3 q = c->local(p); q.x > -c->half.x - c->neck + c->wall && chamberAir(*c, q) > 0.0f) {
            const ChamberType& t = chambers_.types[static_cast<size_t>(c->type)];
            return t.label + " (" + t.states[static_cast<size_t>(c->state)] + ")";
        }
    return {};
}

// Point queries see the chambers like any other cave.
void WorldGenerator::sampleCaves(int count, const double* x, const double* y, const double* z, const float* surfaceHeight,
                                 const BiomeId* surfaceBiome, CaveSample* out, const float* waterLevel) const {
    sampleBuiltCaves(count, x, y, z, surfaceHeight, surfaceBiome, out, waterLevel);
    sampleChambers(count, x, y, z, out);
}

void WorldGenerator::sampleChambers(int count, const double* x, const double* y, const double* z, CaveSample* out) const {
    if (chambers_.cell.x <= 0 || count == 0) return;
    dvec3 lo(x[0], y[0], z[0]), hi = lo;
    bool below = false;
    for (int i = 0; i < count; ++i) lo = glm::min(lo, dvec3(x[i], y[i], z[i])), hi = glm::max(hi, dvec3(x[i], y[i], z[i])), below |= out[i].state != CaveSample::OPEN_AIR && out[i].state != CaveSample::OPEN_WATER;
    if (!below) return;
    std::vector<const CaveChamber*> near;
    chambersNear(lo, hi, near);
    for (const CaveChamber* c : near)
        for (int i = 0; i < count; ++i) {
            const dvec3 p(x[i], y[i], z[i]);
            if (out[i].state == CaveSample::OPEN_AIR || out[i].state == CaveSample::OPEN_WATER || glm::any(glm::lessThan(p, c->lo)) || glm::any(glm::greaterThan(p, c->hi))) continue;
            const vec3 q = c->local(p);
            const float d = chamberAir(*c, q);
            if (d > 0.0f) out[i].state = CaveSample::AIR;
            else if (d > -SHELL && q.x > -c->half.x) out[i].state = CaveSample::ROCK;
        }
}

void WorldGenerator::drawChambers(MaterialId* ws, int level, i64vec3 origin) const {
    thread_local std::vector<const CaveChamber*> near;
    chambersNear(dvec3(origin), dvec3(origin) + static_cast<double>(CHUNK_SIZE << level), near);
    for (const CaveChamber* c : near) {
        MaterialId rock[3] = {stone_, stoneDark_, stone_};
        if (c->rock >= 0)
            for (int i = 0; i < 3; ++i) rock[i] = rocks_[static_cast<size_t>(c->rock)].stones[i];
        drawChamber(ws, level, origin, *c, chambers_.types[static_cast<size_t>(c->type)].styles[static_cast<size_t>(c->style)], rock, mats_);
    }
}

} // namespace vox
