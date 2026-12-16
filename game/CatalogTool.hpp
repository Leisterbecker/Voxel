#pragma once
#include "Game.hpp"

namespace game {

// `voxelgame --catalog dir [--catalog-filter id,id]`: renders every baked structure (all variants side by side,
// common scale, 1.8 m figure for reference) to dir/<id>.bmp on the CPU, without the GPU renderer.
int writeStructureCatalog(const LaunchOptions& options);

} // namespace game
