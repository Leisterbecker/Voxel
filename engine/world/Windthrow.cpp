// Storm damage (D-W58): which trees a storm throws, snaps or robs of a limb, how they come to lie, and the driftwood on the
// beach. A fallen tree is the very model that stood there, turned over: nothing is baked for it. See Windthrow.hpp.
#include "world/WindthrowInline.hpp"

#include "world/World.hpp"

#include <cmath>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/quaternion.hpp>
#include <nlohmann/json.hpp>
#include <numbers>
#include <unordered_map>

namespace vox {

namespace {
constexpr float PI = std::numbers::pi_v<float>;

ivec2 turn(int x, int z, int r) { // as WorldGenerator::stamp turns the models
    switch (r & 3) {
    case 0: return {x, z};
    case 1: return {-z, x};
    case 2: return {-x, -z};
    default: return {z, -x};
    }
}
glm::mat3 turnMatrix(int r) {
    const ivec2 ex = turn(1, 0, r), ez = turn(0, 1, r);
    return glm::mat3(vec3(ex.x, 0, ex.y), vec3(0, 1, 0), vec3(ez.x, 0, ez.y));
}
} // namespace

namespace {
// Nearest point of piece i of a lane: 0..1 along it. A lane of one knot is a single piece.
size_t pieces(const std::vector<StormBlow::Knot>& t) { return t.size() < 2 ? t.size() : t.size() - 1; }
double alongPiece(const std::vector<StormBlow::Knot>& t, size_t i, dvec2 p) {
    if (t.size() < 2) return 0.0;
    const dvec2 d = t[i + 1].at - t[i].at;
    return std::clamp(glm::dot(p - t[i].at, d) / std::max(glm::dot(d, d), 1e-6), 0.0, 1.0);
}
bool pieceTouches(const std::vector<StormBlow::Knot>& t, size_t i, dvec2 mid, double r) {
    const size_t j = std::min(i + 1, t.size() - 1);
    const dvec2 q = glm::mix(t[i].at, t[j].at, alongPiece(t, i, mid));
    return glm::length(mid - q) < r + static_cast<double>(StormBlow::LANE * std::max(t[i].radius, t[j].radius));
}
} // namespace

StormBlow::Pull StormBlow::pullAt(dvec2 p) const {
    if (!track) return {forceAt(p), angle, spares(p)};
    Pull out;
    if (growing && track->size() < 2) return out;
    bool ahead = false; // of the funnel: its turn comes with the next piece
    for (size_t i = 0; i < pieces(*track); ++i) {
        const Knot &a = (*track)[i], &b = (*track)[std::min(i + 1, track->size() - 1)];
        const double k = alongPiece(*track, i, p);
        const float radius = std::max(glm::mix(a.radius, b.radius, static_cast<float>(k)), 1.0f);
        const vec2 d(p - glm::mix(a.at, b.at, k));
        const float x = glm::length(d) / radius;
        if (x >= LANE) continue;
        const float f = glm::mix(a.force, b.force, static_cast<float>(k)) * (1.0f - glm::smoothstep(0.9f, LANE, x));
        if (f <= out.force) continue;
        ahead = growing && i + 1 == pieces(*track) && k >= 1.0;
        // The tree gives way shortly before the funnel is closest: the wind turns around it, flows in and moves on with it.
        const vec2 way(b.at - a.at), on = glm::length(way) > 1e-3f ? glm::normalize(way) : vec2(0.0f);
        const vec2 e = d + on * (0.5f * radius), n = e / std::max(glm::length(e), 1.0f);
        const vec2 wind = vec2(n.y, -n.x) * turns - n * 0.6f + on * 0.45f;
        out = {f, std::atan2(wind.y, wind.x), glm::length(p - (k < 0.5 ? a : b).eye) < static_cast<double>(spare)};
    }
    return ahead ? Pull{} : out;
}

bool StormBlow::touches(dvec2 mid, double r) const {
    if (glm::length(mid - center) >= static_cast<double>(reach) + r) return false;
    if (!track) return true;
    for (size_t i = 0; i < pieces(*track); ++i) if (pieceTouches(*track, i, mid, r)) return true;
    return false;
}

bool StormBlow::sameNear(const StormBlow& o, dvec2 mid, double r) const {
    if (storm != o.storm || age != o.age || spare != o.spare || guards != o.guards || built != o.built || !track != !o.track) return false;
    if (loose != o.loose) { // the same trees on their way?
        static const std::unordered_map<u64, Phase> NONE;
        const auto &a = loose ? *loose : NONE, &b = o.loose ? *o.loose : NONE;
        const auto differs = [&](const auto& mine, const auto& other) {
            for (const auto& [key, phase] : mine) {
                const auto it = other.find(key);
                if (it != other.end() && it->second == phase) continue;
                if (glm::length(dvec2(static_cast<i32>(key >> 32), static_cast<i32>(key & 0xFFFFFFFFu)) - mid) < r + 2.0) return true;
            }
            return false;
        };
        if (differs(a, b) || differs(b, a)) return false;
    }
    if (!track) return center == o.center && reach == o.reach && force == o.force && angle == o.angle && eye == o.eye && viewReach == o.viewReach && view == o.view && viewCos == o.viewCos && wrack == o.wrack;
    if (growing != o.growing && !track->empty()) { // it has come to its end: what stood ahead of it falls now
        const Knot& end = track->back();
        if (glm::length(mid - end.at) < r + static_cast<double>(LANE * end.radius)) return false;
    }
    if (track == o.track) return true;
    const size_t both = std::min(track->size(), o.track->size());
    for (size_t i = 0; i < both; ++i) if (!((*track)[i] == (*o.track)[i])) return false;
    const auto& longer = track->size() > o.track->size() ? *track : *o.track; // a lane only grows at its end
    for (size_t i = both > 0 ? both - 1 : 0; i < pieces(longer); ++i) if (pieceTouches(longer, i, mid, r)) return false;
    return true;
}

bool StormDamage::sameNear(const StormDamage& o, dvec2 mid, double r) const {
    size_t i = 0, k = 0;
    while (true) {
        while (i < blows.size() && !blows[i].touches(mid, r)) ++i;
        while (k < o.blows.size() && !o.blows[k].touches(mid, r)) ++k;
        if (i == blows.size() || k == o.blows.size()) return i == blows.size() && k == o.blows.size();
        if (!blows[i++].sameNear(o.blows[k++], mid, r)) return false;
    }
}

void WorldGenerator::loadWindthrow(const nlohmann::json& j) {
    windthrow_ = {};
    if (!j.value("enabled", true) || !planet_) return;
    WindthrowDef& d = windthrow_;
    d.share = j.value("share", d.share), d.torn = j.value("torn", d.torn), d.snapped = j.value("snapped", d.snapped);
    d.rootPlate = j.value("rootPlate", d.rootPlate);
    d.withered = mats_.find(j.value("withered", "leaves_withered")), d.soil = mats_.find(j.value("soil", "dirt"));
    d.root = mats_.find(j.value("root", "root")), d.wood = mats_.find(j.value("wood", "wood_cut"));
    if (j.contains("driftwood")) {
        const auto& w = j["driftwood"];
        d.driftwood = w.value("share", d.driftwood), d.driftCell = w.value("cell", 2.6) / voxelSize_;
        for (const auto& [name, weight] : w.at("kinds").items()) {
            const int s = structures_.index(name);
            if (s < 0) throw std::runtime_error("windthrow: unknown structure '" + name + "'");
            d.wrack.emplace_back(weight.get<float>(), s);
        }
    }
    if (j.contains("regrowth")) { // D-W62
        const auto& g = j["regrowth"];
        d.herbs = g.value("herbs", d.herbs), d.saplings = g.value("saplings", d.saplings), d.moss = mats_.find(g.value("moss", "moss"));
        const auto list = [&](const nlohmann::json& names, std::vector<int>& to) {
            for (const auto& n : names) {
                to.push_back(structures_.index(n.get<std::string>()));
                if (to.back() < 0) throw std::runtime_error("windthrow: unknown structure '" + n.get<std::string>() + "'");
            }
        };
        for (const auto& k : g.value("pioneers", nlohmann::json::array())) {
            WindthrowDef::Pioneers p;
            if (k.contains("mean")) p.mean = vec2(k["mean"][0].get<float>(), k["mean"][1].get<float>());
            if (k.contains("moisture")) p.moisture = vec2(k["moisture"][0].get<float>(), k["moisture"][1].get<float>());
            list(k.value("herbs", nlohmann::json::array()), p.herbs), list(k.value("trees", nlohmann::json::array()), p.trees);
            d.pioneers.push_back(std::move(p));
        }
    }
    const auto species = j.value("species", nlohmann::json::object());
    for (const auto& [name, weak] : species.items())
        if (structures_.index(name) < 0) throw std::runtime_error("windthrow: unknown structure '" + name + "'");
    std::vector<char> grown(structures_.count(), 0); // 1 = planted in a canopy layer, 2 = only in the understory
    const auto note = [&](int layer, int s) { if (layer >= 0 && layers_[layer].role == 1) grown[s] = 1; else if (layer >= 0 && layers_[layer].role == 2 && !grown[s]) grown[s] = 2; };
    for (const SurfaceBiome& b : surface_) for (const auto& v : b.vegetation) note(v.layer, v.structure);
    for (const StandType& t : standTypes_) for (const auto& v : t.trees) note(v.layer, v.structure);
    for (const LandFx& f : landFx_) for (const auto& biome : f.add) for (const auto& v : biome) note(v.layer, v.structure);
    for (const SpotKind& k : spotKinds_) {
        for (const auto& v : k.plants) note(v.layer, v.structure);
        for (const auto& piece : k.pieces) for (const int t : piece.structures) if (!grown[t]) grown[t] = 2;
    }
    d.timber.resize(structures_.count());
    for (size_t i = 0; i < structures_.count(); ++i) {
        const Structure& s = structures_.get(static_cast<int>(i));
        const float weak = species.value(s.id, s.sway > 0.0f && !s.inWater && !s.onWater ? 1.0f : 0.0f);
        if (!grown[i] || weak <= 0.0f) continue;
        for (const StructureVariant& v : s.variants) {
            Timber t;
            const VoxelModel &m = v.mips[0], &c = v.mips[std::min<size_t>(2, v.mips.size() - 1)];
            const int step = 1 << std::min<size_t>(2, v.mips.size() - 1);
            const ivec3 a = m.anchor(), ca = c.anchor(), size = c.size();
            t.height = static_cast<float>(m.size().y - a.y - s.sink);
            t.crownBase = t.height;
            for (int y = 0; y < size.y; ++y)
                for (int z = 0; z < size.z; ++z)
                    for (int x = 0; x < size.x; ++x) {
                        const MaterialId mat = c.get(x, y, z);
                        if (mat == AIR || !(mats_.flags(mat) & MAT_FOLIAGE)) continue;
                        const float r = static_cast<float>(step) * glm::length(vec2(x - ca.x, z - ca.z));
                        t.crown = std::max(t.crown, r);
                        if (r * voxelSize_ > 0.8f) t.crownBase = std::min(t.crownBase, static_cast<float>((y - ca.y) * step - s.sink));
                    }
            const int chest = a.y + s.sink + static_cast<int>(1.3f / voxelSize_);
            int wide = 0;
            for (const ivec2 dir : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)})
                for (int k = 0; k < 40 && m.get(a.x + dir.x * k, chest, a.z + dir.y * k) != AIR && !(mats_.flags(m.get(a.x + dir.x * k, chest, a.z + dir.y * k)) & MAT_FOLIAGE); ++k) ++wide;
            for (int k = 0; k < 40; ++k) { // the outermost wood
                const MaterialId mat = m.get(a.x + k, chest, a.z);
                if (mat == AIR || (mats_.flags(mat) & MAT_FOLIAGE)) break;
                t.bark = mat;
            }
            if (t.bark == AIR) t.bark = d.root;
            t.trunk = std::max(1.0f, static_cast<float>(wide) * 0.25f);
            t.weak = t.height * voxelSize_ < (grown[i] == 1 ? 3.0f : 7.0f) || t.crown <= 0.0f ? 0.0f : weak;
            if (t.weak > 0.0f) d.reach = std::max(d.reach, static_cast<double>(t.height + t.crown) + 8.0);
            d.timber[i].push_back(t);
        }
    }
    d.on = d.reach > 0.0;
}

