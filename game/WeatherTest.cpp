#include "WeatherTest.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Atmosphere.hpp"
#include "world/WeatherSim.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <string>

namespace game {

using namespace vox;

int runWeatherTest(const LaunchOptions& options) {
    const nlohmann::json wj = nlohmann::json::parse(paths::readText(paths::asset("weather.json")), nullptr, true, true);
    WeatherController weather;
    weather.load(wj);
    WeatherSim sim;
    if (!wj.contains("simulation")) {
        log::error("weather.json hat keinen Abschnitt 'simulation'");
        return 1;
    }
    sim.load(wj.at("simulation"), weather.presets());
    const int startDay = options.weatherTestDay >= 0 ? options.weatherTestDay : wj.at("simulation").value("startDay", 0);
    const float ground = options.position ? static_cast<float>(options.position->y) : 10.0f; // valley floor (m)
    const int days = static_cast<int>(options.weatherTest);
    log::info("Wettertest: {} Tage ab Tag {}, Talboden {:.0f} m", days, startDay, ground);
    for (int d = startDay; d < startDay + days; ++d) {
        float tMin = 1e9f, tMax = -1e9f, rainH = 0.0f, snowH = 0.0f, fogH = 0.0f, stormH = 0.0f;
        std::string regimes;
        for (int q = 0; q < 96; ++q) { // every 15 minutes
            const double t = d * 24.0 + q * 0.25;
            sim.advance(t, ground);
            const AtmosphereState& s = sim.state();
            const float temp = s.temperature - s.lapseRate * ground;
            tMin = std::min(tMin, temp);
            tMax = std::max(tMax, temp);
            rainH += s.rain > 0.1f ? 0.25f : 0.0f;
            snowH += s.snow > 0.1f ? 0.25f : 0.0f;
            fogH += s.fogDensity > 0.008f ? 0.25f : 0.0f;
            stormH += s.storm > 0.3f ? 0.25f : 0.0f;
            const std::string r = sim.info().regime;
            if (regimes.find(r) == std::string::npos) regimes += (regimes.empty() ? "" : ", ") + r;
        }
        const WeatherSim::Info in = sim.info();
        const AtmosphereState& s = sim.state();
        log::info("Tag {:3} {:9} {:5.1f}..{:5.1f} C  Regen {:4.1f} h  Schnee {:4.1f} h  Nebel {:4.1f} h  Gewitter {:3.1f} h | "
                  "Naesse {:.2f} Schneedecke {:.2f} Schneegrenze {:6.0f} m ({:.2f}) | {}",
                  d, in.season, tMin, tMax, rainH, snowH, fogH, stormH, s.wetness, s.snowCover, s.snowLine, s.snowLineCover, regimes);
    }
    return 0;
}

} // namespace game
