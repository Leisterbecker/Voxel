// raresites [name,name|all] [reachKm] : the nearest place of every rare micro-biome (D-G53). Climate and noise alone find candidates
// all over the planet in seconds, the real terrain only confirms them. Rare kinds of mires: every wetland near the start is looked at.
// Prints name, x, ground, z, distance to the start (km), yaw down the slope and the share of the biome within 40 m.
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
    const std::string want = argc > 1 ? std::string(",") + argv[1] + "," : ",all,";
    const double reach = argc > 2 ? atof(argv[2]) : 900.0;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); }
    WorldGenerator g(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    // Biome of the climate alone: no hydrology, no rivers, no single landforms.
    const auto cheap = [&](double x, double z) {
        const auto r = g.sampleRaw(x, z);
        float mm, h = g.baseHeight(r, mm);
        const float sand = g.duneHeight(x, z, g.duneSea(r, x, z));
        const float lift = g.biomeLift(r, h) + sand;
        h += sand;
        if (h < g.seaLevel_ + 20) return -1;
        return g.climateBiome(g.selectBiome(g.seenHeight(h, lift), r.temp * 0.5f + 0.5f, r.humid * 0.5f + 0.5f, r.detail * 0.03f), r, h, r.detail * 0.03f);
    };
    const auto biomeAt = [&](dvec2 p) { return g.compose(g.sampleRaw(p.x, p.y), p.x, p.y, false).biome; };
    const int threads = std::max(1u, std::thread::hardware_concurrency());
    const auto spread = [&](size_t n, auto f) {
        std::atomic<size_t> next{0};
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t) pool.emplace_back([&] { for (size_t i; (i = next++) < n;) f(i); });
        for (auto& t : pool) t.join();
    };
    const auto t0 = std::chrono::steady_clock::now();
    const auto clock = [&](const char* what) { std::fprintf(stderr, "%s: %.0f s\n", what, std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); };
    struct Point { dvec2 p; int biome; };
    const double step = 5000.0;
    const int half = static_cast<int>(reach * 1000 / step), side = 2 * half + 1;
    std::vector<Point> all(static_cast<size_t>(side) * side);
    spread(all.size(), [&](size_t i) {
        const dvec2 p((static_cast<double>(i % side) - half) * step, (static_cast<double>(i / side) - half) * step);
        all[i] = {p, cheap(p.x * 10, p.y * 10)};
    });
    clock("climate");
    std::sort(all.begin(), all.end(), [](const Point& a, const Point& b) { return glm::length(a.p) < glm::length(b.p); });
    struct Task { int base; const SurfaceBiome::Patch* patch; };
    std::vector<Task> tasks;
    for (size_t b = 0; b < g.surface_.size(); ++b)
        for (const auto& p : g.surface_[b].patches)
            if (p.rareScale > 0 && (want == ",all," || want.find("," + g.surface_[p.biome].name + ",") != std::string::npos)) tasks.push_back({static_cast<int>(b), &p});
    std::mutex out;
    spread(tasks.size(), [&](size_t k) {
        const auto& [base, patch] = tasks[k];
        const std::string& name = g.surface_[patch->biome].name;
        const bool mire = g.surface_[base].parent >= 0;
        int tried = 0, looked = 0;
        for (const Point& q : all) {
            if (!mire && q.biome != base) continue;
            if (mire && q.biome < 0) continue;
            if (++looked > (mire ? 800 : 250) || tried > 9) break;
            // Heart of the patch near this point, by its noise alone.
            float best = -1; dvec2 at(0);
            for (int j = -40; j <= 40; ++j)
                for (int i = -40; i <= 40; ++i) {
                    const dvec2 p = (q.p + dvec2(i, j) * 62.0) * 10.0;
                    const float r = g.vnoise(p.x, p.y, patch->rareScale, patch->seed + 7) - patch->rareThreshold;
                    if (r <= 0.07f) continue;
                    const float n = std::min(g.vnoise(p.x, p.y, patch->scale, patch->seed) - patch->threshold - 0.1f, 2 * r);
                    if (n > best && (mire || cheap(p.x, p.y) == base)) best = n, at = p;
                }
            if (best <= 0.05f) continue;
            if (mire) { // wet ground? The planet knows nothing of it: ask the coarse map first, the tile then
                const auto c = g.planetSample(at.x, at.y, false);
                if (c.precip / (20.0f * std::max(c.tSea, 0.0f) + 200.0f) < 1.3f) continue;
            }
            ++tried;
            // Confirm with the real terrain, first here, then around.
            for (int ring = 0; ring < 26; ++ring) {
                const double a = ring * 2.4, d = (mire ? 110.0 : 45.0) * std::sqrt(ring);
                const dvec2 p = at + dvec2(std::cos(a), std::sin(a)) * d * 10.0;
                if (biomeAt(p) != patch->biome) continue;
                int in = 0;
                for (int n = 0; n < 24; ++n) in += biomeAt(p + dvec2(std::cos(n * 2.4), std::sin(n * 2.4)) * 80.0 * std::sqrt(n)) == patch->biome;
                if (in < 12) continue;
                const auto here = g.surfaceAt(p.x, p.y);
                if (here.height < here.water + 8.0f) continue;
                const float h = here.height, hx = g.surfaceAt(p.x + 100, p.y).height - h, hz = g.surfaceAt(p.x, p.y + 100).height - h;
                if (std::hypot(hx, hz) > 90.0f && ring < 16) continue; // rather not on a cliff
                std::lock_guard lock(out);
                std::printf("%-20s %9.0f %7.1f %9.0f  %5.0f km  yaw %4.0f slope %.2f  %d/24\n", name.c_str(), p.x * 0.1, h * 0.1, p.y * 0.1, glm::length(p) * 1e-4, glm::degrees(std::atan2(-hx, hz)), std::hypot(hx, hz) / 100, in);
                std::fflush(stdout);
                return;
            }
        }
        std::lock_guard lock(out);
        std::printf("%-20s not found (%d places looked at, %d tried)\n", name.c_str(), looked, tried);
        std::fflush(stdout);
    });
    return 0;
}
