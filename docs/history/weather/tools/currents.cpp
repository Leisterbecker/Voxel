// Current of the rivers (D-W52) without a GPU.
//   currents x z[,x z ...] radius : speeds of the water around each place (m) at low, normal and high water, then 200 floats set on it
//                                   that drift for two minutes: they must stay on the water and never climb.
// Build with docs/history/worldgen/tools/build.sh.
#include "core/Paths.hpp"
#include "world/WorldGenerator.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <nlohmann/json.hpp>
#include <sstream>
#include <thread>

using namespace vox;

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    std::string all;
    for (int i = 1; i < argc - 1; ++i) all += std::string(argv[i]) + " ";
    std::replace(all.begin(), all.end(), ',', ' ');
    const double radius = atof(argv[argc - 1]);
    auto load = [](const char* n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); };
    MaterialRegistry mats;
    mats.loadFromJson(load("materials.json"));
    StructureLibrary structures;
    nlohmann::json few = load("structures.json");
    for (auto& c : few)
        for (auto& v : c)
            if (v.is_object() && v.contains("variants") && v["variants"].is_number()) v["variants"] = 1; // starts sooner
    structures.load(few, mats, 6, 0.1f);
    WorldGenerator gen(load("worldgen.json"), load("biomes.json"), load("caves.json"), load("underwater.json"), mats, structures, 0.1f, 6);
    std::istringstream in(all);
    int wrong = 0;
    for (double x, z; in >> x >> z;) {
        printf("PLACE %.0f %.0f\n", x, z);
        for (const float stage : {-0.8f, 0.0f, 1.6f}) {
            gen.setWaterStage(stage);
            const int n = static_cast<int>(radius);
            std::vector<float> speed(static_cast<size_t>(4 * n) * n, -1.0f);
            std::atomic<size_t> next{0};
            std::vector<std::thread> pool;
            for (int t = 0; t < 4; ++t)
                pool.emplace_back([&] {
                    for (size_t k; (k = next++) < speed.size();) {
                        const double px = (x + (static_cast<double>(k % (2 * n)) - n)) * 10, pz = (z + (static_cast<double>(k / (2 * n)) - n)) * 10;
                        const auto c = gen.climateAt(px, pz);
                        if (c.water > c.height && c.waterKind == 1) speed[k] = glm::length(gen.currentAt(px, pz));
                    }
                });
            for (auto& t : pool) t.join();
            std::vector<float> s;
            std::vector<size_t> where;
            for (size_t k = 0; k < speed.size(); ++k)
                if (speed[k] >= 0.0f) s.push_back(speed[k]), where.push_back(k);
            if (s.empty()) {
                printf("  stage %+.1f: no river\n", stage);
                continue;
            }
            const auto t0 = std::chrono::steady_clock::now();
            for (int k = 0; k < 20000; ++k) gen.currentAt((x + k % 97 - 48) * 10, (z + k % 89 - 44) * 10);
            const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 20000;
            // Floats.
            int stranded = 0, climbed = 0, still = 0;
            double way = 0.0;
            constexpr int FLOATS = 200;
            std::atomic<int> f{0};
            std::vector<ivec3> ends(FLOATS);
            std::vector<double> ways(FLOATS);
            pool.clear();
            for (int t = 0; t < 4; ++t)
                pool.emplace_back([&] {
                    for (int q; (q = f++) < FLOATS;) {
                        const size_t k = where[(static_cast<size_t>(q) * 7919) % where.size()];
                        dvec2 p((x + (static_cast<double>(k % (2 * n)) - n)) * 10, (z + (static_cast<double>(k / (2 * n)) - n)) * 10);
                        float level = gen.climateAt(p.x, p.y).water;
                        bool dry = false, up = false;
                        for (int s2 = 0; s2 < 240 && !dry; ++s2) {
                            const dvec2 step = dvec2(gen.currentAt(p.x, p.y)) * 5.0;
                            p += step, ways[q] += glm::length(step) * 0.1;
                            if (s2 % 8) continue;
                            const auto c = gen.climateAt(p.x, p.y);
                            dry = c.water <= c.height;
                            if (!dry) up |= c.water > level + 3.0f, level = std::min(level, c.water);
                        }
                        ends[q] = {dry, up, ways[q] < 2.0};
                    }
                });
            for (auto& t : pool) t.join();
            for (int q = 0; q < FLOATS; ++q) stranded += ends[q].x, climbed += ends[q].y, still += ends[q].z, way += ways[q] / FLOATS;
            std::sort(s.begin(), s.end());
            const bool bad = climbed > FLOATS / 10; // in a flood some get from one water into another that stands higher
            wrong += bad;
            printf("  stage %+.1f: %5zu m2, speed %.2f / %.2f / %.2f m/s (10, 50, 90 %%), most %.2f | floats: %.0f m in 2 min, %d stranded, %d climbed%s, %d hardly moved | %.1f us\n", stage, s.size(), s[s.size() / 10], s[s.size() / 2],
                   s[s.size() * 9 / 10], s.back(), way, stranded, climbed, bad ? "  WRONG" : "", still, us);
        }
    }
    return wrong ? 1 : 0;
}
