#pragma once
#include "Game.hpp"

namespace game {

// --weather-test <days>: runs the weather simulation (D-W9) over game days without GPU and logs one line per day
// (regimes, temperature range at the valley floor, hours of rain and snow, ground wetness and snow, snow line).
int runWeatherTest(const LaunchOptions& options);

} // namespace game
