// Caves and underground biomes: the cave layer below the surface (noise caverns and tunnels), the underground biomes
// that paint it, and their decorations. Part of WorldGenerator, data in assets/caves.json. Entrances from the surface
// live in CaveEntrances.cpp (D-G1).
//
// Cave space = cheese caverns (fbm above a threshold) or tunnels (two simplex fields both near zero), closed within
// `minDepth` of the surface and faded in over 8 m below it. Chunks sample the noise on a half-resolution lattice and
// interpolate; point queries (sampleCaves, maps) sample it exactly.
//
// Three nested scales give a place its look: region (biome, D-H2), room (one of the biome's characters, D-H5) and the
// noise of the rock patterns. Shapes on floors, ceilings and walls: CaveFeatures.cpp.
#include "world/CavesInline.hpp"

#include "core/Hash.hpp"
#include "world/VoxelModel.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace vox {

namespace {
// Map colors are kept in sRGB: "#rrggbb" in JSON, or a material's linear color converted.
vec3 hexToSrgb(const std::string& hex) {
    const vec3 lin = srgbHexToLinear(hex);
    auto enc = [](float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f; };
    return {enc(lin.r), enc(lin.g), enc(lin.b)};
}
vec3 linearToSrgb(vec3 c) {
    auto enc = [](float v) {
        v = std::clamp(v, 0.0f, 1.0f);
        return v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    };
    return {enc(c.r), enc(c.g), enc(c.b)};
}
vec2 readRange(const nlohmann::json& j, const char* key, vec2 fallback) {
    if (!j.contains(key)) return fallback;
    return {j[key][0].get<float>(), j[key][1].get<float>()};
}
} // namespace

// ------------------------------------------------------------------------------------------
// Loading (caves.json)
// ------------------------------------------------------------------------------------------

