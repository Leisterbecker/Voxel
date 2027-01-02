// Genesis of cave systems (D-H37), see CaveGenesis.hpp. Shapes in the frame of a passage; CaveForms.cpp places them.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vox {

namespace {
using K = CaveGenesis::Kind;
constexpr const char* NAMES[CaveGenesis::KINDS] = {"none", "water", "fracture", "collapse", "fire"};

float len2(float x, float y) { return std::sqrt(x * x + y * y); }
float along(float x, float scale, u64 seed) { return valueNoise3(vec3(x / scale, 0.37f, 0.71f), seed); } // about -0.7..0.7
float unit(u64 seed, i64 cell, u64 salt) { return hashToFloat(hash3(cell, static_cast<i64>(salt), 0, seed)); }

CaveGenesis::Weights readWeights(const nlohmann::json& j, float other, const std::string& what) {
    CaveGenesis::Weights w;
    w.fill(other);
    for (const auto& [name, v] : j.items()) {
        const auto it = std::find_if(std::begin(NAMES), std::end(NAMES), [&](const char* n) { return name == n; });
        if (it == std::end(NAMES)) throw std::runtime_error("caves.json genesis: unknown origin " + name + " in " + what);
        w[static_cast<size_t>(it - std::begin(NAMES))] = v.get<float>();
    }
    return w;
}

// How deep the water has cut into the floor of its tube, as a share of the radius: 0 = still a plain tube.
float cut(const CaveForm& c, float at) { return 2.0f * glm::smoothstep(-0.12f, 0.35f, along(at, 170.0f, c.seed + 21)); }
float slotHalf(const CaveForm& c, float r) { return c.stream ? std::max(9.0f, 0.55f * r) : std::max(6.5f, 0.42f * r); }
// The cleft swings to the outside of its bends as it cuts down.
float slotMid(const CaveForm& c, float at, float y, float r) { return 0.45f * r * std::min(1.0f, cut(c, at)) * std::sin(at * 0.055f + 6.0f * c.k[0] + y * 0.06f); }

// Narrow places (D-H38): distance into the gap that is left there, large everywhere else.
float narrows(const CaveForm& c, float at, float side, float y) {
    float d = 1e6f;
    for (int i = 0; i < c.beatCount; ++i) {
        const CaveBeat& b = c.beats[static_cast<size_t>(i)];
        if (b.size >= 0.0f || std::abs(at - b.at) > b.half + 26.0f) continue;
        const float open = std::max(std::abs(at - b.at) - b.half, 0.0f), wide = 0.09f * open * open; // both sides flare like worn rock
        const float half = -b.size + wide + 0.5f * valueNoise3(vec3(at * 0.12f, y * 0.1f, side > 0.0f ? 3.0f : 0.0f), c.seed + 41);
        const float roof = 28.0f + 1.4f * wide + 2.0f * valueNoise3(vec3(at * 0.1f, 0.0f, 5.0f), c.seed + 42);
        d = std::min({d, half + 0.12f * std::max(9.0f - std::abs(y - 12.0f), 0.0f) - std::abs(side), roof - y - 0.35f * std::abs(side)});
    }
    return d;
}

GenesisProfile water(const CaveForm& c, float at, float l, float side, float y, float r) {
    GenesisProfile f;
    r = std::max(r, 13.0f);
    const float deep = cut(c, at) * std::min(r, 34.0f), middle = deep + 0.62f * r;
    const vec3 q(at, y, side);
    const float tube = r - len2(side, y - middle);
    const float half = slotHalf(c, r), slot = std::min(half - std::abs(side - slotMid(c, at, y, r)), middle - y);
    // Sand and gravel lie flat, a little higher towards the walls.
    const float floor = 0.5f * valueNoise3(q * vec3(0.06f, 0.0f, 0.06f), c.seed + 3) + 0.3f * std::max(std::abs(side) - 0.55f * r, 0.0f);
    f.air = std::min(std::max(tube, slot) + 0.7f * valueNoise3(q * 0.045f, c.seed), y - floor);
    f.air = std::min(f.air, narrows(c, at, side - slotMid(c, at, 10.0f, r), y));
    f.solid = std::min({-y - 1.0f, y + 8.0f + 0.25f * r, r - std::abs(side)});
    const Brook b = genesisBrook(c, at, l, r);
    if (b.half > 0.0f) {
        const float s = std::abs(side - b.mid), bottom = b.level - b.deep, bed = std::min(b.half - s, y - bottom);
        f.solid = std::min(f.solid, -bed);
        f.air = std::max(f.air, std::min(bed, 4.0f - y));
        f.bank = std::min({b.half + 9.0f - s, y - bottom + 9.0f, b.level + 1.6f - y, -bed});
        f.solid = std::max(f.solid, f.bank);
    }
    return f;
}

GenesisProfile fracture(const CaveForm& c, float at, float side, float y, float r) {
    GenesisProfile f;
    const u64 s = c.seed;
    const float height = std::clamp(r * (3.4f + 2.0f * along(at, 60.0f, s + 5)), 26.0f, 170.0f), lean = 0.3f * (c.k[3] - 0.5f);
    const float up = std::clamp(y / height, 0.0f, 1.0f), u = side - lean * y;
    // Plane faces that broke off in slabs: steps of a hand's breadth between them.
    const i64 pa = static_cast<i64>(std::floor(at / 23.0f + 0.4f * up)), py = static_cast<i64>(std::floor(y / 31.0f + 0.3f * unit(s, pa, 1)));
    const float slab = 3.2f * (hashToFloat(hash3(pa, py, u > 0.0f ? 1 : 0, s + 6)) - 0.35f);
    const float half = std::max(0.46f * r, 7.0f) * (1.0f - 0.85f * up * up * up) + slab * (1.0f - up);
    f.air = std::min({half - std::abs(u), y - 0.8f * valueNoise3(vec3(at, 0.0f, side) * 0.09f, s + 3), (height - y) * 0.7f});
    // Blocks wedged between the walls, well above a head.
    const i64 i = static_cast<i64>(std::floor(at / 52.0f));
    for (i64 n = i - 1; n <= i + 1; ++n) {
        if (unit(s, n, 11) > 0.45f) continue;
        const float x = at - (static_cast<float>(n) + 0.2f + 0.6f * unit(s, n, 12)) * 52.0f, h = y - 27.0f - 0.45f * height * unit(s, n, 13);
        const float tilt = unit(s, n, 14) - 0.5f, size = 5.0f + 5.0f * unit(s, n, 15);
        f.air = std::min(f.air, std::max(std::abs(x + tilt * h) - size, std::abs(h - tilt * x + 0.3f * u) - 0.6f * size));
    }
    f.air = std::min(f.air, narrows(c, at, u, y));
    // Cracks of the second set cross it and end blind after some metres.
    const i64 j = static_cast<i64>(std::floor(at / 140.0f));
    for (i64 n = j - 1; n <= j + 1; ++n) {
        if (unit(s, n, 21) > 0.65f) continue;
        const float x = at - (static_cast<float>(n) + 0.2f + 0.6f * unit(s, n, 22)) * 140.0f - (unit(s, n, 23) - 0.5f) * 1.2f * side;
        const float reach = r * (1.5f + 2.2f * unit(s, n, 24)), t = std::abs(side) / reach;
        if (t < 1.0f) f.air = std::max(f.air, std::min({5.5f * std::sqrt(1.0f - t) - std::abs(x), y - 2.0f * t, height * (0.75f - 0.4f * t) - y}));
    }
    f.solid = std::min({-y - 1.0f, y + 8.0f + 0.25f * r, r - std::abs(side)});
    return f;
}

GenesisProfile collapse(const CaveForm& c, float at, float side, float y, float r) {
    GenesisProfile f;
    const u64 s = c.seed;
    // Where the ceiling came down: a dome that climbs in steps from bed to bed, its rubble below.
    float dome = 0.0f;
    const float cell = 230.0f;
    const i64 i = static_cast<i64>(std::floor(at / cell));
    for (i64 n = i - 1; n <= i + 1; ++n) {
        if (unit(s, n, 31) > 0.7f) continue;
        const float x = at - (static_cast<float>(n) + 0.25f + 0.5f * unit(s, n, 32)) * cell, wide = r * (2.0f + 0.8f * unit(s, n, 33));
        dome = std::max(dome, (1.0f - len2(x, side) / wide) * wide);
    }
    dome *= 0.95f;
    const i64 wa = static_cast<i64>(std::floor(at / 17.0f)), wy = static_cast<i64>(std::floor(y / 9.0f));
    const float broken = 5.0f * (hashToFloat(hash3(wa, wy, side > 0.0f ? 1 : 0, s + 7)) - 0.5f);
    const float half = std::max(r * (1.15f + 0.5f * along(at, 90.0f, s + 8)), 13.0f) + 0.9f * dome + broken;
    const float bed = 6.0f, patch = hashToFloat(hash3(static_cast<i64>(std::floor(at / 21.0f)), static_cast<i64>(std::floor(side / 19.0f)), 0, s + 9));
    const float roof = 24.0f + 0.25f * r + bed * std::floor((dome + 1.6f * bed * patch) / bed);
    // Blocks: tilted, big beside the way, small on it.
    const float g = 12.0f;
    float best = 1e9f, block = 0.0f;
    const i64 bx = static_cast<i64>(std::floor(at / g)), bz = static_cast<i64>(std::floor(side / g));
    for (i64 dz = -1; dz <= 1; ++dz)
        for (i64 dx = -1; dx <= 1; ++dx) {
            const u64 h = hash3(bx + dx, bz + dz, 0, s + 10);
            const float ox = at - (static_cast<float>(bx + dx) + static_cast<float>(h & 1023) / 1023.0f) * g, oz = side - (static_cast<float>(bz + dz) + static_cast<float>(h >> 10 & 1023) / 1023.0f) * g;
            if (const float d = std::max(std::abs(ox), std::abs(oz)); d < best) {
                best = d;
                const float e = hashToFloat(hashCombine(h, 1));
                block = e * e + (static_cast<float>(h >> 20 & 255) / 255.0f - 0.5f) * 0.05f * ox + (static_cast<float>(h >> 28 & 255) / 255.0f - 0.5f) * 0.05f * oz;
            }
        }
    const float beside = glm::smoothstep(0.25f, 0.8f, std::abs(side) / half);
    const float floor = 0.22f * std::max(dome, 0.0f) + block * (2.0f + 15.0f * beside) * (best < 5.2f ? 1.0f : 0.4f);
    f.air = std::min({half - std::abs(side), y - floor, roof - y, narrows(c, at, side, y)});
    f.solid = std::min({-y - 1.0f, y + 8.0f + 0.25f * r, half - std::abs(side)});
    return f;
}

GenesisProfile fire(const CaveForm& c, float at, float side, float y, float r) {
    GenesisProfile f;
    r = std::max(1.15f * r, 13.0f);
    const float u = std::abs(side), h = y - 0.58f * r;
    const float bench = std::clamp((u - 0.6f * r) * 0.9f, 0.0f, 0.2f * r);
    const float lines = 0.9f * std::sin(0.9f * (y + 3.0f * along(at, 200.0f, c.seed + 4))) * glm::smoothstep(0.35f * r, 0.7f * r, u); // marks of the sinking lava
    const float ropes = 0.7f * std::sin(0.45f * at + 0.03f * side * side + 3.0f * along(at, 30.0f, c.seed + 5));
    f.air = std::min({r - len2(u, 1.08f * h) + lines, y - bench - ropes, narrows(c, at, side, y)});
    f.solid = std::min({-y - 1.0f, y + 8.0f + 0.25f * r, r - u});
    return f;
}
} // namespace

