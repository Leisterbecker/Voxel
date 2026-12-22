#include "world/Chasm.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "world/Chunk.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vox {

namespace {
constexpr float TAU = 6.2831853f;
constexpr double CELL = 1280.0; // voxels, index of the contents
constexpr float LOBES = 0.31f;  // the wall wanders this much of the radius in and out
constexpr float ROUGH = 90.0f;  // and this many voxels more

float smooth(float a, float b, float x) {
    x = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}
// Bracket below a ledge or path of width w: full at its top, gone `thick` further down.
constexpr float PATH_ROOM = 36.0f, PATH_THICK = 44.0f; // headroom over the path, rock below it
float bracket(float w, float below) {
    const float thick = std::clamp(w * 0.95f, 34.0f, 280.0f);
    return below < thick ? w * (1.0f - std::pow(below / thick, 0.75f)) : 0.0f;
}
u64 cellKey(i64vec3 c) { return hash3(c.x, c.y, c.z, 0xC4A5); }
vec2 around(float turn) { return {std::cos(turn), std::sin(turn)}; }
} // namespace

// ------------------------------------------------------------------------------------------
// Loading and placement
// ------------------------------------------------------------------------------------------

void Chasms::load(const nlohmann::json& j, const MaterialRegistry& mats, const StructureIndex& structure, float voxelSize) {
    voxel_ = voxelSize;
    const float v = 1.0f / voxelSize;
    auto range = [&](const nlohmann::json& o, const char* key, vec2 f) { return o.contains(key) ? vec2(o[key][0].get<float>(), o[key][1].get<float>()) * v : f; };
    auto mat = [&](const nlohmann::json& o, const char* key) { return o.contains(key) ? mats.id(o[key].get<std::string>()) : AIR; };
    count_ = j.value("count", 2), mist_ = j.value("mist", 0.01f);
    radius_ = range(j, "radius", radius_);
    sea_ = j.value("sea", 0.0f) * v;
    path_ = j.value("path", 5.0f) * v, pathPitch_ = j.value("pathPitch", 300.0f) * v;
    lift_ = j.value("lift", 12.0f) * v, liftWidth_ = j.value("liftWidth", 250.0f) * v;
    water_ = mat(j, "water"), pathMat_ = mat(j, "pathMaterial");
    names_ = j.value("names", std::vector<std::string>{"Der Schlund"});
    float from = 0.0f;
    for (const auto& z : j.at("zones")) {
        Zone o;
        o.name = z.at("name").get<std::string>(), o.label = z.value("label", o.name);
        o.to = z.at("to").get<float>() * v;
        if (o.to <= from) throw std::runtime_error("caves.json chasm: zones must be ordered by depth: " + o.name);
        from = o.to;
        o.radius = z.value("radius", 1.0f);
        o.ledge = z.value("ledge", 0.0f) * v, o.every = z.value("every", 40.0f) * v;
        for (const auto& m : z.at("layers")) o.layers.push_back(mats.id(m.get<std::string>()));
        o.thickness = z.value("thickness", 4.0f) * v;
        o.floor = mat(z, "floor"), o.floorAlt = mat(z, "floorAlt"), o.accent = mat(z, "accent"), o.blade = mat(z, "blade");
        o.accentShare = z.value("accentShare", 0.0f);
        if (z.contains("hanging")) {
            const auto& h = z["hanging"];
            for (size_t i = 0; i < h.at("materials").size() && i < 3; ++i) o.hang[i] = mats.id(h["materials"][i].get<std::string>());
            o.hangLength = range(h, "length", vec2(30.0f, 150.0f)), o.hangShare = h.value("share", 1.0f);
        }
        for (const auto& p : z.value("pieces", nlohmann::json::array())) {
            Kind k;
            k.type = p.at("type").get<std::string>();
            static const char* known[] = {"root", "vine", "arch", "bigcap", "shroom", "spike", "island", "fall", "tree", "skeleton", "mouth", "shelf"};
            if (std::find(std::begin(known), std::end(known), k.type) == std::end(known)) throw std::runtime_error("Unknown piece in chasm zone " + o.name + ": " + k.type);
            k.count = p.at("count").get<int>();
            k.length = range(p, "length", vec2(100.0f)), k.radius = range(p, "radius", vec2(10.0f));
            if (p.contains("materials"))
                for (size_t i = 0; i < p["materials"].size() && i < 3; ++i) k.m[i] = mats.id(p["materials"][i].get<std::string>());
            for (const auto& s : p.value("structures", nlohmann::json::array())) {
                const int id = structure(s.get<std::string>());
                if (id < 0) throw std::runtime_error("Unknown structure in chasm zone " + o.name + ": " + s.get<std::string>());
                k.structures.push_back(id);
            }
            o.pieces.push_back(std::move(k));
        }
        zones_.push_back(std::move(o));
    }
    if (zones_.empty()) throw std::runtime_error("caves.json chasm: no zones");
    depth_ = zones_.back().to;
}

void Chasms::place(u64 seed, double extent, const std::function<float(double, double)>& groundAt, const std::function<bool(double, double)>& suits) {
    sites_.clear();
    if (zones_.empty()) return;
    for (int i = 0; i < 20000 && static_cast<int>(sites_.size()) < count_; ++i) {
        const u64 h = hash2(i, 0x5C41, seed);
        const double x = std::floor((hashToFloat(h) - 0.5) * extent), z = std::floor((hashToFloat(hashCombine(h, 1)) - 0.5) * extent);
        if (x * x + z * z < 0.0036 * extent * extent) continue; // not at the start (300 km)
        bool apart = true;
        for (const Site& s : sites_) apart = apart && glm::length(dvec2(s.center.x - x, s.center.z - z)) > 0.2 * extent;
        if (!apart || !suits(x, z)) continue;
        Site s;
        s.name = names_.empty() ? "Schlund" : names_[sites_.size() % names_.size()];
        s.radius = glm::mix(radius_.x, radius_.y, hashToFloat(hashCombine(h, 2)));
        s.depth = depth_;
        s.seed = hashCombine(h, 3) >> 8;
        s.center = dvec3(x, std::floor(groundAt(x, z) + lift_), z);
        openMouths(s);
        furnish(s);
        index(s);
        log::info("Chasm '{}' at {:.0f}, {:.0f}, {:.0f} m: {:.0f} m wide, {:.0f} m deep, {} openings, {} pieces, {} trees", s.name, x * voxel_, s.center.y * voxel_, z * voxel_, 2.0f * s.radius * voxel_,
                  s.depth * voxel_, s.mouths.size(), s.pieces.size(), s.trees.size());
        sites_.push_back(std::move(s));
    }
    if (static_cast<int>(sites_.size()) < count_) log::warn("Chasm: only {} of {} places found", sites_.size(), count_);
}

// ------------------------------------------------------------------------------------------
// Shape
// ------------------------------------------------------------------------------------------

