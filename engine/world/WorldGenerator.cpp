#include "world/WorldGenerator.hpp"
#include "world/CavesInline.hpp"
#include "world/WindthrowInline.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <future>
#include <nlohmann/json.hpp>
#include <numbers>
#include <stdexcept>

namespace vox {

namespace {

constexpr float PI = std::numbers::pi_v<float>;
constexpr size_t COLUMN_CACHE_SIZE = 6144;

float smoothstep(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
float membership(float v, vec2 range, float blend) {
    return smoothstep(range.x - blend, range.x + blend, v) * (1.0f - smoothstep(range.y - blend, range.y + blend, v));
}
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
u64 columnKey(int level, i64 cx, i64 cz) {
    return hash3(cx, level, cz, 0xC0111);
}
u64 cellKey(int type, i64 cx, i64 cz) { return hash3(cx, type, cz, 0x5E771E); }

// Rotate a model-space XZ offset into world space (90° steps).
ivec2 rotateXZ(int x, int z, int r) {
    switch (r & 3) {
    case 0: return {x, z};
    case 1: return {-z, x};
    case 2: return {-x, -z};
    default: return {z, -x};
    }
}
ivec2 inverseRotateXZ(int x, int z, int r) { return rotateXZ(x, z, (4 - (r & 3)) & 3); }

double distToSegment(dvec2 p, dvec2 a, dvec2 b) {
    const dvec2 ab = b - a;
    const double t = std::clamp(glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1e-9), 0.0, 1.0);
    return glm::length(p - (a + ab * t));
}

const char* const VILLAGE_NAMES[] = {"Eichenhain", "Mühlbach",  "Rotfurt",    "Lindenau",  "Hirschtal",
                                     "Wolfsried",  "Birkenhof", "Steinbrunn", "Falkenweil", "Moosgrund",
                                     "Erlengrund", "Kalterbach", "Sonnfeld",   "Weidenrode", "Ahornbühl"};

// Planet maps take ~2 s to build: keep one per (parameters, seed) while any generator uses it, so that reloading
// worldgen.json for other settings (console "set worldgen.*", hot reload) does not rebuild it.
std::shared_ptr<const PlanetMap> sharedPlanet(const nlohmann::json& def, int seed) {
    static std::mutex mutex;
    static std::unordered_map<std::string, std::weak_ptr<const PlanetMap>> cache;
    const std::string key = def.dump() + "#" + std::to_string(seed);
    std::lock_guard lock(mutex);
    if (auto it = cache.find(key); it != cache.end())
        if (auto p = it->second.lock()) return p;
    auto p = std::make_shared<const PlanetMap>(def, seed);
    cache[key] = p;
    return p;
}

} // namespace

WorldGenerator::WorldGenerator(const nlohmann::json& wg, const nlohmann::json& biomes, const nlohmann::json& caves,
                               const nlohmann::json& underwater, const MaterialRegistry& materials, const StructureLibrary& structures, float voxelSize,
                               int levels)
    : mats_(materials), structures_(structures), voxelSize_(voxelSize), levels_(levels) {
    const float toVox = 1.0f / voxelSize;
    seed_ = wg.value("seed", 1337);
    float sandShareConfig = 0.18f;
    sandScale_ = 350.0f * toVox;

    const auto& t = wg.at("terrain");
    seaLevel_ = t.value("seaLevel", 0.0f) * toVox;
    baseHeight_ = t.value("baseHeight", 7.0f) * toVox;
    continentalAmp_ = t.value("continentalAmplitude", 12.0f) * toVox;
    hillAmp_ = t.value("hillAmplitude", 12.0f) * toVox;
    mountainAmp_ = t.value("mountainAmplitude", 160.0f) * toVox;
    detailAmp_ = t.value("detailAmplitude", 0.5f) * toVox;
    mountainStart_ = t.value("mountainStart", 0.15f);
    mountainEnd_ = t.value("mountainEnd", 0.6f);
    riverWidth_ = t.value("riverWidth", 0.025f);
    riverValley_ = t.value("riverValley", 0.11f);
    riverDepth_ = t.value("riverDepth", 2.0f) * toVox;
    cliffSlope_ = t.value("cliffSlope", 1.5f);
    oceanDepthScale_ = t.value("oceanDepthScale", 1.0f);


    // On the planet map the climate zones come from the map; the local noise fields that pick biomes and mountain
    // groups get longer wavelengths (planet.localNoise: factor on the frequency), so biomes form landscapes of
    // several kilometres instead of a patchwork (D-G20).
    nlohmann::json n = wg.at("noise");
    if (wg.contains("planet") && wg["planet"].value("enabled", false) && wg["planet"].contains("localNoise"))
        for (const auto& [name, f] : wg["planet"]["localNoise"].items())
            if (n.contains(name) && n[name].contains("frequency"))
                n[name]["frequency"] = n[name]["frequency"].get<double>() * f.get<double>();
    auto noise = [&](const char* name) { return NoiseField(n.at(name), seed_, voxelSize); };
    nCont_ = noise("continental");
    nHills_ = noise("hills");
    nMountMask_ = noise("mountainMask");
    nMount_ = noise("mountains");
    nRiver_ = noise("river");
    nTemp_ = noise("temperature");
    nHumid_ = noise("humidity");
    nDetail_ = noise("detail");
    nStrata_ = noise("strata");
    nTrail_ = noise("trails");
    nOldPath_ = noise("oldPaths");
    nMud_ = noise("mud");
    nGroundMask_ = noise("groundMask");
    // Upland relief (D-G24), only with the planet map.
    if (wg.contains("planet") && wg["planet"].value("enabled", false) && wg["planet"].contains("relief")) {
        const auto& rl = wg["planet"]["relief"];
        relief_.enabled = rl.value("enabled", true);
        auto v2 = [&](const char* k, vec2 d) { return rl.contains(k) ? vec2(rl[k][0].get<float>(), rl[k][1].get<float>()) : d; };
        relief_.amplitude = v2("amplitude", relief_.amplitude);
        relief_.power = rl.value("power", relief_.power);
        relief_.ruggedElevation = v2("ruggedElevation", relief_.ruggedElevation);
        relief_.elevationWeight = rl.value("elevationWeight", relief_.elevationWeight);
        relief_.upland = rl.value("upland", relief_.upland);
        relief_.uplandRange = v2("uplandRange", relief_.uplandRange);
        relief_.valleyFloor = v2("valleyFloor", relief_.valleyFloor);
        relief_.ridgeShare = v2("ridgeShare", relief_.ridgeShare);
        relief_.noiseRange = rl.value("noiseRange", relief_.noiseRange);
        relief_.mean = rl.value("mean", relief_.mean);
        relief_.coastFade = v2("coastFade", relief_.coastFade);
        relief_.oldMountains = rl.value("oldMountains", relief_.oldMountains);
        if (rl.contains("troughs")) {
            const auto& tr = rl["troughs"];
            relief_.troughDepth = tr.value("depth", 0.0f);
            relief_.troughScale = tr.value("scale", relief_.troughScale);
            relief_.troughShare = tr.value("threshold", relief_.troughShare);
            relief_.troughWidth = tr.value("width", relief_.troughWidth);
            relief_.troughRugged = readRange(tr, "ruggedness", relief_.troughRugged);
        }
        if (relief_.enabled) {
            nMassif_ = noise("massif");
            nRidge_ = noise("massifRidge");
            nUpland_ = noise("upland");
            if (n.contains("towers")) nTower_ = noise("towers");
        }
    }
    // Planet map (A3, D-G19): base elevation of the whole planet; world (0, 0) in the middle of the start cell.
    if (wg.contains("planet") && wg["planet"].value("enabled", false)) {
        planet_ = sharedPlanet(wg["planet"], seed_);
        contFloor_ = wg["planet"].value("continentalFloor", -0.1f);
        contScale_ = wg["planet"].value("continentalScale", 1.0f);
        const ivec2 sc = planet_->startCell();
        const double cm = planet_->cellMeters();
        planetOrigin_ = dvec2((sc.x + 0.5) * cm, (sc.y + 0.5) * cm);
        // World -z is north: planet z grows towards the north pole in the first quarter of the meridian.
        planetNorth_ = planet_->latitudeOfRow(sc.y + 1.0) > planet_->latitudeOfRow(sc.y) ? -1.0 : 1.0;
        climateDatum_ = std::max(planet_->elevationAt(planetOrigin_.x, planetOrigin_.y) - t.value("baseHeight", 7.0f), 0.0f);
        log::info("World on the planet map: start cell {},{} at {:.1f} deg, ground {:.0f} m, climate datum {:.0f} m", sc.x, sc.y,
                  planet_->latitude(planetOrigin_.y), planet_->elevationAt(planetOrigin_.x, planetOrigin_.y), climateDatum_);
        // Nearest high range (for tests and bookmarks): first cell above 3000 m by distance from the start.
        {
            const int R = static_cast<int>(1500000.0 / cm);
            double bestD = 1e30;
            ivec2 best{0};
            for (int dj = -R; dj <= R; ++dj)
                for (int di = -R; di <= R; ++di) {
                    const double d = static_cast<double>(di) * di + static_cast<double>(dj) * dj;
                    if (d < bestD && planet_->elevation(sc.x + di, sc.y + dj) > 3000.0f) bestD = d, best = ivec2(di, dj);
                }
            if (bestD < 1e29)
                log::info("Nearest range above 3000 m: world x={:.0f} z={:.0f} ({:.0f} km, {:.0f} m)", best.x * cm,
                          planetNorth_ * best.y * cm, std::sqrt(bestD) * cm / 1000.0, planet_->elevation(sc.x + best.x, sc.y + best.y));
        }
    }

    // Regional hydrology (D27): sampled on a coarse grid of the base terrain (no detail, no rivers).
    nlohmann::json hydroDef = wg.value("hydrology", nlohmann::json::object());
    if (!planet_)
        for (const char* key : {"shores", "bogs", "floodplain", "valleys"}) hydroDef.erase(key); // D-G28, D-G30: planet map only
    if (!planet_) hydroDef["breachDepth"] = 0.0f; // the old lowland drains to the sea; keep it as it was
    // Waterfalls on the planet map (D-G24): the upland relief makes most brooks steep, so falls get their own,
    // stricter settings there (hydrology.waterfalls.planet overrides the keys it names).
    if (planet_ && hydroDef.contains("waterfalls") && hydroDef["waterfalls"].contains("planet"))
        hydroDef["waterfalls"].merge_patch(hydroDef["waterfalls"]["planet"]);
    // coarse (D-G25): smooth terrain for the regional water map - no hills, old mountain ridges or detail, which a
    // 128-m grid would only alias into noise.
    auto baseFn = [this](bool coarse) {
        return [this, coarse](float* out, float* datum, float* rain, i64 x0, i64 z0, int n, int step) {
            const size_t N = static_cast<size_t>(n) * n;
            std::vector<float> f[6];
            std::vector<PlanetSample> ps(N);
            const NoiseField* src[6] = {&nCont_, &nHills_, &nMountMask_, &nMount_, &nTemp_, &nHumid_};
            for (int i = 0; i < 6; ++i) {
                f[i].resize(N);
                if (coarse && (i == 1 || i == 3)) continue;
                src[i]->grid2D(f[i].data(), x0, z0, n, n, step);
            }
            if (coarse) std::fill(f[1].begin(), f[1].end(), 0.0f), std::fill(f[3].begin(), f[3].end(), -1.0f);
            planetGrid(ps.data(), x0, z0, n, n, step, false); // terrain only, no landscape types
            for (size_t k = 0; k < N; ++k) {
                float mm;
                Raw r{f[0][k], f[1][k], f[2][k], f[3][k], 0.0f, f[4][k], f[5][k], 0.0f, 0.0f};
                applyPlanet(r, ps[k]);
                out[k] = baseHeight(r, mm);
                datum[k] = std::max(r.planet - baseHeight_, 0.0f);
                if (planet_) rain[k] = std::clamp(ps[k].precip / climPrecipRef_, 0.1f, 3.0f);
                if (mesaParams_.enabled)
                    out[k] = mesaHeight(static_cast<double>(x0 + static_cast<i64>(k % n) * step),
                                        static_cast<double>(z0 + static_cast<i64>(k / n) * step), out[k]);
                if (rockMap_)
                    out[k] = landforms(static_cast<double>(x0 + static_cast<i64>(k % n) * step),
                                       static_cast<double>(z0 + static_cast<i64>(k / n) * step), out[k], r);
                if (kettleMax_ > 0.0f)
                    out[k] += kettles(static_cast<double>(x0 + static_cast<i64>(k % n) * step),
                                      static_cast<double>(z0 + static_cast<i64>(k / n) * step));
                if (!chasms_.sites().empty())
                    out[k] += chasms_.lift(static_cast<double>(x0 + static_cast<i64>(k % n) * step), static_cast<double>(z0 + static_cast<i64>(k / n) * step));
            }
        };
    };
    coarseBase_ = baseFn(true);
    if (planet_ && wg.contains("geology")) loadGeology(wg["geology"], wg["planet"]);
    if (rockMap_ && wg.contains("landforms")) loadLandforms(wg["landforms"]);
    if (rockMap_ && wg.contains("coast")) loadCoast(wg["coast"]);
    // Regional water map (D-G25) only on the planet map: the old world stays as it was.
    if (hydroDef.contains("alpine")) {
        const auto& a = hydroDef["alpine"];
        alpineOn_ = a.value("enabled", true);
        alpineRugged_ = readRange(a, "ruggedness", alpineRugged_);
        alpineWater_.lakes = a.value("lakes", 1.0f), alpineWater_.compact = a.value("compact", 1.0f);
        alpineWater_.breach = a.value("breach", 1.0f), alpineWater_.ponds = a.value("ponds", 1.0f);
        alpineWater_.minRain = a.value("minRain", 1.0f);
    }
    // Water style of the landscape regions (D-G26): read when hydrology tiles are built (land_ is set further below).
    WaterStyleFn waterStyle;
    if (planet_)
        waterStyle = [this](double x, double z) {
            WaterStyle st;
            const LandMix m = land_ ? landscapeAt(x, z) : LandMix{};
            if (m.n) st = WaterStyle{0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 1, 0};
            for (int i = 0; i < m.n; ++i) {
                const WaterStyle& w = landFx_[m.type[i]].water;
                const float k = m.w[i];
                st.lakes += k * w.lakes, st.compact += k * w.compact, st.breach += k * w.breach, st.ponds += k * w.ponds;
                st.streams += k * w.streams, st.springs += k * w.springs, st.wet += k * w.wet, st.silt += k * w.silt;
                st.fen += k * w.fen, st.bog += k * w.bog, st.flood += k * w.flood;
            }
            if (rockMap_) { // rock (D-G32): limestone swallows the streams, granite and clay hold the water
                const LandMix k = rockMix(x, z);
                auto f = [&](float RockType::*v) {
                    float s = 0.0f;
                    for (int i = 0; i < k.n; ++i) s += k.w[i] * rocks_[k.type[i]].*v;
                    return s;
                };
                st.lakes *= f(&RockType::lakes), st.ponds *= f(&RockType::ponds), st.streams *= f(&RockType::streams);
                st.springs *= f(&RockType::springs), st.wet *= f(&RockType::wet), st.bog *= f(&RockType::bog);
                st.erosion = f(&RockType::erosion), st.talus = f(&RockType::talus);
            }
            if (rockMap_ && inMaar(x, z)) st.lakes = 100.0f, st.ponds = 100.0f, st.breach = 0.0f, st.compact = 0.0f, st.minRain = 0.0f; // D-G33
            if (inselbergs_.enabled) // rain runs off the bare rock in sheets, brooks begin at its foot (D-G54)
                if (const Inselberg b = inselbergAt(sampleRaw(x, z, false), x, z); b.q < 1.0f && b.height > 2.0f) st.streams *= 1e4f, st.springs = 0.0f, st.lakes = st.ponds = 0.0f;
            // High mountains (D-G27): lakes fed by snow melt, long and narrow in the troughs, tarns in the cirques.
            if (alpineOn_ && relief_.enabled) {
                const dvec2 p = planetPosition(x, z) + shoreWarp(x, z);
                const float a = smoothstep(alpineRugged_.x, alpineRugged_.y, ruggedness(planet_->elevationAt(p.x, p.y), nUpland_.point2D(x, z)));
                if (a > 0.0f) {
                    const WaterStyle& w = alpineWater_;
                    st.lakes *= glm::mix(1.0f, w.lakes, a), st.compact *= glm::mix(1.0f, w.compact, a);
                    st.breach *= glm::mix(1.0f, w.breach, a), st.ponds *= glm::mix(1.0f, w.ponds, a);
                    st.minRain *= glm::mix(1.0f, w.minRain, a);
                }
            }
            return st;
        };
    // Great rivers (D-G47): worked out on first use, when everything below has been loaded.
    if (planet_ && rockMap_ && wg.contains("greatRivers")) {
        greatRivers_ = std::make_unique<GreatRivers>(wg["greatRivers"], planet_, seed_, [this](dvec2 p) {
            const dvec2 at = worldPosition(p);
            float mm;
            const Raw r = sampleRaw(at.x, at.y, false);
            return (landforms(at.x, at.y, mesaHeight(at.x, at.y, baseHeight(r, mm)), r, false) - seaLevel_) * voxelSize_;
        });
        if (!greatRivers_->enabled()) greatRivers_.reset();
    }
    RiverLevelFn riverLevel;
    if (greatRivers_)
        riverLevel = [this](float* out, i64 x0, i64 z0, int n, int step) {
            const double half = 0.5 * static_cast<double>(n - 1) * step;
            if (greatRivers_->farFrom(planetPosition(static_cast<double>(x0) + half, static_cast<double>(z0) + half), half * voxelSize_ + 1.0)) return false;
            bool any = false;
            for (int j = 0; j < n; ++j)
                for (int i = 0; i < n; ++i) {
                    float& level = out[i + static_cast<size_t>(j) * n];
                    level = greatRiverLevel(static_cast<double>(x0 + static_cast<i64>(i) * step), static_cast<double>(z0 + static_cast<i64>(j) * step), step);
                    any = any || level > seaLevel_;
                }
            return any;
        };
    hydro_ = std::make_unique<Hydrology>(hydroDef, voxelSize, seaLevel_, baseFn(false),
                                         planet_ ? Hydrology::BaseFn(baseFn(true)) : Hydrology::BaseFn(), waterStyle, riverLevel,
                                         planet_ && wg.contains("fens") ? MarshFn([this](float* out, const float* h, i64 x0, i64 z0, int n, int step) { return fenMarsh(out, h, x0, z0, n, step); }) : MarshFn());
    if (wg.contains("ground")) {
        const auto& g = wg["ground"];
        grassKinks_ = g.value("grassKinks", grassKinks_);
        hollowWayDepth_ = g.value("hollowWayDepth", 0.0f) * toVox;
        hollowWayWidth_ = g.value("hollowWayWidth", 1.7f);
        hollowWaySlope_ = readRange(g, "hollowWaySlope", hollowWaySlope_);
        trailWidth_ = g.value("trailWidth", 0.5f) * toVox;
        oldPathWidth_ = g.value("oldPathWidth", 1.0f) * toVox;
        mudDepth_ = g.value("mudDepth", 0.25f) * toVox;
        trailDepth_ = g.value("trailDepth", 0.08f) * toVox;
        rutDepth_ = g.value("rutDepth", 0.12f) * toVox;
        puddleDepth_ = g.value("puddleDepth", 0.08f) * toVox;
        puddleShare_ = g.value("puddleShare", 0.12f);
        vergeWidth_ = g.value("vergeWidth", 0.7f) * toVox;
        stoneChance_ = g.value("stoneChance", 0.02f);
    }
    if (wg.contains("mesas")) loadMesas(wg["mesas"]);
    if (wg.contains("hydrology") && wg["hydrology"].contains("waterfalls")) {
        const auto& f = wg["hydrology"]["waterfalls"];
        fallMat_ = mats_.id(f.value("material", std::string("waterfall")));
        fallMat2_ = mats_.id(f.value("streakMaterial", std::string("waterfall_dark")));
        foamMat_ = mats_.id(f.value("foamMaterial", std::string("water_foam")));
        curtainThick_ = f.value("curtain", 0.6f) * toVox;
        fallPoiDrop_ = f.value("poiDrop", 6.0f) * toVox;
    }
    if (wg.contains("hydrology") && wg["hydrology"].contains("springs")) {
        const auto& sp = wg["hydrology"]["springs"];
        springRimMat_ = mats_.id(sp.value("material", std::string("limestone")));
        springBedMat_ = mats_.id(sp.value("bedMaterial", std::string("stone_dark")));
        springPoiRadius_ = sp.value("poiRadius", 4.0f) * toVox;
    }
    if (wg.contains("kettles")) {
        const auto& k = wg["kettles"];
        kettle_.scale = k.value("scale", 1400.0f) * toVox;
        kettle_.fine = k.value("fine", 450.0f) * toVox;
        kettle_.threshold = k.value("threshold", 0.25f);
    }
    if (wg.contains("relief")) {
        const auto& rl = wg["relief"];
        reliefScale_ = rl.value("scale", 24.0f) * toVox;
        hollowDepth_ = rl.value("hollowDepth", 0.7f) * toVox;
        knollHeight_ = rl.value("knollHeight", 0.5f) * toVox;
        reliefShare_ = rl.value("share", 0.3f);
    }

    if (wg.contains("site")) {
        const auto& st = wg["site"];
        sandScale_ = st.value("sandScale", 350.0f) * toVox;
        sandShareConfig = st.value("sandShare", 0.18f);
        terraceSand_ = st.value("terraceSand", 0.6f);
        waterReach_ = st.value("waterReach", 40.0f);
        moistureBase_ = st.value("moistureBase", 0.15f);
        wHumid_ = st.value("humidity", 0.6f);
        wNear_ = st.value("nearWater", 0.35f);
        wFlow_ = st.value("drainage", 0.25f);
        wAspect_ = st.value("aspect", 0.12f);
        rockSlope_ = readRange(st, "rockSlope", rockSlope_);
        ageScale_ = st.value("ageScale", 260.0f);
    }

    water_ = mats_.id("water");
    waterFlow_ = mats_.id("water_flow");
    surgeSand_ = mats_.id("sand"); // D-W55
    floodSilt_ = mats_.id("flood_silt"), mudDry_ = mats_.id("mud_dry"), mudDryLight_ = mats_.id("mud_dry_light"); // D-W51
    for (const char* name : {"mud", "mud_wet", "clay", "lakebed", "lake_mud", "lake_mud_dark", "lake_marl", "lake_marl_grey", "peat_mud", "river_silt", "tide_mud", "algae_coat", "chara_bed"}) {
        const MaterialId m = mats_.id(name);
        if (muddy_.size() <= m) muddy_.resize(m + 1u, 0);
        muddy_[m] = 1;
    }
    waterWarm_ = mats_.id("water_warm");
    timberMat_ = mats_.id("timber_dark");
    rimMat_ = mats_.id("stone");
    mossMat_ = mats_.id("moss");
    mossable_.assign(mats_.count(), 0);
    if (wg.contains("moss")) {
        const auto& ms = wg["moss"];
        mossOn_ = mats_.id(ms.value("material", std::string("moss")));
        for (const auto& m : ms.at("on")) mossable_[mats_.id(m.get<std::string>())] = 1;
        mossMoisture_ = readRange(ms, "moisture", mossMoisture_);
        mossHeight_ = ms.value("height", 1.8f) * toVox;
        mossTop_ = ms.value("top", 0.5f);
        mossScale_ = ms.value("patchSize", 0.5f) * toVox;
    }
    for (const auto& h : wg.value("hanging", nlohmann::json::object()).value("kinds", nlohmann::json::array())) { // D-H12
        if (hanging_.size() == 3) throw std::runtime_error("worldgen.json hanging: at most 3 kinds");
        Hanging k;
        for (size_t i = 0; i < h.at("materials").size() && i < 3; ++i) k.m[i] = mats_.id(h["materials"][i].get<std::string>());
        auto four = [&](const char* key, vec4 f) { return h.contains(key) ? vec4(h[key][0].get<float>(), h[key][1].get<float>(), h[key][2].get<float>(), h[key][3].get<float>()) : f; };
        k.length = readRange(h, "length", k.length * voxelSize_) * toVox;
        k.moisture = four("moisture", k.moisture), k.temperature = four("temperature", k.temperature);
        k.count = h.value("count", 0.0f), k.share = h.value("share", k.count > 0.0f ? 1.0f : k.share), k.leafy = h.value("leafy", false);
        hanging_.push_back(k);
    }
    {
        const auto hy = wg.value("hydrology", nlohmann::json::object());
        shoreHeight_ = hy.value("shoreHeight", 1.0f) * toVox;
        bogPoolDepth_ = hy.value("bogPoolDepth", 0.35f) * toVox;
        bogPoolSlope_ = hy.value("bogPoolSlope", 0.1f);
    }
    stone_ = mats_.id("stone");
    stoneDark_ = mats_.id("stone_dark"), stoneLight_ = mats_.id("stone_light");
    turfOf_ = mats_.id("grass");
    pebbleMat_ = mats_.id("gravel");
    lavaDefault_ = mats_.id("lava");

    for (const auto& l : wg.at("vegetationLayers")) {
        VegLayer layer{l.at("name").get<std::string>(), l.at("cellSize").get<double>() * toVox,
                       l.at("maxRadius").get<double>() * toVox, l.value("maxLevel", 5)};
        layer.clusterScale = l.value("clusterScale", 0.0f) * toVox;
        layer.clump = l.value("clump", 0.0f);
        const std::string role = l.value("role", std::string());
        layer.role = role == "canopy" ? 1 : (role == "understory" ? 2 : 0);
        layer.standsOnly = l.value("standsOnly", false);
        layer.keepClear = l.value("keepClear", 0.0) * toVox;
        layers_.push_back(std::move(layer));
    }
    // Share of the area -> noise threshold: sample the value noise once (D-G4).
    noiseQuantiles_.resize(4096);
    for (size_t i = 0; i < noiseQuantiles_.size(); ++i)
        noiseQuantiles_[i] = vnoise(static_cast<double>(i % 64) * 37.3, static_cast<double>(i / 64) * 41.7, 10.0f, 0x51A7);
    std::sort(noiseQuantiles_.begin(), noiseQuantiles_.end());
    clusterNorm_ = 0.0f;
    for (float q : noiseQuantiles_) clusterNorm_ += smoothstep(0.35f, 0.75f, q * 0.5f + 0.5f);
    clusterNorm_ = std::max(clusterNorm_ / static_cast<float>(noiseQuantiles_.size()), 0.05f);
    reliefThreshold_ = 0.7f * shareThreshold(reliefShare_ * 0.5f);
    sandThreshold_ = shareThreshold(sandShareConfig);
    sandShareDefault_ = sandShareConfig;
    auto layerIndex = [&](const std::string& name) {
        for (size_t i = 0; i < layers_.size(); ++i)
            if (layers_[i].name == name) return static_cast<int>(i);
        throw std::runtime_error("Unknown vegetation layer: " + name);
    };
    auto structureIndex = [&](const std::string& id) {
        const int i = structures_.index(id);
        if (i < 0) throw std::runtime_error("Unknown structure: " + id);
        return i;
    };
    auto matList = [&](const nlohmann::json& j, const char* key) {
        std::vector<MaterialId> out;
        if (j.contains(key))
            for (const auto& m : j[key]) out.push_back(mats_.id(m.get<std::string>()));
        return out;
    };

    // Surface biomes.
    auto parseBiome = [&](const nlohmann::json& b) {
        SurfaceBiome s;
        s.name = b.at("name").get<std::string>();
        s.label = b.value("label", s.name);
        s.priority = b.value("priority", 0);
        if (b.contains("climate")) {
            s.climateRestricted = true;
            s.temperature = readRange(b["climate"], "temperature", s.temperature);
            s.humidity = readRange(b["climate"], "humidity", s.humidity);
        }
        s.elevation = readRange(b, "elevation", s.elevation) * toVox;
        s.surface = mats_.id(b.at("surface").get<std::string>());
        s.subsurface = mats_.id(b.value("subsurface", "dirt"));
        s.cliff = mats_.id(b.value("cliff", "stone"));
        s.cliffSlope = b.value("cliffSlope", cliffSlope_);
        s.path = mats_.id(b.value("path", "path"));
        s.subsurfaceDepth = b.value("subsurfaceDepth", 0.8f) * toVox;
        if (b.contains("ground")) {
            const auto& g = b["ground"];
            s.trails = g.value("trails", 0.0f);
            s.oldPaths = g.value("oldPaths", 0.0f);
            s.mud = g.value("mud", 0.0f);
            s.gameTrails = g.value("gameTrails", s.trails > 0.0f ? 1.0f : 0.0f);
            s.trailMat = mats_.id(g.value("trailMaterial", "trail"));
            s.oldPathMat = mats_.id(g.value("oldPathMaterial", "path_old"));
            s.cobbleMat = mats_.id(g.value("cobbleMaterial", "cobblestone"));
            s.mudMat = mats_.id(g.value("mudMaterial", "mud"));
            s.mudWetMat = mats_.id(g.value("mudWetMaterial", "mud_wet"));
        }
        s.strata = matList(b, "strata");
        if (s.strata.empty()) s.strata.push_back(stone_);
        s.strataThickness = b.value("strataThickness", 2.0f) * toVox;
        s.ownRock = b.value("ownRock", false);
        if (b.contains("beds") && planet_) {
            const auto& e = b["beds"];
            RockType t;
            t.strata = matList(e, "strata");
            t.thickness = std::max(e.value("thickness", 1.5f) * toVox, 1.0f);
            s.beds = static_cast<int>(beds_.size());
            beds_.push_back(std::move(t));
        }
        if (b.contains("grass")) {
            const auto& g = b["grass"];
            s.grassDensity = g.value("density", 0.0f);
            // Tallest blade in meters; density = share of tuft cells that hold a tuft.
            s.grassMaxHeight = std::max(1, static_cast<int>(std::lround(g.value("maxHeight", 0.5f) * toVox)));
            s.grass = matList(g, "materials");
            s.grassTallShare = g.value("tallShare", 0.0f);
            s.grassTallHeight = static_cast<int>(std::lround(g.value("tallHeight", 0.0f) * toVox));
            if (g.contains("seed")) s.grassSeed = mats_.id(g["seed"].get<std::string>());
        }
        if (b.contains("thicket")) {
            const auto& t = b["thicket"];
            s.thicket.materials = matList(t, "materials");
            if (t.contains("head")) s.thicket.head = mats_.id(t["head"].get<std::string>());
            s.thicket.height = vec2(t.at("height")[0].get<float>(), t.at("height")[1].get<float>()) * toVox;
            s.thicket.density = t.value("density", 0.3f);
            s.thicket.share = t.value("share", 1.0f);
            s.thicket.scale = t.value("scale", 10.0f) * toVox;
            s.thicket.wade = t.value("wade", 0.0f) * toVox;
            s.thicket.fromLevel = t.value("fromLevel", 0);
        }
        if (b.contains("flowers")) {
            const auto& f = b["flowers"];
            s.flowerDensity = f.value("density", 0.0f);
            s.flowers = matList(f, "materials");
            s.flowerStem = mats_.id(f.value("stem", "grass_blade"));
        }
        auto addVegetation = [&](const nlohmann::json& v) {
                if (v.value("planetOnly", false) && !planet_) return;
                const int li = layerIndex(v.at("layer").get<std::string>());
                const int si = structureIndex(v.at("structure").get<std::string>());
                SurfaceBiome::Vegetation veg{li, si, v.at("density").get<float>()};
                veg.clusterScale = v.value("cluster", layers_[li].clusterScale * voxelSize) * toVox;
                veg.clump = v.value("clump", layers_[li].clump);
                veg.seed = hashCombine(static_cast<u64>(si) * 0x9E37 + static_cast<u64>(li), 0xC1u);
                veg.clearing = v.value("clearing", true);
                if (v.contains("site")) veg.site.parse(v["site"]);
                s.vegetation.push_back(veg);
                // A structure wider than the layer's search radius would be cut off at chunk borders.
                double needed = structures_.get(si).radiusMeters * toVox + 2.0;
                for (const auto& comp : structures_.get(si).companions) // companions sit around the anchor
                    needed = std::max(needed, (comp.distance.y + structures_.get(comp.structure).radiusMeters) * toVox + 2.0);
                if (layers_[li].maxRadius < needed) {
                    log::info("Vegetation layer '{}': maxRadius raised to {:.1f} m for '{}'", layers_[li].name,
                              needed * voxelSize, structures_.get(si).id);
                    layers_[li].maxRadius = needed;
                }
            };
        for (const char* key : {"vegetation", "vegetationExtra"})
            if (b.contains(key))
                for (const auto& v : b[key]) addVegetation(v);
        // Landscape variety (D-G4).
        if (b.contains("clearings")) {
            const auto& c = b["clearings"];
            s.clearingScale = c.value("scale", 60.0f) * toVox;
            s.clearingThreshold = shareThreshold(c.value("share", 0.15f));
            s.clearingEdgeBoost = c.value("edgeBoost", 1.5f);
            s.canopyGrass = c.value("canopyGrass", 1.0f);
        }
        if (b.contains("grass")) {
            s.grassVariation = b["grass"].value("variation", 0.4f);
            s.grassVariationScale = b["grass"].value("variationScale", 12.0f) * toVox;
        }
        if (b.contains("flowers")) s.flowerClump = b["flowers"].value("clump", 0.7f);
        if (b.contains("groundPatches"))
            for (const auto& gp : b["groundPatches"]) {
                SurfaceBiome::GroundPatch p;
                p.material = mats_.id(gp.at("material").get<std::string>());
                p.scale = gp.value("scale", 4.0f) * toVox;
                p.threshold = shareThreshold(gp.value("share", 0.1f));
                p.grass = gp.value("grass", 0.2f);
                p.share = gp.value("share", 0.1f);
                p.seed = hashCombine(static_cast<u64>(s.groundPatches.size()) + 1, 0x6A7C) ^ std::hash<std::string>{}(s.name);
                if (gp.contains("site")) p.where.parse(gp["site"]);
                s.groundPatches.push_back(p);
                if (s.groundPatches.size() == 12) break; // index + 1 must fit into four bits, 13 .. 15 are the faces of inselbergs (D-G54)
            }
        if (b.contains("terrain")) {
            const auto& tr = b["terrain"];
            s.heightOffset = tr.value("heightOffset", 0.0f) * toVox;
            s.terraceStep = tr.value("terraceStep", 0.0f) * toVox;
            s.terraceStrength = tr.value("terraceStrength", 0.0f);
        }
        s.special = b.value("special", std::string());
        s.sandyRiver = b.value("sandyRiver", false);
        s.canopy = b.value("canopy", false);
        s.rootTree = b.value("rootTree", s.rootTree);
        s.standMean = readRange(b, "standMean", s.standMean);
        s.standAbove = b.value("standAbove", s.standAbove);
        s.mapColor = b.contains("mapColor") ? hexToSrgb(b["mapColor"].get<std::string>())
                                            : linearToSrgb(mats_.get(s.surface).color);
        return s;
    };
    for (const auto& b : biomes.at("surface")) surface_.push_back(parseBiome(b));
    // Micro-biomes (D-G4): each patch is a variant of its biome (the biome's JSON with the patch's keys merged in),
    // chosen where its own noise field exceeds the threshold for its share of the area.
    // Patches may have rare patches of their own (D-G53): the kinds of mire are micro-biomes themselves.
    std::vector<nlohmann::json> defs(biomes.at("surface").begin(), biomes.at("surface").end());
    for (size_t bi = 0; bi < surface_.size(); ++bi) {
        const nlohmann::json b = defs[bi];
        if (!b.contains("patches")) continue;
        for (const auto& p : b["patches"]) {
            if (p.value("planetOnly", false) && !planet_) continue; // the world without the planet map stays as it was
            nlohmann::json merged = b;
            merged.erase("patches");
            merged.erase("vegetationExtra");
            merged.erase("special");
            merged.erase("from");
            nlohmann::json patch = p;
            for (const char* k : {"scale", "share", "steep", "flat", "place", "rare", "planetOnly"}) patch.erase(k);
            merged.merge_patch(patch);
            if (!p.contains("mapColor")) merged.erase("mapColor");
            defs.push_back(merged);
            SurfaceBiome v = parseBiome(merged);
            v.parent = rootBiome(static_cast<int>(bi));
            v.variantOf = static_cast<int>(bi);
            v.priority = surface_[bi].priority;
            if (!p.contains("mapColor")) v.mapColor = glm::mix(surface_[bi].mapColor, v.mapColor, 0.5f);
            SurfaceBiome::Patch sp;
            sp.biome = static_cast<int>(surface_.size());
            sp.scale = p.value("scale", 80.0f) * toVox;
            sp.share = p.value("share", 0.1f);
            sp.steep = p.value("steep", 0.0f), sp.flat = p.value("flat", 0.0f);
            sp.threshold = shareThreshold(sp.share);
            if (p.contains("place")) {
                const auto read = [&](const char* key, vec3& w) {
                    if (!p["place"].contains(key)) return;
                    const auto& a = p["place"][key];
                    w = vec3(a.at(0).get<float>(), a.at(1).get<float>(), a.size() > 2 ? a[2].get<float>() : w.z);
                };
                sp.placed = true;
                read("position", sp.position), read("north", sp.north), read("slope", sp.slope);
            }
            if (p.contains("rare")) sp.rareScale = p["rare"].value("scale", 2500.0f) * toVox, sp.rareThreshold = shareThreshold(p["rare"].value("share", 0.05f));
            sp.seed = std::hash<std::string>{}(v.name) ^ 0x9A7C;
            surface_[bi].patches.push_back(sp);
            surface_.push_back(std::move(v));
        }
    }
    if (surface_.size() > 65535) throw std::runtime_error("Too many surface biomes (incl. patches): max 65535"); // BiomeId
    // Climate selection only sees normal biomes; special ones are assigned from hydrology.
    for (size_t i = 0; i < surface_.size(); ++i)
        if (surface_[i].special.empty() && surface_[i].parent < 0) biomeOrder_.push_back(static_cast<int>(i));
    std::stable_sort(biomeOrder_.begin(), biomeOrder_.end(),
                     [&](int a, int b) { return surface_[a].priority > surface_[b].priority; });
    {
        size_t bi = 0;
        for (const auto& b : biomes.at("surface")) {
            SurfaceBiome& sb = surface_[bi];
            if (!sb.special.empty()) {
                for (const auto& n : b.value("from", nlohmann::json::array()))
                    for (size_t k = 0; k < surface_.size(); ++k)
                        if (surface_[k].name == n.get<std::string>()) sb.specialFrom.push_back(static_cast<int>(k));
                if (sb.special == "wetland") wetlandBiome_ = static_cast<int>(bi);
                if (sb.special == "shore") shoreBiome_ = static_cast<int>(bi);
                if (sb.special == "dunes") dunesBiome_ = static_cast<int>(bi);
                if (sb.special == "floodplain") floodplainBiome_ = static_cast<int>(bi);
                if (planet_ && greatRivers_) { // D-G47
                    if (sb.special == "tidal_marsh") riverLand_.marsh = static_cast<int>(bi);
                    if (sb.special == "delta") riverLand_.delta = static_cast<int>(bi);
                    if (sb.special == "river_bank") riverLand_.bank = static_cast<int>(bi);
                    if (sb.special == "river_bar") riverLand_.bar = static_cast<int>(bi);
                }
            }
            ++bi;
        }
    }
    for (size_t i = 0; i < surface_.size(); ++i)
        if (surface_[i].name == "beach") beachBiome_ = static_cast<int>(i);
    auto biomeIndex = [&](const std::string& name) {
        for (size_t i = 0; i < surface_.size(); ++i)
            if (surface_[i].name == name) return static_cast<int>(i);
        throw std::runtime_error("Unknown biome: " + name);
    };

    if (riverLand_.marsh >= 0) {
        if (std::min({riverLand_.delta, riverLand_.bank, riverLand_.bar}) < 0) throw std::runtime_error("biomes.json: tidal_marsh, delta, river_bank and river_bar belong together");
        const nlohmann::json rl = wg.value("riverLand", nlohmann::json::object());
        riverLand_.marshShare = rl.value("marshShare", 0.0f);
        for (const auto& n : rl.value("keep", nlohmann::json::array())) riverLand_.frozen.push_back(biomeIndex(n.get<std::string>()));
    }
    for (size_t i = 0; i < biomes.at("surface").size(); ++i)
        if (const auto& b = biomes.at("surface")[i]; b.contains("akin")) surface_[i].akin = biomeIndex(b["akin"].get<std::string>());

    // Climate -> biomes on the planet map (D-G20). References default to the start region, so the biome mix there
    // stays close to the old tuning.
    if (planet_) {
        const nlohmann::json pb = wg["planet"].value("biomes", nlohmann::json::object());
        const PlanetMap::ClimateSample sc = planet_->climateAt(planetOrigin_.x, planetOrigin_.y);
        lapseVox_ = planet_->lapseRate() * voxelSize_;
        climTempRef_ = pb.value("temperatureRef", sc.tempMean);
        climTempScale_ = pb.value("temperatureScale", climTempScale_);
        climPrecipRef_ = pb.value("precipRef", sc.precip);
        climPrecipScale_ = pb.value("precipScale", climPrecipScale_);
        climNoise_ = pb.value("noise", climNoise_);
        climHumidNoise_ = pb.value("humidityNoise", climHumidNoise_);
        treelineWarm_ = pb.value("treelineWarmest", treelineWarm_);
        snowWarm_ = pb.value("snowWarmest", snowWarm_);
        snowPatchBand_ = pb.value("snowPatches", snowPatchBand_);
        climBorder_ = pb.value("border", climBorder_);
        if (pb.contains("alpine")) alpineBiome_ = biomeIndex(pb["alpine"].get<std::string>());
        if (pb.contains("nival")) nivalBiome_ = biomeIndex(pb["nival"].get<std::string>());
        if (pb.contains("subalpine")) subalpineBiome_ = biomeIndex(pb["subalpine"].get<std::string>());
        subalpineBand_ = pb.value("subalpineBand", subalpineBand_);
        for (const auto& n : pb.value("keepAlpine", nlohmann::json::array())) keepAlpine_.push_back(biomeIndex(n.get<std::string>()));
        if (pb.contains("zones")) loadClimateZones(pb["zones"], biomeIndex);
        if (wg.contains("coldLand")) loadColdLand(wg["coldLand"], biomeIndex);
        if (wg.contains("bogs")) loadBogs(wg["bogs"], biomeIndex);
        if (wg.contains("fens") && bogs_.enabled) loadFens(wg["fens"]);
        if (wg.contains("dryLand")) loadDryLand(wg["dryLand"], biomeIndex);
        if (wg.contains("volcanic")) loadVolcanic(wg["volcanic"], biomeIndex);
        if (wg.contains("inselbergs")) loadInselbergs(wg["inselbergs"], biomeIndex);
        if (wg.contains("dunes")) loadDunes(wg["dunes"], biomeIndex(wg["dunes"].at("biome").get<std::string>()));
        log::info("Climate at the start: {:.1f} C, +-{:.1f} C, {:.0f} mm/a; tree line {:.0f} m, snow line {:.0f} m", sc.tempMean,
                  sc.tempAmp, sc.precip, sc.elevation + (sc.tempMean + sc.tempAmp - treelineWarm_) / planet_->lapseRate(),
                  sc.elevation + (sc.tempMean + sc.tempAmp - snowWarm_) / planet_->lapseRate());
    }

    // Small spots in every biome (Spots.cpp, D-G44).
    if (planet_ && biomes.contains("spots")) loadSpots(biomes["spots"], biomeIndex);

    // Below the water surface (Underwater.cpp, underwater.json).
    loadUnderwater(underwater);

    // Caves and underground biomes (Caves.cpp, caves.json).
    loadCaves(caves, biomeIndex);

    // Points of interest.
    if (wg.contains("shrines")) loadPortalShrines(wg["shrines"]);
    if (wg.contains("borderWall")) loadBorderWall(wg["borderWall"]);
    if (wg.contains("sunkenTowns")) loadSunkenTowns(wg["sunkenTowns"]);
    u64 poiSalt = 0; // places without a seed of their own count up (D-G55)
    if (wg.contains("pointsOfInterest"))
        for (const auto& p : wg["pointsOfInterest"]) {
            PoiDef d;
            if (const std::string what = p.value("shrine", std::string()); !what.empty()) { // D-G39
                if (portalShrines_.styles.empty()) continue;
                d.shrine = what == "gate" ? 1 : what == "stone" ? 2 : 0;
                if (d.shrine == 0) throw std::runtime_error("pointsOfInterest: unknown shrine '" + what + "'");
                for (const ShrineStyle& st : portalShrines_.styles) {
                    if (d.shrine == 1) d.structures.insert(d.structures.end(), st.gates.begin(), st.gates.end());
                    else d.structures.push_back(st.stonePlace);
                }
                (d.shrine == 1 ? portalShrines_.gatePoi : portalShrines_.stonePoi) = static_cast<int>(poiDefs_.size());
            } else if (p.contains("span")) { // D-G40
                const auto& sp = p["span"];
                PoiDef::Span& o = d.span;
                o.on = true, o.bridge = sp.value("over", std::string("valley")) == "river";
                o.bay = std::round(sp.at("bay").get<double>() * toVox);
                const auto pair = [&](const char* key) { return sp.contains(key) ? dvec2(sp[key][0].get<double>(), sp[key][1].get<double>()) : dvec2(0.0); };
                o.bays = ivec2(pair("bays")), o.height = pair("height") * static_cast<double>(toVox), o.width = pair("width") * static_cast<double>(toVox);
                for (const auto& b : sp.at("models")) { // by height, the shortest first
                    o.bays_.push_back(structureIndex(b.at("bay").get<std::string>())), o.stumps.push_back(structureIndex(b.at("stump").get<std::string>()));
                    o.heights.push_back(b.at("height").get<double>() * toVox);
                }
                if (sp.contains("ramp")) o.ramp = structureIndex(sp["ramp"].get<std::string>());
                if (sp.contains("rubble")) o.rubble = structureIndex(sp["rubble"].get<std::string>());
                o.drop = sp.value("drop", 2.2) * toVox;
                d.structures = o.bays_;
                d.structures.insert(d.structures.end(), o.stumps.begin(), o.stumps.end());
                if (o.ramp >= 0) d.structures.push_back(o.ramp);
            } else if (p.contains("structures"))
                for (const auto& id : p["structures"]) d.structures.push_back(structureIndex(id.get<std::string>()));
            else
                d.structures.push_back(structureIndex(p.at("structure").get<std::string>()));
            d.kind = p.value("kind", structures.get(d.structures[0]).id);
            d.label = p.value("label", d.kind);
            if (p.contains("count")) d.count = ivec2(p["count"][0].get<int>(), p["count"][1].get<int>());
            d.spread = p.value("spread", 0.0f) * toVox;
            d.groups = p.value("groups", 1);
            if (p.contains("slope")) d.slope = vec2(p["slope"][0].get<float>(), p["slope"][1].get<float>());
            if (p.contains("site")) d.site.parse(p["site"]);
            d.footprint = p.value("footprint", false);
            d.pad = p.value("pad", 0.0f) * toVox;
            d.padBlend = p.value("padBlend", 4.0f) * toVox;
            d.padGrass = p.value("padGrass", 1.0f);
            {
                const std::string face = p.value("face", std::string("random"));
                d.face = face == "downhill" ? 1 : face == "open" ? 2 : face == "sought" ? 3 : 0;
                if (face != "random" && d.face == 0) throw std::runtime_error("pointsOfInterest: unknown face '" + face + "'");
            }
            d.cellSize = d.shrine ? portalShrines_.cell : p.at("cellSize").get<double>() * toVox;
            d.chance = p.value(planet_ && p.contains("planetChance") ? "planetChance" : "chance", 0.5f);
            if (!d.shrine && (planet_ || !p.value("planetOnly", false))) // some biomes exist only on the planet
                for (const auto& b : p.at("biomes")) d.biomes.push_back(biomeIndex(b.get<std::string>()));
            if (planet_)
                for (const auto& b : p.value("notIn", nlohmann::json::array())) d.notIn.push_back(biomeIndex(b.get<std::string>()));
            if (p.contains("rocks")) {
                d.needsRock = true;
                for (const auto& name : p["rocks"]) {
                    if (!rockMap_) break;
                    const std::string rn = name.get<std::string>();
                    int id = -1;
                    for (int i = 0; i < rockMap_->typeCount(); ++i)
                        if (rockMap_->type(i).name == rn) id = i;
                    if (id < 0) throw std::runtime_error("pointsOfInterest: unknown rock " + rn);
                    d.rocks.push_back(id);
                }
            }
            d.minHeight = p.value("minHeight", -1e6f) * toVox;
            d.maxHeight = p.value("maxHeight", 1e6f) * toVox;
            d.reserve = p.value("reserve", 10.0f) * toVox;
            d.maxLevel = p.value("maxLevel", levels - 1);
            d.salt = p.contains("salt") ? p["salt"].get<u64>() : poiSalt;
            d.planetOnly = p.value("planetOnly", false);
            if (p.contains("elevation")) d.elevation = vec2(p["elevation"][0].get<float>(), p["elevation"][1].get<float>()) * toVox;
            d.apart = p.value("apart", 0.0) * toVox;
            if (p.contains("seek")) {
                const auto& sk = p["seek"];
                const std::string what = sk.at("what").get<std::string>();
                d.seek = what == "summit" ? PoiDef::Seek::Summit : what == "stream" ? PoiDef::Seek::Stream
                       : what == "track" ? PoiDef::Seek::Track : what == "flat" ? PoiDef::Seek::Flat : what == "wall" ? PoiDef::Seek::Wall : PoiDef::Seek::None;
                if (d.seek == PoiDef::Seek::Wall) wall_.firstPlace = std::min(wall_.firstPlace, static_cast<int>(poiDefs_.size()));
                d.aligned = std::cos(glm::radians(sk.value("aligned", 90.0f)));
                if (sk.contains("joint")) d.joint = vec2(sk["joint"][0].get<float>(), sk["joint"][1].get<float>()) * toVox;
                if (d.seek == PoiDef::Seek::None) throw std::runtime_error("pointsOfInterest: unknown seek '" + what + "'");
                d.seekRadius = sk.at("radius").get<double>() * toVox;
                d.seekGap = sk.value("gap", 0.0f) * toVox;
                d.prominence = sk.value("prominence", 0.0f) * toVox;
            }
            if (planet_) { // embedding (D-G36)
                d.clear = vec3(p.value("reserve", 10.0f) + 2.0f, 0.8f, 0.2f);
                if (p.contains("clear")) d.clear = vec3(p["clear"][0].get<float>(), p["clear"][1].get<float>(), p["clear"][2].get<float>());
                d.clear *= toVox;
                d.relief = p.value("padRelief", 0.35f) * toVox;
                d.path = p.value("path", 0.0) * toVox;
                if (d.seek != PoiDef::Seek::Stream) d.padBlend *= 1.7f; // slopes instead of steps need room
                if (p.contains("apron"))
                    for (const auto& a : p["apron"]) {
                        PoiDef::Apron ap;
                        ap.structure = structureIndex(a.at("structure").get<std::string>());
                        ap.count = ivec2(a["count"][0].get<int>(), a["count"][1].get<int>());
                        ap.distance = vec2(a["distance"][0].get<float>(), a["distance"][1].get<float>()) * toVox;
                        d.apron.push_back(ap);
                    }
                if (p.contains("center")) d.centerpiece = structureIndex(p["center"].get<std::string>());
                if (p.contains("lane")) {
                    d.lane = true;
                    d.laneSpacing = p["lane"].at("spacing").get<double>() * toVox;
                    d.laneSetback = p["lane"].at("setback").get<double>() * toVox;
                    if (p["lane"].contains("center")) d.centerpiece = structureIndex(p["lane"]["center"].get<std::string>());
                }
            }
            if (d.path > 0 || d.lane || d.span.ramp >= 0) pathPoiTypes_.push_back(static_cast<int>(poiDefs_.size()));
            if (d.centerpiece >= 0) d.reach = static_cast<double>(structures.get(d.centerpiece).radiusMeters) * toVox;
            for (int si : d.structures) d.reach = std::max(d.reach, static_cast<double>(structures.get(si).radiusMeters) * toVox);
            d.reach += d.spread + d.seekRadius + d.seekGap + std::max(d.reserve, d.clear.x) + d.pad + d.padBlend + d.path + d.clear.x * 2.3 + 16.0;
            if (d.shrine) d.reach += shrineReach() * toVox;
            if (d.spread * 2.0 > d.cellSize) throw std::runtime_error("pointsOfInterest: spread must be at most half the cellSize");
            if (d.pad > 0 && !p.contains("lane") && (d.count.x != 1 || d.count.y != 1)) throw std::runtime_error("pointsOfInterest: a pad needs a single member");
            if (dunes_.enabled && d.pad <= 0) d.sandPad = p.value("sandPad", 0.0f) * toVox, d.reach += 2.5 * d.sandPad;
            if (d.pad > 0 || d.sandPad > 0) padPoiTypes_.push_back(static_cast<int>(poiDefs_.size()));
            poiSalt += !p.contains("salt");
            poiDefs_.push_back(d);
        }

    planPortalShrines();
    if (planet_) buildFootprints();
    if (caves.contains("mines") && planet_) loadMines(caves["mines"]); // D-H15: behind places on the surface
    if (caves.contains("catacombs") && planet_) loadCatacombs(caves["catacombs"]); // D-H21
    if (caves.contains("seaCaves") && planet_) loadSeaCaves(caves["seaCaves"]); // D-H23
    if (caves.contains("chambers")) loadChambers(caves["chambers"]); // D-H34

    if (caves.contains("ores")) loadOres(caves["ores"]); // D-H25

    // Villages.
    if (wg.contains("villages")) {
        const auto& v = wg["villages"];
        villageCell_ = v.at("cellSize").get<double>() * toVox;
        villageChance_ = v.value("chance", 0.6f);
        villageRadius_ = v.value("radius", 40.0f) * toVox;
        villageHousesMin_ = v.at("houses")[0].get<int>();
        villageHousesMax_ = v.at("houses")[1].get<int>();
        for (const auto& b : v.at("biomes")) villageBiomes_.push_back(biomeIndex(b.get<std::string>()));
        houseStructure_ = structureIndex(v.value("house", "house"));
        wellStructure_ = structureIndex(v.value("well", "well"));
        lampStructure_ = structureIndex(v.value("lamp", "lamp_post"));
        pathWidth_ = v.value("pathWidth", 1.3f) * toVox;
    }
    // Landscape regions with character (D-G23).
    if (planet_ && biomes.contains("landscapes")) land_ = sharedLandscapes(biomes["landscapes"], wg["planet"], planet_, seed_);
    linkGeology();
    if (land_) {
        auto biomeIdx = [&](const std::string& n) {
            for (size_t i = 0; i < surface_.size(); ++i)
                if (surface_[i].name == n) return static_cast<int>(i);
            throw std::runtime_error("landscapes: unknown biome " + n);
        };
        poiMaxFactor_.assign(poiDefs_.size(), 1.0f);
        for (int t = 0; t < land_->typeCount(); ++t) {
            const nlohmann::json e = land_->type(t).effects.value("effects", nlohmann::json::object());
            LandFx fx;
            if (e.contains("biomes"))
                for (const auto& b : e["biomes"]) {
                    LandFx::Swap sw;
                    sw.from.assign(surface_.size(), 0);
                    for (const auto& f : b.at("from")) {
                        const int fi = biomeIdx(f.get<std::string>());
                        if ((!surface_[fi].special.empty() && surface_[fi].special != "climate") || surface_[fi].parent >= 0)
                            throw std::runtime_error("landscapes: biome swap from " + surface_[fi].name + " (only climate biomes)");
                        sw.from[fi] = 1;
                    }
                    sw.to = biomeIdx(b.at("to").get<std::string>());
                    sw.share = b.value("share", 0.5f);
                    sw.scale = b.value("scale", 500.0f) * toVox;
                    sw.seed = hashCombine(std::hash<std::string>{}(land_->type(t).name), 0x5A0 + fx.swaps.size());
                    fx.swaps.push_back(std::move(sw));
                }
            fx.sandShare = e.value("sandShare", sandShareDefault_);
            fx.age = e.value("age", 0.0f);
            if (e.contains("water")) {
                const auto& w = e["water"];
                fx.water.lakes = w.value("lakes", 1.0f), fx.water.compact = w.value("compact", 1.0f);
                fx.water.breach = w.value("breach", 1.0f), fx.water.ponds = w.value("ponds", 1.0f);
                fx.water.streams = w.value("streams", 1.0f), fx.water.springs = w.value("springs", 1.0f);
                fx.water.wet = w.value("wet", 1.0f), fx.water.silt = w.value("silt", 0.0f), fx.water.fen = w.value("fen", 0.0f);
                fx.water.bog = w.value("bog", 0.0f), fx.water.flood = w.value("flood", 1.0f);
                fx.kettles = w.value("kettles", 0.0f) * toVox;
                kettleMax_ = std::max(kettleMax_, fx.kettles);
            }
            fx.vegetation.assign(structures_.count(), 1.0f);
            fx.cover.assign(layers_.size(), 1.0f);
            fx.patch.assign(surface_.size(), 1.0f);
            fx.poi.assign(poiDefs_.size(), 1.0f);
            fx.add.resize(surface_.size());
            if (e.contains("vegetation"))
                for (const auto& [k, v] : e["vegetation"].items()) fx.vegetation[structureIndex(k)] = v.get<float>();
            if (e.contains("cover"))
                for (const auto& [k, v] : e["cover"].items()) fx.cover[layerIndex(k)] = v.get<float>();
            if (e.contains("patches"))
                for (const auto& [k, v] : e["patches"].items()) {
                    const int bi = biomeIdx(k);
                    if (surface_[bi].parent < 0) throw std::runtime_error("landscapes: " + k + " is not a micro-biome (patch)");
                    fx.patch[bi] = v.get<float>();
                }
            if (e.contains("places"))
                for (const auto& [k, v] : e["places"].items()) {
                    bool found = false;
                    for (size_t pi = 0; pi < poiDefs_.size(); ++pi)
                        if (poiDefs_[pi].kind == k) {
                            fx.poi[pi] = v.get<float>(), found = true;
                            poiMaxFactor_[pi] = std::max(poiMaxFactor_[pi], fx.poi[pi]);
                        }
                    if (!found) throw std::runtime_error("landscapes: unknown place " + k);
                }
            if (e.contains("add"))
                for (const auto& a : e["add"]) {
                    const int li = layerIndex(a.at("layer").get<std::string>());
                    const int si = structureIndex(a.at("structure").get<std::string>());
                    SurfaceBiome::Vegetation veg{li, si, a.at("density").get<float>()};
                    veg.clusterScale = a.value("cluster", layers_[li].clusterScale * voxelSize) * toVox;
                    veg.clump = a.value("clump", layers_[li].clump);
                    veg.seed = hashCombine(static_cast<u64>(si) * 0x9E37 + static_cast<u64>(li), 0xC2u + t);
                    veg.clearing = a.value("clearing", true);
                    if (a.contains("site")) veg.site.parse(a["site"]);
                    const double needed = structures_.get(si).radiusMeters * toVox + 2.0;
                    layers_[li].maxRadius = std::max(layers_[li].maxRadius, needed);
                    for (const auto& b : a.at("biomes")) {
                        const int bi = biomeIdx(b.get<std::string>());
                        fx.add[bi].push_back(veg);
                        // Micro-biome variants of the biome get it too.
                        for (const auto& pt : surface_[bi].patches) {
                            fx.add[pt.biome].push_back(veg);
                            for (const auto& rare : surface_[pt.biome].patches) fx.add[rare.biome].push_back(veg);
                        }
                    }
                }
            fx.changesVegetation = e.contains("vegetation") || e.contains("cover") || e.contains("add");
            landFx_.push_back(std::move(fx));
        }
        if (planet_) {
            const LandMix m = landscapeAt(0.0, 0.0);
            std::string mix;
            for (int i = 0; i < m.n; ++i) mix += std::format("{}{} {:.0f} %", i ? ", " : "", land_->type(m.type[i]).name, m.w[i] * 100.0f);
            if (biomes.contains("stands")) loadStands(biomes["stands"]);
            log::info("Landscape at the start: region {} ({})", m.region, mix);
        }
    }
    if (wg.contains("windthrow")) loadWindthrow(wg["windthrow"]); // after the stands and landscapes: it needs all their trees
    if (planet_) placeChasms(); // before any hydrology tile is built: they shape the ground
    // A single village (worldgen.json villages.single = [x, z] in m, only with the planet map; the village is a
    // placeholder, elsewhere civilisation only shows as ruins): the valid village nearest to that point, found before
    // the cache is used (after the landscapes: they change the biomes).
    if (planet_ && villageCell_ > 0 && wg.contains("villages") && wg["villages"].contains("single")) {
        const auto& sp = wg["villages"]["single"];
        const dvec2 at(sp.at(0).get<double>() * toVox, sp.at(1).get<double>() * toVox);
        const i64 ax = static_cast<i64>(std::floor(at.x / villageCell_)), az = static_cast<i64>(std::floor(at.y / villageCell_));
        double best = 1e300;
        for (i64 cz = az - 3; cz <= az + 3; ++cz)
            for (i64 cx = ax - 3; cx <= ax + 3; ++cx) {
                const Village v = buildVillage(cx, cz);
                if (!v.valid) continue;
                const double d = glm::length(v.center - at);
                if (d < best) best = d, singleCell_ = i64vec2(cx, cz);
            }
        singleVillage_ = true;
        singleName_ = wg["villages"].value("singleName", std::string{});
        log::info("Single village at cell {},{} ({:.0f} m from the requested place)", singleCell_.x, singleCell_.y, best * voxelSize_);
    }
    log::info("World generator ready: {} surface biomes, {} underground biomes, {} POI types", surface_.size(),
              underground_.size(), poiDefs_.size());
}

WorldGenerator::~WorldGenerator() = default;

// ------------------------------------------------------------------------------------------
// Terrain shape
// ------------------------------------------------------------------------------------------

WorldGenerator::Raw WorldGenerator::sampleRaw(double x, double z, bool withLand) const {
    Raw r{nCont_.point2D(x, z),  nHills_.point2D(x, z), nMountMask_.point2D(x, z),
          nMount_.point2D(x, z), nRiver_.point2D(x, z), nTemp_.point2D(x, z),
          nHumid_.point2D(x, z), nDetail_.point2D(x, z), nStrata_.point2D(x, z)};
    applyPlanet(r, planetSample(x, z, withLand));
    return r;
}

WorldGenerator::PlanetSample WorldGenerator::planetSample(double x, double z, bool withLand) const {
    PlanetSample out;
    if (!planet_) return out;
    const dvec2 p = planetPosition(x, z);
    const dvec2 q = p + shoreWarp(x, z); // bays and points finer than the cells of the map (D-G38)
    out.elevation = planet_->elevationAt(q.x, q.y) / voxelSize_;
    const PlanetMap::ClimateSample c = planet_->climateAt(p.x, p.y);
    out.tSea = c.tempMean + planet_->lapseRate() * c.elevation;
    out.tAmp = c.tempAmp;
    out.precip = c.precip;
    if (land_ && withLand) out.land = land_->at(p.x, p.y);
    out.x = x, out.z = z;
    if (rockMap_) out.rock = rockRelief(rockMix(x, z));
    out.coast = planet_->coastDistanceKm(q.x, q.y);
    out.fjord = planet_->fjordAt(q.x, q.y), out.isles = planet_->islesAt(q.x, q.y);
    if (relief_.enabled) out.massif = nMassif_.point2D(x, z), out.ridge = nRidge_.point2D(x, z), out.upland = nUpland_.point2D(x, z);
    return out;
}

LandMix WorldGenerator::landscapeAt(double x, double z) const {
    if (!land_) return {};
    const dvec2 p = planetPosition(x, z);
    return land_->at(p.x, p.y);
}

float WorldGenerator::planetHeight(double x, double z) const { return planetSample(x, z, false).elevation; }

void WorldGenerator::planetGrid(PlanetSample* out, i64 x0, i64 z0, int nx, int nz, int step, bool withLand) const {
    // The map is smooth at kilometre scale: exact samples on a coarse lattice (<= 64 m), bilinear in between.
    if (!planet_) {
        std::fill(out, out + static_cast<size_t>(nx) * nz, PlanetSample{});
        return;
    }
    const i64 lat = std::max<i64>(step, static_cast<i64>(64.0 / voxelSize_));
    // Landscape types (D-G23): a small grid whose four corners lie in the core of one region (no other type blending in)
    // takes the corner's mix for every sample; transitions are hundreds of meters wide, so nothing can hide in between.
    LandMix core;
    bool coreOnly = false;
    if (land_ && withLand && static_cast<double>(nx - 1) * step * voxelSize_ <= 100.0 &&
        static_cast<double>(nz - 1) * step * voxelSize_ <= 100.0) {
        const i64 x1 = x0 + static_cast<i64>(nx - 1) * step, z1 = z0 + static_cast<i64>(nz - 1) * step;
        core = landscapeAt(static_cast<double>(x0), static_cast<double>(z0));
        coreOnly = core.n == 1;
        for (const LandMix& m : {landscapeAt(static_cast<double>(x1), static_cast<double>(z0)),
                                 landscapeAt(static_cast<double>(x0), static_cast<double>(z1)),
                                 landscapeAt(static_cast<double>(x1), static_cast<double>(z1))})
            coreOnly = coreOnly && m.n == 1 && m.type[0] == core.type[0];
    }
    const int mx = static_cast<int>((static_cast<i64>(nx - 1) * step + lat - 1) / lat) + 2;
    const int mz = static_cast<int>((static_cast<i64>(nz - 1) * step + lat - 1) / lat) + 2;
    std::vector<PlanetSample> g(static_cast<size_t>(mx) * mz);
    for (int j = 0; j < mz; ++j)
        for (int i = 0; i < mx; ++i)
            g[i + static_cast<size_t>(j) * mx] = planetSample(static_cast<double>(x0 + i * lat), static_cast<double>(z0 + j * lat), false);
    for (int j = 0; j < nz; ++j) {
        const i64 oz = static_cast<i64>(j) * step;
        const int jz = static_cast<int>(oz / lat);
        const float tz = static_cast<float>(oz - jz * lat) / static_cast<float>(lat);
        for (int i = 0; i < nx; ++i) {
            const i64 ox = static_cast<i64>(i) * step;
            const int ix = static_cast<int>(ox / lat);
            const float tx = static_cast<float>(ox - ix * lat) / static_cast<float>(lat);
            const PlanetSample* r0 = &g[ix + static_cast<size_t>(jz) * mx];
            const PlanetSample* r1 = r0 + mx;
            auto bl = [&](float PlanetSample::*f) {
                return glm::mix(glm::mix(r0[0].*f, r0[1].*f, tx), glm::mix(r1[0].*f, r1[1].*f, tx), tz);
            };
            PlanetSample& o = out[i + static_cast<size_t>(j) * nx];
            o.elevation = bl(&PlanetSample::elevation);
            o.tSea = bl(&PlanetSample::tSea);
            o.tAmp = bl(&PlanetSample::tAmp);
            o.precip = bl(&PlanetSample::precip);
            o.coast = bl(&PlanetSample::coast);
            o.fjord = bl(&PlanetSample::fjord), o.isles = bl(&PlanetSample::isles);
            if (rockMap_) {
                o.rock = RockRelief::zero();
                o.rock.add(r0[0].rock, (1 - tx) * (1 - tz)), o.rock.add(r0[1].rock, tx * (1 - tz));
                o.rock.add(r1[0].rock, (1 - tx) * tz), o.rock.add(r1[1].rock, tx * tz);
            }
            o.x = static_cast<double>(x0 + ox), o.z = static_cast<double>(z0 + oz);
            if (land_ && withLand) o.land = coreOnly ? core : landscapeAt(o.x, o.z);
        }
    }
    if (relief_.enabled) { // relief noise (D-G24) exactly on the output grid
        thread_local std::vector<float> nm, nr, nu;
        const size_t n = static_cast<size_t>(nx) * nz;
        nm.resize(n), nr.resize(n), nu.resize(n);
        nMassif_.grid2D(nm.data(), x0, z0, nx, nz, step);
        nRidge_.grid2D(nr.data(), x0, z0, nx, nz, step);
        nUpland_.grid2D(nu.data(), x0, z0, nx, nz, step);
        for (size_t k = 0; k < n; ++k) out[k].massif = nm[k], out[k].ridge = nr[k], out[k].upland = nu[k];
    }
}

void WorldGenerator::applyPlanet(Raw& r, const PlanetSample& p) const {
    if (!planet_) return;
    r.planet = p.elevation;
    r.tSea = p.tSea;
    r.tAmp = p.tAmp;
    r.precip = p.precip;
    // Regional climate at the regional ground, mapped so that the start region sits where the noise had its mean;
    // a share of the old noise stays as local variation (cold hollows, dry slopes).
    const float t = p.tSea - lapseVox_ * std::max(p.elevation, 0.0f);
    r.temp = std::clamp((t - climTempRef_) / climTempScale_ + climNoise_ * r.temp, -0.9f, 0.9f); // inside the old noise range (biome jitter)
    const float wet = std::log(std::max(p.precip, 20.0f) / climPrecipRef_) / std::log(climPrecipScale_);
    r.humid = std::clamp(wet + climHumidNoise_ * r.humid, -0.9f, 0.9f);
    r.land = p.land; // landscape types (D-G23)
    r.x = p.x, r.z = p.z;
    r.massif = p.massif, r.ridge = p.ridge, r.upland = p.upland; // relief (D-G24)
    r.rock = p.rock; // relief style of the rock (D-G32)
    r.coast = p.coast, r.fjord = p.fjord, r.isles = p.isles;
}

int WorldGenerator::climateBiome(int biome, const Raw& r, float hReal, float jitter) const {
    if (!planet_ || !surface_[biome].special.empty()) return biome;
    // Local annual mean at the real height; ragged borders from the same jitter as the elevation windows.
    const float t = r.tSea - lapseVox_ * std::max(hReal, 0.0f) + jitter / 0.03f * climBorder_;
    // Rocky local peaks (relative windows "mountains"/"snow", D-G19) stay rock above the tree line.
    const bool rocky = std::find(keepAlpine_.begin(), keepAlpine_.end(), biome) != keepAlpine_.end();
    if (cold_.enabled) // glaciers and moraines in the valleys below the firn (D-G45)
        if (const ValleyIce v = valleyIce(r); v.ice > 3.0f / voxelSize_ || v.moraine > 1.0f / voxelSize_) return v.debris ? cold_.till : cold_.tongue;
    if (nivalBiome_ >= 0 && t + r.tAmp < snowWarm_) return nivalBiome_;    // even summer below ~1 C: firn and ice
    // Transition: snow fields that survive the summer in patches (hollows, shade), rarer the warmer it gets.
    if (nivalBiome_ >= 0 && snowPatchBand_ > 0.0f) {
        const float f = (t + r.tAmp - snowWarm_) / snowPatchBand_;
        const float hollow = std::clamp(0.5f - 0.6f * r.hills + 0.15f * r.detail, 0.0f, 1.0f); // hollows keep snow longest
        if (f < 1.0f && hollow > 0.3f + 0.7f * f) return nivalBiome_;
    }
    if (volcanic_.enabled) // lava, ash and cinder (D-G49); the climate decides what grows on them
        if (const int v = volcanicBiome(r, r.x, r.z); v >= 0) return zoneSwap(v, r, hReal, jitter);
    if (const int v = inselbergBiome(r, r.x, r.z); v >= 0) return zoneSwap(v, r, hReal, jitter); // D-G54
    if (alpineBiome_ >= 0 && t + r.tAmp < treelineWarm_) return rocky ? biome : zoneSwap(alpineBiome_, r, hReal, jitter); // warmest month < ~10 C
    // Just below the tree line: krummholz belt (mountain pines, stunted spruces) instead of closed forest.
    if (subalpineBiome_ >= 0 && !rocky && t + r.tAmp < treelineWarm_ + subalpineBand_) return zoneSwap(subalpineBiome_, r, hReal, jitter); // too dry for trees (D-G49)
    if (dunes_.enabled && duneSea(r, r.x, r.z) > 0.12f) return dunes_.biome; // sand sea (D-G43)
    // Badlands are carved from soft, layered rock (D-G32): on granite or slate the dry spots carry grass.
    if (rockMap_ && dry_.enabled) { // each rock has its own badlands (D-G49), unless the climate turns them into something else
        const int bad = badlandShare(r, hReal) > 0.02f ? rocks_[rockTypeAt(r.x, r.z)].badlandBiome : -1; // the climate first: it is cheap
        if (surface_[biome].ownRock && bad < 0) biome = badlandsAs_ >= 0 ? badlandsAs_ : biome;
        if (bad >= 0 && zoneSwap(dry_.source, r, hReal, jitter) == dry_.source) return landSwap(bad, r);
    } else if (rockMap_ && surface_[biome].ownRock && badlandsAs_ >= 0 && !rocks_[rockTypeAt(r.x, r.z)].badlands) biome = badlandsAs_;
    return landSwap(zoneSwap(biome, r, hReal, jitter), r);
}

int WorldGenerator::landSwap(int biome, const Raw& r) const {
    for (int i = 0; i < r.land.n; ++i)
        for (const LandFx::Swap& sw : landFx_[r.land.type[i]].swaps) {
            if (!sw.from[biome]) continue;
            // Patches of the new biome, fewer towards the region border (weight); a finer octave frays the outline.
            const float thr = shareThreshold(sw.share * r.land.w[i]);
            float n = vnoise(r.x, r.z, sw.scale, sw.seed);
            if (n < thr - 0.25f) continue;
            n += 0.25f * vnoise(r.x, r.z, sw.scale * 0.25f, sw.seed + 1);
            if (n > thr) return sw.to;
        }
    return biome;
}

void WorldGenerator::broadHeights(float* out, dvec2 corner, int n, float spacing) const {
    std::vector<float> datum(static_cast<size_t>(n) * n), rain(static_cast<size_t>(n) * n);
    coarseBase_(out, datum.data(), rain.data(), static_cast<i64>(std::floor(corner.x / voxelSize_)),
                static_cast<i64>(std::floor(corner.y / voxelSize_)), n, std::max(1, static_cast<int>(std::lround(spacing / voxelSize_))));
    for (int i = 0; i < n * n; ++i) out[i] = std::max(out[i] - seaLevel_, 0.0f) * voxelSize_; // air flows over the sea
}

void WorldGenerator::surfaceHeights(float* out, dvec2 corner, int n, float spacing) const {
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const ClimateInfo c = climateAt((corner.x + i * static_cast<double>(spacing)) / voxelSize_,
                                            (corner.y + j * static_cast<double>(spacing)) / voxelSize_, false);
            out[i + j * n] = std::max(c.height, c.water) * voxelSize_;
        }
}

