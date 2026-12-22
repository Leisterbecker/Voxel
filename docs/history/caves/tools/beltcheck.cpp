// Climate and lava belt (D-H8, D-H9): which underground biomes occur per climate and depth, how the belt undulates, and
// whether its crust is closed except at the cold windows.
// Usage: beltcheck climates            shares of the biomes above the belt, for places in every climate of the planet
//        beltcheck belt [x z km]       depth of the belt along 60 km, biomes in it
//        beltcheck crust [x z m] [n]   flood fill of cave air through the crust around the nearest window and beside it
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Planet.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "climates";
    const double X = argc > 3 ? atof(argv[2]) : 0, Z = argc > 3 ? atof(argv[3]) : 0;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const auto& ug = gen.undergroundBiomes();
    if (mode == "climates") {
        std::map<int, std::vector<dvec2>> places;
        std::mt19937 rng(5);
        std::uniform_real_distribution<double> U(-2400e4, 2400e4); // voxels: +-2400 km
        for (int i = 0; i < 60000; ++i) {
            const dvec2 p(U(rng), U(rng));
            const int c = gen.climateClassAt(p.x, p.y);
            if (c >= 0 && places[c].size() < 3) places[c].push_back(p);
        }
        std::vector<std::pair<int, dvec2>> jobs;
        for (auto& [c, l] : places) for (auto& p : l) jobs.push_back({c, p});
        std::map<int, std::array<std::vector<int>, 2>> hist;
        std::mutex mu; std::atomic<size_t> next{0};
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < jobs.size();) {
            const auto [c, p] = jobs[k];
            std::array<std::vector<int>, 2> h; for (auto& v : h) v.assign(ug.size(), 0);
            std::mt19937 r(k); std::uniform_real_distribution<double> V(-6000, 6000);
            for (int i = 0; i < 300; ++i) {
                const double x = p.x + V(r), z = p.y + V(r); const float top = gen.surfaceAt(x, z).height;
                for (int d : {80, 200, 400, 700, 1000}) { const int b = gen.undergroundBiomeAt(dvec3(x, top - d, z)); if (b >= 0) ++h[d > 600][b]; }
            }
            std::lock_guard l(mu);
            auto& o = hist[c]; for (int i = 0; i < 2; ++i) { o[i].resize(ug.size()); for (size_t b = 0; b < ug.size(); ++b) o[i][b] += h[i][b]; }
        } });
        for (auto& t : pool) t.join();
        for (auto& [c, h] : hist) for (int i = 0; i < 2; ++i) {
            int sum = 0; for (int v : h[i]) sum += v;
            std::vector<std::pair<int, size_t>> l; for (size_t b = 0; b < ug.size(); ++b) if (h[i][b]) l.push_back({h[i][b], b});
            std::sort(l.rbegin(), l.rend());
            printf("%-20s %s ", i ? "" : PlanetMap::climateClassName(c), i ? "70-100 m:" : "  8-40 m:");
            for (auto& [n, b] : l) printf(" %s %.0f", ug[b].name.c_str(), 100.0 * n / std::max(sum, 1));
            printf("   (z.B. --pos %.0f,0,%.0f)\n", places[c][0].x * .1, places[c][0].y * .1);
        }
    } else if (mode == "belt") {
        float lo = 1e9f, hi = 0;
        for (int i = 0; i < 60; ++i) {
            const double x = X * 1e4 + (i - 30) * 1e4, z = Z * 1e4;
            const vec2 b = gen.beltAt(x, z); lo = std::min(lo, b.x), hi = std::max(hi, b.x);
            printf("%4d km  top %4.0f m, thickness %3.0f m  %s\n", int(X) + i - 30, b.x, b.y, std::string(size_t(b.x / 10), '.').append(size_t(b.y / 10), '#').c_str());
        }
        printf("top %.0f..%.0f m\n", lo, hi);
        std::map<std::string, int> h; std::mt19937 r(3); std::uniform_real_distribution<double> V(-30000, 30000); int n = 0;
        for (int i = 0; i < 3000; ++i) { const double x = X * 1e4 + V(r), z = Z * 1e4 + V(r); const vec2 b = gen.beltAt(x, z);
            const int k = gen.undergroundBiomeAt(dvec3(x, gen.surfaceAt(x, z).height - 10 * (b.x + b.y * 0.5), z)); if (k >= 0) ++h[ug[k].name], ++n; }
        for (auto& [k, v] : h) printf("  belt: %-16s %4.1f %%\n", k.c_str(), 100.0 * v / n);
    } else {
        // Air columns through the crust: samples a slab between belt and under layer.
        std::vector<const CaveForm*> fs; gen.windowsNear(dvec3(X * 10 - 40000, -1e6, Z * 10 - 40000), dvec3(X * 10 + 40000, 1e6, Z * 10 + 40000), fs);
        printf("%zu windows within 4 km\n", fs.size());
        std::sort(fs.begin(), fs.end(), [&](auto* a, auto* b) { return glm::length(dvec2(a->origin.x - X * 10, a->origin.z - Z * 10)) < glm::length(dvec2(b->origin.x - X * 10, b->origin.z - Z * 10)); });
        for (size_t k = 0; k < std::min<size_t>(fs.size(), 3); ++k) {
            const CaveForm& f = *fs[k];
            printf("window %.0f %.0f %.0f  height %.0f m radius %.1f m  top node %.1f %.1f %.1f\n", f.origin.x * .1, f.origin.y * .1, f.origin.z * .1, f.h * .1, f.w * .1, f.to.x * .1, f.to.y * .1, f.to.z * .1);
        }
        for (int pass = 0; pass < 2; ++pass) {
            const dvec3 c = pass ? dvec3(X * 10 + 3000, 0, Z * 10) : fs.empty() ? dvec3(X * 10, 0, Z * 10) : fs[0]->origin;
            long o = 0, r = 0, liquid = 0, air = 0; const int R = pass ? 1500 : 600;
            for (int z = -R; z <= R; z += 25) {
                std::vector<double> x, y, zz; std::vector<float> h; std::vector<u8> b;
                for (int i = -R; i <= R; i += 25) { const double px = c.x + i, pz = c.z + z; const auto cl = gen.climateAt(px, pz); const vec2 t = gen.beltAt(px, pz);
                    for (int s = 0; s < 14; ++s) { const double d = s < 4 ? t.x + t.y + 13 + s : t.x + t.y * (s - 4) / 10.0; x.push_back(px), y.push_back(cl.height - d * 10), zz.push_back(pz), h.push_back(cl.height), b.push_back(u8(cl.surfaceBiome)); } }
                std::vector<CaveSample> out(x.size()); gen.sampleCaves(int(x.size()), x.data(), y.data(), zz.data(), h.data(), b.data(), out.data());
                for (size_t i = 0; i < out.size(); ++i) { const bool a = out[i].state != CaveSample::ROCK;
                    if (i % 14 < 4) (a ? o : r)++; else if (out[i].state == CaveSample::LIQUID) ++liquid; else if (a) ++air; }
            }
            printf("%s: crust open at %ld of %ld points; belt air %ld, lava %ld\n", pass ? "beside" : "window", o, o + r, air, liquid);
        }
    }
}
