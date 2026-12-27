// slopeview outdir halfM px name cx cz ... : shaded relief with the place on the hill (D-G50: red crest, blue foot) and beside it
// the micro-biomes (their map colours); prints the share of each biome. Seconds per place, builds the hydrology tiles it needs.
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
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); }
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const std::string dir = argv[1]; const double H = atof(argv[2]); const int n = atoi(argv[3]);
    for (int a = 4; a + 2 < argc; a += 3) {
        const double cx = atof(argv[a + 1]), cz = atof(argv[a + 2]), s = 2 * H / n;
        struct Px { float h, pos; int biome; bool water; }; std::vector<Px> p((n + 1) * (n + 1));
        std::atomic<int> row{0}; std::vector<std::thread> th;
        for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (int j; (j = row++) <= n;) for (int i = 0; i <= n; ++i) {
            const double x = (cx - H + i * s) * 10, z = (cz - H + j * s) * 10; const auto r = gen.sampleRaw(x, z, true); const auto c = gen.compose(r, x, z, false);
            p[i + j * (n + 1)] = {c.height * 0.1f, c.position, c.biome, c.water > c.height}; } });
        for (auto& t : th) t.join();
        FILE* f = fopen((dir + "/" + argv[a] + ".ppm").c_str(), "wb"); fprintf(f, "P6\n%d %d\n255\n", 2 * n, n); std::map<std::string, int> count;
        for (int j = 0; j < n; ++j) for (int side = 0; side < 2; ++side) for (int i = 0; i < n; ++i) { const int k = i + j * (n + 1); const Px& q = p[k];
            const float dx = (p[k + 1].h - q.h) / s, dz = (p[k + n + 1].h - q.h) / s; const glm::vec3 N = glm::normalize(glm::vec3(-dx * 1.5f, 1, -dz * 1.5f)); const float l = std::clamp(glm::dot(N, glm::normalize(glm::vec3(-.6f, .7f, -.5f))) * .95f + .1f, 0.f, 1.f);
            glm::vec3 c = side ? glm::pow(gen.surface_[q.biome].mapColor, glm::vec3(1.0f)) : q.pos > 0 ? glm::mix(glm::vec3(.8f), glm::vec3(.95f, .3f, .2f), q.pos) : glm::mix(glm::vec3(.8f), glm::vec3(.15f, .4f, .95f), -q.pos);
            if (q.water) c = glm::vec3(.1f, .2f, .5f); if (side) ++count[gen.surface_[q.biome].name];
            for (int e = 0; e < 3; ++e) fputc((int)std::clamp(255 * l * c[e] * 1.15f, 0.f, 255.f), f); }
        fclose(f); std::vector<std::pair<int, std::string>> v; for (auto& [b, c] : count) v.push_back({-c, b}); std::sort(v.begin(), v.end());
        printf("%s:", argv[a]); for (auto& [c, b] : v) if (-c > n * n / 500) printf(" %s %.1f%%", b.c_str(), -100.0 * c / n / n); printf("\n"); fflush(stdout);
    }
}
