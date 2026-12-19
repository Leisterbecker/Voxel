#pragma once
#include "Game.hpp"

namespace game {

// `voxelgame --planet-map file.bmp [--planet-layer height|plates|crust|temperature|precipitation|climate] [--map-size px]`: renders the whole planet map
// (D-G17) without the GPU, logs its statistics and the start region.
int writePlanetMap(const LaunchOptions& options);

} // namespace game
