// How often storms throw trees (D-W58): the weather of some years in steps of a minute of real time, StormWatch listening, every blow printed.
// Build with docs/history/worldgen/tools/build.sh.   stormdays <x> <z> [first day] [days] [hours slept at once, 0 = never]
#include "core/Paths.hpp"
#include "world/Hurricane.hpp"
#include "world/Planet.hpp"
#include "world/StormWatch.hpp"
#include "world/WeatherSim.hpp"

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <map>

using namespace vox;

int main(int argc, char** argv) {
    if (argc < 3) return std::puts("stormdays <x> <z> [first day] [days] [hours slept at once]"), 1;
    const auto wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    const auto wj = nlohmann::json::parse(paths::readText(paths::asset("weather.json")), nullptr, true, true);
    const PlanetMap planet(wg.at("planet"), wg.value("seed", 1337));
    const ivec2 sc = planet.startCell();
    const double cm = planet.cellMeters();
    const double north = planet.latitudeOfRow(sc.y + 1.0) > planet.latitudeOfRow(sc.y) ? -1.0 : 1.0;
    const dvec2 origin((sc.x + 0.5) * cm, (sc.y + 0.5) * cm), at(std::atof(argv[1]), std::atof(argv[2]));
    Hurricanes h;
    h.params.load(wj.at("hurricanes"));
    h.setPlanet(&planet, origin, north, wg.value("seed", 1337));
    h.setCalendar(wj.at("simulation").value("daysPerYear", 40.0f));
    WeatherController weather;
    weather.load(wj);
    WeatherSim sim;
    sim.load(wj.at("simulation"), weather.presets());
    const auto c = planet.climateAt(origin.x + at.x, origin.y + north * at.y);
    WeatherSim::LocalClimate lc;
    lc.meanTemp = c.tempMean, lc.seasonAmp = c.tempAmp, lc.precipitation = c.precip, lc.latitude = c.latitude, lc.continentality = c.continentality, lc.elevation = c.elevation;
    sim.setClimate(lc), sim.setObserver(at), sim.setHurricanes(&h);
    StormWatch watch;
    watch.params.load(wj.at("stormDamage"));
    const double t0 = (argc > 3 ? std::atof(argv[3]) : 0.0) * 24.0, t1 = t0 + (argc > 4 ? std::atof(argv[4]) : 80.0) * 24.0, sleep = argc > 5 ? std::atof(argv[5]) : 0.0;
    const double step = 0.25; // game hours; a day takes about 20 minutes: 12 s
    std::map<int, int> gusts;
    size_t had = 0;
    for (double t = t0; t < t1; t += sleep > 0.0 && std::fmod(t, 24.0) < step ? sleep : step) {
        sim.advance(t, 5.0f);
        const auto& s = sim.state();
        StormWatch::Now n;
        n.hours = t, n.gust = s.windSpeed * (1.0f + s.windGust), n.windDir = s.windDir, n.seaRise = s.seaRise, n.at = at + dvec2(0.4 * std::fmod(t * 10.0, 400.0), 0.0);
        for (double k = watch.skipped(t); k < t; k += 0.2) n.slept = std::max(n.slept, sim.gustAt(k));
        ++gusts[static_cast<int>(n.gust / 5.0f) * 5];
        if (!watch.update(12.0f, n, 0.1f, {})) continue;
        const auto& b = watch.state()->blows;
        if (b.size() > had) std::printf("Tag %5.1f  Sturm %d  %4.0f m/s (geschlafen %3.0f)  Staerke %.2f  Richtung %3.0f  Treibholz %.1f m  gemerkt %zu\n", t / 24.0, watch.storms(), n.gust, n.slept, b.back().force, n.windDir, b.back().wrack, b.size());
        else std::printf("Tag %5.1f  Alter oder Ende: %zu gemerkt, juengster Alter %d\n", t / 24.0, b.size(), b.empty() ? -1 : b.back().age);
        had = b.size();
    }
    for (const auto& [g, k] : gusts) std::printf("Boeen %2d-%2d m/s: %5.1f h je Jahr\n", g, g + 5, k * step / ((t1 - t0) / 960.0));
}
