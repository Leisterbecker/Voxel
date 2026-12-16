// `voxelgame --map file.bmp [--pos x,y,z] [--map-radius m]`: renders a top-down overview of the generated
// world (biomes, relief, water, villages and POIs) without starting the renderer. Used to inspect and tune
// world generation quickly.
#include "MapTool.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

#include <algorithm>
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

vec3 biomeColor(const std::string& name) {
    static const std::unordered_map<std::string, vec3> colors = {
        {"meadow", {0.47f, 0.70f, 0.33f}},   {"forest", {0.20f, 0.45f, 0.18f}}, {"birch_forest", {0.45f, 0.62f, 0.25f}},
        {"taiga", {0.22f, 0.38f, 0.30f}},    {"badlands", {0.78f, 0.45f, 0.25f}}, {"mountains", {0.50f, 0.50f, 0.45f}},
        {"snow", {0.94f, 0.95f, 0.97f}},     {"beach", {0.86f, 0.80f, 0.58f}},
        {"wetland", {0.42f, 0.42f, 0.22f}},  {"shore", {0.55f, 0.75f, 0.45f}},
    };
    auto it = colors.find(name);
    if (it != colors.end()) return it->second;
    const u64 h = std::hash<std::string>{}(name);
    return {hashToFloat(h), hashToFloat(h * 31), hashToFloat(h * 77)};
}

} // namespace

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
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), materials, structures, voxelSize, levels);

    const int size = 768;
    const double radiusM = options.mapRadius;
    const dvec2 centerM = options.position ? dvec2(options.position->x, options.position->z) : dvec2(0.0);
    const double metersPerPixel = 2.0 * radiusM / size;
    const double sea = gen.seaLevelVoxels();

    // Sample heights on a (size+1)^2 grid in parallel row bands.
    std::vector<float> height((size + 1) * (size + 1));
    std::vector<int> biome((size + 1) * (size + 1));
    std::vector<u8> village((size + 1) * (size + 1));
    std::vector<u8> ground((size + 1) * (size + 1));
    std::vector<float> water((size + 1) * (size + 1));
    const int bands = 16;
    std::vector<std::future<void>> tasks;
    for (int band = 0; band < bands; ++band)
        tasks.push_back(std::async(std::launch::async, [&, band] {
            for (int y = band; y <= size; y += bands)
                for (int x = 0; x <= size; ++x) {
                    const double wx = (centerM.x - radiusM + x * metersPerPixel) / voxelSize;
                    const double wz = (centerM.y - radiusM + y * metersPerPixel) / voxelSize;
                    const auto s = gen.surfaceAt(wx, wz);
                    const int i = y * (size + 1) + x;
                    height[i] = s.height;
                    biome[i] = s.biome;
                    village[i] = s.inVillage;
                    ground[i] = s.ground;
                    water[i] = s.water;
                }
        }));
    for (auto& t : tasks) t.get();

    SDL_Surface* img = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGB24);
    auto* pixels = static_cast<u8*>(img->pixels);
    const vec3 light = glm::normalize(vec3(-1.0f, 1.6f, -1.0f));
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const int i = y * (size + 1) + x;
            const float h = height[i];
            const float dx = (height[i + 1] - h) * voxelSize, dz = (height[i + size + 1] - h) * voxelSize;
            const vec3 n = glm::normalize(vec3(-dx, static_cast<float>(metersPerPixel), -dz));
            vec3 c = biomeColor(gen.biomeName(biome[i]));
            if (village[i]) c = glm::mix(c, vec3(0.75f, 0.6f, 0.4f), 0.5f);
            // Ground features: footpaths, old paths (cobbles), mud and wallows.
            if (ground[i] & 128) c = vec3(0.22f, 0.16f, 0.10f);
            else if (ground[i] & 64) c = glm::mix(c, vec3(0.30f, 0.22f, 0.14f), 0.7f);
            else if (ground[i] & 32) c = vec3(0.55f, 0.53f, 0.50f);
            else if (ground[i] & 16) c = glm::mix(c, vec3(0.62f, 0.52f, 0.38f), 0.6f);
            else if (ground[i] & 4) c = glm::mix(c, vec3(0.55f, 0.42f, 0.28f), 0.7f);
            c *= 0.45f + 0.75f * std::max(0.0f, glm::dot(n, light));
            if (h < water[i]) {
                const float depth = static_cast<float>((water[i] - h) * voxelSize);
                c = glm::mix(vec3(0.25f, 0.55f, 0.75f), vec3(0.05f, 0.18f, 0.40f), std::min(1.0f, depth / 12.0f));
            }
            // Contour lines every 20 m.
            const float hm = h * voxelSize;
            if (std::fmod(std::abs(hm), 20.0f) < static_cast<float>(metersPerPixel) * 0.35f && h >= sea) c *= 0.8f;
            u8* p = pixels + y * img->pitch + x * 3;
            for (int k = 0; k < 3; ++k) p[k] = static_cast<u8>(std::clamp(c[k], 0.0f, 1.0f) * 255.0f);
        }

    auto mark = [&](double wxM, double wzM, int r, u8 cr, u8 cg, u8 cb) {
        const int px = static_cast<int>((wxM - (centerM.x - radiusM)) / metersPerPixel);
        const int py = static_cast<int>((wzM - (centerM.y - radiusM)) / metersPerPixel);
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

    const std::string file = options.map.string();
    const bool ok = SDL_SaveBMP(img, file.c_str());
    SDL_DestroySurface(img);
    if (!ok) {
        log::error("Could not write {}: {}", file, SDL_GetError());
        return 1;
    }
    log::info("Map written: {} ({:.0f} m across, {:.1f} m/px)", file, 2 * radiusM, metersPerPixel);
    return 0;
}

} // namespace game
