// planetmap worldgen.json seed out-prefix [size] : builds only the planet map (3 s), prints shares of sea, climate classes,
// heights and islands, writes <prefix>_<layer>.ppm with north up. The torus holds two faces: rows H/4 .. 3H/4 run from the
// north to the south pole; the other half is mirrored, so both faces read like a map (left: far side, right: near side).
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
    const nlohmann::json def = nlohmann::json::parse(f, nullptr, true, true)["planet"];
    PlanetMap p(def, atoi(argv[2]));
    const int W = p.width(), H = p.height();
    const size_t N = size_t(W) * H;
    std::vector<size_t> cls(PlanetMap::CLIMATE_CLASSES, 0), bins(6, 0);
    size_t land = 0, high = 0, inner = 0;
    double sum = 0;
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            const float e = p.elevation(i, j);
            if (e <= 0) continue;
            ++land, sum += e;
            ++cls[PlanetMap::climateClass(p.temperature(i, j), p.seasonality(i, j), p.precipitation(i, j))];
            ++bins[e < 200 ? 0 : e < 500 ? 1 : e < 1000 ? 2 : e < 2000 ? 3 : e < 3000 ? 4 : 5];
            if (e > 2000) ++high, inner += p.boundaryDistanceKm(i, j) > 250;
        }
    printf("sea %.1f %%\nland mean %.0f m; <200 %.0f, 200-500 %.0f, 500-1000 %.0f, 1000-2000 %.0f, 2000-3000 %.1f, >3000 %.1f %%\n", 100.0 - 100.0 * land / N, sum / land,
           100.0 * bins[0] / land, 100.0 * bins[1] / land, 100.0 * bins[2] / land, 100.0 * bins[3] / land, 100.0 * bins[4] / land, 100.0 * bins[5] / land);
    printf(">2000 m farther than 250 km from a plate border: %.0f %%\n", 100.0 * inner / std::max<size_t>(1, high));
    for (int c = 0; c < PlanetMap::CLIMATE_CLASSES; ++c) printf("%-20s %5.1f\n", PlanetMap::climateClassName(c), 100.0 * cls[c] / land);
    // Land masses by size.
    std::vector<int> id(N, -1);
    std::vector<size_t> size, stack;
    for (size_t s = 0; s < N; ++s) {
        if (id[s] >= 0 || p.elevation(int(s % W), int(s / W)) <= 0) continue;
        size.push_back(0), stack.push_back(s), id[s] = int(size.size()) - 1;
        while (!stack.empty()) {
            const size_t k = stack.back();
            stack.pop_back(), ++size.back();
            const int i = int(k % W), j = int(k / W);
            for (const auto& [a, b] : {std::pair{i + 1, j}, {i - 1, j}, {i, j + 1}, {i, j - 1}}) {
                const size_t n = size_t((a + W) % W) + size_t((b + H) % H) * W;
                if (id[n] < 0 && p.elevation(int(n % W), int(n / W)) > 0) id[n] = id[s], stack.push_back(n);
            }
        }
    }
    const double km2 = p.cellMeters() * p.cellMeters() / 1e6;
    std::sort(size.rbegin(), size.rend());
    size_t mid = 0, small = 0;
    for (size_t s : size) mid += s * km2 >= 2000 && s * km2 < 300000, small += s * km2 >= 40 && s * km2 < 2000;
    printf("largest masses (1000 km2):");
    for (size_t k = 0; k < std::min<size_t>(8, size.size()); ++k) printf(" %.0f", size[k] * km2 / 1000);
    printf("\nislands 40-2000 km2: %zu, 2000-300000 km2: %zu\n", small, mid);
    const ivec2 st = p.startCell();
    printf("start %d,%d lat %.1f, %.0f m, %.1f +- %.1f C, %.0f mm, %s\n", st.x, st.y, p.latitudeOfRow(st.y), p.elevation(st.x, st.y), p.temperature(st.x, st.y), p.seasonality(st.x, st.y),
           p.precipitation(st.x, st.y), PlanetMap::climateClassName(PlanetMap::climateClass(p.temperature(st.x, st.y), p.seasonality(st.x, st.y), p.precipitation(st.x, st.y))));
    const int size0 = argc > 4 ? atoi(argv[4]) : 800;
    for (const char* layer : {"climate", "height", "snow"}) {
        int h = 0;
        const std::vector<u32> img = p.render(layer, size0, &h);
        const int half = h / 2, gap = 8;
        std::ofstream o(std::string(argv[3]) + "_" + layer + ".ppm", std::ios::binary);
        o << "P6 " << size0 * 2 + gap << " " << half << " 255\n";
        for (int y = 0; y < half; ++y) {
            const int a = (h / 4 + y) % h, b = ((h / 4 - 1 - y) % h + h) % h;
            const auto put = [&](u32 c) { const char q[3] = {char(c & 255), char(c >> 8 & 255), char(c >> 16 & 255)}; o.write(q, 3); };
            for (int x = 0; x < size0; ++x) put(img[size_t(a) * size0 + x]);
            for (int x = 0; x < gap; ++x) put(0xffffffu);
            for (int x = 0; x < size0; ++x) put(img[size_t(b) * size0 + x]);
        }
    }
}