void WorldGenerator::loadCaves(const nlohmann::json& caves, const std::function<int(const std::string&)>& biomeIndex) {
    const float toVox = 1.0f / voxelSize_;
    if (caves.contains("entrances")) {
        const auto& en = caves["entrances"];
        entranceCell_ = en.value("cellSize", 160.0) * toVox;
        entranceChance_ = en.value("chance", 0.5f);
        entranceDepthMin_ = en.value("depth", nlohmann::json::array({15.0, 35.0}))[0].get<float>() * toVox;
        entranceDepthMax_ = en.value("depth", nlohmann::json::array({15.0, 35.0}))[1].get<float>() * toVox;
        const char* names[5] = {"hillside", "sinkhole", "roots", "mine", "seaCave"};
        if (en.contains("weights"))
            for (int i = 0; i < 5; ++i) entranceWeights_[i] = en["weights"].value(names[i], 1.0f);
        if (en.contains("water")) { // D-H3
            const auto& w = en["water"];
            waterEntranceCell_ = w.value("cellSize", 320.0) * toVox;
            waterEntranceChance_ = w.value("chance", 0.7f);
            waterEntranceDepth_ = readRange(w, "depth", {18.0f, 45.0f}) * toVox;
            const char* kinds[4] = {"ponor", "swallet", "lakeGrotto", "siphon"};
            if (w.contains("weights"))
                for (int i = 0; i < 4; ++i) waterEntranceWeights_[i] = w["weights"].value(kinds[i], 1.0f);
        }
    }
    caveMinDepth_ = caves.value("minDepth", 3.0f) * toVox;
    caveFade_ = 8.0f * toVox;
    caveMaxLevel_ = caves.value("maxLevel", 2);
    cheeseThreshold_ = caves.value("cheeseThreshold", 0.55f);
    tunnelWidth_ = caves.value("tunnelWidth", 0.08f);
    if (caves.contains("entrances"))
        oldTreeStructure_ = structures_.index(caves["entrances"].value("rootTree", std::string("oak_ancient")));

    const auto& n = caves.at("noise");
    auto noise = [&](const char* name) { return NoiseField(n.at(name), seed_, voxelSize_); };
    nCheese_ = noise("caveCheese");
    nTunnelA_ = noise("caveTunnelA");
    nTunnelB_ = noise("caveTunnelB");
    nUgA_ = noise("undergroundA");
    nUgB_ = noise("undergroundB");
    nUgC_ = noise("undergroundC");
    nCheeseLarge_ = noise("caveCheeseLarge");

    // Depth layers (D-H2).
    const auto& ly = caves.at("layers");
    layerWarp_ = ly.value("warp", layerWarp_);
    layerBlend_ = ly.value("blend", layerBlend_);
    for (const auto& l : ly.at("list")) {
        CaveLayer c;
        c.name = l.at("name").get<std::string>();
        c.label = l.value("label", c.name);
        c.top = l.value("top", 0.0f);
        c.threshold = l.value("threshold", 0.0f);
        c.tunnel = l.value("tunnel", 1.0f);
        c.large = l.value("large", 0.0f);
        c.largeNorm = 1.0f / std::sqrt((1.0f - c.large) * (1.0f - c.large) + c.large * c.large);
        if (!caveLayers_.empty() && c.top <= caveLayers_.back().top)
            throw std::runtime_error("caves.json layers must be ordered by depth: " + c.name);
        caveLayers_.push_back(c);
    }
    if (caveLayers_.empty()) throw std::runtime_error("caves.json needs at least one layer");
    for (size_t i = 0; i < caveLayers_.size(); ++i)
        if (caveLayers_[i].large > 0.0f)
            largeFromM_ = std::min(largeFromM_, i == 0 ? -1e9f : caveLayers_[i].top - layerBlend_ * 0.5f);
    auto layerIndex = [&](const std::string& name) {
        for (size_t i = 0; i < caveLayers_.size(); ++i)
            if (caveLayers_[i].name == name) return static_cast<int>(i);
        throw std::runtime_error("Unknown cave layer: " + name);
    };
    if (caves.contains("belt")) loadBelt(caves["belt"], layerIndex); // D-H9
    if (caves.contains("chasm")) { // D-H11
        const auto& ch = caves["chasm"];
        chasms_.load(ch, mats_, [&](const std::string& id) { return structures_.index(id); }, voxelSize_);
        chasmBelt_ = readRange(ch, "belt", {500.0f, 320.0f});
    }
    // Regions (D-H2): cells of cellSize [horizontal, vertical] m, one jittered feature point each.
    const auto& rg = caves.at("regions");
    const vec2 cell = readRange(rg, "cellSize", {220.0f, 70.0f});
    regionSize_ = dvec3(cell.x, cell.y, cell.x) * static_cast<double>(toVox);
    regionJitter_ = rg.value("jitter", regionJitter_);
    regionWarp_ = rg.value("warp", 30.0f) * toVox;

    if (caves.contains("rooms")) { // D-H5
        const auto& rm = caves["rooms"];
        const vec2 rc[2] = {readRange(rm, "small", {24.0f, 13.0f}), readRange(rm, "large", {46.0f, 24.0f})};
        for (int g = 0; g < 2; ++g) roomSize_[g] = dvec3(rc[g].x, rc[g].y, rc[g].x) * static_cast<double>(toVox);
        roomJitter_ = rm.value("jitter", roomJitter_);
        roomWarp_ = rm.value("warp", roomWarp_);
    }

    auto matOrAir = [&](const nlohmann::json& j, const char* key) {
        return j.contains(key) && !j[key].is_null() ? mats_.id(j[key].get<std::string>()) : AIR;
    };
    for (const auto& b : caves.at("underground")) {
        UndergroundBiome u;
        u.name = b.at("name").get<std::string>();
        u.label = b.value("label", u.name);
        u.layerWeight.assign(caveLayers_.size(), 0.0f);
        for (const auto& [name, w] : b.at("layers").items()) u.layerWeight[layerIndex(name)] = w.get<float>();
        u.caveBias = b.value("caveBias", 0.0f);
        u.seepage = b.value("seepage", u.seepage);
        if (caves.contains("air")) { // D-H39
            const auto& a = caves["air"];
            const nlohmann::json own = a.contains("biomes") ? a["biomes"].value(u.name, nlohmann::json::object()) : nlohmann::json::object();
            const auto read = [&](const char* key, float v) { return own.value(key, a.value(key, v)); };
            u.air.density = read("density", u.air.density);
            u.air.glow = read("glow", u.air.glow);
            u.air.banks = read("banks", u.air.banks);
            u.air.size = read("size", u.air.size);
            u.air.drift = read("drift", u.air.drift);
            if (own.contains("tint")) u.air.tint = srgbHexToLinear(own["tint"].get<std::string>());
        }
        u.liquid = matOrAir(b, "liquid");
        if (b.contains("climates")) { // D-H8
            static const char* names[PlanetMap::CLIMATE_CLASSES] = {"ice", "tundra", "boreal", "continental", "oceanic", "subtropics", "steppe", "desert", "savanna", "rainforest"};
            u.climate.fill(b["climates"].value("other", 0.0f));
            for (const auto& [name, w] : b["climates"].items()) {
                if (name == "other") continue;
                const auto it = std::find(std::begin(names), std::end(names), name);
                if (it == std::end(names)) throw std::runtime_error("Unknown climate in underground biome " + u.name + ": " + name);
                u.climate[static_cast<size_t>(it - std::begin(names))] = w.get<float>();
            }
        }
        u.window = b.value("window", 1.0f);
        u.windowOnly = b.value("windowOnly", false);
        u.affinityDepth = b.value("affinityDepth", 40.0f);
        u.mapColor = b.contains("mapColor") ? hexToSrgb(b["mapColor"].get<std::string>())
                                            : linearToSrgb(mats_.get(b.contains("floor") ? matOrAir(b, "floor") : b.contains("wall") ? matOrAir(b, "wall") : stone_).color);
        if (b.contains("surfaceAffinity"))
            for (const auto& [name, val] : b["surfaceAffinity"].items())
                u.surfaceAffinity[biomeIndex(name)] = val.get<float>();
        u.roomGrid = b.value("largeRooms", false) ? 1 : 0;
        // Rooms (D-H5); a biome without any is one room everywhere.
        if (b.contains("rooms"))
            for (const auto& r : b["rooms"]) loadCaveRoom(b, &r, u.rooms.emplace_back());
        if (u.rooms.empty()) loadCaveRoom(b, nullptr, u.rooms.emplace_back());
        if (!u.surfaceAffinity.empty()) maxAffinityDepth_ = std::max(maxAffinityDepth_, u.affinityDepth);
        underground_.push_back(std::move(u));
    }
    if (underground_.empty()) throw std::runtime_error("caves.json needs at least one underground biome");
    if (caves.contains("forms")) loadCaveForms(caves["forms"], layerIndex); // D-H6
    if (caves.contains("wonders")) loadWonders(caves["wonders"]); // D-H17
    if (caves.contains("water")) loadCaveWater(caves["water"]); // D-H14
    if (caves.contains("genesis")) loadCaveGenesis(caves["genesis"]); // D-H37
    if (caves.contains("rhythm")) loadCaveRhythm(caves["rhythm"]);    // D-H38
    if (caves.contains("places")) loadCavePlaces(caves["places"]); // D-H13
    if (caves.contains("shrines") && wonders_.cell > 0.0) loadCaveShrines(caves["shrines"]); // D-H32
    if (caves.contains("trails") && wonders_.cell > 0.0) loadCaveTrails(caves["trails"]); // D-H30
    if (underground_.size() > 255) throw std::runtime_error("caves.json: at most 255 underground biomes");
    for (size_t l = 0; l < caveLayers_.size(); ++l) {
        float total = 0.0f;
        for (const UndergroundBiome& u : underground_) total += u.layerWeight[l];
        if (total <= 0.0f) throw std::runtime_error("caves.json: no underground biome in layer " + caveLayers_[l].name);
    }
}

