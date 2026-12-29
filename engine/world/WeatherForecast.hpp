#pragma once
// What the weather is about to do (D-W53). The regime timeline is a pure function of the time, so the forecast is exact;
// the game shows it through signs in nature (falling pressure, clear air, the lull before a storm, sheet lightning on the
// horizon, closing flowers) and roughly on the weather glass one can build. Creatures, sounds and factions may read it too.
#include "core/Types.hpp"

#include <string>
#include <vector>

namespace vox {

// Times in hours from `at`; < 0 = not within the horizon, 0 = now.
struct WeatherOutlook {
    static constexpr double HORIZON = 24.0;
    double at = -1e9;         // game time (hours) it was made
    float altitude = 0.0f;    // m of the ground above the climate's datum
    float rainIn = -1.0f, rainFor = 0.0f; // next rain worth mentioning, how long it lasts
    float snowIn = -1.0f;
    float stormIn = -1.0f;    // thunderstorm
    float galeIn = -1.0f, galeSpeed = 0.0f; // wind of at least GALE m/s, the strongest one
    float frostIn = -1.0f, coldest = 0.0f;  // °C at the ground
    float fogIn = -1.0f;
    float floodIn = -1.0f, flood = 0.0f;    // rivers out of their banks, how high (m)
    float surgeIn = -1.0f, surge = 0.0f;    // storm surge at the coast, how high the sea rises (m, D-W55)
    float hurricaneIn = -1.0f, eyeIn = -1.0f; // the gale of a hurricane, its eye (D-W54)
    std::string hurricane;
    float snowfall = 0.0f;    // m of new snow
    float stormGone = -1.0f;  // hours since the last thunderstorm (within a few hours)
    float pressure = 1013.0f, trend = 0.0f; // hPa at sea level, change in three hours

    static constexpr float GALE = 12.0f;
    // As `hours` later: the times count down until the next forecast is made.
    WeatherOutlook later(double time) const;
    // Hours until the next rain, snow or thunderstorm (< 0: none).
    float wetIn() const;
};

// "Luftdruck 1004 hPa, fällt schnell" and up to four short lines about the coming day. `hour`: time of day now.
std::string pressureText(const WeatherOutlook& o);
std::vector<std::string> outlookText(const WeatherOutlook& o, float hour);

} // namespace vox
