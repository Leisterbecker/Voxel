#include "Game.hpp"
#include "JsonTextEdit.hpp"
#include "AudioTest.hpp"
#include "CatalogTool.hpp"
#include "CompareTool.hpp"
#include "MapTool.hpp"
#include "PlanetTool.hpp"
#include "StreamTest.hpp"
#include "WeatherTest.hpp"
#include "creatures/CreatureCatalog.hpp"
#include "creatures/CreatureTest.hpp"
#include "player/PlayerCatalog.hpp"

#include "audio/Synth.hpp"
#include "core/Log.hpp"

#include <SDL3/SDL_main.h>

#include <exception>

int main(int argc, char** argv) {
    try {
        const game::LaunchOptions options = game::LaunchOptions::parse(argc, argv);
        if (!options.map.empty()) return game::writeWorldMap(options);
        if (!options.find.empty()) return game::findPlace(options);
        if (!options.orographyMap.empty()) return game::runOrographyMap(options);
        if (!options.planetMap.empty()) return game::writePlanetMap(options);
        if (!options.catalog.empty()) return game::writeStructureCatalog(options);
        if (!options.creatureCatalog.empty())
            return game::creatures::writeCreatureCatalog(options.creatureCatalog, options.catalogFilter, 1);
        if (!options.playerCatalog.empty()) return game::player::writePlayerCatalog(options.playerCatalog);
        if (options.creatureTest > 0.0) return game::creatures::runCreatureTest(options);
        if (options.streamTest > 0.0) return game::runStreamTest(options);
        if (!options.compare.empty()) return game::compareRuns(options);
        if (options.audioTest > 0.0) return game::runAudioTest(options);
        if (options.hrtfTest) return game::runHrtfTest(options);
        if (options.jsonEditTest)
            return game::runJsonEditTest({"settings.json", "materials.json", "structures.json", "worldgen.json", "biomes.json",
                                          "caves.json", "underwater.json"}) == 0 ? 0 : 1;
        if (options.weatherTest > 0.0) return game::runWeatherTest(options);
        if (!options.synthSounds.empty()) {
            const int n = vox::audio::synth::writeAll(options.synthSounds);
            vox::log::info("Wrote {} placeholder sounds to {}", n, options.synthSounds.string());
            return 0;
        }
        game::Game g(options);
        return g.run();
    } catch (const std::exception& e) {
        vox::log::error("Fatal: {}", e.what());
        return 1;
    }
}
