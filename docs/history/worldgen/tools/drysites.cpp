// drysites [n] : badlands, cold deserts and volcanic land (D-G49): share of the land, the n nearest places per biome, a place
// for each of their micro-biomes, the great volcanoes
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
#include "world/WorldGenerator.hpp"
#undef private
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <thread>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const int want = argc > 1 ? atoi(argv[1]) : 3;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); } // only the names matter
    const auto bj = loadAsset("biomes.json");
    WorldGenerator gen(loadAsset("worldgen.json"), bj, loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);

    std::map<std::string, int> count; int land = 0;
    std::map<std::string, std::vector<std::pair<double, dvec2>>> sites; // m
    std::mutex m; std::vector<std::thread> th; std::atomic<int> row{-170};
    for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (int j; (j = row++) < 170;) for (int i = -170; i < 170; ++i) {
        const dvec2 p = dvec2(i + 0.37, j + 0.61) * 14700.0;
        const auto r = gen.sampleRaw(p.x * 10, p.y * 10, true);
        if (r.planet < 30) continue;
        float mm; float h = gen.baseHeight(r, mm); const float lone = gen.landforms(p.x * 10, p.y * 10, h, r) - h; h += lone;
        const int b = gen.climateBiome(gen.selectBiome(gen.seenHeight(h, lone + gen.biomeLift(r, h - lone)), r.temp * .5f + .5f, r.humid * .5f + .5f, 0), r, h, 0);
        std::lock_guard g(m); ++land; const std::string n = gen.surface_[gen.rootBiome(b)].name; ++count[n];
        if (gen.surface_[gen.rootBiome(b)].beds >= 0 || n == "cold_desert" || n == "high_desert") sites[n].push_back({glm::length(p), p});
    } });
    for (auto& t : th) t.join();
    printf("land %d\n", land);
    for (auto& [n, v] : sites) { std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.first < b.first; });
        printf("%-14s %5.2f%% :", n.c_str(), 100.0 * count[n] / land); std::vector<dvec2> kept;
        for (auto& [d, p] : v) { bool far = true; for (auto q : kept) far = far && glm::distance(q, p) > 50000; if (far && (int)kept.size() < want) kept.push_back(p), printf(" %.0f,%.0f", p.x, p.y); } printf("\n"); }
    // Micro-biomes around those places: the spot with the most of its kind around it.
    const auto micro = [&](double x, double z) { const auto r = gen.sampleRaw(x * 10, z * 10, true); float mm; const float h = gen.baseHeight(r, mm);
        return gen.patchBiome(gen.climateBiome(gen.selectBiome(gen.seenHeight(h, gen.biomeLift(r, h)), r.temp * .5f + .5f, r.humid * .5f + .5f, 0), r, h, 0), x * 10, z * 10, r.land, vec2(gen.dryBasin(r, x * 10, z * 10) > 0.6f ? 0.0f : 0.1f, 0), 0); };
    std::map<std::string, std::pair<int, dvec2>> best; std::vector<dvec2> around;
    for (auto& [n, v] : sites) for (size_t i = 0; i < v.size() && i < 14; ++i) around.push_back(v[i].second);
    std::atomic<int> next{0}; th.clear();
    for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (int a; (a = next++) < (int)around.size();) { constexpr int N = 61; std::vector<int> b(N * N);
        for (int j = 0; j < N; ++j) for (int i = 0; i < N; ++i) b[i + j * N] = micro(around[a].x + (i - 30) * 90.0, around[a].y + (j - 30) * 90.0);
        for (int j = 3; j < N - 3; ++j) for (int i = 3; i < N - 3; ++i) { const int c = b[i + j * N]; if (gen.surface_[c].parent < 0) continue; int same = 0; for (int dj = -3; dj <= 3; ++dj) for (int di = -3; di <= 3; ++di) same += b[i + di + (j + dj) * N] == c;
            std::lock_guard g(m); auto& e = best[gen.surface_[gen.rootBiome(c)].name + "/" + gen.surface_[c].name]; if (same > e.first) e = {same, around[a] + dvec2(i - 30, j - 30) * 90.0}; } } });
    for (auto& t : th) t.join();
    for (auto& [n, e] : best) if (sites.count(n.substr(0, n.find('/')))) printf("  %-34s %2d/49 at %.0f,%.0f\n", n.c_str(), e.first, e.second.x, e.second.y);
    printf("%zu great volcanoes\n", gen.volcanic_.great.size()); std::vector<std::pair<double, const WorldGenerator::GreatVolcano*>> v;
    for (const auto& g : gen.volcanic_.great) { dvec2 w = gen.worldPosition(g.center) * 0.1; const double P = gen.volcanic_.greatSize; w -= glm::floor(w / P + 0.5) * P; v.push_back({glm::length(w), &g}); }
    std::sort(v.begin(), v.end()); for (size_t i = 0; i < v.size() && (int)i < 3 * want; ++i) { dvec2 w = gen.worldPosition(v[i].second->center) * 0.1; const double P = gen.volcanic_.greatSize; w -= glm::floor(w / P + 0.5) * P;
        double low = 1e9, high = -1e9; for (int a = 0; a < 12; ++a) for (double f : {1.2, 1.9}) { const double e = gen.planet_->elevationAt(v[i].second->center.x + std::cos(a * .5236) * f * v[i].second->radius, v[i].second->center.y + std::sin(a * .5236) * f * v[i].second->radius); low = std::min(low, e), high = std::max(high, e); }
        printf("  %.0f,%.0f  r %.0f h %.0f crater %.0f %s, land around %.0f..%.0f m\n", w.x, w.y, v[i].second->radius, v[i].second->height, v[i].second->crater, v[i].second->active ? "active" : "asleep", low, high); }
}
