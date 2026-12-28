// sunkentowns [reachKm] [outdir] : the drowned harbour towns (D-G56) within the reach, the nearest of cool and of warm seas, and how many cells have one.
// With outdir the plans of the first eight as pictures (0.5 m per pixel, sea to the bottom): height above the bed as brightness.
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
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const double reach = (argc > 1 ? atof(argv[1]) : 200.0) * 10000.0;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); }
    WorldGenerator g(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const int n = static_cast<int>(std::ceil(reach / g.towns_.cell));
    std::vector<std::pair<int, int>> cells;
    for (int j = -n; j < n; ++j) for (int i = -n; i < n; ++i) cells.push_back({i, j});
    const auto t0 = std::chrono::steady_clock::now();
    std::atomic<size_t> next{0}; std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < cells.size();) g.sunkenTown(cells[k].first, cells[k].second); });
    for (auto& t : pool) t.join();
    std::vector<const WorldGenerator::SunkenTown*> found;
    for (const auto& [i, j] : cells) if (const auto& t = g.sunkenTown(i, j); t.valid && glm::length(t.origin) < reach) found.push_back(&t);
    std::printf("%zu cells, %zu towns, %.1f s\n", cells.size(), found.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    std::sort(found.begin(), found.end(), [](auto* a, auto* b) { return glm::length(a->origin) < glm::length(b->origin); });
    int k = 0, shown[2] = {0, 0}; // cool and warm seas
    for (const auto* t : found) {
        ++k;
        if (shown[t->warm > 0.5f]++ >= 16) continue;
        std::printf("x %9.1f z %9.1f  %4.0f km  sea at yaw %4.0f  %3.0f x %3.0f m  bed at 60/130/210 m: %.1f %.1f %.1f  warm %.1f  %zu towers\n", t->origin.x * .1, t->origin.y * .1, glm::length(t->origin) * 1e-4,
                    glm::degrees(std::atan2(t->out.x, -t->out.y)), 2 * t->a, 2 * t->b, t->bedAt(60), t->bedAt(130), t->bedAt(210), t->warm, t->towers.size());
        if (argc < 3 || k > 8) continue;
        const int W = 720, H = 720;
        FILE* f = fopen((std::string(argv[2]) + "/town" + std::to_string(k) + ".ppm").c_str(), "wb"); fprintf(f, "P6 %d %d 255\n", W, H);
        static const u8 col[12][3] = {{0, 0, 0}, {150, 140, 120}, {120, 110, 100}, {170, 160, 150}, {190, 170, 140}, {90, 90, 100}, {220, 180, 140}, {230, 220, 200}, {200, 120, 90}, {255, 230, 170}, {180, 200, 255}, {255, 255, 255}};
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
            const vec2 p((x - W / 2) * 0.5f, y * 0.5f - 50.0f);
            const auto c = g.townPlan(*t, p, 0.0f); const float bed = t->bedAt(p.y); u8 o[3];
            if (c.part == WorldGenerator::TownPart::None) { const float d = std::clamp(-bed / 12.0f, 0.0f, 1.0f); o[0] = bed > 0 ? 190 : 60 - 40 * d, o[1] = bed > 0 ? 180 : 130 - 80 * d, o[2] = bed > 0 ? 130 : 170 - 60 * d; }
            else { const float b = 0.45f + 0.55f * std::min(c.top / 8.0f, 1.0f); const bool out = bed + c.top > 0.0f && bed < 0; for (int q = 0; q < 3; ++q) o[q] = u8(col[(int)c.part][q] * b * (out || bed > 0 ? 1.0f : q == 2 ? 0.95f : 0.65f)); }
            fwrite(o, 1, 3, f);
        }
        fclose(f);
    }
}