// How the piece comes to lie: finds its place and slope on the ground. `f.along` holds the direction of the fall. Throws nothing
// away: the caller asks whether length > 0 afterwards.
void WorldGenerator::layDown(Windfall& f) const {
    const Placement& p = f.tree;
    const Structure& s = structures_.get(p.structure);
    const VoxelModel& m = s.variants[p.variant].mips[0];
    const ivec3 a = m.anchor(), size = m.size();
    const u64 h = hash3(p.anchor.x, p.anchor.z, f.storm, 0x57D1);
    const auto rnd = [&](u64 k) { return hashToFloat(hashCombine(h, k)); };
    const auto ground = [&](dvec2 q) { return surfaceAt(q.x, q.y).height; };
    const dvec2 foot(static_cast<double>(p.anchor.x) + 0.5, static_cast<double>(p.anchor.z) + 0.5);
    const float bottom = static_cast<float>(p.anchor.y + s.sink), vs = voxelSize_;
    f.base = static_cast<float>(s.sink);
    f.length = 0.0f;
    f.lie0 = i64vec3(1), f.lie1 = i64vec3(0);

    glm::mat3 tilt(1.0f);
    vec3 b0, b1; // box of the piece in the model
    if (f.kind == Windfall::Grown) { // upright, small, in quarter turns: then the voxels of its coarser model are voxels of the world
        const float scale = static_cast<float>(1 << f.small);
        tilt = turnMatrix(p.rotation) / scale;
        f.pivot = vec3(0.5f, f.base, 0.5f), f.at = dvec3(foot.x, bottom, foot.y), f.length = static_cast<float>(size.y) / scale;
        b0 = -vec3(a), b1 = vec3(size - a);
    } else if (f.kind == Windfall::Wrack) {
        tilt = glm::mat3_cast(glm::angleAxis(rnd(1) * 2.0f * PI, vec3(0, 1, 0)));
        f.pivot = vec3(0.5f, f.base, 0.5f), f.at = dvec3(foot.x, bottom, foot.y);
        b0 = -vec3(a), b1 = vec3(size - a), f.length = static_cast<float>(std::max(size.x, size.z));
    } else if (f.kind == Windfall::Torn) {
        const Timber& t = windthrow_.timber[p.structure][p.variant];
        const float az = std::atan2(f.along.z, f.along.x), r = f.limb.w;
        // It lies on its leaves, the break a little lower, turned any way.
        const float yaw = 2.0f * PI * rnd(2);
        const vec3 lies = glm::normalize(vec3(std::cos(yaw), 0.12f, std::sin(yaw)));
        tilt = glm::mat3_cast(glm::angleAxis(2.0f * PI * rnd(3), lies) * glm::rotation(turnMatrix(p.rotation) * f.out, lies));
        f.pivot = vec3(f.limb);
        const dvec2 q = foot + dvec2(std::cos(az), std::sin(az)) * static_cast<double>(t.trunk + r + (0.2f + 0.5f * rnd(4)) * t.crown);
        const float h0 = ground(q), step = static_cast<float>(glm::length(q - foot));
        if (std::abs(h0 - bottom) > 0.9f * step) return; // a cliff: it would lie up there or be gone
        f.at = dvec3(q.x, h0 + 0.22f * r, q.y);
        b0 = vec3(f.limb) - 1.4f * r, b1 = vec3(f.limb) + 1.4f * r, f.length = 2.0f * r;
    } else {
        const Timber& t = windthrow_.timber[p.structure][p.variant];
        const bool snapped = f.kind == Windfall::Snapped;
        const float length = snapped ? t.height + f.base - f.tear : t.height, from = snapped ? f.tear : f.base;
        const bool hinged = snapped && rnd(5) < 0.55f && (f.tear - f.base) < 0.4f * length;
        const vec2 dir(f.along.x, f.along.z);
        const float start = hinged ? 0.0f : snapped ? 2.0f * t.trunk + (0.2f + 1.0f * rnd(6)) / vs : 0.3f * f.plate;
        const dvec2 q = foot + dvec2(dir * start);
        const float h0 = hinged ? bottom + f.tear - f.base : snapped ? ground(q) + t.trunk : bottom + t.trunk + 0.35f * f.plate;
        // It rolls down until something carries it: the trunk itself, further out the limbs that did not break.
        float rise = -1e9f;
        for (int i = 1; i <= 7; ++i) {
            const float along = length * static_cast<float>(i) / 7.0f, up = along + from - f.base;
            const float carry = up < t.crownBase ? 0.5f * t.trunk : std::max(0.5f * t.trunk, 0.2f * t.crown * (1.0f - 0.8f * static_cast<float>(i) / 7.0f));
            rise = std::max(rise, (ground(q + dvec2(dir * along)) + carry - h0) / along);
        }
        if (rise > 0.55f || rise < -1.2f) return; // up a bank or out over an edge
        const float pitch = std::atan(rise);
        tilt = glm::mat3_cast(glm::angleAxis(0.5f * PI - pitch, vec3(dir.y, 0.0f, -dir.x)));
        f.along = vec3(dir.x * std::cos(pitch), std::sin(pitch), dir.y * std::cos(pitch));
        f.pivot = vec3(0.5f, from, 0.5f), f.at = dvec3(q.x, h0, q.y);
        b0 = vec3(-a.x, from - 6.0f, -a.z), b1 = vec3(size - a), f.length = length;
        if (!snapped) {
            const float r = 1.3f * f.plate;
            b0 = glm::min(b0, vec3(-r, from - 0.6f / vs, -r)), b1 = glm::max(b1, vec3(r, from, r));
        }
    }
    const glm::mat3 toWorld = tilt * turnMatrix(p.rotation);
    f.toModel = glm::transpose(toWorld) * static_cast<float>(1 << (2 * f.small)); // the inverse, also of a smaller one
    vec3 lo(1e9f), hi(-1e9f);
    for (int c = 0; c < 8; ++c) {
        const vec3 w = toWorld * (vec3(c & 1 ? b1.x : b0.x, c & 2 ? b1.y : b0.y, c & 4 ? b1.z : b0.z) - f.pivot);
        lo = glm::min(lo, w), hi = glm::max(hi, w);
    }
    f.lie0 = i64vec3(glm::floor(f.at + dvec3(lo))) - i64(1), f.lie1 = i64vec3(glm::ceil(f.at + dvec3(hi))) + i64(1);
    if (f.plate > 0.0f) { // the pit
        const i64 r = static_cast<i64>(1.3f * f.plate) + 1;
        f.lie0 = glm::min(f.lie0, i64vec3(p.anchor.x - r, static_cast<i64>(bottom - f.plate - 6.0f), p.anchor.z - r));
        f.lie1 = glm::max(f.lie1, i64vec3(p.anchor.x + r, static_cast<i64>(bottom + 0.8f * f.plate), p.anchor.z + r));
    }
}