void Chasms::profile(float depth, float& radius, float& ledge, float& every, int& zone) const {
    const int n = static_cast<int>(zones_.size());
    zone = 0;
    while (zone + 1 < n && depth >= zones_[zone].to) ++zone;
    const Zone& z = zones_[zone];
    radius = z.radius, ledge = z.ledge, every = z.every;
    constexpr float BLEND = 450.0f;
    if (zone > 0 && depth < zones_[zone - 1].to + BLEND) {
        const float t = 0.5f + 0.5f * (depth - zones_[zone - 1].to) / BLEND;
        radius = glm::mix(zones_[zone - 1].radius, z.radius, smooth(0.0f, 1.0f, t));
    } else if (zone + 1 < n && depth > z.to - BLEND) {
        const float t = 0.5f - 0.5f * (z.to - depth) / BLEND;
        radius = glm::mix(z.radius, zones_[zone + 1].radius, smooth(0.0f, 1.0f, t));
    }
}

float Chasms::ledgePhase(const Site& s, float depth, vec2 dir, float every, int zone, int& band) const {
    const float ph = depth / every + 1.5f * valueNoise3(vec3(dir.x * 1.9f, static_cast<float>(zone) * 3.3f, dir.y * 1.9f), s.seed + 11) + 0.35f * valueNoise3(vec3(dir.x * 7.0f, static_cast<float>(zone) * 3.3f, dir.y * 7.0f), s.seed + 13);
    band = static_cast<int>(std::floor(ph));
    return (ph - static_cast<float>(band)) * every;
}

float Chasms::ledgeWidth(const Site& s, vec2 dir, int band, int zone) const {
    return zones_[zone].ledge * smooth(-0.2f, 0.5f, valueNoise3(vec3(dir.x * 3.4f, static_cast<float>(band) * 5.3f + 0.5f, dir.y * 3.4f), s.seed + 12));
}

float Chasms::smoothRadius(const Site& s, float d, vec2 dir) const {
    float radius, ledge, every;
    int zone;
    profile(d, radius, ledge, every, zone);
    const float wide = valueNoise3(vec3(dir.x * 1.6f, d * 0.00033f, dir.y * 1.6f), s.seed + 1), mid = valueNoise3(vec3(dir.x * 4.6f, d * 0.0011f, dir.y * 4.6f), s.seed + 2);
    // Buttresses and clefts run down the wall.
    const float rib = valueNoise3(vec3(dir.x * 11.0f + 3.0f, d * 0.0005f, dir.y * 11.0f), s.seed + 6);
    return s.radius * radius * (1.0f + 0.17f * wide + 0.08f * mid + 0.055f * (1.0f - 2.6f * std::abs(rib)) * smooth(40.0f, 500.0f, d));
}

Chasms::Wall Chasms::wallAt(const Site& s, float depth, vec2 dir, vec3 p) const {
    float radius, ledge, every;
    int zone;
    const float d = std::max(depth, 0.0f);
    profile(d, radius, ledge, every, zone);
    Wall w;
    w.radius = smoothRadius(s, d, dir) + 62.0f * valueNoise3(p * 0.0062f, s.seed + 3) + 16.0f * valueNoise3(p * 0.028f, s.seed + 4);
    // The lip: rounded, and funnel-shaped through ground that stands above the rim.
    if (depth < 260.0f) w.radius += 150.0f * (1.0f - d / 260.0f) * (1.0f - d / 260.0f) + 0.7f * std::max(-depth, 0.0f);
    int band;
    w.ledge = 0.0f;
    if (ledge > 0.0f && depth > 60.0f) {
        const float below = ledgePhase(s, d, dir, every, zone, band);
        w.ledge = bracket(ledgeWidth(s, dir, band, zone), below);
    }
    return w;
}

// One path winds from the rim to the bottom. It follows the smooth wall at the depth of its floor, so it never jumps.
bool Chasms::path(const Site& s, vec3 q, float& below, float& in) const {
    if (path_ <= 0.0f || q.y > -10.0f) return false;
    const float ph = -q.y / pathPitch_ - std::atan2(q.z, q.x) / TAU + hashToFloat(s.seed);
    below = (ph - std::floor(ph)) * pathPitch_;
    if (below > pathPitch_ - PATH_ROOM) below -= pathPitch_; // < 0: above the next turn
    else if (below > PATH_THICK) return false;
    const float r = std::sqrt(q.x * q.x + q.z * q.z), floor = std::max(-q.y - below, 0.0f);
    in = smoothRadius(s, floor, vec2(q.x, q.z) / std::max(r, 1.0f)) + 150.0f * smooth(260.0f, 0.0f, floor) - r;
    return true;
}

float Chasms::pathRadius(const Site& s, float depth, float turn) const { return smoothRadius(s, depth, around(turn)) + 150.0f * smooth(260.0f, 0.0f, depth); }

float Chasms::air(const Site& s, vec3 p) const {
    const float r = std::sqrt(p.x * p.x + p.z * p.z);
    const vec2 dir = r > 1.0f ? vec2(p.x, p.z) / r : vec2(1.0f, 0.0f);
    const Wall w = wallAt(s, -p.y, dir, p);
    float side = w.radius - w.ledge - r, below, in;
    if (side < 60.0f) side = std::max(side, mouthAir(s, p));
    if (std::abs(side) < 250.0f && path(s, p, below, in) && in > -120.0f) {
        if (below >= 0.0f) side = std::min(side, std::max(in - bracket(path_, below), below - PATH_THICK));
        else side = std::max(side, std::min({in + 3.0f, below + PATH_ROOM, -below}));
    }
    return std::min(side, s.depth + p.y + 26.0f * valueNoise3(vec3(p.x * 0.01f, 0.5f, p.z * 0.01f), s.seed + 5));
}

float Chasms::mouthAir(const Site& s, vec3 p) const {
    const auto it = s.mouthCells.find(cellKey(i64vec3(glm::floor(dvec3(p) / CELL))));
    if (it == s.mouthCells.end()) return -1e9f;
    float best = -1e9f;
    for (const u32 id : it->second) {
        const Mouth& m = s.mouths[id];
        if (glm::any(glm::lessThan(p, m.lo)) || glm::any(glm::greaterThan(p, m.hi))) continue;
        const vec3 ab = m.b - m.a;
        const float t = std::clamp(glm::dot(p - m.a, ab) / glm::dot(ab, ab), 0.0f, 1.0f), rad = glm::mix(m.ra, m.rb, smooth(0.0f, 1.0f, t));
        const vec3 q = p - (m.a + ab * t);
        const float rough = 0.16f * rad * valueNoise3(p * 0.021f, s.seed + 31) + 4.0f * valueNoise3(p * 0.09f, s.seed + 32);
        const float tunnel = std::min(rad - glm::length(q) + rough, q.y + 0.5f * rad + std::clamp(0.12f * rough, -4.0f, 4.0f));
        const vec3 h = (p - m.b) / m.hall;
        const float hall = std::min((1.0f - glm::length(h)) * std::min(m.hall.x, m.hall.y) + 1.5f * rough, p.y - m.b.y + 0.5f * m.rb + std::clamp(0.12f * rough, -4.0f, 4.0f));
        best = std::max(best, std::max(tunnel, hall));
    }
    return best;
}