float WorldGenerator::ruggedness(float elevation, float upland) const {
    const ReliefParams& p = relief_;
    return std::clamp(p.elevationWeight * smoothstep(p.ruggedElevation.x, p.ruggedElevation.y, elevation) +
                          p.upland * smoothstep(p.uplandRange.x, p.uplandRange.y, upland), 0.0f, 1.0f);
}

float WorldGenerator::massifHeight(const Raw& r) const {
    if (!relief_.enabled) return 0.0f;
    const ReliefParams& p = relief_;
    const float e = r.planet * voxelSize_; // planet elevation, m
    // Ruggedness: high ground is rugged, and upland zones (~60 km) raise hill countries out of the plains.
    const float rug = std::min(ruggedness(e, r.upland) + r.rock.rugged, 1.0f);
    const float amp = (p.amplitude.x + (p.amplitude.y - p.amplitude.x) * std::pow(rug, p.power)) * r.rock.height *
                      smoothstep(p.coastFade.x, p.coastFade.y, e);
    if (amp <= 0.0f) return 0.0f;
    // Valley network along the zero line of the massif noise (connected, so it drains), flat floors, rounded tops.
    const float u = std::min(std::abs(r.massif) / p.noiseRange, 1.0f);
    const float w = glm::mix(p.valleyFloor.x, p.valleyFloor.y, rug) * r.rock.valley;
    const float s1 = std::clamp((u - w) / (1.0f - w), 0.0f, 1.0f);
    const float rounded = s1 * s1 * (3.0f - 2.0f * s1);
    const float concave = std::pow(s1, 1.35f); // high ranges: gentle lower slopes, steep upper slopes
    float shape = glm::mix(rounded, concave, rug);
    if (r.rock.dome > 0.0f) shape = glm::mix(shape, 1.0f - (1.0f - s1) * (1.0f - s1), r.rock.dome); // convex: domes (D-G32)
    float above = 0.0f; // 0..1 on top of the walls
    if (r.rock.wall > 0.0f) {
        // One part of the height is gained in a wall at a certain height on the flank (scarp of a plateau, rock faces),
        // as wide as its slope needs over the ~2.5 km from valley to crest, ragged with bays and buttresses.
        const float fray = rockForm_.wallFray * (0.65f * vnoise(r.x, r.z, 500.0f / voxelSize_, 0x3A11) +
                                                 0.35f * vnoise(r.x, r.z, 130.0f / voxelSize_, 0x3A12));
        const float width = std::clamp(r.rock.wall * amp / (rockForm_.wallSlope * 2500.0f), 0.012f, 0.25f);
        float at = rockForm_.wallAt + fray;
        if (std::abs(s1 - at) < width + 0.02f) // ribs, gullies and buttresses in the face itself
            at += rockForm_.wallFray * (0.05f * vnoise(r.x, r.z, 38.0f / voxelSize_, 0x3A13) + 0.018f * vnoise(r.x, r.z, 11.0f / voxelSize_, 0x3A14));
        above = smoothstep(at - width * 0.5f, at + width * 0.5f, s1);
        shape = shape * (1.0f - r.rock.wall) + r.rock.wall * above;
    }
    // Sharp crests only up high: ridged noise scaled by the height on the flank, so valleys stay smooth.
    const float rho = std::min(glm::mix(p.ridgeShare.x, p.ridgeShare.y, rug) * r.rock.crest, 0.9f);
    const float crest = (1.0f - std::abs(r.ridge)) * (1.0f - std::abs(r.ridge));
    shape *= 1.0f - rho + rho * 1.6f * crest;
    float out = (shape - p.mean) * amp / voxelSize_;
    // Towers on the walls of high ranges (Dolomites, D-G32): peaks with deep notches in between.
    if (r.rock.towers > 0.0f && above > 0.0f && rug > 0.25f) {
        // Notches along the zero lines (connected, so they drain), peaks in the cells between them.
        const float n = std::abs(nTower_.point2D(r.x, r.z));
        const float t = std::pow(std::min(n / 0.5f, 1.0f), 0.85f);
        out += r.rock.towers / voxelSize_ * above * smoothstep(0.25f, 0.5f, rug) * t;
    }
    // Glacial troughs (D-G27): the valley floor is scoured out between sills that stay at its old level.
    if (p.troughDepth > 0.0f && rug > p.troughRugged.x && u < w * p.troughWidth) {
        const float n = vnoise(r.x, r.z, p.troughScale / voxelSize_, 0x7209);
        const float along = smoothstep(p.troughShare, p.troughShare + 0.3f, n);
        const float across = 1.0f - smoothstep(w * 0.4f, w * p.troughWidth, u); // U-shaped cross section
        out -= p.troughDepth / voxelSize_ * smoothstep(p.troughRugged.x, p.troughRugged.y, rug) * along * across;
    }
    return out;
}

