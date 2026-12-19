#include "PlanetTool.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Planet.hpp"

#include <SDL3/SDL.h>
#include <nlohmann/json.hpp>

namespace game {

using namespace vox;

int writePlanetMap(const LaunchOptions& options) {
    const auto wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    const PlanetMap planet(wg.value("planet", nlohmann::json::object()), wg.value("seed", 1337));
    int h = 0;
    const std::vector<u32> img = planet.render(options.planetLayer, options.mapSize, &h);
    SDL_Surface* s = SDL_CreateSurface(options.mapSize, h, SDL_PIXELFORMAT_RGB24);
    auto* px = static_cast<u8*>(s->pixels);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < options.mapSize; ++x) {
            const u32 c = img[static_cast<size_t>(y) * options.mapSize + x];
            u8* p = px + y * s->pitch + x * 3;
            p[0] = c & 0xFF, p[1] = (c >> 8) & 0xFF, p[2] = (c >> 16) & 0xFF;
        }
    const bool ok = SDL_SaveBMP(s, options.planetMap.c_str());
    SDL_DestroySurface(s);
    if (!ok) {
        log::error("Could not write {}", options.planetMap);
        return 1;
    }
    log::info("Planet map ({}) written: {} ({}x{} px, {:.1f} km per px)", options.planetLayer, options.planetMap, options.mapSize, h,
              planet.sizeMeters() / 1000.0 / options.mapSize);
    return 0;
}

} // namespace game