// A room = what the biome sets, changed by the room's own fields: materials replace, rock.layers and rock.patches
// replace (rock.add adds patches on top), features come first and those of the biome follow with chance * keep.
void WorldGenerator::loadCaveRoom(const nlohmann::json& biome, const nlohmann::json* room, CaveRoom& r) const {
    using nlohmann::json;
    const float toVox = 1.0f / voxelSize_;
    const json none = json::object();
    const json& own = room ? *room : none;
    r.name = own.value("name", biome.at("name").get<std::string>());
    r.label = own.value("label", biome.value("label", r.name));
    r.weight = own.value("weight", 1.0f);
    r.density = readRange(own, "density", r.density);
    auto material = [&](const char* key) {
        const json& j = own.contains(key) ? own : biome;
        return j.contains(key) && !j[key].is_null() ? mats_.id(j[key].get<std::string>()) : AIR;
    };
    r.wall = material("wall");
    r.floor = material("floor");
    r.ceiling = material("ceiling");
    const json base = biome.value("rock", none), rock = own.value("rock", none);
    const json& bands = rock.contains("layers") ? rock : base;
    for (const auto& l : bands.value("layers", json::array())) r.rock.layers.push_back(mats_.id(l.get<std::string>()));
    r.rock.thickness = bands.value("thickness", 1.0f) * toVox;
    json patches = (rock.contains("patches") ? rock : base).value("patches", json::array());
    for (const auto& e : rock.value("add", json::array())) patches.push_back(e);
    using P = CaveRock::Patch::Pattern;
    static const std::pair<const char*, P> patterns[] = {{"spots", P::Spots},     {"vein", P::Vein},       {"speckle", P::Speckle}, {"streak", P::Streak},
                                                         {"cracks", P::Cracks}, {"pebbles", P::Pebbles}, {"band", P::Band}};
    for (const auto& e : patches) {
        CaveRock::Patch q{};
        const std::string pattern = e.value("pattern", std::string("spots"));
        const auto* k = std::find_if(std::begin(patterns), std::end(patterns), [&](const auto& x) { return pattern == x.first; });
        if (k == std::end(patterns)) throw std::runtime_error("Unknown cave rock pattern: " + pattern);
        q.pattern = k->second;
        q.material = mats_.id(e.at("material").get<std::string>());
        const float share = e.value("share", 1.0f);
        q.threshold = q.pattern == P::Spots || q.pattern == P::Streak ? 1.0f - 1.7f * share : share; // value noise rarely reaches +-1
        q.scale = 1.0f / (e.value("scale", 3.0f) * toVox);
        q.level = readRange(e, "level", {-1.0f, 1.0f}) * toVox;
        const std::string on = e.value("on", std::string("floor wall ceiling"));
        if (on.find("floor") != std::string::npos) q.faces |= 1;
        if (on.find("wall") != std::string::npos) q.faces |= 2;
        if (on.find("ceiling") != std::string::npos) q.faces |= 4;
        r.rock.patches.push_back(q);
    }
    auto addFeatures = [&](const json& list, float factor) {
        for (const auto& f : list) {
            const bool large = f.value("large", false);
            CaveFeature c = loadCaveFeature(f, large ? 56.0f : 20.0f);
            if (!f.value("everywhere", false)) c.chance *= factor; // a little light in every room
            if (c.chance > 0.0f) r.features[large ? 1 : 0][c.surface].push_back(c);
        }
    };
    addFeatures(own.value("features", json::array()), 1.0f);
    addFeatures(biome.value("features", json::array()), own.value("keep", 1.0f));
    for (const auto& f : own.value("centre", json::array())) r.centre.push_back(loadCaveFeature(f, 110.0f));
}

// ------------------------------------------------------------------------------------------
// Cave space and underground biomes
// ------------------------------------------------------------------------------------------

WorldGenerator::CaveRegion WorldGenerator::cellPoint(i64vec3 c, float jitter, u64 seed) {
    const u64 h = hash3(c.x, c.y, c.z, seed);
    auto jit = [&](u64 k) { return 0.5 + jitter * (hashToFloat(hashCombine(h, k)) - 0.5); };
    return {dvec3(c) + dvec3(jit(1), jit(2), jit(3)), hashCombine(h, 4)};
}

// All regions whose feature point can be the nearest one for some position in [lo, hi] (level-0 voxels, before the
// warp). Feature points lie within their cell's jitter box, so two rings of cells around the warped box suffice; the
// rest is pruned by distance (a point farther from the box than the best point's farthest corner never wins).
// Chunks and point queries use the same rule, so both see the same region.
int WorldGenerator::cellCandidates(dvec3 lo, dvec3 hi, dvec3 size, float jitter, dvec3 w, u64 seed, CaveRegion* out, int maxOut) {
    const dvec3 a = (lo - w) / size, b = (hi + w) / size;
    const i64vec3 c0 = i64vec3(glm::floor(a)) - i64vec3(2), c1 = i64vec3(glm::floor(b)) + i64vec3(2);
    struct Cand {
        CaveRegion r;
        double dmin, dmax;
    };
    thread_local std::vector<Cand> all;
    all.clear();
    double bound = 1e300;
    for (i64 cz = c0.z; cz <= c1.z; ++cz)
        for (i64 cy = c0.y; cy <= c1.y; ++cy)
            for (i64 cx = c0.x; cx <= c1.x; ++cx) {
                const CaveRegion r = cellPoint({cx, cy, cz}, jitter, seed);
                const dvec3 q = r.q;
                const dvec3 dn = glm::max(glm::max(a - q, q - b), dvec3(0.0));
                const dvec3 df = glm::max(glm::abs(q - a), glm::abs(q - b));
                const double dmax = glm::dot(df, df);
                bound = std::min(bound, dmax);
                all.push_back({r, glm::dot(dn, dn), dmax});
            }
    int n = 0;
    std::sort(all.begin(), all.end(), [](const Cand& x, const Cand& y) { return x.dmin < y.dmin; });
    for (const Cand& c : all) {
        if (c.dmin > bound || n >= maxOut) break;
        out[n++] = c.r;
    }
    return n;
}

