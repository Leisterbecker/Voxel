// Draws sections through placed cave forms (D-H6): left along the long axis, right the plan 1.5 m above the floor.
// Black = rock, light = cave, tinted = air that belongs to the form itself.
// Usage: formsection outdir [x z = 0 0] [half size m = 450] [label filter] [per kind = 1]   -> outdir/<label>_<n>.ppm
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, half = (argc > 4 ? atof(argv[4]) : 450) * 10;
    const std::string filter = argc > 5 ? argv[5] : "";
    const size_t per = argc > 6 ? atoi(argv[6]) : 1;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double top = gen.surfaceAt(X, Z).height;
    std::vector<const CaveForm*> all;
    gen.formsNear(dvec3(X - half, top - 4200, Z - half), dvec3(X + half, top, Z + half), all);
    std::map<std::string, std::vector<const CaveForm*>> kinds;
    for (const CaveForm* f : all) if (filter.empty() || f->label->find(filter) != std::string::npos) kinds[*f->label].push_back(f);
    struct Job { std::string file; const CaveForm* f; };
    std::vector<Job> jobs;
    for (auto& [name, l] : kinds) {
        std::sort(l.begin(), l.end(), [](auto* a, auto* b) { return a->a + a->h > b->a + b->h; });
        for (size_t i = 0; i < std::min(per, l.size()); ++i) {
            std::string id = name + "_" + std::to_string(i + 1); std::replace(id.begin(), id.end(), ' ', '_');
            jobs.push_back({std::string(argv[1]) + "/" + id + ".ppm", l[i * l.size() / per]});
        }
    }
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        for (int j; (j = next++) < int(jobs.size());) {
            const CaveForm& f = *jobs[j].f;
            constexpr int W = 300, H = 300;
            dvec3 mid = (f.lo + f.hi) * 0.5;
            const double span = std::max({f.hi.x - f.lo.x, f.hi.y - f.lo.y, 200.0}) * 1.02, px = span / W;
            const dvec3 u = f.to != dvec3(0.0) ? glm::normalize(dvec3(f.to.x - f.origin.x, 0, f.to.z - f.origin.z)) : dvec3(f.dir.x, 0, f.dir.y), v(-u.z, 0, u.x);
            const double plan = (f.to != dvec3(0.0) ? (f.origin.y + f.to.y) * 0.5 : f.port.y) + 12.0;
            if (f.to == dvec3(0.0)) mid.x = f.origin.x, mid.z = f.origin.z;
            std::vector<double> x, y, z; std::vector<float> h; std::vector<BiomeId> b;
            for (int py = 0; py < H; ++py) for (int i = 0; i < 2 * W; ++i) {
                const double a = (i % W - W / 2) * px, c = (H / 2 - py) * px;
                const dvec3 p = i < W ? mid + u * a + dvec3(0, c, 0) : dvec3(mid.x, plan, mid.z) + u * a - v * c;
                x.push_back(p.x), y.push_back(p.y), z.push_back(p.z);
            }
            const auto cl = gen.climateAt(mid.x, mid.z);
            h.assign(x.size(), cl.height), b.assign(x.size(), BiomeId(cl.surfaceBiome));
            std::vector<CaveSample> s(x.size());
            gen.sampleCaves(int(x.size()), x.data(), y.data(), z.data(), h.data(), b.data(), s.data());
            std::vector<unsigned char> img(x.size() * 3);
            for (size_t i = 0; i < x.size(); ++i) {
                const bool air = s[i].state != CaveSample::ROCK;
                const bool own = air && gen.caveFormAt({x[i], y[i], z[i]}) == &f;
                const unsigned char c[3] = {(unsigned char)(air ? (own ? 255 : 150) : 25), (unsigned char)(air ? (own ? 205 : 160) : 25), (unsigned char)(air ? (own ? 120 : 175) : 32)};
                for (int k = 0; k < 3; ++k) img[i * 3 + k] = c[k];
            }
            FILE* o = fopen(jobs[j].file.c_str(), "wb"); fprintf(o, "P6 %d %d 255\n", 2 * W, H); fwrite(img.data(), 1, img.size(), o); fclose(o);
        }
    });
    for (auto& t : pool) t.join();
    printf("%zu sections\n", jobs.size());
}