const Chasms::Site* Chasms::near(double x, double z, double margin) const {
    for (const Site& s : sites_) {
        const double reach = s.radius * (1.0 + LOBES) + ROUGH + 150.0 + margin;
        const double dx = x - s.center.x, dz = z - s.center.z;
        if (dx * dx + dz * dz < reach * reach) return &s;
    }
    return nullptr;
}

float Chasms::rimDistance(double x, double z) const {
    const Site* s = near(x, z, 4000.0);
    if (!s) return 1e9f;
    const vec3 p(static_cast<float>(x - s->center.x), 0.0f, static_cast<float>(z - s->center.z));
    const float r = std::sqrt(p.x * p.x + p.z * p.z);
    return r - wallAt(*s, 0.0f, r > 1.0f ? vec2(p.x, p.z) / r : vec2(1.0f, 0.0f), p).radius;
}

float Chasms::lift(double x, double z) const {
    for (const Site& s : sites_) {
        const double d = glm::length(dvec2(x - s.center.x, z - s.center.z)) - s.radius;
        if (d > 3.5 * liftWidth_) continue;
        const float t = static_cast<float>(std::max(d, 0.0)) / liftWidth_;
        return lift_ * std::exp(-t * t);
    }
    return 0.0f;
}

const Chasms::Zone* Chasms::zoneAt(dvec3 p) const {
    const Site* s = near(p.x, p.z, 100.0);
    if (!s) return nullptr;
    const vec3 q(p - s->center);
    if (q.y > 100.0f || -q.y > s->depth || air(*s, q) < -40.0f) return nullptr;
    for (const Zone& z : zones_)
        if (-q.y < z.to) return &z;
    return &zones_.back();
}

bool Chasms::touches(i64vec3 origin, int extent) const {
    bool empty;
    return classify(origin, extent, empty) != Fill::None;
}

Chasms::Fill Chasms::classify(i64vec3 origin, int extent, bool& empty) const {
    empty = false;
    for (const Site& s : sites_) {
        const dvec3 a = dvec3(origin) - s.center, b = a + dvec3(extent);
        if (a.y > 700.0 || -b.y > s.depth + 60.0) continue;
        const dvec2 inner(std::max({a.x, -b.x, 0.0}), std::max({a.z, -b.z, 0.0})), outer(std::max(std::abs(a.x), std::abs(b.x)), std::max(std::abs(a.z), std::abs(b.z)));
        const double nearest = glm::length(inner), farthest = glm::length(outer);
        const float d0 = std::clamp(static_cast<float>(-b.y), 0.0f, s.depth), d1 = std::clamp(static_cast<float>(-a.y), 0.0f, s.depth);
        float lo = 1e9f, hi = 0.0f, shelf = path_;
        for (int k = 0; k <= 6; ++k) {
            float r, l, e;
            int z;
            profile(glm::mix(d0, d1, static_cast<float>(k) / 6.0f), r, l, e, z);
            lo = std::min(lo, r), hi = std::max(hi, r), shelf = std::max(shelf, l);
        }
        const double most = s.radius * hi * (1.0 + LOBES) + ROUGH + (d0 < 260.0f ? 150.0 : 0.0) + 0.7 * std::max(b.y, 0.0);
        if (nearest > most) { // only a side opening can reach here
            const i64vec3 m0(glm::floor(a / CELL)), m1(glm::floor((b - 1.0) / CELL));
            const vec3 fa(a), fb(b);
            for (i64 z = m0.z; z <= m1.z; ++z)
                for (i64 y = m0.y; y <= m1.y; ++y)
                    for (i64 x = m0.x; x <= m1.x; ++x)
                        if (const auto it = s.mouthCells.find(cellKey({x, y, z})); it != s.mouthCells.end())
                            for (const u32 id : it->second)
                                if (glm::all(glm::lessThan(s.mouths[id].lo, fb)) && glm::all(glm::greaterThan(s.mouths[id].hi, fa))) return Fill::Wall;
            continue;
        }
        const double least = s.radius * lo * (1.0 - LOBES) - ROUGH - shelf;
        if (farthest >= least || -a.y > s.depth - 40.0 || (sea_ > 0.0f && -a.y > sea_ - 4.0)) return Fill::Wall;
        empty = true;
        const i64vec3 c0(glm::floor(a / CELL)), c1(glm::floor((b - 1.0) / CELL));
        for (i64 z = c0.z; z <= c1.z && empty; ++z)
            for (i64 y = c0.y; y <= c1.y && empty; ++y)
                for (i64 x = c0.x; x <= c1.x && empty; ++x)
                    if (s.cells.contains(cellKey({x, y, z}))) empty = false;
        return Fill::Open;
    }
    return Fill::None;
}

// ------------------------------------------------------------------------------------------
// Contents
// ------------------------------------------------------------------------------------------

