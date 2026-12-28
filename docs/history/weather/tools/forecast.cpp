// Signs of the weather to come (D-W53) hour by hour, and what a look ahead costs. Build with docs/history/worldgen/tools/build.sh.
//   forecast <start day> <days> [mean °C] [amplitude °C] [mm] [latitude]
#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/WeatherSim.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>

using namespace vox;

int main(int argc, char** argv) {
    auto arg = [&](int i, double d) { return argc > i ? std::atof(argv[i]) : d; };
    const auto j = nlohmann::json::parse(paths::readText(paths::asset("weather.json")), nullptr, true, true);
    WeatherController weather;
    weather.load(j);
    WeatherSim sim;
    sim.load(j.at("simulation"), weather.presets());
    WeatherSim::LocalClimate c;
    c.meanTemp = static_cast<float>(arg(3, 8.3)), c.seasonAmp = static_cast<float>(arg(4, 16.6)), c.precipitation = static_cast<float>(arg(5, 953.0)), c.latitude = arg(6, 50.0);
    sim.setClimate(c);
    const double t0 = arg(1, 13.0) * 24.0, t1 = t0 + arg(2, 3.0) * 24.0;
    double ms = 0.0;
    int n = 0;
    sim.advance(t0, 10.0f);
    for (double t = t0; t < t1; t += 0.25) {
        const auto a = std::chrono::steady_clock::now();
        sim.advance(t, 10.0f);
        ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        if (n++ % 2) continue;
        const AtmosphereState& s = sim.state();
        const WeatherOutlook o = sim.outlook();
        std::printf("Tag %2d %5.2f h  %6.1f hPa %+5.1f  Wind %4.1f Boeen %.2f  Dunst %.5f  Zirren %.2f Wolken %.2f  Regen %.2f Gewitter %.2f  Blumen zu %.2f | Regen in %5.1f, Gewitter in %5.1f (vor %4.1f), Flut in %5.1f  %s\n",
                    static_cast<int>(t / 24.0), t - 24.0 * static_cast<int>(t / 24.0), s.pressure, s.pressureTrend, s.windSpeed, s.windGust, s.hazeDensity, s.cloudCirrus, s.cloudCover, s.rain, s.storm,
                    s.flowersShut, o.rainIn, o.stormIn, o.stormGone, o.floodIn, sim.info().regime.c_str());
    }
    std::printf("Rechenzeit je Viertelstunde Spielzeit mit Vorhersage: %.3f ms\n", ms / n);
}