// Does one of the storms take this tree?
bool WorldGenerator::fell(const StormDamage& s, const StormPlant& plant, Windfall& out) const {
    const Placement& p = plant.at;
    const dvec2 foot(static_cast<double>(p.anchor.x) + 0.5, static_cast<double>(p.anchor.z) + 0.5);
    const Timber& t = windthrow_.timber[p.structure][p.variant];
    const Structure& st = structures_.get(p.structure);
    bool found = false;
    for (const StormBlow& b : s.blows) {
        const StormBlow::Pull pull = b.pullAt(foot);
        const float force = pull.force;
        const bool funnel = b.track != nullptr; // the lane of a tornado takes nearly all, strong trees and weak ones (D-W60)
        if (force <= 0.0f) continue;
        const u64 h = hash3(p.anchor.x, p.anchor.z, b.storm, 0x57D0);
        const float u = hashToFloat(h), open = 1.8f;
        float chance = funnel ? force * std::pow(plant.exposure, 0.25f) : windthrow_.share * force * plant.exposure;
        if (u >= open * chance * (1.0f + windthrow_.torn)) continue;
        const StormBlow::Phase loose = b.looseAt(p.anchor);
        if (loose == StormBlow::Spared && pull.spared) continue;
        // The first rows behind open land take the full wind.
        const dvec2 wind(std::cos(pull.angle), std::sin(pull.angle)), up = foot - wind * (22.0 / voxelSize_);
        if (!funnel && !surface_[surfaceAt(up.x, up.y, false).biome].canopy) chance *= open;
        chance = std::min(chance, funnel ? 0.96f : 0.9f);
        const bool down = u < chance;
        if (u >= chance * (1.0f + windthrow_.torn) || (found && !down)) continue;

        const auto rnd = [&](u64 k) { return hashToFloat(hashCombine(h, k)); };
        Windfall f;
        f.tree = p, f.age = b.age, f.storm = b.storm, f.falling = loose == StormBlow::Falling;
        const VoxelModel& m = st.variants[p.variant].mips[0];
        const ivec3 a = m.anchor(), size = m.size();
        const ivec2 c0 = turn(-a.x, -a.z, p.rotation), c1 = turn(size.x - 1 - a.x, size.z - 1 - a.z, p.rotation);
        const ivec2 lo = glm::min(c0, c1), hi = glm::max(c0, c1);
        f.stand0 = p.anchor + i64vec3(lo.x, -a.y, lo.y), f.stand1 = p.anchor + i64vec3(hi.x, size.y - a.y, hi.y);
        const auto free = [&] { // no wreck on houses, ruins, walls or what the player built
            const dvec2 dir(f.along.x, f.along.z);
            std::vector<Reserve> places;
            reservesNear(static_cast<double>(f.lie0.x), static_cast<double>(f.lie0.z), static_cast<double>(f.lie1.x), static_cast<double>(f.lie1.z), places);
            for (double d = 0.0; d <= f.length + 10.0; d += 12.0) {
                const dvec2 q = foot + dir * d;
                if (!places.empty() && blockedByPlace(places, 1, q.x, q.y)) return false;
                if (wallBlocks(1, q) || (towns_.on && townBlocks(1, q))) return false;
                if (b.guards && !b.guards->empty())
                    for (int k = 0; k < 9; ++k)
                        if (b.guards->contains(StormBlow::guardKey(static_cast<i64>(std::floor(q.x / StormBlow::GUARD_CELL)) + k % 3 - 1, static_cast<i64>(std::floor(q.y / StormBlow::GUARD_CELL)) + k / 3 - 1))) return false;
            }
            return true;
        };
        bool lies = false;
        if (!down && b.age > 4) continue; // the crown has closed again
        if (down) {
            const float base = static_cast<float>(st.sink);
            // Soft ground lets go of the roots; on firm ground the trunk breaks, thin trunks more often.
            f.kind = rnd(1) < (funnel ? 1.4f : 1.0f) * windthrow_.snapped ? Windfall::Snapped : Windfall::Uprooted;
            if (f.kind == Windfall::Snapped) f.tear = base + t.height * (0.1f + 0.28f * rnd(2));
            else f.plate = std::clamp(windthrow_.rootPlate * t.trunk * (0.8f + 0.4f * rnd(3)), 0.5f / voxelSize_, 2.6f / voxelSize_);
            for (int k = 0; k < 4 && !lies; ++k) {
                const float az = pull.angle + (rnd(10 + k) - 0.5f) * (k < 2 ? 0.9f : 2.6f);
                f.along = vec3(std::cos(az), 0.0f, std::sin(az));
                layDown(f);
                lies = f.length > 0.0f && free();
            }
        }
        if (!lies) {
            if (found || b.age > 4) continue;
            // A limb of the crown, on a random side.
            const float az = 2.0f * PI * rnd(4), r = std::clamp(0.45f * t.crown * (0.8f + 0.5f * rnd(5)), 0.6f / voxelSize_, 2.4f / voxelSize_);
            f.kind = Windfall::Torn, f.plate = 0.0f;
            const float y = glm::mix(t.crownBase + r, 0.85f * t.height, rnd(6)) + st.sink;
            const float out2 = std::max(0.62f * t.crown * (1.0f - 0.5f * rnd(6)), 0.8f * r);
            const vec3 side = glm::transpose(turnMatrix(p.rotation)) * vec3(std::cos(az), 0.0f, std::sin(az));
            f.limb = vec4(vec3(0.5f, y, 0.5f) + side * out2, r), f.out = glm::normalize(side + vec3(0.0f, 0.1f + 0.5f * rnd(7), 0.0f)), f.bark = t.bark;
            f.along = vec3(std::cos(az), 0.0f, std::sin(az));
            layDown(f);
            if (f.length <= 0.0f || !free()) continue;
        }
        f.lo = glm::min(f.stand0, f.lie0), f.hi = glm::max(f.stand1, f.lie1);
        out = f, found = true;
        if (lies) return true;
    }
    return found;
}

