// Caves of the sea (D-H23). See SeaCaves.hpp. Part of WorldGenerator, data in assets/caves.json ("seaCaves").
//
//   Hole    behind the wall of a blue or karst hole (blueHolesNear): notches all around, galleries at several depths, halls
//   Grotto  a half flooded gate in a steep coast, a hall with a shore, behind it a sump to flooded halls
//   Cliff   an opening in a slope below the surface
//   Pit     a collapsed roof in the open sea bed, down to hot halls where the lava belt is near
//
// Below sea level everything is full of water, except for trapped air under the ceiling of some halls. A mantle of rock
// around the parts closes natural caves that come too close; those never ask for sea caves.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vox {
namespace {
using Part = SeaCave::Part;
using PT = SeaCave::Part::Type;
using Kind = SeaCave::Kind;

constexpr float PI = std::numbers::pi_v<float>;
constexpr float MANTLE = 15.0f;       // rock around the parts
constexpr float SKIN = 2.6f;          // of it with the look of the cave
constexpr float SHELL = 22.0f;        // rock kept around the shaft of a blue hole: its water stood beside dry natural caves
constexpr float ROUGH = 8.0f;         // most that the rough walls stand out or back
constexpr float COVER = 42.0f;        // rock between a ceiling and the ground above it
constexpr float MARGIN = 24.0f;       // of the bounds of a part
constexpr double REACH = 3500.0;      // farthest part from the origin
constexpr float SLOPE = 0.55f;        // of a shore
constexpr float SHORE_TOP = SeaHideout::TERRACE; // of a shore above its water
constexpr double TOP = 900.0;         // highest a cave reaches above the sea: the way out of a hideout

vec2 heading(float yaw) { return {std::cos(yaw), std::sin(yaw)}; }

// Voxels inside the plain shape of a part (> 0), roughly the distance to its wall.
float partField(const Part& s, vec3 p, float notchWall) {
    if (s.type == PT::Tube) {
        const vec3 ab = s.b - s.a;
        const float t = std::clamp(glm::dot(p - s.a, ab) / std::max(glm::dot(ab, ab), 1e-3f), 0.0f, 1.0f);
        const float r = glm::mix(s.ra, s.rb, t);
        vec3 o = p - (s.a + ab * t);
        const bool steep = std::abs(ab.y) > 0.75f * glm::length(ab);
        if (steep) return r - glm::length(o);
        const float floor = o.y + 0.7f * r * s.up;
        o.y /= s.up;
        return std::min((r - glm::length(o)) * std::min(1.0f, 0.5f + 0.5f * s.up), floor);
    }
    if (s.type == PT::Hall) {
        const vec3 o = p - s.a;
        const vec2 u = heading(s.turn);
        const float along = o.x * u.x + o.z * u.y, across = o.z * u.x - o.x * u.y;
        const vec3 q(along / s.ra, o.y / (o.y > 0.0f ? s.up : 1.45f * s.down), across / s.rb);
        const float k = glm::length(q);
        float d = (1.0f - k) * std::min({s.ra, s.rb, 1.3f * s.up});
        d = std::min(d, o.y + s.down);
        if (s.shore) d = std::min(d, p.y - std::min(s.level + SHORE_TOP, s.level + SHORE_TOP - SLOPE * (0.55f * s.ra - along)));
        return d;
    }
    // Notch: from the wall of the hole outwards.
    const float dy = (p.y - s.a.y) / s.rb;
    if (std::abs(dy) >= 1.0f || notchWall > 1e8f) return -1e3f;
    const float deep = s.ra * (0.75f + 0.5f * valueNoise3(vec3(p.x, 0.0f, p.z) * 0.012f, s.seed)) * std::sqrt(1.0f - dy * dy);
    return std::min(deep - notchWall, (1.0f - std::abs(dy)) * s.rb);
}

float rough(const Part& s, vec3 p) {
    if (s.cut) return std::abs(s.b.y - s.a.y) > 0.75f * glm::length(s.b - s.a) ? 0.0f : 0.9f * valueNoise3(p * 0.13f, s.seed);
    const float size = s.type == PT::Hall ? 5.5f : s.type == PT::Notch ? 4.0f : std::min(0.24f * s.ra, 5.0f);
    return size * (valueNoise3(p * 0.045f, s.seed) + 0.45f * valueNoise3(p * 0.13f, s.seed + 1));
}

void bounds(Part& s) {
    vec3 r;
    if (s.type == PT::Tube) r = vec3(std::max(s.ra, s.rb)) * vec3(1.0f, std::max(1.0f, s.up), 1.0f);
    else if (s.type == PT::Hall) r = vec3(std::max(s.ra, s.rb), std::max(s.up, s.down), std::max(s.ra, s.rb));
    else return;
    s.lo = glm::min(s.a, s.b) - r - MARGIN, s.hi = glm::max(s.a, s.b) + r + MARGIN;
}

// Trapped air: is the height above its water under the ceiling of this hall?
bool inDome(const Part& s, vec3 p) {
    if (!s.dome || p.y < s.level) return false;
    const vec3 o = p - s.a;
    const vec2 u = heading(s.turn);
    const vec3 q((o.x * u.x + o.z * u.y) / (s.ra + 14.0f), o.y / (s.up + 14.0f), (o.z * u.x - o.x * u.y) / (s.rb + 14.0f));
    return glm::dot(q, q) < 1.0f;
}
} // namespace

// Wall of the hole seen from a column: voxels outside of the opening, < 0 in it.
float WorldGenerator::seaCaveWall(const SeaCaveSite& s, double x, double z) const {
    if (s.cave.kind != Kind::Hole) return 1e9f;
    const float d = blueHoleDistance(s.hole, x, z);
    const float inner = 1.0f - (s.hole.karst ? uw_.blueHoles.karst.funnel : uw_.blueHoles.funnel);
    return d > 1e20f ? 1e9f : (d - inner) * s.hole.radius;
}

float WorldGenerator::seaCaveAir(const SeaCaveSite& s, vec3 p, const Part* const* parts, size_t n, const Part** at, float wall) const {
    float best = -1e3f;
    const Part* b = nullptr;
    const bool drawing = wall > -1e8f; // the wall of the hole is known per column
    for (size_t i = 0; i < n; ++i) {
        const Part& e = *parts[i];
        if (glm::any(glm::lessThan(p, e.lo)) || glm::any(glm::greaterThan(p, e.hi))) continue;
        float w = 1e9f;
        if (e.type == PT::Notch) w = !drawing ? seaCaveWall(s, s.cave.origin.x + p.x, s.cave.origin.z + p.z) : wall;
        float d = partField(e, p, w);
        if (d < best || d < -MANTLE - 8.0f) continue;
        if (std::abs(d) < SKIN + ROUGH) d += rough(e, p); // farther away it changes nothing
        if (d > best) best = d, b = &e;
        if (drawing && d > ROUGH) break; // open for sure
    }
    if (at) *at = b;
    return best;
}

void WorldGenerator::loadSeaCaves(const nlohmann::json& j) {
    SeaCaveSettings& c = seaCaves_;
    const float v = 1.0f / voxelSize_;
    c.cell = static_cast<i64>(j.at("cell").get<float>() * v);
    if (static_cast<double>(c.cell) < 2.0 * REACH + 4000.0) throw std::runtime_error("seaCaves: cell too small for the reach of a cave");
    c.grotto = j.value("grotto", 0.6f), c.cliff = j.value("cliff", 0.5f), c.pit = j.value("pit", 0.3f), c.dome = j.value("dome", 0.3f);
    c.coastRise = j.value("coastRise", 13.0f) * v, c.bedRise = j.value("bedRise", 5.0f) * v;
    c.heatNear = j.value("heatNear", 90.0f);
    c.shrine = j.value("shrine", 0.3f), c.camp = j.value("camp", 0.5f);
    const auto& names = j.at("labels");
    c.labels = {names.at("hole").get<std::string>(), names.at("grotto").get<std::string>(), names.at("cliff").get<std::string>(), names.at("pit").get<std::string>()};
    auto id = [&](const char* n) { return mats_.id(j.at("materials").at(n).get<std::string>()); };
    c.block = id("block"), c.blockDark = id("blockDark"), c.bronze = id("bronze"), c.pearl = id("pearl"), c.shell = id("shell"), c.rune = id("rune");
    c.plank = id("plank"), c.cloth = id("cloth"), c.lamp = id("lamp"), c.ash = id("ash"), c.bone = id("bone"), c.iron = id("iron");
    if (j.contains("hideout")) {
        const auto& h = j["hideout"];
        auto hid = [&](const char* n) { return mats_.id(h.at("materials").at(n).get<std::string>()); };
        c.hideout.chance = h.at("chance").get<float>(), c.hideout.label = h.at("label").get<std::string>();
        c.hideout.temperature = {h.at("temperature")[0].get<float>(), h.at("temperature")[1].get<float>()};
        c.hideout.m = {hid("plank"), hid("plankWet"), hid("timber"), hid("cloth"), hid("sack"), hid("rope"), hid("iron"), hid("ironDark"), hid("lamp"),
                       hid("coin"), hid("straw"), hid("bottle"), hid("map"), hid("sand"), hid("moss"), hid("ivy"), hid("ladder"), hid("tar")};
    }
    for (const auto& l : j.at("looks")) {
        SeaCaveLook k;
        k.weight = l.value("weight", 1.0f);
        k.mouth = l.value("mouth", 0.0f), k.heat = l.value("heat", false);
        auto range = [&](const char* key, vec2 none) { return l.contains(key) ? vec2(l[key][0].get<float>(), l[key][1].get<float>()) : none; };
        k.depth = range("depth", vec2(-1e9f, 1e9f)), k.temperature = range("temperature", vec2(-1e9f, 1e9f));
        for (const auto& name : l.value("kinds", nlohmann::json::array({"hole", "grotto", "cliff", "pit"}))) {
            const std::string s = name.get<std::string>();
            k.kinds |= s == "hole" ? 1 : s == "grotto" ? 2 : s == "cliff" ? 4 : s == "pit" ? 8 : throw std::runtime_error("seaCaves: unknown kind " + s);
        }
        const nlohmann::json none = {{"name", l.at("name")}};
        loadCaveRoom(none, &l, k.room);
        for (auto& grid : k.room.features)
            for (auto& list : grid)
                for (CaveFeature& f : list) f.inWater = true;
        for (CaveFeature& f : k.room.centre) f.inWater = true;
        for (const auto& f : l.value("finds", nlohmann::json::array())) {
            const std::string name = f.at("structure").get<std::string>();
            const int index = structures_.index(name);
            if (index < 0) throw std::runtime_error("seaCaves: unknown structure " + name);
            k.finds.push_back({index, f.value("chance", 0.3f), f.value("onShore", false)});
        }
        c.looks.push_back(std::move(k));
    }
    if (c.looks.empty()) throw std::runtime_error("seaCaves: no looks");
}

