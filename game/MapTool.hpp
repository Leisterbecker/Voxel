#pragma once
#include "Game.hpp"

namespace game {

// Renders a top-down overview of the generated world to options.map and returns the exit code.
int writeWorldMap(const LaunchOptions& options);
// `--find <target> [--pos x,y,z] [--find-radius m]`: nearest biome, micro-biome or POI without GPU (D-T7); without a
// match lists all targets.
int findPlace(const LaunchOptions& options);

} // namespace game