float WorldGenerator::benches(const Raw& r, float h) const {
    // Hard layers stand out as steps, soft ones weather back to gentle treads; the layers dip and undulate a little.
    // Only where the relief is high enough to cut through several of them.
    const float rug = ruggedness(r.planet * voxelSize_, r.upland) + r.rock.rugged;
    const float w = r.rock.bench * smoothstep(0.06f, 0.18f, rug) * smoothstep(0.02f, 0.12f, std::abs(r.massif) / relief_.noiseRange);
    if (w <= 0.0f) return h;
    const float step = rockForm_.benchStep;
    const float dip = step * 0.8f * vnoise(r.x, r.z, 1800.0f / voxelSize_, 0xBE7C) + step * 0.12f * vnoise(r.x, r.z, 90.0f / voxelSize_, 0xBE7D);
    const float k = (h + dip) / step, f = k - std::floor(k);
    // Every other layer or so is hard, and none of them holds out everywhere: ledges begin and end along the slope.
    const u64 layer = hash2(static_cast<i64>(std::floor(k)), 0, 0xBE7E);
    const float hard = hashToFloat(layer) < rockForm_.benchShare ? smoothstep(-0.35f, 0.25f, vnoise(r.x, r.z, 420.0f / voxelSize_, layer)) : 0.0f;
    if (hard <= 0.0f) return h;
    const float t = (std::floor(k) + smoothstep(1.0f - rockForm_.benchRiser, 1.0f, f)) * step - dip;
    return glm::mix(h, t, w * hard);
}

float WorldGenerator::seenHeight(float h, float lift) const {
    // Rivers and erosion can cut below the regional ground the lift was measured from; never below the height above
    // sea level in the lowland band (no beaches in carved valleys, D-G24).
    if (!planet_) return h - lift;
    return std::max(h - lift, std::min(h - seaLevel_, baseHeight_) + seaLevel_);
}

float WorldGenerator::biomeLift(const Raw& r, float h) const {
    if (!planet_) return 0.0f;
    // The upland relief (D-G24) counts as regional ground too: rock and snow come from the climate (tree and snow line)
    // and from steepness, not from being some tens of meters above the surroundings.
    const float regional = std::max(r.planet + massifHeight(r) - baseHeight_, 0.0f);
    if (regional <= 0.0f) return 0.0f;
    const float seen = std::max(h - regional, std::min(h - seaLevel_, baseHeight_) + seaLevel_);
    return h - seen;
}

float WorldGenerator::baseHeight(const Raw& r, float& mm) const {
    const float temp = r.temp * 0.5f + 0.5f;
    const float humid = r.humid * 0.5f + 0.5f;
    float landness, h;
    if (planet_) {
        // A3 (D-G19): the planet map gives the regional ground; the continental noise only frays it locally.
        landness = smoothstep(-30.0f / voxelSize_, 20.0f / voxelSize_, r.planet);
        // Its troughs were sea in the old lowland; on high ground they would become closed basins and fill with lakes,
        // so they are flattened below continentalFloor: broad valley floors that drain along the regional slope.
        // Below the floor the troughs are compressed (gentle swells keep the drainage from running in straight lines).
        const float c = r.cont > contFloor_ ? r.cont : contFloor_ + (r.cont - contFloor_) * 0.25f;
        h = r.planet + c * continentalAmp_ * contScale_;
    } else {
        landness = smoothstep(-0.6f, 0.3f, r.cont);
        h = baseHeight_ + r.cont * continentalAmp_;
    }
    h += r.hills * hillAmp_ * (0.35f + 0.65f * landness) * r.rock.hills;
    mm = smoothstep(mountainStart_, mountainEnd_, r.mmask);
    const float ridge = std::clamp(r.mount * 0.5f + 0.5f, 0.0f, 1.0f);
    h += mm * std::pow(ridge, 1.6f) * mountainAmp_ * landness * (relief_.enabled ? relief_.oldMountains : 1.0f);
    h += r.detail * detailAmp_;
    if (relief_.enabled) h += massifHeight(r);
    if (r.rock.bench > 0.0f && relief_.enabled) h = benches(r, h);
    if (r.fjord > 0.0f && coast_.enabled && relief_.enabled) h = drownValleys(r, h);

    // Biome-specific terrain shaping (badland mesas etc.), blended by climate membership.
    for (const SurfaceBiome& b : surface_) {
        if (!b.climateRestricted || (b.heightOffset == 0 && b.terraceStrength == 0)) continue;
        const float w = membership(temp, b.temperature, 0.06f) * membership(humid, b.humidity, 0.06f) * (1.0f - mm);
        if (w <= 0.0f) continue;
        h += b.heightOffset * w;
        if (b.terraceStep > 0) {
            const float k = h / b.terraceStep;
            const float f = k - std::floor(k);
            const float terr = (std::floor(k) + smoothstep(0.75f, 1.0f, f)) * b.terraceStep;
            h = glm::mix(h, terr, w * b.terraceStrength);
        }
    }
    // Deeper sea: the coast stays where it is, depth below sea level is scaled.
    if (h < seaLevel_ && !coast_.enabled) h = seaLevel_ - (seaLevel_ - h) * oceanDepthScale_; // else coastHeight
    return h;
}

float WorldGenerator::vnoise(double x, double z, float scale, u64 seed) {
    // 2D value noise (4 hashes), smooth interpolation; cheap enough to evaluate several times per column.
    const double gx = x / scale, gz = z / scale;
    const double fx = std::floor(gx), fz = std::floor(gz);
    const i64 ix = static_cast<i64>(fx), iz = static_cast<i64>(fz);
    float tx = static_cast<float>(gx - fx), tz = static_cast<float>(gz - fz);
    tx = tx * tx * (3.0f - 2.0f * tx);
    tz = tz * tz * (3.0f - 2.0f * tz);
    const float a = hashToFloat(hash2(ix, iz, seed)), b = hashToFloat(hash2(ix + 1, iz, seed));
    const float c = hashToFloat(hash2(ix, iz + 1, seed)), d = hashToFloat(hash2(ix + 1, iz + 1, seed));
    return glm::mix(glm::mix(a, b, tx), glm::mix(c, d, tx), tz) * 2.0f - 1.0f;
}

float WorldGenerator::shareThreshold(float share) const {
    if (share <= 0.0f) return 2.0f;
    if (share >= 1.0f) return -2.0f;
    const size_t i = static_cast<size_t>((1.0f - share) * static_cast<float>(noiseQuantiles_.size() - 1));
    return noiseQuantiles_[i];
}

float WorldGenerator::relief(double x, double z, float h) const {
    if (reliefScale_ <= 0.0f) return 0.0f;
    // Two octaves: hollows and knolls of ~scale, with smaller dents inside. Only the tails of the noise shape the
    // ground (share of the area), the rest stays as it is. Fades out towards the sea (no new islands or lagoons).
    const float t = reliefThreshold_;
    float n = 0.7f * vnoise(x, z, reliefScale_, 0x2E11);
    if (std::abs(n) < t - 0.3f) return 0.0f; // the second octave cannot reach a tail
    n += 0.3f * vnoise(x, z, reliefScale_ * 0.38f, 0x2E12);
    float d = 0.0f;
    if (n < -t) d = -hollowDepth_ * smoothstep(0.0f, 0.35f, -t - n);
    else if (n > t) d = knollHeight_ * smoothstep(0.0f, 0.35f, n - t);
    return d * smoothstep(seaLevel_ + 0.5f / voxelSize_, seaLevel_ + 3.0f / voxelSize_, h);
}

float WorldGenerator::kettles(double x, double z) const {
    if (kettleMax_ <= 0.0f || kettle_.scale <= 0.0f || !land_) return 0.0f;
    // Hollows in the low tail of two octaves of value noise: large basins (~scale) and small kettle holes inside and
    // between them. The landscape is asked only in the tail (most columns return after one noise lookup).
    const float t = kettle_.threshold;
    float n = 0.7f * vnoise(x, z, kettle_.scale, 0x6E77);
    if (n > -t + 0.3f) return 0.0f;
    n += 0.3f * vnoise(x, z, kettle_.fine, 0x6E78);
    if (n >= -t) return 0.0f;
    const LandMix m = landscapeAt(x, z);
    if (!m.n) return 0.0f;
    const float depth = landBlend(m, [](const LandFx& f) { return f.kettles; });
    if (depth <= 0.0f) return 0.0f;
    const float u = std::min((-t - n) / 0.25f, 1.0f);
    float keep = 1.0f; // the great rivers have filled the hollows of their plains (D-G47)
    if (GreatRivers::Site s; greatRiverAt(x, z, seaLevel_, s)) keep = 1.0f - std::max(s.plain, s.fan);
    return -depth * u * u * (3.0f - 2.0f * u) * keep;
}

float WorldGenerator::vegetationFactor(const SurfaceBiome::Vegetation& v, double x, double z) const {
    if (v.clump <= 0.0f || v.clusterScale <= 0.0f) return 1.0f;
    // Groups and gaps: high contrast of a noise field, normalized so that the mean density is unchanged.
    const float u = vnoise(x, z, v.clusterScale, v.seed) * 0.5f + 0.5f;
    return (1.0f - v.clump) + v.clump * smoothstep(0.35f, 0.75f, u) / clusterNorm_;
}

// The noise of the micro-biomes lies on a square grid; swaying the position hides it (D-G50).
void WorldGenerator::patchWarp(double& x, double& z) const {
    if (!planet_) return;
    const float mpv = 1.0f / voxelSize_;
    const double u = 0.8 * x - 0.6 * z, v = 0.6 * x + 0.8 * z;
    const double dx = (17.0f * vnoise(u, v, 74.0f * mpv, 0xA7C1) + 6.0f * vnoise(u, v, 23.0f * mpv, 0xA7C2)) * mpv;
    const double dz = (17.0f * vnoise(u, v, 74.0f * mpv, 0xA7C3) + 6.0f * vnoise(u, v, 23.0f * mpv, 0xA7C4)) * mpv;
    x += dx, z += dz;
}

int WorldGenerator::patchBiome(int biome, double x, double z, const LandMix& land, vec2 gradient, float position) const {
    const float slope = glm::length(gradient);
    if (surface_[biome].patches.empty()) return biome;
    patchWarp(x, z);
    for (const auto& p : surface_[biome].patches) {
        // Landscape type (D-G23): some regions have a micro-biome often, others hardly at all.
        float threshold = p.threshold;
        if (land.n) {
            const float f = landBlend(land, [&](const LandFx& fx) { return fx.patch[p.biome]; });
            if (f != 1.0f) threshold = shareThreshold(p.share * f);
        }
        float shift = 0.0f;
        if (p.placed) { // place on the hill (D-G50): the border follows the terrain, the noise breaks it up
            const auto window = [](const vec3& w, float v) { return std::min(std::clamp((v - w.x) / w.z + 1.0f, 0.0f, 1.0f), std::clamp((w.y - v) / w.z + 1.0f, 0.0f, 1.0f)); };
            const float north = slope > 1e-4f ? gradient.y / slope * smoothstep(0.06f, 0.3f, slope) : 0.0f;
            const float in = std::min({window(p.position, position), window(p.north, north), window(p.slope, slope)});
            if (in <= 0.0f) continue;
            shift = 1.6f * (1.0f - in);
        }
        if (p.rareScale > 0.0f) {
            const float r = vnoise(x, z, p.rareScale, p.seed + 7) - p.rareThreshold;
            if (r <= 0.0f) continue;
            shift += std::max(0.4f - 6.0f * r, 0.0f);
        }
        // Irregular outline: a smaller octave frays the edge of the patch.
        float n = vnoise(x, z, p.scale, p.seed) - shift;
        if (p.steep > 0.0f) n += p.steep * smoothstep(0.35f, 0.75f, slope);
        if (p.flat > 0.0f && slope > p.flat) n -= 2.0f * (slope / p.flat - 1.0f);
        if (n < threshold - 0.2f) continue;
        n += 0.2f * vnoise(x, z, p.scale * 0.2f, p.seed + 1);
        if (n > threshold) return p.biome;
    }
    return biome;
}

float WorldGenerator::terrainAt(double x, double z) const {
    float m;
    const Raw r = sampleRaw(x, z, false);
    float h = landforms(x, z, mesaHeight(x, z, baseHeight(r, m)), r);
    GreatRivers::Site great;
    const bool nearGreat = lastGreatRiver(x, z, great);
    h += kettles(x, z) + chasms_.lift(x, z);
    h += relief(x, z, h) * (dunes_.enabled ? 1.0f - duneSea(r, x, z) : 1.0f);
    if (!hydro_->enabled()) return h;
    const Hydrology::Sample hs = hydro_->sample(x, z, h);
    if (hs.water > -1e29f || hs.river > 0.0f) return hs.height;
    if (BogForm bog; bogs_.enabled && hs.wet > 0.45f && !(nearGreat && great.plain > 0.5f) && zoneSwap(wetlandBiome_, r, hs.height, r.detail * 0.03f) == wetlandBiome_ &&
                     bogForm(r, x, z, hs, hs.height, bog))
        return bog.height;
    DryPart part;
    return hs.height + crags(x, z, hs.height, r.rock, hs.waterDist) * awayFromInselberg(r, x, z) + dryForm(r, x, z, hs.height, hs.waterDist, part) + lavaForm(r, x, z, hs.height, hs.waterDist) + dunesAt(r, x, z, hs.waterDist) * (nearGreat ? 1.0f - great.plain : 1.0f);
}

WorldGenerator::Composed WorldGenerator::compose(const Raw& r, double x, double z, bool applySettlements) const {
    const float temp = r.temp * 0.5f + 0.5f;
    const float humid = r.humid * 0.5f + 0.5f;
    float mm;
    float h = baseHeight(r, mm);
    float mesaLift = landforms(x, z, mesaHeight(x, z, h), r) - h; // single landforms are no mountains (D-G33)
    h += mesaLift + kettles(x, z) + chasms_.lift(x, z);
    h += relief(x, z, h) * (dunes_.enabled ? 1.0f - duneSea(r, x, z) : 1.0f);
    const float regional = biomeLift(r, h - mesaLift);
    // A lowered shore stays the shore it was (wide beaches), the sea floor has no lift (D-G34).
    if (coast_.enabled) mesaLift = h > seaLevel_ ? std::max(mesaLift, 0.0f) : 0.0f;
    float lift = mesaLift + regional;
    float river = 0.0f;
    float water = -1e30f;
    GreatRivers::Site great;
    const bool nearGreat = lastGreatRiver(x, z, great); // D-G47
    if (hydro_->enabled()) {
        const Hydrology::Sample hs = hydro_->sample(x, z, h);
        // Ground raised by the hydrology (silted-up basins, D-G25) is regional ground, not a mountain: without this a
        // deeply filled basin would count as a high plateau and turn into rock and snow (D-G27).
        if (planet_) lift += std::max(hs.height - h, 0.0f);
        h = hs.height;
        river = hs.river;
        water = hs.water;
        Composed c;
        c.stage = hs.stage; // D-W51
        DryPart part = DryPart::None; // of the badlands (D-G49)
        if (water <= -1e29f && river <= 0.0f) { // sinkholes and rock cities on dry ground (D-G33)
            c.crag = crags(x, z, h, r.rock, hs.waterDist) * awayFromInselberg(r, x, z) + dryForm(r, x, z, h, hs.waterDist, part) + lavaForm(r, x, z, h, hs.waterDist);
            float still = -1.0f;
            const float dry = nearGreat ? 1.0f - great.plain : 1.0f;
            const float sand = dunesAt(r, x, z, hs.waterDist, &still) * dry; // dune seas (D-G43), washed away on river plains (D-G47)
            const float bare = h;
            h += c.crag + sand, lift += c.crag + sand;
            if (still >= 0.0f) c.dunes = true, c.sandMoved = sand - still * dry, c.still = bare + (c.crag + still * dry); // D-G51
        }
        c.flow = hs.flow;
        c.wet = hs.wet;
        c.waterDist = hs.waterDist;
        c.gradient = hs.gradient;
        c.scree = hs.scree;
        c.position = hs.position;
        c.waterKind = water > -1e29f ? (hs.lake > 0.0f ? 2 : 1) : 0;
        if (nearGreat) {
            c.greatPlain = great.plain, c.brine = great.brine;
            if (c.waterKind == 2 && great.dist < great.half + 3.0f && great.kind != GreatRivers::Oxbow) c.waterKind = 1; // flows
        }
        // Bed below the untouched top of the water (underwater area, D-U2); not in spring pots and plunge pools.
        if (c.waterKind && hs.spring <= 0.0f && hs.foam <= 0.0f) h = shapeBed(h, water, c.waterKind, x, z);
        else if (!c.waterKind && h < seaLevel_) h = shapeSea(h, x, z); // sea floor relief (D-U5)
        c.fallTop = hs.fallTop, c.fallDist = hs.fallDist, c.foam = hs.foam;
        c.spring = hs.spring;
        c.lift = lift;
        c.regional = regional;
        c.biome = climateBiome(selectBiome(seenHeight(h, lift), temp, humid, r.detail * 0.03f), r, h, r.detail * 0.03f);
        if (inselbergs_.enabled && !c.waterKind && h > seaLevel_)
            if (const Inselberg b = inselbergAt(r, x, z); b.height > 0.0f) c.face = static_cast<u8>(inselbergFace(b, x, z)); // D-G54
        auto allowed = [&](int special) {
            if (special < 0) return false;
            const auto& from = surface_[special].specialFrom;
            // A landscape swap may have put a micro-biome variant here (D-G23): its biome counts.
            return std::find(from.begin(), from.end(), c.biome) != from.end() ||
                   std::find(from.begin(), from.end(), rootBiome(c.biome)) != from.end() ||
                   (planet_ && std::find(from.begin(), from.end(), akinBiome(c.biome)) != from.end());
        };
        const auto special = [&](int b) { return planet_ ? zoneSwap(b, r, h, r.detail * 0.03f) : b; }; // banks of warm climates (D-G42)
        const int along = planet_ ? riverLandBiome(x, z, h, water, r, nearGreat ? &great : nullptr, c.biome) : -1; // D-G47
        if (along >= 0) {
            c.biome = special(along);
        } else if (hs.wet > 0.45f && allowed(wetlandBiome_)) {
            c.biome = special(wetlandBiome_);
            BogForm bog;
            const bool formed = c.biome == wetlandBiome_ && bogForm(r, x, z, hs, h, bog); // mires of the cooler climates (D-G48)
            if (formed) {
                c.biome = patchBiome(bog.biome, x, z, r.land, hs.gradient, hs.position); // rare variants of the mire (D-G53)
                c.lift += std::max(bog.height - h, 0.0f), h = bog.height;
                if (bog.water > -1e29f) water = bog.water, c.waterKind = 2, c.stage.own = false;
            }
            // Bog pools: small open water spots in the wettest parts. Their surface follows the ground, so only where
            // no neighbour (1 m) lies lower (D-G3): on a slope or a hump the water would end in a step.
            auto flat = [&] {
                auto heightAt = [&](double px, double pz) { return terrainAt(px, pz); };
                const double d = 1.0 / voxelSize_;
                const float lowest = h - static_cast<float>(d) * bogPoolSlope_;
                return heightAt(x + d, z) > lowest && heightAt(x - d, z) > lowest && heightAt(x, z + d) > lowest &&
                       heightAt(x, z - d) > lowest;
            };
            if (!formed && hs.wet > 0.6f && r.detail < -0.3f && water < -1e29f && hs.river <= 0.0f && flat()) {
                water = h - 0.05f / voxelSize_;
                h -= bogPoolDepth_ * std::min(1.0f, (-0.3f - r.detail) * 5.0f + 0.4f);
                c.waterKind = 2;
                c.stage.own = false;
            }
        } else if (water > -1e29f && h >= water - 0.1f / voxelSize_ && h < water + shoreHeight_ && allowed(shoreBiome_)) {
            c.biome = special(shoreBiome_);
        } else if ((hs.flood > 0.4f || (c.greatPlain > 0.5f && c.brine < 0.6f)) && allowed(floodplainBiome_)) {
            c.biome = special(floodplainBiome_); // riparian woods and wet meadows (D-G28)
        } else {
            c.biome = part == DryPart::None ? patchBiome(c.biome, x, z, r.land, hs.gradient, hs.position) : dryBiome(c.biome, part);
            if (water <= -1e29f && river <= 0.05f) {
                coldForms(r, x, z, glm::length(hs.gradient), h, c.biome); // D-G45
                blanketGullies(x, z, glm::length(hs.gradient), h, c.biome); // D-G48
                if (dry_.yardang >= 0 && c.biome == dry_.yardang) h += yardangs(c.biome, x, z, r.land); // D-G49
            }
        }
        if (fens_.enabled && bogs_.island >= 0 && along < 0 && c.wet <= 0.45f && !c.waterKind && river <= 0.0f && !c.crag) // sandy rises in the large fens (D-G58)
            if (FenSite fen; fenAt(x, z, fen) && fen.island > 0.25f && zoneSwap(wetlandBiome_, r, h, r.detail * 0.03f) == wetlandBiome_) c.biome = bogs_.island;
        // Dunes behind the beach (D-G34).
        if (dunesBiome_ >= 0 && along < 0 && coast_.enabled && water <= -1e29f && r.rock.dunes > 0.0f && r.coast > -3.0f && h > seaLevel_ + 0.6f / voxelSize_ &&
            h < seaLevel_ + 19.0f / voxelSize_) {
            const float up = (h - seaLevel_) * voxelSize_, sand = coastForm(x, z, r).dunes * smoothstep(-3.0f, -1.6f, r.coast);
            if (sand > 0.35f && up > 0.9f + 0.4f * vnoise(x, z, 25.0f / voxelSize_, 0xC0B2) && up < sand * (12.0f + 5.0f * vnoise(x, z, 90.0f / voxelSize_, 0xC0B3)))
                c.biome = special(dunesBiome_);
        }
        c.rawHeight = h;
        c.height = applySettlements ? settle(h, x, z, nullptr, nullptr) : h;
        c.river = river;
        c.strata = r.strata;
        c.water = water;
        return c;
    }

    // Legacy noise rivers (hydrology disabled): carve valleys down to just below sea level, fade out in mountains.
    const float rv = std::abs(r.river);
    const float strength = (1.0f - mm) * smoothstep(-0.7f, -0.35f, r.cont);
    if (strength > 0.0f && rv < riverValley_) {
        const float t = smoothstep(riverWidth_, riverValley_, rv);
        const float bed = seaLevel_ - riverDepth_ * (1.0f - std::min(rv / riverWidth_, 1.0f)) - 2.0f;
        const float carved = std::min(h, glm::mix(bed, h, t));
        h = glm::mix(h, carved, strength);
        river = (1.0f - t) * strength;
    }

    Composed c;
    c.rawHeight = h;
    c.height = applySettlements ? settle(h, x, z, nullptr, nullptr) : h;
    c.lift = lift;
    c.regional = regional;
    c.biome = climateBiome(selectBiome(seenHeight(c.height, lift), temp, humid, r.detail * 0.03f), r, c.height, r.detail * 0.03f);
    c.river = river;
    c.strata = r.strata;
    return c;
}

// Site conditions (D-G5). Coarse terrain context comes from the hydrology grid (gradient over ~16 m, drainage,
// distance to streams and lakes); the fine noise only adds the sand plains. Weights in worldgen.json "site".
SiteInfo WorldGenerator::site(const Raw& r, const Composed& c, double x, double z) const {
    SiteInfo s;
    const float humid = r.humid * 0.5f + 0.5f;
    const float waterTop = std::max(seaLevel_, c.water > -1e29f ? c.water : seaLevel_);
    s.aboveWater = (c.rawHeight - waterTop) * voxelSize_;
    s.waterDist = c.waterDist < 1e8f ? c.waterDist * voxelSize_ : 1e9f;
    s.flow = c.flow;
    s.scree = c.scree;
    s.position = c.position;
    s.slope = glm::length(c.gradient);
    // Aspect: a slope facing north rises towards the south (+z). Flat ground has no aspect.
    if (s.slope > 1e-4f) s.north = c.gradient.y / s.slope * smoothstep(0.06f, 0.3f, s.slope);
    // Shallow rocky soil on steep slopes, less where water collects (colluvium in hollows).
    s.rock = smoothstep(rockSlope_.x, rockSlope_.y, s.slope) * (1.0f - 0.6f * s.flow);
    // Sand: large sand plains (outwash), plus low, flat river terraces.
    if (sandScale_ > 0.0f) {
        // Landscape type (D-G23): sand plains cover a different share of the area.
        const float thr = r.land.n ? shareThreshold(landBlend(r.land, [](const LandFx& f) { return f.sandShare; })) : sandThreshold_;
        float n = vnoise(x, z, sandScale_, 0x5A4D);
        if (n > thr - 0.6f) { // ragged border: finer octaves only near the threshold
            n += 0.35f * vnoise(x, z, sandScale_ * 0.3f, 0x5A4E) + 0.15f * vnoise(x, z, sandScale_ * 0.09f, 0x5A4F);
            s.sand = smoothstep(thr - 0.1f, thr + 0.05f, n);
        }
    }
    if (s.waterDist < 30.0f && s.aboveWater > 0.3f && s.aboveWater < 2.0f && c.river > 0.0f)
        s.sand = std::max(s.sand, terraceSand_ * (1.0f - smoothstep(0.05f, 0.15f, s.slope)));
    if (rockMap_) { // rock (D-G32): thin soil over limestone and granite, sandy soil over sandstone, deep loam on loess
        // Thin soil shows on slopes and knolls first, never in the hollows that collect it.
        s.rock = std::clamp(s.rock + r.rock.soilRock * (0.4f + 0.6f * smoothstep(0.05f, 0.3f, s.slope)) * (1.0f - s.flow), 0.0f, 1.0f);
        s.sand = std::clamp(s.sand + r.rock.soilSand, 0.0f, 1.0f);
    }
    s.sand *= 1.0f - s.rock;
    s.peat = smoothstep(0.25f, 0.6f, c.wet);
    // Stand age (D-G9): large patches of one age, stretched towards both ends (young growth / old growth).
    s.age = std::clamp(0.5f + 0.75f * vnoise(x, z, ageScale_ / voxelSize_, 0xA6E) +
                           (r.land.n ? landBlend(r.land, [](const LandFx& f) { return f.age; }) : 0.0f), 0.0f, 1.0f);
    // Moisture: climate + water nearby (only if not far above it) + drainage + shade of north slopes - free-draining soil.
    const float nearWater = std::max(c.river, (1.0f - smoothstep(0.0f, waterReach_, s.waterDist)) *
                                                  (1.0f - smoothstep(0.5f, 5.0f, s.aboveWater)));
    const float nearSea = 0.6f * (1.0f - smoothstep(0.5f, 3.0f, (c.rawHeight - seaLevel_) * voxelSize_));
    float m = moistureBase_ + wHumid_ * humid + wNear_ * std::max(nearWater, nearSea) + wFlow_ * s.flow +
              wAspect_ * s.north - 0.2f * s.sand - 0.1f * s.rock + r.rock.moisture;
    if (s.peat > 0.0f) m = std::max(m, glm::mix(m, 1.0f, s.peat));
    s.moisture = std::clamp(m, 0.0f, 1.0f);
    s.soil = s.peat > 0.5f ? Soil::Peat : s.rock > 0.5f ? Soil::Rock : s.sand > 0.5f ? Soil::Sand : Soil::Loam;
    return s;
}

