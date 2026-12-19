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
        // Fronts (D-W13): first precipitation of the day 30 km upstream, here and 30 km downstream.
        const double along = 30000.0 / (static_cast<double>(sim.frontSpeed()) * 3600.0);
        float firstRain[3] = {-1.0f, -1.0f, -1.0f};
        float frontGap = 0.0f, frontHour = 0.0f, coverHere = 0.0f, coverUp = 0.0f; // largest cloud difference upstream
        for (int q = 0; q < 96; ++q) { // every 15 minutes
            const double t = d * 24.0 + q * 0.25;
            sim.advance(t, ground);
            const AtmosphereState& s = sim.state();
            for (int k = 0; k < 3; ++k) {
                const AtmosphereState a = sim.airAt(t, sim.frontShiftHours(dvec2(0.0)) + (k - 1) * along);
                if (firstRain[k] < 0.0f && std::max(a.rain, a.snow) > 0.1f) firstRain[k] = q * 0.25f;
                if (k == 0) {
                    const AtmosphereState h = sim.airAt(t, sim.frontShiftHours(dvec2(0.0)));
                    if (std::abs(a.cloudCover - h.cloudCover) > frontGap) {
                        frontGap = std::abs(a.cloudCover - h.cloudCover);
                        frontHour = q * 0.25f;
                        coverHere = h.cloudCover;
                        coverUp = a.cloudCover;
                    }
                }
            }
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
        // Vegetation (D-W17) at noon on the valley floor and 200 m higher.
        for (float alt : {ground, ground + 200.0f}) {
            const Phenology ph = sim.phenology(d * 24.0 + 12.0, alt);
            log::info("        Vegetation {:4.0f} m: Laub {:.2f} (Austrieb {:.2f}, Faerbung {:.2f}) Bluete {:.2f} Gras braun {:.2f} "
                      "Streu {:.2f} ({:.0f} cm, Alter {:.2f} J) | GDD {:4.0f} CDD {:4.0f} Trockenheit {:.2f}",
                      alt, ph.leafCover, ph.leafOut, ph.autumn, ph.bloom, ph.grassDry, ph.litter,
                      ph.litterDepth(sim.phenologyParams()) * 100.0f, ph.litterAge, ph.gdd, ph.cdd, sim.drought());
        }
        auto hm = [](float h) { return h < 0.0f ? std::string("  -  ") : std::format("{:02}:{:02}", static_cast<int>(h), static_cast<int>(h * 60.0f) % 60); };
        if (frontGap > 0.2f)
            log::info("        Front sichtbar: {} Wolken hier {:.2f}, 30 km stromauf {:.2f}", hm(frontHour), coverHere, coverUp);
        if (firstRain[0] >= 0.0f || firstRain[1] >= 0.0f || firstRain[2] >= 0.0f)
            log::info("        erster Niederschlag: 30 km stromauf {}, hier {}, 30 km stromab {}", hm(firstRain[0]), hm(firstRain[1]),
                      hm(firstRain[2]));
    }
    return 0;
}

} // namespace game