// ------------------------------------------------------------------------------------------
// Layout
// ------------------------------------------------------------------------------------------

// Works out one cave: finds ways and rooms below enough rock, then what grows in them.
struct WorldGenerator::SeaCaveBuilder {
    const WorldGenerator& g;
    SeaCaveSite& site;
    SeaCave& cave;
    Rng rng;
    float temperature = 10.0f;
    std::vector<int> halls;
    std::vector<int> palette; // a cave has a few characters, not all of them

    SeaCaveBuilder(const WorldGenerator& gen, SeaCaveSite& s) : g(gen), site(s), cave(s.cave), rng(s.cave.seed) {}

    float ground(vec3 p) const { // height of the ground, relative to the origin
        const double x = cave.origin.x + p.x, z = cave.origin.z + p.z;
        return g.compose(g.sampleRaw(x, z), x, z, false).rawHeight - static_cast<float>(cave.origin.y);
    }
    bool covered(vec3 p, float top) const { return ground(p) - p.y - top > COVER; }
    // Would `s` reach into the trapped air of `o` from above its water?
    static bool opensAir(const Part& s, const Part& o) {
        if (!o.dome) return false;
        if (s.type != PT::Tube) return true;
        for (int k = 0; k <= 6; ++k) {
            const float t = static_cast<float>(k) / 6.0f, r = glm::mix(s.ra, s.rb, t) + 8.0f, tall = r * std::max(1.0f, s.up);
            const vec3 p = glm::mix(s.a, s.b, t);
            Part wide = o;
            wide.ra += r, wide.rb += r, wide.up += r, wide.level = -1e9f;
            if (p.y + tall > o.level && inDome(wide, p)) return true;
        }
        return false;
    }
    // Above sea level only a grotto is open; everything else has to stay below it.
    bool fits(const Part& s) const {
        if (glm::length(vec2(s.a.x, s.a.z)) + s.ra > static_cast<float>(REACH) - 80.0f || glm::length(vec2(s.b.x, s.b.z)) + s.ra > static_cast<float>(REACH) - 80.0f) return false;
        for (const Part& o : cave.parts) {
            if (!o.dome && !s.dome) continue;
            if (glm::any(glm::greaterThan(s.lo + 8.0f, o.hi)) || glm::any(glm::lessThan(s.hi - 8.0f, o.lo))) continue;
            if (opensAir(s, o) || opensAir(o, s)) return false;
        }
        return true;
    }

    // Character of a room at this place.
    int pickLook(vec3 p, bool mouth, int before) {
        const float depthM = -(p.y + static_cast<float>(cave.origin.y - g.seaLevel_)) * g.voxelSize_;
        const double x = cave.origin.x + p.x, z = cave.origin.z + p.z;
        const float under = (ground(p) - p.y) * g.voxelSize_;
        const vec2 belt = g.beltAt(x, z);
        const bool hot = g.belt_.enabled && belt.x - under < g.seaCaves_.heatNear;
        float sum = 0.0f;
        std::vector<float> w;
        for (size_t i = 0; i < g.seaCaves_.looks.size(); ++i) {
            const SeaCaveLook& l = g.seaCaves_.looks[i];
            float f = mouth ? l.mouth : l.weight;
            if (!(l.kinds & (1 << static_cast<int>(cave.kind))) || depthM < l.depth.x || depthM > l.depth.y || temperature < l.temperature.x || temperature > l.temperature.y) f = 0.0f;
            if (l.heat && !mouth) f *= hot ? 6.0f : 0.12f;
            if (!mouth && !l.heat && palette.size() >= 3 && std::find(palette.begin(), palette.end(), static_cast<int>(i)) == palette.end()) f = 0.0f;
            if (!mouth && static_cast<int>(i) == before) f *= 1.6f; // neighbours often look alike
            w.push_back(f), sum += f;
        }
        if (sum <= 0.0f) return before >= 0 ? before : 0;
        float roll = rng.uniform() * sum;
        for (size_t i = 0; i < w.size(); ++i)
            if ((roll -= w[i]) < 0.0f) {
                if (!mouth && !g.seaCaves_.looks[i].heat && std::find(palette.begin(), palette.end(), static_cast<int>(i)) == palette.end()) palette.push_back(static_cast<int>(i));
                return static_cast<int>(i);
            }
        return std::max(before, 0);
    }

    // A winding passage from `p`; returns its end, or false if it could not get on.
    bool passage(vec3& p, float& yaw, float pitch, float length, float r, float tall, int look, bool mouth) {
        const size_t before = cave.parts.size();
        float done = 0.0f;
        const float wind = rng.range(0.25f, 0.6f);
        while (done < length) {
            const float step = std::min(rng.range(38.0f, 66.0f), length - done + 20.0f);
            bool ok = false;
            for (int k = 0; k < 9 && !ok; ++k) {
                const bool first = mouth && done == 0.0f;
                const float turn = first ? 0.0f : wind * rng.range(-1.0f, 1.0f) + (k > 2 ? (k % 2 ? 0.35f : -0.35f) * static_cast<float>(k - 2) : 0.0f);
                const float dive = pitch + (first ? 0.0f : rng.range(-0.18f, 0.18f)) - 0.12f * static_cast<float>(k);
                const vec2 u = heading(yaw + turn);
                Part s;
                s.a = p, s.b = p + vec3(u.x * std::cos(dive), std::sin(dive), u.y * std::cos(dive)) * step;
                s.ra = r, s.rb = r = std::clamp(r * rng.range(0.85f, 1.17f), 12.0f / std::min(1.0f, tall), 34.0f);
                s.up = tall, s.look = look, s.seed = rng.next() >> 16, s.mouth = first;
                bounds(s);
                if (!covered(s.b, s.rb * std::max(1.0f, tall)) || (!first && !covered(0.5f * (s.a + s.b), s.ra * std::max(1.0f, tall))) || !fits(s)) continue;
                cave.parts.push_back(s);
                p = s.b, yaw += turn, done += step, ok = true;
            }
            if (!ok) break;
        }
        if (done < 0.5f * length || done < 60.0f) {
            cave.parts.resize(before);
            return false;
        }
        return true;
    }

    // A hall at the end of a passage; the largest that has enough rock around it.
    int hall(vec3 p, float yaw, float entry, int look, float scale, bool dome) {
        for (float size : {1.0f, 0.8f, 0.62f, 0.48f}) {
            Part s;
            s.type = PT::Hall;
            s.ra = rng.range(75.0f, 150.0f) * scale * size, s.rb = s.ra * rng.range(0.55f, 0.95f);
            s.up = std::clamp(s.rb * rng.range(0.55f, 1.0f), 34.0f, 130.0f), s.down = std::max(rng.range(0.3f, 0.5f) * s.up, 1.7f * entry);
            s.turn = yaw + rng.range(-0.5f, 0.5f), s.look = look, s.seed = rng.next() >> 16;
            const vec2 u = heading(yaw);
            s.a = p + vec3(u.x, 0.0f, u.y) * (0.72f * s.ra);
            s.a.y = p.y + s.down - 1.35f * entry; // the passage comes in near the floor
            if (dome) s.dome = s.shore = true, s.up = std::max(s.up, 62.0f), s.down = std::max(s.down, 2.4f * entry), s.a.y = p.y + s.down - 1.2f * entry, s.level = std::floor(s.a.y + 0.08f * s.up) , s.turn = yaw;
            if (s.a.y + s.up > static_cast<float>(g.seaLevel_ - cave.origin.y) - 25.0f && cave.kind != Kind::Grotto) continue;
            s.b = s.a;
            bounds(s);
            bool ok = fits(s) && covered(s.a, s.up + 6.0f);
            for (int k = 0; k < 10 && ok; ++k) {
                const vec2 q = heading(s.turn + static_cast<float>(k) * 0.2f * PI);
                ok = covered(s.a + vec3(q.x, 0.0f, q.y) * (0.75f * s.ra), 0.68f * s.up + 6.0f) && covered(s.a + vec3(q.x, 0.0f, q.y) * (s.ra + 8.0f), 6.0f);
            }
            if (!ok) continue;
            cave.parts.push_back(s);
            halls.push_back(static_cast<int>(cave.parts.size()) - 1);
            return halls.back();
        }
        return -1;
    }

    // Where the next passage leaves a hall: near its floor; from the deep half, sideways, if it has a shore.
    vec3 wayOut(const Part& s, bool left, float r, float& yaw) {
        const vec2 u = heading(s.turn);
        if (!s.shore) return s.a + vec3(heading(yaw).x * 0.6f * s.rb, -s.down + 1.1f * r, heading(yaw).y * 0.6f * s.rb);
        yaw = s.turn + (left ? 1.75f : -1.75f) + rng.range(-0.25f, 0.25f);
        const vec2 side = vec2(-u.y, u.x) * (left ? 0.45f : -0.45f) * s.rb - u * (0.3f * s.ra);
        return s.a + vec3(side.x, -s.down + 1.1f * r, side.y);
    }

    // Passage, hall, and on from there.
    void gallery(vec3 p, float yaw, float pitch, float r, int look, int rooms, bool mouth) {
        const float shapes[] = {0.95f, 0.95f, 0.6f, 1.9f, 1.25f};
        const float tall = shapes[rng.rangeInt(0, 4)];
        const int next = pickLook(p + vec3(heading(yaw).x, 0.0f, heading(yaw).y) * 200.0f, false, look);
        if (tall > 1.5f) r *= 0.72f;
        if (!passage(p, yaw, pitch, rng.range(110.0f, 260.0f), r, tall, mouth ? look : next, mouth)) return;
        const float entry = cave.parts.back().rb * std::max(1.0f, tall);
        bool dome = rooms > 0 && !mouth && rng.chance(g.seaCaves_.dome);
        int h = hall(p, yaw, entry, next, rng.range(0.7f, 1.25f), dome);
        if (h < 0 && dome) h = hall(p, yaw, entry, next, 1.0f, false);
        if (h < 0 || rooms <= 1) return;
        const Part s = cave.parts[static_cast<size_t>(h)];
        const int ways = rng.chance(0.45f) ? 2 : 1;
        for (int k = 0; k < ways; ++k) {
            float a = yaw + (ways == 2 ? (k ? 0.9f : -0.9f) : 0.0f) + rng.range(-0.5f, 0.5f);
            const float rr = rng.range(13.0f, 24.0f);
            const vec3 from = wayOut(s, k != 0, rr, a);
            gallery(from, a, rng.range(-0.4f, 0.12f), rr, next, rooms - 1, false);
        }
    }