// Forest edge (D-G8): distance to the nearest climate box of a biome of the other kind (canopy vs. open), in meters
// via the local gradient of the climate noise, verified with selectBiome (another biome may take that spot first).
float WorldGenerator::edgeAt(const Raw& r, int biome, double x, double z, float h) const {
    const SurfaceBiome& self = surface_[rootBiome(biome)];
    if (!self.special.empty()) return 0.0f;
    const float jit = r.detail * 0.03f;
    const float te = r.temp * 0.5f + 0.5f + jit, he = r.humid * 0.5f + 0.5f - jit; // as selectBiome sees them
    const double d = 8.0 / voxelSize_;
    const float t0 = r.temp * 0.5f, h0 = r.humid * 0.5f;
    const vec2 gt((nTemp_.point2D(x + d, z) * 0.5f - t0) / static_cast<float>(d), (nTemp_.point2D(x, z + d) * 0.5f - t0) / static_cast<float>(d));
    const vec2 gh((nHumid_.point2D(x + d, z) * 0.5f - h0) / static_cast<float>(d), (nHumid_.point2D(x, z + d) * 0.5f - h0) / static_cast<float>(d));
    const float vt = std::max(glm::length(gt), 1e-7f), vh = std::max(glm::length(gh), 1e-7f); // per voxel
    float best = 1e30f;
    for (int o : biomeOrder_) {
        const SurfaceBiome& ob = surface_[o];
        if (ob.canopy == self.canopy || h < ob.elevation.x || h > ob.elevation.y) continue;
        const float tt = std::clamp(te, ob.temperature.x + 0.002f, ob.temperature.y - 0.002f);
        const float hh = std::clamp(he, ob.humidity.x + 0.002f, ob.humidity.y - 0.002f);
        const float dm = std::sqrt(((tt - te) / vt) * ((tt - te) / vt) + ((hh - he) / vh) * ((hh - he) / vh)) * voxelSize_;
        if (dm >= best || dm > edgeReach_) continue;
        if (surface_[selectBiome(h, tt - jit, hh + jit, jit)].canopy == self.canopy) continue; // hidden by another biome
        best = dm;
    }
    // Borders of landscape biome swaps (D-G23) between forest and open land: distance from the swap noise.
    for (int i = 0; i < r.land.n; ++i)
        for (const LandFx::Swap& sw : landFx_[r.land.type[i]].swaps) {
            // Only a swap between forest and open land makes an edge, and only where this column lies on one side of it:
            // inside the patch (the new biome) or outside in a biome it would replace.
            const int root = rootBiome(biome);
            bool differs = false;
            for (size_t b = 0; b < sw.from.size(); ++b) differs |= sw.from[b] && surface_[b].canopy != surface_[sw.to].canopy;
            if (!differs || (root != sw.to && biome != sw.to && !(sw.from[root] && surface_[root].canopy != surface_[sw.to].canopy)))
                continue;
            const float thr = shareThreshold(sw.share * r.land.w[i]);
            float n = vnoise(x, z, sw.scale, sw.seed);
            if (n < thr - 0.6f) continue;
            n += 0.25f * vnoise(x, z, sw.scale * 0.25f, sw.seed + 1);
            if ((biome == sw.to || root == sw.to) != (n > thr)) continue; // the biome here does not come from this swap
            const float dm = std::abs(n - thr) * sw.scale * 0.8f * voxelSize_;
            if (dm < best) best = dm;
        }
    return best > edgeReach_ ? 0.0f : 1.0f - smoothstep(0.0f, edgeReach_, best);
}

SiteInfo WorldGenerator::siteAt(double x, double z) const {
    const Raw raw = sampleRaw(x, z);
    const Composed c = compose(raw, x, z, false);
    SiteInfo si = site(raw, c, x, z);
    si.edge = edgeAt(raw, c.biome, x, z, c.rawHeight - c.lift);
    return si;
}

int WorldGenerator::selectBiome(float heightVox, float temp, float humid, float jitter) const {
    const float t = temp + jitter, hm = humid - jitter;
    const float h = heightVox + jitter * (150.0f / voxelSize_); // ragged elevation borders (about +-4.5 m)
    for (int i : biomeOrder_) {
        const SurfaceBiome& b = surface_[i];
        if (h < b.elevation.x || h > b.elevation.y) continue;
        if (t < b.temperature.x || t > b.temperature.y || hm < b.humidity.x || hm > b.humidity.y) continue;
        return i;
    }
    return biomeOrder_.back();
}

// Flatten terrain around villages and built places (D-G15), mark paths.
float WorldGenerator::settle(float h, double x, double z, bool* onPath, bool* inVillage) const {
    h = settleVillages(h, x, z, onPath, inVillage);
    if (padPoiTypes_.empty()) return h;
    std::vector<Pad> pads;
    padsNear(x, z, x, z, pads);
    return applyPads(h, x, z, pads);
}

float WorldGenerator::applyPads(float h, double x, double z, const std::vector<Pad>& pads, float* grass) const {
    for (const Pad& p : pads) {
        const float d = static_cast<float>(glm::length(dvec2(x, z) - p.center));
        if (p.natural) {
            // Embedded ground (D-G36): an uneven outline; outside it the terrain may leave the level of the place ever more
            // steeply the farther away it is, so a cut or a fill ends in a slope. Small mounds bury the foot of walls.
            if (d > (p.radius + p.blend) * 1.25f) continue;
            const float n = vnoise(x, z, 8.0f / voxelSize_, 0xE0B1), fine = vnoise(x, z, 2.6f / voxelSize_, 0xE0B2);
            const float t = (d * (1.0f + 0.15f * n) - p.radius) * voxelSize_, blend = p.blend * voxelSize_;
            if (t >= blend) continue;
            const float before = h;
            const float rim = 0.45f + 0.55f * smoothstep(p.radius * 0.35f, p.radius, d);
            const float level = p.height + p.relief * rim * std::clamp(0.75f * fine + 0.5f * n + 0.15f, 0.0f, 1.0f);
            float to = level;
            if (t > 0.0f) {
                const float room = (0.2f * t + 0.03f * t * t) / voxelSize_ + 0.01f;
                to = glm::mix(level + room * std::tanh((h - level) / room), h, smoothstep(0.7f, 1.0f, t / blend));
            }
            h = p.level ? to : before;
            if (grass && p.level) *grass *= glm::mix(1.0f, p.grass, 1.0f - smoothstep(-p.radius * voxelSize_ * 0.4f, 0.3f * blend, t));
            if (p.drift > 0.0f) { // sand drift (D-G43): over the walls on the windward side, a long tongue in the lee
                const vec2 off(dvec2(x, z) - p.center), wind(std::cos(dunes_.windAngle), std::sin(dunes_.windAngle));
                const float along = glm::dot(off, wind) / p.radius - 0.4f, across = (off.y * wind.x - off.x * wind.y) / p.radius - 0.35f * vnoise(x, z, p.radius, 0xD21F);
                const float len = along > 0.0f ? 0.85f : 0.5f;
                h += p.drift * std::exp(-along * along / (len * len) - across * across * 2.2f) * (0.85f + 0.3f * fine) * (1.0f - smoothstep(0.7f, 1.15f, d / (p.radius + p.blend)));
            }
            continue;
        }
        const float w = 1.0f - smoothstep(p.radius, p.radius + p.blend, d);
        if (w <= 0.0f) continue;
        h = glm::mix(h, p.height, w);
        if (grass) *grass *= glm::mix(1.0f, p.grass, 1.0f - smoothstep(p.radius * 0.7f, p.radius, d));
    }
    return h;
}

// 1 on a levelled place, 0 beyond its rim: no hollow way is worn into it right before the steps (D-G39).
float WorldGenerator::padShare(double x, double z, const std::vector<Pad>& pads) const {
    float share = 0.0f;
    for (const Pad& p : pads) if (p.level) share = std::max(share, 1.0f - smoothstep(p.radius, p.radius + p.blend, static_cast<float>(glm::length(dvec2(x, z) - p.center))));
    return share;
}

void WorldGenerator::padsNear(double x0, double z0, double x1, double z1, std::vector<Pad>& out) const {
    for (int t : padPoiTypes_) {
        const PoiDef& d = poiDefs_[t];
        const double m = std::max(d.pad > 0 ? d.pad + d.padBlend : 0.0f, 2.0f * d.sandPad) * 1.25 + d.spread * 2.0;
        const i64 cx0 = static_cast<i64>(std::floor((x0 - m) / d.cellSize)), cx1 = static_cast<i64>(std::floor((x1 + m) / d.cellSize));
        const i64 cz0 = static_cast<i64>(std::floor((z0 - m) / d.cellSize)), cz1 = static_cast<i64>(std::floor((z1 + m) / d.cellSize));
        for (i64 cz = cz0; cz <= cz1; ++cz)
            for (i64 cx = cx0; cx <= cx1; ++cx) {
                if (!poiReaches(t, cx, cz, x0, z0, x1, z1)) continue;
                const Poi& p = poi(t, cx, cz);
                if (!p.valid) continue;
                for (const Pad& pad : p.pads) {
                    const double r = (pad.radius + pad.blend) * (pad.natural ? 1.25 : 1.0);
                    if (pad.center.x + r < x0 || pad.center.x - r > x1 || pad.center.y + r < z0 || pad.center.y - r > z1) continue;
                    out.push_back(pad);
                }
            }
    }
}

void WorldGenerator::poiPathsNear(double x0, double z0, double x1, double z1, Segments& out) const {
    for (int t : pathPoiTypes_) {
        const PoiDef& d = poiDefs_[t];
        const double m = d.reach;
        const i64 cx0 = static_cast<i64>(std::floor((x0 - m) / d.cellSize)), cx1 = static_cast<i64>(std::floor((x1 + m) / d.cellSize));
        const i64 cz0 = static_cast<i64>(std::floor((z0 - m) / d.cellSize)), cz1 = static_cast<i64>(std::floor((z1 + m) / d.cellSize));
        const double w = 3.0 / voxelSize_;
        for (i64 cz = cz0; cz <= cz1; ++cz)
            for (i64 cx = cx0; cx <= cx1; ++cx) {
                if (!poiReaches(t, cx, cz, x0, z0, x1, z1)) continue;
                const Poi& p = poi(t, cx, cz);
                if (!p.valid) continue;
                for (const auto& [a, b] : p.paths)
                    if (std::max(a.x, b.x) + w >= x0 && std::min(a.x, b.x) - w <= x1 && std::max(a.y, b.y) + w >= z0 && std::min(a.y, b.y) - w <= z1)
                        out.push_back({a, b});
            }
    }
}

float WorldGenerator::poiPathDistance(const Segments& paths, double x, double z) const {
    double best = 1e9;
    for (const auto& [a, b] : paths) best = std::min(best, distToSegment({x, z}, a, b));
    // Uneven edges, and the track narrows in places.
    return static_cast<float>(best) * (1.0f + 0.25f * vnoise(x, z, 4.0f / voxelSize_, 0xE0B3));
}

// Rotation (0..3) that turns a model's front (-Z) towards open land or downhill (D-G15); -1 = keep the random one.
int WorldGenerator::faceRotation(int face, double x, double z, vec2 gradient) const {
    static const dvec2 fronts[4] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
    dvec2 want(0.0);
    if (face == 1) {
        if (glm::length(gradient) < 1e-4f) return -1;
        want = -dvec2(gradient);
    } else if (face == 2) {
        // Forest cover in eight directions at ~25 m: canopy biome (thinned by clearings) counts as forest.
        const double r = 25.0 / voxelSize_;
        for (int k = 0; k < 8; ++k) {
            const double a = k * 0.785398;
            const dvec2 dir(std::cos(a), std::sin(a));
            const double px = x + dir.x * r, pz = z + dir.y * r;
            const Composed c = compose(sampleRaw(px, pz), px, pz, false);
            const SurfaceBiome& b = surface_[c.biome];
            float forest = b.canopy ? 1.0f : 0.0f;
            if (forest > 0.0f && b.clearingScale > 0.0f)
                forest = 1.0f - smoothstep(b.clearingThreshold - 0.15f, b.clearingThreshold, vnoise(px, pz, b.clearingScale, 0xC1EA));
            want += dir * static_cast<double>(1.0f - forest);
        }
        if (glm::length(want) < 0.5) return -1;
    } else {
        return -1;
    }
    int best = 0;
    for (int r = 1; r < 4; ++r)
        if (glm::dot(fronts[r], want) > glm::dot(fronts[best], want)) best = r;
    return best;
}

float WorldGenerator::settleVillages(float h, double x, double z, bool* onPath, bool* inVillage) const {
    if (villageCell_ <= 0) return h;
    std::vector<const Village*> near;
    villagesNear(x, z, x, z, near);
    for (const Village* v : near) {
        const double d = glm::length(dvec2(x, z) - v->center);
        const float w = 1.0f - smoothstep(v->radius * 0.8f, v->radius * 1.3f, static_cast<float>(d));
        if (w <= 0) continue;
        h = glm::mix(h, v->baseHeight, w);
        if (inVillage && d < v->radius) *inVillage = true;
        if (onPath)
            for (const auto& [a, b] : v->paths)
                if (distToSegment({x, z}, a, b) < pathWidth_) *onPath = true;
    }
    return h;
}

// ------------------------------------------------------------------------------------------
// Settlements and points of interest
// ------------------------------------------------------------------------------------------

const WorldGenerator::Village& WorldGenerator::village(i64 cellX, i64 cellZ) const {
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    const u64 key = cellKey(-1, cellX, cellZ);
    {
        std::lock_guard lock(settlementMutex_);
        if (auto it = villages_.find(key); it != villages_.end()) return *it->second;
    }
    // Only one village, at the start (D-G23, the village is a placeholder): every other cell stays empty.
    auto v = std::make_unique<Village>(singleVillage_ && i64vec2(cellX, cellZ) != singleCell_ ? Village{} : buildVillage(cellX, cellZ));
    std::lock_guard lock(settlementMutex_);
    auto [it, inserted] = villages_.emplace(key, std::move(v));
    return *it->second;
}

WorldGenerator::Village WorldGenerator::buildVillage(i64 cellX, i64 cellZ) const {
    Village v;
    Rng rng(hash2(cellX, cellZ, static_cast<u64>(seed_) ^ 0x7111A6Eull));
    if (!rng.chance(villageChance_)) return v;
    v.center = dvec2((cellX + rng.range(0.25f, 0.75f)) * villageCell_, (cellZ + rng.range(0.25f, 0.75f)) * villageCell_);
    v.radius = villageRadius_ * rng.range(0.85f, 1.15f);
    const Composed c = compose(sampleRaw(v.center.x, v.center.y), v.center.x, v.center.y, false);
    if (std::find(villageBiomes_.begin(), villageBiomes_.end(), akinBiome(c.biome)) == villageBiomes_.end()) return v;
    if (c.rawHeight < std::max(seaLevel_, c.water) + 1.5f / voxelSize_ || c.river > 0.01f) return v;
    // Reject steep sites.
    float lo = c.rawHeight, hi = c.rawHeight;
    for (int i = 0; i < 8; ++i) {
        const double a = i * PI / 4;
        const dvec2 p = v.center + dvec2(std::cos(a), std::sin(a)) * static_cast<double>(v.radius);
        const Composed s = compose(sampleRaw(p.x, p.y), p.x, p.y, false);
        if (s.river > 0.01f || s.rawHeight < std::max(seaLevel_, s.water) + 0.5f / voxelSize_) return v;
        lo = std::min(lo, s.rawHeight);
        hi = std::max(hi, s.rawHeight);
    }
    if (hi - lo > 9.0f / voxelSize_) return v;
    v.baseHeight = std::round(c.rawHeight);
    v.seed = rng.next();
    v.name = singleName_.empty() ? VILLAGE_NAMES[v.seed % std::size(VILLAGE_NAMES)] : singleName_;

    const Structure& house = structures_.get(houseStructure_);
    const int count = rng.rangeInt(villageHousesMin_, villageHousesMax_);
    const float angle0 = rng.range(0, 2 * PI);
    for (int i = 0; i < count; ++i) {
        const float a = angle0 + i * 2 * PI / count + rng.range(-0.2f, 0.2f);
        const float dist = v.radius * rng.range(0.45f, 0.72f);
        House hs;
        hs.pos = v.center + dvec2(std::cos(a), std::sin(a)) * static_cast<double>(dist);
        hs.variant = static_cast<int>(rng.next() % house.variants.size());
        // Rotate so the door (model -Z) faces the village center.
        const dvec2 toCenter = glm::normalize(v.center - hs.pos);
        const dvec2 fronts[4] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
        int best = 0;
        for (int r = 1; r < 4; ++r)
            if (glm::dot(fronts[r], toCenter) > glm::dot(fronts[best], toCenter)) best = r;
        hs.rotation = best;
        const VoxelModel& m = house.variants[hs.variant].mips[0];
        hs.door = hs.pos + fronts[best] * static_cast<double>(m.anchor().z + 4);
        v.houses.push_back(hs);
        v.paths.push_back({v.center, hs.door});
        const dvec2 side(fronts[best].y, -fronts[best].x);
        v.lamps.push_back({hs.door + side * (1.8 / voxelSize_) + fronts[best] * (0.6 / voxelSize_), best});
    }
    v.valid = true;
    return v;
}

void WorldGenerator::villagesNear(double x0, double z0, double x1, double z1, std::vector<const Village*>& out) const {
    if (villageCell_ <= 0) return;
    const double margin = villageRadius_ * 1.6;
    const i64 cx0 = static_cast<i64>(std::floor((x0 - margin) / villageCell_));
    const i64 cx1 = static_cast<i64>(std::floor((x1 + margin) / villageCell_));
    const i64 cz0 = static_cast<i64>(std::floor((z0 - margin) / villageCell_));
    const i64 cz1 = static_cast<i64>(std::floor((z1 + margin) / villageCell_));
    for (i64 cz = cz0; cz <= cz1; ++cz)
        for (i64 cx = cx0; cx <= cx1; ++cx) {
            const Village& v = village(cx, cz);
            if (!v.valid) continue;
            const double r = v.radius * 1.3;
            if (v.center.x + r < x0 || v.center.x - r > x1 || v.center.y + r < z0 || v.center.y - r > z1) continue;
            out.push_back(&v);
        }
}

const WorldGenerator::Poi& WorldGenerator::poi(int type, i64 cellX, i64 cellZ) const {
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    const u64 key = cellKey(type, cellX, cellZ);
    {
        std::lock_guard lock(settlementMutex_);
        if (auto it = pois_.find(key); it != pois_.end()) return *it->second;
    }
    auto p = std::make_unique<Poi>(buildPoi(type, cellX, cellZ));
    std::lock_guard lock(settlementMutex_);
    auto [it, inserted] = pois_.emplace(key, std::move(p));
    return *it->second;
}

dvec2 WorldGenerator::poiStart(int type, i64 cellX, i64 cellZ, Rng& rng, float& roll) const {
    if (poiDefs_[type].shrine) { // planned (D-G39)
        dvec2 at(0.0);
        roll = shrineStart(poiDefs_[type], cellX, cellZ, at) ? 0.0f : 2.0f;
        return at;
    }
    rng = Rng(hash2(cellX, cellZ, static_cast<u64>(seed_) ^ (0x9017ull + poiDefs_[type].salt * 7919ull)));
    roll = rng.uniform();
    const double x = (cellX + rng.range(0.2f, 0.8f)) * poiDefs_[type].cellSize;
    const double z = (cellZ + rng.range(0.2f, 0.8f)) * poiDefs_[type].cellSize;
    return {x, z};
}

// Whether the place of this cell can touch the box at all. Places with cells of several kilometres would otherwise
// make every column near the cell build the hydrology tile around a point far away (D-G35).
bool WorldGenerator::poiReaches(int type, i64 cellX, i64 cellZ, double x0, double z0, double x1, double z1) const {
    const PoiDef& d = poiDefs_[type];
    if ((d.needsRock && !rockMap_) || (d.planetOnly && !land_)) return false;
    if (d.seek == PoiDef::Seek::Wall && !wallNearBox(x0, z0, x1, z1)) return false; // almost everywhere (D-G41)
    Rng rng(0);
    float roll = 0.0f;
    const dvec2 p = poiStart(type, cellX, cellZ, rng, roll);
    if (roll >= d.chance * (land_ ? poiMaxFactor_[type] : 1.0f)) return false;
    return p.x + d.reach >= x0 && p.x - d.reach <= x1 && p.y + d.reach >= z0 && p.y - d.reach <= z1;
}

// Moves a place to the spot it looks for (D-G35), staying inside its cell. `towards` points at what was found (water,
// track) or is zero.
bool WorldGenerator::seekPoi(const PoiDef& d, i64 cellX, i64 cellZ, double& x, double& z, dvec2& towards) const {
    const auto at = [&](dvec2 p) { return compose(sampleRaw(p.x, p.y), p.x, p.y, false); };
    const double inset = d.shrine ? 30.0 / voxelSize_ / d.cellSize : 0.02;
    const dvec2 lo = dvec2(cellX + inset, cellZ + inset) * d.cellSize, hi = dvec2(cellX + 1.0 - inset, cellZ + 1.0 - inset) * d.cellSize;
    const dvec2 start(x, z);
    const auto allowed = [&](dvec2 p) {
        return p.x > lo.x && p.y > lo.y && p.x < hi.x && p.y < hi.y && glm::length(p - start) <= d.seekRadius;
    };
    if (d.seek == PoiDef::Seek::Wall && d.joint.x > 0.0f) return seekFort(d, lo, hi, x, z, towards); // D-G55
    if (d.seek == PoiDef::Seek::Wall) return seekWall(x, z, towards, d.seekRadius, d.aligned) && allowed(dvec2(x, z));
    const double m = 1.0 / voxelSize_;
    if (d.seek == PoiDef::Seek::Summit) {
        // Pattern search uphill: big steps first, so small bumps on the way do not hold it.
        dvec2 p = start;
        float best = at(p).rawHeight;
        for (double step = d.seekRadius * 0.4; step > 6.0 * m;) {
            dvec2 next = p;
            for (int k = 0; k < 8; ++k) {
                const dvec2 q = p + dvec2(std::cos(k * 0.785398), std::sin(k * 0.785398)) * step;
                if (!allowed(q)) continue;
                if (const float h = at(q).rawHeight; h > best) best = h, next = q;
            }
            if (next == p) step *= 0.5;
            p = next;
        }
        float around = 0.0f;
        for (int k = 0; k < 12; ++k) {
            const dvec2 q = p + dvec2(std::cos(k * 0.523599), std::sin(k * 0.523599)) * d.seekRadius;
            around += at(q).rawHeight / 12.0f;
        }
        x = p.x, z = p.y;
        return best - around >= d.prominence;
    }
    if (d.seek == PoiDef::Seek::Flat) {
        // Of points on a spiral the one with the least relief around it; none if all touch water.
        float best = 1e30f;
        for (int i = 0; i < 28; ++i) {
            const double a = i * 2.39996, r = d.seekRadius * std::sqrt(i / 28.0);
            const dvec2 p = start + dvec2(std::cos(a), std::sin(a)) * r;
            if (!allowed(p)) continue;
            float lowest = 1e30f, highest = -1e30f;
            bool dry = true;
            for (int k = 0; k < 9 && dry; ++k) {
                const dvec2 q = k == 0 ? p : p + dvec2(std::cos(k * 0.785398), std::sin(k * 0.785398)) * static_cast<double>(d.seekGap) * (k % 2 ? 1.0 : 0.6);
                const Composed c = at(q);
                dry = c.river < 0.01f && c.rawHeight > std::max(seaLevel_, c.water) + 0.5f / voxelSize_;
                lowest = std::min(lowest, c.rawHeight), highest = std::max(highest, c.rawHeight);
            }
            if (dry && highest - lowest < best) best = highest - lowest, x = p.x, z = p.y;
        }
        return best < 1e29f;
    }
    // Stream or track: rings outwards, then the edge between the last dry point and the hit by bisection.
    const bool stream = d.seek == PoiDef::Seek::Stream;
    const auto hit = [&](dvec2 p) {
        const Composed c = at(p);
        if (stream) return c.waterKind == 1 && c.rawHeight < c.water;
        return c.river < 0.01f && onGroundFeature(p.x, p.y, c.biome, glm::length(c.gradient));
    };
    if (hit(start)) return false; // rare; the place needs a dry side to stand on
    const double ring = (stream ? 9.0 : 5.0) * m;
    for (double r = ring; r <= d.seekRadius; r += ring) {
        const int n = std::max(8, static_cast<int>(6.2832 * r / (ring * 2.0)));
        for (int k = 0; k < n; ++k) {
            const double a = k * 6.283185307 / n;
            const dvec2 dir(std::cos(a), std::sin(a));
            if (!allowed(start + dir * r) || !hit(start + dir * r)) continue;
            double dry = r - ring, wet = r;
            for (int i = 0; i < 6; ++i) (hit(start + dir * (dry + wet) * 0.5) ? wet : dry) = (dry + wet) * 0.5;
            // Across the bank, not along the line of sight: away from the wet side of a small circle around the edge.
            const dvec2 edge = start + dir * dry;
            dvec2 away(0.0);
            for (int j = 0; j < 12; ++j) {
                const dvec2 o(std::cos(j * 0.523599), std::sin(j * 0.523599));
                if (hit(edge + o * (2.5 * m))) away -= o;
            }
            away = glm::length(away) > 0.1 ? glm::normalize(away) : -dir;
            const dvec2 p = edge + away * static_cast<double>(d.seekGap);
            if (!(p.x > lo.x && p.y > lo.y && p.x < hi.x && p.y < hi.y) || hit(p)) return false;
            x = p.x, z = p.y;
            towards = -away;
            return true;
        }
    }
    return false;
}

WorldGenerator::Poi WorldGenerator::buildPoi(int type, i64 cellX, i64 cellZ) const {
    Poi p;
    const PoiDef& d = poiDefs_[type];
    if (d.needsRock && !rockMap_) return p; // rock forms belong to the rock map (D-G33)
    if (d.planetOnly && !land_) return p;
    if (d.shrine) return buildShrinePoi(d, type, cellX, cellZ);
    Rng rng(0);
    // Landscape type (D-G23): the chance differs per region; the same roll is compared after the position is known.
    float roll = 0.0f;
    const dvec2 start = poiStart(type, cellX, cellZ, rng, roll);
    if (roll >= d.chance * (land_ ? poiMaxFactor_[type] : 1.0f)) return p;
    return buildPoiAt(d, type, cellX, cellZ, start, roll, rng);
}

WorldGenerator::Poi WorldGenerator::buildPoiAt(const PoiDef& d, int type, i64 cellX, i64 cellZ, dvec2 start, float roll, Rng& rng) const {
    Poi p;
    double x = start.x, z = start.y;
    dvec2 towards(0.0);
    if (d.seek != PoiDef::Seek::None && !seekPoi(d, cellX, cellZ, x, z, towards)) return p;
    if (d.needsRock && std::find(d.rocks.begin(), d.rocks.end(), rockTypeAt(x, z)) == d.rocks.end()) return p;
    if (land_ && roll >= d.chance * landBlend(landscapeAt(x, z), [&](const LandFx& f) { return f.poi[type]; })) return p;
    bool inVillage = false;
    const Raw raw = sampleRaw(x, z);
    Composed c = compose(raw, x, z, false);
    c.height = settleVillages(c.rawHeight, x, z, nullptr, &inVillage);
    if (inVillage || (c.river > 0.01f && !d.span.on)) return p; // spans start at the bank
    if (c.height - c.regional < d.minHeight || c.height - c.regional > d.maxHeight) return p; // above the region (D-G19)
    if (c.rawHeight < d.elevation.x || c.rawHeight > d.elevation.y) return p;
    if (!d.span.on && c.rawHeight < std::max(seaLevel_, c.water) + 0.3f / voxelSize_) return p;
    if (!d.shrine && std::find(d.biomes.begin(), d.biomes.end(), c.biome) == d.biomes.end() &&
        std::find(d.biomes.begin(), d.biomes.end(), rootBiome(c.biome)) == d.biomes.end() &&
        std::find(d.biomes.begin(), d.biomes.end(), akinBiome(c.biome)) == d.biomes.end())
        return p;
    if (std::find(d.notIn.begin(), d.notIn.end(), rootBiome(c.biome)) != d.notIn.end()) return p; // D-G42
    const float slope = glm::length(c.gradient);
    if (slope < d.slope.x || slope > d.slope.y) return p;
    SiteInfo si;
    bool haveSite = false;
    if (d.site.active) {
        si = site(raw, c, x, z), haveSite = true;
        if (d.site.usesEdge) si.edge = edgeAt(raw, c.biome, x, z, c.rawHeight - c.lift);
        if (!rng.chance(std::min(1.0f, d.site.factor(si)))) return p;
    }
    // Keep away from the places of the types before this one (they never look at later ones, so this terminates).
    if (d.apart > 0.0)
        for (int t = 0; t < type; ++t) {
            const double cs = poiDefs_[t].cellSize, r = d.apart, m = r + poiDefs_[t].reach;
            for (i64 cz = static_cast<i64>(std::floor((z - m) / cs)); cz <= static_cast<i64>(std::floor((z + m) / cs)); ++cz)
                for (i64 cx = static_cast<i64>(std::floor((x - m) / cs)); cx <= static_cast<i64>(std::floor((x + m) / cs)); ++cx) {
                    if (!poiReaches(t, cx, cz, x - r, z - r, x + r, z + r)) continue;
                    const Poi& o = poi(t, cx, cz);
                    if (o.valid && glm::length(dvec2(o.center.x - x, o.center.z - z)) < r + o.extent) return p;
                }
        }
    p.center = dvec3(x, c.height, z);
    p.type = type;

    // Members: one at the center, or a field of several in a few loose groups.
    // Single landmarks draw their random numbers exactly as before fields existed (variant, rotation), so existing
    // towers, stone circles etc. keep their look.
    if (d.span.on) {
        laySpan(p, d, dvec2(x, z), towards, rng);
        if (p.valid) surroundPoi(p, d, cellX, cellZ, rng);
        return p;
    }
    if (d.lane && planet_) {
        layLane(p, d, c, rng);
        if (p.valid) surroundPoi(p, d, cellX, cellZ, rng);
        return p;
    }
    const int count = d.count.x >= d.count.y ? d.count.x : rng.rangeInt(d.count.x, d.count.y);
    std::vector<dvec2> groups;
    if (count > 1) {
        const int ng = d.groups > 0 ? d.groups : count / 6 + 1;
        for (int g = 0; g < ng; ++g) {
            const float a = rng.range(0.0f, 6.2831853f), r = d.spread * std::sqrt(rng.uniform()) * 0.6f;
            groups.push_back(dvec2(x + std::cos(a) * r, z + std::sin(a) * r));
        }
    }
    for (int i = 0; i < count; ++i) {
        double mx = x, mz = z;
        const bool center = i == 0 && d.centerpiece >= 0; // a field around something (D-G37)
        const int structure = center ? d.centerpiece : d.structures.size() == 1 ? d.structures[0] : d.structures[rng.next() % d.structures.size()];
        const Structure& s = structures_.get(structure);
        const int variant = static_cast<int>(rng.next() % s.variants.size());
        const int rotation = rng.rangeInt(0, 3);
        if (count > 1 && !center) {
            const dvec2 g = groups[static_cast<size_t>(i) % groups.size()];
            const float a = rng.range(0.0f, 6.2831853f), r = d.spread * 0.45f * std::sqrt(rng.uniform());
            mx = g.x + std::cos(a) * r, mz = g.y + std::sin(a) * r;
        }
        const double rad = s.radiusMeters / voxelSize_;
        bool clash = false; // members must not overlap (radiusMeters bounds the model box, the rock itself is smaller)
        for (size_t k = 0; k < p.members.size() && !clash; ++k)
            clash = glm::length(dvec2(mx - p.members[k].anchor.x, mz - p.members[k].anchor.z)) <
                    (p.reserveRadius[k] - d.reserve + rad) * 0.55;
        if (clash) continue;
        Composed mc = c;
        if (count > 1) {
            mc = compose(sampleRaw(mx, mz), mx, mz, false);
            bool memberInVillage = false;
            mc.height = settleVillages(mc.rawHeight, mx, mz, nullptr, &memberInVillage);
            if (memberInVillage || mc.river > 0.01f || mc.rawHeight < std::max(seaLevel_, mc.water) + 0.3f / voxelSize_)
                continue;
            if (onGroundFeature(mx, mz, mc.biome, glm::length(mc.gradient))) continue;
        }
        float ground = mc.height;
        if (d.footprint || d.pad > 0) { // mean ground under the model; its footing reaches below the anchor and fills the low side
            for (int k = 0; k < 8; ++k) {
                const double a = k * 0.785398, rr = d.pad > 0 ? d.pad * 0.6 : rad * 0.5;
                const double px = mx + std::cos(a) * rr, pz = mz + std::sin(a) * rr;
                ground += compose(sampleRaw(px, pz), px, pz, false).rawHeight;
            }
            ground /= 9.0f;
        }
        Placement pl;
        pl.structure = structure;
        pl.variant = variant;
        pl.rotation = rotation;
        if (d.face == 3 && glm::length(towards) > 0.0) pl.rotation = faceRotation(1, mx, mz, vec2(-towards));
        else if (d.face != 0)
            if (const int r = faceRotation(d.face, mx, mz, mc.gradient); r >= 0) pl.rotation = r;
        if (d.turned >= 0) pl.rotation = d.turned;
        if (d.pad > 0) p.pads.push_back({dvec2(static_cast<double>(static_cast<i64>(mx)), static_cast<double>(static_cast<i64>(mz))), ground, d.pad, d.padBlend, d.padGrass, d.relief, planet_ != nullptr});
        pl.dry = dunes_.enabled && sandDrift(c.biome, 0, 0) > 0.0f;
        if (d.sandPad > 0)
            if (const float sand = sandDrift(c.biome, static_cast<i64>(mx), static_cast<i64>(mz)); sand > 0.0f) {
                Pad pad{dvec2(static_cast<double>(static_cast<i64>(mx)), static_cast<double>(static_cast<i64>(mz))), ground, d.sandPad, d.sandPad, 1.0f, 0.0f, true};
                pad.level = false, pad.drift = sand;
                p.pads.push_back(pad);
            }
        if (d.pad > 0 && dunes_.enabled && !d.shrine) p.pads.back().drift = sandDrift(c.biome, static_cast<i64>(mx), static_cast<i64>(mz));
        pl.anchor = i64vec3(static_cast<i64>(mx), static_cast<i64>(std::ceil(ground - 0.5f)) - s.sink, static_cast<i64>(mz));
        if (mossOn_ != AIR) {
            if (!haveSite) si = site(raw, c, x, z), haveSite = true;
            pl.moss = mossStrength(si);
            pl.hang = hangStrength(si, mx, mz, ground, s);
        }
        p.members.push_back(pl);
        p.reserveRadius.push_back(static_cast<float>(rad) + d.reserve);
        p.extent = std::max(p.extent, static_cast<float>(glm::length(dvec2(mx - x, mz - z)) + rad + d.reserve));
    }
    p.valid = !p.members.empty();
    if (p.valid && planet_) surroundPoi(p, d, cellX, cellZ, rng);
    return p;
}

