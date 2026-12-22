// hillshade outdir halfM px name cx cz [name cx cz ...] : hillshade of real terrain heights, rivers blue
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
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
        auto a = gen.surfaceAt((cx - H + i * s) * 10, (cz - H + j * s) * 10); h[i + j * (n + 1)] = a.height * 0.1f; w[i + j * (n + 1)] = a.water > a.height ? 2 : a.river > 0.05f; } });
    for (auto& x : t) x.join();
    FILE* f = fopen(out.c_str(), "wb"); fprintf(f, "P6 %d %d 255\n", n, n); double sum = 0; size_t steep = 0;
    for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
        const float dx = (h[i + 1 + j * (n + 1)] - h[i + j * (n + 1)]) / s, dz = (h[i + (j + 1) * (n + 1)] - h[i + j * (n + 1)]) / s;
        const vec3 nn = glm::normalize(vec3(-dx, 1, -dz)); float l = std::max(0.f, glm::dot(nn, glm::normalize(vec3(-1, 1.4f, -.6f)))); sum += std::hypot(dx, dz); steep += std::hypot(dx, dz) > 1.5;
        u8 c[3] = {u8(l * 235), u8(l * 235), u8(l * 225)}; const int q = w[i + j * (n + 1)]; if (q == 2) c[0] = 40, c[1] = 90, c[2] = 220; else if (q == 1) c[0] = c[0] * .7, c[1] = c[1] * .85;
        fwrite(c, 1, 3, f); }
    fclose(f); const auto mm = std::minmax_element(h.begin(), h.end()); printf("%-10s heights %.0f..%.0f m, mean slope %.3f, steeper than 1.5: %.2f %%\n", argv[a], *mm.first, *mm.second, sum / n / n, 100.0 * steep / n / n); fflush(stdout); }
}
