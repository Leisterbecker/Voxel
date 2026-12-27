// formview outdir halfM px kind name cx cz ... : shaded relief of one form alone on a flat plain, seconds: dry (badlands), lava, great (volcanoes, D-G49), insel (inselbergs, D-G54)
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
    
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); } // only the names matter
    const auto bj = loadAsset("biomes.json");
    WorldGenerator gen(loadAsset("worldgen.json"), bj, loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);

    const std::string dir = argv[1], kind = argv[4]; const double H = atof(argv[2]); const int n = atoi(argv[3]);
    for (int a = 5; a + 2 < argc; a += 3) {
        const double cx = atof(argv[a + 1]), cz = atof(argv[a + 2]), s = 2 * H / n;
        std::vector<float> h((n + 1) * (n + 1)); std::vector<int> c(h.size());
        std::atomic<int> row{0}; std::vector<std::thread> th;
        for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (int j; (j = row++) <= n;) for (int i = 0; i <= n; ++i) {
            const double x = (cx - H + i * s) * 10, z = (cz - H + j * s) * 10; const int k = i + j * (n + 1);
            if (kind == "great") { h[k] = gen.greatVolcanoHeight(x, z, 0, 0) * 0.1f; continue; }
            auto r = gen.sampleRaw(x, z, false); float m; const float g = gen.baseHeight(r, m);
            if (kind == "insel") { const auto b = gen.inselbergAt(r, x, z); h[k] = b.height; c[k] = b.height > 0.35f ? std::array<int, 5>{0, 1, 3, 7, 8}[(int)gen.inselbergFace(b, x, z)] : b.q < 1.17f ? 5 : 0; continue; }
            if (kind == "dry") { WorldGenerator::DryPart p; h[k] = gen.dryForm(r, x, z, g, 1e9f, p) * 0.1f; c[k] = (int)p; }
            else { const auto l = gen.lavaAt(r, x, z); h[k] = l.height; const int b = gen.volcanicBiome(r, x, z); c[k] = b < 0 ? 0 : b == gen.volcanic_.fresh ? 7 : b == gen.volcanic_.smooth ? 8 : b == gen.volcanic_.old ? 9 : b == gen.volcanic_.ash ? 10 : 11; }
        } });
        for (auto& t : th) t.join();
        static const float col[12][3] = {{.62f,.72f,.5f},{.85f,.72f,.58f},{.95f,.9f,.75f},{.9f,.6f,.6f},{.95f,.55f,.35f},{.7f,.75f,.45f},{1,1,1},{.38f,.36f,.38f},{.52f,.5f,.55f},{.5f,.55f,.42f},{.6f,.55f,.5f},{.65f,.38f,.32f}};
        FILE* f = fopen((dir + "/" + argv[a] + ".ppm").c_str(), "wb"); fprintf(f, "P6\n%d %d\n255\n", n, n); float top = 0; double sl = 0;
        for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) { const int k = i + j * (n + 1); const float dx = (h[k + 1] - h[k]) / s, dz = (h[k + n + 1] - h[k]) / s; top = std::max(top, h[k]); sl += std::hypot(dx, dz);
            const glm::vec3 N = glm::normalize(glm::vec3(-dx, 1, -dz)); const float l = std::clamp(glm::dot(N, glm::normalize(glm::vec3(-.6f, .7f, -.5f))) * .95f + .1f, 0.f, 1.f); u8 p[3]; for (int q = 0; q < 3; ++q) p[q] = (u8)(255 * l * col[kind == "great" ? 0 : c[k]][q]); fwrite(p, 1, 3, f); }
        fclose(f); printf("%s top %.0f m, mean slope %.2f\n", argv[a], top, sl / n / n);
    }
}
