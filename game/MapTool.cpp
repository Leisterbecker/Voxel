// `voxelgame --map file.bmp [--pos x,y,z] [--map-radius m] [--map-layer id] [--map-depth m | --map-y m]`:
// renders a top-down overview of the generated world (same tile renderer as the in-game map) without
// starting the renderer. Used to inspect and tune world generation quickly.
#include "MapTool.hpp"
#include "WorldSearch.hpp"

#include "core/Hash.hpp"
#include "core/JobSystem.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include "world/WorldMap.hpp"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <mutex>
#include <unordered_map>

namespace game {

using namespace vox;

namespace {

nlohmann::json loadAsset(const std::string& name) {
    return nlohmann::json::parse(paths::readText(paths::asset(name)), nullptr, true, true);
}

} // namespace

int findPlace(const LaunchOptions& options) {
    nlohmann::json settings = loadAsset("settings.json");
    if (!options.settingsOverride.empty())
        settings.merge_patch(nlohmann::json::parse(paths::readText(options.settingsOverride), nullptr, true, true));
    const float voxelSize = settings.value("voxelSize", 0.1f);
    const int levels = settings.at("world").value("levels", 6);
    MaterialRegistry materials;
    materials.loadFromJson(loadAsset("materials.json"));
    StructureLibrary structures;
    structures.load(loadAsset("structures.json"), materials, levels, voxelSize);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), materials, structures,
                       voxelSize, levels);

    const auto targets = searchTargets(gen);
    const SearchTarget* t = findSearchTarget(targets, options.find);
    if (!t) {
        log::error("--find: unbekanntes Ziel '{}'. Ziele:", options.find);
        for (const SearchTarget& s : targets)
            log::info("  {:22} {}{}", s.name, s.label, s.parent.empty() ? "" : " (in " + s.parent + ")");
        return 1;
    }
    const dvec3 fromM = options.position.value_or(dvec3(0.0));
    JobSystem jobs;
    WorldSearch search(jobs);
    const auto t0 = std::chrono::steady_clock::now();
    const WorldSearch::Result r = search.run(gen, *t, fromM / static_cast<double>(voxelSize), options.findRadius);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (!r.found) {
        log::info("--find {}: kein Vorkommen im Umkreis von {:.1f} km ({:.0f} ms)", t->label, options.findRadius / 1000.0, ms);
        return 2;
    }
    const dvec3 m = r.position * static_cast<double>(voxelSize);
    const auto probe = gen.probe(r.position);
    log::info("--find {}: {} in {:.0f} m, --pos {:.1f},{:.1f},{:.1f} (Biom dort: {}, {:.0f} ms, durchsucht {:.1f} km)",
              t->label, r.name, r.distanceM, m.x, m.y, m.z, probe.surfaceBiome, ms, search.searchedRadiusM() / 1000.0);
    return 0;
}

