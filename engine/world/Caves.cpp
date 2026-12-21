// Caves and underground biomes: the cave layer below the surface (noise caverns and tunnels), the underground biomes
// that paint it, and their decorations. Part of WorldGenerator, data in assets/caves.json. Entrances from the surface
// live in CaveEntrances.cpp (D-G1).
//
// Cave space = cheese caverns (fbm above a threshold) or tunnels (two simplex fields both near zero), closed within
// `minDepth` of the surface and faded in over 8 m below it. Chunks sample the noise on a half-resolution lattice and
// interpolate; point queries (sampleCaves, maps) sample it exactly.
#include "world/CavesInline.hpp"

#include "core/Hash.hpp"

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
    // Regions (D-H2): cells of cellSize [horizontal, vertical] m, one jittered feature point each.
    const auto& rg = caves.at("regions");
    const vec2 cell = readRange(rg, "cellSize", {220.0f, 70.0f});
    regionSize_ = dvec3(cell.x, cell.y, cell.x) * static_cast<double>(toVox);
    regionJitter_ = rg.value("jitter", regionJitter_);
    regionWarp_ = rg.value("warp", 30.0f) * toVox;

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
        u.wall = matOrAir(b, "wall");
        u.floor = matOrAir(b, "floor");
        u.ceiling = matOrAir(b, "ceiling");
        u.liquid = matOrAir(b, "liquid");
        u.liquidLevel = b.value("liquidLevel", -1e9f);
        u.affinityDepth = b.value("affinityDepth", 40.0f);
        u.mapColor = b.contains("mapColor") ? hexToSrgb(b["mapColor"].get<std::string>())
                                            : linearToSrgb(mats_.get(u.floor != AIR ? u.floor : u.wall != AIR ? u.wall : stone_).color);
        if (b.contains("surfaceAffinity"))
            for (const auto& [name, val] : b["surfaceAffinity"].items())
                u.surfaceAffinity[biomeIndex(name)] = val.get<float>();
        if (b.contains("decorations"))
            for (const auto& d : b["decorations"]) {
                CaveDecoration deco;
                const std::string type = d.at("type").get<std::string>();
                if (type == "crystal") deco.type = CaveDecoration::Type::Crystal;
                else if (type == "stalactite") deco.type = CaveDecoration::Type::Stalactite;
                else if (type == "stalagmite") deco.type = CaveDecoration::Type::Stalagmite;
                else if (type == "mushroom") deco.type = CaveDecoration::Type::Mushroom;
                else if (type == "vine") deco.type = CaveDecoration::Type::Vine;
                else throw std::runtime_error("Unknown cave decoration: " + type);
                deco.material = mats_.id(d.at("material").get<std::string>());
                deco.material2 = matOrAir(d, "material2");
                deco.density = d.at("density").get<float>();
                u.decorations.push_back(deco);
            }
        if (!u.surfaceAffinity.empty()) maxAffinityDepth_ = std::max(maxAffinityDepth_, u.affinityDepth);
        underground_.push_back(std::move(u));
    }
    if (underground_.empty()) throw std::runtime_error("caves.json needs at least one underground biome");
    if (underground_.size() > 255) throw std::runtime_error("caves.json: at most 255 underground biomes");
    for (size_t l = 0; l < caveLayers_.size(); ++l) {
        float total = 0.0f;
        for (const UndergroundBiome& u : underground_) total += u.layerWeight[l];
        if (total <= 0.0f) throw std::runtime_error("caves.json: no underground biome in layer " + caveLayers_[l].name);
    }
}

// ------------------------------------------------------------------------------------------
// Cave space and underground biomes
// ------------------------------------------------------------------------------------------

