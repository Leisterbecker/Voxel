// One hash per place and level over the voxels around it (16 places x 4 levels, 97 000 chunks, about 6 minutes on 4 cores).
// Proves that a change of the generator leaves the world as it was: build it once against main and once against the branch
// (docs/history/worldgen/tools/build.sh takes the build folder as its third argument) and compare the lines "H ...".
#include "core/Paths.hpp"
#include "world/WorldGenerator.hpp"
#include <atomic>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <thread>
using namespace vox;
int main() {
    auto load = [](const char* n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); };
    MaterialRegistry mats; mats.loadFromJson(load("materials.json"));
    StructureLibrary st; st.load(load("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(load("worldgen.json"), load("biomes.json"), load("caves.json"), load("underwater.json"), mats, st, 0.1f, 6);
    const double P[][2] = {{0, 0}, {-100, -644}, {-1912, 220}, {-1988, -20}, {2384, -2374}, {650, -315}, {-636, -1360}, {131, 2041}, {14900, 9000}, {44000, 418000}, {116.9, 1858.8}, {-147, -225}, {94000, 496720}, {316850, 592080}, {25850, -198570}, {14740, 9000}};
    for (const auto& p : P) for (int l : {0, 1, 2, 4}) {
        const int R = 6, H = 4; const double s = 32.0 * (1 << l);
        const i64vec3 mid(i64(std::floor(p[0] * 10 / s)), i64(std::floor(gen.surfaceAt(p[0] * 10, p[1] * 10).height / s)), i64(std::floor(p[1] * 10 / s)));
        std::vector<u64> h(13 * 13 * 9); std::atomic<size_t> next{0}; std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < h.size();) {
            const auto r = gen.generate(l, mid + i64vec3(int(k % 13) - R, int(k / 169) - H, int(k / 13 % 13) - R)); u64 v = 1469598103934665603ull;
            for (int q = 0; q < CHUNK_VOLUME; ++q) v = (v ^ (r.chunk ? r.chunk->get(q % 32, q / 32 % 32, q / 1024) : r.uniform)) * 1099511628211ull; h[k] = v; } });
        for (auto& t : pool) t.join();
        u64 all = 7; for (u64 v : h) all = all * 1000003 ^ v;
        printf("H %.0f %.0f level %d %016llx\n", p[0], p[1], l, (unsigned long long)all);
    }
}