// The gap closes (D-W62): first herbs in the light, then seedlings, one of them on its way to take the place of the old tree. What
// stands there at an age is a pure function of the fallen tree; each grows at its own pace.
void WorldGenerator::regrow(const StormBlow& b, Windfall& f, std::vector<Windfall>& out) const {
    if (b.age < 3 || f.falling || (f.kind != Windfall::Uprooted && f.kind != Windfall::Snapped)) return;
    const dvec2 foot(static_cast<double>(f.tree.anchor.x) + 0.5, static_cast<double>(f.tree.anchor.z) + 0.5);
    const Raw raw = sampleRaw(foot.x, foot.y);
    const Composed here = compose(raw, foot.x, foot.y, false);
    const float moist = site(raw, here, foot.x, foot.y).moisture, mean = raw.tSea - lapseVox_ * std::max(here.rawHeight - seaLevel_, 0.0f);
    if (moist > 0.35f && mean > -4.0f) f.moss = windthrow_.moss;
    const Timber& timber = windthrow_.timber[f.tree.structure][f.tree.variant];
    const u64 h = hash3(f.tree.anchor.x, f.tree.anchor.z, b.storm, 0x57D8);
    const auto rnd = [&](u64 k) { return hashToFloat(hashCombine(h, k)); };
    const WindthrowDef::Pioneers* first = nullptr;
    for (const auto& p : windthrow_.pioneers)
        if (!first && mean >= p.mean.x && mean < p.mean.y && moist >= p.moisture.x && moist <= p.moisture.y) first = &p;
    std::vector<Reserve> places;
    const double wide = static_cast<double>(timber.crown) + 60.0;
    reservesNear(foot.x - wide, foot.y - wide, foot.x + wide, foot.y + wide, places);
    const float fall = std::atan2(f.along.z, f.along.x);
    const int old = f.tree.structure, variants = static_cast<int>(structures_.get(old).variants.size());
    const auto plant = [&](int structure, int variant, int small, float az, float r, int turn) {
        const Structure& st = structures_.get(structure);
        const dvec2 q = foot + dvec2(std::cos(az), std::sin(az)) * static_cast<double>(r);
        if (!places.empty() && blockedByPlace(places, 1, q.x, q.y)) return;
        if (wallBlocks(1, q) || (towns_.on && townBlocks(1, q))) return;
        if (b.built && !b.built->empty())
            for (int k = 0; k < 9; ++k)
                if (b.built->contains(StormBlow::guardKey(static_cast<i64>(std::floor(q.x / StormBlow::GUARD_CELL)) + k % 3 - 1, static_cast<i64>(std::floor(q.y / StormBlow::GUARD_CELL)) + k / 3 - 1))) return;
        const SurfaceInfo s = surfaceAt(q.x, q.y);
        if (s.water > s.height || std::abs(s.height - here.rawHeight) > 0.9f * r + 6.0f) return;
        Windfall g;
        g.kind = Windfall::Grown, g.along = vec3(0.0f, 1.0f, 0.0f), g.storm = b.storm, g.small = small;
        g.tree.structure = structure, g.tree.variant = variant, g.tree.rotation = turn & 3, g.bark = windthrow_.timber[structure].empty() ? static_cast<MaterialId>(AIR) : windthrow_.timber[structure][variant].bark;
        g.tree.anchor = i64vec3(static_cast<i64>(std::floor(q.x)), static_cast<i64>(std::ceil(s.height - 0.5f)) - st.sink, static_cast<i64>(std::floor(q.y)));
        layDown(g);
        g.stand0 = g.lie0, g.stand1 = g.lie1, g.lo = g.lie0, g.hi = g.lie1;
        out.push_back(g);
    };
    // How small a tree of this height is at a stage of its growth: an eighth, a quarter, half of the old one; -1 = not there yet.
    const auto sizeAt = [&](float height, float grown) {
        const int small = grown < 1.6f ? -1 : grown < 2.8f ? 3 : grown < 4.4f ? 2 : 1;
        return small > 0 && height * voxelSize_ / static_cast<float>(1 << small) < 1.2f ? std::max(small - 1, 1) : small;
    };
    const float stage = static_cast<float>(b.age - 2); // 1 .. 6
    const float beside = fall + (rnd(1) < 0.5f ? 1.0f : -1.0f) * (1.6f + 0.9f * rnd(2)); // neither in the pit nor under the log
    if (const int small = sizeAt(timber.height, stage * (0.8f + 0.4f * rnd(3))); small > 0)
        plant(old, static_cast<int>(rnd(4) * 0.999f * static_cast<float>(variants)), small, beside, std::max(1.15f * f.plate, timber.trunk) + (0.6f + 1.0f * rnd(5)) / voxelSize_, static_cast<int>(rnd(6) * 4.0f));
    const float gap = std::max(timber.crown, 2.0f / voxelSize_);
    for (int i = 0; i < windthrow_.saplings; ++i) { // others that came up with it; most give way to it later
        const u64 k = 20 + 10 * static_cast<u64>(i);
        const bool other = first && !first->trees.empty() && rnd(k + 2) < 0.45f; // pioneers are quicker
        const float grown = stage * (0.55f + 0.5f * rnd(k)) * (other ? 1.35f : 1.0f);
        if (grown > 4.2f && rnd(k + 1) < 0.65f) continue;
        const int kind = other ? first->trees[static_cast<size_t>(rnd(k + 3) * 0.999f * static_cast<float>(first->trees.size()))] : old;
        const Structure& st = structures_.get(kind);
        const int variant = static_cast<int>(rnd(k + 4) * 0.999f * static_cast<float>(st.variants.size()));
        const VoxelModel& m = st.variants[variant].mips[0];
        int small = sizeAt(static_cast<float>(m.size().y - m.anchor().y - st.sink), grown);
        if (small < 0) continue;
        if (!other) small = std::max(small, 2);
        plant(kind, variant, small, 2.4f * static_cast<float>(i) + 6.28f * rnd(k + 5), gap * (0.45f + 0.6f * rnd(k + 6)) + 10.0f, static_cast<int>(rnd(k + 7) * 4.0f));
    }
    if (!first || first->herbs.empty()) return;
    for (int i = 0; i < windthrow_.herbs; ++i) { // thickest in the second summer, gone once the trees shade them
        const u64 k = 100 + 10 * static_cast<u64>(i);
        const float from = rnd(k) * 1.3f, until = 3.2f + 2.6f * rnd(k + 1);
        if (stage < from || stage > until) continue;
        const int kind = first->herbs[static_cast<size_t>((0.55f * rnd(5000) + 0.45f * rnd(k + 2)) * 0.999f * static_cast<float>(first->herbs.size()))]; // one kind leads in a gap
        const int variant = static_cast<int>(rnd(k + 3) * 0.999f * static_cast<float>(structures_.get(kind).variants.size()));
        plant(kind, variant, 0, 6.28f * rnd(k + 4), gap * std::sqrt(rnd(k + 5)) * 1.1f + 6.0f, static_cast<int>(rnd(k + 6) * 4.0f));
    }
}

