#include "world/Monsoon.hpp"

#include "world/Planet.hpp"

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

float monsoonAt(const PlanetMap& planet, double x, double z) {
    const PlanetMap::ClimateSample here = planet.climateAt(x, z);
    const double lat = std::abs(here.latitude);
    const float belt = smooth(4.0f, 10.0f, static_cast<float>(lat)) * (1.0f - smooth(26.0f, 34.0f, static_cast<float>(lat)));
    const float rain = smooth(250.0f, 700.0f, here.precip); // deserts stay dry in every season
    if (belt * rain <= 0.0f) return 0.0f;
    // Map direction towards the pole and the length of a degree of latitude there (the belt is far from both poles).
    const double probe = planet.cellMeters();
    const double perMeter = (std::abs(planet.latitude(z + probe)) - lat) / probe;
    if (std::abs(perMeter) < 1e-9) return 0.0f;
    const double degree = 1.0 / perMeter; // meters, signed: positive z towards the pole if > 0
    constexpr int ROWS = 8, COLUMNS = 5;
    constexpr double REACH = 14.0; // degrees of latitude that take part in the circulation
    float sea = 0.0f, land = 0.0f, total = 0.0f;
    for (int r = 1; r <= ROWS; ++r) {
        const double d = REACH * r / ROWS * degree;
        const float w = 1.0f - 0.6f * static_cast<float>(r) / ROWS; // near sea and land count more
        for (int c = 0; c < COLUMNS; ++c) {
            const double side = (c - COLUMNS / 2) * 3.0 * degree;
            sea += planet.elevationAt(x + side, z - d) <= 0.0f ? w : 0.0f;
            land += planet.elevationAt(x + side, z + d) > 0.0f ? w : 0.0f;
            total += w;
        }
    }
    return belt * rain * smooth(0.1f, 0.45f, sea / total) * smooth(0.35f, 0.75f, land / total);
}

} // namespace vox