// All regions whose feature point can be the nearest one for some position in [lo, hi] (level-0 voxels, before the
// warp). Feature points lie within their cell's jitter box, so two rings of cells around the warped box suffice; the
// rest is pruned by distance (a point farther from the box than the best point's farthest corner never wins).
// Chunks and point queries use the same rule, so both see the same region.
int WorldGenerator::regionCandidates(dvec3 lo, dvec3 hi, CaveRegion* out, int maxOut) const {
    const dvec3 w = dvec3(1.0, 0.5, 1.0) * (static_cast<double>(regionWarp_) * 1.1);
    const dvec3 a = (lo - w) / regionSize_, b = (hi + w) / regionSize_;
    const i64vec3 c0 = i64vec3(glm::floor(a)) - i64vec3(2), c1 = i64vec3(glm::floor(b)) + i64vec3(2);
    struct Cand {
        CaveRegion r;
        double dmin, dmax;
    };
    thread_local std::vector<Cand> all;
    all.clear();
    double bound = 1e300;
    const u64 seed = static_cast<u64>(seed_) ^ 0xCA7E5E610ull;
    for (i64 cz = c0.z; cz <= c1.z; ++cz)
        for (i64 cy = c0.y; cy <= c1.y; ++cy)
            for (i64 cx = c0.x; cx <= c1.x; ++cx) {
                const u64 h = hash3(cx, cy, cz, seed);
                auto jit = [&](u64 k) { return 0.5 + regionJitter_ * (hashToFloat(hashCombine(h, k)) - 0.5); };
                const dvec3 q = dvec3(cx, cy, cz) + dvec3(jit(1), jit(2), jit(3));
                const dvec3 dn = glm::max(glm::max(a - q, q - b), dvec3(0.0));
                const dvec3 df = glm::max(glm::abs(q - a), glm::abs(q - b));
                const double dmax = glm::dot(df, df);
                bound = std::min(bound, dmax);
                all.push_back({{q, hashCombine(h, 4)}, glm::dot(dn, dn), dmax});
            }
    int n = 0;
    std::sort(all.begin(), all.end(), [](const Cand& x, const Cand& y) { return x.dmin < y.dmin; });
    for (const Cand& c : all) {
        if (c.dmin > bound || n >= maxOut) break;
        out[n++] = c.r;
    }
    return n;
}

int WorldGenerator::undergroundBiomeAt(dvec3 p) const {
    const ClimateInfo c = climateAt(p.x, p.z);
    const float depth = c.height - static_cast<float>(p.y);
    if (depth <= caveMinDepth_) return -1;
    CaveRegion cand[MAX_REGION_CANDIDATES];
    const int n = regionCandidates(p, p, cand, MAX_REGION_CANDIDATES);
    const float ua = nUgA_.point3D(p.x, p.y, p.z), ub = nUgB_.point3D(p.x, p.y, p.z), uc = nUgC_.point3D(p.x, p.y, p.z);
    return cavePick(cand, n, p, ua, ub, uc, depth, c.surfaceBiome).biome; // same biome as chunk generation
}

int WorldGenerator::caveLayerAt(dvec3 p) const {
    const ClimateInfo c = climateAt(p.x, p.z);
    const float depth = c.height - static_cast<float>(p.y);
    if (depth <= caveMinDepth_) return -1;
    return caveShape(depth * voxelSize_ + nUgC_.point3D(p.x, p.y, p.z) * layerWarp_).layer;
}

