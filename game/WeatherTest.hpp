#pragma once
#include "Game.hpp"

namespace game {

// --weather-test <days>: runs the weather simulation (D-W9) over game days without GPU and logs one line per day
// (regimes, temperature range at the valley floor, hours of rain and snow, ground wetness and snow, snow line).
int runWeatherTest(const LaunchOptions& options);

// --orography file.bmp [--pos x,y,z] [--weather preset]: terrain effects on the weather (D-W23) without GPU. 64 x 64 km
// around the position: ground, lift of the air (red windward, blue lee) and cloud cover under the preset's wind.
int runOrographyMap(const LaunchOptions& options);

} // namespace game
