#pragma once
#include "Game.hpp"

namespace game {

// Renders a top-down overview of the generated world to options.map and returns the exit code.
int writeWorldMap(const LaunchOptions& options);

} // namespace game