void WorldGenerator::sampleCaves(int count, const double* x, const double* y, const double* z, const float* surfaceHeight,
                                 const u8* surfaceBiome, CaveSample* out, const float* waterLevel) const {
    thread_local std::vector<float> ch, cl, ta, tb, ua, ub, uc;
    for (auto* v : {&ch, &cl, &ta, &tb, &ua, &ub, &uc}) v->resize(count);
    nCheese_.positions3D(ch.data(), count, x, y, z);
    nCheeseLarge_.positions3D(cl.data(), count, x, y, z);
    nTunnelA_.positions3D(ta.data(), count, x, y, z);
    nTunnelB_.positions3D(tb.data(), count, x, y, z);
    nUgA_.positions3D(ua.data(), count, x, y, z);
    nUgB_.positions3D(ub.data(), count, x, y, z);
    nUgC_.positions3D(uc.data(), count, x, y, z);
    CaveRegion cand[MAX_REGION_CANDIDATES];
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
        const int n = regionCandidates(p, p, cand, MAX_REGION_CANDIDATES);
        const CavePick k = cavePick(cand, n, p, ua[i], ub[i], uc[i], depth, surfaceBiome[i]);
        const UndergroundBiome& u = underground_[k.biome];
        s.underground = static_cast<u8>(k.biome);
        s.state = CaveSample::ROCK;
        if (caveCarved(ch[i], cl[i], ta[i], tb[i], depth, k.shape, u))
            s.state = u.liquid != AIR && wy < k.liquidY ? CaveSample::LIQUID : CaveSample::AIR;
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
    if (c.large) nCheeseLarge_.grid3D(c.cheeseLarge.data(), origin.x, origin.y, origin.z, CN, 2 * step);
    nUgA_.grid3D(c.ugA.data(), origin.x, origin.y, origin.z, UN, 8 * step);
    nUgB_.grid3D(c.ugB.data(), origin.x, origin.y, origin.z, UN, 8 * step);
    nUgC_.grid3D(c.ugC.data(), origin.x, origin.y, origin.z, UN, 8 * step);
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

// Cave walls, floors and ceilings in the underground biome's materials; decorations on level 0.
void WorldGenerator::decorateCaves(MaterialId* ws, const u8* ug, int level, i64vec3 origin) const {
    constexpr int N = CHUNK_SIZE;
    auto isAir = [&](int x, int y, int z) { return ws[voxelIndex(x, y, z)] == AIR; };
    for (int z = 0; z < N; ++z)
        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x) {
                const int vi = voxelIndex(x, y, z);
                if (ws[vi] == AIR || ug[vi] == 0xFF || mats_.isLiquid(ws[vi])) continue;
                const UndergroundBiome& u = underground_[ug[vi]];
                const bool airAbove = y + 1 < N && isAir(x, y + 1, z);
                const bool airBelow = y > 0 && isAir(x, y - 1, z);
                const bool airSide = (x > 0 && isAir(x - 1, y, z)) || (x + 1 < N && isAir(x + 1, y, z)) ||
                                     (z > 0 && isAir(x, y, z - 1)) || (z + 1 < N && isAir(x, y, z + 1));
                if (airAbove && u.floor != AIR) ws[vi] = u.floor;
                else if (airBelow && u.ceiling != AIR) ws[vi] = u.ceiling;
                else if ((airAbove || airBelow || airSide) && u.wall != AIR) ws[vi] = u.wall;
                if (level != 0 || u.decorations.empty() || !(airAbove || airBelow)) continue;
                const i64vec3 w = origin + i64vec3(x, y, z);
                const u64 hsh = hash3(w.x, w.y, w.z, static_cast<u64>(seed_) ^ 0xDEC0);
                const float roll = hashToFloat(hsh);
                float acc = 0.0f;
                for (const CaveDecoration& d : u.decorations) {
                    acc += d.density;
                    if (roll >= acc) continue;
                    Rng rng(hsh);
                    const int dir = airAbove ? 1 : -1;
                    auto put = [&](int px, int py, int pz, MaterialId m) {
                        if (px < 0 || py < 0 || pz < 0 || px >= N || py >= N || pz >= N) return;
                        MaterialId& dst = ws[voxelIndex(px, py, pz)];
                        if (dst == AIR) dst = m;
                    };
                    switch (d.type) {
                    case CaveDecoration::Type::Crystal: {
                        const int spikes = rng.rangeInt(2, 5);
                        for (int s = 0; s < spikes; ++s) {
                            const vec3 v = glm::normalize(vec3(rng.range(-0.6f, 0.6f), dir, rng.range(-0.6f, 0.6f)));
                            const int len = rng.rangeInt(4, 13);
                            for (int k = 0; k < len; ++k) {
                                const ivec3 p = ivec3(x, y, z) + ivec3(glm::round(v * static_cast<float>(k + 1)));
                                put(p.x, p.y, p.z, d.material);
                                if (k < len / 3) put(p.x + 1, p.y, p.z, d.material);
                            }
                        }
                        break;
                    }
                    case CaveDecoration::Type::Stalactite:
                    case CaveDecoration::Type::Stalagmite: {
                        const bool down = d.type == CaveDecoration::Type::Stalactite;
                        if (down != (dir < 0)) break;
                        const int len = rng.rangeInt(5, 16);
                        const float r0 = rng.range(1.0f, 2.6f);
                        for (int k = 0; k < len; ++k) {
                            const float r = r0 * (1.0f - static_cast<float>(k) / len);
                            const int ri = static_cast<int>(std::ceil(r));
                            for (int dz = -ri; dz <= ri; ++dz)
                                for (int dx = -ri; dx <= ri; ++dx)
                                    if (dx * dx + dz * dz <= r * r + 0.3f) put(x + dx, y + dir * (k + 1), z + dz, d.material);
                        }
                        break;
                    }
                    case CaveDecoration::Type::Mushroom: {
                        if (dir < 0) break;
                        const int hgt = rng.rangeInt(4, 10);
                        for (int k = 1; k <= hgt; ++k) put(x, y + k, z, d.material);
                        const int cr = rng.rangeInt(2, 4);
                        for (int dz = -cr; dz <= cr; ++dz)
                            for (int dx = -cr; dx <= cr; ++dx)
                                if (dx * dx + dz * dz <= cr * cr) {
                                    put(x + dx, y + hgt + 1, z + dz, d.material2 != AIR ? d.material2 : d.material);
                                    if (dx * dx + dz * dz <= (cr - 1) * (cr - 1))
                                        put(x + dx, y + hgt + 2, z + dz, d.material2 != AIR ? d.material2 : d.material);
                                }
                        break;
                    }
                    case CaveDecoration::Type::Vine: {
                        if (dir > 0) break;
                        const int len = rng.rangeInt(4, 18);
                        for (int k = 1; k <= len; ++k) put(x, y - k, z, d.material);
                        break;
                    }
                    }
                    break;
                }
            }
}

} // namespace vox