    // Halls of different galleries joined by a slanting passage, so there are ways around.
    void joinHalls() {
        int made = 0;
        for (size_t i = 0; i < halls.size() && made < 3; ++i)
            for (size_t k = i + 2; k < halls.size() && made < 3; ++k) {
                const Part a = cave.parts[static_cast<size_t>(halls[i])], b = cave.parts[static_cast<size_t>(halls[k])];
                const float d = glm::length(a.a - b.a);
                if (d > 900.0f || d < a.ra + b.ra + 60.0f || a.dome || b.dome || !rng.chance(0.5f)) continue;
                const vec3 p0 = a.a - vec3(0.0f, a.down - 18.0f, 0.0f), p1 = b.a - vec3(0.0f, b.down - 18.0f, 0.0f);
                const int n = std::max(3, static_cast<int>(d / 55.0f));
                std::vector<Part> chain;
                vec3 last = p0;
                bool ok = true;
                const u64 bend = rng.next() >> 16;
                for (int q = 1; q <= n && ok; ++q) {
                    const float t = static_cast<float>(q) / static_cast<float>(n), sway = 40.0f * std::sin(PI * t);
                    vec3 e = glm::mix(p0, p1, t) + sway * vec3(valueNoise3(vec3(t * 5.0f, 1, 1), bend), 0.5f * valueNoise3(vec3(t * 5.0f, 2, 2), bend), valueNoise3(vec3(t * 5.0f, 3, 3), bend));
                    Part s;
                    s.a = last, s.b = e, s.ra = s.rb = rng.range(10.0f, 16.0f), s.up = 1.0f, s.look = t < 0.5f ? a.look : b.look, s.seed = rng.next() >> 16;
                    bounds(s);
                    ok = covered(e, 18.0f) && fits(s);
                    chain.push_back(s), last = e;
                }
                if (!ok) continue;
                cave.parts.insert(cave.parts.end(), chain.begin(), chain.end());
                ++made;
            }
    }

