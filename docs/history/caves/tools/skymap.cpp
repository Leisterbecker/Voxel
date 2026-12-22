// Glowing skies of large halls (D-H7) seen from below: walks up from the middle height of the hall to the ceiling and draws
// what glows there. Prints the share of glowing ceiling per level, writes one image per hall.
// Usage: skymap outdir [x z = 0 0 m] [half size m = 500] [halls = 8] [level = 1]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <thread>
#include <atomic>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, half = (argc > 4 ? atof(argv[4]) : 500) * 10;
    const int halls = argc > 5 ? atoi(argv[5]) : 8, level = argc > 6 ? atoi(argv[6]) : 1, step = 1 << level;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double top = gen.surfaceAt(X, Z).height;
    std::vector<const CaveForm*> all, pick;
    gen.formsNear(dvec3(X - half, top - 4200, Z - half), dvec3(X + half, top, Z + half), all);
    std::map<const CaveSky*, int> seen;
    for (const CaveForm* f : all) if (f->sky && seen[f->sky]++ < (halls + 4) / 5 && int(pick.size()) < halls) pick.push_back(f);
    std::vector<std::string> lines(pick.size());
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        for (size_t k; (k = next++) < pick.size();) {
            const CaveForm& f = *pick[k];
            std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> cache;
            auto at = [&](i64 x, i64 y, i64 z) { // level voxels
                const std::tuple key{x >> 5, y >> 5, z >> 5};
                auto it = cache.find(key);
                if (it == cache.end()) it = cache.emplace(key, gen.generate(level, {x >> 5, y >> 5, z >> 5})).first;
                return it->second.chunk ? it->second.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : it->second.uniform;
            };
            const i64 x0 = i64(f.lo.x) >> level, z0 = i64(f.lo.z) >> level, y0 = i64(f.origin.y + 0.4 * f.h) >> level, y1 = i64(f.hi.y + 30) >> level;
            const int n = int((f.hi.x - f.lo.x) / step);
            std::vector<unsigned char> img(size_t(n) * n * 3);
            long ceiling = 0, glow = 0, wide = 0;
            for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
                i64 y = y0;
                if (at(x0 + i, y, z0 + j) != AIR) continue;
                while (y < y1 && at(x0 + i, y, z0 + j) == AIR) ++y;
                const auto& m = mats.get(at(x0 + i, y, z0 + j));
                ++ceiling, glow += m.emissive >= 1.0f, wide += m.emissive > 0.2f;
                for (int c = 0; c < 3; ++c) img[(size_t(j) * n + i) * 3 + c] = (unsigned char)(std::clamp(std::pow(m.color[c] * (m.emissive > 0.2f ? 1.0f : 0.12f), 0.45f), 0.0f, 1.0f) * 255);
            }
            char buf[300]; snprintf(buf, sizeof buf, "%-26s %-16s at %.0f %.0f %.0f  radius %.0f m, ceiling %ld m2, bright %.1f %%, glowing %.1f %%", f.label->c_str(), f.sky->label.c_str(),
                f.origin.x * .1, f.origin.y * .1, f.origin.z * .1, f.a * .1, ceiling * step * step / 100, 100.0 * glow / std::max(ceiling, 1l), 100.0 * wide / std::max(ceiling, 1l));
            lines[k] = buf;
            std::ofstream o(std::string(argv[1]) + "/" + std::to_string(k) + "_" + f.sky->name + ".ppm", std::ios::binary);
            o << "P6\n" << n << " " << n << "\n255\n"; o.write((const char*)img.data(), img.size());
        }
    });
    for (auto& t : pool) t.join();
    for (auto& l : lines) printf("%s\n", l.c_str());
}