void Chasms::openMouths(Site& s) const {
    Rng rng(hashCombine(s.seed, 0x3E77));
    float from = 0.0f;
    for (int zi = 0; zi < static_cast<int>(zones_.size()); ++zi) {
        const Zone& z = zones_[zi];
        const float bottom = sea_ > 0.0f ? std::min(z.to, sea_ - 150.0f) : z.to;
        for (const Kind& k : z.pieces) {
            if (k.type != "mouth") continue;
            for (int n = 0; n < k.count; ++n) {
                // Half of them open onto the winding path, the others onto a ledge or into nothing.
                const float turn = rng.range(-0.5f, 0.5f) * TAU;
                const vec2 dir = around(turn);
                float depth = rng.range(from + 120.0f, bottom - 120.0f);
                int band;
                if (path_ > 0.0f && rng.chance(0.5f)) {
                    const float ph = turn / TAU - hashToFloat(s.seed);
                    depth = (std::floor(depth / pathPitch_ - ph) + ph) * pathPitch_;
                } else if (z.ledge > 0.0f) depth -= ledgePhase(s, depth, dir, z.every, zi, band);
                if (depth < from + 60.0f || depth > bottom - 60.0f) continue;
                const float big = std::pow(rng.uniform(), 1.5f), rad = glm::mix(k.radius.x, k.radius.y, big), len = glm::mix(k.length.x, k.length.y, rng.uniform());
                float r = s.radius;
                for (int i = 0; i < 2; ++i) r = wallAt(s, depth, dir, vec3(dir.x * r, -depth, dir.y * r)).radius;
                const vec2 way = around(turn + rng.range(-0.5f, 0.5f));
                Mouth m;
                m.ra = rad, m.rb = rad * rng.range(0.6f, 1.0f);
                m.a = vec3(dir.x * (r - 0.9f * rad), 0.5f * rad - depth, dir.y * (r - 0.9f * rad));
                m.b = m.a + vec3(way.x * (len + rad), rng.range(-0.12f, 0.12f) * len, way.y * (len + rad));
                m.hall = vec3(rad * rng.range(1.3f, 2.4f), rad * rng.range(1.0f, 1.6f), rad * rng.range(1.3f, 2.4f));
                m.lo = glm::min(m.a - m.ra * 1.3f, m.b - m.hall * 1.4f) - 12.0f, m.hi = glm::max(m.a + m.ra * 1.3f, m.b + m.hall * 1.4f) + 12.0f;
                const u32 id = static_cast<u32>(s.mouths.size());
                const i64vec3 c0(glm::floor(dvec3(m.lo) / CELL)), c1(glm::floor(dvec3(m.hi) / CELL));
                for (i64 cz = c0.z; cz <= c1.z; ++cz)
                    for (i64 cy = c0.y; cy <= c1.y; ++cy)
                        for (i64 cx = c0.x; cx <= c1.x; ++cx) s.mouthCells[cellKey({cx, cy, cz})].push_back(id);
                s.mouths.push_back(m);
                // Something glows in the hall and on the way in, so that the opening shows from the other side of the hole.
                if (k.m[0] == AIR) continue;
                for (int i = 0; i < 26; ++i) {
                    const bool inside = i < 18;
                    const float t = inside ? 1.0f : rng.range(0.25f, 1.0f), u = rng.range(0.0f, TAU), o = std::sqrt(rng.uniform()) * 0.9f;
                    vec3 at = glm::mix(m.a, m.b, t);
                    const float wide = inside ? 1.0f : 0.6f * glm::mix(m.ra, m.rb, t);
                    at += inside ? vec3(std::cos(u) * o * m.hall.x, 0.0f, std::sin(u) * o * m.hall.z) : vec3(std::cos(u) * wide, 0.0f, std::sin(u) * wide);
                    at.y -= 0.5f * glm::mix(m.ra, m.rb, t) + 4.0f;
                    Piece p;
                    p.type = Piece::Type::Spike;
                    p.a = at, p.ra = rng.range(3.0f, 9.0f), p.b = at + vec3(rng.range(-0.4f, 0.4f), 1.0f, rng.range(-0.4f, 0.4f)) * p.ra * rng.range(3.0f, 6.0f), p.m = k.m;
                    p.lo = glm::min(p.a, p.b) - p.ra * 1.25f - 3.0f, p.hi = glm::max(p.a, p.b) + p.ra * 1.25f + 3.0f, p.seed = rng.next();
                    s.pieces.push_back(p);
                }
            }
        }
        from = z.to;
    }
}

