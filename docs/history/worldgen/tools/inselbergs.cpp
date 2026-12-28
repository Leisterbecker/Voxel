// inselbergs [reachKm] [n] [inlandKm] : the n largest inselbergs within the reach (at least inlandKm from the sea) and a count per kind and climate (D-G54), seconds.
// Prints x, ground, z, radius, height, biome on top, distance to the start (km).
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
    const double reach = (argc > 1 ? atof(argv[1]) : 2400.0) * 10000.0; // voxels
    const size_t want = argc > 2 ? atoi(argv[2]) : 25;
    const double inland = argc > 3 ? atof(argv[3]) : -1e9;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); }
    WorldGenerator g(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    int meadow = 0; for (size_t i = 0; i < g.surface_.size(); ++i) if (g.surface_[i].name == "meadow") meadow = static_cast<int>(i);
    // Fields first (20 km raster), then their rocks.
    const double step = 200000.0; const int half = static_cast<int>(reach / step);
    struct Rock { glm::dvec4 b; std::string biome; float ground, coast; };
    std::vector<Rock> rocks; std::mutex m; std::atomic<int> row{-half}; std::atomic<int> land{0}, field{0}, warm{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (int j; (j = row++) <= half;) for (int i = -half; i <= half; ++i) {
        const double x = i * step, z = j * step;
        const auto r = g.sampleRaw(x, z, false);
        if (r.planet < g.seaLevel_) continue;
        ++land; warm += r.tSea > g.inselbergs_.mean.x;
        if (g.inselbergLand(r, x, z) < 0.3f) continue;
        ++field;
        for (const auto& b : g.inselbergsNear(x - step / 2, z - step / 2, x + step / 2, z + step / 2)) {
            const auto q = g.sampleRaw(b.x, b.y, false); float mm;
            const float h = g.landforms(b.x, b.y, g.baseHeight(q, mm), q);
            const int biome = g.climateBiome(meadow, q, h, 0.0f);
            std::string foot = g.surface_[biome].name; // and what grows around it
            for (int k = 0; k < 16; ++k) {
                const double a = k * 0.3927, d = b.z * 14.5; const dvec2 p(b.x + std::cos(a) * d, b.y + std::sin(a) * d);
                const auto e = g.sampleRaw(p.x, p.y, false); const int f = g.climateBiome(meadow, e, g.landforms(p.x, p.y, g.baseHeight(e, mm), e), 0.0f);
                if (g.inselbergAt(e, p.x, p.y).height <= 0.0f) { foot += "/" + g.surface_[f].name; break; }
            }
            std::lock_guard lock(m); rocks.push_back({b, foot, h, q.coast});
        }
    } });
    for (auto& t : pool) t.join();
    std::map<std::string, std::array<int, 5>> count;
    for (const Rock& r : rocks) { auto& c = count[(r.b.w < 0 ? "monolith " : "dome ") + r.biome]; const float h = std::abs(r.b.w); ++c[h < 60 ? 0 : h < 120 ? 1 : h < 200 ? 2 : h < 300 ? 3 : 4]; }
    std::printf("land %d, warm %d, land of inselbergs %d (20-km cells), rocks %zu\n%-32s %6s %6s %6s %6s %6s\n", land.load(), warm.load(), field.load(), rocks.size(), "height (m)", "<60", "<120", "<200", "<300", ">=300");
    for (const auto& [n, c] : count) std::printf("%-32s %6d %6d %6d %6d %6d\n", n.c_str(), c[0], c[1], c[2], c[3], c[4]);
    std::map<std::string, size_t> shown;
    std::sort(rocks.begin(), rocks.end(), [](const Rock& a, const Rock& b) { return std::abs(a.b.w) * (1 + 0.3 * (a.coast > -3)) > std::abs(b.b.w) * (1 + 0.3 * (b.coast > -3)); });
    for (const Rock& r : rocks) if (-r.coast < inland) continue; else if (auto& s = shown[(r.b.w < 0 ? "m" : "d") + r.biome]; s++ < want)
        std::printf("%-9s %-30s x %9.0f z %9.0f top %5.0f radius %4.0f height %4.0f coast %5.1f km, %5.0f km\n", r.b.w < 0 ? "monolith" : "dome", r.biome.c_str(), r.b.x * .1, r.b.y * .1, r.ground * .1, r.b.z, std::abs(r.b.w), r.coast, std::hypot(r.b.x, r.b.y) * 1e-4);
}