    // --- what grows there ---
    float air(vec3 p, const Part** at = nullptr) const {
        thread_local std::vector<const Part*> near;
        near.clear();
        for (const Part& s : cave.parts)
            if (glm::all(glm::greaterThan(p, s.lo)) && glm::all(glm::lessThan(p, s.hi))) near.push_back(&s);
        return g.seaCaveAir(site, p, near.data(), near.size(), at, -1e9f);
    }
    // First rock from an open point, or false.
    bool hit(vec3 p, vec3 dir, float far, vec3& out) const {
        for (float t = 0.0f; t < far;) {
            const float d = air(p + dir * t);
            if (d <= 0.0f) {
                float lo = std::max(t - 6.0f, 0.0f), hi = t;
                for (int k = 0; k < 5; ++k) (air(p + dir * (0.5f * (lo + hi))) > 0.0f ? lo : hi) = 0.5f * (lo + hi);
                out = p + dir * hi;
                return true;
            }
            t += std::clamp(0.7f * d, 1.5f, 6.0f);
        }
        return false;
    }
    bool wet(vec3 p) const {
        for (const Part& s : cave.parts)
            if (inDome(s, p)) return false;
        return cave.origin.y + p.y < static_cast<double>(g.seaLevel_);
    }
    vec3 normalAt(vec3 p) const {
        const vec3 n(air(p + vec3(3, 0, 0)) - air(p - vec3(3, 0, 0)), air(p + vec3(0, 3, 0)) - air(p - vec3(0, 3, 0)), air(p + vec3(0, 0, 3)) - air(p - vec3(0, 0, 3)));
        return glm::dot(n, n) > 1e-6f ? glm::normalize(n) : vec3(0, 1, 0);
    }
    void grow(const CaveFeature& f, vec3 p, vec3 normal, float reach, float wide, u64 seed) {
        SeaCave::Growth o;
        o.pos = p, o.feature = &f, o.seed = seed;
        Rng r(hashCombine(seed, 7));
        o.size = glm::mix(f.size.x, f.size.y, std::pow(r.uniform(), 1.7f));
        if (wide > 0.0f) { // passages stay open
            if (f.type == CaveFeature::Type::Column) return;
            o.size = std::min(o.size, (f.type == CaveFeature::Type::Rubble ? 0.45f : 0.7f) * wide);
        }
        o.normal = f.surface == CaveFeature::WALL ? normal : vec3(0.0f, f.surface == CaveFeature::CEILING ? -1.0f : 1.0f, 0.0f);
        vec3 other;
        const vec3 dir = f.surface == CaveFeature::WALL ? vec3(0, -1, 0) : o.normal;
        o.closed = hit(p + o.normal * 5.0f, dir, 96.0f, other);
        o.room = o.closed ? glm::length(other - p) : 100.0f;
        if (o.room < 5.0f) return;
        o.reach = f.type == CaveFeature::Type::Column ? std::max(reach, o.room + 12.0f) : reach; // see loadCaveFeature
        cave.growth.push_back(o);
    }
    void plant() {
        for (size_t i = 0; i < cave.parts.size(); ++i) {
            const Part s = cave.parts[i];
            if (s.cut) continue;
            const CaveRoom& room = g.seaCaves_.looks[static_cast<size_t>(s.look)].room;
            const float r = 0.5f * (s.ra + s.rb);
            const float area = s.type == PT::Hall ? 4.0f * PI * std::pow((std::pow(s.ra * s.rb, 1.6f) + std::pow(s.ra * s.up, 1.6f) + std::pow(s.rb * s.up, 1.6f)) / 3.0f, 0.625f) * 0.75f
                               : s.type == PT::Tube ? 2.0f * PI * r * (0.5f + 0.5f * s.up) * glm::length(s.b - s.a)
                                                    : 2.0f * PI * (site.hole.radius + s.ra) * 3.0f * s.rb;
            const float density = rng.range(room.density.x, room.density.y);
            for (int grid = 0; grid < 2; ++grid) {
                const int n = std::min(static_cast<int>(area / (grid == 0 ? 170.0f : 1300.0f)), 2600);
                for (int k = 0; k < n; ++k) {
                    const u64 seed = rng.next();
                    vec3 from = s.a;
                    vec3 dir = glm::normalize(vec3(rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f), rng.range(-1.0f, 1.0f)) + vec3(1e-4f));
                    if (s.type == PT::Tube) from = glm::mix(s.a, s.b, rng.uniform());
                    else if (s.type == PT::Hall) {
                        const vec2 u = heading(s.turn);
                        const float t = rng.range(-0.6f, 0.6f) * s.ra;
                        from += vec3(u.x * t, 0.2f * s.up, u.y * t);
                    } else {
                        const float a = rng.range(0.0f, 2.0f * PI);
                        from = vec3(0.0f, s.a.y, 0.0f) + vec3(std::cos(a), 0.0f, std::sin(a)) * site.hole.radius * 0.6f;
                        while (g.seaCaveWall(site, cave.origin.x + from.x, cave.origin.z + from.z) < 0.35f * s.ra && glm::length(from) < 2.0f * site.hole.radius) from += vec3(std::cos(a), 0.0f, std::sin(a)) * 3.0f;
                    }
                    vec3 p;
                    const Part* own = nullptr;
                    if (air(from, &own) <= 2.0f || !own || own->seed != s.seed || !hit(from, dir, 400.0f, p)) continue;
                    air(p, &own);
                    if (!own || own->seed != s.seed) continue;
                    if ((s.mouth || s.type == PT::Notch) && ground(p) - p.y < 12.0f) continue;
                    const vec3 normal = normalAt(p);
                    const int face = normal.y > 0.6f ? 0 : normal.y < -0.6f ? 1 : 2;
                    if (!wet(p + normal * 4.0f) && face == 0) continue; // shores stay bare
                    float roll = hashToFloat(hashCombine(seed, 3)) / density;
                    for (const CaveFeature& f : room.features[grid][face]) {
                        if (roll < f.chance) {
                            grow(f, p, normal, grid == 0 ? 20.0f : 56.0f, s.type == PT::Tube ? std::min(1.0f, s.up) * r : 0.0f, seed);
                            break;
                        }
                        roll -= f.chance;
                    }
                }
            }
        }
    }
    // Lowest floor under a circle in a hall.
    bool standing(vec3 p, float r, vec3& out) const {
        vec3 low(0.0f);
        float y = 1e9f, top = -1e9f;
        for (int k = 0; k < 5; ++k) {
            const vec2 q = k == 4 ? vec2(0.0f) : heading(static_cast<float>(k) * 0.5f * PI) * r;
            vec3 h;
            if (!hit(p + vec3(q.x, 0.0f, q.y), vec3(0, -1, 0), 300.0f, h)) return false;
            y = std::min(y, h.y), top = std::max(top, h.y);
        }
        low = vec3(p.x, y, p.z);
        out = low;
        return top - y < 0.5f * r + 6.0f;
    }
    void furnish() {
        bool shrine = false;
        for (const int i : halls) {
            if (cave.hideout && i == halls.front()) continue; // other people live here
            const Part s = cave.parts[static_cast<size_t>(i)];
            const SeaCaveLook& look = g.seaCaves_.looks[static_cast<size_t>(s.look)];
            const vec2 u = heading(s.turn);
            vec3 at;
            const float bed = s.a.y - s.down;
            if (s.shore && !shrine && s.dome && rng.chance(g.seaCaves_.camp) && standing(s.a + vec3(u.x * 0.66f * s.ra, 0.25f * s.up, u.y * 0.66f * s.ra), 8.0f, at))
                cave.relics.push_back({SeaCave::Relic::Kind::Camp, at, -u, rng.next() >> 16});
            bool taken = false;
            if (!shrine && !s.shore && s.rb > 62.0f && s.up > 50.0f && cave.origin.y + bed < g.seaLevel_ - 150.0f && rng.chance(g.seaCaves_.shrine)) {
                cave.relics.push_back({SeaCave::Relic::Kind::Shrine, vec3(s.a.x, bed, s.a.z), u, rng.next() >> 16});
                shrine = taken = true;
            }
            if (!taken && standing(s.a, 20.0f, at))
                for (const CaveFeature& f : look.room.centre)
                    if (rng.chance(f.chance)) {
                        grow(f, at + vec3(0, 1, 0), vec3(0, 1, 0), 110.0f, 0.0f, rng.next());
                        taken = true;
                        break;
                    }
            for (const SeaCaveLook::Find& f : look.finds) {
                if (!rng.chance(f.chance)) continue;
                const Structure& st = g.structures_.get(f.structure);
                const float r = static_cast<float>(st.radiusMeters) / g.voxelSize_;
                const float a = rng.range(0.0f, 2.0f * PI), out = taken ? 0.6f : rng.range(0.1f, 0.55f);
                const vec3 q = f.onShore ? s.a + vec3(u.x * 0.6f * s.ra, 0.25f * s.up, u.y * 0.6f * s.ra) : s.a + vec3(std::cos(a) * out * s.rb, 0.0f, std::sin(a) * out * s.rb);
                if (f.onShore != s.shore || r > 0.55f * s.rb || !standing(q, std::min(r, 24.0f), at)) continue;
                bool blocks = false; // the way in or out
                for (const Part& t : cave.parts)
                    if (t.type == PT::Tube)
                        for (const vec3& e : {t.a, t.b}) blocks |= glm::length(vec2(e.x - at.x, e.z - at.z)) < r + std::max(t.ra, t.rb) + 4.0f && std::abs(e.y - at.y) < 80.0f && glm::length(vec2(e.x - s.a.x, e.z - s.a.z)) > 8.0f;
                if (blocks) continue;
                const dvec3 w = cave.origin + dvec3(at);
                cave.finds.push_back({f.structure, rng.rangeInt(0, static_cast<int>(st.variants.size()) - 1), rng.rangeInt(0, 3), i64vec3(glm::floor(w)) + i64vec3(0, 1, 0), r + 4.0f});
            }
        }
        // Nothing large in the way of what stands there.
        std::erase_if(cave.growth, [&](const SeaCave::Growth& o) {
            if (cave.hideout && o.pos.y > -60.0f && (o.normal.y > -0.5f || o.pos.y - o.size < SeaHideout::TERRACE + 26.0f)) {
                const SeaHideout& h = *cave.hideout;
                const vec2 q = h.local(o.pos);
                if (h.inside(q.x, q.y, 0.0f, 1.05f) && (q.x > h.edge - 20.0f || (o.normal.y > 0.5f && q.x > h.edge - h.pierLength - 20.0f && std::abs(q.y - h.pier) < 45.0f))) return true;
            }
            for (const auto& r : cave.relics)
                if (o.normal.y > 0.5f && glm::length(vec2(o.pos.x - r.at.x, o.pos.z - r.at.z)) < (r.kind == SeaCave::Relic::Kind::Shrine ? 60.0f : 22.0f) && o.pos.y < r.at.y + 14.0f) return true;
            for (const auto& f : cave.finds)
                if (o.normal.y > 0.5f && glm::length(dvec2(cave.origin.x + o.pos.x - static_cast<double>(f.anchor.x), cave.origin.z + o.pos.z - static_cast<double>(f.anchor.z))) < f.radius) return true;
            return false;
        });
    }

    void finish() {
        for (Part& s : cave.parts)
            if (s.type == PT::Notch) {
                const float r = 1.5f * site.hole.radius + 1.4f * s.ra + MARGIN;
                s.lo = vec3(-r, s.a.y - s.rb - MARGIN, -r), s.hi = vec3(r, s.a.y + s.rb + MARGIN, r);
            }
        plant();
        furnish();
        vec3 lo(1e9f), hi(-1e9f);
        for (const Part& s : cave.parts) lo = glm::min(lo, s.lo), hi = glm::max(hi, s.hi);
        if (cave.kind == Kind::Hole) { // the shaft itself, for its shell
            const float r = 1.5f * site.hole.radius + SHELL;
            lo = glm::min(lo, vec3(-r, -site.hole.floorDepth - SHELL, -r)), hi = glm::max(hi, vec3(r, 0.0f, r));
        }
        cave.lo = cave.origin + dvec3(lo), cave.hi = cave.origin + dvec3(hi);
        cave.spots.push_back({"mouth", cave.mouth - cave.inward * 90.0f, cave.inward});
        for (const int i : halls) {
            const Part& s = cave.parts[static_cast<size_t>(i)];
            const vec2 u = heading(s.turn);
            const vec3 eye = s.a - vec3(u.x, 0.0f, u.y) * (0.62f * s.ra) + vec3(0.0f, s.shore ? 0.1f * s.up : 0.0f, 0.0f);
            cave.spots.push_back({std::string(s.dome ? "dome " : s.shore ? "shore " : "hall ") + g.seaCaves_.looks[static_cast<size_t>(s.look)].room.name, eye, vec3(u.x, -0.1f, u.y)});
        }
        if (cave.hideout) {
            const SeaHideout& h = *cave.hideout;
            const vec3 in(h.u.x, 0, h.u.y), side(-h.u.y, 0, h.u.x), out(h.exitU.x, 0, h.exitU.y);
            cave.spots.push_back({"hideout_boat", h.place(h.edge - h.pierLength - 25.0f, h.pier + 14.0f, 24.0f), in - 0.12f * vec3(0, 1, 0) - 0.15f * side});
            cave.spots.push_back({"hideout_shore", h.place(h.edge - 26.0f, h.pier, 30.0f), in - vec3(0, 0.25f, 0)});
            cave.spots.push_back({"hideout_jetty", h.place(0.72f * h.ra, 0.0f, 32.0f), -in - vec3(0, 0.25f, 0)});
            vec3 climb(0.0f);
            for (const Part& s : cave.parts)
                if (s.cut && climb == vec3(0.0f)) climb = glm::normalize(s.b - s.a);
            for (const auto& p : h.props)
                if (p.type == SeaHideout::Prop::Type::Curtain) cave.spots.push_back({"hideout_curtain", p.at + vec3(0, 17, 0) - 26.0f * climb, climb});
            const Part& last = *(cave.parts.end() - 2);
            cave.spots.push_back({"hideout_ladder", last.b - 45.0f * glm::normalize(last.b - last.a) + vec3(0, 7, 0), last.b - last.a});
            cave.spots.push_back({"hideout_exit", h.exit + 85.0f * out + 30.0f * vec3(-out.z, 0, out.x) + vec3(0, 26, 0), -out - 0.35f * vec3(-out.z, 0, out.x) - vec3(0, 0.12f, 0)});
            cave.spots.push_back({"hideout_hollow", h.exit + 40.0f * out + vec3(0, 17, 0), -out - vec3(0, 0.15f, 0)});
        }
        for (const auto& r : cave.relics) cave.spots.push_back({r.kind == SeaCave::Relic::Kind::Shrine ? "shrine" : "camp", r.at - vec3(r.u.x, 0, r.u.y) * (r.kind == SeaCave::Relic::Kind::Shrine ? 62.0f : -40.0f) + vec3(0, 20, 0), (r.kind == SeaCave::Relic::Kind::Shrine ? 1.0f : -1.0f) * vec3(r.u.x, -0.15f, r.u.y)});
    }

    // --- kinds ---
    bool hole() {
        const BlueHole& h = site.hole;
        cave.kind = Kind::Hole;
        cave.origin = dvec3(h.center.x, g.seaLevel_, h.center.z);
        const float rim = -h.rimDepth, floor = -h.floorDepth, D = rim - floor;
        const int notches = D > 700.0f ? 3 : 2;
        int look = -1;
        for (int k = 0; k < notches; ++k) {
            Part s;
            s.type = PT::Notch;
            s.rb = rng.range(24.0f, 46.0f) * std::min(1.0f, D / 500.0f), s.ra = rng.range(38.0f, 95.0f) * std::min(1.0f, h.radius / 400.0f + 0.3f);
            s.a.y = rim - 95.0f - s.rb - (D - 200.0f) * (static_cast<float>(k) + rng.range(0.0f, 0.4f)) / static_cast<float>(notches) * 0.8f;
            if (s.a.y - s.rb < floor + 60.0f) continue;
            s.b = s.a, s.seed = rng.next() >> 16;
            look = pickLook(s.a, true, look), s.look = look;
            bool ok = true;
            for (int q = 0; q < 16 && ok; ++q) {
                const vec2 u = heading(static_cast<float>(q) * PI / 8.0f) * (1.2f * h.radius + s.ra);
                ok = covered(vec3(u.x, s.a.y, u.y), s.rb);
            }
            if (ok) cave.parts.push_back(s);
        }
        const int ways = std::clamp(static_cast<int>(D / 260.0f) + 1, 2, 5);
        const float turn = rng.range(0.0f, 2.0f * PI);
        for (int k = 0; k < ways; ++k) {
            const float y = rim - 110.0f - (D - 260.0f) * (static_cast<float>(k) + rng.range(0.1f, 0.7f)) / static_cast<float>(ways);
            const float yaw = turn + 2.4f * static_cast<float>(k) + rng.range(-0.3f, 0.3f);
            const vec2 u = heading(yaw);
            float t = 0.0f;
            while (t < 2.0f * h.radius && ground(vec3(u.x * t, 0, u.y * t)) < y) t += 6.0f;
            if (t >= 2.0f * h.radius) continue;
            const float r = rng.range(20.0f, 32.0f);
            const vec3 p(u.x * (t - 8.0f), y, u.y * (t - 8.0f));
            const size_t before = cave.parts.size();
            gallery(p, yaw, rng.range(-0.25f, 0.1f), r, pickLook(p, true, -1), k == ways - 1 ? 4 : 3, true);
            if (cave.parts.size() > before && cave.spots.empty()) {
                cave.mouth = p, cave.inward = vec3(u.x, 0, u.y);
                cave.spots.push_back({"gate", p - cave.inward * 60.0f, cave.inward});
            }
        }
        joinHalls();
        return !halls.empty();
    }
    // From the sea into the rock at `p` (mouth on the axis) towards `yaw`.
    bool grotto(dvec3 at, float yaw) {
        cave.kind = Kind::Grotto;
        cave.origin = dvec3(at.x, g.seaLevel_, at.z);
        const vec2 u = heading(yaw);
        cave.inward = vec3(u.x, 0, u.y);
        const int look = pickLook(vec3(u.x * 60.0f, -20.0f, u.y * 60.0f), true, -1);
        vec3 p(0.0f, -10.0f, 0.0f);
        const float bed = ground(p - cave.inward * 40.0f);
        p.y = std::clamp(0.5f * (bed + 26.0f), -34.0f, -4.0f);
        cave.mouth = p;
        float r = rng.range(26.0f, 40.0f), y = yaw;
        const float tall = rng.range(1.15f, 1.5f);
        p -= cave.inward * 45.0f;
        // The gate: straight in until there is rock above, then the hall.
        float t = 45.0f;
        while (t < 340.0f && !covered(cave.mouth + cave.inward * (t - 45.0f), r * tall)) t += 10.0f;
        if (t >= 260.0f) return false;
        Part s;
        s.a = p, s.b = p + cave.inward * (t + 45.0f), s.ra = r, s.rb = r * 0.92f, s.up = tall, s.look = look, s.mouth = true, s.seed = rng.next() >> 16;
        bounds(s);
        cave.parts.push_back(s);
        p = s.b;
        Part h;
        for (float size : {1.0f, 0.82f, 0.66f, 0.52f}) {
            h = Part{};
            h.type = PT::Hall, h.ra = rng.range(130.0f, 200.0f) * size, h.rb = h.ra * rng.range(0.6f, 0.85f);
            h.up = std::clamp(rng.range(0.6f, 0.95f) * h.rb, 45.0f, 120.0f), h.down = std::max(-p.y + 0.72f * r * tall, 45.0f);
            h.a = h.b = vec3(p.x, 0.0f, p.z) + cave.inward * (0.75f * h.ra), h.turn = yaw, h.shore = true, h.level = 0.0f, h.look = look, h.seed = rng.next() >> 16;
            bounds(h);
            bool ok = covered(h.a, h.up + 6.0f);
            for (int k = 0; k < 10 && ok; ++k) {
                const vec2 q = heading(yaw + static_cast<float>(k) * 0.2f * PI);
                const bool back = std::abs(k - 5) <= 1; // towards the gate
                ok = back || covered(h.a + vec3(q.x, 0, q.y) * (0.75f * h.ra), 0.68f * h.up + 6.0f);
            }
            if (ok) {
                cave.parts.push_back(h);
                halls.push_back(static_cast<int>(cave.parts.size()) - 1);
                break;
            }
        }
        if (halls.empty()) return false;
        // Sumps out of its deep part.
        for (int k = 0; k < 2; ++k) {
            float a = yaw;
            const float rr = rng.range(14.0f, 20.0f);
            const vec3 from = wayOut(h, k != 0, rr, a);
            gallery(from, a, rng.range(-0.55f, -0.3f), rr, look, k ? 2 : 3, false);
        }
        joinHalls();
        const HideoutSettings& hs = g.seaCaves_.hideout;
        // A boat has to fit through the gate.
        if (cave.parts.front().a.y + 0.85f * r * tall > 14.0f && temperature > hs.temperature.x && temperature < hs.temperature.y && rng.chance(hs.chance)) hideout(h);
        return true;
    }
    // Smugglers on the shore of the first hall: from its end a passage climbs inland, a ladder leads out between boulders.
    bool hideout(const Part& h) {
        constexpr float R = 12.0f, TALL = 1.15f, FLOOR = 0.7f * R * TALL; // of the passage
        SeaHideout o;
        o.centre = vec3(h.a.x, 0.0f, h.a.z), o.u = heading(h.turn), o.ra = h.ra, o.rb = h.rb, o.up = h.up, o.edge = 0.5f * h.ra;
        if (h.ra < 75.0f || h.rb < 50.0f) return false;
        const vec3 start = o.place(0.8f * h.ra, 0.0f, SeaHideout::TERRACE + FLOOR);
        float best = 1e9f, shaft = 0.0f, turn = 0.0f;
        vec3 end(0.0f);
        vec2 out(1.0f, 0.0f);
        for (int k = 0; k < 260; ++k) {
            const float t = rng.range(-1.2f, 1.2f), D = rng.range(180.0f, 1500.0f);
            const vec2 d = heading(h.turn + t);
            const vec3 p = start + vec3(d.x, 0.0f, d.y) * D;
            if (glm::length(vec2(p.x, p.z)) > static_cast<float>(REACH) - 120.0f) continue;
            const float top = std::round(ground(p)), need = std::max(top - start.y - 0.55f * D, 52.0f), deep = std::max(need, rng.range(52.0f, 80.0f));
            const vec3 foot(p.x, std::max(top - deep, start.y), p.z);
            if (deep > 150.0f || top - foot.y < 48.0f || top > static_cast<float>(TOP) - 60.0f) continue;
            const float cost = D + 4.0f * (top - foot.y) + (top < 60.0f ? 200.0f : 0.0f);
            if (cost >= best) continue;
            // Even ground around the way out, and rock above all of the passage.
            const double wx = cave.origin.x + p.x, wz = cave.origin.z + p.z;
            const Composed at = g.compose(g.sampleRaw(wx, wz), wx, wz, false);
            if (at.waterKind != 0 || at.waterDist < 60.0f) continue;
            vec2 fall(0.0f);
            bool ok = true;
            for (int q = 0; q < 8 && ok; ++q) {
                const vec2 w = heading(static_cast<float>(q) * 0.25f * PI);
                const float dy = ground(p + vec3(w.x, 0, w.y) * 34.0f) - top;
                fall -= w * dy, ok = std::abs(dy) < 23.0f;
            }
            for (float s = 0.0f; s < D && ok; s += 25.0f) {
                const vec3 m = glm::mix(start, foot, s / D);
                ok = ground(m) - m.y > 34.0f;
            }
            if (!ok) continue;
            best = cost, end = foot, shaft = top - foot.y, turn = t, out = glm::length(fall) > 1.0f ? glm::normalize(fall) : heading(h.turn + t);
        }
        if (best > 1e8f) return false;
        o.exit = vec3(end.x, end.y + shaft, end.z), o.exitU = out;
        if (!g.pointsOfInterest(cave.origin + dvec3(o.exit), 450.0).empty()) return false; // somebody lives there
        // The passage, a little winding.
        const float D = glm::length(vec2(end.x - start.x, end.z - start.z));
        const vec2 d = heading(h.turn + turn);
        const int n = std::max(3, static_cast<int>(D / 70.0f));
        const float sway = std::min(0.07f * D, 40.0f) * (rng.chance(0.5f) ? 1.0f : -1.0f);
        std::vector<Part> chain;
        std::vector<std::pair<vec3, vec2>> frames;
        vec3 last = start;
        for (int q = 1; q <= n; ++q) {
            const float t = static_cast<float>(q) / static_cast<float>(n), s = sway * std::sin(2.0f * PI * t) * std::min(1.0f, 4.0f * (1.0f - t));
            Part e;
            e.a = last, e.b = q == n ? end : glm::mix(start, end, t) + vec3(-d.y, 0.0f, d.x) * s;
            e.ra = e.rb = R, e.up = TALL, e.look = h.look, e.cut = true, e.seed = rng.next() >> 16;
            bounds(e);
            if (!fits(e) || !covered(e.b, -10.0f)) return false;
            const vec2 along = glm::normalize(vec2(e.b.x - e.a.x, e.b.z - e.a.z));
            if (q > 1) frames.push_back({glm::mix(e.a, e.b, 0.3f), along});
            if (q > 1 && q < n) frames.push_back({glm::mix(e.a, e.b, 0.8f), along});
            chain.push_back(e), last = e.b;
        }
        // The ladder hangs on the side of the way out: the passage must not come in there.
        const vec2 back = glm::normalize(vec2(chain.back().a.x - end.x, chain.back().a.z - end.z));
        if (glm::dot(o.exitU, back) > 0.2f) o.exitU = vec2(-back.y, back.x) * (o.exitU.y * back.x - o.exitU.x * back.y < 0.0f ? -1.0f : 1.0f);
        Part up; // the shaft; its foot is the end of the passage
        up.a = end, up.b = o.exit, up.ra = up.rb = 9.0f, up.up = 1.0f, up.look = h.look, up.cut = true, up.seed = rng.next() >> 16;
        bounds(up);
        up.lo -= vec3(24.0f, 0.0f, 24.0f), up.hi += vec3(24.0f, 16.0f, 24.0f); // with the boulders
        chain.push_back(up);
        cave.parts.insert(cave.parts.end(), chain.begin(), chain.end());

        o.seed = rng.next() >> 16;
        if (g.rockMap_) o.rock = g.rockTypeAt(cave.origin.x + o.exit.x, cave.origin.z + o.exit.z);
        o.furnish(rng, std::tan(turn));
        const auto add = [&](SeaHideout::Prop::Type type, vec3 at, vec2 u, vec3 size, float reach) { o.props.push_back({type, at, u, size, rng.next() >> 16, reach}); };
        using P = SeaHideout::Prop::Type;
        for (size_t k = 0; k < frames.size(); ++k) add(P::Frame, frames[k].first - vec3(0, FLOOR, 0), frames[k].second, vec3(k % 3 == 1 ? 1.0f : 0.0f, 0, 0), 26.0f);
        // Where the passage leaves the hall.
        for (float s = 0.0f; s < 0.6f * h.ra; s += 2.0f) {
            const vec3 q = start + vec3(d.x, 0.0f, d.y) * s;
            const vec2 l = o.local(q);
            if (o.inside(l.x, l.y, q.y, 1.0f)) continue;
            const Part& first = chain.front();
            const float along = glm::length(vec2(q.x - first.a.x, q.z - first.a.z)) / std::max(glm::length(vec2(first.b.x - first.a.x, first.b.z - first.a.z)), 1.0f);
            const vec3 on = glm::mix(first.a, first.b, std::min(along, 1.0f));
            add(P::Curtain, on - vec3(0, FLOOR, 0), glm::normalize(vec2(first.b.x - first.a.x, first.b.z - first.a.z)), vec3(0), 30.0f);
            break;
        }
        add(P::Boulders, o.exit, o.exitU, vec3(0), 56.0f);
        add(P::Ladder, end - vec3(0, FLOOR, 0), o.exitU, vec3(shaft + FLOOR, 0, 0), shaft + FLOOR + 2.0f);
        cave.hideout = std::move(o);
        return true;
    }
    bool cliff(dvec3 at, float yaw) {
        cave.kind = Kind::Cliff;
        cave.origin = dvec3(at.x, g.seaLevel_, at.z);
        const vec2 u = heading(yaw);
        cave.inward = vec3(u.x, 0, u.y);
        cave.mouth = vec3(0.0f, static_cast<float>(at.y - g.seaLevel_), 0.0f);
        const float r = rng.range(22.0f, 32.0f);
        const int look = pickLook(cave.mouth, true, -1);
        // On a slope the way in dives until there is rock above.
        for (const float dive : {0.0f, -0.3f, -0.6f, -0.9f}) {
            vec3 p = cave.mouth - cave.inward * 30.0f;
            const vec3 d(u.x * std::cos(dive), std::sin(dive), u.y * std::cos(dive));
            float t = 60.0f;
            while (t < 240.0f && !covered(p + d * t, r)) t += 10.0f;
            if (t >= 240.0f) continue;
            Part s;
            s.a = p, s.b = p + d * (t + 10.0f), s.ra = r, s.rb = 0.9f * r, s.up = 0.95f, s.look = look, s.mouth = true, s.seed = rng.next() >> 16;
            bounds(s);
            cave.parts.push_back(s);
            gallery(s.b, yaw, rng.range(-0.3f, 0.0f), 0.85f * r, look, 4, false);
            if (halls.empty()) {
                cave.parts.clear();
                continue;
            }
            joinHalls();
            return true;
        }
        return false;
    }
    bool pit(dvec3 at) {
        cave.kind = Kind::Pit;
        cave.origin = dvec3(at.x, g.seaLevel_, at.z);
        const float bed = static_cast<float>(at.y - g.seaLevel_);
        cave.mouth = vec3(0, bed, 0), cave.inward = vec3(0, -1, 0);
        const float r = rng.range(28.0f, 48.0f), deep = rng.range(130.0f, 230.0f);
        const int look = pickLook(cave.mouth, true, -1);
        Part s;
        s.a = vec3(0, bed + 10.0f, 0), s.b = vec3(rng.range(-20.0f, 20.0f), bed - deep, rng.range(-20.0f, 20.0f));
        s.ra = r, s.rb = 0.8f * r, s.up = 1.0f, s.look = look, s.mouth = true, s.seed = rng.next() >> 16;
        bounds(s);
        cave.parts.push_back(s);
        Part h; // the hall whose roof fell in
        h.type = PT::Hall, h.ra = rng.range(110.0f, 170.0f), h.rb = h.ra * rng.range(0.7f, 0.95f), h.up = 58.0f, h.down = 34.0f, h.a = h.b = s.b, h.turn = rng.range(0.0f, 2.0f * PI);
        h.look = pickLook(h.a, false, look), h.seed = rng.next() >> 16;
        bounds(h);
        if (!covered(h.a, h.up + 6.0f)) return false;
        cave.parts.push_back(h);
        halls.push_back(1);
        const int ways = rng.rangeInt(2, 3);
        const float turn = rng.range(0.0f, 2.0f * PI);
        for (int k = 0; k < ways; ++k) {
            const float a = turn + 2.0f * PI * static_cast<float>(k) / static_cast<float>(ways), rr = rng.range(16.0f, 24.0f);
            const vec2 u = heading(a);
            gallery(h.a + vec3(u.x * 0.6f * h.rb, -h.down + 1.1f * rr, u.y * 0.6f * h.rb), a, k == 0 ? -0.75f : rng.range(-0.4f, 0.0f), rr, h.look, k == 0 ? 4 : 3, false);
        }
        joinHalls();
        return true;
    }
};