void Chasms::furnish(Site& s) const {
    Rng rng(s.seed);
    auto wallR = [&](float depth, float turn) { // where the wall stands, without ledges
        const vec2 dir = around(turn);
        float r = s.radius;
        for (int i = 0; i < 2; ++i) r = wallAt(s, depth, dir, vec3(dir.x * r, -depth, dir.y * r)).radius;
        return r;
    };
    auto add = [&](Piece p) {
        const float r = std::max(p.ra, p.rb) * 1.25f + 3.0f;
        switch (p.type) {
        case Piece::Type::Cap:
        case Piece::Type::Island: p.lo = p.a - vec3(p.ra * 1.15f, p.ra * 1.1f, p.ra * 1.15f), p.hi = p.a + vec3(p.ra * 1.15f, p.rb * 1.3f + 4.0f, p.ra * 1.15f); break;
        case Piece::Type::Fall: p.lo = p.b - vec3(p.ra + 8.0f, 0.0f, p.ra + 8.0f), p.hi = p.a + vec3(p.ra + 8.0f, 8.0f, p.ra + 8.0f); break;
        default: p.lo = glm::min(p.a, p.b) - r, p.hi = glm::max(p.a, p.b) + r;
        }
        p.seed = rng.next();
        s.pieces.push_back(p);
    };
    // Rope through points, thinning from r0 to r1.
    auto rope = [&](const std::vector<vec3>& pts, float r0, float r1, const std::array<MaterialId, 3>& m) {
        for (size_t i = 0; i + 1 < pts.size(); ++i) {
            const float t0 = static_cast<float>(i) / static_cast<float>(pts.size() - 1), t1 = static_cast<float>(i + 1) / static_cast<float>(pts.size() - 1);
            Piece p;
            p.a = pts[i], p.b = pts[i + 1], p.ra = glm::mix(r0, r1, t0), p.rb = glm::mix(r0, r1, t1), p.m = m;
            add(p);
        }
    };
    // Lianas and the like from a point under something that juts out, in bunches of unequal strands.
    auto hang = [&](const Zone& z, vec3 at, float spread, float shorter) {
        if (z.hang[0] == AIR || !rng.chance(z.hangShare)) return;
        for (int i = rng.rangeInt(1, 4); i > 0; --i) {
            const vec3 a = at + vec3(rng.range(-spread, spread), 2.0f, rng.range(-spread, spread));
            const float len = shorter * glm::mix(z.hangLength.x, z.hangLength.y, std::pow(rng.uniform(), 1.7f)), lean = rng.range(-0.04f, 0.04f) * len, r = rng.range(0.7f, 1.9f);
            rope({a, a + vec3(lean, -0.5f * len, 0.5f * lean), a + vec3(0.6f * lean, -len, lean)}, r, 0.7f * r, z.hang);
        }
    };
    float from = 0.0f;
    for (int zi = 0; zi < static_cast<int>(zones_.size()); ++zi) {
        const Zone& z = zones_[zi];
        for (const Mouth& m : s.mouths) { // curtains over the side openings
            if (-m.a.y < from || -m.a.y >= z.to) continue;
            const vec3 way = glm::normalize(vec3(m.b.x - m.a.x, 0.0f, m.b.z - m.a.z)), across(-way.z, 0.0f, way.x);
            for (int i = static_cast<int>(m.ra / 5.0f); i > 0; --i) {
                const float o = rng.range(-0.85f, 0.85f);
                hang(z, m.a + way * (m.ra * rng.range(0.8f, 1.5f)) + across * (o * m.ra) + vec3(0.0f, 0.97f * m.ra * std::sqrt(1.0f - o * o), 0.0f), 4.0f, std::min(1.0f, 1.1f * m.ra / z.hangLength.y));
            }
        }
        for (const Kind& k : z.pieces)
            for (int n = 0; n < k.count && k.type != "mouth"; ++n) {
                const float turn = rng.range(0.0f, TAU);
                const vec2 dir = around(turn);
                const float depth = rng.range(from + 30.0f, z.to - 30.0f), big = std::pow(rng.uniform(), 1.6f);
                const float len = glm::mix(k.length.x, k.length.y, big), rad = glm::mix(k.radius.x, k.radius.y, big);
                // Spot on a ledge (for what stands): its top and how far out.
                auto ledgeSpot = [&](float need, vec3& at) {
                    for (int t = 0; t < 12; ++t) {
                        const float u = rng.range(0.0f, TAU), d = rng.range(from + 60.0f, z.to - 60.0f);
                        const vec2 e = around(u);
                        int band;
                        const float top = d - ledgePhase(s, d, e, z.every, zi, band), w = ledgeWidth(s, e, band, zi);
                        if (w < need || top < from + 40.0f) continue;
                        const float r = wallR(top, u) - rng.range(0.25f, 0.8f) * w;
                        at = vec3(e.x * r, -top, e.y * r);
                        if (air(s, at + vec3(0, 14, 0)) > 2.0f && air(s, at - vec3(0, 6, 0)) < 0.0f && !onPath(s, at + vec3(0, 12, 0))) return true;
                    }
                    return false;
                };
                const float r = wallR(depth, turn);
                const vec3 out(-dir.x, 0.0f, -dir.y), side(-dir.y, 0.0f, dir.x), foot(dir.x * (r + rad), -depth, dir.y * (r + rad));
                if (k.type == "root" || k.type == "vine") {
                    // Roots reach out of the wall, sag and end in the open; vines hang straight down.
                    const bool root = k.type == "root";
                    const float reach = root ? rng.range(0.35f, 0.8f) : rng.range(0.03f, 0.1f), sway = rng.range(-0.35f, 0.35f);
                    std::vector<vec3> pts;
                    const int parts = root ? 7 : 5;
                    for (int i = 0; i <= parts; ++i) {
                        const float t = static_cast<float>(i) / static_cast<float>(parts), wind = root ? 0.06f * len * std::sin(t * 9.0f + turn * 7.0f) : 2.0f * std::sin(t * 8.0f + turn);
                        pts.push_back(foot + out * (reach * len * std::pow(t, 0.8f) + 8.0f) + side * (sway * len * t * (root ? 1.0f : 0.1f) + wind) + vec3(0.0f, -len * (root ? 0.75f * t * t + 0.1f * t : t), 0.0f));
                    }
                    rope(pts, rad, rad * (root ? 0.18f : 0.6f), k.m);
                    if (root)
                        for (int i = 1; i < parts; ++i) hang(z, glm::mix(pts[i], pts[i + 1], rng.uniform()), 4.0f, 0.7f);
                } else if (k.type == "arch") {
                    const float turn2 = turn + rng.range(0.35f, 1.0f) * (rng.chance(0.5f) ? 1.0f : -1.0f), d2 = std::clamp(depth + rng.range(-250.0f, 250.0f), from + 30.0f, z.to - 30.0f);
                    const vec2 e = around(turn2);
                    const float r2 = wallR(d2, turn2) + rad;
                    const vec3 b(e.x * r2, -d2, e.y * r2);
                    std::vector<vec3> pts;
                    for (int i = 0; i <= 10; ++i) {
                        const float t = static_cast<float>(i) / 10.0f;
                        pts.push_back(glm::mix(foot, b, t) + vec3(0.0f, 0.09f * glm::length(b - foot) * 4.0f * t * (1.0f - t), 0.0f));
                    }
                    rope(pts, rad, rad, k.m);
                    for (int i = 1; i < 9; ++i)
                        for (int n = 0; n < 5; ++n) hang(z, glm::mix(pts[i], pts[i + 1], rng.uniform()) - vec3(0.0f, 0.6f * rad, 0.0f), 0.7f * rad, 1.0f);
                } else if (k.type == "bigcap") {
                    // Giant mushroom: the stem leaves the wall and bends up to a cap one can walk on.
                    const float size = rad, stem = std::max(size * 0.16f, 5.0f);
                    const vec3 top = foot + out * (len + 0.55f * size) + vec3(0.0f, 0.45f * len, 0.0f);
                    std::vector<vec3> pts;
                    for (int i = 0; i <= 6; ++i) {
                        const float t = static_cast<float>(i) / 6.0f;
                        pts.push_back(foot + out * ((len + 0.55f * size) * std::sin(t * 1.5708f)) + vec3(0.0f, 0.45f * len * (1.0f - std::cos(t * 1.5708f)) - 0.05f * len * std::sin(t * 3.14f), 0.0f));
                    }
                    rope(pts, stem * 1.5f, stem, {k.m[1], AIR, AIR});
                    Piece c;
                    c.type = Piece::Type::Cap, c.a = top, c.ra = size, c.rb = size * rng.range(0.26f, 0.42f), c.m = k.m;
                    add(c);
                    for (int i = static_cast<int>(size / 14.0f); i > 0; --i) {
                        const vec2 e = around(rng.range(0.0f, TAU)) * (size * rng.range(0.6f, 0.93f));
                        hang(z, top + vec3(e.x, 0.0f, e.y), 6.0f, 0.5f);
                    }
                } else if (k.type == "shroom") {
                    vec3 at;
                    if (!ledgeSpot(30.0f, at)) continue;
                    const float size = rad, high = size * rng.range(1.3f, 2.6f);
                    const vec3 top = at + vec3(rng.range(-0.3f, 0.3f) * size, high, rng.range(-0.3f, 0.3f) * size);
                    rope({at - vec3(0, 8, 0), glm::mix(at, top, 0.5f) + vec3(0.1f * size, 0, 0), top}, std::max(size * 0.17f, 1.2f), std::max(size * 0.12f, 1.0f), {k.m[1], AIR, AIR});
                    Piece c;
                    c.type = Piece::Type::Cap, c.a = top, c.ra = size, c.rb = size * rng.range(0.4f, 0.8f), c.m = k.m;
                    add(c);
                } else if (k.type == "spike") {
                    const vec3 way = glm::normalize(out + side * rng.range(-0.5f, 0.5f) + vec3(0.0f, rng.range(-0.55f, 0.6f), 0.0f));
                    Piece p;
                    p.type = Piece::Type::Spike, p.a = foot - way * rad, p.b = foot + way * len, p.ra = rad, p.rb = 0.0f, p.m = k.m;
                    add(p);
                } else if (k.type == "shelf") {
                    // Terrace: juts far out of the wall, flat enough for a wood.
                    Piece p;
                    const float at = r - rad * rng.range(-0.1f, 0.35f);
                    p.type = Piece::Type::Island, p.a = vec3(dir.x * at, -depth, dir.y * at), p.ra = rad, p.rb = std::min(rad * 0.1f, 60.0f), p.m = {z.layers[0], z.floor, AIR}, p.zone = static_cast<i8>(zi);
                    add(p);
                    const Piece set = s.pieces.back();
                    for (int i = static_cast<int>(rad / 7.0f); i > 0; --i) { // over the free edge
                        const float u = turn + 3.14159f + rng.range(-1.7f, 1.7f);
                        const vec3 q = vec3(std::cos(u), 0.0f, std::sin(u)) * (rad * rng.range(0.55f, 0.88f));
                        hang(z, set.a + q - vec3(0.0f, 0.2f * rad * (1.0f - glm::length(q) / rad), 0.0f), 10.0f, 1.0f);
                    }
                    const int woods = k.structures.empty() ? 0 : static_cast<int>(3.14f * rad * rad / (k.length.x * k.length.x));
                    for (int i = 0; i < woods; ++i) {
                        const float u = rng.range(0.0f, TAU), o = std::sqrt(rng.uniform()) * 0.86f * rad;
                        vec3 q(std::cos(u) * o, 0.0f, std::sin(u) * o);
                        float d;
                        q.y = islandTop(set, q, d), q.y = islandTop(set, q, d);
                        const int which = k.structures[static_cast<size_t>(rng.rangeInt(0, static_cast<int>(k.structures.size()) - 1))];
                        if (d > 0.88f || air(s, set.a + q + vec3(0, 25, 0)) < 25.0f || onPath(s, set.a + q + vec3(0, 12, 0))) continue;
                        s.trees.push_back({which, set.a + q, rng.next()});
                    }
                } else if (k.type == "island") {
                    Piece p;
                    const float at = r * std::sqrt(rng.uniform()) * 0.72f;
                    p.type = Piece::Type::Island, p.a = vec3(dir.x * at, -depth, dir.y * at), p.ra = rad, p.rb = rad * 0.25f, p.m = k.m;
                    add(p);
                } else if (k.type == "fall") {
                    // Out of a cleft in the wall and down in strands; the longer, the more it tears apart.
                    Piece p;
                    p.type = Piece::Type::Fall;
                    p.a = vec3(dir.x * (r - 6.0f), -depth, dir.y * (r - 6.0f)) + out * rng.range(10.0f, 26.0f), p.b = p.a - vec3(0.0f, std::min(len, s.depth - depth - 60.0f), 0.0f);
                    p.ra = rad, p.rb = turn, p.m = k.m;
                    add(p);
                } else if (k.type == "skeleton") {
                    // A titan on the shore: spine in an arch, ribs left and right, half sunk into the ground.
                    const float at = r * rng.range(0.55f, 0.8f);
                    const vec3 mid(dir.x * at, sea_ > 0.0f ? -sea_ - 0.05f * len : 20.0f - s.depth, dir.y * at);
                    std::vector<vec3> spine;
                    for (int i = 0; i <= 14; ++i) {
                        const float t = static_cast<float>(i) / 14.0f;
                        spine.push_back(mid + side * ((t - 0.5f) * len) + out * (0.06f * len * std::sin(t * 5.0f)) + vec3(0.0f, 0.21f * len * std::sin(0.35f + t * 2.6f), 0.0f));
                    }
                    rope(spine, rad, rad * 0.45f, k.m);
                    for (int i = 2; i <= 11; ++i) {
                        const float size = 0.2f * len * std::sin(0.5f + static_cast<float>(i) * 0.21f);
                        for (const float lr : {-1.0f, 1.0f}) {
                            std::vector<vec3> rib;
                            for (int q = 0; q <= 5; ++q) {
                                const float t = static_cast<float>(q) / 5.0f;
                                rib.push_back(spine[i] + out * (lr * size * std::sin(t * 2.5f)) - vec3(0.0f, size * 1.15f * (1.0f - std::cos(t * 2.0f)) * 0.75f, 0.0f));
                            }
                            rope(rib, rad * 0.55f, rad * 0.22f, k.m);
                        }
                    }
                } else if (k.type == "tree") {
                    vec3 at;
                    if (k.structures.empty() || !ledgeSpot(55.0f, at)) continue;
                    s.trees.push_back({k.structures[static_cast<size_t>(rng.rangeInt(0, static_cast<int>(k.structures.size()) - 1))], at, rng.next()});
                }
            }
        from = z.to;
    }
}

