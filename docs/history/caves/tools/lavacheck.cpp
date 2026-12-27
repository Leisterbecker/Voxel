// Lava as a liquid (D-H10): how much of the belt's cave space it fills, whether it lies tight (lava beside or above air
// without a bank), and where falls, streams and shores are. Prints a scene for --scene / cavepreview.cpp.
// Usage: lavacheck out.json [x z = 0 0 m] [half size m = 250]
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
    const float top = gen.surfaceAt(X, Z).height; const vec2 b0 = gen.beltAt(X, Z);
    printf("belt at the centre: %.0f m deep, %.0f m thick\n", b0.x, b0.y);
    // Share of cave space in the belt filled with lava.
    long air = 0, lava = 0; std::map<int, long> levels;
    {
        std::vector<double> x, y, z; std::vector<float> h; std::vector<BiomeId> b;
        for (double j = -half; j < half; j += 60) for (double i = -half; i < half; i += 60) {
            const auto c = gen.climateAt(X + i, Z + j); const vec2 t = gen.beltAt(X + i, Z + j);
            for (double d = t.x; d < t.x + t.y; d += 1.5) x.push_back(X + i), z.push_back(Z + j), y.push_back(c.height - d * 10), h.push_back(c.height), b.push_back(BiomeId(c.surfaceBiome));
        }
        std::vector<CaveSample> s(x.size()); std::atomic<size_t> next{0}; std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next.fetch_add(400)) < x.size();) { const int n = int(std::min<size_t>(400, x.size() - k)); gen.sampleCaves(n, &x[k], &y[k], &z[k], &h[k], &b[k], &s[k]); } });
        for (auto& t : pool) t.join();
        for (auto& q : s) air += q.state == CaveSample::AIR, lava += q.state == CaveSample::LIQUID;
    }
    printf("cave space in the belt: %.0f %% lava\n", 100.0 * lava / std::max(air + lava, 1l));
    const dvec3 mid(X, top - (b0.x + b0.y * 0.5) * 10, Z);
    std::vector<WorldGenerator::LavaFall> falls = gen.lavaFallsNear(mid, half);
    std::vector<const CaveForm*> forms, streams; gen.formsNear(dvec3(X - half, mid.y - 2000, Z - half), dvec3(X + half, mid.y + 2000, Z + half), forms);
    int tubes = 0; for (auto* f : forms) { tubes += f->type == CaveForm::Type::LavaTube; if (f->stream) streams.push_back(f); }
    std::sort(falls.begin(), falls.end(), [](auto& a, auto& b) { return a.height * a.width > b.height * b.width; });
    printf("%zu lava falls, %zu of %d lava tubes with a stream\n", falls.size(), streams.size(), tubes);
    // Tightness and camera spots around the best falls and streams, from real chunks.
    struct Job { std::string name; dvec3 at; bool stream; };
    std::vector<Job> jobs;
    for (size_t i = 0; i < std::min<size_t>(falls.size(), 5); ++i) jobs.push_back({"lavafall_" + std::to_string(i + 1), falls[i].foot, false}), printf("  fall %.0f %.0f %.0f  height %.1f m width %.1f m\n", falls[i].foot.x * .1, falls[i].foot.y * .1, falls[i].foot.z * .1, falls[i].height * .1, falls[i].width * .1);
    for (size_t i = 0; i < std::min<size_t>(streams.size(), 3); ++i) jobs.push_back({"lavastrom_" + std::to_string(i + 1), streams[i]->origin, true});
    std::vector<std::string> lines(jobs.size()); std::vector<nlohmann::json> shots(jobs.size());
    std::atomic<size_t> next{0}; std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < jobs.size();) {
        const Job& job = jobs[k]; std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> cache;
        auto at = [&](i64 x, i64 y, i64 z) { const std::tuple key{x >> 5, y >> 5, z >> 5}; auto it = cache.find(key); if (it == cache.end()) it = cache.emplace(key, gen.generate(0, {x >> 5, y >> 5, z >> 5})).first; return it->second.chunk ? it->second.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : it->second.uniform; };
        const MaterialId L = mats.id("lava"); const i64vec3 c(glm::floor(job.at)); long n = 0, side = 0, under = 0; i64vec3 first(0);
        const int R = 170;
        for (int z = -R; z <= R; z += 1) for (int x = -R; x <= R; x += 1) for (int y = -50; y <= 12; ++y) {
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
        char buf[260]; snprintf(buf, sizeof buf, "%-14s lava %6ld voxels, open to the side %ld, below %ld%s  view %.2f", job.name.c_str(), n, side, under, side + under ? (" first " + std::to_string(first.x / 10) + "," + std::to_string(first.y / 10) + "," + std::to_string(first.z / 10)).c_str() : "", bestS); lines[k] = buf;
        if (bestS > 0) { const dvec3 d = job.at + dvec3(0, job.stream ? 0 : 30, 0) - (dvec3(spot) + dvec3(0, 16, 0)); auto r2 = [](double v) { return std::round(v * 10) / 100; };
            shots[k] = {{"name", job.name}, {"pos", {r2(spot.x + .5), r2(spot.y), r2(spot.z + .5)}}, {"look", {int(std::atan2(d.x, -d.z) * 57.2958), int(std::atan2(d.y, std::hypot(d.x, d.z)) * 57.2958)}}}; }
    } });
    for (auto& t : pool) t.join();
    nlohmann::json scene = {{"size", {960, 540}}, {"defaults", {{"hour", 12}}}, {"shots", nlohmann::json::array()}};
    for (size_t i = 0; i < jobs.size(); ++i) { printf("%s\n", lines[i].c_str()); if (!shots[i].is_null()) scene["shots"].push_back(shots[i]); }
    std::ofstream(argv[1]) << scene.dump(1) << "\n";
}
