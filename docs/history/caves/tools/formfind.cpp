// Lists the placed cave forms (D-H6) in an area - number, size, share of the volume - and finds a camera spot inside the
// best few of every kind: standing on its floor with the widest view. Prints a scene for --scene / cavepreview.cpp.
// Halls with a glowing sky (D-H7) are listed as "<form> <sky>"; filter "himmel" finds only them.
// Usage: formfind out.json [x z = 0 0] [half size m = 500] [max depth m = 420] [label filter]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, half = (argc > 4 ? atof(argv[4]) : 500) * 10;
    const double deep = (argc > 5 ? atof(argv[5]) : 420) * 10;
    const std::string filter = argc > 6 ? argv[6] : "";
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double top = gen.surfaceAt(X, Z).height;
    std::vector<const CaveForm*> all;
    gen.formsNear(dvec3(X - half, top - deep, Z - half), dvec3(X + half, top, Z + half), all);
    std::map<std::string, std::vector<const CaveForm*>> kinds;
    std::map<std::string, std::array<int, 2>> skies; // halls, halls with a sky (D-H7)
    for (const CaveForm* f : all) {
        ++skies[*f->label][0], skies[*f->label][1] += f->sky != nullptr;
        const std::string name = *f->label + (f->sky ? " " + f->sky->label : "");
        if (filter.empty() || name.find(filter) != std::string::npos) kinds[name].push_back(f);
    }
    for (const auto& [name, n] : skies) if (n[1]) printf("%-28s %d of %d with a glowing sky\n", name.c_str(), n[1], n[0]);
    struct Shot { std::string name; dvec3 pos; int yaw = 0, pitch = 0; double score = -1; const CaveForm* f = nullptr; };
    std::vector<Shot> jobs;
    for (auto& [name, list] : kinds) {
        std::sort(list.begin(), list.end(), [](const CaveForm* a, const CaveForm* b) { return a->a + a->h > b->a + b->h; });
        for (size_t i = 0; i < std::min<size_t>(3, list.size()); ++i) jobs.push_back({name, {}, 0, 0, -1, list[list.size() * (i + 1) / 5]});
    }
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        for (int j; (j = next++) < int(jobs.size());) {
            Shot& s = jobs[j];
            const CaveForm& f = *s.f;
            std::mt19937 rng(j * 77 + 1);
            std::uniform_real_distribution<double> U(0, 1);
            auto air = [&](const std::vector<dvec3>& p, std::vector<CaveSample>& out) {
                const size_t n = p.size();
                std::vector<double> x(n), y(n), z(n); std::vector<float> h(n); std::vector<BiomeId> b(n);
                const auto c = gen.climateAt(f.origin.x, f.origin.z);
                for (size_t i = 0; i < n; ++i) x[i] = p[i].x, y[i] = p[i].y, z[i] = p[i].z, h[i] = c.height, b[i] = BiomeId(c.surfaceBiome);
                out.resize(n);
                gen.sampleCaves(int(n), x.data(), y.data(), z.data(), h.data(), b.data(), out.data());
            };
            std::vector<dvec3> pts; std::vector<CaveSample> sm;
            for (int k = 0, found = 0; k < 260 && found < 24; ++k) {
                const dvec3 q = f.lo + (f.hi - f.lo) * dvec3(0.1 + 0.8 * U(rng), 0, 0.1 + 0.8 * U(rng));
                pts.clear();
                for (double y = f.lo.y; y < f.hi.y; y += 3) pts.push_back({std::floor(q.x) + 0.5, y, std::floor(q.z) + 0.5});
                air(pts, sm);
                for (size_t i = 1; i + 8 < pts.size(); ++i) {
                    if (sm[i].state != CaveSample::AIR || sm[i - 1].state != CaveSample::ROCK) continue;
                    bool head = true;
                    for (int u = 0; u < 8 && head; ++u) head = sm[i + u].state == CaveSample::AIR;
                    if (!head || gen.caveFormAt(pts[i] + dvec3(0, 12, 0)) != &f) continue;
                    ++found;
                    const dvec3 eye = pts[i] + dvec3(0, 16, 0);
                    std::vector<dvec3> rays; std::vector<CaveSample> hit;
                    constexpr int YAWS = 16, STEPS = 40;
                    const int pitches[3] = {-12, 6, 24};
                    for (int a = 0; a < YAWS; ++a) for (int e : pitches) for (int r = 1; r <= STEPS; ++r) {
                        const double yaw = a * 2 * 3.14159265 / YAWS, el = e / 57.29578, l = 12.0 * r;
                        rays.push_back(eye + dvec3(std::sin(yaw) * std::cos(el), std::sin(el), -std::cos(yaw) * std::cos(el)) * l);
                    }
                    air(rays, hit);
                    double len[YAWS] = {};
                    for (int a = 0; a < YAWS; ++a) for (int e = 0; e < 3; ++e) {
                        int r = 0;
                        while (r < STEPS && hit[(a * 3 + e) * STEPS + r].state != CaveSample::ROCK) ++r;
                        len[a] += r < 3 ? -20 : std::min(r, 30);
                    }
                    for (int a = 0; a < YAWS; ++a) {
                        const double v = len[a] + 0.6 * (len[(a + 1) % YAWS] + len[(a + YAWS - 1) % YAWS]);
                        if (v <= s.score) continue;
                        // Really free in the finished chunk?
                        const i64vec3 p(glm::floor(pts[i]));
                        int up = -6; bool ok = false;
                        for (; up < 12 && !ok; ++up) {
                            ok = true;
                            for (int u = 0; u < 20 && ok; ++u) {
                                const i64vec3 w = p + i64vec3(0, up + u, 0);
                                const auto r = gen.generate(0, {w.x >> 5, w.y >> 5, w.z >> 5});
                                ok = (r.chunk ? r.chunk->get(int(w.x & 31), int(w.y & 31), int(w.z & 31)) : r.uniform) == AIR;
                            }
                        }
                        if (!ok) break;
                        s.score = v, s.yaw = int(a * 360.0 / YAWS), s.pos = dvec3(p + i64vec3(0, up - 1, 0)) + dvec3(0.5, 0, 0.5);
                    }
                }
            }
        }
    });
    for (auto& t : pool) t.join();
    nlohmann::json scene = {{"size", {960, 540}}, {"defaults", {{"hour", 12}, {"debugView", 0}}}, {"shots", nlohmann::json::array()}};
    auto r2 = [](double v) { return std::round(v * 100) / 100; };
    std::map<std::string, int> nth;
    for (const Shot& s : jobs) {
        const auto& l = kinds[s.name];
        const int i = ++nth[s.name];
        if (s.score < 0) { printf("%-28s #%d no camera spot (at %.0f %.0f %.0f)\n", s.name.c_str(), i, s.f->origin.x * 0.1, s.f->origin.y * 0.1, s.f->origin.z * 0.1); continue; }
        printf("%-28s of %3zu  a %4.1f w %4.1f h %4.1f m, depth %4.0f m, view %3.0f  --pos %.1f,%.1f,%.1f --look %d,0\n", s.name.c_str(), l.size(), s.f->a * 0.1, s.f->w * 0.1, s.f->h * 0.1,
               (gen.surfaceAt(s.pos.x, s.pos.z).height - s.pos.y) * 0.1, s.score, s.pos.x * 0.1, s.pos.y * 0.1, s.pos.z * 0.1, s.yaw);
        using FT = CaveForm::Type; // look up where the shape is above
        const bool tall = s.f->type == FT::Canyon || s.f->type == FT::Shaft || s.f->type == FT::Fissures || s.f->type == FT::Collapse || s.f->type == FT::Helix || s.f->sky;
        std::string id = s.name; std::replace(id.begin(), id.end(), ' ', '_');
        scene["shots"].push_back({{"name", id + "_" + std::to_string(i)}, {"pos", {r2(s.pos.x * 0.1), r2(s.pos.y * 0.1), r2(s.pos.z * 0.1)}}, {"look", {s.yaw > 180 ? s.yaw - 360 : s.yaw, tall ? 24 : 4}}});
    }
    std::ofstream(argv[1]) << scene.dump(1) << "\n";
}
