// Lakes and rivers underground (D-H14): share of the cave space under water, the largest lakes, rivers and falls, whether the
// water lies tight (beside or above air without a bank), and a camera spot at each.
// Usage: lakecheck out.json [x z = 0 0 m] [half size m = 300] [lakes = 4]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <queue>
#include <random>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, half = (argc > 4 ? atof(argv[4]) : 250) * 10;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const int wanted = argc > 5 ? atoi(argv[5]) : 4;
    const float top = gen.surfaceAt(X, Z).height;
    // Grid of samples: 5 m wide, 1.5 m high.
    const double G = 50, H = 15, deepest = 4200;
    const int n = int(2 * half / G), m = int(deepest / H);
    std::vector<CaveSample> s(size_t(n) * n * m);
    std::vector<float> ground(n * n); std::vector<BiomeId> biome(n * n);
    std::atomic<int> row{0};
    { std::vector<std::thread> pool;
      for (int t = 0; t < 4; ++t) pool.emplace_back([&] { std::vector<double> x(m), y(m), z(m); std::vector<float> h(m); std::vector<BiomeId> b(m);
        for (int j; (j = row++) < n;) for (int i = 0; i < n; ++i) {
            const double wx = X - half + i * G, wz = Z - half + j * G; const auto c = gen.climateAt(wx, wz);
            ground[i + j * n] = c.height, biome[i + j * n] = BiomeId(c.surfaceBiome);
            for (int k = 0; k < m; ++k) x[k] = wx, z[k] = wz, y[k] = std::floor(top) - k * H, h[k] = c.height, b[k] = BiomeId(c.surfaceBiome);
            gen.sampleCaves(m, x.data(), y.data(), z.data(), h.data(), b.data(), &s[size_t(i + j * n) * m]);
        } });
      for (auto& t : pool) t.join(); }
    auto lavaBiome = [&](const CaveSample& q) { return gen.undergroundBiomeInfo(q.underground).liquid != AIR; };
    for (int part = 0; part < 4; ++part) {
        const int a = int(std::array{580, 1000, 1500, 2500}[part] / H), e = int(std::array{1000, 1500, 2500, 4200}[part] / H); long air = 0, wet = 0;
        for (int c = 0; c < n * n; ++c) for (int k = a; k < e; ++k) { const auto& q = s[size_t(c) * m + k]; air += q.state == CaveSample::AIR; wet += q.state == CaveSample::LIQUID && !lavaBiome(q); }
        printf("%3.0f..%3.0f m: cave space %4.1f %%, of it %4.1f %% under water\n", a * H * .1, e * H * .1, 100.0 * (air + wet) / (double(n) * n * (e - a)), 100.0 * wet / std::max(air + wet, 1l));
    }
    // Surfaces: water with air above, joined to neighbours in the same layer.
    struct Lake { dvec3 at; int cells = 0; double room = 0; };
    std::vector<Lake> lakes; std::vector<char> seen(s.size(), 0);
    auto open = [&](int i, int j, int k) { return i >= 0 && j >= 0 && i < n && j < n && k >= 2 && s[size_t(i + j * n) * m + k].state == CaveSample::LIQUID && !lavaBiome(s[size_t(i + j * n) * m + k]) && s[size_t(i + j * n) * m + k - 1].state == CaveSample::AIR; };
    for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) for (int k = 2; k < m; ++k) {
        if (seen[size_t(i + j * n) * m + k] || !open(i, j, k)) continue;
        Lake l; std::queue<ivec3> q; q.push({i, j, k}); seen[size_t(i + j * n) * m + k] = 1; double bestRoom = 0;
        while (!q.empty()) { const ivec3 c = q.front(); q.pop(); ++l.cells;
            int r = 0; while (c.z - 1 - r >= 0 && s[size_t(c.x + c.y * n) * m + c.z - 1 - r].state == CaveSample::AIR) ++r;
            l.room += r; int around = 0;
            for (const ivec2 d : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)}) if (open(c.x + d.x, c.y + d.y, c.z)) { ++around; auto& v = seen[size_t(c.x + d.x + (c.y + d.y) * n) * m + c.z]; if (!v) v = 1, q.push({c.x + d.x, c.y + d.y, c.z}); }
            if (r * (1 + around) > bestRoom) bestRoom = r * (1 + around), l.at = dvec3(X - half + c.x * G, std::floor(top) - (c.z - 1) * H, Z - half + c.y * G); }
        l.room = l.room / l.cells * H * .1; lakes.push_back(l);
    }
    std::sort(lakes.begin(), lakes.end(), [](auto& a, auto& b) { return a.cells * std::min(a.room, 20.0) > b.cells * std::min(b.room, 20.0); });
    printf("%zu separate water surfaces, %ld larger than 500 m2\n", lakes.size(), std::count_if(lakes.begin(), lakes.end(), [](auto& l) { return l.cells >= 20; }));
    const dvec3 mid(X, top - 1800, Z);
    std::vector<WorldGenerator::LavaFall> falls; for (const auto& f : gen.lavaFallsNear(mid, half)) if (f.pool == mats.id("water_warm")) falls.push_back(f);
    std::vector<const CaveForm*> forms, rivers; gen.formsNear(dvec3(X - half, mid.y - 2400, Z - half), dvec3(X + half, mid.y + 1700, Z + half), forms);
    int canyons = 0; for (auto* f : forms) if (f->type == CaveForm::Type::Canyon) { ++canyons; if (f->stream) rivers.push_back(f); }
    std::sort(falls.begin(), falls.end(), [](auto& a, auto& b) { return a.height * a.width > b.height * b.width; });
    printf("%zu falls from the ceiling, %zu of %d canyons with a river\n", falls.size(), rivers.size(), canyons);
    struct Job { std::string name; dvec3 at; bool stream; };
    std::vector<Job> jobs;
    for (int i = 0; i < std::min<int>(wanted, int(lakes.size())); ++i) jobs.push_back({"see_" + std::to_string(i + 1), lakes[i].at, true}), printf("  lake %.0f %.0f %.0f  %d m2, headroom %.0f m, %s\n", lakes[i].at.x * .1, lakes[i].at.y * .1, lakes[i].at.z * .1, lakes[i].cells * 25, lakes[i].room, gen.probe(lakes[i].at).undergroundBiome.c_str());
    for (size_t i = 0; i < std::min<size_t>(falls.size(), 2); ++i) jobs.push_back({"fall_" + std::to_string(i + 1), falls[i].foot, false}), printf("  fall %.0f %.0f %.0f  height %.0f m\n", falls[i].foot.x * .1, falls[i].foot.y * .1, falls[i].foot.z * .1, falls[i].height * .1);
    for (size_t i = 0; i < std::min<size_t>(rivers.size(), 3); ++i) jobs.push_back({"fluss_" + std::to_string(i + 1), rivers[i]->origin, true});
    std::vector<std::string> lines(jobs.size()); std::vector<nlohmann::json> shots(jobs.size());
    std::atomic<size_t> next{0}; std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < jobs.size();) {
        const Job& job = jobs[k]; std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> cache;
        auto at = [&](i64 x, i64 y, i64 z) { const std::tuple key{x >> 5, y >> 5, z >> 5}; auto it = cache.find(key); if (it == cache.end()) it = cache.emplace(key, gen.generate(0, {x >> 5, y >> 5, z >> 5})).first; return it->second.chunk ? it->second.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : it->second.uniform; };
        const MaterialId L = mats.id("water_warm"); const i64vec3 c(glm::floor(job.at)); long n = 0, side = 0, under = 0; i64vec3 first(0);
        const int R = 170;
        for (int z = -R; z <= R; z += 1) for (int x = -R; x <= R; x += 1) for (int y = -90; y <= 20; ++y) {
            if (at(c.x + x, c.y + y, c.z + z) != L) continue;
            ++n;
            const bool s = at(c.x + x + 1, c.y + y, c.z + z) == AIR || at(c.x + x - 1, c.y + y, c.z + z) == AIR || at(c.x + x, c.y + y, c.z + z + 1) == AIR || at(c.x + x, c.y + y, c.z + z - 1) == AIR;
            const bool u = at(c.x + x, c.y + y - 1, c.z + z) == AIR;
            if ((s || u) && !side && !under) first = c + i64vec3(x, y, z);
            side += s, under += u;
        }
        // Spot: solid ground 8..16 m away, up to 6 m above the lava, that sees the middle.
        std::mt19937 rng(7); std::uniform_real_distribution<double> U(0, 1); double bestS = -1; i64vec3 spot(0);
        for (int q = 0; q < 4000; ++q) {
            const double a = U(rng) * 6.2832, r = 50 + 130 * U(rng); i64vec3 p = c + i64vec3(std::cos(a) * r, 0, std::sin(a) * r);
            for (int y = 2; y < 70; ++y) {
                const MaterialId g = at(p.x, c.y + y - 1, p.z); if (at(p.x, c.y + y, p.z) != AIR || !mats.isSolid(g)) continue;
                bool ok = true; for (int u = 0; u < 20 && ok; ++u) ok = at(p.x, c.y + y + u, p.z) == AIR; if (!ok) continue;
                const dvec3 e(p.x + .5, c.y + y + 16, p.z + .5), d = job.at + dvec3(0, job.stream ? 2 : 25, 0) - e; const double len = glm::length(d); double free = 0;
                for (double s = 4; s < len - 8 && at(i64(std::floor(e.x + d.x / len * s)), i64(std::floor(e.y + d.y / len * s)), i64(std::floor(e.z + d.z / len * s))) == AIR; s += 2) free = s;
                const double score = free / len + 0.2 * (1 - std::abs(len - 110) / 110); if (score > bestS) bestS = score, spot = {p.x, c.y + y, p.z};
                break;
            }
        }
        char buf[260]; snprintf(buf, sizeof buf, "%-14s water %7ld voxels, open to the side %ld, below %ld%s  view %.2f", job.name.c_str(), n, side, under, side + under ? (" first " + std::to_string(first.x / 10) + "," + std::to_string(first.y / 10) + "," + std::to_string(first.z / 10)).c_str() : "", bestS); lines[k] = buf;
        if (bestS > 0) { const dvec3 d = job.at + dvec3(0, job.stream ? 0 : 30, 0) - (dvec3(spot) + dvec3(0, 16, 0)); auto r2 = [](double v) { return std::round(v * 10) / 100; };
            shots[k] = {{"name", job.name}, {"pos", {r2(spot.x + .5), r2(spot.y), r2(spot.z + .5)}}, {"look", {int(std::atan2(d.x, -d.z) * 57.2958), int(std::atan2(d.y, std::hypot(d.x, d.z)) * 57.2958)}}}; }
    } });
    for (auto& t : pool) t.join();
    nlohmann::json scene = {{"size", {960, 540}}, {"defaults", {{"hour", 12}}}, {"shots", nlohmann::json::array()}};
    for (size_t i = 0; i < jobs.size(); ++i) { printf("%s\n", lines[i].c_str()); if (!shots[i].is_null()) scene["shots"].push_back(shots[i]); }
    std::ofstream(argv[1]) << scene.dump(1) << "\n";
}