int WorldGenerator::regionCandidates(dvec3 lo, dvec3 hi, CaveRegion* out, int maxOut) const {
    const int n = cellCandidates(lo, hi, regionSize_, regionJitter_, dvec3(1.0, 0.5, 1.0) * (static_cast<double>(regionWarp_) * 1.1),
                                 static_cast<u64>(seed_) ^ 0xCA7E5E610ull, out, maxOut);
    for (int i = 0; i < n; ++i) {
        const i64 cx = static_cast<i64>(std::floor(out[i].q.x)), cz = static_cast<i64>(std::floor(out[i].q.z));
        const RegionColumn col = regionColumn(cx, cz);
        CaveRegion& r = out[i];
        r.climate = col.climate & 0x7F, r.window = col.climate >> 7;
        // Lava (D-H10): neighbouring regions of a row share a level, so lakes run through many of them. Only well inside
        // the belt, where nothing above cuts the lake off.
        const i64 cy = static_cast<i64>(std::floor(r.q.y)), b = belt_.lakeBlock;
        const u64 h = hash3(floorDiv(cx, b), cy, floorDiv(cz, b), static_cast<u64>(seed_) ^ 0x1A7Aull);
        const float level = static_cast<float>(std::floor((static_cast<double>(cy) + 0.35 + 0.3 * hashToFloat(h)) * regionSize_.y));
        r.lavaOk = !r.window && !col.dry && (!belt_.enabled || level < col.beltTop - 250.0f);
        r.lavaFactor = hashToFloat(hashCombine(h, 1)) < belt_.lakeShare ? belt_.lakeRich : belt_.lakePoor;
        if (r.lavaOk && underground_[regionBiome(r, belt_.layer, 0, -1)].liquid != AIR) r.lavaY = level, r.pool = lavaDefault_;
        if (!pools_.enabled || r.window || col.dry) continue;
        // Water (D-H14): well below the ground (entrances reach 45 m down) and well above the lava.
        const i64 w = pools_.block;
        const u64 g = hash3(floorDiv(cx, w), cy, floorDiv(cz, w), static_cast<u64>(seed_) ^ 0x3A7E4ull);
        const float at = static_cast<float>(std::floor((static_cast<double>(cy) + 0.3 + 0.4 * hashToFloat(g)) * regionSize_.y));
        if (at > col.low - pools_.depth || (belt_.enabled && at < col.beltTop + pools_.aboveBelt)) continue;
        if (hashToFloat(hashCombine(g, 1)) < pools_.share * pools_.climate[r.climate] && hashToFloat(hashCombine(r.hash, 0x3A7E)) < pools_.chance)
            r.lavaY = at, r.pool = pools_.water, r.look = lakeLook(hashCombine(g, 2));
    }
    return n;
}

int WorldGenerator::roomCandidates(int grid, dvec3 lo, dvec3 hi, CaveRegion* out, int maxOut) const {
    return cellCandidates(lo, hi, roomSize_[grid], roomJitter_, dvec3(roomSize_[grid].x * roomWarp_ * 1.45 + 5.0), roomSeed(grid), out, maxOut);
}

// Room that owns a position: borders wander, form tongues and fray over a few voxels, so rock and growth interlock.
const WorldGenerator::CaveRegion& WorldGenerator::nearestRoom(int grid, const CaveRegion* cand, int n, dvec3 p) const {
    if (n <= 1) return cand[0];
    const i64vec3 v(glm::floor(p));
    const vec3 q(dvec3(v.x & 0xFFFFF, v.y & 0xFFFFF, v.z & 0xFFFFF));
    const float amp = static_cast<float>(roomSize_[grid].x) * roomWarp_, f = 5.0f / static_cast<float>(roomSize_[grid].x);
    const float tongue = 0.45f * amp * valueNoise3(q * vec3(0.06f, 0.03f, 0.06f), 0x4004) + 9.0f * (hashToFloat(hash3(v.x, v.y, v.z, 0x4005)) - 0.5f);
    const vec3 warp = vec3(valueNoise3(q * f, 0x4001), 0.7f * valueNoise3(q * f, 0x4002), valueNoise3(q * f, 0x4003)) * amp + vec3(tongue);
    const dvec3 w = (p + dvec3(warp)) / roomSize_[grid];
    int best = 0;
    double bestD = 1e300;
    for (int i = 0; i < n; ++i) {
        const dvec3 d = cand[i].q - w;
        const double d2 = glm::dot(d, d);
        if (d2 < bestD || (d2 == bestD && cand[i].hash < cand[best].hash)) bestD = d2, best = i;
    }
    return cand[best];
}

const CaveRoom& WorldGenerator::roomOf(const UndergroundBiome& u, u64 hash) const {
    float total = 0.0f;
    for (const CaveRoom& r : u.rooms) total += r.weight;
    float v = hashToFloat(hashCombine(hash, 0x4007)) * total;
    for (const CaveRoom& r : u.rooms) {
        if (v < r.weight) return r;
        v -= r.weight;
    }
    return u.rooms.back();
}

const CaveRoom* WorldGenerator::caveRoomAt(dvec3 p, dvec3* center) const {
    const int b = undergroundBiomeAt(p);
    if (b < 0) return nullptr;
    CaveRegion cand[MAX_REGION_CANDIDATES];
    const int grid = underground_[b].roomGrid;
    const CaveRegion& r = nearestRoom(grid, cand, roomCandidates(grid, p, p, cand, MAX_REGION_CANDIDATES), p);
    if (center) *center = r.q * roomSize_[grid];
    return &roomOf(underground_[b], r.hash);
}

int WorldGenerator::undergroundBiomeAt(dvec3 p) const {
    const ClimateInfo c = climateAt(p.x, p.z, false);
    const float depth = c.caveGround - static_cast<float>(p.y);
    if (depth <= caveMinDepth_) return -1;
    CaveRegion cand[MAX_REGION_CANDIDATES];
    const int n = regionCandidates(p, p, cand, MAX_REGION_CANDIDATES);
    const float ua = nUgA_.point3D(p.x, p.y, p.z), ub = nUgB_.point3D(p.x, p.y, p.z), uc = nUgC_.point3D(p.x, p.y, p.z);
    return cavePick(cand, n, p, ua, ub, uc, depth, c.surfaceBiome).biome; // same biome as chunk generation
}

int WorldGenerator::caveLayerAt(dvec3 p) const {
    const ClimateInfo c = climateAt(p.x, p.z, false);
    const float depth = c.caveGround - static_cast<float>(p.y);
    if (depth <= caveMinDepth_) return -1;
    return caveShape(layerDepth(depth * voxelSize_, beltAt(p.x, p.z)) + nUgC_.point3D(p.x, p.y, p.z) * layerWarp_).layer;
}

