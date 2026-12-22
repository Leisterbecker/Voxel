// seam cx cz halfM [cx cz halfM ...] : steps of the terrain at the borders of the hydrology tiles (2048 m). Compares the
// height difference over 100 m across a border with the slopes beside it; the same at the tile middles as reference.
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <thread>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    for (int a = 1; a + 2 < argc; a += 3) {
        const double cx = atof(argv[a]), cz = atof(argv[a + 1]), H = atof(argv[a + 2]), T = 2048;
        std::vector<dvec3> pts; // x, z, kind
        for (double b = std::ceil((cx - H) / T) * T; b < cx + H; b += T)
            for (double v = cz - H; v < cz + H; v += 24) pts.push_back({b, v, 0}), pts.push_back({b + T / 2, v, 1});
        std::vector<float> d(pts.size()); std::atomic<size_t> next{0}; std::vector<std::thread> th;
        for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (size_t i; (i = next++) < pts.size();) {
            auto h = [&](double o) { return gen.surfaceAt((pts[i].x + o) * 10, pts[i].y * 10).height * 0.1f; };
            const float l = h(-60), r = h(60); d[i] = std::abs((r - l) - 0.6f * ((l - h(-160)) + (h(160) - r))); } });
        for (auto& t : th) t.join();
        for (int k = 0; k < 2; ++k) {
            std::vector<float> v; for (size_t i = 0; i < pts.size(); ++i) if (pts[i].z == k) v.push_back(d[i]);
            std::sort(v.begin(), v.end());
            printf("%s %.0f,%.0f: step median %.1f m, p90 %.1f, p99 %.1f, max %.1f (%zu)\n", k ? "middle" : "border", cx, cz, v[v.size() / 2], v[v.size() * 9 / 10], v[v.size() * 99 / 100], v.back(), v.size());
        }
        fflush(stdout);
    }
}