constexpr float FOOT_CELL = 0.4f; // m
constexpr float THIN_BAND = 2.2f;  // width of the thinned forest around a place, times its clear distance

// Ground plans of the models that places use (D-G36): columns with anything solid between the ground and 2.2 m.
void WorldGenerator::buildFootprints() {
    std::vector<int> ids, spans; // bays have their origin on the deck: what counts is the pier below the arches
    for (const PoiDef& d : poiDefs_)
        if (d.span.on) spans.insert(spans.end(), d.structures.begin(), d.structures.end());
    for (const PoiDef& d : poiDefs_) {
        for (int s : d.structures) ids.push_back(s);
        if (d.centerpiece >= 0) ids.push_back(d.centerpiece);
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    std::vector<std::vector<Footprint>> made(ids.size());
    std::atomic<size_t> next{0};
    const int cell = std::max(1, static_cast<int>(std::lround(FOOT_CELL / voxelSize_)));
    const int high = static_cast<int>(std::ceil(2.2f / voxelSize_));
    auto worker = [&] {
        for (size_t i; (i = next.fetch_add(1)) < ids.size();)
            for (const StructureVariant& v : structures_.get(ids[i]).variants) {
                const VoxelModel& m = v.mips[0];
                const ivec3 sz = m.size(), a = m.anchor();
                Footprint f;
                f.size = ivec2((sz.x + cell - 1) / cell, (sz.z + cell - 1) / cell);
                f.anchor = ivec2(a.x, a.z); // voxels
                f.dist.assign(static_cast<size_t>(f.size.x) * f.size.y, 255);
                for (int z = 0; z < sz.z; ++z)
                    for (int x = 0; x < sz.x; ++x) {
                        u8& d = f.dist[x / cell + static_cast<size_t>(z / cell) * f.size.x];
                        if (d == 0) continue;
                        const bool pier = std::find(spans.begin(), spans.end(), ids[i]) != spans.end();
                        const int y0 = pier ? 0 : a.y, y1 = pier ? a.y - static_cast<int>(5.0f / voxelSize_) : std::min(sz.y, a.y + high);
                        for (int y = y0; y < y1; ++y) {
                            if (m.brickEmpty(x >> 3, y >> 3, z >> 3)) { y |= 7; continue; }
                            const MaterialId mat = m.get(x, y, z);
                            if (mat != AIR && !mats_.isPlant(mat)) { d = 0; break; }
                        }
                    }
                // Two-pass city/diagonal distance, in cells.
                const auto at = [&](int x, int z) -> int { return x < 0 || z < 0 || x >= f.size.x || z >= f.size.y ? 255 : f.dist[x + static_cast<size_t>(z) * f.size.x]; };
                const auto relax = [&](int x, int z, int dx) {
                    int d = at(x, z);
                    const int dz = dx; // direction of the pass
                    d = std::min({d, at(x + dx, z) + 1, at(x, z + dz) + 1, at(x + dx, z + dz) + 1, at(x - dx, z + dz) + 1});
                    f.dist[x + static_cast<size_t>(z) * f.size.x] = static_cast<u8>(std::min(d, 255));
                };
                for (int z = 0; z < f.size.y; ++z)
                    for (int x = 0; x < f.size.x; ++x) relax(x, z, -1);
                for (int z = f.size.y - 1; z >= 0; --z)
                    for (int x = f.size.x - 1; x >= 0; --x) relax(x, z, 1);
                made[i].push_back(std::move(f));
            }
    };
    {
        const unsigned threads = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
        std::vector<std::future<void>> pool;
        for (unsigned t = 1; t < threads; ++t) pool.push_back(std::async(std::launch::async, worker));
        worker();
        for (auto& f : pool) f.get();
    }
    for (size_t i = 0; i < ids.size(); ++i) footprints_[ids[i]] = std::move(made[i]);
}

// Distance (voxels) from a point to the solid parts of a placed model; outside its box a lower bound plus the way to it.
float WorldGenerator::footprintDistance(const Placement& p, double x, double z) const {
    const auto it = footprints_.find(p.structure);
    if (it == footprints_.end()) return 0.0f;
    const Footprint& f = it->second[p.variant];
    const float cell = std::max(1.0f, std::round(FOOT_CELL / voxelSize_));
    const ivec2 l = inverseRotateXZ(static_cast<int>(std::floor(x)) - static_cast<int>(p.anchor.x), static_cast<int>(std::floor(z)) - static_cast<int>(p.anchor.z), p.rotation) + f.anchor;
    const vec2 c = vec2(l) / cell;
    const vec2 q = glm::clamp(c, vec2(0.0f), vec2(f.size) - 1.0f);
    const float inside = f.dist[static_cast<int>(q.x) + static_cast<size_t>(q.y) * f.size.x];
    return (inside + glm::length(c - q)) * cell;
}

// Everything that ties a place to its surroundings (D-G36): fallen stones and rubble that lie on the real ground around
// it, denser towards the walls, and an old track from its front to the next one.
void WorldGenerator::surroundPoi(Poi& p, const PoiDef& d, i64 cellX, i64 cellZ, Rng& rng) const {
    const auto groundAtPoint = [&](double x, double z, Composed& c) {
        c = compose(sampleRaw(x, z), x, z, false);
        return applyPads(c.rawHeight, x, z, p.pads);
    };
    static const dvec2 fronts[4] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
    if (d.path > 0.0) {
        const Placement& m = p.members[0];
        const dvec2 a(m.anchor.x, m.anchor.z), f = fronts[m.rotation];
        dvec2 from = a;
        while (footprintDistance(m, from.x, from.y) < 4.0f || glm::length(from - a) < d.pad * 0.5) {
            from += f * (0.5 / voxelSize_);
            if (glm::length(from - a) > structures_.get(m.structure).radiusMeters / voxelSize_ * 1.3) break;
        }
        PoiDef track;
        track.cellSize = d.cellSize, track.seek = PoiDef::Seek::Track, track.seekRadius = d.path;
        double x = from.x + f.x * d.path * 0.35, z = from.y + f.y * d.path * 0.35;
        dvec2 towards(0.0);
        const bool found = seekPoi(track, cellX, cellZ, x, z, towards);
        const dvec2 to(x, z), side(-(to - from).y, (to - from).x);
        dvec2 prev = from;
        const int n = 6;
        const float bend = rng.range(-0.16f, 0.16f), wave = rng.range(-0.07f, 0.07f);
        for (int i = 1; i <= n; ++i) {
            const double t = static_cast<double>(i) / n;
            const dvec2 q = glm::mix(from, to, t) + side * (std::sin(t * 3.14159) * bend + std::sin(t * 6.28318) * wave);
            Composed c = compose(sampleRaw(q.x, q.y), q.x, q.y, false);
            if (c.rawHeight < std::max(seaLevel_, c.water) + 0.3f / voxelSize_) break; // ends at the water
            p.paths.push_back({prev, q});
            prev = q;
            if (!found && i >= n - 1) break;
        }
        for (const auto& [u, v] : p.paths) p.extent = std::max(p.extent, static_cast<float>(glm::length(v - dvec2(p.center.x, p.center.z))));
    }
    for (const PoiDef::Apron& ap : d.apron) {
        const Structure& s = structures_.get(ap.structure);
        const int count = rng.rangeInt(ap.count.x, ap.count.y);
        for (int i = 0; i < count; ++i) {
            const Placement& host = p.members[rng.next() % p.members.size()];
            const double r = structures_.get(host.structure).radiusMeters / voxelSize_ + ap.distance.y;
            const float want = glm::mix(ap.distance.x, ap.distance.y, rng.uniform() * rng.uniform()); // most of them close
            for (int attempt = 0; attempt < 24; ++attempt) {
                const double x = static_cast<double>(host.anchor.x) + rng.range(-1.0f, 1.0f) * r, z = static_cast<double>(host.anchor.z) + rng.range(-1.0f, 1.0f) * r;
                if (std::abs(footprintDistance(host, x, z) - want) > 5.0f) continue;
                bool clash = poiPathDistance(p.paths, x, z) < 1.2f / voxelSize_;
                for (const Placement& o : p.members) clash |= &o != &host && footprintDistance(o, x, z) < ap.distance.x;
                Composed c;
                const float h = groundAtPoint(x, z, c);
                if (clash || h < std::max(seaLevel_, c.water) + 0.3f / voxelSize_) break;
                Placement pl;
                pl.structure = ap.structure;
                pl.variant = static_cast<int>(rng.next() % s.variants.size());
                pl.rotation = rng.rangeInt(0, 3);
                pl.moss = p.members[0].moss, pl.dry = p.members[0].dry;
                pl.anchor = i64vec3(static_cast<i64>(x), static_cast<i64>(std::ceil(h - 0.5f)) - s.sink, static_cast<i64>(z));
                p.apron.push_back(pl);
                p.extent = std::max(p.extent, static_cast<float>(glm::length(dvec2(x - p.center.x, z - p.center.z)) + s.radiusMeters / voxelSize_));
                break;
            }
        }
    }
}

// Deserted village (D-G36): houses on both sides of a bending lane that runs along the slope, each at its own height.
void WorldGenerator::layLane(Poi& p, const PoiDef& d, const Composed& c, Rng& rng) const {
    const bool alongX = std::abs(c.gradient.x) < std::abs(c.gradient.y);
    const dvec2 axis = alongX ? dvec2(1, 0) : dvec2(0, 1), side = alongX ? dvec2(0, 1) : dvec2(1, 0), center(p.center.x, p.center.z);
    const u64 seed = rng.next();
    const auto lane = [&](double s) {
        return center + axis * s + side * (5.0 / voxelSize_ * std::sin(s * voxelSize_ * 0.045 + static_cast<double>(seed % 7)) + 2.5 / voxelSize_ * std::sin(s * voxelSize_ * 0.11 + static_cast<double>(seed % 5)));
    };
    const auto dry = [&](const Composed& q) { return q.rawHeight > std::max(seaLevel_, q.water) + 0.5f / voxelSize_ && q.river < 0.01f; };
    const int count = rng.rangeInt(d.count.x, d.count.y);
    const double half = d.laneSpacing * (count - 1) * 0.25;
    const double step = 5.0 / voxelSize_;
    for (double s = -half - 4.0 * step; s < half + 4.0 * step; s += step) {
        const dvec2 a = lane(s), b = lane(s + step);
        if (dry(compose(sampleRaw(b.x, b.y), b.x, b.y, false))) p.paths.push_back({a, b});
    }
    const auto add = [&](int structure, dvec2 at, int rotation, float pad, float blend) {
        const Composed q = compose(sampleRaw(at.x, at.y), at.x, at.y, false);
        if (!dry(q) || glm::length(q.gradient) > 0.3f) return;
        float ground = q.rawHeight;
        for (int k = 0; k < 8; ++k) {
            const dvec2 e = at + dvec2(std::cos(k * 0.785398), std::sin(k * 0.785398)) * static_cast<double>(pad * 0.6f);
            ground += compose(sampleRaw(e.x, e.y), e.x, e.y, false).rawHeight;
        }
        ground /= 9.0f;
        const Structure& st = structures_.get(structure);
        Placement pl;
        pl.structure = structure;
        pl.variant = static_cast<int>(rng.next() % st.variants.size());
        pl.rotation = rotation;
        pl.anchor = i64vec3(static_cast<i64>(at.x), static_cast<i64>(std::ceil(ground - 0.5f)) - st.sink, static_cast<i64>(at.y));
        if (mossOn_ != AIR) pl.moss = mossStrength(site(sampleRaw(at.x, at.y), q, at.x, at.y));
        p.pads.push_back({dvec2(pl.anchor.x, pl.anchor.z), ground, pad, blend, d.padGrass, d.relief * 0.7f, true});
        if (dunes_.enabled) p.pads.back().drift = sandDrift(q.biome, static_cast<i64>(at.x), static_cast<i64>(at.y));
        const double rad = st.radiusMeters / voxelSize_;
        p.members.push_back(pl);
        p.reserveRadius.push_back(static_cast<float>(rad) + d.reserve);
        p.extent = std::max(p.extent, static_cast<float>(glm::length(at - center) + rad + d.reserve));
    };
    if (d.centerpiece >= 0) add(d.centerpiece, lane(0.0) + side * (3.2 / voxelSize_), rng.rangeInt(0, 3), 1.6f / voxelSize_, 3.0f / voxelSize_);
    for (int i = 0; i < count; ++i) {
        const double s = -half + (i / 2) * d.laneSpacing + (i % 2) * d.laneSpacing * 0.4 + rng.range(-1.5f, 1.5f) / voxelSize_;
        const double sgn = i % 2 ? 1.0 : -1.0;
        if (std::abs(s) < d.laneSpacing * 0.45 && sgn > 0.0) continue; // open space at the well
        const dvec2 at = lane(s) + side * sgn * (d.laneSetback + rng.range(-1.2f, 2.5f) / voxelSize_);
        add(d.structures[rng.next() % d.structures.size()], at, faceRotation(1, at.x, at.y, vec2(side * sgn)), d.pad, d.padBlend);
    }
    p.valid = p.members.size() >= 6;
}

// Circles (x, z, radius; voxels) that keep vegetation and cave entrances away: villages and every POI member whose
// circle overlaps the box. Gathered once per column (collectPlacements) instead of per candidate: with many POI types
// the per-candidate cell lookups (each behind the settlement mutex) cost ~10 % of chunk generation (D-G10).
void WorldGenerator::reservedCircles(double x0, double z0, double x1, double z1, std::vector<dvec3>& out, int types) const {
    std::vector<const Village*> near;
    villagesNear(x0, z0, x1, z1, near);
    for (const Village* v : near) out.push_back(dvec3(v->center.x, v->center.y, v->radius * 1.05));
    for (size_t t = 0; t < std::min(poiDefs_.size(), static_cast<size_t>(types)); ++t) {
        const PoiDef& d = poiDefs_[t];
        const i64 cx0 = static_cast<i64>(std::floor(x0 / d.cellSize)) - 1, cx1 = static_cast<i64>(std::floor(x1 / d.cellSize)) + 1;
        const i64 cz0 = static_cast<i64>(std::floor(z0 / d.cellSize)) - 1, cz1 = static_cast<i64>(std::floor(z1 / d.cellSize)) + 1;
        for (i64 cz = cz0; cz <= cz1; ++cz)
            for (i64 cx = cx0; cx <= cx1; ++cx) {
                if (!poiReaches(static_cast<int>(t), cx, cz, x0, z0, x1, z1)) continue;
                const Poi& p = poi(static_cast<int>(t), cx, cz);
                if (!p.valid || p.center.x + p.extent < x0 || p.center.x - p.extent > x1 || p.center.z + p.extent < z0 ||
                    p.center.z - p.extent > z1)
                    continue;
                for (size_t k = 0; k < p.members.size(); ++k) {
                    const double r = p.reserveRadius[k];
                    const dvec2 a(p.members[k].anchor.x, p.members[k].anchor.z);
                    if (a.x + r < x0 || a.x - r > x1 || a.y + r < z0 || a.y - r > z1) continue;
                    out.push_back(dvec3(a.x, a.y, r));
                }
            }
    }
}

static bool insideCircles(const std::vector<dvec3>& circles, double x, double z) {
    for (const dvec3& c : circles)
        if ((x - c.x) * (x - c.x) + (z - c.y) * (z - c.y) < c.z * c.z) return true;
    return false;
}

void WorldGenerator::reservesNear(double x0, double z0, double x1, double z1, std::vector<Reserve>& out) const {
    if (!planet_) {
        std::vector<dvec3> circles;
        reservedCircles(x0, z0, x1, z1, circles);
        for (const dvec3& c : circles) out.push_back({c, nullptr, vec3(0.0f)});
        return;
    }
    std::vector<const Village*> near;
    villagesNear(x0, z0, x1, z1, near);
    for (const Village* v : near) out.push_back({dvec3(v->center.x, v->center.y, v->radius * 1.05), nullptr, vec3(0.0f)});
    for (size_t t = 0; t < poiDefs_.size(); ++t) {
        const PoiDef& d = poiDefs_[t];
        const i64 cx0 = static_cast<i64>(std::floor((x0 - d.reach) / d.cellSize)), cx1 = static_cast<i64>(std::floor((x1 + d.reach) / d.cellSize));
        const i64 cz0 = static_cast<i64>(std::floor((z0 - d.reach) / d.cellSize)), cz1 = static_cast<i64>(std::floor((z1 + d.reach) / d.cellSize));
        for (i64 cz = cz0; cz <= cz1; ++cz)
            for (i64 cx = cx0; cx <= cx1; ++cx) {
                if (!poiReaches(static_cast<int>(t), cx, cz, x0, z0, x1, z1)) continue;
                const Poi& p = poi(static_cast<int>(t), cx, cz);
                if (!p.valid) continue;
                for (const Placement& m : p.members) {
                    const double r = structures_.get(m.structure).radiusMeters / voxelSize_ * 1.42 + d.clear.x * (1.0f + THIN_BAND);
                    if (m.anchor.x + r < x0 || m.anchor.x - r > x1 || m.anchor.z + r < z0 || m.anchor.z - r > z1) continue;
                    out.push_back({dvec3(m.anchor.x, m.anchor.z, r), &m, d.clear});
                }
            }
    }
}

// Role of the vegetation layer: 1 canopy, 2 understory, 0 floor.
bool WorldGenerator::blockedByPlace(const std::vector<Reserve>& reserves, int role, double x, double z) const {
    for (const Reserve& r : reserves) {
        if ((x - r.circle.x) * (x - r.circle.x) + (z - r.circle.y) * (z - r.circle.y) >= r.circle.z * r.circle.z) continue;
        if (!r.model) return true;
        const float d = footprintDistance(*r.model, x, z);
        if (role != 1) {
            if (d < (role == 2 ? r.clear.y : r.clear.z)) return true;
            continue;
        }
        // The forest thins out towards the place instead of ending at a line.
        const float near = (d - r.clear.x) / (r.clear.x * THIN_BAND);
        if (near < 0.0f || (near < 1.0f && hashToFloat(hash2(static_cast<i64>(std::floor(x)), static_cast<i64>(std::floor(z)), 0xE0B4)) > 0.15f + 0.85f * near * near)) return true;
    }
    return false;
}

bool WorldGenerator::reserved(double x, double z) const {
    std::vector<dvec3> circles;
    reservedCircles(x, z, x, z, circles);
    return insideCircles(circles, x, z);
}

// ------------------------------------------------------------------------------------------
// Columns
// ------------------------------------------------------------------------------------------

std::shared_ptr<const WorldGenerator::Column> WorldGenerator::column(int level, i64 cx, i64 cz) const {
    const u64 key = columnKey(level, cx, cz);
    {
        std::lock_guard lock(columnMutex_);
        if (auto it = columns_.find(key); it != columns_.end() && !(it->second.first->dunes && it->second.first->sandShift != sandShift_)) {
            columnLru_.splice(columnLru_.begin(), columnLru_, it->second.second);
            return it->second.first;
        }
    }
    std::shared_ptr<const Column> col = buildColumn(level, cx, cz);
    std::lock_guard lock(columnMutex_);
    if (auto it = columns_.find(key); it != columns_.end()) {
        if (col->dunes) it->second.first = col; // the dunes have moved since (D-G51)
        return it->second.first;
    }
    columnLru_.push_front(key);
    columns_.emplace(key, std::make_pair(col, columnLru_.begin()));
    while (columns_.size() > COLUMN_CACHE_SIZE) {
        columns_.erase(columnLru_.back());
        columnLru_.pop_back();
    }
    return col;
}

std::shared_ptr<WorldGenerator::Column> WorldGenerator::buildColumn(int level, i64 cx, i64 cz) const {
    constexpr int N = CHUNK_SIZE;
    constexpr int NP = N + 2; // one sample border for slopes
    const int step = 1 << level;
    const i64 x0 = cx * N * step, z0 = cz * N * step;
    const i64 bx = x0 - step, bz = z0 - step;

    std::array<std::array<float, NP * NP>, 9> raw;
    const NoiseField* fields[9] = {&nCont_, &nHills_, &nMountMask_, &nMount_, &nRiver_,
                                   &nTemp_, &nHumid_, &nDetail_, &nStrata_};
    for (int i = 0; i < 9; ++i) fields[i]->grid2D(raw[i].data(), bx, bz, NP, NP, step);
    std::array<PlanetSample, NP * NP> planetH;
    planetGrid(planetH.data(), bx, bz, NP, NP, step);

    std::array<std::array<float, NP * NP>, 4> groundN;
    const NoiseField* gfields[4] = {&nTrail_, &nOldPath_, &nMud_, &nGroundMask_};
    for (int i = 0; i < 4; ++i) gfields[i]->grid2D(groundN[i].data(), bx, bz, NP, NP, step);

    std::array<float, NP * NP> heights;
    std::array<int, NP * NP> biomes;
    std::array<float, NP * NP> lifts;
    std::array<Raw, NP * NP> raws;
    std::array<float, NP * NP> rivers;
    std::array<float, NP * NP> waters;
    std::array<u8, NP * NP> waterKinds;
    std::array<float, NP * NP> strata;
    std::array<SiteInfo, N * N> sites;
    std::array<float, N * N> curtains, crags;
    std::array<u8, N * N> faces; // RockFace (D-G54)
    std::array<u8, N * N> foams;
    std::array<u8, N * N> springs;
    std::array<SpotHit, N * N> spots;
    std::array<WaterStage, N * N> stages; // D-W51
    const float curtainThick = std::max(curtainThick_, static_cast<float>(step));
    const float shift = sandShift_;
    bool dunes = false;
    std::array<float, N * N> still;
    const SandScope sand(shift); // D-G51; what is remembered per cell (places, spots) steps out of it again
    for (int j = 0; j < NP; ++j)
        for (int i = 0; i < NP; ++i) {
            const int k = i + j * NP;
            Raw r{raw[0][k], raw[1][k], raw[2][k], raw[3][k], raw[4][k], raw[5][k], raw[6][k], raw[7][k], raw[8][k]};
            applyPlanet(r, planetH[k]);
            raw[5][k] = r.temp, raw[6][k] = r.humid; // later passes read the climate from here
            raws[k] = r;
            Composed c = compose(r, static_cast<double>(bx + i * step), static_cast<double>(bz + j * step), false);
            const SpotHit spot = applySpots(c, static_cast<double>(bx + i * step), static_cast<double>(bz + j * step), level); // D-G44
            heights[k] = c.rawHeight;
            dunes |= c.dunes;
            if (i > 0 && j > 0 && i <= N && j <= N) still[(i - 1) + (j - 1) * N] = c.dunes ? c.still : 1e30f;
            biomes[k] = c.biome;
            lifts[k] = c.lift;
            rivers[k] = c.river;
            waters[k] = std::max(c.water, seaLevel_);
            waterKinds[k] = c.water > seaLevel_ ? c.waterKind : 0;
            strata[k] = c.strata;
            if (i > 0 && j > 0 && i <= N && j <= N) {
                const int o = (i - 1) + (j - 1) * N;
                crags[o] = c.crag;
                faces[o] = c.face;
                spots[o] = spot;
                sites[o] = site(r, c, static_cast<double>(bx + i * step), static_cast<double>(bz + j * step));
                curtains[o] = c.fallDist < curtainThick ? c.fallTop : -1e30f;
                foams[o] = static_cast<u8>(std::clamp(c.foam, 0.0f, 1.0f) * 255.0f);
                springs[o] = static_cast<u8>(std::clamp(c.spring, 0.0f, 1.0f) * 255.0f);
                stages[o] = c.stage;
            }
        }

    auto col = std::make_shared<Column>();
    col->dunes = dunes, col->sandShift = shift;
    col->minHeight = 1e30f;
    col->maxHeight = -1e30f;
    col->maxWater = seaLevel_;
    // Settlements: only evaluate the expensive per-sample work if a village is nearby.
    std::vector<const Village*> near;
    villagesNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + N * step),
                 static_cast<double>(z0 + N * step), near);
    // Built places (D-G15): levelled pads, gathered once per column like the villages.
    std::vector<Pad> pads;
    padsNear(static_cast<double>(bx), static_cast<double>(bz), static_cast<double>(bx + NP * step),
             static_cast<double>(bz + NP * step), pads);
    if (!near.empty() || !pads.empty())
        for (int j = 0; j < NP; ++j)
            for (int i = 0; i < NP; ++i) {
                const int k = i + j * NP;
                const double x = static_cast<double>(bx + i * step), z = static_cast<double>(bz + j * step);
                const float h = applyPads(near.empty() ? heights[k] : settleVillages(heights[k], x, z, nullptr, nullptr), x, z, pads);
                if (h != heights[k]) {
                    heights[k] = h;
                    const float temp = raw[5][k] * 0.5f + 0.5f, humid = raw[6][k] * 0.5f + 0.5f;
                    biomes[k] = climateBiome(selectBiome(seenHeight(h, lifts[k]), temp, humid, raw[7][k] * 0.03f), raws[k], h, raw[7][k] * 0.03f);
                }
            }

    // Border wall (D-G41): its ditch lowers the ground.
    const WallLine wallMid = wallLine(dvec2(static_cast<double>(x0) + 0.5 * N * step, static_cast<double>(z0) + 0.5 * N * step), 0.72 * N * step + 12.0 / voxelSize_);
    const bool wallHere = wallMid.near && level <= 5;
    const auto wallFrom = [&](dvec2 p, double reach) { // straight within a small column, else its own line per cell
        if (level > 2) return wallLine(p, reach);
        WallLine l = wallMid;
        l.value += glm::dot(l.gradient, p - dvec2(static_cast<double>(x0) + 0.5 * N * step, static_cast<double>(z0) + 0.5 * N * step));
        l.near = std::abs(l.value) < reach * glm::length(l.gradient);
        return l;
    };
    if (wallHere && level <= 3)
        for (int j = 0; j < NP; ++j)
            for (int i = 0; i < NP; ++i) {
                const dvec2 p(static_cast<double>(bx + i * step), static_cast<double>(bz + j * step));
                if (const WallLine l = wallFrom(p, 11.0 / voxelSize_); l.near) heights[i + j * NP] -= ditchDepth(p, l);
            }

    Segments poiPaths; // tracks to the places (D-G36)
    if (planet_) poiPathsNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + N * step), static_cast<double>(z0 + N * step), poiPaths);
    // Game trails (D-G7) only near the player and only if a trail can pass through this column at all.
    const bool gameTrailsHere = level <= 2 && hydro_->gameTrailsInBox(static_cast<double>(x0), static_cast<double>(z0),
                                                                      static_cast<double>(x0 + N * step),
                                                                      static_cast<double>(z0 + N * step));
    const auto patrolTrack = [&](int i, int j) { // worn track behind the wall
        if (!wallHere) return 1e9f;
        const dvec2 p(static_cast<double>(x0 + i * step), static_cast<double>(z0 + j * step));
        const WallLine l = wallFrom(p, 9.0 / voxelSize_);
        if (!l.near || wallStretch(p) < 0.25f) return 1e9f;
        const float d = static_cast<float>(l.value / glm::length(l.gradient)) + (5.4f + 0.9f * vnoise(p.x, p.y, 22.0f / voxelSize_, 0xB0E0)) / voxelSize_;
        return std::abs(d) * (1.0f + 0.25f * vnoise(p.x, p.y, 4.0f / voxelSize_, 0xE0B3));
    };
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const int k = (i + 1) + (j + 1) * NP;
            const int o = i + j * N;
            const float h = heights[k];
            col->height[o] = h;
            col->biome[o] = static_cast<BiomeId>(biomes[k]);
            col->strata[o] = strata[k];
            const float dx = (heights[k + 1] - heights[k - 1]) * 0.5f;
            const float dz = (heights[k + NP] - heights[k - NP]) * 0.5f;
            col->slope[o] = std::sqrt(dx * dx + dz * dz) / static_cast<float>(step);
            // Bare rock on the tops of rock towers, soil only in patches (D-G33): counts as a face of the cliff.
            if (crags[o] > 2.0f / voxelSize_ &&
                vnoise(static_cast<double>(x0 + i * step), static_cast<double>(z0 + j * step), 4.5f / voxelSize_, 0xC1A6) +
                        0.4f * vnoise(static_cast<double>(x0 + i * step), static_cast<double>(z0 + j * step), 1.2f / voxelSize_, 0xC1A7) > -0.12f)
                col->slope[o] = std::max(col->slope[o], 2.0f);
            if (faces[o]) col->slope[o] = std::max(col->slope[o], 2.0f); // the bare rock of an inselberg (D-G54)
            u8 flags = 0;
            u8 extra = 0;
            col->water[o] = waters[k];
            col->waterKind[o] = waterKinds[k];
            col->maxWater = std::max(col->maxWater, waters[k]);
            col->curtain[o] = curtains[o];
            col->foam[o] = foams[o];
            col->spring[o] = springs[o];
            col->maxWater = std::max(col->maxWater, curtains[o]);
            if (h < waters[k] + 0.3f / voxelSize_ && (rivers[k] > 0.3f || waters[k] > seaLevel_)) flags |= COL_RIVERBED;
            if (!(flags & COL_RIVERBED) && h > waters[k] + 0.4f / voxelSize_ && rivers[k] < 0.2f) {
                auto iso = [&](const std::array<float, NP * NP>& n) {
                    const float gx = (n[k + 1] - n[k - 1]) / (2.0f * step), gz = (n[k + NP] - n[k - NP]) / (2.0f * step);
                    return std::abs(n[k]) / std::max(std::sqrt(gx * gx + gz * gz), 1e-6f);
                };
                const Ground g = groundAt(surface_[biomes[k]], iso(groundN[0]), std::min(patrolTrack(i, j), poiPaths.empty() ? iso(groundN[1]) : std::min(iso(groundN[1]), poiPathDistance(poiPaths, static_cast<double>(x0 + i * step), static_cast<double>(z0 + j * step)))), groundN[2][k], groundN[3][k],
                                          static_cast<double>(x0 + i * step), static_cast<double>(z0 + j * step), col->slope[o],
                                          gameTrailsHere, pads.empty() ? sites[o].slope : sites[o].slope * (1.0f - padShare(static_cast<double>(x0 + i * step), static_cast<double>(z0 + j * step), pads)));
                flags |= g.flags;
                extra |= g.extra;
                col->height[o] = h - g.lower - g.puddle;
                if (g.puddle > 0.0f) {
                    // Standing water just below the worn ground around it (D-G4).
                    col->water[o] = std::max(col->water[o], h - g.lower - 0.1f * g.puddle);
                    col->waterKind[o] = 2;
                    col->maxWater = std::max(col->maxWater, col->water[o]);
                    flags |= COL_BARE;
                }
            }
            // Ground cover variety (D-G4): grass density factor and ground patches (moss, bare earth, leaf litter).
            {
                const SurfaceBiome& sb = surface_[biomes[k]];
                const SiteInfo& si = sites[o];
                col->moisture[o] = static_cast<u8>(si.moisture * 255.0f);
                col->soil[o] = static_cast<u8>(si.soil);
                const double wx = static_cast<double>(x0 + i * step), wz = static_cast<double>(z0 + j * step);
                float gf = 1.0f;
                if (sb.grassVariation > 0.0f)
                    gf *= std::max(0.0f, 1.0f + 1.6f * sb.grassVariation * vnoise(wx, wz, sb.grassVariationScale, 0x6A6));
                const StandType* stand = standAt(wx, wz, biomes[k]); // forest stand (D-G31): litter, moss, shade
                if (stand) gf *= stand->grass;
                if (sb.clearingScale > 0.0f && sb.canopyGrass != 1.0f) {
                    float forest = 1.0f - smoothstep(sb.clearingThreshold - 0.15f, sb.clearingThreshold,
                                                     vnoise(wx, wz, sb.clearingScale, 0xC1EA));
                    if (stand) forest = glm::mix(1.0f, forest, stand->clearings);
                    gf *= glm::mix(1.0f, sb.canopyGrass, forest);
                }
                u8 patch = 0;
                if (!(flags & (COL_RIVERBED | COL_TRAIL | COL_OLDPATH | COL_MUD | COL_PATH)))
                    for (size_t pi = 0; pi < sb.groundPatches.size(); ++pi) {
                        const auto& gp = sb.groundPatches[pi];
                        const float threshold = stand ? stand->ground[biomes[k]][pi] : gp.threshold;
                        float n = vnoise(wx, wz, gp.scale, gp.seed);
                        if (gp.where.active) n -= 1.5f * (1.0f - gp.where.membership(si)); // D-G5: site-bound patch
                        if (n < threshold - 0.25f) continue;
                        n += 0.25f * vnoise(wx, wz, gp.scale * 0.3f, gp.seed + 1);
                        if (n > threshold) {
                            patch = static_cast<u8>(pi + 1);
                            gf *= gp.grass;
                            break;
                        }
                    }
                if (extra & EXT_VERGE) gf *= 1.6f;
                col->spot[o] = 0, col->spotMat[o] = AIR;
                if (spots[o].kind >= 0) {
                    const bool wet = h < waters[k];
                    if (!(flags & (COL_TRAIL | COL_OLDPATH | COL_MUD | COL_PATH))) col->spotMat[o] = spotGround(spots[o], wx, wz, wet);
                    if (hashToFloat(hash2(x0 + i * step, z0 + j * step, 0x5B77)) > (spots[o].t - 0.85f) * 5.0f) {
                        col->spot[o] = static_cast<u16>(spots[o].kind + 1);
                        if (col->spotMat[o] != AIR) gf /= std::max(patch ? sb.groundPatches[patch - 1].grass : 1.0f, 0.05f);
                        gf *= spotKinds_[spots[o].kind].grass;
                    }
                }
                if (!pads.empty()) applyPads(0.0f, wx, wz, pads, &gf);
                col->grassFactor[o] = static_cast<u8>(std::clamp(gf * 100.0f, 0.0f, 255.0f));
                if (faces[o] >= static_cast<u8>(RockFace::Bare)) patch = 13 + faces[o] - static_cast<u8>(RockFace::Bare); // 13 .. 15
                extra = static_cast<u8>((extra & 0x0F) | (patch << 4));
            }
            if (!near.empty()) {
                const dvec2 p(static_cast<double>(x0 + i * step), static_cast<double>(z0 + j * step));
                for (const Village* v : near)
                    for (const auto& [a, b] : v->paths)
                        if (distToSegment(p, a, b) < pathWidth_ + 0.5 * step) flags |= COL_PATH;
            }
            col->flags[o] = flags;
            col->extra[o] = extra;
            col->minHeight = std::min(col->minHeight, col->height[o]);
            col->maxHeight = std::max(col->maxHeight, h);
            if (const auto& t = surface_[col->biome[o]].thicket; !t.materials.empty() && level >= t.fromLevel) col->growth = std::max(col->growth, 1.2f * t.height.y + t.wade);
        }

    if (dunes) {
        col->still.assign(still.begin(), still.end());
        for (int o = 0; o < N * N; ++o)
            if (still[o] > 1e29f) col->still[o] = col->height[o];
    }
    col->openSea = col->maxHeight < seaLevel_ && col->maxWater <= seaLevel_ && std::none_of(stages.begin(), stages.end(), [](const WaterStage& s) { return s.base > -1e29f; }); // D-W55
    bool nearSea = col->minHeight < seaLevel_; // water that falls with the tide (D-W56)
    for (int o = 0; o < N * N && !nearSea; ++o) nearSea = col->water[o] > col->height[o] && col->water[o] < seaLevel_ - 2.0f * WaterStage::EBB / voxelSize_;
    if (!col->openSea && (nearSea || std::any_of(stages.begin(), stages.end(), [](const WaterStage& s) { return (s.base > -1e29f && s.gain + s.low > 0.01f) || s.seaSill < WaterStage::SURGE + 1.0f; }))) { // D-W51
        for (int o = 0; o < N * N; ++o) {
            const WaterStage& s = stages[o];
            const float high = s.surface(col->water[o], col->height[o], WaterState{WaterStage::HIGH, 0.0f, WaterStage::SURGE, 0.0f}, seaLevel_, voxelSize_), dry = s.surface(col->water[o], col->height[o], WaterStage::LOW, voxelSize_);
            const float low = s.surface(col->water[o], col->height[o], WaterState{WaterStage::LOW, 0.0f, WaterStage::EBB, 0.0f}, seaLevel_, voxelSize_);
            if (high == col->water[o] && low == col->water[o]) continue;
            if (high <= col->height[o]) continue; // a bank that stays dry
            col->surge |= low < dry || high > s.surface(col->water[o], col->height[o], WaterStage::HIGH, voxelSize_);
            col->stageLow = std::min(col->stageLow, std::max(std::min(low, col->water[o]), col->height[o])), col->stageHigh = std::max(col->stageHigh, high);
        }
        if (col->stageHigh > col->stageLow) {
            col->stage = std::make_unique<std::array<WaterStage, CHUNK_SIZE * CHUNK_SIZE>>();
            std::copy(stages.begin(), stages.end(), col->stage->begin());
        }
    }
    rockColumns(*col, x0, z0, step); // rock type and folds of the layers (D-G32)
    entrancesNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + N * step),
                  static_cast<double>(z0 + N * step), col->entrances);
    if (wallHere) {
        col->wall = wallColumn(level, x0, z0, col->height);
        if (col->wall) col->maxWater = std::max(col->maxWater, *std::max_element(std::begin(col->wall->top), std::end(col->wall->top)));
        if (level <= 2) wallRubble(col->placements, x0, z0, static_cast<i64>(N) * step);
    }
    if (towns_.on) { // D-G56
        col->town = townColumn(level, x0, z0, col->height);
        if (col->town) col->maxWater = std::max(col->maxWater, col->town->top);
        if (level <= 3) townFinds(col->placements, x0, z0, static_cast<i64>(N) * step);
    }
    collectPlacements(*col, level, x0, z0, static_cast<i64>(N) * step);
    return col;
}