int writeWorldMap(const LaunchOptions& options) {
    nlohmann::json settings = loadAsset("settings.json");
    if (!options.settingsOverride.empty())
        settings.merge_patch(nlohmann::json::parse(paths::readText(options.settingsOverride), nullptr, true, true));
    const float voxelSize = settings.value("voxelSize", 0.1f);
    const int levels = settings.at("world").value("levels", 6);

    MaterialRegistry materials;
    materials.loadFromJson(loadAsset("materials.json"));
    StructureLibrary structures;
    structures.load(loadAsset("structures.json"), materials, levels, voxelSize);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), materials, structures, voxelSize, levels);

    // Pixel step in whole voxels (the tile renderer samples the noise on an integer grid).
    const int size = options.mapSize;
    const int step = std::max(1, static_cast<int>(std::lround(2.0 * options.mapRadius / voxelSize / size)));
    const double metersPerPixel = static_cast<double>(step) * voxelSize;
    const double radiusM = metersPerPixel * size * 0.5;
    const dvec2 centerM = options.position ? dvec2(options.position->x, options.position->z) : dvec2(0.0);
    const i64 x0 = static_cast<i64>(std::floor((centerM.x - radiusM) / voxelSize / step)) * step;
    const i64 z0 = static_cast<i64>(std::floor((centerM.y - radiusM) / voxelSize / step)) * step;

    MapLayerParams params = options.mapParams;
    if (mapLayerUsesDepth(params.layer))
        log::info("Map layer {} at {}", mapLayerId(params.layer),
                  params.absolute ? std::format("y = {:.1f} m", params.y) : std::format("{:.1f} m below the surface", params.depth));

    // Render in 128-pixel tiles, in parallel.
    constexpr int TILE = 128;
    const int tiles = (size + TILE - 1) / TILE;
    std::vector<u32> image(static_cast<size_t>(size) * size);
    std::vector<std::future<void>> tasks;
    for (int ty = 0; ty < tiles; ++ty)
        tasks.push_back(std::async(std::launch::async, [&, ty] {
            std::vector<u32> tile(TILE * TILE);
            for (int tx = 0; tx < tiles; ++tx) {
                renderMapTile(gen, params, x0 + i64(tx) * TILE * step, z0 + i64(ty) * TILE * step, TILE, step, tile.data());
                for (int j = 0; j < TILE && ty * TILE + j < size; ++j)
                    for (int i = 0; i < TILE && tx * TILE + i < size; ++i)
                        image[(ty * TILE + j) * size + tx * TILE + i] = tile[j * TILE + i];
            }
        }));
    for (auto& t : tasks) t.get();

    SDL_Surface* img = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGB24);
    auto* pixels = static_cast<u8*>(img->pixels);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const u32 c = image[y * size + x];
            u8* p = pixels + y * img->pitch + x * 3;
            p[0] = c & 0xFF, p[1] = (c >> 8) & 0xFF, p[2] = (c >> 16) & 0xFF;
        }
    const dvec2 originM(static_cast<double>(x0) * voxelSize, static_cast<double>(z0) * voxelSize);

    auto mark = [&](double wxM, double wzM, int r, u8 cr, u8 cg, u8 cb) {
        const int px = static_cast<int>(std::floor((wxM - originM.x) / metersPerPixel));
        const int py = static_cast<int>(std::floor((wzM - originM.y) / metersPerPixel));
        for (int yy = -r; yy <= r; ++yy)
            for (int xx = -r; xx <= r; ++xx) {
                const int qx = px + xx, qy = py + yy;
                if (qx < 0 || qy < 0 || qx >= size || qy >= size) continue;
                if (std::abs(xx) != r && std::abs(yy) != r && r > 1) continue; // hollow square
                u8* p = pixels + qy * img->pitch + qx * 3;
                p[0] = cr, p[1] = cg, p[2] = cb;
            }
    };
    const dvec3 centerVox(centerM.x / voxelSize, 0.0, centerM.y / voxelSize);
    for (const auto& poi : gen.pointsOfInterest(centerVox, radiusM / voxelSize)) {
        const double px = poi.position.x * voxelSize, pz = poi.position.z * voxelSize;
        log::info("{:14} {:24} x={:8.1f} y={:6.1f} z={:8.1f}", poi.kind, poi.name, px, poi.position.y * voxelSize, pz);
        if (poi.kind == "village") mark(px, pz, 5, 255, 40, 40);
        else mark(px, pz, 3, 255, 230, 0);
    }
    if (options.position) {
        const auto s = gen.surfaceAt(centerM.x / voxelSize, centerM.y / voxelSize);
        log::info("At x={:.1f} z={:.1f}: ground {:.2f} m, water {:.2f} m, river {:.2f}, biome {}", centerM.x, centerM.y,
                  s.height * voxelSize, s.water * voxelSize, s.river, gen.biomeName(s.biome));
        const auto pr = gen.probe(dvec3(options.position->x, options.position->y, options.position->z) / static_cast<double>(voxelSize));
        log::info("Probe y={:.1f}: biome {} (climate {}), T {:.2f} H {:.2f}, water {} {:.2f} m, ground '{}', depth {:.1f} m, "
                  "underground '{}', cave '{}'{}",
                  options.position->y, pr.surfaceBiome, pr.climateBiome, pr.temperature, pr.humidity, pr.waterKind, pr.waterY,
                  pr.ground, pr.depth, pr.undergroundBiome, pr.caveEntrance, pr.inVillage ? ", village" : "");
        log::info("Site: moisture {:.2f}, soil {} (sand {:.2f} rock {:.2f} peat {:.2f}), north {:+.2f}, position {:+.2f}, slope {:.2f}, flow {:.2f}, "
                  "water {:.0f} m away, {:.1f} m above, edge {:.2f}, scree {:.2f}",
                  pr.site.moisture, soilName(pr.site.soil), pr.site.sand, pr.site.rock, pr.site.peat, pr.site.north, pr.site.position, pr.site.slope,
                  pr.site.flow, std::min(pr.site.waterDist, 9999.0f), std::min(pr.site.aboveWater, 9999.0f), pr.site.edge, pr.site.scree);
    }
    const dvec3 spawn = gen.findSpawn();
    mark(spawn.x * voxelSize, spawn.z * voxelSize, 2, 255, 0, 255);
    log::info("Spawn: x={:.1f} y={:.1f} z={:.1f}", spawn.x * voxelSize, spawn.y * voxelSize, spawn.z * voxelSize);

    if (options.findCaves) {
        // Scan level-0 chunks below the surface around the center and report the largest air pockets
        // together with the dominant material next to the air (which identifies the underground biome).
        struct Found {
            int air = 0;
            dvec3 pos;
            std::string wall;
        };
        std::vector<Found> found;
        std::mutex m;
        const i64 ccx = static_cast<i64>(std::floor(centerVox.x / CHUNK_SIZE));
        const i64 ccz = static_cast<i64>(std::floor(centerVox.z / CHUNK_SIZE));
        std::vector<std::future<void>> jobs;
        for (int dz = -6; dz <= 6; dz += 2)
            jobs.push_back(std::async(std::launch::async, [&, dz] {
                for (int dx = -6; dx <= 6; dx += 2) {
                    const i64 cx = ccx + dx * 3, cz = ccz + dz * 3;
                    const float surface = gen.surfaceAt((cx + 0.5) * CHUNK_SIZE, (cz + 0.5) * CHUNK_SIZE).height;
                    const i64 top = static_cast<i64>(std::floor(surface / CHUNK_SIZE)) - 2;
                    for (i64 cy = top; cy > top - 40; cy -= 2) {
                        auto r = gen.generate(0, {cx, cy, cz});
                        if (!r.chunk) continue;
                        Found f;
                        std::unordered_map<MaterialId, int> walls;
                        int bestHeadroom = 0;
                        for (int z = 1; z < CHUNK_SIZE - 1; ++z)
                            for (int y = 1; y < CHUNK_SIZE - 1; ++y)
                                for (int x = 1; x < CHUNK_SIZE - 1; ++x) {
                                    if (r.chunk->get(x, y, z) != AIR) continue;
                                    ++f.air;
                                    const MaterialId below = r.chunk->get(x, y - 1, z);
                                    if (below == AIR || !materials.isSolid(below)) continue;
                                    walls[below]++;
                                    int headroom = 0;
                                    while (y + headroom < CHUNK_SIZE && r.chunk->get(x, y + headroom, z) == AIR) ++headroom;
                                    // Prefer floors with room to stand and look around, away from the chunk border.
                                    const int score = headroom * 4 - std::abs(x - 16) - std::abs(z - 16);
                                    if (headroom >= 22 && score > bestHeadroom) {
                                        bestHeadroom = score;
                                        f.pos = dvec3(cx * CHUNK_SIZE + x + 0.5, cy * CHUNK_SIZE + y, cz * CHUNK_SIZE + z + 0.5);
                                    }
                                }
                        if (bestHeadroom == 0) continue;
                        if (f.air < 3000 || walls.empty()) continue;
                        MaterialId best = AIR;
                        for (auto [mat, n] : walls)
                            if (best == AIR || n > walls[best]) best = mat;
                        f.wall = materials.get(best).name;
                        std::lock_guard lock(m);
                        found.push_back(f);
                    }
                }
            }));
        for (auto& j : jobs) j.get();
        std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.air > b.air; });
        std::unordered_map<std::string, int> perWall;
        for (const Found& f : found) {
            if (perWall[f.wall]++ >= 3) continue;
            log::info("cave  {:16} air={:5}  feet at --pos {:.1f},{:.1f},{:.1f}", f.wall, f.air, f.pos.x * voxelSize,
                      f.pos.y * voxelSize, f.pos.z * voxelSize);
        }
    }

    if (options.mapVerify) {
        // Compare the map's cave classification with real level-0 chunks along the section plane.
        // Chunks interpolate cave noise and add decorations/structures, so small differences are expected.
        MapLayerParams vp = params;
        if (!mapLayerUsesDepth(vp.layer)) vp.layer = MapLayer::Caves;
        const i64 ccx = static_cast<i64>(std::floor(centerM.x / voxelSize / CHUNK_SIZE));
        const i64 ccz = static_cast<i64>(std::floor(centerM.y / voxelSize / CHUNK_SIZE));
        int both = 0, mapOnly = 0, chunkOnly = 0, total = 0;
        struct Hash {
            size_t operator()(const i64vec3& v) const { return static_cast<size_t>(hash3(v.x, v.y, v.z, 0)); }
        };
        std::unordered_map<i64vec3, WorldGenerator::Result, Hash> generated;
        for (i64 cz = ccz - 4; cz < ccz + 4; ++cz)
            for (i64 cx = ccx - 4; cx < ccx + 4; ++cx)
                for (int z = 0; z < CHUNK_SIZE; z += 2)
                    for (int x = 0; x < CHUNK_SIZE; x += 2) {
                        const double wx = cx * CHUNK_SIZE + x + 0.5, wz = cz * CHUNK_SIZE + z + 0.5;
                        const MapProbe p = probeMap(gen, vp, wx, wz);
                        if (p.cave.state == CaveSample::OPEN_AIR || p.cave.state == CaveSample::OPEN_WATER) continue;
                        const i64 wy = static_cast<i64>(std::floor(p.sectionY));
                        const i64vec3 cc(cx, floorDiv(wy, static_cast<i64>(CHUNK_SIZE)), cz);
                        auto it = generated.find(cc);
                        if (it == generated.end()) it = generated.emplace(cc, gen.generate(0, cc)).first;
                        const auto& r = it->second;
                        const MaterialId m =
                            r.chunk ? r.chunk->get(x, static_cast<int>(wy - floorDiv(wy, static_cast<i64>(CHUNK_SIZE)) * CHUNK_SIZE), z)
                                    : r.uniform;
                        const bool chunkCave = m == AIR || materials.isLiquid(m) || materials.isPlant(m);
                        const bool mapCave = p.cave.state == CaveSample::AIR || p.cave.state == CaveSample::LIQUID;
                        ++total;
                        if (chunkCave && mapCave) ++both;
                        else if (mapCave) ++mapOnly;
                        else if (chunkCave) ++chunkOnly;
                    }
        const int caveCount = both + mapOnly + chunkOnly;
        log::info("Map verify ({} columns): cave on both {}, only map {}, only chunks {} -> agreement {:.1f}% of cave cells, "
                  "{:.2f}% of all", total, both, mapOnly, chunkOnly, caveCount ? 100.0 * both / caveCount : 100.0,
                  total ? 100.0 * (total - mapOnly - chunkOnly) / total : 100.0);
    }

    const std::string file = options.map.string();
    const bool ok = SDL_SaveBMP(img, file.c_str());
    SDL_DestroySurface(img);
    if (!ok) {
        log::error("Could not write {}: {}", file, SDL_GetError());
        return 1;
    }
    log::info("Map written: {} ({}, {:.0f} m across, {:.1f} m/px, upper left corner at {:.1f},{:.1f})", file,
              mapLayerId(params.layer), 2 * radiusM, metersPerPixel, originM.x, originM.y);
    return 0;
}

} // namespace game
