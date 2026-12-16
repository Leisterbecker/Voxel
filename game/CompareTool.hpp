#pragma once
#include "Game.hpp"

namespace game {

// `--compare a b [--out dir]`: compares two screenshots (BMP), two directories of screenshots (matched by
// file name) or two benchmark results (JSON). Writes side-by-side difference images and compare.json.
int compareRuns(const LaunchOptions& options);

} // namespace game