// What grows in a cell of a vegetation layer, before anything built nearby has a say (collectPlacements). A function of the cell
// alone (and of the dunes where `sandy`), so every chunk and level around it can share the answer.
WorldGenerator::PlantCell WorldGenerator::growPlant(int li, i64 cx, i64 cz) const {
    const VegLayer& layer = layers_[li];
    PlantCell cell;
    Rng rng(hash3(cx, static_cast<i64>(li), cz, static_cast<u64>(seed_) ^ 0x7EEull));
    const double x = (cx + rng.uniform()) * layer.cellSize;
    const double z = (cz + rng.uniform()) * layer.cellSize;
    const float roll = rng.uniform();
    if (layer.keepClear > 0.0 || layer.standsOnly) // cheap test before the terrain
        if ((layer.standsOnly || roll >= layer.maxDensity) && !standsMayUse(li, x, z) && !(layer.standsOnly && spotsUse(li, x, z))) return cell;
    const Raw raw = sampleRaw(x, z);
    Composed c = compose(raw, x, z, false);
    cell.sandy = c.dunes;
    const float land = c.rawHeight; // without the small spots (D-G44)
    const SpotHit spotHit = applySpots(c, x, z, 0);
    const SpotKind* spot = spotHit.kind >= 0 ? &spotKinds_[spotHit.kind] : nullptr;
    if (spot && spotHit.distance < spotClear(spotHit)) return cell;
    const float waterTop = std::max(seaLevel_, c.water);
    const bool wet = c.rawHeight < waterTop + 0.3f / voxelSize_ || c.river > 0.3f;
    // Few trees find a hold on rock towers (D-G33).
    if (c.crag > 2.0f / voxelSize_ && layer.role != 0 && hashToFloat(hash2(static_cast<i64>(x), static_cast<i64>(z), 0xC1A8)) < 0.75f) return cell;
    if (c.face && hashToFloat(hash2(static_cast<i64>(x), static_cast<i64>(z), 0x15CA)) > (layer.role == 0 ? 0.05f : 0.025f)) return cell; // bare rock (D-G54)
    const SurfaceBiome& biome = surface_[c.biome];
    float acc = 0.0f;
    int chosen = -1;
    float standAge = 0.5f;
    const StandType* stand = standAt(x, z, c.biome, &standAge); // forest stand (D-G31)
    if (layer.standsOnly && (!stand || !(stand->layers >> li & 1)) && !(spot && spot->layers >> li & 1)) return cell;
    // Clearings (D-G4): canopy trees thin out, the understory thickens along the edge.
    float forest = 1.0f, edge = 0.0f;
    if (biome.clearingScale > 0.0f && layer.role != 0) {
        const float n = vnoise(x, z, biome.clearingScale, 0xC1EA);
        forest = 1.0f - smoothstep(biome.clearingThreshold - 0.15f, biome.clearingThreshold, n);
        if (stand) forest = glm::mix(1.0f, forest, stand->clearings);
        edge = 4.0f * forest * (1.0f - forest);
    }
    // Site conditions (D-G5), computed once per candidate if any species here cares.
    SiteInfo si;
    bool haveSite = false;
    bool haveEdge = false;
    auto ruleFactor = [&](const SiteRule& rule) {
        if (!rule.active) return 1.0f;
        if (!haveSite) {
            si = site(raw, c, x, z), haveSite = true;
            if (stand) si.age = standAge; // one age per stand
        }
        if (rule.usesEdge && !haveEdge) si.edge = edgeAt(raw, c.biome, x, z, c.rawHeight - c.lift), haveEdge = true;
        return rule.factor(si);
    };
    // Only entries that can grow here take part in the roll (D-G8): water plants at a matching depth, land
    // plants on dry ground. Otherwise e.g. a dense reed belt would use up most rolls on land.
    const float depthHere = (waterTop - c.rawHeight) * voxelSize_;
    // Weight of an entry here, < 0 if it cannot grow here at all.
    auto entryWeight = [&](const SurfaceBiome::Vegetation& v) {
        if (v.layer != li || (stand && v.standTree)) return -1.0f;
        const Structure& vs = structures_.get(v.structure);
        if (vs.inWater || vs.onWater ? (depthHere < vs.waterDepth.x || depthHere > vs.waterDepth.y) : wet) return -1.0f;
        return v.density * vegetationFactor(v, x, z) * ruleFactor(structures_.get(v.structure).site) * ruleFactor(v.site) *
               (!v.clearing ? 1.0f : layer.role == 1 ? forest : (layer.role == 2 ? 1.0f + biome.clearingEdgeBoost * edge : 1.0f));
    };
    bool landVeg = false; // landscape type (D-G23) changes the species mix here
    for (int t = 0; t < raw.land.n; ++t) landVeg |= landFx_[raw.land.type[t]].changesVegetation;
    if (!landVeg && !stand && !spot) {
        for (const auto& v : biome.vegetation) {
            const float w = entryWeight(v);
            if (w < 0.0f) continue;
            acc += w;
            if (roll < acc) {
                chosen = v.structure;
                break;
            }
        }
    } else {
        // The type shifts the mix of the biome's species at the same total cover (times its "cover"), and
        // adds its own species on top.
        thread_local std::vector<std::pair<float, int>> cand;
        cand.clear();
        float ownOrig = 0.0f, ownNew = 0.0f;
        for (const auto& v : biome.vegetation) {
            const float w = entryWeight(v);
            if (w < 0.0f) continue;
            const float m = landVeg ? landBlend(raw.land, [&](const LandFx& f) { return f.vegetation[v.structure]; }) : 1.0f;
            ownOrig += w, ownNew += w * m;
            cand.emplace_back(w * m, v.structure);
        }
        float total = ownOrig * (landVeg ? landBlend(raw.land, [&](const LandFx& f) { return f.cover[li]; }) : 1.0f);
        if (stand) total *= stand->cover[li];
        const float k = ownNew > 0.0f ? total / ownNew : 0.0f;
        for (auto& e : cand) e.first *= k;
        for (int t = 0; t < raw.land.n; ++t)
            for (const auto& v : landFx_[raw.land.type[t]].add[c.biome]) {
                const float w = entryWeight(v) * raw.land.w[t];
                if (w <= 0.0f) continue;
                cand.emplace_back(w, v.structure);
                total += w;
            }
        if (stand)
            for (const auto& v : stand->trees) {
                if (v.layer != li || wet) continue;
                const float w = v.density * vegetationFactor(v, x, z) * ruleFactor(v.site) * (v.clearing ? forest : 1.0f);
                if (w <= 0.0f) continue;
                cand.emplace_back(w, v.structure);
                total += w;
            }
        if (spot) { // small spot: its own plants, and only a share of the usual ones
            const float keep = spot->keep[layer.role];
            for (auto& e : cand) e.first *= keep;
            total *= keep;
            for (const SpotKind::Plant& v : spot->plants) {
                if (v.layer != li || spotHit.t < v.range.x || spotHit.t > v.range.y) continue;
                const Structure& vs = structures_.get(v.structure);
                if (vs.inWater || vs.onWater ? (depthHere < vs.waterDepth.x || depthHere > vs.waterDepth.y) : wet) continue;
                cand.emplace_back(v.density, v.structure);
                total += v.density;
            }
        }
        const float limit = std::max(1.0f, ownOrig);
        const float scale = total > limit ? limit / total : 1.0f;
        for (const auto& [w, st] : cand) {
            acc += w * scale;
            if (roll < acc) {
                chosen = st;
                break;
            }
        }
    }
    // Water: candidates the biome's own species (reeds) leave free go to the aquatic flora (D-U4).
    // Heights 1.2 m away: steepness of the finished ground for the slope test below and, in the sea, for the
    // choice of the aquatic flora (D-U25: canyon walls and other steep bed the coarse c.gradient does not see).
    const double probe = 1.2 / voxelSize_;
    float hx = 0.0f, hz = 0.0f;
    bool probed = false;
    auto probeSlope = [&] {
        if (!probed) {
            const Composed px = compose(sampleRaw(x + probe, z, false), x + probe, z, false); // height only
            const Composed pz = compose(sampleRaw(x, z + probe, false), x, z + probe, false);
            hx = px.rawHeight, hz = pz.rawHeight;
            cell.sandy |= px.dunes || pz.dunes;
            probed = true;
        }
    };
    if (chosen < 0 && depthHere > 0.05f && !(spot && !spot->flora)) {
        float bedSlope = -1.0f;
        if (c.waterKind == 0 && uw_.bedSlopeFlora) {
            probeSlope();
            bedSlope = std::sqrt((hx - land) * (hx - land) + (hz - land) * (hz - land)) / static_cast<float>(probe);
        }
        chosen = chooseAquatic(static_cast<int>(li), c, x, z, depthHere / voxelSize_, rng.uniform(), bedSlope);
    }
    if (chosen < 0) return cell;
    // Avoid steep slopes (per structure: fallen logs need almost flat ground).
    const Structure& s = structures_.get(chosen);
    // Water plants: only at matching depth and kind of water; everything else only on dry ground.
    const bool aquatic = s.inWater || s.onWater;
    if (aquatic) {
        const float depth = (waterTop - c.rawHeight) * voxelSize_;
        if (depth < s.waterDepth.x || depth > s.waterDepth.y) return cell;
        const bool sea = c.water <= seaLevel_;
        if (s.waterBody == 1 && (sea || c.waterKind != 2)) return cell; // still water: lakes, ponds, bog pools
        if (s.waterBody == 2 && !sea) return cell;                         // sea only
        if (s.waterBody == 3 && (sea || c.waterKind != 1)) return cell;   // rivers only
    } else if (wet) {
        return cell;
    }
    if (onGroundFeature(x, z, c.biome, glm::length(c.gradient))) return cell;
    // Next to water: rivers, streams, lakes (D-G5: water distance) or low ground by the sea.
    if (s.nearWater && c.river < 0.04f && c.rawHeight > std::max(seaLevel_, c.water) + 2.5f / voxelSize_ &&
        !(c.waterDist * voxelSize_ < 14.0f && glm::length(c.gradient) < 0.6f))
        return cell;
    probeSlope();
    if (std::max(std::abs(hx - land), std::abs(hz - land)) > s.maxSlope * 1.2f / voxelSize_) return cell;
    cell.x = x, cell.z = z, cell.structure = chosen;
    cell.variant = static_cast<int>(rng.next() % s.variants.size());
    cell.rotation = rng.rangeInt(0, 3);
    if (aquatic) cell.rotation = aquaticRotation(chosen, x, z, cell.rotation); // streamers along the flow (D-U4)
    cell.ground = settledGround(c.rawHeight, s, x, z, &cell.sandy);
    cell.waterTop = waterTop;
    if (s.onWater) cell.stage = c.stage, cell.afloat = (waterTop - c.rawHeight) * voxelSize_; // rises and falls with it (D-W51)
    cell.dry = s.localRock && dunes_.enabled && sandDrift(c.biome, 0, 0) > 0.0f; // bare rock in the desert
    if ((mossOn_ != AIR || !s.companions.empty()) && !haveSite) si = site(raw, c, x, z);
    cell.site = si;
    if (mossOn_ != AIR) cell.moss = mossStrength(si), cell.hang = hangStrength(si, x, z, cell.ground, s);
    return cell;
}

// Remembers the cells (D-G59): each is asked for by all chunks its plants could reach, on every level. A fixed table without
// any order: a cell that finds its place taken replaces the other one, which is worked out again when needed.
WorldGenerator::PlantCell WorldGenerator::plantCell(int li, i64 cx, i64 cz) const {
    const u64 h = hash3(cx, static_cast<i64>(li), cz, 0x9CE11);
    const size_t at = h % PLANT_CELLS;
    std::mutex& mutex = plantMutex_[at % plantMutex_.size()];
    const float shift = scopeShift();
    {
        std::lock_guard lock(mutex);
        const PlantSlot& slot = plantCells_[at];
        if (slot.layer == li && slot.cx == cx && slot.cz == cz && (!slot.cell.sandy || slot.shift == shift)) return slot.cell;
    }
    const PlantCell cell = growPlant(li, cx, cz);
    std::lock_guard lock(mutex);
    plantCells_[at] = {cx, cz, li, shift, cell};
    return cell;
}

template <class Sink>
void WorldGenerator::collectPlants(const std::vector<const CaveEntrance*>& entrances, int level, i64 x0, i64 z0, i64 extent, int role, Sink&& sink) const {
    std::vector<Reserve> reservedHere; // villages and places around this column
    std::vector<Pad> pads;             // plants stand on the ground of the place, not on the terrain it replaced (D-G36)
    Segments paths;
    {
        double r = 0;
        for (const VegLayer& l : layers_)
            if (role < 0 && level <= l.maxLevel) r = std::max(r, l.maxRadius);
        const double ax = static_cast<double>(x0) - r, az = static_cast<double>(z0) - r, bx = static_cast<double>(x0 + extent) + r, bz = static_cast<double>(z0 + extent) + r;
        reservesNear(ax, az, bx, bz, reservedHere);
        if (planet_) padsNear(ax, az, bx, bz, pads), poiPathsNear(ax, az, bx, bz, paths);
    }
    const bool wallNear = wallLine(dvec2(static_cast<double>(x0) + 0.5 * extent, static_cast<double>(z0) + 0.5 * extent), 0.72 * extent + 40.0 / voxelSize_).near; // D-G41
    const double townRim = 40.0 / voxelSize_;
    const bool town = townNear(static_cast<double>(x0) - townRim, static_cast<double>(z0) - townRim, static_cast<double>(x0 + extent) + townRim, static_cast<double>(z0 + extent) + townRim) != nullptr; // D-G56
    // Giants (D-G31) come first: the trees of the other canopy layers keep clear of their boles. They are collected in
    // a wider range than their own crowns need, so that every chunk makes the same decision.
    std::vector<int> layerOrder;
    double keepClear = 0.0, canopyReach = 0.0;
    std::vector<dvec3> boles; // x, z, radius to keep clear
    for (size_t li = 0; li < layers_.size(); ++li) {
        if (layers_[li].standsOnly && standTypes_.empty()) continue;
        layerOrder.push_back(static_cast<int>(li));
        keepClear = std::max(keepClear, layers_[li].keepClear);
        if (layers_[li].role == 1) canopyReach = std::max(canopyReach, layers_[li].maxRadius);
    }
    std::stable_sort(layerOrder.begin(), layerOrder.end(), [&](int a, int b) { return layers_[a].keepClear > layers_[b].keepClear; });
    // Vegetation: one candidate per cell, chosen by the biome's densities.
    for (const int li : layerOrder) {
        const VegLayer& layer = layers_[li];
        if (level > layer.maxLevel || (role >= 0 && layer.role != role)) continue;
        const double r = role >= 0 ? layer.keepClear : layer.maxRadius + (layer.keepClear > 0.0 ? canopyReach + layer.keepClear : 0.0);
        const i64 cx0 = static_cast<i64>(std::floor((x0 - r) / layer.cellSize));
        const i64 cx1 = static_cast<i64>(std::floor((x0 + extent + r) / layer.cellSize));
        const i64 cz0 = static_cast<i64>(std::floor((z0 - r) / layer.cellSize));
        const i64 cz1 = static_cast<i64>(std::floor((z0 + extent + r) / layer.cellSize));
        for (i64 cz = cz0; cz <= cz1; ++cz)
            for (i64 cx = cx0; cx <= cx1; ++cx) {
                const PlantCell cell = plantCell(li, cx, cz);
                if (cell.structure < 0) continue;
                const double x = cell.x, z = cell.z;
                const Structure& s = structures_.get(cell.structure);
                bool blocked = false;
                for (const CaveEntrance* e : entrances)
                    for (size_t ni = 0; ni < std::min<size_t>(2, e->nodes.size()) && !blocked; ++ni) {
                        const vec4& n = e->nodes[ni];
                        const double dx = e->origin.x + n.x - x, dz = e->origin.z + n.z - z;
                        if (std::sqrt(dx * dx + dz * dz) < n.w + 2.0 / voxelSize_ + s.radiusMeters / voxelSize_ * 0.3) blocked = true;
                    }
                if (blocked) continue;
                if (blockedByPlace(reservedHere, layer.role, x, z)) continue;
                if (!paths.empty() && poiPathDistance(paths, x, z) < (layer.role == 1 ? 2.2f : 1.2f) / voxelSize_) continue;
                if (wallNear && wallBlocks(layer.role, dvec2(x, z))) continue;
                if (town && townBlocks(layer.role, dvec2(x, z))) continue;
                if (layer.keepClear > 0.0) boles.push_back({x, z, layer.keepClear});
                else if (layer.role == 1 && insideCircles(boles, x, z)) continue;
                Placement p;
                p.structure = cell.structure, p.variant = cell.variant, p.rotation = cell.rotation;
                float ground = cell.ground;
                if (!pads.empty() && !s.onWater) ground = applyPads(ground, x, z, pads);
                if (wallNear && !s.onWater) ground -= wallDitch(dvec2(x, z));
                const i64 ay = s.onWater ? static_cast<i64>(std::ceil(cell.waterTop - 0.5f)) : static_cast<i64>(std::ceil(ground - 0.5f)) - s.sink;
                p.anchor = i64vec3(static_cast<i64>(x), ay, static_cast<i64>(z));
                p.stage = cell.stage, p.afloat = cell.afloat, p.dry = cell.dry, p.moss = cell.moss;
                p.hang = mossOn_ == AIR || ground == cell.ground ? cell.hang : hangStrength(cell.site, x, z, ground, s);
                sink(p, cell, s);
            }
    }
}

// Trees rooted in a tile that a storm could throw, with how much each is exposed to it (D-W58).
std::shared_ptr<const std::vector<WorldGenerator::StormPlant>> WorldGenerator::stormTrees(i64 tx, i64 tz) const {
    const u64 key = StormBlow::guardKey(tx, tz);
    {
        std::lock_guard lock(stormTileMutex_);
        if (const auto it = stormTrees_.find(key); it != stormTrees_.end()) return it->second;
    }
    const SandScope still(0.0f);
    auto out = std::make_shared<std::vector<StormPlant>>();
    const i64 x0 = tx * STORM_TILE, z0 = tz * STORM_TILE;
    std::vector<const CaveEntrance*> entrances;
    entrancesNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + STORM_TILE), static_cast<double>(z0 + STORM_TILE), entrances);
    const auto weakness = [&](const Placement& p) { // 0 = no tree a storm throws, or rooted elsewhere
        if (p.anchor.x < x0 || p.anchor.z < z0 || p.anchor.x >= x0 + STORM_TILE || p.anchor.z >= z0 + STORM_TILE) return 0.0f;
        const auto& timber = windthrow_.timber[p.structure];
        return timber.empty() ? 0.0f : timber[p.variant].weak;
    };
    const auto add = [&](const Placement& p, const SiteInfo& s) {
        // Crests catch the wind, hollows lie in the lee; wet, sandy and shallow ground gives no hold; old trees are heavy.
        const float hold = 1.0f + 0.7f * smoothstep(0.6f, 0.95f, s.moisture) + 0.3f * s.sand + 0.5f * s.rock + 0.5f * s.peat;
        out->push_back({p, weakness(p) * hold * (1.0f + 0.8f * std::clamp(s.position, -0.8f, 1.0f)) * (0.7f + 0.6f * s.age)});
    };
    for (const int role : {1, 2}) // 2: grown trees at the edges, no bushes
        collectPlants(entrances, 0, x0, z0, STORM_TILE, role, [&](const Placement& p, const PlantCell& cell, const Structure&) {
            if (weakness(p) > 0.0f && !cell.sandy) add(p, cell.site);
        });
    const auto spots = std::make_unique<Column>(); // trees that belong to a small spot (D-G44)
    collectSpotPieces(*spots, 0, x0, z0, STORM_TILE);
    for (const Placement& p : spots->placements) {
        if (weakness(p) <= 0.0f) continue;
        const double x = static_cast<double>(p.anchor.x) + 0.5, z = static_cast<double>(p.anchor.z) + 0.5;
        const Raw raw = sampleRaw(x, z);
        const Composed c = compose(raw, x, z, false);
        if (!c.dunes) add(p, site(raw, c, x, z));
    }
    std::lock_guard lock(stormTileMutex_);
    if (stormTrees_.size() > 1500) stormTrees_.clear();
    return stormTrees_.emplace(key, std::move(out)).first->second;
}

void WorldGenerator::collectPlacements(Column& col, int level, i64 x0, i64 z0, i64 extent) const {
    collectPlants(col.entrances, level, x0, z0, extent, -1, [&](const Placement& p, const PlantCell& cell, const Structure& s) {
        col.placements.push_back(p);
        if (!s.companions.empty()) addCompanions(col, p, level, cell.site);
    });

    if (!spotKinds_.empty()) collectSpotPieces(col, level, x0, z0, extent);

    // Old trees over root caves.
    for (const CaveEntrance* e : col.entrances)
        if (e->hasTree && level <= 5) col.placements.push_back(e->tree);

    // Points of interest (towers, stone circles, ruins).
    for (size_t t = 0; t < poiDefs_.size(); ++t) {
        const PoiDef& d = poiDefs_[t];
        if (level > d.maxLevel) continue;
        double r = d.spread + 8;
        for (int si : d.structures) r = std::max(r, static_cast<double>(d.spread + structures_.get(si).radiusMeters / voxelSize_ + 8));
        if (d.centerpiece >= 0) r = std::max(r, static_cast<double>(d.spread + structures_.get(d.centerpiece).radiusMeters / voxelSize_ + 8));
        for (const PoiDef::Apron& ap : d.apron) r = std::max(r, d.spread + structures_.get(d.structures[0]).radiusMeters / voxelSize_ * 1.42 + ap.distance.y + 40.0);
        const i64 cx0 = static_cast<i64>(std::floor((x0 - r) / d.cellSize));
        const i64 cx1 = static_cast<i64>(std::floor((x0 + extent + r) / d.cellSize));
        const i64 cz0 = static_cast<i64>(std::floor((z0 - r) / d.cellSize));
        const i64 cz1 = static_cast<i64>(std::floor((z0 + extent + r) / d.cellSize));
        for (i64 cz = cz0; cz <= cz1; ++cz)
            for (i64 cx = cx0; cx <= cx1; ++cx) {
                if (!poiReaches(static_cast<int>(t), cx, cz, static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + extent), static_cast<double>(z0 + extent))) continue;
                const Poi& p = poi(static_cast<int>(t), cx, cz);
                if (!p.valid) continue;
                for (const Placement& m : p.members) {
                    const double mr = structures_.get(m.structure).radiusMeters / voxelSize_ + 8;
                    if (m.anchor.x + mr < x0 || m.anchor.x - mr > x0 + extent || m.anchor.z + mr < z0 ||
                        m.anchor.z - mr > z0 + extent)
                        continue;
                    col.placements.push_back(m);
                }
                if (level > 3) continue;
                for (const Placement& m : p.apron) {
                    const double mr = structures_.get(m.structure).radiusMeters / voxelSize_ + 8;
                    if (m.anchor.x + mr < x0 || m.anchor.x - mr > x0 + extent || m.anchor.z + mr < z0 || m.anchor.z - mr > z0 + extent) continue;
                    col.placements.push_back(m);
                }
            }
    }

    addUnderwaterShrines(col.placements, level, x0, z0, extent); // sunken portal shrines (D-U9)

    // Villages: houses, well, lamp posts.
    std::vector<const Village*> near;
    villagesNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + extent),
                 static_cast<double>(z0 + extent), near);
    for (const Village* v : near) {
        const i64 base = static_cast<i64>(v->baseHeight);
        for (const House& h : v->houses)
            col.placements.push_back({houseStructure_, h.variant, h.rotation,
                                      i64vec3(static_cast<i64>(h.pos.x), base, static_cast<i64>(h.pos.y))});
        col.placements.push_back({wellStructure_, 0, 0,
                                  i64vec3(static_cast<i64>(v->center.x), base, static_cast<i64>(v->center.y))});
        for (const auto& [pos, rot] : v->lamps)
            col.placements.push_back({lampStructure_, 0, rot,
                                      i64vec3(static_cast<i64>(pos.x), base, static_cast<i64>(pos.y))});
    }
}

// ------------------------------------------------------------------------------------------
// Chunk generation
// ------------------------------------------------------------------------------------------

void WorldGenerator::stamp(MaterialId* ws, int level, i64vec3 originL, const Placement& p, const Windfall* cut) const {
    const Structure& s = structures_.get(p.structure);
    const auto& mips = s.variants[p.variant].mips;
    const VoxelModel& m = mips[std::min<size_t>(level, mips.size() - 1)];
    const int step = 1 << level;
    const i64vec3 anchorL = floorDiv(p.anchor, static_cast<i64>(step));
    const ivec3 a = m.anchor(), sz = m.size();
    // World-space AABB of the rotated model (level-l voxels).
    const ivec2 c0 = rotateXZ(-a.x, -a.z, p.rotation);
    const ivec2 c1 = rotateXZ(sz.x - 1 - a.x, sz.z - 1 - a.z, p.rotation);
    const ivec2 lo = glm::min(c0, c1), hi = glm::max(c0, c1);
    const i64 relX0 = anchorL.x + lo.x - originL.x, relX1 = anchorL.x + hi.x - originL.x;
    const i64 relZ0 = anchorL.z + lo.y - originL.z, relZ1 = anchorL.z + hi.y - originL.z;
    const i64 relY0 = anchorL.y - a.y - originL.y, relY1 = relY0 + sz.y - 1;
    const int x0 = static_cast<int>(std::max<i64>(relX0, 0)), x1 = static_cast<int>(std::min<i64>(relX1, CHUNK_SIZE - 1));
    const int y0 = static_cast<int>(std::max<i64>(relY0, 0)), y1 = static_cast<int>(std::min<i64>(relY1, CHUNK_SIZE - 1));
    const int z0 = static_cast<int>(std::max<i64>(relZ0, 0)), z1 = static_cast<int>(std::min<i64>(relZ1, CHUNK_SIZE - 1));
    if (x0 > x1 || y0 > y1 || z0 > z1) return;
    // Ivy amount (D-G9) from the site moisture at the anchor: once per stamp, only for structures with a cover.
    // Submerged aquatic flora (D-U4) stays below the surface: it only replaces water, never air.
    const bool submerged = static_cast<size_t>(p.structure) < uw_.submerged.size() && uw_.submerged[p.structure];
    const bool ebbing = submerged && seaRise_ < 0.0f;
    const i64 ebbTop = anchorL.y - originL.y + static_cast<i64>(0.25f / voxelSize_) / (static_cast<i64>(1) << level);
    // Loose stones and crags consist of the local rock (D-G32).
    const RockType* rock = nullptr;
    if (s.localRock && rockMap_)
        rock = &rocks_[rockTypeAt(static_cast<double>(p.anchor.x), static_cast<double>(p.anchor.z))];
    MaterialId turf = AIR; // what `turfOf_` (grass) becomes
    if (s.localGround) {
        const double ax = static_cast<double>(p.anchor.x), az = static_cast<double>(p.anchor.z);
        turf = surface_[compose(sampleRaw(ax, az), ax, az, false).biome].surface;
    }
    float coverAmount = 0.0f;
    if (s.cover.material != AIR && !p.dry) {
        const double ax = static_cast<double>(p.anchor.x), az = static_cast<double>(p.anchor.z);
        const Raw raw = sampleRaw(ax, az);
        const float moist = site(raw, compose(raw, ax, az, false), ax, az).moisture;
        coverAmount = s.cover.amount * smoothstep(s.cover.moisture.x, s.cover.moisture.y, moist);
    }
    for (int z = z0; z <= z1; ++z)
        for (int x = x0; x <= x1; ++x) {
            const ivec2 mxz = inverseRotateXZ(static_cast<int>(originL.x + x - anchorL.x),
                                              static_cast<int>(originL.z + z - anchorL.z), p.rotation) +
                              ivec2(a.x, a.z);
            for (int y = y0; y <= y1; ++y) {
                const int my = static_cast<int>(originL.y + y - anchorL.y) + a.y;
                MaterialId mat = m.get(mxz.x, my, mxz.y);
                if (mat == AIR || (p.dry && dunes_.withers[mat])) continue;
                if (cut && !cut->stands(ivec3(mxz.x, my, mxz.y) - a, step, mats_, mat, windthrow_.wood)) continue; // D-W58
                if (rock) mat = mat == stone_ ? rock->stones[0] : mat == stoneDark_ ? rock->stones[1] : mat == stoneLight_ ? rock->stones[2] : mat;
                if (turf != AIR && mat == turfOf_) mat = turf;
                MaterialId& dst = ws[voxelIndex(x, y, z)];
                if (!(s.replaceSolid || dst == AIR || mats_.isPlant(dst) || mats_.isLiquid(dst))) continue;
                if (submerged && dst == AIR && !(ebbing && (y <= ebbTop || !mats_.isPlant(mat)))) continue; // at low tide what is left of it lies on the bed (D-W56)
                dst = mat;
                // Ivy (D-G9): on side faces open in the model, strands from the ground up, thinning with height.
                if (coverAmount > 0.0f) {
                    const float above = static_cast<float>((my - a.y) * step);
                    const float pr = coverAmount * (1.0f - smoothstep(s.cover.height * 0.35f, s.cover.height, above));
                    if (pr > 0.0f && (m.get(mxz.x + 1, my, mxz.y) == AIR || m.get(mxz.x - 1, my, mxz.y) == AIR ||
                                      m.get(mxz.x, my, mxz.y + 1) == AIR || m.get(mxz.x, my, mxz.y - 1) == AIR)) {
                        const double wx = static_cast<double>((originL.x + x) * step), wz = static_cast<double>((originL.z + z) * step);
                        const double wy = static_cast<double>((originL.y + y) * step);
                        // Strands: noise stretched vertically (along the wall coordinate x + z, slowly along y).
                        const float strand = vnoise(wx + wz, wy * 0.15, 0.35f / voxelSize_, 0x1F7 + static_cast<u64>(p.anchor.x));
                        if (strand * 0.5f + 0.5f < pr) {
                            dst = hashToFloat(hash3(static_cast<i64>(wx), static_cast<i64>(wy), static_cast<i64>(wz), 0x1F8)) < 0.3f
                                      ? s.cover.alt : s.cover.material;
                            continue;
                        }
                    }
                }
                // Moss (D-G6): on bark/stone whose north side (-z) is open in the model itself (so chunk borders and
                // neighbouring structures don't matter), weaker on top faces, fading out with height on trunks.
                if (p.moss == 0 || !mossable_[mat]) continue;
                const ivec2 nxz = inverseRotateXZ(static_cast<int>(originL.x + x - anchorL.x),
                                                  static_cast<int>(originL.z + z - 1 - anchorL.z), p.rotation) +
                                  ivec2(a.x, a.z);
                float face = m.get(nxz.x, my, nxz.y) == AIR ? 1.0f : 0.0f;
                if (face == 0.0f && m.get(mxz.x, my + 1, mxz.y) == AIR) face = mossTop_;
                if (face == 0.0f) continue;
                const float above = static_cast<float>((my - a.y) * step);
                const float pr = face * (p.moss / 255.0f) * (1.0f - smoothstep(mossHeight_ * 0.5f, mossHeight_, above));
                if (pr <= 0.0f) continue;
                const double wx = static_cast<double>((originL.x + x) * step), wz = static_cast<double>((originL.z + z) * step);
                const double wy = static_cast<double>((originL.y + y) * step);
                const float patch = vnoise(wx + wy * 0.61, wz - wy * 0.37, mossScale_, 0x4D055) * 0.5f + 0.5f;
                const float grain = hashToFloat(hash3(static_cast<i64>(wx), static_cast<i64>(wy), static_cast<i64>(wz), 0x4D056));
                if (0.7f * patch + 0.3f * grain < pr) dst = mossOn_;
            }
        }
    if (level <= 1 && !cut && (p.hang[0] | p.hang[1] | p.hang[2]) != 0) stampHanging(ws, level, originL, p);
}

