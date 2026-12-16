#include "Game.hpp"
#include "CatalogTool.hpp"
#include "CompareTool.hpp"
#include "MapTool.hpp"
#include "StreamTest.hpp"

#include "core/Log.hpp"

#include <SDL3/SDL_main.h>

#include <exception>

int main(int argc, char** argv) {
    try {
        const game::LaunchOptions options = game::LaunchOptions::parse(argc, argv);
        if (!options.map.empty()) return game::writeWorldMap(options);
        if (!options.catalog.empty()) return game::writeStructureCatalog(options);
        if (options.streamTest > 0.0) return game::runStreamTest(options);
        if (!options.compare.empty()) return game::compareRuns(options);
        game::Game g(options);
        return g.run();
    } catch (const std::exception& e) {
        vox::log::error("Fatal: {}", e.what());
        return 1;
    }
}
