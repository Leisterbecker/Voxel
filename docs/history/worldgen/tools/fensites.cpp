// fensites [windows] [km] [landscape,…|any] [nobog|nofen] : how large and how common fens are (D-G58). For each window of
// km x km: share of the land per kind of mire and the connected fens (fen and alder carr with their variants) by area.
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
#include "world/Hydrology.hpp"
#include "world/WorldGenerator.hpp"
#undef private
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <thread>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const int want = argc > 1 ? atoi(argv[1]) : 8;
    const double km = argc > 2 ? atof(argv[2]) : 4.0;
    const std::string which = argc > 3 ? argv[3] : "fen_land", mode = argc > 4 ? argv[4] : "";
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); }
    auto bj = loadAsset("biomes.json");
    if (mode == "nofen") for (auto& t : bj["landscapes"]["types"]) if (t.contains("effects") && t["effects"].contains("water")) t["effects"]["water"].erase("fen");
    auto wj = loadAsset("worldgen.json");
    if (mode == "nobog") wj["hydrology"].erase("bogs");
    WorldGenerator gen(wj, bj, loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    std::vector<std::string> land; for (const auto& t : bj["landscapes"]["types"]) land.push_back(t["name"]);
    std::vector<std::pair<double, dvec2>> grid;
    for (int j = -90; j <= 90; ++j) for (int i = -90; i <= 90; ++i) grid.push_back({std::hypot(i, j), dvec2(i, j) * 9000.0});
    std::sort(grid.begin(), grid.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<dvec2> at; std::vector<std::string> name;
    for (const auto& [d, p] : grid) {
        if ((int)at.size() >= want) break;
        const auto r = gen.sampleRaw(p.x * 10, p.y * 10, true);
        if (r.planet < 15 || !r.land.n) continue;
        const std::string l = land[r.land.type[0]];
        if (which != "any" && ("," + which + ",").find("," + l + ",") == std::string::npos) continue;
        bool far = true; for (auto q : at) far = far && glm::distance(q, p) > (which == "any" ? 60000 : 25000);
        if (far && (which == "any" || r.land.w[0] > 0.9f)) at.push_back(p), name.push_back(l);
    }
    const double step = 16; const int n = (int)(km * 1000 / step);
    std::atomic<int> k{0}; std::mutex m; std::vector<std::thread> th; std::vector<double> all; std::map<std::string, long> sum; long total = 0;
    for (int t = 0; t < 4; ++t) th.emplace_back([&] { for (int q; (q = k++) < (int)at.size();) {
        std::vector<u8> fen(n * n, 0); std::map<std::string, long> c; long dry = 0; float hum = 0, mean = 0;
        for (int tj = 0; tj < n; tj += 128) for (int ti = 0; ti < n; ti += 128) for (int j = tj; j < std::min(tj + 128, n); ++j) for (int i = ti; i < std::min(ti + 128, n); ++i) {
            const dvec2 p = at[q] + dvec2(i - n / 2, j - n / 2) * step;
            const auto r = gen.sampleRaw(p.x * 10, p.y * 10, true); const auto s = gen.compose(r, p.x * 10, p.y * 10, false);
            const float tm = r.tSea - gen.lapseVox_ * std::max(s.height, 0.0f); mean += tm; hum += r.precip / (20.0f * std::max(tm, 0.0f) + 200.0f);
            int b = s.biome; const auto& B = gen.bogs_; const auto is = [&](int x) { return x >= 0 && (b == x || gen.surface_[b].variantOf == x); };
            const char* kind = nullptr;
            if (is(B.fen)) kind = "fen", fen[i + j * n] = 1; else if (is(B.carr)) kind = "carr", fen[i + j * n] = 1; else if (is(B.reed) || is(B.sedge) || is(B.sawSedge) || is(B.brownMoss) || is(B.moorGrass) || is(B.willow)) kind = "fen", fen[i + j * n] = 1; else if (is(B.raised)) kind = "raised"; else if (is(B.string)) kind = "string"; else if (is(B.palsa)) kind = "palsa";
            else if (gen.rootBiome(b) == gen.wetlandBiome_) kind = "plain"; else if (gen.rootBiome(b) == gen.floodplainBiome_) kind = "floodplain"; else ++dry;
            if (kind) ++c[kind];
        }
        std::vector<double> ha; std::vector<int> stack; double bx = 0, bz = 0;
        for (int s = 0; s < n * n; ++s) if (fen[s]) { int cnt = 0; double sx = 0, sz = 0; stack = {s}; fen[s] = 0;
            while (!stack.empty()) { const int x = stack.back(); stack.pop_back(); ++cnt; const int i = x % n, j = x / n; sx += i, sz += j; const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (auto& e : d) { const int a = i + e[0], b = j + e[1]; if (a >= 0 && b >= 0 && a < n && b < n && fen[a + b * n]) fen[a + b * n] = 0, stack.push_back(a + b * n); } }
            const double A = cnt * step * step / 1e4; if (ha.empty() || A > *std::max_element(ha.begin(), ha.end())) bx = at[q].x + (sx / cnt - n / 2) * step, bz = at[q].y + (sz / cnt - n / 2) * step; ha.push_back(A); }
        std::sort(ha.rbegin(), ha.rend());
        std::lock_guard g(m); printf("%-18s %8.0f %8.0f  T %5.1f hum %4.2f |", name[q].c_str(), at[q].x, at[q].y, mean / (n * n), hum / (n * n));
        for (auto& [a, v] : c) printf(" %s %.1f%%", a.c_str(), 100.0 * v / (n * n)), sum[a] += v; total += n * n;
        printf(" | %zu fens, ha:", ha.size()); for (size_t i = 0; i < std::min<size_t>(ha.size(), 6); ++i) printf(" %.1f", ha[i]); if (!ha.empty()) printf(" @%.0f,%.0f", bx, bz);
        printf("\n"); fflush(stdout); all.insert(all.end(), ha.begin(), ha.end()); } });
    for (auto& t : th) t.join();
    std::sort(all.rbegin(), all.rend()); printf("TOTAL"); for (auto& [a, v] : sum) printf(" %s %.2f%%", a.c_str(), 100.0 * v / total);
    int b[5] = {}; for (double a : all) ++b[a < 1 ? 0 : a < 5 ? 1 : a < 20 ? 2 : a < 100 ? 3 : 4];
    printf("\nfens %zu: <1 ha %d, 1-5 %d, 5-20 %d, 20-100 %d, >100 %d; largest %.1f median %.2f ha\n", all.size(), b[0], b[1], b[2], b[3], b[4], all.empty() ? 0 : all[0], all.empty() ? 0 : all[all.size() / 2]);
}