// All caves of a cell. The ground is asked for here, which can take a moment the first time.
void WorldGenerator::buildSeaCaves(i64 cx, i64 cz, std::vector<std::unique_ptr<SeaCaveSite>>& out) const {
    const SeaCaveSettings& c = seaCaves_;
    const double size = static_cast<double>(c.cell), x0 = static_cast<double>(cx) * size, z0 = static_cast<double>(cz) * size;
    const dvec2 mid(x0 + 0.5 * size, z0 + 0.5 * size);
    if (planet_) {
        const dvec2 p = planetPosition(mid.x, mid.y);
        if (planet_->coastDistanceKm(p.x, p.y) < -9.0f) return; // far inland; bays are moved by a few km (D-G38)
    }
    if (!chasms_.sites().empty() && chasms_.rimDistance(mid.x, mid.y) < 25000.0f) return;
    std::vector<BlueHole> holes;
    blueHolesNear(mid, 0.71 * size + 9000.0, holes);
    auto make = [&](u64 seed) {
        auto s = std::make_unique<SeaCaveSite>();
        s->cave.seed = seed;
        return s;
    };
    for (const BlueHole& h : holes) {
        if (h.center.x < x0 || h.center.x >= x0 + size || h.center.z < z0 || h.center.z >= z0 + size) continue;
        auto s = make(hashCombine(h.id, 0x5EAC));
        s->hole = h;
        SeaCaveBuilder b(*this, *s);
        b.temperature = seaTemperature(h.center.x, h.center.z);
        if (b.hole()) b.finish(), out.push_back(std::move(s));
    }
    Rng rng(hash3(cx, 0x5EAC, cz, static_cast<u64>(seed_)));
    const double inset = REACH + 100.0;
    auto height = [&](dvec2 p) { return compose(sampleRaw(p.x, p.y), p.x, p.y, false); };
    auto free = [&](dvec2 p) {
        if (p.x < x0 + inset || p.x > x0 + size - inset || p.y < z0 + inset || p.y > z0 + size - inset) return false;
        for (const BlueHole& h : holes)
            if (glm::length(p - dvec2(h.center.x, h.center.z)) < 2.0 * REACH + 200.0) return false;
        return true;
    };
    const float rollCoast = rng.uniform(), rollCliff = rng.uniform(), rollPit = rng.uniform();
    // Rays over the cell: the steepest rise from the sea onto the land, and the steepest one below the surface.
    struct Best {
        float rise = 0.0f;
        dvec2 p{0.0}, dir{0.0};
        float low = 0.0f;
    } coast, slope;
    float deepest = 0.0f, highest = -1e9f;
    dvec2 deepAt = mid;
    constexpr double STEP = 80.0;
    for (int ray = 0; ray < 10; ++ray) {
        const bool alongX = ray % 2 == 0;
        const double lane = inset + (size - 2.0 * inset) * (static_cast<double>(ray / 2) + rng.uniform()) / 5.0;
        float before[3] = {};
        int n = 0;
        for (double t = inset; t <= size - inset; t += STEP, ++n) {
            const dvec2 p = alongX ? dvec2(x0 + t, z0 + lane) : dvec2(x0 + lane, z0 + t);
            const Composed k = height(p);
            const float h = k.rawHeight - seaLevel_;
            if (h < deepest && free(p)) deepest = h, deepAt = p;
            highest = std::max(highest, h);
            if (n > 0) {
                const float o = before[(n - 1) % 3], rise = std::abs(h - o), low = std::min(h, o), high = std::max(h, o);
                const dvec2 a = alongX ? dvec2(1, 0) : dvec2(0, 1), dir = h > o ? a : -a, foot = h > o ? p - a * STEP : p;
                if (low < -22.0f && high > c.coastRise && rise > coast.rise && k.waterKind == 0 && free(foot)) coast = {rise, foot, dir, low};
                if (high < -60.0f && rise > c.bedRise && rise > slope.rise && free(foot)) slope = {rise, foot, dir, low};
            }
            before[n % 3] = h;
        }
        if (ray == 3 && deepest > -20.0f) return; // no sea here
        if (ray == 3 && highest < -60.0f && deepest < -1500.0f && slope.rise == 0.0f) break; // plain sea bed
    }
    auto add = [&](std::unique_ptr<SeaCaveSite> s, SeaCaveBuilder& b, bool ok) {
        if (ok) b.finish(), out.push_back(std::move(s));
        return ok;
    };
    // Turn towards the rise and go to its foot, then build. One cave of this sort per cell.
    auto climb = [&](const Best& b, bool shore) {
        dvec2 n(0.0);
        for (int k = 0; k < 12; ++k) {
            const dvec2 u(std::cos(k * PI / 6.0), std::sin(k * PI / 6.0));
            n += u * static_cast<double>(height(b.p + u * 90.0).rawHeight);
        }
        const dvec2 dir = glm::length(n) > 1.0 ? glm::normalize(n) : b.dir;
        const float level = shore ? seaLevel_ - 5.0f : seaLevel_ + b.low + 0.45f * b.rise;
        dvec2 p = b.p;
        for (int k = 0; k < 60 && height(p).rawHeight < level; ++k) p += dir * 5.0;
        for (int k = 0; k < 60 && height(p).rawHeight >= level; ++k) p -= dir * 3.0;
        auto s = make(rng.next());
        SeaCaveBuilder w(*this, *s);
        w.temperature = seaTemperature(p.x, p.y);
        const float yaw = static_cast<float>(std::atan2(dir.y, dir.x));
        const bool ok = shore ? w.grotto(dvec3(p.x, level, p.y), yaw) : w.cliff(dvec3(p.x, level, p.y), yaw);
        return add(std::move(s), w, ok);
    };
    if (coast.rise > 0.0f && rollCoast < c.grotto && climb(coast, true)) return;
    if (slope.rise > 0.0f && rollCliff < c.cliff && climb(slope, false)) return;
    if (deepest < -350.0f && rollPit < c.pit) {
        // Anywhere in the open bed; the deepest point alone would line the pits up along the cells.
        for (int k = 0; k < 6; ++k) {
            const dvec2 p(x0 + inset + (size - 2.0 * inset) * rng.uniform(), z0 + inset + (size - 2.0 * inset) * rng.uniform());
            const Composed at = height(p);
            if (at.waterKind != 0 || at.rawHeight - seaLevel_ > -350.0f || !free(p)) continue;
            deepAt = p, deepest = at.rawHeight - seaLevel_;
            break;
        }
        auto s = make(rng.next());
        SeaCaveBuilder w(*this, *s);
        w.temperature = seaTemperature(deepAt.x, deepAt.y);
        const bool ok = w.pit(dvec3(deepAt.x, seaLevel_ + deepest, deepAt.y));
        add(std::move(s), w, ok);
    }
}