double CaveSystem::storey(double y) const { return static_cast<double>(base) + std::round((y - static_cast<double>(base)) / static_cast<double>(spacing)) * static_cast<double>(spacing); }

Brook genesisBrook(const CaveForm& c, float at, float l, float r) {
    Brook b;
    if (!c.stream) return b;
    r = std::max(r, 13.0f);
    constexpr float JUNCTION = 26.0f; // it seeps away in the gravel before other passages cut in
    const float taper = std::min((at - std::max(c.ramp.x, JUNCTION)) / 14.0f, (l - std::max(c.ramp.y, JUNCTION) - at) / 14.0f);
    if (taper <= 0.35f) return b;
    b.half = 0.5f * slotHalf(c, r) * std::min(taper, 1.0f) * (1.0f + 0.25f * along(at, 25.0f, c.seed + 22));
    b.mid = slotMid(c, at, 0.0f, r) + 0.3f * slotHalf(c, r) * std::sin(at * 0.04f + 6.0f * c.k[1]);
    return b;
}

GenesisProfile genesisProfile(const CaveForm& c, float at, float l, float side, float y, float r) {
    GenesisProfile f;
    float mid = 0.0f;
    switch (c.genesis) {
    case K::Water: f = water(c, at, l, side, y, r), mid = slotMid(c, at, 10.0f, std::max(r, 13.0f)); break;
    case K::Fracture: f = fracture(c, at, side, y, r), mid = 0.3f * (c.k[3] - 0.5f) * y; break; // it leans
    case K::Collapse: return collapse(c, at, side, y, r); // wide and high as it is, over heaps of rubble
    case K::Fire: f = fire(c, at, side, y, r); break;
    default: return f;
    }
    // A person fits through upright everywhere, also where the passage runs askew to the voxels (D-H38).
    f.air = std::max(f.air, std::min({7.0f - std::abs(side - mid), y - 5.0f, 24.0f - y - 0.2f * std::abs(side - mid)}));
    return f;
}

