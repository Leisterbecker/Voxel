// coastsites worldgen.json seed : places on the planet map (world meters) by distance to the start, planet map only (D-G38):
// fjord coasts, tropical island groups, other archipelagos, ice caps, deserts, rain forest, savanna, high ranges, tundra, continental slope, deep sea,
// Mediterranean inland and coast, savanna coast, hot desert (D-G42)
#include "world/Planet.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>
using namespace vox;
int main(int argc, char** argv) {
    std::ifstream f(argv[1]);
    PlanetMap p(nlohmann::json::parse(f, nullptr, true, true)["planet"], atoi(argv[2]));
    const int W = p.width(), H = p.height();
    const double c = p.cellMeters();
    const ivec2 st = p.startCell();
    struct Site { double d; double x, z; float e, t, a, r; double lat; };
    const char* names[] = {"fjord", "tropic", "isles", "ice", "desert", "rain", "savanna", "high", "tundra", "slope", "abyss", "medit", "medcoast", "savcoast", "oasis"};
    std::vector<Site> out[15];
    for (int j = 0; j < H; j += 5)
        for (int i = 0; i < W; i += 5) {
            const double px = (i + 0.5) * c, pz = (j + 0.5) * c, lat = p.latitudeOfRow(j);
            const float e = p.elevation(i, j), coast = p.coastDistanceKm(px, pz), t = p.temperature(i, j), a = p.seasonality(i, j), r = p.precipitation(i, j);
            int di = i - st.x, dj = j - st.y;
            di -= int(std::lround(double(di) / W)) * W, dj -= int(std::lround(double(dj) / H)) * H;
            const Site s{std::hypot(di, dj) * c / 1000, di * c, dj * c, e, t, a, r, lat};
            const int cl = PlanetMap::climateClass(t, a, r);
            if (p.fjordAt(px, pz) > 0.9f && std::abs(coast) < 4) out[0].push_back(s);
            if (p.islesAt(px, pz) > 0.95f && std::abs(coast) < 3) out[std::abs(lat) < 20 ? 1 : 2].push_back(s);
            if (e > 0 && coast < -40 && cl == 0 && e < 1500) out[3].push_back(s);
            if (e > 0 && coast < -80 && cl == 7) out[4].push_back(s);
            if (e > 0 && coast < -20 && cl == 9) out[5].push_back(s);
            if (e > 0 && coast < -30 && cl == 8) out[6].push_back(s);
            if (e < 0 && coast > 42 && coast < 50 && e < -500) out[9].push_back(s);
            // Mediterranean and savanna climate (zones of D-G42), inland and at the coast; rivers may cross the desert.
            const float wet = r / (20 * std::max(t, 0.0f) + 200);
            const bool med = t > 13.5f && t < 20 && t - a > 4 && t - a < 13 && wet > 0.7f && wet < 1.5f, sav = t - a > 16 && wet > 0.6f && r < 1500;
            if (e > 0 && med && coast < -15) out[11].push_back(s);
            if (e > 0 && med && coast > -5) out[12].push_back(s);
            if (e > 0 && sav && coast > -5) out[13].push_back(s);
            if (e > 0 && e < 400 && t > 19 && wet < 0.4f && coast < -20) out[14].push_back(s);
            if (e < -1500 && coast > 90) out[10].push_back(s);
            if (e > 3200) out[7].push_back(s);
            if (e > 0 && coast < -20 && cl == 1 && e < 1200) out[8].push_back(s);
        }
    for (int k = 0; k < 15; ++k) {
        std::sort(out[k].begin(), out[k].end(), [](const Site& a, const Site& b) { return a.d < b.d; });
        std::vector<Site> kept;
        for (const Site& s : out[k]) {
            if (kept.size() >= 5) break;
            if (std::any_of(kept.begin(), kept.end(), [&](const Site& q) { return std::hypot(q.x - s.x, q.z - s.z) < 60000; })) continue;
            kept.push_back(s);
            printf("%-7s %9.0f %9.0f  %5.0f km, lat %5.1f, %5.0f m, %5.1f +- %4.1f C, %5.0f mm\n", names[k], s.x, s.z, s.d, s.lat, s.e, s.t, s.a, s.r);
        }
    }
}
