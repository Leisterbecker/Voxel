// patchsites radiusM x z [x z ...] : for every micro-biome around these places the spot lying deepest inside of it, with ground height
// and the direction its slope faces (yaw to look down the slope). Real hydrology, about a second per tile of 2 km.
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

    const double R = atof(argv[1]); constexpr double S = 25.0; const int n = static_cast<int>(2 * R / S);
    struct Best { int same = 0; double x = 0, z = 0; float h = 0, pos = 0, yaw = 0, slope = 0; int cells = 0; }; std::map<std::string, Best> best;
    for (int a = 2; a + 1 < argc; a += 2) {
        const double cx = atof(argv[a]), cz = atof(argv[a + 1]); struct Px { int b; float h, pos; vec2 g; }; std::vector<Px> p(n * n);
        std::atomic<int> row{0}; std::vector<std::thread> th;
        for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (int j; (j = row++) < n;) for (int i = 0; i < n; ++i) { const double x = (cx - R + i * S) * 10, z = (cz - R + j * S) * 10; const auto r = gen.sampleRaw(x, z, true); const auto c = gen.compose(r, x, z, false); p[i + j * n] = {c.biome, c.height * 0.1f, c.position, c.gradient}; } });
        for (auto& t : th) t.join();
        for (int j = 2; j < n - 2; ++j) for (int i = 2; i < n - 2; ++i) { const Px& q = p[i + j * n]; if (gen.surface_[q.b].parent < 0) continue; int same = 0; for (int dj = -2; dj <= 2; ++dj) for (int di = -2; di <= 2; ++di) same += p[i + di + (j + dj) * n].b == q.b;
            Best& e = best[gen.surface_[gen.rootBiome(q.b)].name + "/" + gen.surface_[q.b].name]; ++e.cells; if (same <= e.same) continue; e.same = same, e.x = cx - R + i * S, e.z = cz - R + j * S, e.h = q.h, e.pos = q.pos, e.slope = glm::length(q.g), e.yaw = std::fmod(std::atan2(-q.g.x, q.g.y) * 57.2958f + 360.0f, 360.0f); }
    }
    for (auto& [name, e] : best) printf("%-36s %2d/25 of %5d  at %.0f %.0f  h %.0f  pos %+.2f  slope %.2f  downhill yaw %.0f\n", name.c_str(), e.same, e.cells, e.x, e.z, e.h, e.pos, e.slope, e.yaw);
}