void WorldGenerator::seaCavesNear(dvec3 lo, dvec3 hi, std::vector<const SeaCaveSite*>& out) const {
    out.clear();
    if (seaCaves_.cell <= 0 || !planet_) return;
    const double size = static_cast<double>(seaCaves_.cell);
    const double r = REACH + 200.0;
    if (hi.x - lo.x > 12.0 * size) return; // maps of whole regions
    for (i64 cz = static_cast<i64>(std::floor((lo.z - r) / size)); cz <= static_cast<i64>(std::floor((hi.z + r) / size)); ++cz)
        for (i64 cx = static_cast<i64>(std::floor((lo.x - r) / size)); cx <= static_cast<i64>(std::floor((hi.x + r) / size)); ++cx) {
            SeaCaveCell* cell = nullptr;
            {
                std::lock_guard lock(mineMutex_);
                auto& e = seaCaveCells_[hash3(cx, 0x5EAC, cz, 0x5EACull)];
                if (!e) e = std::make_unique<SeaCaveCell>();
                cell = e.get();
            }
            std::call_once(cell->once, [&] { buildSeaCaves(cx, cz, cell->sites); });
            for (const auto& s : cell->sites)
                if (glm::all(glm::lessThanEqual(s->cave.lo, hi)) && glm::all(glm::greaterThanEqual(s->cave.hi, lo))) out.push_back(s.get());
        }
}

