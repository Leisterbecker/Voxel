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

    auto matOrAir = [&](const nlohmann::json& j, const char* key) {
        return j.contains(key) && !j[key].is_null() ? mats_.id(j[key].get<std::string>()) : AIR;
    };
    for (const auto& b : caves.at("underground")) {
        UndergroundBiome u;
        u.name = b.at("name").get<std::string>();
        u.label = b.value("label", u.name);
        u.center = readRange(b, "center", {0, 0});
        u.minDepth = b.value("minDepth", 0.0f);
        u.maxDepth = b.value("maxDepth", 1e9f);
        u.caveBias = b.value("caveBias", 0.0f);
        u.seepage = b.value("seepage", u.seepage);
        u.wall = matOrAir(b, "wall");
        u.floor = matOrAir(b, "floor");
        u.ceiling = matOrAir(b, "ceiling");
        u.liquid = matOrAir(b, "liquid");
        u.liquidBelow = b.value("liquidBelow", -1e9f);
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
        underground_.push_back(std::move(u));
    }
    if (underground_.empty()) throw std::runtime_error("caves.json needs at least one underground biome");
}

// ------------------------------------------------------------------------------------------
// Cave space and underground biomes
// ------------------------------------------------------------------------------------------

int WorldGenerator::undergroundBiomeAt(dvec3 p) const {
    const ClimateInfo c = climateAt(p.x, p.z);
    const float depth = c.height - static_cast<float>(p.y);
    if (depth <= caveMinDepth_) return -1;
    const float ua = nUgA_.point3D(p.x, p.y, p.z), ub = nUgB_.point3D(p.x, p.y, p.z);
    return undergroundBiome(ua, ub, depth * voxelSize_, c.surfaceBiome); // same biome as chunk generation
}

void WorldGenerator::sampleCaves(int count, const double* x, const double* y, const double* z, const float* surfaceHeight,
                                 const u8* surfaceBiome, CaveSample* out, const float* waterLevel) const {
    thread_local std::vector<float> ch, ta, tb, ua, ub;
    for (auto* v : {&ch, &ta, &tb, &ua, &ub}) v->resize(count);
    nCheese_.positions3D(ch.data(), count, x, y, z);
    nTunnelA_.positions3D(ta.data(), count, x, y, z);
    nTunnelB_.positions3D(tb.data(), count, x, y, z);
    nUgA_.positions3D(ua.data(), count, x, y, z);
    nUgB_.positions3D(ub.data(), count, x, y, z);
    for (int i = 0; i < count; ++i) {
        CaveSample& s = out[i];
        const float wy = static_cast<float>(y[i]);
        const float depth = surfaceHeight[i] - wy;
        if (depth <= 0.0f) {
            s.state = wy < (waterLevel ? waterLevel[i] : seaLevel_) ? CaveSample::OPEN_WATER : CaveSample::OPEN_AIR;
            s.underground = 0;
            continue;
        }
        const int ubi = undergroundBiome(ua[i], ub[i], depth * voxelSize_, surfaceBiome[i]);
        const UndergroundBiome& u = underground_[ubi];
        s.underground = static_cast<u8>(ubi);
        s.state = CaveSample::ROCK;
        if (caveCarved(ch[i], ta[i], tb[i], depth, u))
            s.state = u.liquid != AIR && wy * voxelSize_ < u.liquidBelow ? CaveSample::LIQUID : CaveSample::AIR;
    }
}

// ------------------------------------------------------------------------------------------
// Chunk generation
// ------------------------------------------------------------------------------------------

void WorldGenerator::sampleCaveNoise(CaveNoise& c, i64vec3 origin, int step) const {
    constexpr int CN = CaveNoise::CN, UN = CaveNoise::UN;
    nCheese_.grid3D(c.cheese.data(), origin.x, origin.y, origin.z, CN, 2 * step);
    nTunnelA_.grid3D(c.tunA.data(), origin.x, origin.y, origin.z, CN, 2 * step);
    nTunnelB_.grid3D(c.tunB.data(), origin.x, origin.y, origin.z, CN, 2 * step);
    nUgA_.grid3D(c.ugA.data(), origin.x, origin.y, origin.z, UN, 8 * step);
    nUgB_.grid3D(c.ugB.data(), origin.x, origin.y, origin.z, UN, 8 * step);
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