void WorldGenerator::sampleRockCaves(int count, const double* x, const double* y, const double* z, const float* surfaceHeight,
                                     const BiomeId* surfaceBiome, CaveSample* out, const float* waterLevel) const {
    thread_local std::vector<float> ch, cl, ta, tb, ua, ub, uc;
    for (auto* v : {&ch, &cl, &ta, &tb, &ua, &ub, &uc}) v->resize(count);
    nCheese_.positions3D(ch.data(), count, x, y, z);
    nCheeseLarge_.positions3D(cl.data(), count, x, y, z);
    nTunnelA_.positions3D(ta.data(), count, x, y, z);
    nTunnelB_.positions3D(tb.data(), count, x, y, z);
    nUgA_.positions3D(ua.data(), count, x, y, z);
    nUgB_.positions3D(ub.data(), count, x, y, z);
    nUgC_.positions3D(uc.data(), count, x, y, z);
    std::vector<const CaveForm*> forms;
    if (count > 0) {
        dvec3 lo(x[0], y[0], z[0]), hi = lo;
        for (int i = 1; i < count; ++i) lo = glm::min(lo, dvec3(x[i], y[i], z[i])), hi = glm::max(hi, dvec3(x[i], y[i], z[i]));
        formsNear(lo, hi, forms);
    }
    CaveRegion cand[MAX_REGION_CANDIDATES];
    int n = 0, groupEnd = 0;
    for (int i = 0; i < count; ++i) {
        CaveSample& s = out[i];
        const float wy = static_cast<float>(y[i]);
        const float depth = surfaceHeight[i] - wy;
        if (depth <= 0.0f) {
            s.state = wy < (waterLevel ? waterLevel[i] : seaLevel_) ? CaveSample::OPEN_WATER : CaveSample::OPEN_AIR;
            s.underground = 0;
            continue;
        }
        const dvec3 p(x[i], y[i], z[i]);
        if (i >= groupEnd) { // neighbouring points share their candidates
            dvec3 lo = p, hi = p;
            for (groupEnd = i + 1; groupEnd < count; ++groupEnd) {
                const dvec3 q(x[groupEnd], y[groupEnd], z[groupEnd]);
                if (glm::any(glm::greaterThan(glm::abs(q - p), dvec3(120.0)))) break;
                lo = glm::min(lo, q), hi = glm::max(hi, q);
            }
            n = regionCandidates(lo, hi, cand, MAX_REGION_CANDIDATES);
        }
        const CavePick k = cavePick(cand, n, p, ua[i], ub[i], uc[i], depth, surfaceBiome[i]);
        const UndergroundBiome& u = underground_[k.biome];
        s.underground = static_cast<u8>(k.biome);
        s.state = CaveSample::ROCK;
        const bool brook = inBrook(forms, p);
        if (const int passage = brook ? 0 : lakePassage(forms.data(), forms.size(), k, p); passage != 0)
            s.state = passage > 0 ? CaveSample::AIR : CaveSample::ROCK;
        else if (caveCarved(ch[i], cl[i], ta[i], tb[i], depth, k.shape, u, formField(forms.data(), forms.size(), p)))
            s.state = (k.liquid != AIR && wy < k.liquidY) || inLavaStream(forms, p) ? CaveSample::LIQUID : CaveSample::AIR;
    }
}

// ------------------------------------------------------------------------------------------
// Chunk generation
// ------------------------------------------------------------------------------------------

void WorldGenerator::sampleCaveNoise(CaveNoise& c, i64vec3 origin, int step, float maxDepthM) const {
    constexpr int CN = CaveNoise::CN, UN = CaveNoise::UN;
    c.origin = origin;
    c.step = step;
    c.memoKey = ~0ull;
    nCheese_.grid3D(c.cheese.data(), origin.x, origin.y, origin.z, CN, 2 * step);
    nTunnelA_.grid3D(c.tunA.data(), origin.x, origin.y, origin.z, CN, 2 * step);
    nTunnelB_.grid3D(c.tunB.data(), origin.x, origin.y, origin.z, CN, 2 * step);
    c.large = maxDepthM + layerWarp_ * 1.1f >= largeFromM_;
    c.deep = belt_.enabled && maxDepthM > belt_.fixed;
    if (c.large) nCheeseLarge_.grid3D(c.cheeseLarge.data(), origin.x, origin.y, origin.z, CN, 2 * step);
    nUgA_.grid3D(c.ugA.data(), origin.x, origin.y, origin.z, UN, 8 * step);
    nUgB_.grid3D(c.ugB.data(), origin.x, origin.y, origin.z, UN, 8 * step);
    nUgC_.grid3D(c.ugC.data(), origin.x, origin.y, origin.z, UN, 8 * step);
    // Placed forms (D-H6) on the lattice of the cave shape.
    thread_local std::vector<const CaveForm*> forms;
    formsNear(dvec3(origin), dvec3(origin) + dvec3(CHUNK_SIZE * step), forms);
    c.forms = false;
    c.streamCount = 0, c.linkCount = 0;
    for (const CaveForm* f : forms) {
        if ((f->type == CaveForm::Type::Gallery || f->type == CaveForm::Type::Spiral) && c.linkCount < static_cast<int>(c.links.size())) c.links[c.linkCount++] = f;
        if (f->stream && c.streamCount < static_cast<int>(c.streams.size())) c.streams[c.streamCount++] = f;
    }
    if (!forms.empty())
    {
        // Every second lattice point first; the points between them only where a wall can be near, else interpolated.
        constexpr int C = (CN + 1) / 2;
        const float far = 7.0f + 5.0f * static_cast<float>(step);
        auto eval = [&](int x, int y, int z) {
            const vec2 f = formField(forms.data(), forms.size(), dvec3(origin) + dvec3(x, y, z) * static_cast<double>(2 * step));
            const int i = x + y * CN + z * CN * CN;
            c.formAir[i] = f.x, c.formSolid[i] = f.y;
            c.forms = c.forms || f.x > -20.0f || f.y > -8.0f;
        };
        for (int z = 0; z < CN; z += 2)
            for (int y = 0; y < CN; y += 2)
                for (int x = 0; x < CN; x += 2) eval(x, y, z);
        for (int z = 0; z < CN; ++z)
            for (int y = 0; y < CN; ++y)
                for (int x = (y | z) & 1 ? 0 : 1; x < CN; x += (y | z) & 1 ? 1 : 2) {
                    const int cx = std::min(x / 2, C - 2) * 2, cy = std::min(y / 2, C - 2) * 2, cz = std::min(z / 2, C - 2) * 2;
                    float airLo = 1e9f, airHi = -1e9f, solidLo = 1e9f, solidHi = -1e9f, air = 0.0f, solid = 0.0f;
                    for (int k = 0; k < 8; ++k) {
                        const int dx = k & 1, dy = k >> 1 & 1, dz = k >> 2, j = cx + 2 * dx + (cy + 2 * dy) * CN + (cz + 2 * dz) * CN * CN;
                        const float w = std::abs(1.0f - dx - 0.5f * (x - cx)) * std::abs(1.0f - dy - 0.5f * (y - cy)) * std::abs(1.0f - dz - 0.5f * (z - cz));
                        airLo = std::min(airLo, c.formAir[j]), airHi = std::max(airHi, c.formAir[j]), air += w * c.formAir[j];
                        solidLo = std::min(solidLo, c.formSolid[j]), solidHi = std::max(solidHi, c.formSolid[j]), solid += w * c.formSolid[j];
                    }
                    if ((airLo > far || airHi < -far) && (solidLo > far || solidHi < -far)) {
                        const int i = x + y * CN + z * CN * CN;
                        c.formAir[i] = air, c.formSolid[i] = solid;
                    } else eval(x, y, z);
                }
    }
    // Regions that can own a voxel of this chunk, and the owner of each lattice point (exact warp there); voxels
    // between lattice points that agree take that owner without a search (carveCave).
    const dvec3 lo(origin);
    c.regionCount = regionCandidates(lo, lo + dvec3(CHUNK_SIZE * step), c.regions.data(), MAX_REGION_CANDIDATES);
    for (int z = 0; z < UN; ++z)
        for (int y = 0; y < UN; ++y)
            for (int x = 0; x < UN; ++x) {
                const int i = x + y * UN + z * UN * UN;
                const dvec3 p = lo + dvec3(x, y, z) * static_cast<double>(8 * step);
                const vec3 warp(c.ugA[i], 0.5f * c.ugC[i], c.ugB[i]);
                c.regionAt[i] = static_cast<u8>(&nearestRegion(c.regions.data(), c.regionCount, p, warp) - c.regions.data());
            }
    constexpr int UC = UN - 1;
    for (int z = 0; z < UC; ++z)
        for (int y = 0; y < UC; ++y)
            for (int x = 0; x < UC; ++x) {
                const int i0 = x + y * UN + z * UN * UN;
                u8 owner = c.regionAt[i0];
                for (int k = 1; k < 8; ++k)
                    if (c.regionAt[i0 + (k & 1) + ((k >> 1) & 1) * UN + (k >> 2) * UN * UN] != owner) owner = 0xFF;
                c.cellOwner[x + y * UC + z * UC * UC] = owner;
            }
}

