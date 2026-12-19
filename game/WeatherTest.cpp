#include "WeatherTest.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Atmosphere.hpp"
#include "world/Planet.hpp"
#include "world/WeatherSim.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>
#include <map>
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
    float ground = options.position ? static_cast<float>(options.position->y) : 10.0f; // valley floor (m)
    // Climate of the planet map at --pos x,_,z (world meters, like the game's climate at the player, D-W19); the
    // ground altitude then counts from the climate's datum (y <= 0: 10 m above it).
    const nlohmann::json wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    if (wg.contains("planet") && wg.at("planet").value("enabled", false)) {
        const PlanetMap planet(wg.at("planet"), wg.value("seed", 1337));
        const ivec2 sc = planet.startCell();
        const double cm = planet.cellMeters();
        const double north = planet.latitudeOfRow(sc.y + 1.0) > planet.latitudeOfRow(sc.y) ? -1.0 : 1.0;
        const dvec3 pos = options.position.value_or(dvec3(0.0));
        const PlanetMap::ClimateSample c = planet.climateAt((sc.x + 0.5) * cm + pos.x, (sc.y + 0.5) * cm + north * pos.z);
        sim.setClimate({c.tempMean, c.tempAmp, c.precip, c.latitude});
        ground = pos.y > 0.0 ? static_cast<float>(pos.y) - c.elevation : 10.0f;
        log::info("Klima am Ort ({:.0f}, {:.0f}): {:.1f} C (+-{:.1f} C), {:.0f} mm, {:.1f} Grad, Bezugshoehe {:.0f} m, Klasse {}",
                  pos.x, pos.z, c.tempMean, c.tempAmp, c.precip, c.latitude, c.elevation,
                  PlanetMap::climateClassName(PlanetMap::climateClass(c.tempMean, c.tempAmp, c.precip)));
    }
    const int days = static_cast<int>(options.weatherTest);
    log::info("Wettertest: {} Tage ab Tag {}, Talboden {:.0f} m ueber dem Bezug", days, startDay, ground);
    std::map<std::string, float> regimeHours;
    float totalRain = 0.0f, totalSnow = 0.0f, maxDepth = 0.0f, snowDays = 0.0f;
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
            regimeHours[r] += 0.25f;
            if (regimes.find(r) == std::string::npos) regimes += (regimes.empty() ? "" : ", ") + r;
        }
        const WeatherSim::Info in = sim.info();
        const AtmosphereState& s = sim.state();
        totalRain += rainH;
        totalSnow += snowH;
        maxDepth = std::max(maxDepth, s.snowDepth);
        snowDays += s.snowCover > 0.5f ? 1.0f : 0.0f;
        log::info("Tag {:3} {:9} {:5.1f}..{:5.1f} C  Regen {:4.1f} h  Schnee {:4.1f} h  Nebel {:4.1f} h  Gewitter {:3.1f} h | "
                  "Naesse {:.2f} Schneedecke {:.2f} Schneegrenze {:6.0f} m ({:.2f}) | {}",
                  d, in.season, tMin, tMax, rainH, snowH, fogH, stormH, s.wetness, s.snowCover, s.snowLine, s.snowLineCover, regimes);
        // Vegetation (D-W17, D-W20) at noon on the valley floor and 600 m higher (heights above the climate datum).
        for (float alt : {ground, ground + 600.0f}) {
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
    std::string share;
    for (const auto& [name, hours] : regimeHours)
        share += std::format("{}{} {:.0f} %", share.empty() ? "" : ", ", name, 100.0f * hours / (24.0f * std::max(days, 1)));
    log::info("Summe: Regen {:.0f} h, Schnee {:.0f} h, {} Tage mit Schneedecke, groesste Schneehoehe {:.0f} cm | {}", totalRain,
              totalSnow, snowDays, maxDepth * 100.0f, share);
    return 0;
}

} // namespace game
