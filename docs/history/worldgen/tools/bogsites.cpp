// bogsites [n] : places of every kind of mire (D-G48) in the landscapes made for them, n sites per landscape (default 2)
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
    const int want = argc > 1 ? atoi(argv[1]) : 2;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); } // only the names matter
    const auto bj = loadAsset("biomes.json");
    WorldGenerator gen(loadAsset("worldgen.json"), bj, loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    std::vector<std::string> land; for (const auto& t : bj["landscapes"]["types"]) land.push_back(t["name"]);
    std::map<std::string, std::vector<dvec2>> sites; // m
    std::vector<std::pair<double, dvec2>> grid;
    for (int j = -110; j <= 110; ++j) for (int i = -110; i <= 110; ++i) grid.push_back({std::hypot(i, j), dvec2(i, j) * 9000.0});
    std::sort(grid.begin(), grid.end(), [](auto& a, auto& b) { return a.first < b.first; });
    int meadow = -1; for (size_t i = 0; i < gen.surface_.size(); ++i) if (gen.surface_[i].name == "meadow") meadow = static_cast<int>(i);
    for (const auto& [d, p] : grid) {
        const auto r = gen.sampleRaw(p.x * 10, p.y * 10, true);
        if (r.planet < 30 || !r.land.n) continue;
        const std::string l = land[r.land.type[0]];
        for (const char* n : {"fen_land", "raised_moor_land", "aapa_land", "palsa_land"}) if (l == n && r.land.n == 1 && (int)sites[n].size() < want) { bool far = true; for (auto q : sites[n]) far = far && glm::distance(q, p) > 40000; if (far) sites[n].push_back(p); }
        if ((int)sites["blanket"].size() < want && gen.surface_[gen.zoneSwap(meadow, r, r.planet, 0)].name == "blanket_bog") sites["blanket"].push_back(p);
    }
    std::vector<std::pair<std::string, dvec2>> todo; for (auto& [n, v] : sites) for (auto p : v) todo.push_back({n, p});
    std::atomic<int> k{0}; std::mutex m; std::vector<std::thread> th;
    for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (int q; (q = k++) < (int)todo.size();) {
        std::map<int, std::pair<int, dvec2>> c; int pools = 0;
        for (int j = 0; j < 70; ++j) for (int i = 0; i < 70; ++i) { const dvec2 p = todo[q].second + dvec2(i, j) * 31.0; const auto r = gen.sampleRaw(p.x * 10, p.y * 10, true); const auto s = gen.compose(r, p.x * 10, p.y * 10, false); pools += s.waterKind == 2; auto& e = c[s.biome]; if (!e.first++ || (i * 7 + j * 3) % 11 == 0) e.second = p; }
        std::lock_guard g(m); printf("%-17s %8.0f %8.0f  pools %d :", todo[q].first.c_str(), todo[q].second.x, todo[q].second.y, pools);
        for (auto& [b, v] : c) if (gen.surface_[b].name.find("bog") != std::string::npos || gen.rootBiome(b) == gen.wetlandBiome_ || gen.surface_[b].name == "peat_gully") printf(" %s %d @%.0f,%.0f", gen.surface_[b].name.c_str(), v.first, v.second.x, v.second.y);
        printf("\n"); fflush(stdout); } });
    for (auto& t : th) t.join();
}