void Chasms::index(Site& s) const {
    auto put = [&](u32 id, vec3 lo, vec3 hi) {
        const i64vec3 a(glm::floor(dvec3(lo) / CELL)), b(glm::floor(dvec3(hi) / CELL));
        for (i64 z = a.z; z <= b.z; ++z)
            for (i64 y = a.y; y <= b.y; ++y)
                for (i64 x = a.x; x <= b.x; ++x) s.cells[cellKey({x, y, z})].push_back(id);
    };
    for (size_t i = 0; i < s.pieces.size(); ++i) put(static_cast<u32>(i), s.pieces[i].lo, s.pieces[i].hi);
    for (size_t i = 0; i < s.trees.size(); ++i) put(static_cast<u32>(s.pieces.size() + i), s.trees[i].at - vec3(140.0f, 30.0f, 140.0f), s.trees[i].at + vec3(140.0f, 360.0f, 140.0f));
}

// ------------------------------------------------------------------------------------------
// Chunks
// ------------------------------------------------------------------------------------------

void Chasms::carve(MaterialId* ws, int level, i64vec3 origin, const MaterialRegistry& mats) const {
    constexpr int N = CHUNK_SIZE, G = 4, L = N / G + 3; // lattice with one cell more on each side
    const int step = 1 << level;
    const float st = static_cast<float>(step);
    const dvec3 mid = dvec3(origin) + dvec3(0.5 * N * step);
    const Site* s = near(mid.x, mid.z, 2.0 * N * step + 3000.0);
    if (!s) return;
    const vec3 lo(dvec3(origin) - s->center);
    thread_local std::vector<float> f(L * L * L);
    for (int z = 0; z < L; ++z)
        for (int y = 0; y < L; ++y)
            for (int x = 0; x < L; ++x) f[x + y * L + z * L * L] = air(*s, lo + vec3(x - 1, y - 1, z - 1) * (st * G));
    auto at = [&](float x, float y, float z) { // voxel coordinates in the chunk
        const float gx = x / G + 1.0f, gy = y / G + 1.0f, gz = z / G + 1.0f;
        const int ix = std::clamp(static_cast<int>(gx), 0, L - 2), iy = std::clamp(static_cast<int>(gy), 0, L - 2), iz = std::clamp(static_cast<int>(gz), 0, L - 2);
        const float tx = gx - ix, ty = gy - iy, tz = gz - iz;
        const float* q = &f[ix + iy * L + iz * L * L];
        const float a = glm::mix(glm::mix(q[0], q[1], tx), glm::mix(q[L], q[L + 1], tx), ty);
        const float b = glm::mix(glm::mix(q[L * L], q[L * L + 1], tx), glm::mix(q[L * L + L], q[L * L + L + 1], tx), ty);
        return glm::mix(a, b, tz);
    };
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            const i64 wx = origin.x + x * step, wz = origin.z + z * step;
            const u64 ch = hash2(wx, wz, s->seed);
            for (int y = 0; y < N; ++y) {
                const float px = static_cast<float>(x) + 0.5f, py = static_cast<float>(y) + 0.5f, pz = static_cast<float>(z) + 0.5f;
                const i64 wy = origin.y + y * step;
                const float grain = (hashToFloat(hash3(wx, wy, wz, s->seed)) - 0.5f) * 1.1f * st;
                const float d = at(px, py, pz) + grain;
                MaterialId& m = ws[voxelIndex(x, y, z)];
                const float depth = -(lo.y + py * st);
                if (d > 0.0f) {
                    m = sea_ > 0.0f && depth > sea_ ? water_ : AIR;
                    if (level > 0 || m != AIR) continue;
                    // Tufts on the ledges.
                    int zone = 0;
                    while (zone + 1 < static_cast<int>(zones_.size()) && depth >= zones_[zone].to) ++zone;
                    const Zone& zo = zones_[zone];
                    if (zo.blade == AIR || hashToFloat(hashCombine(ch, 1)) > 0.32f) continue;
                    const float high = 1.0f + 5.0f * hashToFloat(hashCombine(ch, 2));
                    if (at(px, py - high, pz) <= 0.0f && at(px, py - high - 2.0f, pz) < -1.0f) m = zo.blade;
                    continue;
                }
                if ((m == AIR || mats.isLiquid(m)) && d < 0.0f && pathBody(*s, lo + vec3(px, py, pz) * st)) m = zones_[0].layers[0]; // nothing opens under the path
                if (d < -3.0f * st - 4.0f || m == AIR || depth < 4.0f || mats.isLiquid(m)) continue; // caves stay open, turf stays at the lip
                int zone = 0;
                const vec3 e(px * st + lo.x, 0.0f, pz * st + lo.z);
                const float ragged = depth + 380.0f * valueNoise3(e * 0.0045f, s->seed + 20) + 70.0f * valueNoise3(e * 0.03f, s->seed + 21);
                while (zone + 1 < static_cast<int>(zones_.size()) && ragged >= zones_[zone].to) ++zone;
                const Zone& zo = zones_[zone];
                const vec3 q = lo + vec3(px, py, pz) * st;
                const bool above = at(px, py + 1.0f + 3.0f / st, pz) > 0.0f || at(px, py + 1.0f, pz) + grain > 0.0f;
                if (above && zo.floor != AIR && at(px, py + 3.0f, pz) > 0.5f * st) {
                    m = zo.floorAlt != AIR && valueNoise3(q * 0.035f, s->seed + 22) > 0.22f ? zo.floorAlt : zo.floor;
                    // The path is worn.
                    float below, in;
                    if (pathMat_ != AIR && valueNoise3(q * 0.05f, s->seed + 23) > -0.45f && path(*s, q, below, in) && below >= 0.0f && below < 14.0f + 2.0f * st && in < path_ && in > -10.0f) m = pathMat_;
                    continue;
                }
                m = rock(*s, zo, q);
            }
        }
}