void WorldGenerator::seaCavesNear(dvec3 center, double radius, std::vector<SeaCaveInfo>& out) const {
    std::vector<const SeaCaveSite*> found;
    seaCavesNear(center - dvec3(radius, 1e6, radius), center + dvec3(radius, 1e6, radius), found);
    out.clear();
    for (const SeaCaveSite* s : found) {
        const SeaCave& c = s->cave;
        const vec3 before = c.kind == Kind::Pit ? c.mouth + vec3(0.0f, 60.0f, 0.0f) : c.mouth - c.inward * 80.0f;
        SeaCaveInfo i{c.origin + dvec3(before), {}, seaCaves_.labels[static_cast<size_t>(c.kind)], &c};
        if (c.hideout) i.hideout = c.origin + dvec3(c.hideout->place(c.hideout->edge + 6.0f, c.hideout->pier, SeaHideout::TERRACE + 1.0f));
        out.push_back(std::move(i));
    }
}

std::vector<std::pair<std::string, std::string>> WorldGenerator::seaCaveKinds() const {
    if (seaCaves_.cell <= 0 || !planet_) return {};
    return {{"sea_cave_hole", seaCaves_.labels[0]}, {"sea_cave_grotto", seaCaves_.labels[1]}, {"sea_cave_cliff", seaCaves_.labels[2]}, {"sea_cave_pit", seaCaves_.labels[3]}, {"smuggler_cave", seaCaves_.hideout.label}};
}

std::string WorldGenerator::seaCaveLabelAt(dvec3 p) const {
    std::vector<const SeaCaveSite*> near;
    seaCavesNear(p, p, near);
    for (const SeaCaveSite* s : near) {
        std::vector<const Part*> parts;
        for (const Part& e : s->cave.parts) parts.push_back(&e);
        const Part* at = nullptr;
        if (seaCaveAir(*s, vec3(p - s->cave.origin), parts.data(), parts.size(), &at, -1e9f) <= 0.0f || !at) continue;
        if (const double x = p.x, z = p.z; p.y >= compose(sampleRaw(x, z), x, z, false).rawHeight) continue;
        if (s->cave.hideout) {
            const vec3 q(p - s->cave.origin);
            const vec2 l = s->cave.hideout->local(q);
            if (at->cut || (q.y >= 0.0f && s->cave.hideout->inside(l.x, l.y, 0.0f, 1.1f))) return seaCaves_.hideout.label;
        }
        return seaCaves_.looks[static_cast<size_t>(at->look)].room.label + " (" + seaCaves_.labels[static_cast<size_t>(s->cave.kind)] + (inDome(*at, vec3(p - s->cave.origin)) ? ", Luftglocke)" : ")");
    }
    return {};
}

void WorldGenerator::sampleSeaCaves(int count, const double* x, const double* y, const double* z, CaveSample* out) const {
    if (seaCaves_.cell <= 0 || count == 0) return;
    dvec3 lo(x[0], y[0], z[0]), hi = lo;
    for (int i = 1; i < count; ++i) lo = glm::min(lo, dvec3(x[i], y[i], z[i])), hi = glm::max(hi, dvec3(x[i], y[i], z[i]));
    if (lo.y > seaLevel_ + TOP) return;
    std::vector<const SeaCaveSite*> near;
    seaCavesNear(lo, hi, near);
    for (const SeaCaveSite* s : near) {
        std::vector<const Part*> parts;
        for (const Part& e : s->cave.parts) parts.push_back(&e);
        for (int i = 0; i < count; ++i) {
            const dvec3 w(x[i], y[i], z[i]);
            if (out[i].state == CaveSample::OPEN_AIR || out[i].state == CaveSample::OPEN_WATER || glm::any(glm::lessThan(w, s->cave.lo)) || glm::any(glm::greaterThan(w, s->cave.hi))) continue;
            const vec3 p(w - s->cave.origin);
            const Part* at = nullptr;
            const float d = seaCaveAir(*s, p, parts.data(), parts.size(), &at, -1e9f);
            if (d > 0.0f) out[i].state = w.y >= seaLevel_ || inDome(*at, p) ? CaveSample::AIR : CaveSample::LIQUID;
            else if (d > -MANTLE) out[i].state = CaveSample::ROCK;
        }
    }
}

// ------------------------------------------------------------------------------------------
// Drawing
// ------------------------------------------------------------------------------------------

namespace {
constexpr MaterialId KEEP = 0xFFFF;

// A drowned shrine: a stepped round floor, a ring of columns, some of them broken, and in the middle a shell with a pearl.
MaterialId shrineAt(vec3 q, u64 seed, const SeaCaveSettings& m) {
    const float r = std::hypot(q.x, q.z), a = std::atan2(q.z, q.x);
    if (r > 56.0f || q.y > 62.0f || q.y < -8.0f) return KEEP;
    const auto stone = [&](vec3 p) { return valueNoise3(p * 0.21f, seed) > 0.25f ? m.blockDark : m.block; };
    const float top = r < 24.0f ? 9.0f : r < 40.0f ? 6.0f : r < 47.0f ? 4.0f : r < 54.0f ? 2.0f : -8.0f;
    if (q.y < top) {
        if (r > 27.0f && r < 30.0f && q.y >= top - 1.0f && std::sin(a * 24.0f) > -0.3f) return m.rune;
        return hashToFloat(hash3(static_cast<i64>(std::floor(q.x / 7.0f)), 0, static_cast<i64>(std::floor(q.z / 7.0f)), seed)) < 0.07f && r > 40.0f ? KEEP : stone(q);
    }
    const float sector = 2.0f * PI / 9.0f;
    const int i = static_cast<int>(std::floor(a / sector + 0.5f));
    const vec2 c = heading(static_cast<float>(i) * sector) * 35.0f;
    const u64 h = hashCombine(seed, static_cast<u64>((i + 9) % 9));
    const float tall = hashToFloat(h) < 0.45f ? 10.0f + 26.0f * hashToFloat(hashCombine(h, 1)) : 44.0f;
    const vec2 o(q.x - c.x, q.z - c.y);
    const float d = glm::length(o), y = q.y - 6.0f;
    if (y >= 0.0f && y < tall) {
        const float flute = 3.8f + 0.45f * std::cos(8.0f * std::atan2(o.y, o.x));
        if (d < flute || (y < 3.0f && std::max(std::abs(o.x), std::abs(o.y)) < 5.5f) || (tall > 40.0f && y > 40.0f && std::max(std::abs(o.x), std::abs(o.y)) < 5.5f))
            if (tall > 40.0f || y < tall - 3.0f * (0.5f + valueNoise3(vec3(q.x, 0, q.z) * 0.4f, h))) return stone(q);
    }
    if (tall > 40.0f) { // the ring on top, where its neighbour stands as well
        const u64 other = hashCombine(seed, static_cast<u64>((i + 9 + (a > static_cast<float>(i) * sector ? 1 : -1)) % 9));
        if (y >= 44.0f && y < 49.0f && std::abs(r - 35.0f) < 4.5f && (hashToFloat(other) >= 0.45f || std::abs(a - static_cast<float>(i) * sector) < 0.17f)) return y > 47.0f && std::abs(r - 35.0f) > 3.4f ? m.bronze : stone(q);
    }
    // The shell stands open on a foot.
    const vec3 p = q - vec3(0.0f, 9.0f, 0.0f);
    if (p.y < 8.0f && r < 5.0f - 0.25f * p.y) return stone(q);
    if (glm::length(p - vec3(0.0f, 14.0f, 0.0f)) < 4.6f) return m.pearl;
    const float ribs = 0.8f * std::cos(14.0f * a), bowl = glm::length(vec3(p.x, (p.y - 19.0f) * 1.25f, p.z));
    if (p.y < 14.0f && bowl < 15.0f + ribs && bowl > 12.2f + ribs) return m.shell;
    const vec3 lid(11.0f - p.x, p.y - 21.0f, p.z); // behind the pearl as seen from the way in
    if (lid.x < 0.0f && std::hypot(lid.y, lid.z) < 14.0f && std::abs(lid.x + 0.02f * (lid.y * lid.y + lid.z * lid.z)) < 1.4f) return m.shell;
    return KEEP;
}

// Someone was washed in here and lived for a while: a lean-to of planks, a fireplace, a lamp and marks of the days.
MaterialId campAt(vec3 q, u64 seed, const SeaCaveSettings& m) {
    if (std::abs(q.x) > 22.0f || std::abs(q.z) > 20.0f || q.y < -4.0f || q.y > 26.0f) return KEEP;
    const vec3 f = q - vec3(-12.0f, 0.0f, 4.0f); // fire
    const float r = std::hypot(f.x, f.z);
    if (r < 3.2f && f.y >= 0.0f && f.y < 1.0f) return m.ash;
    if (r < 5.0f && r >= 3.2f && f.y >= 0.0f && f.y < 2.0f + hashToFloat(hash2(static_cast<i64>(std::atan2(f.z, f.x) * 2.0f), 1, seed))) return m.blockDark;
    if (q.x > -3.0f && q.x < 12.6f && std::abs(q.z) < 10.0f) { // the roof slants down towards the back
        if (q.y >= 0.0f && std::abs(q.y - (17.0f - 1.35f * q.x)) < 1.1f) return static_cast<int>(std::floor(q.z / 3.0f)) % 3 == 0 ? KEEP : m.plank;
        if (q.y >= 0.0f && q.y < 1.6f && q.x < 7.0f && std::abs(q.z) < 7.0f) return q.x > 3.0f ? m.cloth : m.plank; // bed
    }
    if (std::abs(q.x + 2.0f) < 1.0f && std::abs(std::abs(q.z) - 9.0f) < 1.0f && q.y >= 0.0f && q.y < 20.0f) return m.plank;
    const vec3 l = q - vec3(-2.0f, 14.0f, 7.0f); // lamp on the beam
    if (std::max({std::abs(l.x), std::abs(l.y), std::abs(l.z)}) < 1.4f) return l.y > 0.4f ? m.iron : m.lamp;
    const vec3 b = q - vec3(-6.0f, 0.0f, -11.0f); // box
    if (std::abs(b.x) < 4.0f && std::abs(b.z) < 3.0f && b.y >= 0.0f && b.y < 5.0f) return std::abs(b.x) > 3.0f && b.y > 2.0f ? m.iron : m.plank;
    const vec3 k = q - vec3(-15.0f, 0.0f, -7.0f); // bones of fish
    if (k.y >= 0.0f && k.y < 1.0f && std::abs(k.z) < 4.0f && (std::abs(k.x) < 0.6f || (std::abs(k.x) < 2.6f && static_cast<int>(std::floor(k.z)) % 2 == 0))) return m.bone;
    return KEEP;
}
} // namespace