std::array<u8, 3> WorldGenerator::hangStrength(const SiteInfo& s, double x, double z, float height, const Structure& host) const {
    std::array<u8, 3> out{};
    if (host.hanging <= 0.0f || hanging_.empty()) return out;
    float warm = 9.0f, moist = s.moisture;
    if (planet_) {
        const PlanetSample c = planetSample(x, z, false);
        warm = c.tSea - lapseVox_ * std::max(height, 0.0f);
        moist = std::max(moist, smoothstep(900.0f, 1900.0f, c.precip) * (0.7f + 0.35f * moist)); // in rainforests the wet air is enough
    }
    auto window = [](vec4 w, float v) { return smoothstep(w.x, w.y, v) * (1.0f - smoothstep(w.z, w.w, v)); };
    for (size_t i = 0; i < hanging_.size(); ++i)
        out[i] = static_cast<u8>(std::clamp(host.hanging * hanging_[i].share * window(hanging_[i].moisture, moist) * window(hanging_[i].temperature, warm), 0.0f, 1.0f) * 255.0f);
    return out;
}

void WorldGenerator::stampHanging(MaterialId* ws, int level, i64vec3 originL, const Placement& p) const {
    const StructureVariant& var = structures_.get(p.structure).variants[p.variant];
    const ivec3 a = var.mips[0].anchor();
    const int step = 1 << level;
    const i64vec3 lo = originL * static_cast<i64>(step);
    const i64 size = static_cast<i64>(CHUNK_SIZE) * step;
    const u64 seed = hash3(p.anchor.x, p.anchor.y, p.anchor.z, seed_ + 0x4A46);
    const float holds = static_cast<float>(std::max<size_t>(var.hangs.size(), 1));
    auto put = [&](i64 x, i64 y, i64 z, MaterialId m) {
        if (x < lo.x || y < lo.y || z < lo.z || x >= lo.x + size || y >= lo.y + size || z >= lo.z + size) return true;
        MaterialId& dst = ws[voxelIndex(static_cast<int>(x - lo.x) >> level, static_cast<int>(y - lo.y) >> level, static_cast<int>(z - lo.z) >> level)];
        if (dst != AIR) return mats_.isPlant(dst);
        dst = m;
        return true;
    };
    for (const auto& h : var.hangs) {
        const ivec2 off = rotateXZ(h.x - a.x, h.z - a.z, p.rotation);
        const i64 x = p.anchor.x + off.x, z = p.anchor.z + off.y, top = p.anchor.y + h.y - a.y;
        if (x < lo.x - 1 || x > lo.x + size || z < lo.z - 1 || z > lo.z + size || top < lo.y || top - h.w > lo.y + size) continue;
        const u64 k = hash3(h.x, h.y, h.z, seed);
        // Bunches: some limbs are full, others bare.
        const float bunch = std::clamp(0.5f + 1.3f * valueNoise3(vec3(h.x, h.y, h.z) * 0.045f, seed), 0.0f, 1.0f);
        float u = hashToFloat(k) * static_cast<float>(step); // fewer, but thicker strands far away
        for (size_t i = 0; i < hanging_.size(); ++i) {
            const Hanging& g = hanging_[i];
            const float share = 1.6f * bunch * p.hang[i] / 255.0f * (g.count > 0.0f ? g.count * std::sqrt(0.001f * holds) / holds : 1.0f);
            if (u >= share) {
                u -= share;
                continue;
            }
            const float t = hashToFloat(hashCombine(k, 1));
            const int len = std::min<int>(static_cast<int>(glm::mix(g.length.x, g.length.y, t * t)), h.w);
            const MaterialId tone = !g.leafy && g.m[1] != AIR && hashToFloat(hashCombine(k, 2)) < 0.4f ? g.m[1] : g.m[0];
            const MaterialId far = g.leafy && level > 0 ? g.m[1] : tone; // from afar one sees the leaves
            for (int y = 0; y < len; y += step) {
                if (!put(x, top - y, z, !g.leafy && g.m[2] != AIR && y + step >= len ? g.m[2] : far)) break;
                if (!g.leafy || level > 1) continue;
                const u64 l = hashCombine(k, 16 + static_cast<u64>(y));
                if (hashToFloat(l) < 0.75f) put(x + static_cast<i64>(hashCombine(l, 1) % 3) - 1, top - y, z + static_cast<i64>(hashCombine(l, 2) % 3) - 1, hashToFloat(hashCombine(l, 3)) < 0.35f && g.m[2] != AIR ? g.m[2] : g.m[1]);
            }
            break;
        }
    }
}

u8 WorldGenerator::mossStrength(const SiteInfo& s) const {
    const float m = smoothstep(mossMoisture_.x, mossMoisture_.y, s.moisture) * (0.75f + 0.25f * s.north);
    return static_cast<u8>(std::clamp(m, 0.0f, 1.0f) * 255.0f);
}

// Companions (D-G6): small structures around a host placement, e.g. mushrooms at a log. Deterministic from the host,
// so every column that collects the host also collects the same companions (layer radii are raised for them).
void WorldGenerator::addCompanions(Column& col, const Placement& host, int level, const SiteInfo& site) const {
    const Structure& hs = structures_.get(host.structure);
    Rng rng(hashCombine(hash3(host.anchor.x, host.anchor.y, host.anchor.z, 0xC0A7), static_cast<u64>(host.structure)));
    for (const auto& comp : hs.companions) {
        if (level > comp.maxLevel) continue;
        const Structure& cs = structures_.get(comp.structure);
        if (!(rng.uniform() < comp.chance * cs.site.factor(site))) continue;
        const int n = rng.rangeInt(comp.count.x, comp.count.y);
        const float az0 = rng.range(0.0f, 6.2832f);
        for (int i = 0; i < n; ++i) {
            const float az = az0 + i * 6.2832f / static_cast<float>(n) + rng.range(-0.5f, 0.5f);
            const float d = rng.range(comp.distance.x, comp.distance.y) / voxelSize_;
            const double x = static_cast<double>(host.anchor.x) + std::cos(az) * d;
            const double z = static_cast<double>(host.anchor.z) + std::sin(az) * d;
            const Raw raw = sampleRaw(x, z);
            Composed c = compose(raw, x, z, false);
            applySpots(c, x, z, 0);
            if (c.rawHeight < std::max(seaLevel_, c.water) + 0.3f / voxelSize_ || onGroundFeature(x, z, c.biome)) continue;
            Placement p;
            p.structure = comp.structure;
            p.variant = static_cast<int>(rng.next() % cs.variants.size());
            p.rotation = rng.rangeInt(0, 3);
            p.anchor = i64vec3(static_cast<i64>(x), static_cast<i64>(std::ceil(c.rawHeight - 0.5f)) - cs.sink, static_cast<i64>(z));
            col.placements.push_back(p);
        }
    }
}

WorldGenerator::Result WorldGenerator::generate(int level, i64vec3 cc) const {
    std::shared_ptr<const Column> col;
    WaterState made;
    const u32 stormVersion = level < STORM_LEVELS ? [this] { const auto s = storm(); return s ? s->version : 0u; }() : 0u; // before the chunk: at worst it is made once more
    Result r = makeChunk(level, cc, col, made);
    r.storm = stormVersion;
    r.water = made;
    if (col && col->stage) { // D-W51: does it show the water, or ground a flood can reach?
        const float y0 = static_cast<float>(cc.y * (static_cast<i64>(CHUNK_SIZE) << level)), y1 = y0 + static_cast<float>(static_cast<i64>(CHUNK_SIZE) << level);
        r.waterMoves = y1 >= col->stageLow - 4.0f && y0 <= col->stageHigh + 8.0f;
        r.seaMoves = r.waterMoves && col->surge;
    }
    if (col) { // D-W55
        const double size = static_cast<double>(static_cast<i64>(CHUNK_SIZE) << level), y0 = static_cast<double>(cc.y) * size;
        if (y0 + size >= seaLevel_ + WaterStage::EBB / voxelSize_ - 4.0f && y0 <= seaLevel_ + WaterStage::SURGE / voxelSize_ + 8.0f) {
            r.seaMoves |= col->openSea;
            if (!r.seaMoves && level <= caveMaxLevel_) { // caves of the sea fill with it
                for (const CaveEntrance* e : col->entrances) r.seaMoves |= e->type == CaveEntrance::Type::SeaCave || static_cast<double>(e->lo.y) < seaLevel_ - 2.0f * WaterStage::EBB / voxelSize_;
                if (!r.seaMoves && seaCaves_.cell > 0) {
                    thread_local std::vector<const SeaCaveSite*> near;
                    near.clear();
                    const dvec3 lo = dvec3(cc) * size;
                    seaCavesNear(lo, lo + size, near);
                    r.seaMoves = !near.empty();
                }
            }
        }
    }
    if (!col || !col->dunes) return r;
    // Dunes wander (D-G51): which chunks change with them? Those at the surface and what stands on it; below it the layers
    // and the roofs of caves follow the ground for some meters.
    r.sandShift = col->sandShift;
    const i64 size = static_cast<i64>(CHUNK_SIZE) << level;
    const float yMin = static_cast<float>(cc.y * size), yMax = yMin + static_cast<float>(size);
    float top = col->maxHeight + static_cast<float>(2 << level) + 4.0f / voxelSize_; // room for a shrub that finds a hold now
    for (const Placement& p : col->placements) {
        const VoxelModel& m = structures_.get(p.structure).variants[p.variant].mips[0];
        top = std::max(top, static_cast<float>(p.anchor.y - m.anchor().y + m.size().y));
    }
    const float bottom = col->minHeight - std::max(7.0f / voxelSize_, static_cast<float>(5 << level)); // layers under the surface, roofs of caves
    r.sandGap = std::max(0.0f, std::max(yMin - top, bottom - yMax));
    return r;
}

WorldGenerator::Result WorldGenerator::makeChunk(int level, i64vec3 cc, std::shared_ptr<const Column>& col, WaterState& made) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const i64vec3 origin = cc * static_cast<i64>(N * step); // level-0 voxel coords
    const i64vec3 originL = cc * static_cast<i64>(N);       // level-l voxel coords
    // The chasm (D-H11): most of its chunks hold nothing but air.
    bool nothing = false;
    const Chasms::Fill hole = chasms_.sites().empty() ? Chasms::Fill::None : chasms_.classify(origin, N * step, nothing);
    if (hole == Chasms::Fill::Open && nothing) return {nullptr, AIR};
    auto finish = [&](MaterialId* ws) -> Result {
        const MaterialId first = ws[0];
        for (int i = 1; i < CHUNK_VOLUME; ++i)
            if (ws[i] != first) return {Chunk::fromDense(ws), AIR};
        return {nullptr, first};
    };
    auto furnish = [&](MaterialId* ws) {
        std::vector<const Chasms::Tree*> trees;
        chasms_.draw(ws, level, origin, mats_, trees);
        if (level > 4) trees.clear();
        const Chasms::Site* site = chasms_.near(static_cast<double>(origin.x), static_cast<double>(origin.z), 4.0 * N * step);
        for (const Chasms::Tree* t : trees) {
            const Structure& s = structures_.get(t->structure);
            Placement p;
            p.structure = t->structure;
            p.variant = static_cast<int>(t->seed % s.variants.size());
            p.rotation = static_cast<int>((t->seed >> 20) & 3);
            p.anchor = i64vec3(glm::floor(site->center + dvec3(t->at))) - i64vec3(0, s.sink + 1, 0);
            p.hang = {80, 130, 220}; // the air is always wet here (D-H12)
            stamp(ws, level, originL, p);
        }
        chasms_.finish(ws, level, origin, mats_);
    };
    if (hole == Chasms::Fill::Open) {
        thread_local std::vector<MaterialId> open(CHUNK_VOLUME);
        std::fill(open.begin(), open.end(), AIR);
        furnish(open.data());
        return finish(open.data());
    }
    col = column(level, cc.x, cc.z);
    const float yMin = static_cast<float>(origin.y);
    const float yMax = yMin + static_cast<float>(N * step);

    // Which structures reach into this chunk vertically?
    const WaterState now = waterState(); // D-W51, D-W55
    const float stage = now.stage, mark = now.mark;
    made = now;
    std::array<u8, N * N> silted{};
    std::vector<const Placement*> placements;
    // What the storms have thrown (D-W58).
    const std::shared_ptr<const StormColumn> storms = level < STORM_LEVELS ? stormColumn(*col, level, origin.x, origin.z) : nullptr;
    std::vector<const Windfall*> windfalls;
    std::vector<std::pair<const Placement*, const Windfall*>> broken;
    if (storms)
        for (const Windfall* f : storms->near)
            if (static_cast<float>(f->hi.y) >= yMin && static_cast<float>(f->lo.y) < yMax) windfalls.push_back(f);
    std::vector<std::unique_ptr<Placement>> floats; // lily pads and the like where the water carries them now
    for (const Placement& still : col->placements) {
        const Placement* at = &still;
        if (still.afloat > 0.0f && ((stage != 0.0f && still.stage.base > -1e29f) || now.sea != 0.0f)) {
            // On the surface as the columns see it, never below the bed.
            const float usual = static_cast<float>(still.anchor.y);
            float level = still.stage.base > -1e29f ? still.stage.base + std::max(still.stage.moves(stage), -still.afloat) / voxelSize_ : usual;
            if (now.sea > 0.0f) level = std::max(level, still.stage.surface(usual, usual - still.afloat / voxelSize_, WaterState{0.0f, 0.0f, now.sea, 0.0f}, seaLevel_, voxelSize_)); // D-W55
            if (now.sea < 0.0f) level = std::max(WaterStage::ebb(level, seaLevel_, now.sea, voxelSize_), usual - still.afloat / voxelSize_); // D-W56
            const int dy = static_cast<int>(static_cast<i64>(std::ceil(level - 0.5f)) - still.anchor.y);
            if (dy != 0) {
                floats.push_back(std::make_unique<Placement>(still));
                floats.back()->anchor.y += dy;
                at = floats.back().get();
            }
        }
        const Placement& p = *at;
        const Structure& s = structures_.get(p.structure);
        const VoxelModel& m = s.variants[p.variant].mips[0];
        const float py0 = static_cast<float>(p.anchor.y - m.anchor().y);
        const float py1 = py0 + static_cast<float>(m.size().y);
        if (py1 < yMin || py0 >= yMax) continue;
        if (!chasms_.sites().empty() && chasms_.rimDistance(static_cast<double>(p.anchor.x), static_cast<double>(p.anchor.z)) < 30.0f) continue; // over the edge
        if (const Windfall* f = storms ? storms->of(p) : nullptr) {
            if (f->kind != Windfall::Uprooted) broken.emplace_back(&p, f);
            continue;
        }
        placements.push_back(&p);
    }

    bool entranceHere = false;
    for (const CaveEntrance* e : col->entrances)
        if (e->hi.y >= yMin && e->lo.y < yMax) entranceHere = true;
    const float top = std::max({col->maxHeight, col->maxWater, stage > 0.0f || now.sea > 0.0f ? col->stageHigh : -1e30f, col->openSea ? seaLevel_ + now.sea / voxelSize_ : -1e30f}) + static_cast<float>(8 * step) + col->growth;
    if (yMin >= top && placements.empty() && broken.empty() && windfalls.empty()) {
        // Where the ground dips below the chasm's rim, its path still needs rock to stand on (D-H11).
        const Chasms::Site* site = hole == Chasms::Fill::Wall ? chasms_.near(static_cast<double>(origin.x), static_cast<double>(origin.z), 4.0 * N * step) : nullptr;
        if (!site || yMin >= static_cast<float>(site->center.y)) return {nullptr, AIR};
    }
    const bool deep = yMax < col->minHeight - std::max(30.0f / voxelSize_, static_cast<float>(4 * step));
    const bool caves = level <= caveMaxLevel_ && yMin < col->maxHeight - caveMinDepth_;
    if (deep && !caves && placements.empty() && !entranceHere && hole == Chasms::Fill::None) return {nullptr, stone_};

    thread_local std::vector<MaterialId> wsStorage(CHUNK_VOLUME);
    thread_local std::vector<u8> ugStorage(CHUNK_VOLUME);
    MaterialId* ws = wsStorage.data();
    u8* ug = ugStorage.data();
    std::fill(ug, ug + CHUNK_VOLUME, 0xFF);

    // Cave noise at half resolution (17^3 lattice), trilinearly interpolated (Caves.cpp).
    CaveNoise caveNoise{};
    if (caves) sampleCaveNoise(caveNoise, origin, step, ((col->still.empty() ? col->maxHeight : *std::max_element(col->still.begin(), col->still.end())) - yMin) * voxelSize_);

    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            const int ci = x + z * N;
            if (caves) prepareCaveColumn(caveNoise, x, z);
            const float h = col->height[ci], below = col->caveGround(ci) - h; // D-G51
            const SurfaceBiome& biome = surface_[col->biome[ci]];
            const u8 flags = col->flags[ci];
            MaterialId surfaceMat = biome.surface, subMat = biome.subsurface;
            if (flags & COL_PATH) surfaceMat = biome.path;
            else if (flags & COL_WET) surfaceMat = biome.mudWetMat;
            else if (flags & COL_MUD) surfaceMat = biome.mudMat;
            else if (flags & COL_COBBLE) surfaceMat = biome.cobbleMat;
            else if (flags & COL_OLDPATH) surfaceMat = biome.oldPathMat;
            else if (flags & COL_TRAIL) surfaceMat = biome.trailMat;
            else if (const int gp = col->extra[ci] >> 4; gp > 0 && gp <= static_cast<int>(biome.groundPatches.size()))
                surfaceMat = biome.groundPatches[gp - 1].material;
            // Rock provinces (D-G32): the layers of the local rock, laid open on steep faces.
            const RockType* rock = col->rock[ci] == 255 || biome.ownRock ? nullptr : biome.beds >= 0 ? &beds_[biome.beds] : &rocks_[col->rock[ci]];
            bool cliff = false;
            if (col->spring[ci] > 90 && springRimMat_ != AIR &&
                (h < col->water[ci] || vnoise(origin.x + x * step, origin.z + z * step, 1.2f / voxelSize_, 0x5B3) > -0.25f)) {
                // Karst spring pot (D-G14): dark rock under the water (deep blue), a broken limestone rim around it.
                surfaceMat = subMat = h < col->water[ci] - 0.3f / voxelSize_ ? springBedMat_ : springRimMat_;
            } else if (h < col->water[ci] + 0.3f / voxelSize_ || (flags & COL_RIVERBED)) {
                // Bed materials by depth and lake character (Underwater.cpp, D-U3).
                bedMaterials(col->waterKind[ci], col->water[ci] - h, col->slope[ci], col->water[ci], static_cast<double>(origin.x + x * step),
                             static_cast<double>(origin.z + z * step), col->biome[ci], biome.underwater, surfaceMat, subMat);
            }
            else if (col->slope[ci] > biome.cliffSlope * (rock ? rock->cliffSlope : 1.0f)) surfaceMat = subMat = biome.cliff, cliff = true;
            else if (rock && !rock->beach.empty() && akinBiome(col->biome[ci]) == beachBiome_) // sand or shingle of the local rock (D-G34)
                surfaceMat = subMat = rock->beach[hash2(static_cast<i64>(std::floor((vnoise(origin.x + x * step, origin.z + z * step, 9.0f / voxelSize_, 0xC0B4) + 1.0f) * 2.5f)), 0, 0xC0B5) % rock->beach.size()];
            // Streaks and scars on inselbergs (D-G54): the dark and the light stone of the province.
            const int faceMark = cliff && rock ? col->extra[ci] >> 4 : 0;
            const MaterialId stain = faceMark >= 13 ? rock->stones[faceMark - 13] : AIR;
            const float stainDepth = 0.3f / voxelSize_ + 2.0f * col->slope[ci] * static_cast<float>(step);
            const float surf = col->openSea ? col->water[ci] + now.sea / voxelSize_
                               : col->stage ? (*col->stage)[ci].surface(col->water[ci], h, now, seaLevel_, voxelSize_) : col->water[ci]; // D-W51
            bool crack = false;
            if (surf <= h && col->stage && !cliff) {
                if (h < col->water[ci] - 1.0f && now.sea < 0.0f && col->waterKind[ci] == 0) {} // the bed of the sea stays as it is at low tide (D-W56)
                else if (h < col->water[ci] - 1.0f) { // the water has gone; it leaves mud on level ground, much of it in a lake
                    const double wx = static_cast<double>(origin.x + x * step), wz = static_cast<double>(origin.z + z * step);
                    const bool mud = col->slope[ci] < 0.3f && vnoise(wx, wz, 7.0f / voxelSize_, 0xC7AD) + 0.3f * vnoise(wx, wz, 0.9f / voxelSize_, 0xC7AE) > (col->waterKind[ci] == 2 ? -0.15f : 0.4f);
                    surfaceMat = dryBed(surfaceMat, mud, wx, wz, step, crack);
                }
                else if (mark > stage && h >= col->water[ci] && !(flags & (COL_PATH | COL_COBBLE))) {
                    // A flood leaves silt, thick in the hollows and thin where it was shallow.
                    const float deep = ((*col->stage)[ci].surface(col->water[ci], h, mark, voxelSize_) - h) * voxelSize_;
                    const float n = vnoise(origin.x + x * step, origin.z + z * step, 5.0f / voxelSize_, 0x51F7) + 0.6f * vnoise(origin.x + x * step, origin.z + z * step, 1.1f / voxelSize_, 0x51F8);
                    if (deep > 0.02f && n + 0.35f * (hashToFloat(hash2(origin.x + x * step, origin.z + z * step, 0x51F9)) - 0.5f) < 2.2f * std::min(deep, 0.6f) - 0.45f)
                        surfaceMat = floodSilt_, silted[ci] = 1;
                }
                if (now.seaMark > now.sea && h >= col->water[ci] && !silted[ci] && !(flags & (COL_PATH | COL_COBBLE))) { // a storm surge leaves sand (D-W55)
                    const float deep = ((*col->stage)[ci].seaSurface(seaLevel_, now.seaMark, voxelSize_) - h) * voxelSize_;
                    const float n = deep <= 0.0f ? 9.0f : vnoise(origin.x + x * step, origin.z + z * step, 6.0f / voxelSize_, 0x51FA) + 0.6f * vnoise(origin.x + x * step, origin.z + z * step, 1.3f / voxelSize_, 0x51FB);
                    if (n + 0.35f * (hashToFloat(hash2(origin.x + x * step, origin.z + z * step, 0x51FC)) - 0.5f) < 1.25f * std::min(deep * 0.7f, 1.0f) - 0.45f - 0.6f * (*col->stage)[ci].seaLoss) surfaceMat = surgeSand_, silted[ci] = 1;
                }
            }
            Bedding bedding{rock, static_cast<double>(origin.x + x * step), static_cast<double>(origin.z + z * step), step};
            if (const MaterialId sm = col->spotMat[ci]; sm != AIR && !cliff && col->spring[ci] <= 90) { // small spot (D-G44)
                if (sm != SPOT_ROCK) surfaceMat = sm;
                else surfaceMat = subMat = biome.cliff, cliff = true;
            }
            if (level >= 2 && col->spot[ci] && h > col->water[ci]) { // no blades out here: islands of flowers colour the ground
                const SpotKind& k = spotKinds_[col->spot[ci] - 1];
                const u64 fh = hash2(origin.x + x * step, origin.z + z * step, 0xF10E);
                if (!k.flowers.empty() && hashToFloat(fh) < 1.6f * k.flowerDensity) surfaceMat = k.flowers[(fh >> 16) % k.flowers.size()];
            }
            const float strataWarp = rock ? col->strata[ci] + 1.4f * (hashToFloat(hash2(origin.x + x * step, origin.z + z * step, 0xBED7)) - 0.5f) : col->strata[ci] * biome.strataThickness * 1.5f;
            const float strataThickness = rock ? rock->thickness : biome.strataThickness;
            const std::vector<MaterialId>& strata = rock ? rock->strata : biome.strata;
            // Lowest ground beside this column: above it the rock faces the open air on the side (D-G34).
            float openFace = 1e30f;
            if (caves && rockMap_ && col->slope[ci] > 1.0f) {
                openFace = h - 2.0f * col->slope[ci] * static_cast<float>(step);
                for (const ivec2 d : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)}) {
                    const int nx = x + d.x, nz = z + d.y;
                    if (nx >= 0 && nz >= 0 && nx < N && nz < N) openFace = std::min(openFace, col->height[nx + nz * N]);
                }
            }
            // Folds cost memory (every brick they cross is dense). Out of sight, deeper than any face of this column can
            // show, the layers lie flat and thick, thicker still on the coarse levels.
            const float foldDepth = rock ? std::max(4.0f / voxelSize_, (2.0f + 2.0f * col->slope[ci]) * static_cast<float>(step)) : 1e30f;
            const float deepThickness = rock ? std::max({4.0f / voxelSize_, 16.0f * static_cast<float>(step), rock->thickness}) : 1.0f;
            const MaterialId water = surf > col->water[ci] && h >= col->water[ci] ? waterFlow_ : waterOf(*col, ci);
            for (int y = 0; y < N; ++y) {
                const float wy = yMin + (static_cast<float>(y) + 0.5f) * step;
                MaterialId m;
                if (wy >= h) {
                    m = wy < surf ? water : AIR;
                    if (m == water && col->foam[ci] > 0 && wy + step >= surf &&
                        (hash3(origin.x + x * step, static_cast<i64>(wy), origin.z + z * step, 0xF0A3) & 255) < col->foam[ci])
                        m = foamMat_; // foam on the plunge pool (D-G13)
                    else if (m == AIR && wy < col->curtain[ci] && fallMat_ != AIR) {
                        // Falling water below the lip, in vertical streaks (darker strands, slowly varying downward).
                        const i64 gx = (origin.x + x * step) / std::max(step, 2), gz = (origin.z + z * step) / std::max(step, 2);
                        const u64 hs = hash2(gx, gz, 0xFA11);
                        const float streak = hashToFloat(hs) + 0.25f * std::sin(wy * voxelSize_ * 1.7f + hashToFloat(hashCombine(hs, 1)) * 6.28f);
                        m = streak < 0.3f ? fallMat2_ : fallMat_;
                    }
                } else {
                    const float depth = h - wy;
                    auto layer = [&] {
                        if (rock && depth <= foldDepth) return bedAt(bedding, wy + strataWarp);
                        const float k = depth > foldDepth ? wy / deepThickness : (wy + strataWarp) / strataThickness;
                        return strata[hash2(static_cast<i64>(std::floor(k)), 0, 0x57A7A) % strata.size()];
                    };
                    if (stain && depth <= stainDepth) m = stain;
                    else if (cliff && rock) m = layer();
                    else if (depth <= std::max(static_cast<float>(step), 1.0f)) m = crack ? AIR : surfaceMat;
                    else if (depth < biome.subsurfaceDepth + step) m = subMat;
                    else m = layer();
                    if (caves && depth > caveMinDepth_ && depth + below > caveMinDepth_) m = carveCave(caveNoise, x, y, z, depth + below, wy, col->biome[ci], m, ug);
                    if (wy > openFace && m != AIR) ug[voxelIndex(x, y, z)] = 0xFF; // outside face of a cliff, no cave wall
                }
                ws[voxelIndex(x, y, z)] = m;
            }
        }

    // Cave surfaces and decorations (near levels only, Caves.cpp, CaveFeatures.cpp).
    const bool painted = caves && level <= 2 && paintCaves(ws, ug, level, origin, caveNoise, *col);
    if (!ores_.kinds.empty() && level <= 2 && yMin < top) drawOres(ws, level, origin); // D-H25
    if (painted) placeCaveFeatures(ws, level, origin);
    if (hole == Chasms::Fill::Wall) {
        chasms_.carve(ws, level, origin, mats_);
        furnish(ws);
    }

    if (col->wall) drawBorderWall(ws, *col->wall, *col, level, origin); // D-G41
    if (col->town) drawTown(ws, *col->town, *col, level, origin);       // D-G56

    // Grass blades and flowers on top of the surface (levels 0 and 1).
    if (level <= 1) {
        for (int z = 0; z < N; ++z)
            for (int x = 0; x < N; ++x) {
                const int ci = x + z * N;
                const SurfaceBiome& biome = surface_[col->biome[ci]];
                const u8 gf = col->flags[ci];
                const u8 ext = col->extra[ci];
                // Loose stones on paths (D-G4): single pebbles of stone or gravel lying on the tread.
                if ((ext & EXT_STONES) && level == 0 && !(gf & COL_RIVERBED) && col->height[ci] >= col->water[ci]) {
                    const int y = static_cast<int>(std::ceil((col->height[ci] - yMin) / step - 0.5f));
                    const u64 sh = hash2(origin.x + x * step, origin.z + z * step, 0x57A2);
                    if (y >= 0 && y < N && ws[voxelIndex(x, y, z)] == AIR) ws[voxelIndex(x, y, z)] = (sh & 1) ? stone_ : pebbleMat_;
                }
                if (biome.grassDensity <= 0.0f || biome.grass.empty() || (gf & (COL_PATH | COL_RIVERBED | COL_BARE | COL_MUD))) continue;
                if (silted[ci] && hashToFloat(hash2(origin.x + x * step, origin.z + z * step, 0x51FA)) < 0.75f) continue; // buried (D-W51)
                const float density = biome.grassDensity * static_cast<float>(col->grassFactor[ci]) * 0.01f;
                // Worn ground: only a few blades on footpath edges, more on overgrown old paths.
                if ((gf & COL_TRAIL) && hashToFloat(hash2(origin.x + x * step, origin.z + z * step, 0x7121)) < 0.8f) continue;
                if ((gf & COL_OLDPATH) && hashToFloat(hash2(origin.x + x * step, origin.z + z * step, 0x7122)) < 0.45f) continue;
                const float h = col->height[ci];
                if (h < col->water[ci] + 0.3f / voxelSize_ || col->slope[ci] > surface_[col->biome[ci]].cliffSlope) continue;
                // First air voxel above the surface, in this chunk's local coordinates.
                const int firstAir = static_cast<int>(std::ceil((h - yMin) / step - 0.5f));
                if (firstAir < 0 || firstAir >= N + 6) continue;
                if (firstAir > 0 && firstAir <= N && ws[voxelIndex(x, std::min(firstAir, N) - 1, z)] == AIR) continue; // cave opening
                const i64vec3 w(origin.x + x * step, 0, origin.z + z * step);
                const u64 hsh = hash2(w.x, w.z, static_cast<u64>(seed_) ^ 0x6A55);
                const float r = hashToFloat(hsh);
                // Flowers in clumps of mostly one color (D-G4), more along path verges.
                const SpotKind* spot = col->spot[ci] ? &spotKinds_[col->spot[ci] - 1] : nullptr; // D-G44
                float flowerDensity = biome.flowerDensity * spotFlowers_ * ((ext & EXT_VERGE) ? 2.5f : 1.0f);
                if (spot) flowerDensity *= std::min(spot->grass, 1.0f);
                if (spot && !spot->flowers.empty()) {
                    // An island of its own flowers, denser and sparser within.
                    const float u = vnoise(static_cast<double>(w.x), static_cast<double>(w.z), 1.6f / voxelSize_, 0xF10D);
                    if (hashToFloat(hashCombine(hsh, 91)) < spot->flowerDensity * (level ? 1.6f : 1.0f) * std::clamp(1.0f + 1.3f * u, 0.1f, 2.0f)) {
                        const int stem = level ? static_cast<int>((hsh >> 8) % 3) : 1 + static_cast<int>((hsh >> 8) % 4);
                        for (int k = 0; k <= stem; ++k)
                            if (const int y = firstAir + k; y >= 0 && y < N && ws[voxelIndex(x, y, z)] == AIR)
                                ws[voxelIndex(x, y, z)] = k < stem ? (biome.flowerStem != AIR ? biome.flowerStem : biome.grass[0]) : spot->flowers[(hsh >> 16) % spot->flowers.size()];
                        continue;
                    }
                    flowerDensity = 0.0f;
                }
                if (biome.flowerClump > 0.0f && flowerDensity > 0.0f &&
                    r < flowerDensity * ((1.0f - biome.flowerClump) + biome.flowerClump / clusterNorm_)) {
                    const float u = vnoise(static_cast<double>(w.x), static_cast<double>(w.z), 4.0f / voxelSize_, 0xF10E) * 0.5f + 0.5f;
                    flowerDensity *= (1.0f - biome.flowerClump) + biome.flowerClump * smoothstep(0.35f, 0.75f, u) / clusterNorm_;
                }
                if (flowerDensity > 0 && !biome.flowers.empty() && level == 0 && r < flowerDensity) {
                    // Small flower clump: stem + colored head.
                    const int stem = 2 + static_cast<int>((hsh >> 8) % 4);
                    const u64 cellColor = hash2(floorDiv(w.x, static_cast<i64>(25)), floorDiv(w.z, static_cast<i64>(25)), 0xF10C);
                    const MaterialId head = biome.flowers[(hashToFloat(hashCombine(hsh, 90)) < 0.8f ? cellColor : (hsh >> 16)) %
                                                          biome.flowers.size()];
                    for (int k = 0; k < stem; ++k) {
                        const int y = firstAir + k;
                        if (y >= 0 && y < N && ws[voxelIndex(x, y, z)] == AIR) ws[voxelIndex(x, y, z)] = biome.flowerStem;
                    }
                    const int y = firstAir + stem;
                    if (y >= 0 && y < N && ws[voxelIndex(x, y, z)] == AIR) ws[voxelIndex(x, y, z)] = head;
                    continue;
                }
                // Tufts: jittered 5x5-voxel cells, each holding a tuft with probability `grassDensity`. A column
                // belongs to the nearest tuft; blades are tallest in the middle and lean outwards at the rim.
                // Between tufts only a few short single blades, so the ground stays visible.
                constexpr int TUFT_CELL = 5;
                const i64 tcx = floorDiv(w.x, static_cast<i64>(TUFT_CELL)), tcz = floorDiv(w.z, static_cast<i64>(TUFT_CELL));
                float best = 1e9f;
                u64 tuftHash = 0;
                vec2 tuftCenter(0.0f);
                for (int dz = -1; dz <= 1; ++dz)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const u64 hc = hash2(tcx + dx, tcz + dz, static_cast<u64>(seed_) ^ 0x7AF7);
                        if (hashToFloat(hc) > density) continue;
                        const vec2 center(static_cast<float>((tcx + dx) * TUFT_CELL) + hashToFloat(hashCombine(hc, 8)) * TUFT_CELL,
                                          static_cast<float>((tcz + dz) * TUFT_CELL) + hashToFloat(hashCombine(hc, 20)) * TUFT_CELL);
                        const float radius = 1.3f + 1.7f * hashToFloat(hashCombine(hc, 32));
                        const float d = glm::length(vec2(static_cast<float>(w.x) + 0.5f, static_cast<float>(w.z) + 0.5f) - center) / radius;
                        if (d < best) {
                            best = d;
                            tuftHash = hc;
                            tuftCenter = center;
                        }
                    }
                // Large patches of taller and shorter grass, so meadows are not one even carpet.
                const float patch = 0.75f + 0.3f * valueNoise3(vec3(w.x * 0.02f, 0, w.z * 0.02f), 0x6A5);
                int height;
                // Tall-grass patches (meadow corners, forest clearings): larger maximum height.
                float maxH = static_cast<float>(biome.grassMaxHeight);
                if (biome.grassTallShare > 0.0f && biome.grassTallHeight > biome.grassMaxHeight) {
                    const float n = valueNoise3(vec3(w.x * 0.012f, 0, w.z * 0.012f), 0x7A11);
                    const float thr = 0.55f - 1.2f * biome.grassTallShare;
                    const float k = glm::smoothstep(thr, thr + 0.2f, n);
                    maxH = glm::mix(maxH, static_cast<float>(biome.grassTallHeight), k);
                }
                if (spot) maxH *= spot->grassHeight;
                if (ext & EXT_VERGE) maxH *= 1.45f; // overgrown verge along paths
                if (ext & EXT_STRIP) maxH *= 0.8f;  // grassy middle strip of a cart track: a little shorter
                if (best <= 1.0f) {
                    // Tuft kinds: mostly normal, some low and dense, some tall and thin.
                    const float kind = hashToFloat(hashCombine(tuftHash, 61));
                    const float kindScale = kind < 0.25f ? 0.55f : (kind > 0.85f ? 1.35f : 1.0f);
                    const float gaps = kind < 0.25f ? 0.85f : (kind > 0.85f ? 0.55f : 0.72f);
                    // Single blades with gaps (reference: loose clumps, ground visible between blades).
                    if (hashToFloat(hashCombine(hsh, 7)) > gaps - 0.3f * best) continue;
                    const float tuftScale = 0.75f + 0.25f * hashToFloat(hashCombine(tuftHash, 44));
                    const float blade = 0.55f + 0.45f * hashToFloat(hashCombine(hsh, 30)); // ragged top: every blade its own length
                    height = static_cast<int>(std::lround(maxH * patch * kindScale * tuftScale * (1.0f - 0.25f * best) * blade));
                    height = std::max(height, 1);
                } else {
                    if (r > density * 0.12f) continue;
                    height = 1 + static_cast<int>(hashToFloat(hashCombine(hsh, 7)) * 2.0f);
                }
                if (level == 1) height = (height + 1) / 2;
                if (height <= 0) continue;
                // A tuft mostly shares one blade color; some blades deviate.
                const u64 colorHash = best <= 1.0f && hashToFloat(hashCombine(hsh, 40)) < 0.75f ? tuftHash >> 12 : hsh >> 24;
                const MaterialId blade = biome.grass[colorHash % biome.grass.size()];
                // Taller blades bend away from the tuft center, the tallest twice (one voxel at ~55 % and ~85 %).
                ivec2 lean(0);
                if (level == 0 && height >= 4 && grassKinks_) {
                    vec2 away = vec2(static_cast<float>(w.x) + 0.5f, static_cast<float>(w.z) + 0.5f) - tuftCenter;
                    if (best > 1.0f || glm::dot(away, away) < 0.3f) // lone or central blades lean in a random direction
                        away = vec2(hashToFloat(hashCombine(hsh, 50)) - 0.5f, hashToFloat(hashCombine(hsh, 56)) - 0.5f);
                    if (std::abs(away.x) > std::abs(away.y)) lean.x = away.x > 0 ? 1 : -1;
                    else lean.y = away.y > 0 ? 1 : -1;
                    if (hashToFloat(hashCombine(hsh, 3)) < 0.25f) lean = ivec2(0); // some stand straight
                }
                const int bend1 = static_cast<int>(std::ceil(height * 0.55f));
                const int bend2 = height >= 7 ? static_cast<int>(std::ceil(height * 0.85f)) : height;
                for (int k = 0; k < height; ++k) {
                    const int y = firstAir + k;
                    const ivec2 o = lean * ((k >= bend1 ? 1 : 0) + (k >= bend2 ? 1 : 0));
                    const int bx = x + o.x, bz = z + o.y;
                    if (bx < 0 || bz < 0 || bx >= N || bz >= N) continue;
                    const bool tip = k == height - 1 && height >= 6 && biome.grassSeed != AIR &&
                                     hashToFloat(hashCombine(hsh, 71)) < 0.3f;
                    if (y >= 0 && y < N && ws[voxelIndex(bx, y, bz)] == AIR) ws[voxelIndex(bx, y, bz)] = tip ? biome.grassSeed : blade;
                }
            }
    }

    if (col->growth > 0.0f && yMax > col->minHeight) growThickets(ws, level, origin, *col);
    for (const Windfall* f : windfalls) digRootPit(ws, level, origin, *col, *f); // D-W58
    for (const Placement* p : placements) stamp(ws, level, originL, *p);
    for (const auto& [p, f] : broken) stamp(ws, level, originL, *p, f);
    for (const Windfall* f : windfalls)
        if (!f->falling) stampWindfall(ws, level, originL, *f);
    if (entranceHere) carveEntrances(ws, *col, level, origin);
    if (minePoi_ >= 0 && level <= caveMaxLevel_) drawMines(ws, level, origin, *col);
    if (catacombPoi_ >= 0 && level <= caveMaxLevel_) drawCatacombs(ws, level, origin);
    if (wonders_.cell > 0.0 && level <= caveMaxLevel_) drawWonders(ws, level, origin);
    if (seaCaves_.cell > 0 && level <= caveMaxLevel_) drawSeaCaves(ws, level, origin, *col);
    if (chambers_.cell.x > 0 && level <= caveMaxLevel_ && yMin < top) drawChambers(ws, level, origin); // D-H34

    // Uniform check (cheap early-out for the common all-air/all-stone case).
    const MaterialId first = ws[0];
    bool uniform = true;
    for (int i = 1; i < CHUNK_VOLUME; ++i)
        if (ws[i] != first) {
            uniform = false;
            break;
        }
    if (uniform) return {nullptr, first};
    return {Chunk::fromDense(ws), AIR};
}