// Material of a visible rock voxel: the layer it lies in, then the patterns of the room on top of each other.
MaterialId WorldGenerator::rockFace(const CaveRoom& r, MaterialId base, int face, i64vec3 p, double roomY) const {
    const vec3 q(dvec3(p.x & 0xFFFFF, p.y & 0xFFFFF, p.z & 0xFFFFF)); // noise needs small coordinates
    if (!r.rock.layers.empty() && face != 1) {
        const float warp = 14.0f * valueNoise3(q * 0.012f, 0x7A11);
        const i64 band = static_cast<i64>(std::floor((static_cast<float>(p.y) + warp) / r.rock.thickness));
        base = r.rock.layers[hash2(band, 0, 0x57A7B) % r.rock.layers.size()];
    }
    for (size_t i = 0; i < r.rock.patches.size(); ++i) {
        const CaveRock::Patch& e = r.rock.patches[i];
        if (!(e.faces & face)) continue;
        using P = CaveRock::Patch::Pattern;
        auto noise = [&](vec3 at) { return 0.7f * valueNoise3(at * e.scale, 0x9A7C + i) + 0.3f * valueNoise3(at * (e.scale * 4.3f), 0x9A8C + i); };
        switch (e.pattern) {
        case P::Spots:
            if (noise(q) > e.threshold) base = e.material;
            break;
        case P::Streak: // stretched along the fall line, frayed at the edges
            if (noise(vec3(q.x, q.y * 0.1f, q.z)) + 0.12f * valueNoise3(q * 0.6f, 0x9AAC + i) > e.threshold) base = e.material;
            break;
        case P::Vein: {
            const float v = noise(q);
            if (std::abs(v) >= 2.0f * e.threshold) break; // veins swell, thin out and break off
            const float width = 2.2f * valueNoise3(q * (e.scale * 1.3f), 0x9A9C + i) - 0.35f;
            if (std::abs(v) < e.threshold * std::min(width, 2.0f)) base = e.material;
            break;
        }
        case P::Speckle: { // dots of `scale` size, in loose swarms
            const i64vec3 c(glm::floor(q * std::min(e.scale, 1.0f)));
            const float swarm = 1.0f + valueNoise3(q * 0.05f, 0x9ABC + i);
            if (hashToFloat(hash3(c.x, c.y, c.z, 0x9ACC + i)) < e.threshold * swarm) base = e.material;
            break;
        }
        case P::Cracks:
        case P::Pebbles: {
            const vec3 g = q * e.scale;
            const i64vec3 c(glm::floor(g));
            float d1 = 1e9f, d2 = 1e9f;
            u64 owner = 0;
            for (i64 dz = -1; dz <= 1; ++dz)
                for (i64 dy = -1; dy <= 1; ++dy)
                    for (i64 dx = -1; dx <= 1; ++dx) {
                        const u64 h = hash3(c.x + dx, c.y + dy, c.z + dz, 0x9ADC + i);
                        const vec3 f = vec3(dvec3(c)) + vec3(dx, dy, dz) + vec3(h & 1023, h >> 10 & 1023, h >> 20 & 1023) / 1023.0f - g;
                        const float d = glm::dot(f, f);
                        if (d < d1) d2 = d1, d1 = d, owner = h;
                        else if (d < d2) d2 = d;
                    }
            const float border = std::sqrt(d2) - std::sqrt(d1);
            if (e.pattern == P::Cracks ? border < e.threshold : border > 0.16f && hashToFloat(hashCombine(owner, 9)) < e.threshold) base = e.material;
            break;
        }
        case P::Band: {
            const float y = static_cast<float>(static_cast<double>(p.y) - roomY) + 2.5f * valueNoise3(q * 0.09f, 0x9AEC + i);
            if (y > e.level.x && y < e.level.y && (e.threshold >= 1.0f || valueNoise3(q * vec3(0.05f, 0.5f, 0.05f), 0x9AFC + i) < 2.0f * e.threshold - 1.0f))
                base = e.material;
            break;
        }
        }
    }
    return base;
}

