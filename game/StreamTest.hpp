#pragma once
#include "Game.hpp"

namespace game {

// `voxelgame --stream-test seconds [--pos x,y,z] [--move vx,vy,vz]`: walks a camera through the world in real time
// without a GPU (GPU memory is only accounted, with the configured budget) and reports per clipmap level how often
// it commits, how far its committed box lags behind the camera and whether the visible LOD region left it.
int runStreamTest(const LaunchOptions& options);

} // namespace game