// Driftwood where the waves of the storm ran out on the beach.
void WorldGenerator::stormWrack(const StormDamage& s, i64 tx, i64 tz, std::vector<Windfall>& out) const {
    if (windthrow_.wrack.empty()) return;
    const dvec2 corner(static_cast<double>(tx * STORM_TILE), static_cast<double>(tz * STORM_TILE));
    const StormBlow* b = nullptr; // the strongest
    float best = 0.05f;
    for (const StormBlow& k : s.blows)
        if (const float f = k.wrack > 0.0f && k.age < 4 ? k.forceAt(corner + 0.5 * STORM_TILE) : 0.0f; f >= best) best = f, b = &k;
    if (!b) return;
    bool shore = false;
    for (int k = 0; k < 9 && !shore; ++k) {
        const float g = surfaceAt(corner.x + (k % 3) * 0.5 * STORM_TILE, corner.y + (k / 3) * 0.5 * STORM_TILE, false).height;
        shore = std::abs(g - seaLevel_) * voxelSize_ < 9.0f;
    }
    if (!shore) return;
    float total = 0.0f;
    for (const auto& w : windthrow_.wrack) total += w.first;
    const double cell = windthrow_.driftCell;
    const auto cellOf = [&](double v) { return static_cast<i64>(std::ceil(v / cell)); };
    for (i64 cz = cellOf(corner.y); static_cast<double>(cz) * cell < corner.y + STORM_TILE; ++cz)
        for (i64 cx = cellOf(corner.x); static_cast<double>(cx) * cell < corner.x + STORM_TILE; ++cx) {
            const u64 h = hash3(cx, cz, b->storm, 0x57D2);
            const auto rnd = [&](u64 k) { return hashToFloat(hashCombine(h, k)); };
            const double x = (static_cast<double>(cx) + 0.9 * rnd(1)) * cell, z = (static_cast<double>(cz) + 0.9 * rnd(2)) * cell;
            // Heaps here, bare sand there.
            const float heap = std::clamp(0.55f + 1.6f * vnoise(x, z, 22.0f / voxelSize_, 0x57D3), 0.05f, 1.6f);
            if (rnd(3) >= windthrow_.driftwood * heap * (0.35f + 0.65f * best) * 1.5f || b->spares(dvec2(x, z))) continue;
            const Composed c = compose(sampleRaw(x, z), x, z, false);
            const float up = (c.rawHeight - seaLevel_) * voxelSize_;
            if (up < std::max(0.35f, b->wrack - 0.9f) || up > b->wrack + 0.15f || c.water > seaLevel_ + 0.5f || c.stage.seaSill > b->wrack + 0.4f || glm::length(c.gradient) > 0.5f || c.river > 0.3f) continue;
            float pick = rnd(4) * total;
            int kind = windthrow_.wrack.front().second;
            for (const auto& [w, k] : windthrow_.wrack) {
                kind = k;
                if ((pick -= w) < 0.0f) break;
            }
            const Structure& st = structures_.get(kind);
            Windfall f;
            f.kind = Windfall::Wrack, f.storm = b->storm, f.age = 0;
            f.tree.structure = kind, f.tree.variant = static_cast<int>(hashCombine(h, 5) % st.variants.size());
            f.tree.anchor = i64vec3(static_cast<i64>(std::floor(x)), static_cast<i64>(std::ceil(c.rawHeight - 0.5f)) - st.sink, static_cast<i64>(std::floor(z)));
            layDown(f);
            f.stand0 = f.lie0, f.stand1 = f.lie1, f.lo = f.lie0, f.hi = f.lie1;
            out.push_back(f);
        }
}

std::shared_ptr<const WorldGenerator::StormTile> WorldGenerator::buildStormTile(const StormDamage& s, i64 tx, i64 tz) const {
    auto tile = std::make_shared<StormTile>();
    const dvec2 mid((static_cast<double>(tx) + 0.5) * STORM_TILE, (static_cast<double>(tz) + 0.5) * STORM_TILE);
    if (std::none_of(s.blows.begin(), s.blows.end(), [&](const StormBlow& b) { return b.touches(mid, STORM_TILE); })) return tile;
    const SandScope still(0.0f);
    Windfall f;
    for (const StormPlant& t : *stormTrees(tx, tz))
        if (fell(s, t, f)) {
            const size_t at = tile->falls.size();
            tile->falls.push_back(f);
            for (const StormBlow& b : s.blows)
                if (b.storm == f.storm && b.age == f.age) {
                    regrow(b, f, tile->falls), tile->falls[at].moss = f.moss;
                    break;
                }
        }
    stormWrack(s, tx, tz, tile->falls);
    return tile;
}

std::shared_ptr<const WorldGenerator::StormTile> WorldGenerator::stormTile(const std::shared_ptr<const StormDamage>& s, i64 tx, i64 tz) const {
    const u64 key = StormBlow::guardKey(tx, tz);
    {
        std::lock_guard lock(stormTileMutex_);
        if (const auto it = stormTiles_.find(key); it != stormTiles_.end()) {
            auto& [made, kept] = it->second;
            if (made->version == s->version) return kept;
            const dvec2 mid((static_cast<double>(tx) + 0.5) * STORM_TILE, (static_cast<double>(tz) + 0.5) * STORM_TILE);
            if (made->sameNear(*s, mid, STORM_TILE)) return made = s, kept; // the change is elsewhere
        }
    }
    auto tile = buildStormTile(*s, tx, tz);
    std::lock_guard lock(stormTileMutex_);
    if (stormTiles_.size() > 3000) stormTiles_.clear();
    stormTiles_[key] = {s, tile};
    return tile;
}

std::shared_ptr<const WorldGenerator::StormColumn> WorldGenerator::stormColumn(const Column& col, int level, i64 x0, i64 z0) const {
    if (!windthrow_.on) return nullptr;
    const std::shared_ptr<const StormDamage> s = storm();
    if (!s || s->blows.empty()) return nullptr;
    std::lock_guard lock(col.stormMutex); // the chunks of a column wait for each other: they need the same answer
    if (col.storm && col.storm->version == s->version) return col.storm;
    auto out = std::make_shared<StormColumn>();
    out->version = s->version;
    const i64 extent = static_cast<i64>(CHUNK_SIZE) << level, reach = static_cast<i64>(windthrow_.reach) + (i64(1) << level);
    for (i64 tz = floorDiv(z0 - reach, STORM_TILE); tz <= floorDiv(z0 + extent + reach, STORM_TILE); ++tz)
        for (i64 tx = floorDiv(x0 - reach, STORM_TILE); tx <= floorDiv(x0 + extent + reach, STORM_TILE); ++tx) {
            const auto tile = stormTile(s, tx, tz);
            const size_t before = out->near.size();
            const i64 pad = i64(1) << level;
            for (const Windfall& f : tile->falls)
                if (f.hi.x + pad >= x0 && f.lo.x - pad < x0 + extent && f.hi.z + pad >= z0 && f.lo.z - pad < z0 + extent) out->near.push_back(&f);
            if (out->near.size() > before) out->tiles.push_back(tile);
        }
    col.storm = out;
    return out;
}

std::array<std::vector<i64vec3>, WorldGenerator::STORM_LEVELS> WorldGenerator::stormChanges(const StormDamage& from, const StormDamage& to, dvec2 center, const std::array<double, STORM_LEVELS>& reach) const {
    std::array<std::vector<i64vec3>, STORM_LEVELS> out;
    if (!windthrow_.on) return out;
    std::array<std::unordered_set<i64vec3, I64Vec3Hash>, STORM_LEVELS> seen;
    const auto mark = [&](const i64vec3& lo, const i64vec3& hi) {
        for (int l = 0; l < STORM_LEVELS; ++l) {
            if (static_cast<double>(hi.x) < center.x - reach[l] || static_cast<double>(lo.x) > center.x + reach[l] || static_cast<double>(hi.z) < center.y - reach[l] || static_cast<double>(lo.z) > center.y + reach[l]) continue;
            const i64 size = static_cast<i64>(CHUNK_SIZE) << l, pad = i64(1) << l;
            const i64vec3 a = floorDiv(lo - pad, size), b = floorDiv(hi + pad, size);
            for (i64 z = a.z; z <= b.z; ++z) for (i64 y = a.y; y <= b.y; ++y) for (i64 x = a.x; x <= b.x; ++x)
                if (seen[l].insert({x, y, z}).second) out[l].push_back({x, y, z});
        }
    };
    const double far = *std::max_element(reach.begin(), reach.end()) + windthrow_.reach;
    const auto tileOf = [](double v) { return static_cast<i64>(std::floor(v / STORM_TILE)); };
    const auto key = [](const Windfall& f) { return hashCombine(hash3(f.tree.anchor.x, f.tree.anchor.y, f.tree.anchor.z, f.kind == Windfall::Grown ? 2 + f.small : 1), static_cast<u64>(f.tree.structure)); };
    for (i64 tz = tileOf(center.y - far); tz <= tileOf(center.y + far); ++tz)
        for (i64 tx = tileOf(center.x - far); tx <= tileOf(center.x + far); ++tx) {
            if (from.sameNear(to, (dvec2(static_cast<double>(tx), static_cast<double>(tz)) + 0.5) * static_cast<double>(STORM_TILE), STORM_TILE)) continue;
            const auto was = buildStormTile(from, tx, tz), now = buildStormTile(to, tx, tz);
            std::unordered_map<u64, const Windfall*> old;
            for (const Windfall& f : was->falls) old[key(f)] = &f;
            for (const Windfall& f : now->falls) {
                const auto it = old.find(key(f));
                if (it != old.end()) {
                    const Windfall& o = *it->second;
                    old.erase(it);
                    if (o.storm == f.storm && o.kind == f.kind && o.age == f.age && o.lie0 == f.lie0 && o.lie1 == f.lie1) {
                        if (o.falling != f.falling) mark(f.lie0, f.lie1);
                        continue;
                    }
                    mark(o.lie0, o.lie1);
                }
                mark(f.stand0, f.stand1), mark(f.lie0, f.lie1);
            }
            for (const auto& [k, f] : old) mark(f->stand0, f->stand1), mark(f->lie0, f->lie1);
        }
    return out;
}

