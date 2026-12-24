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
    const double km2 = p.cellMeters() * p.cellMeters() / 1e6, km = p.cellMeters() / 1000.0;
    // Connected areas of cells with a property, by size (km2, largest first); `area` = size of the area each cell is in.
    const auto regions = [&](auto&& in, std::vector<double>* area = nullptr) {
        std::vector<int> id(N, -1);
        std::vector<size_t> size, stack;
        for (size_t s = 0; s < N; ++s) {
            if (id[s] >= 0 || !in(int(s % W), int(s / W))) continue;
            size.push_back(0), stack.push_back(s), id[s] = int(size.size()) - 1;
            while (!stack.empty()) {
                const size_t k = stack.back();
                stack.pop_back(), ++size.back();
                const int i = int(k % W), j = int(k / W);
                for (const auto& [a, b] : {std::pair{i + 1, j}, {i - 1, j}, {i, j + 1}, {i, j - 1}}) {
                    const size_t n = size_t((a + W) % W) + size_t((b + H) % H) * W;
                    if (id[n] < 0 && in(int(n % W), int(n / W))) id[n] = id[s], stack.push_back(n);
                }
            }
        }
        if (area) {
            area->assign(N, 0.0);
            for (size_t k = 0; k < N; ++k)
                if (id[k] >= 0) (*area)[k] = size[id[k]] * km2;
        }
        std::sort(size.rbegin(), size.rend());
        std::vector<double> out;
        for (size_t s : size) out.push_back(s * km2);
        return out;
    };
    const auto list = [&](const char* name, const std::vector<double>& a, double from) {
        printf("%s:", name);
        for (size_t k = 0; k < std::min<size_t>(8, a.size()); ++k) printf(" %.1f", a[k] / 1000);
        printf(" (1000 km2), %zu over %.0f km2\n", size_t(std::count_if(a.begin(), a.end(), [&](double v) { return v >= from; })), from);
    };
    const auto cl = [&](int i, int j) { return p.elevation(i, j) <= 0 ? -1 : PlanetMap::climateClass(p.temperature(i, j), p.seasonality(i, j), p.precipitation(i, j)); };
    std::vector<double> land_, mountain;
    const auto masses = regions([&](int i, int j) { return p.elevation(i, j) > 0; }, &land_);
    size_t mid = 0, small = 0;
    for (double s : masses) mid += s >= 2000 && s < 300000, small += s < 2000;
    list("land masses", masses, 300000);
    printf("islands < 2000 km2: %zu, 2000-300000 km2: %zu\n", small, mid);
    list("ice", regions([&](int i, int j) { return cl(i, j) == 0; }), 1000);
    list("ice + tundra", regions([&](int i, int j) { const int c = cl(i, j); return c == 0 || c == 1; }), 1000);
    list("desert", regions([&](int i, int j) { return cl(i, j) == 7; }), 1000);
    list("mountains > 1500 m", regions([&](int i, int j) { return p.elevation(i, j) > 1500; }), 1000);
    const auto tropics = regions([&](int i, int j) { return p.elevation(i, j) > 0 && std::abs(p.latitudeOfRow(j)) < 25 && land_[size_t(j) * W + i] < 20000; });
    list("islands within 25 deg, < 20000 km2", tropics, 1);
    // Rise towards the mountains: mean height by the distance to ground above 2000 m (ranges over 500 km2), on land.
    regions([&](int i, int j) { return p.elevation(i, j) > 2000; }, &mountain);
    std::vector<float> d(N);
    for (size_t k = 0; k < N; ++k) d[k] = mountain[k] > 500 ? 0.0f : 1e9f;
    for (int round = 0; round < 2; ++round)
        for (const int dir : {1, -1})
            for (int jj = 0; jj < H; ++jj)
                for (int ii = 0; ii < W; ++ii) {
                    const int i = dir > 0 ? ii : W - 1 - ii, j = dir > 0 ? jj : H - 1 - jj, l = (i - dir + W) % W, r = (i + dir + W) % W, u = (j - dir + H) % H;
                    float& v = d[size_t(j) * W + i];
                    v = std::min({v, d[size_t(j) * W + l] + 1.0f, d[size_t(u) * W + i] + 1.0f, d[size_t(u) * W + l] + 1.41421f, d[size_t(u) * W + r] + 1.41421f});
                }
    const double edge[] = {0, 10, 20, 40, 60, 100, 150, 200, 300};
    printf("mean height by distance to > 2000 m:");
    for (int b = 0; b < 8; ++b) {
        double sum = 0;
        size_t n = 0;
        for (size_t k = 0; k < N; ++k) {
            const float e = p.elevation(int(k % W), int(k / W));
            if (e > 0 && d[k] * km > edge[b] && d[k] * km <= edge[b + 1]) sum += e, ++n;
        }
        printf(" %.0f-%.0f km %.0f m,", edge[b], edge[b + 1], sum / std::max<size_t>(1, n));
    }
    printf("\n");
    size_t shore = 0, fjord = 0, isles = 0;
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            const double x = (i + 0.5) * p.cellMeters(), z = (j + 0.5) * p.cellMeters();
            isles += p.elevation(i, j) <= 0 && p.islesAt(x, z) > 0.5f;
            if (p.elevation(i, j) > 0 && (p.elevation((i + 1) % W, j) <= 0 || p.elevation((i + W - 1) % W, j) <= 0 || p.elevation(i, (j + 1) % H) <= 0 || p.elevation(i, (j + H - 1) % H) <= 0)) ++shore, fjord += p.fjordAt(x, z) > 0.4f;
        }
    printf("fjord coasts: %.1f %% of all shore cells; islet waters: %.0f thousand km2\n", 100.0 * fjord / shore, isles * km2 / 1000);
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
