// watertight size_m x z [x z ...] : every voxel column of a square: water whose neighbour column is dry and lower than the water stands
// free in the air (D-G3). Prints the number of such edges, the worst ones with their biome, and the steps between two water levels.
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
    const int n = int(atof(argv[1]) * 10);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); }
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    for (int a = 2; a + 1 < argc; a += 2) {
        const i64 x0 = i64(atof(argv[a]) * 10) - n / 2, z0 = i64(atof(argv[a + 1]) * 10) - n / 2;
        std::vector<float> h(n * n), w(n * n); std::vector<int> b(n * n); std::atomic<int> row{0}; std::vector<std::thread> th;
        for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (int j; (j = row++) < n;) for (int i = 0; i < n; ++i) { const double x = double(x0 + i), z = double(z0 + j); const auto c = gen.compose(gen.sampleRaw(x, z, true), x, z, true); const int k = i + j * n;
            h[k] = std::floor(c.height), w[k] = c.water > -1e29f && std::floor(c.water) > h[k] ? std::floor(c.water) : -1e30f, b[k] = c.biome; } });
        for (auto& t : th) t.join();
        long wet = 0, open = 0, step = 0; float worst = 0; int at = 0;
        for (int j = 1; j < n - 1; ++j) for (int i = 1; i < n - 1; ++i) { const int k = i + j * n; if (w[k] < -1e29f) continue; ++wet; for (int d : {1, -1, n, -n}) { const int q = k + d;
            if (w[q] > -1e29f) step += std::abs(w[q] - w[k]) > 1; else if (h[q] < w[k]) { ++open; if (w[k] - h[q] > worst) worst = w[k] - h[q], at = k; } } }
        printf("at %s %s: water %.1f %%, open edges %ld, water steps %ld", argv[a], argv[a + 1], 100.0 * wet / n / n, open, step);
        if (open) printf(", worst %.0f voxels at %.1f %.1f %s", worst, (x0 + at % n) * 0.1, (z0 + at / n) * 0.1, gen.surface_[b[at]].name.c_str()); printf("\n"); fflush(stdout);
    }
}