// ------------------------------------------------------------------------------------------
// Queries
// ------------------------------------------------------------------------------------------

// Footpaths and old paths are iso-lines of warped noise (|n| < width), present only where a low-frequency mask
// allows (so the network has ends and gaps). Old paths show cobblestones in patches, overgrown in between.
// Mud patches are blobs of a mid-frequency noise; their core sinks into a wallow with wet mud.
float WorldGenerator::isoDistance(const NoiseField& n, double x, double z) const {
    const double d = 4.0;
    const float c = n.point2D(x, z);
    const float gx = (n.point2D(x + d, z) - n.point2D(x - d, z)) / (2.0f * static_cast<float>(d));
    const float gz = (n.point2D(x, z + d) - n.point2D(x, z - d)) / (2.0f * static_cast<float>(d));
    return std::abs(c) / std::max(std::sqrt(gx * gx + gz * gz), 1e-6f);
}

WorldGenerator::Ground WorldGenerator::groundAt(const SurfaceBiome& b, float trail, float oldPath, float mud, float mask,
                                                double x, double z, float slope, bool withGameTrails,
                                                float coarseSlope) const {
    Ground g;
    if (slope > 0.9f) return g;
    // Puddles (D-G4) collect in worn spots of flat paths: their water stands just below the surrounding path, so a
    // puddle never shows a step to its neighbours.
    const bool flat = slope < 0.06f;
    auto puddle = [&](float depthScale) {
        if (!flat || puddleShare_ <= 0.0f) return;
        const float n = vnoise(x, z, 2.2f / voxelSize_, 0x9DD1) + 0.3f * vnoise(x, z, 0.7f / voxelSize_, 0x9DD2);
        const float t = shareThreshold(puddleShare_);
        if (n > t) {
            g.puddle = puddleDepth_ * depthScale * smoothstep(0.0f, 0.2f, n - t);
            if (g.puddle < 0.2f) g.puddle = 0.0f;
        }
    };
    // Loose stones on worn ground.
    auto stones = [&] {
        if (hashToFloat(hash2(static_cast<i64>(x), static_cast<i64>(z), 0x57A1)) < stoneChance_) g.extra |= EXT_STONES;
    };
    // Uneven tread: worn deeper in some stretches than in others.
    auto treadAt = [&] { return 0.55f + 0.45f * (vnoise(x, z, 1.6f / voxelSize_, 0x73EA) * 0.5f + 0.5f); };
    if (b.trails > 0.0f && mask > -0.15f) {
        const float w = trailWidth_ * b.trails * (0.75f + 0.5f * std::abs(mud));
        const float t = trail;
        if (t < w) {
            g.flags |= COL_TRAIL | (t < w * 0.5f ? COL_BARE : 0);
            const float q = t / w;
            g.lower = std::max(g.lower, trailDepth_ * (1.0f - q * q) * treadAt());
            if (q < 0.5f) puddle(1.0f), stones();
        } else if (t < w + vergeWidth_) {
            g.extra |= EXT_VERGE;
        }
    }
    // Game trails (D-G7): narrow animal paths down to the water, worn bare in the middle, wider where several meet.
    if (withGameTrails && b.gameTrails > 0.0f && hydro_->enabled()) {
        const Hydrology::Trail gt = hydro_->gameTrail(x, z);
        if (gt.dist < 1e8f) {
            const float w = gt.halfWidth * b.gameTrails * (0.8f + 0.4f * (vnoise(x, z, 6.0f / voxelSize_, 0x6A7E) * 0.5f + 0.5f));
            if (gt.dist < w) {
                const float q = gt.dist / w;
                g.flags |= COL_TRAIL | (q < 0.45f ? COL_BARE : 0);
                g.lower = std::max(g.lower, trailDepth_ * (1.0f - q * q) * treadAt());
                if (q < 0.45f) puddle(0.8f);
            }
        }
    }
    if (b.oldPaths > 0.0f && mask < 0.35f) {
        const float w = oldPathWidth_ * b.oldPaths;
        // Sunken lane (D-G9): centuries of carts and rain cut old paths into slopes, with steep banks either side.
        if (hollowWayDepth_ > 0.0f && coarseSlope > hollowWaySlope_.x) {
            const float q = oldPath / (w * hollowWayWidth_);
            if (q < 1.0f)
                g.lower = std::max(g.lower, hollowWayDepth_ * smoothstep(hollowWaySlope_.x, hollowWaySlope_.y, coarseSlope) *
                                                (1.0f - smoothstep(0.55f, 1.0f, q)) *
                                                (0.7f + 0.3f * (vnoise(x, z, 20.0f / voxelSize_, 0x401E) * 0.5f + 0.5f)));
        }
        if (oldPath < w) {
            // Cart track: two ruts with a grassy strip between them, worn shoulders outside.
            const float q = oldPath / w;
            const float rq = (q - 0.45f) / 0.2f; // -1..1 across a rut
            if (q < 0.25f) {
                g.extra |= EXT_STRIP;
            } else {
                g.flags |= COL_OLDPATH;
                if (std::abs(rq) < 1.0f) {
                    g.extra |= EXT_RUT;
                    g.lower = std::max(g.lower, rutDepth_ * (1.0f - rq * rq) * treadAt());
                    if (std::abs(rq) < 0.6f) {
                        g.flags |= COL_BARE;
                        puddle(1.0f);
                        stones();
                    }
                }
                // Cobbles in patches along the path, single stones missing (not in the grassy middle).
                const u64 h = hash2(static_cast<i64>(std::floor(x / 3.0)), static_cast<i64>(std::floor(z / 3.0)), 0x0C0B);
                if (mask < 0.0f && hashToFloat(h) < 0.6f && hashToFloat(hash2(static_cast<i64>(x), static_cast<i64>(z), 0x0C0C)) < 0.75f)
                    g.flags |= COL_COBBLE | COL_BARE;
            }
        } else if (oldPath < w + vergeWidth_) {
            g.extra |= EXT_VERGE;
        }
    }
    if (b.mud > 0.0f) {
        const float thr = 1.0f - b.mud * 2.0f;
        if (mud > thr) {
            g.flags |= COL_MUD;
            g.lower = std::max(g.lower, std::min((mud - thr) * 4.0f, 1.0f) * mudDepth_);
            if (mud > thr + 0.12f) g.flags |= COL_WET | COL_BARE;
        }
    }
    if (g.flags & (COL_TRAIL | COL_OLDPATH | COL_MUD)) g.extra &= ~EXT_VERGE;
    return g;
}

bool WorldGenerator::onGroundFeature(double x, double z, int biome, float coarseSlope) const {
    const SurfaceBiome& b = surface_[biome];
    if (b.trails <= 0.0f && b.oldPaths <= 0.0f && b.mud <= 0.0f) return false;
    const Ground g = groundAt(b, isoDistance(nTrail_, x, z), isoDistance(nOldPath_, x, z), nMud_.point2D(x, z), nGroundMask_.point2D(x, z),
                              x, z, 0.0f, true, coarseSlope);
    return (g.flags & (COL_TRAIL | COL_OLDPATH | COL_MUD)) != 0 || (g.extra & EXT_STRIP) != 0 ||
           g.lower > 0.3f / voxelSize_; // banks of a sunken lane
}

WorldGenerator::SurfaceInfo WorldGenerator::surfaceAt(double x, double z, bool withSpots) const {
    const SandScope sand(sandShift_); // D-G51
    const Raw raw = sampleRaw(x, z);
    Composed c = compose(raw, x, z, false);
    if (withSpots) applySpots(c, x, z, 0);
    SurfaceInfo info;
    bool inVillage = false;
    info.height = settle(c.rawHeight, x, z, nullptr, &inVillage);
    info.biome = !surface_[c.biome].special.empty() && !inVillage
                     ? c.biome
                     : climateBiome(selectBiome(seenHeight(info.height, c.lift), raw.temp * 0.5f + 0.5f, raw.humid * 0.5f + 0.5f, raw.detail * 0.03f),
                                    raw, info.height, raw.detail * 0.03f);
    info.inVillage = inVillage;
    info.water = std::max(seaLevel_, c.water);
    info.river = c.river;
    Segments paths;
    if (planet_) poiPathsNear(x, z, x, z, paths);
    info.ground = groundAt(surface_[info.biome], isoDistance(nTrail_, x, z), std::min(isoDistance(nOldPath_, x, z), poiPathDistance(paths, x, z)), nMud_.point2D(x, z),
                           nGroundMask_.point2D(x, z), x, z, 0.0f).flags;
    return info;
}

// Mud that dries shrinks into plates with cracks between them (D-W51); sand and pebbles stay what they are.
MaterialId WorldGenerator::dryBed(MaterialId bed, bool mud, double x, double z, int step, bool& crack) const {
    if (!mud && (bed >= muddy_.size() || !muddy_[bed])) return bed;
    const float size = 0.8f / voxelSize_; // of a plate (voxels)
    const double gx = x / size, gz = z / size;
    const i64 ix = static_cast<i64>(std::floor(gx)), iz = static_cast<i64>(std::floor(gz));
    float first = 1e9f, second = 1e9f;
    u64 plate = 0;
    for (i64 j = iz - 1; j <= iz + 1; ++j)
        for (i64 i = ix - 1; i <= ix + 1; ++i) {
            const u64 hc = hash2(i, j, 0xC7AC);
            const float d = static_cast<float>(glm::length(dvec2(static_cast<double>(i) + 0.15 + 0.7 * hashToFloat(hc) - gx, static_cast<double>(j) + 0.15 + 0.7 * hashToFloat(hashCombine(hc, 1)) - gz)));
            if (d < first) second = first, first = d, plate = hc;
            else second = std::min(second, d);
        }
    crack = step == 1 && (second - first) * size < 1.1f;
    return hashToFloat(hashCombine(plate, 2)) < 0.4f ? mudDryLight_ : mudDry_;
}

WaterStage WorldGenerator::waterStageAt(double x, double z) const {
    const SandScope sand(sandShift_);
    return compose(sampleRaw(x, z), x, z, false).stage;
}

WorldGenerator::ClimateInfo WorldGenerator::climateAt(double x, double z, bool withSpots) const {
    const SandScope sand(sandShift_); // D-G51
    const Raw raw = sampleRaw(x, z);
    Composed c = compose(raw, x, z, false);
    if (withSpots) applySpots(c, x, z, 0);
    ClimateInfo info;
    info.temperature = raw.temp * 0.5f + 0.5f;
    info.humidity = raw.humid * 0.5f + 0.5f;
    info.river = c.river;
    info.height = settle(c.rawHeight, x, z, nullptr, nullptr);
    info.caveGround = c.dunes ? c.still : info.height;
    info.water = std::max(seaLevel_, c.water);
    info.waterKind = c.water > seaLevel_ ? c.waterKind : 0;
    if (const float w = c.stage.surface(info.water, info.height, waterState(), seaLevel_, voxelSize_); w != info.water) { // D-W51
        if (info.height >= info.water && w > info.height) info.waterKind = seaRise_ > 0.0f && w <= c.stage.seaSurface(seaLevel_, seaRise_, voxelSize_) ? 0 : 1; // D-W55
        info.water = std::max(seaLevel_, w);
    }
    info.biome = climateBiome(selectBiome(seenHeight(info.height, c.lift), info.temperature, info.humidity, raw.detail * 0.03f), raw,
                              info.height, raw.detail * 0.03f);
    info.surfaceBiome = rootBiome(c.biome); // animals and sounds know the main biomes; a beech hall or primeval forest is forest
    return info;
}

std::vector<PointOfInterest> WorldGenerator::pointsOfInterest(dvec3 center, double radius) const {
    std::vector<PointOfInterest> out;
    std::vector<const Village*> near;
    villagesNear(center.x - radius, center.z - radius, center.x + radius, center.z + radius, near);
    for (const Village* v : near)
        out.push_back({"village", v->name, dvec3(v->center.x, v->baseHeight, v->center.y)});
    for (size_t t = 0; t < poiDefs_.size(); ++t) {
        const PoiDef& d = poiDefs_[t];
        const i64 cx0 = static_cast<i64>(std::floor((center.x - radius) / d.cellSize));
        const i64 cx1 = static_cast<i64>(std::floor((center.x + radius) / d.cellSize));
        const i64 cz0 = static_cast<i64>(std::floor((center.z - radius) / d.cellSize));
        const i64 cz1 = static_cast<i64>(std::floor((center.z + radius) / d.cellSize));
        for (i64 cz = cz0; cz <= cz1; ++cz)
            for (i64 cx = cx0; cx <= cx1; ++cx) {
                if (!poiReaches(static_cast<int>(t), cx, cz, center.x - radius, center.z - radius, center.x + radius, center.z + radius)) continue;
                const Poi& p = poi(static_cast<int>(t), cx, cz);
                if (!p.valid) continue;
                if (glm::length(dvec2(p.center.x - center.x, p.center.z - center.z)) > radius) continue;
                out.push_back({d.kind, d.shrine == 1 ? shrineSitePlan(cx, cz).name : d.label, p.center});
            }
    }
    for (const Chasms::Site& s : chasms_.sites())
        if (glm::length(dvec2(s.center.x - center.x, s.center.z - center.z)) <= radius) out.push_back({"chasm", s.name, s.center + dvec3(s.radius * 1.35, 20.0, 0.0)});
    for (const Spring& sp : springsNear(center, radius))
        if (sp.radius >= springPoiRadius_) out.push_back({"spring", "Quelltopf", sp.center});
    for (const Waterfall& f : waterfallsNear(center, radius, false)) // underground ones are no places on the map
        if (f.drop >= fallPoiDrop_ && !f.underground) out.push_back({"waterfall", "Wasserfall", f.lip});
    for (const auto& [at, maar] : volcanoesNear(center.x - radius, center.z - radius, center.x + radius, center.z + radius))
        if (glm::length(dvec2(at.x - center.x, at.z - center.z)) <= radius)
            out.push_back({maar ? "maar" : "volcano", maar ? "Maar" : "Vulkankegel", at});
    for (const dvec3& m : mesasNear(center.x - radius, center.z - radius, center.x + radius, center.z + radius))
        if (glm::length(dvec2(m.x - center.x, m.z - center.z)) <= radius) out.push_back({"mesa", "Tafelberg", m});
    std::sort(out.begin(), out.end(), [&](const auto& a, const auto& b) {
        return glm::length(a.position - center) < glm::length(b.position - center);
    });
    {
        std::vector<const CaveEntrance*> es;
        entrancesNear(center.x - radius, center.z - radius, center.x + radius, center.z + radius, es);
        for (const CaveEntrance* e : es)
            if (chasms_.sites().empty() || chasms_.rimDistance(e->origin.x, e->origin.z) > 100.0f) out.push_back({"cave", e->name, e->origin});
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> WorldGenerator::pointOfInterestKinds() const {
    std::vector<std::pair<std::string, std::string>> out;
    const auto add = [&](const std::string& kind, const std::string& label) {
        for (const auto& [k, l] : out)
            if (k == kind) return;
        out.emplace_back(kind, label);
    };
    for (const PoiDef& d : poiDefs_) add(d.kind, d.label);
    add("village", "Dorf");
    if (springPoiRadius_ < 1e8f) add("spring", "Quelltopf");
    if (fallPoiDrop_ < 1e8f) add("waterfall", "Wasserfall");
    if (!chasms_.sites().empty()) add("chasm", "Schlund");
    add("mesa", "Tafelberg");
    if (rockMap_ && landforms_.volcanoCell > 0.0) add("volcano", "Vulkankegel"), add("maar", "Maar");
    add("cave", "Höhleneingang");
    return out;
}

void WorldGenerator::sampleSurfaceGrid(i64 x0, i64 z0, int nx, int nz, int step, MapSample* out) const {
    // Same rules as surfaceAt() (biome incl. special biomes, water level) and buildColumn() (ground features from
    // gridded noise), evaluated on a raster so whole map tiles are cheap.
    const size_t n = static_cast<size_t>(nx) * nz;
    thread_local std::array<std::vector<float>, 9> raw;
    const NoiseField* fields[9] = {&nCont_, &nHills_, &nMountMask_, &nMount_, &nRiver_,
                                   &nTemp_, &nHumid_, &nDetail_, &nStrata_};
    for (int i = 0; i < 9; ++i) {
        raw[i].resize(n);
        fields[i]->grid2D(raw[i].data(), x0, z0, nx, nz, step);
    }
    thread_local std::vector<PlanetSample> planetH;
    planetH.resize(n);
    planetGrid(planetH.data(), x0, z0, nx, nz, step);
    // Ground noise with a one-sample border for the iso-line distance (gradient).
    const int gx = nx + 2, gz = nz + 2;
    thread_local std::array<std::vector<float>, 4> groundN;
    const NoiseField* gfields[4] = {&nTrail_, &nOldPath_, &nMud_, &nGroundMask_};
    for (int i = 0; i < 4; ++i) {
        groundN[i].resize(static_cast<size_t>(gx) * gz);
        gfields[i]->grid2D(groundN[i].data(), x0 - step, z0 - step, gx, gz, step);
    }
    std::vector<const Village*> near;
    villagesNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + i64(nx) * step),
                 static_cast<double>(z0 + i64(nz) * step), near);
    std::vector<Pad> pads; // built places (D-G15)
    padsNear(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + i64(nx) * step),
             static_cast<double>(z0 + i64(nz) * step), pads);
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            const size_t k = i + static_cast<size_t>(j) * nx;
            Raw r{raw[0][k], raw[1][k], raw[2][k], raw[3][k], raw[4][k], raw[5][k], raw[6][k], raw[7][k], raw[8][k]};
            applyPlanet(r, planetH[k]);
            const double x = static_cast<double>(x0 + i64(i) * step), z = static_cast<double>(z0 + i64(j) * step);
            Composed c = compose(r, x, z, false);
            applySpots(c, x, z, std::bit_width(static_cast<unsigned>(step)) - 1);
            MapSample& s = out[k];
            s.stand = 255; // the sample array is reused between tiles
            s.temperature = r.temp * 0.5f + 0.5f;
            s.humidity = r.humid * 0.5f + 0.5f;
            s.height = c.rawHeight;
            s.water = std::max(seaLevel_, c.water);
            s.flags = c.river > 0.5f ? MapSample::RIVER : 0;
            if (!chasms_.sites().empty() && chasms_.rimDistance(x, z) < 0.0f) s.flags |= MapSample::CHASM;
            s.ground = 0;
            bool inVillage = false, onPath = false;
            if (!near.empty()) {
                s.height = settleVillages(c.rawHeight, x, z, &onPath, &inVillage);
                if (onPath) s.flags |= MapSample::PATH;
                if (inVillage) s.flags |= MapSample::VILLAGE;
            }
            if (!pads.empty()) s.height = applyPads(s.height, x, z, pads);
            const int biome = !surface_[c.biome].special.empty() && !inVillage
                                  ? c.biome
                                  : (s.height == c.rawHeight ? c.biome
                                                             : climateBiome(selectBiome(seenHeight(s.height, c.lift), s.temperature, s.humidity, r.detail * 0.03f),
                                                                            r, s.height, r.detail * 0.03f));
            s.biome = static_cast<BiomeId>(biome);
            {
                const SiteInfo si = site(r, c, x, z);
                s.moisture = si.moisture;
                s.north = si.north;
                s.position = si.position;
                s.soil = static_cast<u8>(si.soil);
            }
            s.rock = static_cast<u8>(rockTypeAt(x, z)); // 255 = none
            if (r.land.n) {
                s.land = r.land.type[0];
                s.land2 = r.land.n > 1 ? r.land.type[1] : 255;
                s.landW = r.land.w[0];
                s.region = r.land.region;
                if (const StandType* st = standAt(x, z, biome)) s.stand = static_cast<u8>(st - standTypes_.data());
            }
            if (s.height > s.water + 0.4f / voxelSize_ && c.river < 0.2f) {
                const size_t g = (i + 1) + static_cast<size_t>(j + 1) * gx;
                auto iso = [&](const std::vector<float>& nv) {
                    const float ddx = (nv[g + 1] - nv[g - 1]) / (2.0f * step), ddz = (nv[g + gx] - nv[g - gx]) / (2.0f * step);
                    return std::abs(nv[g]) / std::max(std::sqrt(ddx * ddx + ddz * ddz), 1e-6f);
                };
                s.ground = groundAt(surface_[biome], iso(groundN[0]), iso(groundN[1]), groundN[2][g], groundN[3][g], x, z, 0.0f,
                                    step * voxelSize_ <= 2.0f).flags;
            }
        }
}

std::vector<std::vector<vec2>> WorldGenerator::gameTrailsNear(dvec3 c, double r) const {
    std::vector<std::vector<vec2>> out;
    hydro_->gameTrailsNear(c.x - r, c.z - r, c.x + r, c.z + r, out);
    return out;
}

dvec3 WorldGenerator::findSpawn() const {
    // Prefer spawning next to the nearest village so the first playtest shows something.
    const double searchRadius = villageCell_ > 0 ? villageCell_ * 4 : 0;
    if (searchRadius > 0) {
        std::vector<const Village*> near;
        villagesNear(-searchRadius, -searchRadius, searchRadius, searchRadius, near);
        const Village* best = nullptr;
        for (const Village* v : near)
            if (!best || glm::length(v->center) < glm::length(best->center)) best = v;
        if (best) {
            const dvec2 p = best->center + dvec2(best->radius * 0.25, best->radius * 0.1);
            return {p.x, best->baseHeight + 1.0, p.y};
        }
    }
    const SurfaceInfo s = surfaceAt(0, 0);
    return {0.0, std::max(s.height, s.water) + 2.0, 0.0};
}

WorldGenerator::SwayField WorldGenerator::swayField(i64vec2 min, int size, double cell) const {
    constexpr int LEVEL = 1; // columns the streaming has cached around the camera
    constexpr i64 STEP = i64(1) << LEVEL, WIDTH = CHUNK_SIZE * STEP;
    const auto columnOf = [](i64 v) { return v >= 0 ? v / WIDTH : -((-v + WIDTH - 1) / WIDTH); };
    const i64 margin = static_cast<i64>(8.0f / voxelSize_); // crowns reach in from outside
    const i64vec2 max = min + static_cast<i64>(std::ceil(size * cell));
    const auto cellsFrom = [&](i64 c, i64 lo) { // first cell whose center lies at or beyond the column's edge
        return std::clamp(static_cast<int>(std::ceil(static_cast<double>(c * WIDTH - lo) / cell - 0.5)), 0, size);
    };
    SwayField out;
    out.ground.assign(static_cast<size_t>(size) * size, 0.0f);
    for (i64 cz = columnOf(min.y - margin); cz <= columnOf(max.y + margin); ++cz)
        for (i64 cx = columnOf(min.x - margin); cx <= columnOf(max.x + margin); ++cx) {
            const auto col = column(LEVEL, cx, cz);
            const auto storms = stormColumn(*col, LEVEL, cx * WIDTH, cz * WIDTH);
            for (int z = cellsFrom(cz, min.y); z < cellsFrom(cz + 1, min.y); ++z)
                for (int x = cellsFrom(cx, min.x); x < cellsFrom(cx + 1, min.x); ++x) {
                    const auto local = [&](int i, i64 lo, i64 c) {
                        return std::clamp(static_cast<int>((static_cast<i64>((i + 0.5) * cell) + lo - c * WIDTH) / STEP), 0, CHUNK_SIZE - 1);
                    };
                    out.ground[static_cast<size_t>(z) * size + x] = col->height[local(x, min.x, cx) + local(z, min.y, cz) * CHUNK_SIZE];
                }
            for (const Placement& p : col->placements) {
                // Placements reach over several columns: the one that holds the anchor reports them.
                if (columnOf(p.anchor.x) != cx || columnOf(p.anchor.z) != cz) continue;
                if (const Windfall* f = storms ? storms->of(p) : nullptr; f && f->kind != Windfall::Torn) continue; // D-W58
                const Structure& s = structures_.get(p.structure);
                const VoxelModel& m = s.variants[p.variant].mips[0];
                const ivec3 sz = m.size(), an = m.anchor();
                const float height = static_cast<float>(sz.y - an.y - s.sink);
                if (s.sway == 0.0f || (s.sway < 0.0f && height * voxelSize_ < 1.5f)) continue; // trees hardly move down there
                SwayingPlant plant{p.anchor + i64vec3(0, s.sink, 0), height,
                                   static_cast<float>(std::max({an.x, sz.x - an.x, an.z, sz.z - an.z})), std::max(s.sway, 0.0f), -1};
                for (int y = an.y + s.sink + static_cast<int>(0.6f / voxelSize_); y < sz.y && plant.trunk < 0; ++y)
                    if (m.get(an.x, y, an.z) != AIR) plant.trunk = y - an.y - s.sink;
                out.plants.push_back(plant);
            }
        }
    return out;
}

std::vector<WorldGenerator::StructureHit> WorldGenerator::structuresAt(i64vec3 v) const {
    std::vector<StructureHit> out;
    const auto col = column(0, floorDiv(v.x, static_cast<i64>(CHUNK_SIZE)), floorDiv(v.z, static_cast<i64>(CHUNK_SIZE)));
    for (const Placement& p : col->placements) {
        const VoxelModel& m = structures_.get(p.structure).variants[p.variant].mips[0];
        const ivec3 a = m.anchor(), sz = m.size();
        // Inverse of stamp(): world offset from the anchor, rotated back into the model.
        const ivec2 mxz = inverseRotateXZ(static_cast<int>(v.x - p.anchor.x), static_cast<int>(v.z - p.anchor.z), p.rotation) +
                          ivec2(a.x, a.z);
        const ivec3 local(mxz.x, static_cast<int>(v.y - p.anchor.y) + a.y, mxz.y);
        if (glm::any(glm::lessThan(local, ivec3(0))) || glm::any(glm::greaterThanEqual(local, sz))) continue;
        out.push_back({p, local, m.get(local.x, local.y, local.z)});
    }
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return (a.material != AIR) > (b.material != AIR); });
    return out;
}

std::vector<Placement> WorldGenerator::placementsNear(dvec3 center, double radius, int level) const {
    level = std::clamp(level, 0, levels_ - 1);
    const i64 width = static_cast<i64>(CHUNK_SIZE) << level;
    const auto columnOf = [&](double v) { return floorDiv(static_cast<i64>(std::floor(v)), width); };
    std::vector<Placement> out;
    for (i64 cz = columnOf(center.z - radius); cz <= columnOf(center.z + radius); ++cz)
        for (i64 cx = columnOf(center.x - radius); cx <= columnOf(center.x + radius); ++cx) {
            std::shared_ptr<const Column> col;
            {
                std::lock_guard lock(columnMutex_);
                if (auto it = columns_.find(columnKey(level, cx, cz)); it != columns_.end()) col = it->second.first;
            }
            if (!col) col = buildColumn(level, cx, cz);
            for (const Placement& p : col->placements) {
                // Placements reach over several columns: the one that holds the anchor reports them.
                if (floorDiv(p.anchor.x, width) != cx || floorDiv(p.anchor.z, width) != cz) continue;
                if (glm::length(dvec2(p.anchor.x - center.x, p.anchor.z - center.z)) <= radius) out.push_back(p);
            }
        }
    return out;
}

std::vector<WorldGenerator::Waterfall> WorldGenerator::waterfallsNear(dvec3 center, double radius, bool halls) const {
    std::vector<Waterfall> out;
    if (!hydro_->enabled()) return out;
    std::vector<Hydrology::Fall> falls;
    hydro_->fallsNear(center.x - radius, center.z - radius, center.x + radius, center.z + radius, falls);
    for (const Hydrology::Fall& f : falls) {
        if (glm::length(dvec2(f.lip.x - center.x, f.lip.y - center.z)) > radius) continue;
        out.push_back({dvec3(f.lip.x, f.top, f.lip.y), f.top - f.bottom, f.halfWidth * 2.0f, f.dir});
    }
    // Falls of sinking streams inside their caves (D-H3).
    std::vector<const CaveEntrance*> es;
    waterEntrancesNear(center.x - radius, center.z - radius, center.x + radius, center.z + radius, es);
    for (const CaveEntrance* e : es)
        for (size_t i = 0; i + 1 < e->basins.size(); ++i) {
            const CaveEntrance::Basin& b = e->basins[i];
            if (!b.lip) continue;
            const dvec3 lip = e->origin + dvec3(b.lipPos.x, b.level, b.lipPos.y);
            if (glm::length(lip - center) > radius) continue;
            out.push_back({lip, b.level - e->basins[i + 1].level, b.lipHalf * 2.0f, b.lipDir, true});
        }
    if (halls && pools_.enabled) // falls from the ceilings of flooded halls (D-H14)
        for (const LavaFall& f : lavaFallsNear(center, radius))
            if (f.pool == pools_.water) out.push_back({f.foot + dvec3(0.0, f.height, 0.0), f.height, f.width + 6.0f, vec2(-std::sin(f.turn), std::cos(f.turn)), true});
    return out;
}

std::vector<WorldGenerator::Spring> WorldGenerator::springsNear(dvec3 center, double radius) const {
    std::vector<Spring> out;
    if (!hydro_->enabled()) return out;
    std::vector<Hydrology::Spring> springs;
    hydro_->springsNear(center.x - radius, center.z - radius, center.x + radius, center.z + radius, springs);
    for (const Hydrology::Spring& sp : springs)
        if (glm::length(dvec2(sp.center.x - center.x, sp.center.y - center.z)) <= radius)
            out.push_back({dvec3(sp.center.x, sp.level, sp.center.y), sp.radius, sp.depth});
    return out;
}

} // namespace vox