MaterialId Chasms::rock(const Site& s, const Zone& z, vec3 q) const {
    // Accents gather in patches as branching veins: moss, glowing cracks, crystal.
    if (z.accent != AIR) {
        const float patch = 0.35f + 1.9f * std::max(valueNoise3(q * 0.0024f, s.seed + 26), -0.18f);
        if (std::abs(valueNoise3(q * 0.0075f, s.seed + 25)) + 0.35f * std::abs(valueNoise3(q * 0.045f, s.seed + 27)) < z.accentShare * patch) return z.accent;
    }
    const float bend = 26.0f * valueNoise3(q * vec3(0.006f, 0.002f, 0.006f), s.seed + 24);
    return z.layers[hash2(static_cast<i64>(std::floor((q.y + bend) / z.thickness)), 0, s.seed) % z.layers.size()];
}

bool Chasms::onPath(const Site& s, vec3 q) const {
    float below, in;
    return path(s, q, below, in) && below < 0.0f && in < path_ + 6.0f && in > -2.0f;
}

bool Chasms::pathBody(const Site& s, vec3 q) const {
    float below, in;
    return path(s, q, below, in) && below >= 0.0f && in > -60.0f && in < bracket(path_, below) + 2.0f;
}

void Chasms::finish(MaterialId* ws, int level, i64vec3 origin, const MaterialRegistry& mats) const {
    constexpr int N = CHUNK_SIZE;
    const float st = static_cast<float>(1 << level), half = 0.5f * N * st;
    if (path_ <= 0.0f || level > 1) return;
    const Site* s = near(static_cast<double>(origin.x) + half, static_cast<double>(origin.z) + half, half);
    if (!s) return;
    const vec3 lo(dvec3(origin) - s->center), mid = lo + half;
    const float ph = -mid.y / pathPitch_ - std::atan2(mid.z, mid.x) / TAU + hashToFloat(s->seed), above = (std::ceil(ph) - ph) * pathPitch_;
    const float reach = half + 12.0f * st;
    if (above > 34.0f + reach && above < pathPitch_ - reach) return;
    for (int z = 0; z < N; ++z)
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                MaterialId& m = ws[voxelIndex(x, y, z)];
                if (m == AIR || mats.isLiquid(m) || mats.isPlant(m)) continue;
                const vec3 q = lo + (vec3(x, y, z) + 0.5f) * st;
                if (onPath(*s, q - vec3(0.0f, 1.5f, 0.0f)) && onPath(*s, q)) m = AIR;
            }
}

float Chasms::islandTop(const Piece& p, vec3 r, float& d) {
    d = std::sqrt(r.x * r.x + r.z * r.z) / p.ra * (1.0f + 0.22f * valueNoise3(r * (2.6f / p.ra), p.seed));
    return p.rb * (1.0f - d * d) + 3.0f * valueNoise3(r * 0.06f, p.seed + 1);
}

