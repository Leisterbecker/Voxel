// baseshade outdir halfM px name cx cz [name cx cz ...] : like hillshade, but only the base terrain before the hydrology
// (coasts, fjords, islands, mountains; no rivers), so 30 km take a second instead of minutes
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
#define private public // baseHeight, landforms
#include "world/WorldGenerator.hpp"
#undef private
#include <cstdio>
#include <thread>
#include <atomic>
#include <algorithm>
#include <cmath>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); st.load(j, mats, 6, 0.1f); }
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double H = atof(argv[2]); const int n = atoi(argv[3]);
  for (int a = 4; a + 2 < argc; a += 3) { const double cx = atof(argv[a + 1]), cz = atof(argv[a + 2]); const std::string out = std::string(argv[1]) + "/" + argv[a] + ".ppm";
    std::vector<float> h((n + 1) * (n + 1)); std::vector<u8> w((n + 1) * (n + 1)); const double s = 2 * H / n;
    std::atomic<int> row{0}; std::vector<std::thread> t;
    for (int k = 0; k < 4; ++k) t.emplace_back([&] { for (int j; (j = row++) <= n;) for (int i = 0; i <= n; ++i) {
        const double x = (cx - H + i * s) * 10, z = (cz - H + j * s) * 10; const auto r = gen.sampleRaw(x, z, false); float mm; const float b = (gen.landforms(x, z, gen.baseHeight(r, mm), r) - gen.seaLevel_) * 0.1f;
        h[i + j * (n + 1)] = b; w[i + j * (n + 1)] = b < 0; } });
    for (auto& x : t) x.join();
    FILE* f = fopen(out.c_str(), "wb"); fprintf(f, "P6 %d %d 255\n", n, n); double sum = 0; size_t steep = 0;
    for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
        const float dx = (h[i + 1 + j * (n + 1)] - h[i + j * (n + 1)]) / s, dz = (h[i + (j + 1) * (n + 1)] - h[i + j * (n + 1)]) / s;
        const vec3 nn = glm::normalize(vec3(-dx, 1, -dz)); float l = std::max(0.f, glm::dot(nn, glm::normalize(vec3(-1, 1.4f, -.6f)))); sum += std::hypot(dx, dz); steep += std::hypot(dx, dz) > 1.5;
        u8 c[3] = {u8(l * 235), u8(l * 235), u8(l * 225)}; const float e = h[i + j * (n + 1)];
        if (e < 0) { const float d = std::exp(e / 60.0f); c[0] = u8(20 + 70 * d), c[1] = u8(50 + 120 * d), c[2] = u8(110 + 100 * d); }
        else { const float t = std::min(e / 1200.0f, 1.0f); c[0] = u8(c[0] * (0.62f + 0.3f * t)), c[1] = u8(c[1] * (0.85f - 0.05f * t)), c[2] = u8(c[2] * (0.5f + 0.35f * t)); }
        fwrite(c, 1, 3, f); }
    fclose(f); const auto mm = std::minmax_element(h.begin(), h.end()); printf("%-10s heights %.0f..%.0f m, mean slope %.3f, steeper than 1.5: %.2f %%\n", argv[a], *mm.first, *mm.second, sum / n / n, 100.0 * steep / n / n); fflush(stdout); }
}
