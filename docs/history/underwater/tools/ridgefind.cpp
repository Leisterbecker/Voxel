// Mid-ocean ridges (D-U10): planet cells on a diverging plate border under deep sea, nearest to the start first, in
// world meters. Args: [count]. Build like uwhash.cpp; run from the repo root.
#include "core/Paths.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace vox;
int main(int argc, char** argv) {
    auto wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    PlanetMap pm(wg["planet"], wg["terrain"].value("seed", wg.value("seed", 1337)));
    const int count = argc > 1 ? atoi(argv[1]) : 8;
    const double cm = pm.cellMeters();
    const ivec2 sc = pm.startCell();
    const double north = pm.latitudeOfRow(sc.y + 1.0) > pm.latitudeOfRow(sc.y) ? -1.0 : 1.0;
    struct Hit { double d; int i, j; float e, c; };
    std::vector<Hit> hits;
    const int R = 1000;
    for (int dj = -R; dj <= R; dj += 2) for (int di = -R; di <= R; di += 2) {
        const int i = sc.x + di, j = sc.y + dj;
        if (pm.elevation(i, j) > -1500 || pm.boundaryConvergence(i, j) > -0.45f || pm.boundaryDistanceKm(i, j) > 8) continue;
        hits.push_back({std::hypot(di, dj) * cm / 1000.0, di, dj, pm.elevation(i, j), pm.boundaryConvergence(i, j)});
    }
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.d < b.d; });
    std::vector<Hit> shown;
    for (const Hit& h : hits) {
        bool near = false;
        for (const Hit& s : shown) near |= std::hypot(s.i - h.i, s.j - h.j) * cm < 100000.0;
        if (near) continue;
        shown.push_back(h);
        printf("%.0f km  world x=%.0f z=%.0f  planet depth %.0f m  conv %.2f\n", h.d, h.i * cm, north * h.j * cm, -h.e, h.c);
        if ((int)shown.size() >= count) break;
    }
}