std::vector<WorldGenerator::StormWreck> WorldGenerator::stormWrecksNear(dvec3 c, double r) const {
    std::vector<StormWreck> out;
    const auto s = storm();
    if (!windthrow_.on || !s || s->blows.empty()) return out;
    static constexpr const char* NAMES[] = {"entwurzelt", "abgebrochen", "Ast verloren", "Treibholz", "nachgewachsen"};
    const auto tileOf = [](double v) { return static_cast<i64>(std::floor(v / STORM_TILE)); };
    for (i64 tz = tileOf(c.z - r); tz <= tileOf(c.z + r); ++tz)
        for (i64 tx = tileOf(c.x - r); tx <= tileOf(c.x + r); ++tx)
            for (const Windfall& f : stormTile(s, tx, tz)->falls) {
                if (glm::length(dvec2(f.tree.anchor.x - c.x, f.tree.anchor.z - c.z)) > r) continue;
                out.push_back({dvec3(f.tree.anchor) + dvec3(0.5, f.base, 0.5), f.tree.structure, NAMES[f.kind], f.length * voxelSize_, f.at + dvec3(f.along * f.length)});
            }
    return out;
}

// Material of the piece at a model point. `whole`: with all its leaves, before it struck the ground.
MaterialId WorldGenerator::windfallVoxel(const Windfall& f, const VoxelModel& m, vec3 q, float s, bool whole) const {
    const float vs = voxelSize_;
    if (f.kind == Windfall::Grown) {
        const ivec3 g = ivec3(glm::floor(q / s)) + m.anchor();
        const MaterialId mat = m.get(g.x, g.y, g.z);
        if (f.small == 0 || f.bark == AIR) return mat;
        if (mat != AIR && !(mats_.flags(mat) & MAT_FOLIAGE)) { // the coarse models swell thin boughs to lumps
            const auto& mips = structures_.get(f.tree.structure).variants[f.tree.variant].mips;
            const int fine = static_cast<int>(std::lround(std::log2(s))) - 1;
            if (fine >= static_cast<int>(mips.size())) return mat;
            const VoxelModel& n = mips[static_cast<size_t>(std::max(fine, 0))];
            const ivec3 b = (g - m.anchor()) * 2 + n.anchor();
            int wood = 0;
            for (int k = 0; k < 8; ++k) {
                const MaterialId c = n.get(b.x + (k & 1), b.y + (k >> 1 & 1), b.z + (k >> 2));
                wood += c != AIR && !(mats_.flags(c) & MAT_FOLIAGE);
            }
            if (wood > 3) return mat;
        } else if (mat != AIR) return mat;
        // A thin trunk or tip would be lost: what the model itself has in its middle stays.
        if (std::abs(q.x - 0.5f) > 0.5f * s || std::abs(q.z - 0.5f) > 0.5f * s) return AIR;
        const VoxelModel& own = structures_.get(f.tree.structure).variants[f.tree.variant].mips[0];
        const int half = static_cast<int>(0.5f * s);
        for (int k = -half; k < std::max(half, 1); ++k)
            if (const MaterialId c = own.get(own.anchor().x, static_cast<int>(std::floor(q.y)) + k + own.anchor().y, own.anchor().z); c != AIR) return c;
        return AIR;
    }
    const float old = static_cast<float>(f.age - 3); // rotting wood (D-W62)
    if (f.age > 6 && f.kind != Windfall::Wrack) return AIR;
    if (f.age > 3 && f.kind < Windfall::Torn) {
        const float r = glm::length(vec2(q.x - 0.5f, q.z - 0.5f)), trunk = std::max(windthrow_.timber[f.tree.structure][f.tree.variant].trunk, 0.6f * s);
        const bool plate = f.kind == Windfall::Uprooted && q.y < f.base + 2.0f;
        const float n = valueNoise3(q * 0.16f, static_cast<u64>(f.tree.anchor.x) * 31 + static_cast<u64>(f.tree.anchor.z) + 7);
        if (r > (plate ? f.plate * (1.3f - 0.25f * old) : trunk * (3.0f - 0.7f * old)) || n < -0.8f + 0.2f * old) return AIR; // first the twigs, then holes
    }
    if (f.kind == Windfall::Uprooted && q.y < f.base + 0.5f && q.y > f.base - 0.55f / vs) {
        // Root plate: earth held by the roots, ragged at the rim, with roots sticking out.
        const vec2 d(q.x - 0.5f, q.z - 0.5f);
        const float r = glm::length(d), az = std::atan2(d.y, d.x), deep = f.base - q.y;
        if (r < 1.3f * f.plate) {
            const u64 seed = static_cast<u64>(f.tree.anchor.x) * 31 + static_cast<u64>(f.tree.anchor.z);
            const float rim = f.plate * (0.72f + 0.25f * valueNoise3(vec3(1.7f * std::cos(az), 1.7f * std::sin(az), 0.02f * deep), seed));
            const float spoke = valueNoise3(vec3(5.0f * std::cos(az), 5.0f * std::sin(az), 1.2f * r / f.plate), seed + 1);
            if (r < rim && deep < (0.5f - 0.3f * r / f.plate) / vs) return spoke > 0.42f ? windthrow_.root : windthrow_.soil;
            if (spoke > 0.5f && deep < 0.22f / vs) return windthrow_.root;
        }
    }
    if (f.kind == Windfall::Torn)
        if (const int wood = f.bough(q, s)) return wood == 2 && f.age < 2 ? windthrow_.wood : f.bark;
    if (f.kind == Windfall::Uprooted && q.y < f.base - 1.0f) return AIR;
    if (f.kind == Windfall::Snapped && q.y <= f.tear + Windfall::splinter(q.x, q.z)) return AIR;
    if (f.kind == Windfall::Torn && !f.ofLimb(q)) return AIR;
    const ivec3 g = ivec3(glm::floor(q / s)) + m.anchor();
    const MaterialId mat = m.get(g.x, g.y, g.z);
    if (mat == AIR) return AIR;
    if (mats_.flags(mat) & MAT_FOLIAGE) {
        if (whole) return mat;
        // Some of it is torn off at once; it withers within days and falls.
        const float u = hashToFloat(hash3(g.x, g.y, g.z, 0x57D4));
        if (u < (f.age == 0 ? (f.kind == Windfall::Torn ? 0.35f : 0.15f) : f.age == 1 ? 0.6f : 0.97f)) return AIR;
        return f.age > 0 ? windthrow_.withered : mat;
    }
    return f.kind == Windfall::Snapped && f.age < 2 && q.y < f.tear + Windfall::splinter(q.x, q.z) + 2.5f ? windthrow_.wood
           : f.moss != AIR && f.age > 3 && f.kind < Windfall::Torn && glm::dot(vec2(f.toModel[1].x, f.toModel[1].z), vec2(q.x - 0.5f, q.z - 0.5f)) > 0.0f // the upper side
                     && valueNoise3(q * 0.22f, 0x57D9) < -0.35f + 0.25f * old ? f.moss : mat;
}

