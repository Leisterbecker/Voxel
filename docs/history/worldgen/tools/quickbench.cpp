// quickbench x z [x z ...] : level-0 chunk generation at each place in ms per column of chunks on one thread. The median is the lasting cost
// of the land; the mean also holds what is worked out once per region (hydrology tiles, cave trails: seconds in a single column).
// Seconds instead of the minutes of bench.cpp; for comparing kinds of land with each other.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 2; st.load(j, mats, 6, 0.1f); } // fast start
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    for (int a = 1; a + 1 < argc; a += 2) {
        const double x = atof(argv[a]) * 10, z = atof(argv[a + 1]) * 10;
        for (int d = -600; d <= 600; d += 300) gen.surfaceAt(x + d, z), gen.surfaceAt(x, z + d);
        const i64 cx = i64(std::floor(x / 32)), cz = i64(std::floor(z / 32)), cy = i64(gen.surfaceAt(x, z).height) / 32;
        for (int j = 0; j < 8; ++j) for (int i = 0; i < 8; ++i) gen.generate(0, i64vec3(cx + i, cy, cz + j - 8)); // caches of the neighbourhood (cave trails reach far)
        constexpr int N = 8;
        std::vector<double> ms;
        for (int j = 0; j < N; ++j) for (int i = 0; i < N; ++i) {
            const auto t = std::chrono::steady_clock::now();
            for (int y = -1; y < 2; ++y) gen.generate(0, i64vec3(cx + i, cy + y, cz + j));
            ms.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
        }
        double sum = 0.0; for (double m : ms) sum += m;
        std::sort(ms.begin(), ms.end());
        printf("place %.0f %.0f: %.1f ms per column (median), %.1f mean, %.0f worst\n", x / 10, z / 10, ms[ms.size() / 2], sum / (N * N), ms.back()); fflush(stdout);
    }
}