void WorldGenerator::loadCaveGenesis(const nlohmann::json& j) {
    CaveGenesis& g = genesis_;
    const float v = 1.0f / voxelSize_;
    g.enabled = j.value("enabled", true);
    if (j.contains("area")) g.area = dvec3(j["area"][0].get<double>(), j["area"][1].get<double>(), j["area"][2].get<double>()) * static_cast<double>(v);
    g.cell = j.value("cell", 320.0) * static_cast<double>(v);
    auto range = [&](const char* key, vec2 d) { return j.contains(key) ? vec2(j[key][0].get<float>(), j[key][1].get<float>()) * v : d; };
    g.spacing = range("storeys", g.spacing), g.table = range("waterTable", g.table);
    g.brook = j.value("brook", g.brook);
    if (j.contains("flow")) {
        const auto& f = j.at("flow");
        caveFlow_ = {f.value("brook", caveFlow_.brook), f.value("river", caveFlow_.river), f.value("rapids", caveFlow_.rapids)};
    }
    g.weights.assign(underground_.size(), readWeights(nlohmann::json::object(), 0.0f, ""));
    for (const auto& [name, w] : j.at("biomes").items()) {
        const auto it = std::find_if(underground_.begin(), underground_.end(), [&](const UndergroundBiome& u) { return u.name == name; });
        if (it == underground_.end()) throw std::runtime_error("caves.json genesis: unknown underground biome " + name);
        g.weights[static_cast<size_t>(it - underground_.begin())] = readWeights(w, 0.0f, name);
    }
    g.forms.assign(static_cast<size_t>(CaveForm::Type::Lookout) + 1, readWeights(nlohmann::json::object(), 1.0f, ""));
    for (const auto& [name, w] : j.at("forms").items()) g.forms[static_cast<size_t>(caveFormType(name))] = readWeights(w, 1.0f, name);
    const auto& m = j.at("materials");
    auto mat = [&](const char* key) { return mats_.id(m.at(key).get<std::string>()); };
    g.gravel = mat("gravel"), g.pebbles = mat("pebbles"), g.sand = mat("sand"), g.silt = mat("silt"), g.stain = mat("stain");
    g.calcite = mat("calcite"), g.crust = mat("crust"), g.glaze = mat("glaze");
}