void WorldGenerator::stampWindfall(MaterialId* ws, int level, i64vec3 originL, const Windfall& f) const {
    const auto& mips = structures_.get(f.tree.structure).variants[f.tree.variant].mips;
    if (f.kind == Windfall::Grown && level > (f.small == 0 ? 1 : 2) && f.length < 60.0f) return; // too small to be seen from there
    const VoxelModel& m = mips[std::min<size_t>(level + f.small, mips.size() - 1)];
    const int step = 1 << level;
    const float s = static_cast<float>(step);
    const ivec3 lo(glm::max(floorDiv(f.lie0, static_cast<i64>(step)) - originL, i64vec3(0))), hi(glm::min(floorDiv(f.lie1, static_cast<i64>(step)) - originL, i64vec3(CHUNK_SIZE - 1)));
    const vec3 corner = vec3((dvec3(originL) + 0.5) * static_cast<double>(step) - f.at);
    for (int z = lo.z; z <= hi.z; ++z)
        for (int y = lo.y; y <= hi.y; ++y) {
            vec3 q = f.toModel * (corner + vec3(static_cast<float>(lo.x), static_cast<float>(y), static_cast<float>(z)) * s) + f.pivot;
            for (int x = lo.x; x <= hi.x; ++x, q += f.toModel[0] * s) {
                const MaterialId mat = windfallVoxel(f, m, q, s * static_cast<float>(1 << f.small), false);
                if (mat == AIR) continue;
                MaterialId& dst = ws[voxelIndex(x, y, z)];
                if (dst == AIR || mats_.isPlant(dst) || mats_.isLiquid(dst)) dst = mat;
            }
        }
}

// The next tree to fall before the eyes of the player (D-W59).
// How near to a place (voxels) it comes on its way down.
double WorldGenerator::passes(const Windfall& f, dvec2 foot, dvec2 me) {
    const dvec2 lies = dvec2(f.at.x, f.at.z) + dvec2(f.along.x, f.along.z) * static_cast<double>(f.kind == Windfall::Torn ? 0.0f : f.length), line = lies - foot;
    const double k = std::clamp(glm::dot(me - foot, line) / std::max(glm::dot(line, line), 1.0), 0.0, 1.0);
    return glm::length(foot + line * k - me);
}

// Would it strike what the player has built since the blow?
bool WorldGenerator::guarded(const TreeFallAsk& ask, const Windfall& f) {
    if (!ask.guards || ask.guards->empty()) return false;
    const auto cell = [](i64 v) { return floorDiv(v, StormBlow::GUARD_CELL); };
    for (i64 z = cell(f.lie0.z) - 1; z <= cell(f.lie1.z) + 1; ++z)
        for (i64 x = cell(f.lie0.x) - 1; x <= cell(f.lie1.x) + 1; ++x)
            if (ask.guards->contains(StormBlow::guardKey(x, z))) return true;
    return false;
}

std::shared_ptr<TreeFall> WorldGenerator::nextTreeFall(const StormDamage& s, const TreeFallAsk& ask) const {
    const int gale = s.gale();
    if (!windthrow_.on || gale < 0) return nullptr;
    const SandScope still(0.0f);
    StormDamage open = s;
    const StormBlow& blow = s.blows[static_cast<size_t>(gale)];
    StormBlow& last = open.blows[static_cast<size_t>(gale)];
    last.spare = last.viewReach = 0.0f, last.loose = nullptr;
    const dvec2 me(ask.player.x, ask.player.z);
    Windfall best, f;
    float bestScore = -1.0f;
    const auto tileOf = [](double v) { return static_cast<i64>(std::floor(v / STORM_TILE)); };
    for (i64 tz = tileOf(me.y - ask.far); tz <= tileOf(me.y + ask.far); ++tz)
        for (i64 tx = tileOf(me.x - ask.far); tx <= tileOf(me.x + ask.far); ++tx)
            for (const StormPlant& t : *stormTrees(tx, tz)) {
                const dvec2 foot(static_cast<double>(t.at.anchor.x) + 0.5, static_cast<double>(t.at.anchor.z) + 0.5), way = foot - me;
                const double r = glm::length(way);
                if (r > ask.far || std::abs(static_cast<double>(t.at.anchor.y) - ask.player.y) > ask.far) continue;
                if (!blow.spares(foot) || blow.looseAt(t.at.anchor) != StormBlow::Spared) continue;
                if (fell(s, t, f) || !fell(open, t, f) || f.storm != last.storm) continue;
                // It must not strike the player: the whole line it falls along keeps away.
                if (passes(f, foot, me) < ask.near || guarded(ask, f)) continue;
                const u64 h = hash3(t.at.anchor.x, t.at.anchor.z, static_cast<i64>(ask.seed), 0x57D6);
                const bool seen = glm::dot(vec2(way), ask.view) > 0.6f * static_cast<float>(r);
                const float weight = (f.kind == Windfall::Torn ? 0.3f : 1.0f) * (seen ? 5.0f : 1.0f) / (1.0f + static_cast<float>(r) * voxelSize_ / 35.0f);
                const float score = std::pow(hashToFloat(h), 1.0f / weight);
                if (score > bestScore) bestScore = score, best = f;
            }
    if (bestScore < 0.0f) return nullptr;
    return cutTreeFall(best, ask);
}

std::vector<std::shared_ptr<TreeFall>> WorldGenerator::laneTreeFalls(const StormDamage& from, const StormDamage& to, TreeFallAsk ask, int most) const {
    std::vector<std::shared_ptr<TreeFall>> out;
    if (!windthrow_.on || to.blows.empty() || !to.blows.back().track) return out;
    const SandScope still(0.0f);
    StormDamage open = to; // as if it had spared nobody
    StormBlow& lane = open.blows.back();
    lane.spare = 0.0f;
    const dvec2 me(ask.player.x, ask.player.z);
    struct Found {
        Windfall f;
        float score = 0.0f;
        double away = 0.0;
    };
    std::vector<Found> found;
    Windfall f;
    const auto tileOf = [](double v) { return static_cast<i64>(std::floor(v / STORM_TILE)); };
    for (i64 tz = tileOf(me.y - ask.far); tz <= tileOf(me.y + ask.far); ++tz)
        for (i64 tx = tileOf(me.x - ask.far); tx <= tileOf(me.x + ask.far); ++tx) {
            if (from.sameNear(to, (dvec2(static_cast<double>(tx), static_cast<double>(tz)) + 0.5) * static_cast<double>(STORM_TILE), STORM_TILE)) continue;
            for (const StormPlant& t : *stormTrees(tx, tz)) {
                const dvec2 foot(static_cast<double>(t.at.anchor.x) + 0.5, static_cast<double>(t.at.anchor.z) + 0.5), way = foot - me;
                const double r = glm::length(way);
                if (r > ask.far || std::abs(static_cast<double>(t.at.anchor.y) - ask.player.y) > ask.far || lane.looseAt(t.at.anchor) != StormBlow::Spared) continue;
                if (!fell(open, t, f) || f.storm != lane.storm || f.kind == Windfall::Torn) continue;
                Windfall before;
                if (fell(from, t, before) && before.kind != Windfall::Torn) continue;
                if (passes(f, foot, me) < ask.near || guarded(ask, f)) continue;
                const bool seen = glm::dot(vec2(way), ask.view) > 0.5f * static_cast<float>(r);
                found.push_back({f, (seen ? 4.0f : 1.0f) * std::min(f.length * voxelSize_, 25.0f) / (25.0f + static_cast<float>(r) * voxelSize_), r});
            }
        }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.score > b.score; });
    if (static_cast<int>(found.size()) > most) found.resize(static_cast<size_t>(std::max(most, 0)));
    const size_t words = ask.mostWords / 3, parts = ask.mostParts / 3; // no tree takes the room of all others
    for (const Found& k : found) {
        // As fine as the world is drawn there or one step coarser; without room for that it falls without a show.
        const double m = k.away * voxelSize_;
        const int level = m < 45.0 ? 0 : m < 110.0 ? 1 : 2;
        TreeFallAsk one = ask;
        one.mostWords = std::min(ask.mostWords, words), one.mostParts = std::min(ask.mostParts, parts);
        auto tree = cutTreeFall(k.f, one, level, level + 1);
        if (!tree) continue;
        for (const PackedModel& p : tree->parts) ask.mostWords -= p.words.size();
        ask.mostParts -= tree->parts.size();
        out.push_back(std::move(tree));
    }
    return out;
}