void WorldGenerator::openChunkFaces(const u8* ug, i64vec3 origin, const CaveNoise& c, const Column& col, std::vector<std::pair<int, u8>>& out) const {
    constexpr int N = CHUNK_SIZE, CN = CaveNoise::CN, UN = CaveNoise::UN;
    out.clear();
    // Loosest threshold and widest tunnel of any layer and biome, to rule out most of the faces by their lattice.
    float loose = 1e9f, wide = 0.0f, bias = 0.0f;
    for (const CaveLayer& l : caveLayers_) loose = std::min(loose, l.threshold), wide = std::max(wide, l.tunnel);
    for (const UndergroundBiome& u : underground_) bias = std::max(bias, u.caveBias);
    loose += cheeseThreshold_ - bias - 0.12f;
    wide = wide * tunnelWidth_ + 0.03f;
    const int stride[3] = {1, CN, CN * CN};
    for (int axis = 0; axis < 3; ++axis)
        for (int side = 0; side < 2; ++side) {
            const int a = (axis + 1) % 3, b = (axis + 2) % 3;
            const int plane = side ? (CN - 1) * stride[axis] : 0;
            for (int j = 0; j < CN - 1; ++j)
                for (int i = 0; i < CN - 1; ++i) {
                    float form = -1e9f, cheese = -1e9f, aLo = 1e9f, aHi = -1e9f, bLo = 1e9f, bHi = -1e9f;
                    for (int k = 0; k < 4; ++k) {
                        const int n = plane + (i + (k & 1)) * stride[a] + (j + (k >> 1)) * stride[b];
                        cheese = std::max(cheese, c.large ? std::max(c.cheese[n], c.cheeseLarge[n]) * 1.42f : c.cheese[n]);
                        if (c.forms) form = std::max(form, c.formAir[n]);
                        aLo = std::min(aLo, c.tunA[n]), aHi = std::max(aHi, c.tunA[n]);
                        bLo = std::min(bLo, c.tunB[n]), bHi = std::max(bHi, c.tunB[n]);
                    }
                    if (form < -8.0f && cheese < loose && (aLo > wide || aHi < -wide || bLo > wide || bHi < -wide)) continue;
                    for (int k = 0; k < 4; ++k) {
                        ivec3 v;
                        v[axis] = side ? N - 1 : 0, v[a] = 2 * i + (k & 1), v[b] = 2 * j + (k >> 1);
                        const int vi = voxelIndex(v.x, v.y, v.z);
                        if (ug[vi] == 0xFF) continue;
                        ivec3 o = v; // the neighbour, half a lattice cell outside: extrapolated
                        o[axis] += side ? 1 : -1;
                        const vec3 f = (vec3(o) + 0.5f) / 2.0f, g = (vec3(o) + 0.5f) / 8.0f;
                        auto noise = [&](const std::array<float, CN * CN * CN>& n) { return caves_detail::lerp3(n.data(), CN, f.x, f.y, f.z); };
                        const float depth = col.caveGround(v.x + v.z * N) - (static_cast<float>(origin.y) + (static_cast<float>(o.y) + 0.5f) * c.step);
                        const vec2 belt = c.deep ? beltAt(static_cast<double>(origin.x) + (o.x + 0.5) * c.step, static_cast<double>(origin.z) + (o.z + 0.5) * c.step) : vec2(0.0f);
                        const CaveShape s = caveShape(layerDepth(depth * voxelSize_, belt) + caves_detail::lerp3(c.ugC.data(), UN, g.x, g.y, g.z) * layerWarp_);
                        if (caveCarved(noise(c.cheese), c.large ? noise(c.cheeseLarge) : 0.0f, noise(c.tunA), noise(c.tunB), depth, s, underground_[ug[vi]],
                                       c.forms ? vec2(noise(c.formAir), noise(c.formSolid)) : vec2(-24.0f)))
                            out.push_back({vi, static_cast<u8>(1 << (axis * 2 + side))});
                    }
                }
        }
}

