// Warm coasts (E4, D-U7): planet cells at sea with a sea-level temperature >= T (deg C) next to land, nearest to the
// start first, in world meters. Args: T [count]. Build like uwhash.cpp; run from the repo root.
#include "core/Paths.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
using namespace vox;
int main(int argc, char** argv) {
    auto wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    PlanetMap pm(wg["planet"], wg["terrain"].value("seed", wg.value("seed", 1337)));
    const float T = argc > 1 ? atof(argv[1]) : 22.0f;
    const int count = argc > 2 ? atoi(argv[2]) : 12;
    const bool cold = argc > 3 && std::string(argv[3]) == "cold";
    const double cm = pm.cellMeters();
    const ivec2 sc = pm.startCell();
    const double north = pm.latitudeOfRow(sc.y + 1.0) > pm.latitudeOfRow(sc.y) ? -1.0 : 1.0;
    struct Hit { double d; int i, j; float t, e; };
    std::vector<Hit> hits;
    const int R = 900; // cells (1800 km)
    for (int dj = -R; dj <= R; ++dj) for (int di = -R; di <= R; ++di) {
        const int i = sc.x + di, j = sc.y + dj;
        const float e = pm.elevation(i, j);
        if (e >= 0 || e < -150) continue; // shallow sea only (shelf)
        bool coast = false;
        for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) coast |= pm.elevation(i + a, j + b) > 5;
        if (!coast) continue;
        const auto c = pm.climateAt((i + 0.5) * cm, (j + 0.5) * cm);
        const float t = c.tempMean + pm.lapseRate() * c.elevation;
        if (cold ? t > T : t < T) continue;
        hits.push_back({std::hypot(di, dj) * cm / 1000.0, di, dj, t, e});
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.d < b.d; });
    std::vector<Hit> shown;
    for (const Hit& h : hits) {
        bool near = false;
        for (const Hit& s : shown) near |= std::hypot(s.i - h.i, s.j - h.j) * cm < 40000.0;
        if (near) continue;
        shown.push_back(h);
        const auto c = pm.climateAt((sc.x + h.i + 0.5) * cm, (sc.y + h.j + 0.5) * cm);
        printf("%.0f km  world x=%.0f z=%.0f  sst %.1f C  depth %.0f m  lat %.1f\n", h.d, h.i * cm, north * h.j * cm, h.t, -h.e,
               c.latitude);
        if ((int)shown.size() >= count) break;
    }
}
