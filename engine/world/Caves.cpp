// Caves and underground biomes: the cave layer below the surface (noise caverns and tunnels), the underground biomes
// that paint it, and their decorations. Part of WorldGenerator, data in assets/caves.json. Entrances from the surface
// live in CaveEntrances.cpp (D-G1).
//
// Cave space = cheese caverns (fbm above a threshold) or tunnels (two simplex fields both near zero), closed within
// `minDepth` of the surface and faded in over 8 m below it. Chunks sample the noise on a half-resolution lattice and
// interpolate; point queries (sampleCaves, maps) sample it exactly.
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
        if (b.contains("rock")) {
            const auto& r = b["rock"];
            for (const auto& l : r.value("layers", nlohmann::json::array())) u.rock.layers.push_back(mats_.id(l.get<std::string>()));
            u.rock.thickness = r.value("thickness", 1.0f) * toVox;
            for (const auto& e : r.value("patches", nlohmann::json::array())) {
                CaveRock::Patch q;
                q.material = mats_.id(e.at("material").get<std::string>());
                q.vein = e.value("vein", false);
                const float share = e.at("share").get<float>();
                q.threshold = q.vein ? share : 1.0f - 1.7f * share; // value noise rarely reaches +-1
                q.scale = 1.0f / (e.value("scale", 3.0f) * toVox);
                q.faces = 0;
                const std::string on = e.value("on", std::string("floor wall ceiling"));
                if (on.find("floor") != std::string::npos) q.faces |= 1;
                if (on.find("wall") != std::string::npos) q.faces |= 2;
                if (on.find("ceiling") != std::string::npos) q.faces |= 4;
                u.rock.patches.push_back(q);
            }
        }
        if (b.contains("features")) loadCaveFeatures(b["features"], u);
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

// Material of a visible rock voxel: the layer it lies in, then patches and veins of the biome.
MaterialId WorldGenerator::rockFace(const UndergroundBiome& u, MaterialId base, int face, i64vec3 p) const {
    const vec3 q(dvec3(p.x & 0xFFFFF, p.y & 0xFFFFF, p.z & 0xFFFFF)); // noise needs small coordinates
    if (!u.rock.layers.empty() && face != 1) {
        const float warp = 14.0f * valueNoise3(q * 0.012f, 0x7A11);
        const i64 band = static_cast<i64>(std::floor((static_cast<float>(p.y) + warp) / u.rock.thickness));
        base = u.rock.layers[hash2(band, 0, 0x57A7B) % u.rock.layers.size()];
    }
    for (size_t i = 0; i < u.rock.patches.size(); ++i) {
        const CaveRock::Patch& e = u.rock.patches[i];
        if (!(e.faces & face)) continue;
        const float v = 0.7f * valueNoise3(q * e.scale, 0x9A7C + i) + 0.3f * valueNoise3(q * (e.scale * 4.3f), 0x9A8C + i);
        if (!e.vein) {
            if (v > e.threshold) base = e.material;
        } else if (std::abs(v) < 2.0f * e.threshold) { // veins swell, thin out and break off
            const float width = 2.2f * valueNoise3(q * (e.scale * 1.3f), 0x9A9C + i) - 0.35f;
            if (std::abs(v) < e.threshold * std::min(width, 2.0f)) base = e.material;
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
                    float cheese = -1e9f, aLo = 1e9f, aHi = -1e9f, bLo = 1e9f, bHi = -1e9f;
                    for (int k = 0; k < 4; ++k) {
                        const int n = plane + (i + (k & 1)) * stride[a] + (j + (k >> 1)) * stride[b];
                        cheese = std::max(cheese, c.large ? std::max(c.cheese[n], c.cheeseLarge[n]) * 1.42f : c.cheese[n]);
                        aLo = std::min(aLo, c.tunA[n]), aHi = std::max(aHi, c.tunA[n]);
                        bLo = std::min(bLo, c.tunB[n]), bHi = std::max(bHi, c.tunB[n]);
                    }
                    if (cheese < loose && (aLo > wide || aHi < -wide || bLo > wide || bHi < -wide)) continue;
                    for (int k = 0; k < 4; ++k) {
                        ivec3 v;
                        v[axis] = side ? N - 1 : 0, v[a] = 2 * i + (k & 1), v[b] = 2 * j + (k >> 1);
                        const int vi = voxelIndex(v.x, v.y, v.z);
                        if (ug[vi] == 0xFF) continue;
                        ivec3 o = v; // the neighbour, half a lattice cell outside: extrapolated
                        o[axis] += side ? 1 : -1;
                        const vec3 f = (vec3(o) + 0.5f) / 2.0f, g = (vec3(o) + 0.5f) / 8.0f;
                        auto noise = [&](const std::array<float, CN * CN * CN>& n) { return caves_detail::lerp3(n.data(), CN, f.x, f.y, f.z); };
                        const float depth = col.height[v.x + v.z * N] - (static_cast<float>(origin.y) + (static_cast<float>(o.y) + 0.5f) * c.step);
                        const CaveShape s = caveShape(depth * voxelSize_ + caves_detail::lerp3(c.ugC.data(), UN, g.x, g.y, g.z) * layerWarp_);
                        if (caveCarved(noise(c.cheese), c.large ? noise(c.cheeseLarge) : 0.0f, noise(c.tunA), noise(c.tunB), depth, s, underground_[ug[vi]]))
                            out.push_back({vi, static_cast<u8>(1 << (axis * 2 + side))});
                    }
                }
        }
}

bool WorldGenerator::paintCaves(MaterialId* ws, u8* ug, int level, i64vec3 origin, const CaveNoise& c, const Column& col) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    bool air = false;
    auto isAir = [&](int x, int y, int z) { return ws[voxelIndex(x, y, z)] == AIR; };
    auto paint = [&](int x, int y, int z, bool above, bool below) {
        MaterialId& m = ws[voxelIndex(x, y, z)];
        const UndergroundBiome& u = underground_[ug[voxelIndex(x, y, z)]];
        const MaterialId own = above ? u.floor : below ? u.ceiling : u.wall;
        m = rockFace(u, own != AIR ? own : m, above ? 1 : below ? 4 : 2, origin + i64vec3(x, y, z) * static_cast<i64>(step));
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