bool WorldGenerator::paintCaves(MaterialId* ws, u8* ug, int level, i64vec3 origin, const CaveNoise& c, const Column& col) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    bool air = false;
    auto isAir = [&](int x, int y, int z) { // open: air, or the clear water of a lake (D-H14)
        const MaterialId m = ws[voxelIndex(x, y, z)];
        return m == AIR || (m == pools_.water && m != AIR);
    };
    CaveRegion rooms[2][MAX_REGION_CANDIDATES];
    int roomCount[2] = {0, 0};
    const CaveRoom* last = nullptr; // neighbouring voxels mostly share room and biome
    u64 lastRoom = 0;
    int lastBiome = -1;
    thread_local std::array<u8, N * N * N> biomes; // `ug` as it was carved
    std::copy(ug, ug + N * N * N, biomes.begin());
    int mixed = -1; // several biomes in this chunk?
    auto paint = [&](int x, int y, int z, bool above, bool below) {
        MaterialId& m = ws[voxelIndex(x, y, z)];
        if (pools_.enabled && m == pools_.ice) return; // on a frozen lake
        const i64vec3 p = origin + i64vec3(x, y, z) * static_cast<i64>(step);
        int biome = biomes[voxelIndex(x, y, z)];
        if (mixed < 0) {
            mixed = 0;
            for (const u8 b : biomes)
                if (b != 0xFF && b != biome) mixed = 1;
        }
        if (mixed) { // regions meet in tongues and grains, not along a knife cut
            const vec3 q(dvec3(p.x & 0xFFFFF, p.y & 0xFFFFF, p.z & 0xFFFFF));
            const float o = (13.0f * valueNoise3(q * vec3(0.08f, 0.04f, 0.08f), 0x4014) + 5.0f * (hashToFloat(hash3(p.x, p.y, p.z, 0x4015)) - 0.5f)) / static_cast<float>(step);
            const int i = static_cast<int>(std::floor(o + 0.5f));
            const u8 b = biomes[voxelIndex(std::clamp(x + i, 0, N - 1), std::clamp(y + i / 2, 0, N - 1), std::clamp(z - i, 0, N - 1))];
            if (b != 0xFF) biome = b;
        }
        const int grid = underground_[biome].roomGrid;
        if (roomCount[grid] == 0)
            roomCount[grid] = roomCandidates(grid, dvec3(origin), dvec3(origin + static_cast<i64>(N * step)), rooms[grid], MAX_REGION_CANDIDATES);
        const CaveRegion& cell = nearestRoom(grid, rooms[grid], roomCount[grid], dvec3(p));
        if (!last || cell.hash != lastRoom || biome != lastBiome) last = &roomOf(underground_[biome], cell.hash), lastRoom = cell.hash, lastBiome = biome;
        const MaterialId own = above ? last->floor : below ? last->ceiling : last->wall;
        m = rockFace(*last, own != AIR ? own : m, above ? 1 : below ? 4 : 2, p, cell.q.y * roomSize_[grid].y);
        if (genesis_.enabled && c.linkCount > 0) m = genesisFace(c.links.data(), c.linkCount, dvec3(p) + 0.5, above, below, m);
        // Shores of lava (D-H10): glowing right at the melt, then glassy.
        float rise = 1e9f; // voxels above the lava
        // Lake beds and shores (D-H14).
        if (pools_.enabled) {
            float below = -1e9f; // voxels below the level of the lake here
            size_t look = 0;
            double best = 1e300;
            for (int i = 0; i < c.regionCount; ++i) {
                const dvec3 d = c.regions[i].q - dvec3(p) / regionSize_;
                if (const double d2 = glm::dot(d, d); d2 < best) best = d2, below = c.regions[i].pool == pools_.water ? c.regions[i].lavaY - static_cast<float>(p.y) : -1e9f, look = c.regions[i].look;
            }
            const vec3 q(dvec3(p.x & 0xFFFFF, p.y & 0xFFFFF, p.z & 0xFFFFF));
            const float n = valueNoise3(q * 0.045f, 0x3A7F);
            if (above && below > -3.0f - 4.0f * n && below < 1e8f) {
                const bool deep = below > 5.0f + 4.0f * n;
                m = pools_.looks[look].bed[(deep ? 0 : 2) + (valueNoise3(q * 0.11f, 0x3A80) > 0.2f ? 1 : 0)];
            }
        }
        if (underground_[biome].liquid != AIR) {
            double best = 1e300;
            for (int i = 0; i < c.regionCount; ++i) {
                const dvec3 d = c.regions[i].q - dvec3(p) / regionSize_;
                if (const double d2 = glm::dot(d, d); c.regions[i].lavaY > -1e29f && c.regions[i].pool != pools_.water && d2 < best) best = d2, rise = static_cast<float>(p.y) - c.regions[i].lavaY;
            }
            if (rise < -6.0f) rise = 1e9f;
        }
        for (int i = 0; i < c.streamCount; ++i)
            if (const float d = -lavaStream(*c.streams[i], dvec3(p) + 0.5); d < 12.0f && c.streams[i]->type != CaveForm::Type::LavaTube) {
                if (above && d < 5.0f && c.streams[i]->type == CaveForm::Type::Canyon) m = pools_.looks[0].bed[valueNoise3(vec3(dvec3(p.x & 0xFFFFF, p.y & 0xFFFFF, p.z & 0xFFFFF)) * 0.11f, 0x3A80) > 0.2f ? 3 : 2];
            } else if (d < 12.0f) rise = std::min(rise, d);
        if (rise < 16.0f) {
            const vec3 q(dvec3(p.x & 0xFFFFF, p.y & 0xFFFFF, p.z & 0xFFFFF));
            const float n = valueNoise3(q * 0.11f, 0x1A7B);
            // Glowing only right beside the melt (seen inside this chunk).
            bool hot = false;
            const int reach = std::max(static_cast<int>(2.4f + 2.0f * n) / step, 1);
            for (int k = 0; k < 8 && !hot; ++k)
                for (int d = 1; d <= reach && !hot; ++d)
                    for (int dy = 0; dy >= -2 && !hot; --dy) {
                        const ivec3 q2(x + d * ((k + 1) % 4 == 3 ? 0 : k < 2 || k == 6 || k == 7 ? 1 : -1), y + dy, z + d * (k % 4 == 0 ? 0 : k < 4 ? 1 : -1));
                        hot = glm::all(glm::greaterThanEqual(q2, ivec3(0))) && glm::all(glm::lessThan(q2, ivec3(N))) && mats_.isLava(ws[voxelIndex(q2.x, q2.y, q2.z)]);
                    }
            if (hot) m = magmaRock_;
            else if (rise < 9.0f + 8.0f * n) m = obsidian_;
        }
    };
    // Faces towards the next chunk: only what no air inside this chunk paints below.
    thread_local std::vector<std::pair<int, u8>> open;
    openChunkFaces(ug, origin, c, col, open);
    std::sort(open.begin(), open.end());
    for (size_t i = 0; i < open.size();) {
        const int vi = open[i].first;
        u8 dirs = 0;
        for (; i < open.size() && open[i].first == vi; ++i) dirs |= open[i].second;
        const int x = vi % N, y = vi / N % N, z = vi / (N * N);
        if (ws[vi] == AIR || mats_.isLiquid(ws[vi])) continue;
        const bool above = (dirs & 8) || (y + 1 < N && isAir(x, y + 1, z)), below = (dirs & 4) || (y > 0 && isAir(x, y - 1, z));
        paint(x, y, z, above, below);
        ug[vi] = 0xFF; // done
    }
    for (int z = 0; z < N; ++z)
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                const int vi = voxelIndex(x, y, z);
                if (ws[vi] == AIR) {
                    air = air || ug[vi] != 0xFF;
                    continue;
                }
                if (ug[vi] == 0xFF) continue;
                if (mats_.isLiquid(ws[vi])) continue;
                const bool airAbove = y + 1 < N && isAir(x, y + 1, z);
                const bool airBelow = y > 0 && isAir(x, y - 1, z);
                const bool airSide = (x > 0 && isAir(x - 1, y, z)) || (x + 1 < N && isAir(x + 1, y, z)) ||
                                     (z > 0 && isAir(x, y, z - 1)) || (z + 1 < N && isAir(x, y, z + 1));
                if (!airAbove && !airBelow && !airSide) continue;
                paint(x, y, z, airAbove, airBelow);
            }
    return air;
}

} // namespace vox