std::shared_ptr<TreeFall> WorldGenerator::cutTreeFall(const Windfall& f, const TreeFallAsk& ask, int coarse, int coarsest) const {
    const Placement& p = f.tree;
    const Timber& timber = windthrow_.timber[p.structure][p.variant];
    const auto& mips = structures_.get(p.structure).variants[p.variant].mips;
    auto out = std::make_shared<TreeFall>();
    out->kind = f.kind == Windfall::Uprooted ? TreeFall::Uprooted : f.kind == Windfall::Snapped ? TreeFall::Snapped : TreeFall::Limb;
    out->storm = f.storm, out->tree = p.anchor, out->structure = p.structure;
    const glm::mat3 turned = turnMatrix(p.rotation);
    out->stand = glm::quat_cast(turned), out->lie = glm::quat_cast(glm::transpose(f.toModel));
    out->pivot = f.pivot, out->to = f.at;
    out->from = dvec3(static_cast<double>(p.anchor.x) + 0.5, static_cast<double>(p.anchor.y), static_cast<double>(p.anchor.z) + 0.5) + dvec3(turned * (f.pivot - vec3(0.5f, 0.0f, 0.5f)));
    out->dir = glm::normalize(vec3(f.along.x, 0.0f, f.along.z));
    out->angle = std::acos(std::clamp((glm::transpose(f.toModel) * vec3(0, 1, 0)).y, -1.0f, 1.0f));
    out->height = f.length, out->trunk = timber.trunk, out->crown = timber.crown;
    if (f.kind == Windfall::Torn) out->crown = f.limb.w;
    out->wood = timber.bark;
    out->stand0 = f.stand0, out->stand1 = f.stand1, out->lie0 = f.lie0, out->lie1 = f.lie1;

    // Box of the piece in the model.
    const VoxelModel& m0 = mips[0];
    vec3 b0 = -vec3(m0.anchor()), b1 = vec3(m0.size() - m0.anchor());
    if (f.kind == Windfall::Torn) b0 = vec3(f.limb) - 1.4f * f.limb.w, b1 = vec3(f.limb) + 1.4f * f.limb.w;
    else if (f.kind == Windfall::Snapped) b0.y = f.tear;
    else b0 = glm::min(b0, vec3(-1.3f * f.plate, f.base - 0.6f / voxelSize_, -1.3f * f.plate)), b1 = glm::max(b1, vec3(1.3f * f.plate));
    constexpr int BLOCK = 64; // Renderer::MAX_MODEL_SIZE
    const vec3 near = f.kind == Windfall::Torn ? vec3(f.limb) : vec3(0.5f, f.pivot.y + 14.0f, 0.5f);
    for (int level = std::min(coarse, static_cast<int>(mips.size()) - 1); level < static_cast<int>(mips.size()) && level <= coarsest; ++level) {
        const int step = 1 << level;
        const float s = static_cast<float>(step);
        const VoxelModel& m = mips[level];
        const ivec3 lo(glm::floor(b0 / s)), hi(glm::ceil(b1 / s));
        out->parts.clear(), out->step = step;
        size_t words = 0;
        float closest = 1e9f;
        std::vector<MaterialId> dense(static_cast<size_t>(BLOCK) * BLOCK * BLOCK);
        for (int bz = lo.z; bz < hi.z; bz += BLOCK) for (int by = lo.y; by < hi.y; by += BLOCK) for (int bx = lo.x; bx < hi.x; bx += BLOCK) {
            ivec3 c0(BLOCK), c1(-1);
            for (int z = 0; z < BLOCK; ++z) for (int y = 0; y < BLOCK; ++y) for (int x = 0; x < BLOCK; ++x) {
                MaterialId& v = dense[static_cast<size_t>(x) + BLOCK * (static_cast<size_t>(y) + BLOCK * static_cast<size_t>(z))];
                v = AIR;
                const ivec3 g(bx + x, by + y, bz + z);
                if (g.x >= hi.x || g.y >= hi.y || g.z >= hi.z) continue;
                const vec3 q = (vec3(g) + 0.5f) * s;
                MaterialId mat = windfallVoxel(f, m, q, s, true);
                if (mat == AIR) continue;
                const u32 flags = mats_.flags(mat);
                if (flags & MAT_FOLIAGE) {
                    if ((flags & MAT_DECIDUOUS) && hashToFloat(hash3(g.x, g.y, g.z, 0x57D7)) >= ask.foliage) continue;
                    if (out->leaf == AIR) out->leaf = mat;
                }
                v = mat;
                c0 = glm::min(c0, ivec3(x, y, z)), c1 = glm::max(c1, ivec3(x, y, z));
                if (const float d = glm::length(q - near); level == 0 && d < closest && m.get(g.x + m.anchor().x, g.y + m.anchor().y, g.z + m.anchor().z) != AIR) {
                    closest = d, out->probed = mat;
                    const ivec2 t = turn(g.x, g.z, p.rotation);
                    out->probe = p.anchor + i64vec3(t.x, g.y, t.y);
                }
            }
            if (c1.x < 0) continue;
            PackedModel part;
            part.size = c1 - c0 + 1, part.anchor = -(ivec3(bx, by, bz) + c0);
            const size_t count = static_cast<size_t>(part.size.x) * part.size.y * part.size.z;
            part.words.assign((count + 1) / 2, 0u);
            size_t i = 0;
            for (int z = c0.z; z <= c1.z; ++z) for (int y = c0.y; y <= c1.y; ++y) for (int x = c0.x; x <= c1.x; ++x, ++i)
                part.words[i / 2] |= static_cast<u32>(dense[static_cast<size_t>(x) + BLOCK * (static_cast<size_t>(y) + BLOCK * static_cast<size_t>(z))]) << (16 * (i & 1));
            words += part.words.size();
            out->parts.push_back(std::move(part));
        }
        if (words <= ask.mostWords && out->parts.size() <= ask.mostParts) return out->parts.empty() ? nullptr : out;
    }
    return nullptr;
}

// The hole a root plate leaves.
void WorldGenerator::digRootPit(MaterialId* ws, int level, i64vec3 origin, const Column& col, const Windfall& f) const {
    if (f.kind != Windfall::Uprooted || level > 2) return;
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const float s = static_cast<float>(step), deepest = (0.14f * f.plate + 0.25f / voxelSize_), filled = 0.17f * deepest * static_cast<float>(std::max(f.age - 2, 0)); // it fills up again
    const vec2 dir = glm::normalize(vec2(f.along.x, f.along.z));
    const dvec2 mid = dvec2(static_cast<double>(f.tree.anchor.x) + 0.5, static_cast<double>(f.tree.anchor.z) + 0.5) - dvec2(dir) * static_cast<double>(0.15f * f.plate);
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            const int ci = x + z * N;
            const vec2 d(dvec2(static_cast<double>(origin.x) + (x + 0.5) * step, static_cast<double>(origin.z) + (z + 0.5) * step) - mid);
            const vec2 e = vec2(glm::dot(d, dir) * 1.25f, glm::dot(d, vec2(-dir.y, dir.x))) / (0.95f * f.plate);
            const float r = glm::dot(e, e) + 0.2f * vnoise(static_cast<double>(origin.x + x * step), static_cast<double>(origin.z + z * step), 0.8f / voxelSize_, 0x57D5);
            const float h = col.height[ci], depth = deepest * (1.0f - r) - filled;
            if (r >= 1.0f || depth < 0.5f || col.water[ci] > h - depth - 2.0f) continue;
            for (int y = 0; y < N; ++y) {
                const float wy = static_cast<float>(origin.y) + (static_cast<float>(y) + 0.5f) * s;
                if (wy < h - depth - s || wy > h + 1.0f / voxelSize_) continue;
                MaterialId& v = ws[voxelIndex(x, y, z)];
                if (v == AIR || (wy >= h && !mats_.isPlant(v))) continue;
                v = wy < h - depth ? windthrow_.soil : AIR;
            }
        }
}

} // namespace vox
