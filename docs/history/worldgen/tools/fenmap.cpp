// fenmap out.ppm x z width_m step_m : map of a mire in seconds (D-G58): biomes shaded by the relief, open water blue; prints the widest place of each mire biome, the
// share of each biome and the largest connected mire. Before a render, to see whether shape and mosaic are right.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <atomic>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <vector>
#define private public
#include "world/Hydrology.hpp"
#include "world/WorldGenerator.hpp"
#undef private
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 6) return 1;
    const dvec2 at(atof(argv[2]), atof(argv[3])); const double w = atof(argv[4]), step = atof(argv[5]); const int n = int(w / step);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); }
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    std::vector<float> h(n * n); std::vector<int> b(n * n); std::vector<u8> wet(n * n); std::atomic<int> k{0}; std::vector<std::thread> th;
    const int T = std::max(1, int(2048 / step)), m = (n + T - 1) / T;
    for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (int q; (q = k++) < m * m;) for (int j = (q / m) * T; j < std::min((q / m + 1) * T, n); ++j) for (int i = (q % m) * T; i < std::min((q % m + 1) * T, n); ++i) {
        const double x = (at.x - w / 2 + i * step) * 10, z = (at.y - w / 2 + j * step) * 10; const auto c = gen.compose(gen.sampleRaw(x, z, true), x, z, false);
        h[i + j * n] = c.height / 10, b[i + j * n] = c.biome, wet[i + j * n] = c.water > -1e29f && c.water > c.height; } });
    for (auto& t : th) t.join();
    std::map<int, int> count; std::vector<u8> mire(n * n), img(n * n * 3); int pools = 0;
    for (int k = 0; k < n * n; ++k) { ++count[b[k]]; mire[k] = gen.rootBiome(b[k]) == gen.wetlandBiome_ && !wet[k]; if (mire[k] == 0 && wet[k]) ++pools;
        const int i = k % n, j = k / n; const float dx = (h[j * n + std::min(i + 1, n - 1)] - h[j * n + std::max(i - 1, 0)]) / (2 * step), dz = (h[std::min(j + 1, n - 1) * n + i] - h[std::max(j - 1, 0) * n + i]) / (2 * step);
        const float s = std::clamp(0.75f + 2.2f * (dx + dz), 0.25f, 1.25f); const auto c = gen.surface_[b[k]].mapColor; vec3 col = wet[k] ? vec3(0.12f, 0.3f, 0.6f) : vec3(c) * s;
        for (int a = 0; a < 3; ++a) img[3 * k + a] = u8(std::clamp(col[a], 0.f, 1.f) * 255); }
    double best = 0; std::vector<int> stack; for (int s = 0; s < n * n; ++s) if (mire[s]) { int c = 0; stack = {s}; mire[s] = 0; while (!stack.empty()) { const int x = stack.back(); stack.pop_back(); ++c; const int i = x % n, j = x / n;
        for (auto d : {std::pair{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) { const int a = i + d.first, e = j + d.second; if (a >= 0 && e >= 0 && a < n && e < n && mire[a + e * n]) mire[a + e * n] = 0, stack.push_back(a + e * n); } } best = std::max(best, c * step * step / 1e4); }
    std::vector<std::pair<int, int>> v; for (auto& [a, c] : count) v.push_back({c, a}); std::sort(v.rbegin(), v.rend());
    printf("largest mire %.1f ha, open water %.1f %%\n", best, 100.0 * pools / (n * n)); for (size_t i = 0; i < std::min<size_t>(v.size(), 18); ++i) printf("  %5.1f %% %s\n", 100.0 * v[i].first / (n * n), gen.surface_[v[i].second].name.c_str());
    std::vector<float> d(n * n, 0.0f); const auto low = [&](int k, int i, int j) { if (i < 0 || j < 0 || i >= n || j >= n || b[i + j * n] != b[k]) d[k] = 0; else d[k] = std::min(d[k], d[i + j * n] + 1); };
    std::fill(d.begin(), d.end(), 1e9f); for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) low(i + j * n, i - 1, j), low(i + j * n, i, j - 1); for (int j = n - 1; j >= 0; --j) for (int i = n - 1; i >= 0; --i) low(i + j * n, i + 1, j), low(i + j * n, i, j + 1);
    std::map<int, int> heart; for (int k = 0; k < n * n; ++k) if (gen.rootBiome(b[k]) == gen.wetlandBiome_ && (!heart.count(b[k]) || d[k] > d[heart[b[k]]])) heart[b[k]] = k;
    for (auto [a, k] : heart) printf("  widest %s: %.0f %.0f (%.0f m to its edge)\n", gen.surface_[a].name.c_str(), at.x - w / 2 + (k % n) * step, at.y - w / 2 + (k / n) * step, d[k] * step);
    FILE* f = fopen(argv[1], "wb"); fprintf(f, "P6 %d %d 255\n", n, n); fwrite(img.data(), 1, img.size(), f); fclose(f);
}