void Chasms::draw(MaterialId* ws, int level, i64vec3 origin, const MaterialRegistry& mats, std::vector<const Tree*>& trees) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const float st = static_cast<float>(step);
    for (const Site& s : sites_) {
        const dvec3 a = dvec3(origin) - s.center, b = a + dvec3(N * step);
        if (glm::length(dvec2(std::max({a.x, -b.x, 0.0}), std::max({a.z, -b.z, 0.0}))) > 2.2 * s.radius || a.y > 900.0 || -b.y > s.depth + 400.0) continue;
        thread_local std::vector<u32> ids;
        ids.clear();
        const i64vec3 c0(glm::floor(a / CELL)), c1(glm::floor((b - 1.0) / CELL));
        for (i64 z = c0.z; z <= c1.z; ++z)
            for (i64 y = c0.y; y <= c1.y; ++y)
                for (i64 x = c0.x; x <= c1.x; ++x)
                    if (auto it = s.cells.find(cellKey({x, y, z})); it != s.cells.end()) ids.insert(ids.end(), it->second.begin(), it->second.end());
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        const vec3 lo(a), hi(b);
        for (const u32 id : ids) {
            if (id >= s.pieces.size()) {
                trees.push_back(&s.trees[id - s.pieces.size()]);
                continue;
            }
            const Piece& p = s.pieces[id];
            if (glm::any(glm::greaterThan(p.lo, hi)) || glm::any(glm::lessThan(p.hi, lo))) continue;
            const float thin = p.type == Piece::Type::Fall ? 4.0f : std::max(p.ra, p.rb);
            if (thin < 0.32f * st) continue; // below a voxel here
            const ivec3 v0 = glm::max(ivec3(glm::floor((p.lo - lo) / st)), ivec3(0)), v1 = glm::min(ivec3(glm::ceil((p.hi - lo) / st)), ivec3(N));
            const vec3 way = p.b - p.a;
            const float len = std::max(glm::length(way), 1e-3f);
            const vec3 axis = way / len, u = glm::normalize(glm::cross(axis, std::abs(axis.y) < 0.8f ? vec3(0, 1, 0) : vec3(1, 0, 0))), w = glm::cross(axis, u);
            for (int z = v0.z; z < v1.z; ++z)
                for (int y = v0.y; y < v1.y; ++y)
                    for (int x = v0.x; x < v1.x; ++x) {
                        MaterialId& dst = ws[voxelIndex(x, y, z)];
                        if (dst != AIR && !mats.isLiquid(dst) && !mats.isPlant(dst)) continue;
                        const vec3 q = lo + (vec3(x, y, z) + 0.5f) * st;
                        const vec3 r = q - p.a;
                        MaterialId m = AIR;
                        switch (p.type) {
                        case Piece::Type::Rope: {
                            const float t = std::clamp(glm::dot(r, axis), 0.0f, len), rad = glm::mix(p.ra, p.rb, t / len);
                            const vec3 o = r - axis * t;
                            const float d = glm::length(o), rough = rad > 4.0f ? 1.0f + 0.16f * valueNoise3(q * (1.6f / std::max(rad, 6.0f)), p.seed) : 1.0f;
                            if (d < std::max(rad * rough, 0.62f * st)) m = p.m[1] != AIR && valueNoise3(q * vec3(0.12f, 0.05f, 0.12f), p.seed + 1) > 0.3f ? p.m[1] : p.m[0];
                            else if (p.m[2] != AIR && d < rad + 5.0f && level <= 1 && valueNoise3(q * 0.3f, p.seed + 2) > 0.42f) m = p.m[2]; // leaves, buds
                            break;
                        }
                        case Piece::Type::Cap: { // dome, hollow below with glowing gills
                            const float d = std::sqrt(r.x * r.x + r.z * r.z) / p.ra * (1.0f + 0.07f * valueNoise3(vec3(r.x, 0.0f, r.z) * (3.0f / p.ra), p.seed));
                            if (d > 1.0f) break;
                            const float top = p.rb * std::sqrt(1.0f - d * d) + 0.35f * st, under = p.rb * (0.45f * (1.0f - d * d) - 0.08f);
                            if (r.y > top || r.y < under - 0.12f * p.rb) break;
                            if (r.y < under + std::max(0.1f * p.rb, 0.6f * st)) {
                                const float g = std::atan2(r.z, r.x) * std::clamp(p.ra * 0.35f, 6.0f, 60.0f);
                                if (d > 0.12f && std::fmod(std::abs(g), 2.0f) < 1.0f && r.y < under) break;
                                m = p.m[2] != AIR ? p.m[2] : p.m[1];
                            } else m = p.m[1] != AIR && valueNoise3(r * (5.0f / p.ra), p.seed + 1) > 0.52f ? p.m[1] : p.m[0];
                            break;
                        }
                        case Piece::Type::Spike: {
                            const float t = glm::dot(r, axis);
                            if (t < 0.0f || t > len) break;
                            const float a1 = std::abs(glm::dot(r, u)), a2 = std::abs(0.5f * glm::dot(r, u) + 0.866f * glm::dot(r, w)), a3 = std::abs(0.5f * glm::dot(r, u) - 0.866f * glm::dot(r, w));
                            const float hex = std::max({a1, a2, a3}), rad = p.ra * std::min(1.0f, 1.6f * (1.0f - t / len));
                            if (hex > std::max(rad, 0.6f * st)) break;
                            m = hex < rad * 0.86f || p.m[2] == AIR ? p.m[0] : a2 > a1 && a2 > a3 ? p.m[2] : p.m[1] != AIR && a3 > a1 ? p.m[1] : p.m[0];
                            break;
                        }
                        case Piece::Type::Island: { // flat on top, a cone of roots of rock below
                            float d;
                            const float top = islandTop(p, r, d), low = -p.ra * std::pow(std::max(1.0f - d, 0.0f), 0.7f) * (0.85f + 0.35f * valueNoise3(vec3(r.x, 0.0f, r.z) * (6.0f / p.ra), p.seed + 2));
                            if (d > 1.0f || r.y < low) break;
                            if (r.y > top) {
                                if (level > 0 || p.zone < 0 || zones_[p.zone].blade == AIR || r.y > top + 6.0f) break;
                                const u64 ch = hash2(origin.x + x, origin.z + z, p.seed);
                                if (hashToFloat(ch) < 0.3f && r.y - top < 1.0f + 5.0f * hashToFloat(hashCombine(ch, 2)) && !onPath(s, q)) m = zones_[p.zone].blade;
                                break;
                            }
                            if (p.zone >= 0) { // the path passes through terraces as a tunnel
                                if (onPath(s, q)) break;
                                const Zone& zo = zones_[p.zone];
                                m = r.y > top - 4.0f - st ? (zo.floorAlt != AIR && valueNoise3(q * 0.035f, s.seed + 22) > 0.22f ? zo.floorAlt : zo.floor) : rock(s, zo, q);
                                break;
                            }
                            m = r.y > top - 2.0f - st ? p.m[1] : p.m[2] != AIR && std::abs(valueNoise3(q * 0.04f, p.seed + 3)) < 0.05f ? p.m[2] : p.m[0];
                            break;
                        }
                        case Piece::Type::Fall: {
                            const float along = r.x * -std::sin(p.rb) + r.z * std::cos(p.rb), across = r.x * std::cos(p.rb) + r.z * std::sin(p.rb), t = -r.y / len;
                            if (t < 0.0f || t > 1.0f) break;
                            const float spread = p.ra * (1.0f + 0.5f * t), drift = 10.0f * valueNoise3(vec3(along * 0.05f, r.y * 0.004f, 0.5f), p.seed) * t;
                            if (std::abs(along) > spread || std::abs(across - drift) > std::max(3.0f + 5.0f * t, 0.6f * st)) break;
                            const i64 g = static_cast<i64>(std::floor(along / std::max(2.0f, st))), g2 = static_cast<i64>(std::floor((across - drift) / std::max(3.0f, st)));
                            const float edge = std::abs(along) / spread;
                            if (hashToFloat(hash3(g, g2, static_cast<i64>(std::floor(r.y / 90.0f)), p.seed)) < std::max(1.05f - 0.95f * t - 0.5f * edge * edge, 0.0f)) m = p.m[1] != AIR && hashToFloat(hash2(g, g2, p.seed)) < 0.3f ? p.m[1] : p.m[0];
                            break;
                        }
                        }
                        if (m != AIR && (level > 1 || p.type == Piece::Type::Fall || p.zone >= 0 || !onPath(s, q))) dst = m;
                    }
        }
    }
}

} // namespace vox
