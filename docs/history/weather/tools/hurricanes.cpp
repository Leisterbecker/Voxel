// Hurricanes (D-W54): tracks of the first years on a map of the planet, how often a coast is hit, and one passage hour by hour.
// Build with docs/history/worldgen/tools/build.sh.   hurricanes <out.ppm> [years]   |   hurricanes at <x> <z> <day> [days]
#include "core/Paths.hpp"
#include "world/Hurricane.hpp"
#include "world/Planet.hpp"
#include "world/WeatherSim.hpp"

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace vox;

int main(int argc, char** argv) {
    const auto wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    const auto wj = nlohmann::json::parse(paths::readText(paths::asset("weather.json")), nullptr, true, true);
    const PlanetMap planet(wg.at("planet"), wg.value("seed", 1337));
    const ivec2 sc = planet.startCell();
    const double cm = planet.cellMeters();
    const double north = planet.latitudeOfRow(sc.y + 1.0) > planet.latitudeOfRow(sc.y) ? -1.0 : 1.0;
    const dvec2 origin((sc.x + 0.5) * cm, (sc.y + 0.5) * cm);
    Hurricanes h;
    h.params.load(wj.at("hurricanes"));
    h.setPlanet(&planet, origin, north, wg.value("seed", 1337));
    const float days = wj.at("simulation").value("daysPerYear", 40.0f);
    h.setCalendar(days);
    auto world = [&](dvec2 p) { return dvec2(p.x - origin.x, (p.y - origin.y) * north); };
    if (argc > 4 && !std::strcmp(argv[1], "at")) {
        const dvec2 at(std::atof(argv[2]), std::atof(argv[3]));
        WeatherController weather;
        weather.load(wj);
        WeatherSim sim;
        sim.load(wj.at("simulation"), weather.presets());
        const dvec2 pp(origin.x + at.x, origin.y + north * at.y);
        const auto c = planet.climateAt(pp.x, pp.y);
        WeatherSim::LocalClimate lc;
        lc.meanTemp = c.tempMean, lc.seasonAmp = c.tempAmp, lc.precipitation = c.precip, lc.latitude = c.latitude, lc.continentality = c.continentality, lc.elevation = c.elevation;
        sim.setClimate(lc);
        sim.setObserver(at);
        sim.setHurricanes(&h);
        const double t0 = std::atof(argv[4]) * 24.0, t1 = t0 + (argc > 5 ? std::atof(argv[5]) : 2.0) * 24.0;
        for (double t = t0; t < t1; t += 1.0) {
            sim.advance(t, 5.0f);
            const auto& s = sim.state();
            const auto o = sim.outlook();
            const auto e = h.at(at, t);
            std::printf("Tag %3d %2d h  %-9s %4.0f km Staerke %.2f | %6.1f hPa %+6.1f  Wind %4.1f nach %3.0f, Boeen %.2f  Wolken %.2f Zirren %.2f  Regen %.2f Gewitter %.2f  Pegel %+.2f Meer %.2f (Sand %.2f) |", static_cast<int>(t / 24.0),
                        static_cast<int>(t) % 24, e ? e.name->c_str() : "-", e.distance / 1000.0f, e.strength, s.pressure, s.pressureTrend, s.windSpeed, s.windDir, s.windGust, s.cloudCover, s.cloudCirrus, s.rain,
                        s.storm, s.waterStage, s.seaRise, s.seaMark);
            for (const auto& l : outlookText(o, static_cast<float>(std::fmod(t, 24.0)))) std::printf(" %s;", l.c_str());
            std::printf("\n");
        }
        return 0;
    }
    const int years = argc > 2 ? std::atoi(argv[2]) : 2;
    int H = 0;
    const int W = 1250;
    std::vector<u32> img = planet.render("height", W, &H);
    const double scale = W / (planet.width() * cm);
    auto dot = [&](dvec2 p, int r, u32 c) {
        for (int j = -r; j <= r; ++j)
            for (int i = -r; i <= r; ++i)
                if (i * i + j * j <= r * r) img[static_cast<size_t>((((static_cast<int>(p.y * scale) + j) % H) + H) % H * W + (((static_cast<int>(p.x * scale) + i) % W) + W) % W)] = c;
    };
    const auto a = std::chrono::steady_clock::now();
    for (int y = 0; y < years; ++y) h.year(y);
    std::printf("%d Jahre in %.1f ms\n", years, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count());
    for (int y = 0; y < years; ++y) {
        std::printf("Jahr %d: %zu Hurrikane\n", y, h.year(y).size());
        for (const auto& s : h.year(y)) {
            // Where it comes ashore strongest.
            size_t best = 0;
            float bestI = 0.0f;
            for (size_t i = 1; i < s.path.size(); ++i) {
                dot(s.path[i], s.strength[i] > 0.7f ? 2 : 1, s.strength[i] > 0.7f ? 0xFF2020F0u : s.strength[i] > 0.4f ? 0xFF20A0F0u : 0xFFE0E0E0u);
                if (planet.coastDistanceKm(s.path[i].x, s.path[i].y) < 0.0f && planet.coastDistanceKm(s.path[i - 1].x, s.path[i - 1].y) >= 0.0f && s.strength[i] > bestI) best = i, bestI = s.strength[i];
            }
            const dvec2 p = world(s.path[best]);
            std::printf("  %-10s Tag %6.1f bis %6.1f  Hoechststaerke %.2f", s.name.c_str(), s.start / 24.0, s.end() / 24.0, s.peak);
            if (bestI > 0.0f) std::printf("  an Land Tag %.2f mit %.2f bei %.0f %.0f (%.1f Grad)", (s.start + static_cast<double>(best)) / 24.0, bestI, p.x, p.y, planet.latitude(s.path[best].y));
            std::printf("\n");
        }
    }
    FILE* f = std::fopen(argc > 1 ? argv[1] : "hurricanes.ppm", "wb");
    std::fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (const u32 c : img) std::fputc(c & 255, f), std::fputc((c >> 8) & 255, f), std::fputc((c >> 16) & 255, f);
    std::fclose(f);
    return 0;
}