bool WorldGenerator::genesisAt(dvec3 p, CaveSystem& s) const {
    const CaveGenesis& g = genesis_;
    if (!g.enabled || (g.area.z > 0.0 && glm::length(dvec2(p.x - g.area.x, p.z - g.area.y)) > g.area.z)) return false;
    // Nearest of the jittered middles.
    const i64 cx = static_cast<i64>(std::floor(p.x / g.cell)), cz = static_cast<i64>(std::floor(p.z / g.cell));
    double best = 1e300;
    dvec2 mid(0.0);
    for (i64 z = cz - 1; z <= cz + 1; ++z)
        for (i64 x = cx - 1; x <= cx + 1; ++x) {
            const u64 h = hash3(x, z, 0x6E51, static_cast<u64>(seed_));
            const dvec2 m = (dvec2(static_cast<double>(x), static_cast<double>(z)) + 0.2 + 0.6 * dvec2(hashToFloat(h), hashToFloat(hashCombine(h, 1)))) * g.cell;
            if (const double d = glm::length(m - dvec2(p.x, p.z)); d < best) best = d, mid = m, s.hash = h;
        }
    s.spacing = std::round(glm::mix(g.spacing.x, g.spacing.y, hashToFloat(hashCombine(s.hash, 2))));
    s.base = std::floor(s.spacing * hashToFloat(hashCombine(s.hash, 3)));
    s.joint = std::numbers::pi_v<float> * hashToFloat(hashCombine(s.hash, 4));
    const float ground = compose(sampleRaw(mid.x, mid.y), mid.x, mid.y, false).rawHeight;
    s.table = static_cast<float>(s.storey(ground - glm::mix(g.table.x, g.table.y, hashToFloat(hashCombine(s.hash, 5)))));
    return true;
}

