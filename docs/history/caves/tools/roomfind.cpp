// Finds a camera spot for every room character (D-H5): a floor 4..10 m from the middle of such a room, looking at it,
// checked against real chunks. Prints a scene for --scene / cavepreview.cpp, one shot per biome and room.
// Usage: roomfind out.json [x z = 0 0] [half size m = 300] [max depth m = 420] [biome filter]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <tuple>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, half = (argc > 4 ? atof(argv[4]) : 300) * 10;
    const double deep = (argc > 5 ? atof(argv[5]) : 420) * 10;
    const std::string filter = argc > 6 ? argv[6] : "";
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    struct Spot { dvec3 pos; float yaw = 0, pitch = 0, score = -1, depth = 0; dvec3 aim{0.0}; bool sight = false; };
    std::map<std::pair<std::string, std::string>, std::vector<Spot>> spots; // the best few by noise alone
    std::map<std::pair<std::string, std::string>, int> seen;
    std::mutex m;
    const double grid = 50;
    const int cells = int(2 * half / grid);
    std::atomic<int> next{0};
    auto run = [&](auto f) { std::vector<std::thread> p; for (int t = 0; t < 4; ++t) p.emplace_back(f); for (auto& t : p) t.join(); };
    run([&] {
        const int n = int(deep / 5);
        std::vector<double> xs(n), ys(n), zs(n); std::vector<float> h(n); std::vector<BiomeId> b(n); std::vector<CaveSample> out(n);
        for (int c; (c = next++) < cells * cells;) {
            const double x = std::floor(X - half + (c % cells) * grid) + 0.5, z = std::floor(Z - half + (c / cells) * grid) + 0.5;
            const auto s = gen.climateAt(x, z);
            for (int i = 0; i < n; ++i) xs[i] = x, zs[i] = z, ys[i] = std::floor(s.height) - 5 * i, h[i] = s.height, b[i] = BiomeId(s.surfaceBiome);
            gen.sampleCaves(n, xs.data(), ys.data(), zs.data(), h.data(), b.data(), out.data());
            int head = 0;
            for (int i = 0; i < n; ++i) {
                if (out[i].state == CaveSample::AIR) { ++head; continue; }
                const int room = head * 5;
                head = 0;
                if (out[i].state != CaveSample::ROCK || room < 25) continue;
                const dvec3 p(x, ys[i], z);
                dvec3 centre;
                const CaveRoom* r = gen.caveRoomAt(p + dvec3(0, 10, 0), &centre);
                const int ub = gen.undergroundBiomeAt(p + dvec3(0, 10, 0));
                if (!r || ub < 0) continue;
                const auto key = std::pair{gen.undergroundBiomeInfo(ub).name, r->name};
                if (!filter.empty() && key.first.find(filter) == std::string::npos) continue;
                const dvec3 d = centre - p;
                const double flat = std::hypot(d.x, d.z);
                std::lock_guard lock(m);
                ++seen[key];
                if (flat < 35 || flat > 110 || std::abs(d.y) > 80) continue;
                auto& list = spots[key];
                list.push_back({p, float(std::atan2(d.x, -d.z) * 57.29578), 0, float(std::min(room, 80)) - float(std::abs(flat - 70)) * 0.3f, float((s.height - p.y) * 0.1)});
                std::sort(list.begin(), list.end(), [](const Spot& a, const Spot& q) { return a.score > q.score; });
                if (list.size() > 6) list.pop_back();
            }
        }
    });
    // Rooms with a centrepiece: stand around it instead.
    for (auto& [key, list] : spots) {
        std::vector<Spot> around;
        std::vector<WorldGenerator::CaveSight> sights;
        for (const Spot& s : list) {
            gen.caveSightsNear(s.pos, 120, sights);
            for (const auto& c : sights) {
                if (c.room->name != key.second || c.biome != key.first || around.size() >= 32) continue;
                for (int k = 0; k < 8; ++k) {
                    const double a = k * 0.785398, d = std::clamp(c.size * 0.9 + 22.0, 40.0, 95.0);
                    around.push_back({c.pos + dvec3(std::sin(a) * d, 4, -std::cos(a) * d), float(k * 45 + 180), 0, 0, s.depth, c.pos + dvec3(0, std::min(c.size * 0.3, 20.0), 0), true});
                }
            }
        }
        if (!around.empty()) list = around;
    }
    // Real chunks: stand on the ground, free view of 3..25 m around the wanted direction.
    std::vector<std::pair<std::pair<std::string, std::string>, Spot>> best;
    std::vector<std::pair<std::pair<std::string, std::string>, std::vector<Spot>>> todo(spots.begin(), spots.end());
    // Rooms whose centrepiece has no free view fall back to nothing: rerun with another area.
    next = 0;
    run([&] {
        for (int k; (k = next++) < int(todo.size());) {
            std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> cache;
            auto solid = [&](dvec3 p) {
                const i64vec3 v(glm::floor(p)), c(v.x >> 5, v.y >> 5, v.z >> 5);
                auto it = cache.find({c.x, c.y, c.z});
                if (it == cache.end()) it = cache.emplace(std::tuple{c.x, c.y, c.z}, gen.generate(0, c)).first;
                return (it->second.chunk ? it->second.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : it->second.uniform) != AIR;
            };
            Spot top;
            for (Spot s : todo[k].second) {
                int up = -20;
                while (up < 30 && solid(s.pos + dvec3(0, up, 0))) ++up;
                while (up > -60 && !solid(s.pos + dvec3(0, up - 1, 0))) --up;
                s.pos.y = std::floor(s.pos.y) + up;
                bool ok = true;
                for (int y = 0; y < 20 && ok; ++y) ok = !solid(s.pos + dvec3(0, y, 0));
                if (!ok) continue;
                const dvec3 eye = s.pos + dvec3(0, 16.5, 0);
                float bestYaw = s.yaw, bestView = 0;
                if (s.sight) { // the way to the centrepiece must be free
                    const dvec3 to = s.aim - eye;
                    const double l = glm::length(to);
                    double t = 0;
                    while (t < l && !solid(eye + to * (t / l))) t += 1;
                    if (t < l * 0.6) continue;
                    s.pitch = float(std::asin(to.y / l) * 57.29578);
                    s.yaw = float(std::atan2(to.x, -to.z) * 57.29578);
                }
                for (int off = s.sight ? 0 : -40; off <= (s.sight ? 0 : 40); off += 20) {
                    float view = 0;
                    for (int a = -30; a <= 30; a += 10) for (int e = -15; e <= 20; e += 7) {
                        const double yaw = (s.yaw + off + a) / 57.29578, el = e / 57.29578;
                        const dvec3 d(std::sin(yaw) * std::cos(el), std::sin(el), -std::cos(yaw) * std::cos(el));
                        double len = 0;
                        while (len < 180 && !solid(eye + d * len)) len += 2;
                        view += len < 12 ? -60 : float(std::min(len, 110.0));
                        if (a % 20 == 10 && len < 180) { // is what we see still this room?
                            const CaveRoom* r = gen.caveRoomAt(eye + d * len);
                            view += r && r->name == todo[k].first.second ? 120 : -40;
                        }
                    }
                    if (view - std::abs(off) * 6 > bestView) bestView = view - std::abs(off) * 6, bestYaw = s.yaw + off;
                }
                if (bestView > top.score) top = s, top.score = bestView, top.yaw = bestYaw;
            }
            std::lock_guard lock(m);
            if (top.score > 0) best.push_back({todo[k].first, top});
        }
    });
    std::sort(best.begin(), best.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    nlohmann::json scene = {{"size", {960, 540}}, {"defaults", {{"hour", 12}, {"debugView", 0}}}, {"shots", nlohmann::json::array()}};
    auto r2 = [](double v) { return std::round(v * 100) / 100; };
    for (const auto& [k, s] : best) {
        scene["shots"].push_back({{"name", k.first + "__" + k.second}, {"pos", {r2(s.pos.x * 0.1), r2(s.pos.y * 0.1), r2(s.pos.z * 0.1)}}, {"look", {std::round(std::fmod(s.yaw + 540, 360) - 180), std::round(s.pitch)}}});
        printf("%-16s %-18s depth %4.0f m  floors %5d  view %5.0f\n", k.first.c_str(), k.second.c_str(), s.depth, seen[k], s.score);
        seen.erase(k);
    }
    for (const auto& [k, n] : seen) printf("%-16s %-18s seen on %d floors, no camera spot\n", k.first.c_str(), k.second.c_str(), n);
    std::ofstream(argv[1]) << scene.dump(1) << "\n";
}
