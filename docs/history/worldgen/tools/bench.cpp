// Chunk generation benchmark: 3 places x (16x16x3 level-0 + 8x8x2 level-1 chunks), best of 3 runs.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <future>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    nlohmann::json settings = loadAsset("settings.json");
    const float vs = settings["world"].value("voxelSize", 0.1f);
    const int levels = settings["world"].value("levels", 6);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    std::vector<dvec2> places = {{-531.5, -387.1}, {272, -976}, {-1268.8, -609.3}};
    if (argc > 1) places = {{atof(argv[1]), atof(argv[2])}};
    // warm hydrology tiles
    for (auto p : places) for (int dz = -700; dz <= 700; dz += 350) for (int dx = -700; dx <= 700; dx += 350) gen.surfaceAt((p.x + dx) / vs, (p.y + dz) / vs);
    double best = 1e30;
    for (int run = 0; run < 7; ++run) {
        auto t0 = std::chrono::steady_clock::now();
        std::vector<std::future<void>> fs;
        for (auto p : places) {
            const auto s = gen.surfaceAt(p.x / vs, p.y / vs);
            const i64 cx = i64(p.x / vs) / 32, cz = i64(p.y / vs) / 32, cy = i64(s.height) / 32;
            for (int lvl = 0; lvl < 2; ++lvl) {
                const int n = lvl == 0 ? 16 : 8, ny = lvl == 0 ? 3 : 2;
                for (int z = 0; z < n; ++z) fs.push_back(std::async(std::launch::async, [&, z, lvl, n, ny, cx, cz, cy] {
                    for (int x = 0; x < n; ++x) for (int y = 0; y < ny; ++y)
                        gen.generate(lvl, i64vec3((cx >> lvl) - n / 2 + x + run * 24, (cy >> lvl) - 1 + y, (cz >> lvl) - n / 2 + z));
                }));
            }
        }
        for (auto& f : fs) f.get();
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    printf("bench best %.0f ms\n", best);
}