bool WorldGenerator::onFloodedFloor(dvec3 p) const {
    if (CaveSystem s; !genesisAt(p, s)) return false;
    std::vector<const CaveForm*> forms;
    formsNear(p, p, forms);
    for (const CaveForm* f : forms) {
        if (f->genesis != K::Water || !f->storey) continue;
        if (const GallerySpot at = gallerySpot(*f, p); at.inside && at.at > f->ramp.x && at.at < at.l - f->ramp.y && at.y > -4.0f && at.y < 10.0f && std::abs(at.side) < 1.5f * at.r) return true;
    }
    return false;
}

CaveGenesis::Kind WorldGenerator::genesisKind(const CaveSystem& s, int biome) const {
    const CaveGenesis::Weights& w = genesis_.weights[static_cast<size_t>(biome)];
    float total = 0.0f;
    for (const float x : w) total += x;
    float roll = hashToFloat(hashCombine(s.hash, 6)) * total;
    for (size_t i = 0; i < w.size(); ++i)
        if (w[i] > 0.0f && (roll -= w[i]) < 0.0f) return static_cast<K>(i);
    return K::None;
}

// Gives a passage from g.origin to g.to (l apart) its origin: storey, ramps and brook.
void WorldGenerator::shapeGallery(CaveForm& g, float l) const {
    const dvec3 mid = (g.origin + g.to) * 0.5;
    CaveSystem s;
    if (!genesisAt(mid, s)) return;
    const int biome = undergroundBiomeAt(mid);
    g.genesis = genesisKind(s, biome);
    if (g.genesis == K::None) return;
    // Down or up to the storey, along it, and to the other end. Slopes stay below 1:2 (the ease makes them up to 1.25 x steeper).
    const float rise = static_cast<float>(g.to.y - g.origin.y);
    const float level = static_cast<float>(s.storey(mid.y) - g.origin.y);
    const vec2 ramp(std::max(2.6f * std::abs(level), 6.0f), std::max(2.6f * std::abs(rise - level), 6.0f));
    if (ramp.x + ramp.y > 0.85f * l) return; // no room for it: straight from end to end
    g.level = level, g.ramp = ramp, g.storey = true;
    g.lo.y = std::min(g.lo.y, g.origin.y + level - 45.0), g.hi.y = std::max(g.hi.y, g.origin.y + level + 35.0 + 5.0 * g.w);
    if (g.genesis != K::Water || !pools_.enabled || pools_.frozen[static_cast<size_t>(biome)] || g.origin.y + level > s.table + 1.0) return;
    if (hashToFloat(hashCombine(g.seed, 0xB200)) >= genesis_.brook) return;
    const RegionColumn col = regionColumn(static_cast<i64>(std::floor(mid.x / regionSize_.x)), static_cast<i64>(std::floor(mid.z / regionSize_.z)));
    g.stream = !col.dry && !(col.climate & 0x80) && (!belt_.enabled || g.origin.y + level > col.beltTop + 0.5 * pools_.aboveBelt);
}

