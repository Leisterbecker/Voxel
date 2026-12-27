// Are shapes cut at chunk borders? Counts rock/air and visible material changes between neighbouring voxels across chunk
// borders and across the middle of the same chunks, 20..400 m deep. Both must agree within noise; also generates every
// chunk twice in different order and compares.
// Usage: seamcheck [x z = 0 0 m] [chunks per side = 14] [y m ...: around these heights instead of 25, 90, 200, 360 m below the surface]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const double X = argc > 2 ? atof(argv[1]) * 10 : 0, Z = argc > 2 ? atof(argv[2]) * 10 : 0;
    const int n = argc > 3 ? atoi(argv[3]) : 14;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const float top = gen.surfaceAt(X, Z).height;
    long border[3] = {}, middle[3] = {}, colB[3] = {}, colM[3] = {};
    long differ = 0, total = 0;
    std::vector<double> heights;
    for (int i = 4; i < argc; ++i) heights.push_back(atof(argv[i]) * 10);
    if (heights.empty()) for (int depth : {250, 900, 2000, 3600}) heights.push_back(top - depth);
    for (const double y0 : heights) {
        const i64vec3 c0(i64(X) / 32, i64(y0) / 32 - 3, i64(Z) / 32);
        const int h = 6;
        std::vector<WorldGenerator::Result> a(n * n * h), b(n * n * h);
        auto fill = [&](std::vector<WorldGenerator::Result>& v, bool back) {
            std::atomic<int> next{0};
            std::vector<std::thread> p;
            for (int t = 0; t < 4; ++t) p.emplace_back([&] { for (int i; (i = next++) < int(v.size());) { const int k = back ? int(v.size()) - 1 - i : i; v[k] = gen.generate(0, c0 + i64vec3(k % n, k / (n * n), k / n % n)); } });
            for (auto& t : p) t.join();
        };
        fill(a, false), fill(b, true);
        auto at = [&](const std::vector<WorldGenerator::Result>& v, ivec3 q) {
            const auto& r = v[(q.x >> 5) + (q.z >> 5) * n + (q.y >> 5) * n * n];
            return r.chunk ? r.chunk->get(q.x & 31, q.y & 31, q.z & 31) : r.uniform;
        };
        const ivec3 size(n * 32, h * 32, n * 32);
        auto visible = [&](ivec3 q) {
            for (int k = 0; k < 3; ++k) for (int s = -1; s <= 1; s += 2) {
                ivec3 o = q; o[k] += s;
                if (o[k] >= 0 && o[k] < size[k] && at(a, o) == AIR) return true;
            }
            return false;
        };
        for (int z = 0; z < size.z; ++z) for (int y = 0; y < size.y; ++y) for (int x = 0; x < size.x; ++x) {
            const ivec3 q(x, y, z);
            const MaterialId m = at(a, q);
            ++total, differ += m != at(b, q);
            for (int k = 0; k < 3; ++k) {
                const int e = q[k] & 31;
                if ((e != 0 && e != 16) || q[k] == 0) continue;
                ivec3 o = q; --o[k];
                const MaterialId w = at(a, o);
                (e ? middle : border)[k] += (m == AIR) != (w == AIR);
                (e ? colM : colB)[k] += m != w && m != AIR && w != AIR && visible(q) && visible(o);
            }
        }
    }
    const double scale = double(n - 1) / n, scaleY = 5.0 / 6.0; // one border plane fewer than middle planes
    for (int k = 0; k < 3; ++k) printf("%c  rock/air: border %ld, middle %.0f (%.3f)   visible colour changes: border %ld, middle %.0f\n", "xyz"[k], border[k], middle[k] * (k == 1 ? scaleY : scale), border[k] / (middle[k] * (k == 1 ? scaleY : scale)), colB[k], colM[k] * (k == 1 ? scaleY : scale));
    printf("same chunk twice: %ld of %ld voxels differ\n", differ, total);
}
