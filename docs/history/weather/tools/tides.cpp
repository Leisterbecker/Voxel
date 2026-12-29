// Tides (D-W56) without a GPU: one place over some days, and how the range is spread over the coasts.
//   tides <x> <z> [days]     Build with docs/history/worldgen/tools/build.sh.
#include "core/Paths.hpp"
#include "world/NightSky.hpp"
#include "world/Planet.hpp"
#include "world/Tide.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <vector>
using namespace vox;
int main(int argc, char** argv) {
    const auto load = [](const char* n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); };
    const auto wg = load("worldgen.json"), wj = load("weather.json"), at = load("atmosphere.json");
    const PlanetMap planet(wg.at("planet"), wg.value("seed", 1337));
    const ivec2 sc = planet.startCell();
    const double cm = planet.cellMeters();
    const double north = planet.latitudeOfRow(sc.y + 1.0) > planet.latitudeOfRow(sc.y) ? -1.0 : 1.0;
    const dvec2 origin((sc.x + 0.5) * cm, (sc.y + 0.5) * cm);
    Tides t;
    t.params.load(wj.at("tides"));
    t.setPlanet(&planet, origin, north);
    NightSkyParams sky;
    if (at.contains("nightSky")) sky.load(at.at("nightSky"));
    const dvec2 p(argc > 1 ? std::atof(argv[1]) : 14900, argc > 2 ? std::atof(argv[2]) : 9000);
    const int days = argc > 3 ? std::atoi(argv[3]) : 9;
    std::printf("Tidenhub hier bis %.2f m\n", 2.0f * t.range(p));
    for (int d = 0; d < days; ++d) {
        std::printf("Tag %2d Mond %.2f %-18s", d, sky.moonPhase(0.42f, d * 24.0 + 12.0), NightSkyParams::moonName(sky.moonPhase(0.42f, d * 24.0 + 12.0)));
        float last = 0, before = 0;
        for (int m = 0; m <= 24 * 60; m += 6) {
            const double h = d * 24.0 + m / 60.0;
            const float v = t.at(p, static_cast<float>(m / 60.0), sky.moonPhase(0.42f, h));
            if (m > 12 && (last > before) != (v > last)) std::printf("  %s %02d:%02d %+.1f", last > before ? "HW" : "NW", (m - 6) / 60, (m - 6) % 60, last);
            before = last, last = v;
        }
        std::printf("\n");
    }
    std::vector<float> all;
    float worst = 0;
    for (int z = 0; z < planet.width(); z += 3)
        for (int x = 0; x < planet.width(); x += 3) {
            const dvec2 w(x * cm - origin.x, (z * cm - origin.y) * north);
            const float km = planet.coastDistanceKm(x * cm, z * cm);
            if (km < 0 || km > 6) continue;
            all.push_back(2.0f * t.range(w));
            worst = std::max(worst, std::abs(t.at(w, 10, 0.3f) - t.at(w + dvec2(10000, 0), 10, 0.3f)));
        }
    std::sort(all.begin(), all.end());
    std::printf("Kuesten: %zu, Tidenhub 10 %% %.2f, Mitte %.2f, 90 %% %.2f m; groesster Unterschied auf 10 km %.2f m\n", all.size(), all[all.size() / 10], all[all.size() / 2], all[all.size() * 9 / 10], worst);
}