// What its origin left on the rock around a passage.
MaterialId WorldGenerator::genesisFace(const CaveForm* const* links, int count, dvec3 p, bool above, bool below, MaterialId m) const {
    const CaveGenesis& g = genesis_;
    for (int i = 0; i < count; ++i) {
        const CaveForm& c = *links[i];
        if (c.genesis == K::None || glm::any(glm::lessThan(p, c.lo)) || glm::any(glm::greaterThan(p, c.hi))) continue;
        const GallerySpot at = gallerySpot(c, p);
        if (!at.inside || genesisProfile(c, at.at, at.l, at.side, at.y, at.r).air < -3.5f) continue;
        const vec3 q(dvec3(static_cast<double>(static_cast<i64>(std::floor(p.x)) & 0xFFFFF), p.y, static_cast<double>(static_cast<i64>(std::floor(p.z)) & 0xFFFFF)));
        const float patch = valueNoise3(q * 0.035f, 0x6E60), fine = valueNoise3(q * 0.17f, 0x6E61);
        switch (c.genesis) {
        case K::Water: {
            if (above && at.y < 6.0f) {
                const Brook b = genesisBrook(c, at.at, at.l, at.r);
                const float from = b.half > 0.0f ? std::abs(at.side - b.mid) - b.half : std::abs(at.side) - 0.2f * at.r;
                if (from < 1.5f + 2.0f * fine) return fine > 0.05f ? g.pebbles : g.gravel; // washed clean in the middle
                if (patch + 0.4f * fine > 0.22f) break;                                     // bare rock
                return from > 6.0f + 6.0f * patch ? g.silt : g.sand;
            }
            if (!above && !below && c.storey) { // lines of long standing water, level all through the storey
                const float y = at.y + 0.4f * fine;
                for (const float line : {8.0f, 13.0f, 21.0f}) // each faint and broken in its own places
                    if (std::abs(y - line) < 0.6f && valueNoise3(q * vec3(0.04f, 0.0f, 0.04f), 0x6E62 + static_cast<u64>(line)) + 0.5f * fine > 0.012f * line) return line < 10.0f ? g.stain : g.silt;
                if (y < 6.0f && patch < 0.1f) return g.silt;
            }
            break;
        }
        case K::Fracture: // the crack itself: healed with calcite, along floor and ceiling
            if ((above || below) && std::abs(at.side - 0.3f * (c.k[3] - 0.5f) * at.y - 1.5f * valueNoise3(q * 0.06f, 0x6E63)) < 0.5f + 2.5f * patch) return g.calcite;
            break;
        case K::Collapse:
            if (above && at.y < 3.0f && patch + 0.5f * fine < 0.1f) return g.gravel;
            break;
        case K::Fire:
            if (above) return patch + 0.4f * fine > 0.15f ? g.glaze : g.crust;
            if (patch + 0.5f * fine > -0.1f) return std::sin(0.9f * at.y) > 0.55f ? g.crust : g.glaze;
            break;
        default: break;
        }
    }
    return m;
}

} // namespace vox