void WorldGenerator::drawSeaCaves(MaterialId* ws, int level, i64vec3 origin, const Column& col) const {
    constexpr int N = CHUNK_SIZE;
    const float step = static_cast<float>(1 << level), size = N * step;
    if (static_cast<double>(origin.y) > seaLevel_ + TOP) return;
    if (trails_.looks[CaveTrails::SMUGGLERS].reach > 0.0f && static_cast<double>(origin.y) + size > seaLevel_) { // signs on the land (D-H31)
        thread_local std::vector<const CavePlace*> signs;
        signs.clear();
        trailSignsNear(dvec3(origin) - 40.0, dvec3(origin) + dvec3(size) + 40.0, false, true, signs);
        for (const CavePlace* p : signs) drawCavePlace(ws, level, origin, *p);
    }
    thread_local std::vector<const SeaCaveSite*> near;
    seaCavesNear(dvec3(origin), dvec3(origin) + dvec3(size), near);
    for (const SeaCaveSite* site : near) {
        const SeaCave& c = site->cave;
        const vec3 base(dvec3(origin) - c.origin);
        thread_local std::vector<const Part*> parts;
        parts.clear();
        bool notch = false;
        for (const Part& s : c.parts)
            if (glm::all(glm::lessThan(s.lo, base + size)) && glm::all(glm::greaterThan(s.hi, base))) parts.push_back(&s), notch |= s.type == PT::Notch;
        const float reach = 1.5f * site->hole.radius + SHELL;
        const bool shaft = c.kind == Kind::Hole && base.y < -site->hole.rimDepth && base.y + size > -site->hole.floorDepth - SHELL && base.x < reach && base.x + size > -reach && base.z < reach && base.z + size > -reach;
        if (parts.empty() && !shaft) continue;
        const float sea = static_cast<float>(static_cast<double>(seaNow()) - c.origin.y); // rises in a storm surge (D-W55)
        bool open = false;
        std::array<float, static_cast<size_t>(N * N)> walls;
        if (notch || shaft)
            for (int z = 0; z < N; ++z)
                for (int x = 0; x < N; ++x) walls[static_cast<size_t>(x + z * N)] = seaCaveWall(*site, c.origin.x + base.x + (static_cast<float>(x) + 0.5f) * step, c.origin.z + base.z + (static_cast<float>(z) + 0.5f) * step);
        else walls.fill(1e9f);
        if (shaft)
            for (int z = 0; z < N; ++z)
                for (int x = 0; x < N; ++x) {
                    if (walls[static_cast<size_t>(x + z * N)] > SHELL) continue;
                    const float ground = static_cast<float>(static_cast<double>(col.height[x + z * N]) - c.origin.y);
                    for (int y = 0; y < N; ++y) {
                        MaterialId& dst = ws[voxelIndex(x, y, z)];
                        if (base.y + (static_cast<float>(y) + 0.5f) * step < ground && (dst == AIR || mats_.isLiquid(dst) || mats_.isPlant(dst))) dst = stone_;
                    }
                }
        // Blocks of 8 voxels first: most are outside of most parts, or open all through.
        constexpr int B = 8;
        const float blur = 2.5f * 0.87f * B * step; // how much a field can change from the middle of a block to its corner
        thread_local std::vector<const Part*> here;
        for (int b = 0; b < (N / B) * (N / B) * (N / B); ++b) {
            const ivec3 b0 = ivec3(b % (N / B), b / (N / B) % (N / B), b / (N / B) / (N / B)) * B;
            const vec3 lo = base + vec3(b0) * step, hi = lo + static_cast<float>(B) * step, mid = 0.5f * (lo + hi);
            here.clear();
            bool full = false;
            for (const Part* s : parts) {
                if (glm::any(glm::lessThan(hi, s->lo)) || glm::any(glm::greaterThan(lo, s->hi))) continue;
                if (s->type != PT::Notch) {
                    const float d = partField(*s, mid, 1e9f);
                    if (d < -MANTLE - ROUGH - blur) continue;
                    full |= d > ROUGH + blur;
                }
                here.push_back(s);
            }
            if (here.empty()) continue;
            for (int z = b0.z; z < b0.z + B; ++z)
                for (int x = b0.x; x < b0.x + B; ++x) {
                    const float ground = static_cast<float>(static_cast<double>(col.height[x + z * N]) - c.origin.y), wall = walls[static_cast<size_t>(x + z * N)];
                    for (int y = b0.y; y < b0.y + B; ++y) {
                        const vec3 p = base + (vec3(x, y, z) + 0.5f) * step;
                        MaterialId& dst = ws[voxelIndex(x, y, z)];
                        if (p.y > ground) { // open water; nothing may hang over a mouth
                            if (c.kind == Kind::Pit && dst != AIR && !mats_.isLiquid(dst) && p.y < ground + 160.0f && std::hypot(p.x - c.mouth.x, p.z - c.mouth.z) < c.parts.front().ra) dst = p.y < sea ? waterWarm_ : AIR;
                            continue;
                        }
                        const Part* at = nullptr;
                        const float d = full ? 1e3f : seaCaveAir(*site, p, here.data(), here.size(), &at, wall);
                        if (d <= -MANTLE || (!full && !at)) continue;
                        if (d > 0.0f) {
                            bool dry = p.y >= sea;
                            if (!dry)
                                for (const Part* s : here) dry |= inDome(*s, p);
                            dst = dry ? AIR : waterWarm_;
                            open = true;
                            continue;
                        }
                        const CaveRoom& room = seaCaves_.looks[static_cast<size_t>(at->look)].room;
                        if (at->cut) { // plain rock
                            if (dst == AIR || mats_.isLiquid(dst) || mats_.isPlant(dst)) dst = stone_;
                            continue;
                        }
                        const bool solid = dst != AIR && !mats_.isLiquid(dst) && !mats_.isPlant(dst);
                        if (d <= -SKIN * std::max(1.0f, 0.7f * step)) {
                            if (!solid) dst = room.wall != AIR ? room.wall : stone_;
                            continue;
                        }
                        if (ground - p.y < 6.0f) { // the ground keeps its own skin
                            if (!solid) dst = stone_;
                            continue;
                        }
                        const float up = seaCaveAir(*site, p + vec3(0, 3, 0), here.data(), here.size(), nullptr, wall) - d;
                        const int face = up > 1.7f ? 1 : up < -1.7f ? 4 : 2;
                        const MaterialId rock = face == 1 && room.floor != AIR ? room.floor : face == 4 && room.ceiling != AIR ? room.ceiling : room.wall != AIR ? room.wall : solid ? dst : stone_;
                        dst = rockFace(room, rock, face, origin + i64vec3(x, y, z) * static_cast<i64>(1 << level), static_cast<double>(seaLevel_));
                    }
                }
        }
        if (c.hideout) {
            MaterialId rock[3] = {stone_, stoneDark_, stone_};
            if (c.hideout->rock >= 0)
                for (int i = 0; i < 3; ++i) rock[i] = rocks_[static_cast<size_t>(c.hideout->rock)].stones[i];
            c.hideout->draw(ws, base, step, seaCaves_.hideout.m, rock, mats_);
            // A storm surge floods the hall, its passage and the foot of the ladder (D-W55).
            const float wide = std::max(c.hideout->ra, c.hideout->rb) + 80.0f;
            for (int y = 0; y < N && seaRise_ > 0.0f; ++y) {
                const float at = base.y + (static_cast<float>(y) + 0.5f) * step;
                if (at < sea - seaRise_ / voxelSize_ - step || at >= sea) continue;
                for (int z = 0; z < N; ++z)
                    for (int x = 0; x < N; ++x) {
                        MaterialId& dst = ws[voxelIndex(x, y, z)];
                        if (dst != AIR || static_cast<double>(col.height[x + z * N]) - c.origin.y <= at) continue;
                        const vec2 o(base.x + (static_cast<float>(x) + 0.5f) * step - c.hideout->centre.x, base.z + (static_cast<float>(z) + 0.5f) * step - c.hideout->centre.z);
                        if (glm::length(o) < wide) dst = waterWarm_;
                    }
            }
        }
        if (!open) continue;
        auto touches = [&](vec3 a, float r) { return glm::all(glm::lessThan(a - r, base + size)) && glm::all(glm::greaterThan(a + r, base)); };
        for (const SeaCave::Growth& o : c.growth)
            if (touches(o.pos, o.reach) && (level < 2 || o.size > 8.0f)) drawCaveFeature(ws, base - o.pos, static_cast<int>(step), *o.feature, o.normal, o.size, o.room, o.closed, o.seed);
        for (const SeaCave::Find& f : c.finds)
            if (touches(vec3(dvec3(f.anchor) - c.origin), f.radius * 2.0f + 40.0f)) {
                Placement p;
                p.structure = f.structure, p.variant = f.variant, p.rotation = f.rotation, p.anchor = f.anchor;
                stamp(ws, level, floorDiv(origin, static_cast<i64>(1 << level)), p);
            }
        for (const SeaCave::Relic& r : c.relics) {
            if (!touches(r.at, 80.0f)) continue;
            for (int z = 0; z < N; ++z)
                for (int y = 0; y < N; ++y)
                    for (int x = 0; x < N; ++x) {
                        const vec3 o = base + (vec3(x, y, z) + 0.5f) * step - r.at;
                        const vec3 q(o.x * r.u.x + o.z * r.u.y, o.y, o.z * r.u.x - o.x * r.u.y);
                        const MaterialId m = r.kind == SeaCave::Relic::Kind::Shrine ? shrineAt(q, r.seed, seaCaves_) : campAt(q, r.seed, seaCaves_);
                        if (m != KEEP) ws[voxelIndex(x, y, z)] = m;
                    }
        }
    }
}

} // namespace vox
