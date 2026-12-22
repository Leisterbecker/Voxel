// Candidate start cells: same rules as Planet.cpp (temperate, moist, 80-700 m, no mountains), but the sea 6-14 km away.
// Build like uwhash.cpp; run from the repo root.
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
using namespace vox;
int main() {
    auto wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    const int seed = wg["terrain"].value("seed", wg.value("seed", 1337));
    PlanetMap pm(wg["planet"], seed);
    const int W = pm.width(), H = pm.height(); const double km = pm.cellMeters() / 1000.0;
    const ivec2 s0 = pm.startCell();
    struct C { float score; int i, j; float e, relief, coastKm, deep30, t, amp, p; double lat; int cls; };
    std::vector<C> cs;
    for (int j = 0; j < H; ++j) {
        const double lat = pm.latitudeOfRow(j);
        if (std::abs(std::abs(lat) - 50.0) > 6.0) continue;
        for (int i = 0; i < W; ++i) {
            const float e = pm.elevation(i, j);
            if (e < 60.0f || e > 700.0f) continue;
            const int cls = PlanetMap::climateClass(pm.temperature(i, j), pm.seasonality(i, j), pm.precipitation(i, j));
            if ((cls != 3 && cls != 4) || pm.precipitation(i, j) < 550.0f) continue;
            // nearest sea cell (ring search up to 16 km), relief and deepest sea within 30 km
            float coast = 1e9f, deep = 0, hi = e, lo = e;
            const int R = int(30 / km) + 1;
            for (int dj = -R; dj <= R; ++dj) for (int di = -R; di <= R; ++di) {
                const float d = std::sqrt(float(di * di + dj * dj)) * km; if (d > 30) continue;
                const float q = pm.elevation(i + di, j + dj);
                if (q < 0) { coast = std::min(coast, d); deep = std::min(deep, q); }
                if (d <= 15) hi = std::max(hi, q), lo = std::min(lo, q);
            }
            if (coast < 6 || coast > 14 || hi > 1400) continue;
            const float relief = hi - lo;
            const float score = -std::abs(float(std::abs(lat) - 50.0)) * 20 - std::abs(e - 250.0f) * 0.2f + std::min(-deep, 200.0f) * 0.1f
                                - std::abs(pm.precipitation(i, j) - 800.0f) * 0.03f;
            cs.push_back({score, i, j, e, relief, coast, deep, pm.temperature(i, j), pm.seasonality(i, j), pm.precipitation(i, j), lat, cls});
        }
    }
    std::sort(cs.begin(), cs.end(), [](auto& a, auto& b) { return a.score > b.score; });
    printf("current start cell %d,%d lat %.1f; %zu candidates\n", s0.x, s0.y, pm.latitudeOfRow(s0.y), cs.size());
    for (size_t k = 0; k < std::min<size_t>(15, cs.size()); ++k) {
        auto& c = cs[k];
        int dx = c.i - s0.x, dz = c.j - s0.y; if (dx > W/2) dx -= W; if (dx < -W/2) dx += W; if (dz > H/2) dz -= H; if (dz < -H/2) dz += H;
        printf("cell %4d,%4d (%+6.0f,%+6.0f km) lat %5.1f  %4.0f m relief %4.0f  coast %4.1f km deepest30 %6.0f m  %s %.1fC +-%.1f %4.0f mm\n",
               c.i, c.j, dx * km, dz * km, c.lat, c.e, c.relief, c.coastKm, c.deep30, PlanetMap::climateClassName(c.cls), c.t, c.amp, c.p);
    }
}
