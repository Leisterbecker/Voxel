// Lists the traces and small places in caves (D-H13): how many per kind and state (D-H29), and a camera spot in front of each kind.
// Usage: placefind out.json [x z = 0 0 m] [half size m = 200] [max depth m = 400] [per kind = 2]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, half = (argc > 4 ? atof(argv[4]) : 200) * 10, deep = (argc > 5 ? atof(argv[5]) : 400) * 10;
    const int per = argc > 6 ? atoi(argv[6]) : 2;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double top = gen.surfaceAt(X, Z).height;
    std::vector<CavePlaceInfo> all;
    std::mutex mu;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<dvec3> tiles;
    const double T = 400;
    for (double z = Z - half; z < Z + half; z += T) for (double x = X - half; x < X + half; x += T) for (double y = top - deep; y < top + 200; y += T) tiles.push_back({x, y, z});
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        for (size_t i; (i = next++) < tiles.size();) {
            std::vector<CavePlaceInfo> got;
            gen.cavePlacesNear(tiles[i] + T / 2, T * 0.87, got);
            std::lock_guard l(mu);
            for (const auto& p : got) if (glm::all(glm::greaterThanEqual(p.position, tiles[i])) && glm::all(glm::lessThan(p.position, tiles[i] + T))) all.push_back(p);
        }
    });
    for (auto& t : pool) t.join();
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::map<std::string, std::vector<const CavePlaceInfo*>> kinds;
    static const char* states[] = {"left", "fresh", "overgrown", "buried", "flooded"};
    std::map<std::string, int> labels;
    for (const auto& p : all) kinds[p.kind + "_" + states[p.state]].push_back(&p), ++labels[p.stateLabel];
    for (const auto& [l, n] : labels) printf("  %4d %s\n", n, l.empty() ? "(unchanged)" : l.c_str());
    const double cells = double(tiles.size());
    printf("%zu places in %.0f x %.0f x %.0f m, %.1f s\n", all.size(), half * 0.2, half * 0.2, deep * 0.1, s);
    std::map<std::array<i64, 3>, decltype(gen.generate(0, {0, 0, 0}))> chunks;
    auto solid = [&](dvec3 p) {
        const i64vec3 v(glm::floor(p));
        const std::array<i64, 3> key{v.x >> 5, v.y >> 5, v.z >> 5};
        auto it = chunks.find(key);
        if (it == chunks.end()) it = chunks.emplace(key, gen.generate(0, {key[0], key[1], key[2]})).first;
        const auto& r = it->second;
        const MaterialId m = r.chunk ? r.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : r.uniform;
        return m != AIR && !mats.isPlant(m);
    };
    nlohmann::json shots = nlohmann::json::array();
    for (auto& [kind, list] : kinds) {
        printf("  %-22s %4zu   one per %.0f m x %.0f m x 14 m\n", kind.c_str(), list.size(), std::sqrt(cells * T * T * T / 140.0 / list.size()) * 0.1, std::sqrt(cells * T * T * T / 140.0 / list.size()) * 0.1);
        std::sort(list.begin(), list.end(), [&](auto* a, auto* b) { return a->position.x < b->position.x; });
        int n = 0;
        for (const CavePlaceInfo* p : list) {
            if (n >= per) break;
            // A free line of sight from about 3 m away.
            double best = 0; dvec3 eye;
            for (int k = 0; k < 24; ++k) {
                double a = k * 0.2617994;
                const dvec3 d(std::cos(a), 0, std::sin(a));
                if (glm::length(p->normal) > 0.1f && !p->mark && glm::dot(vec3(d), p->normal) < 0.6f) continue;
                double r = 6;
                while (r < 38 && !solid(p->position + d * r + dvec3(0, 17, 0)) && !solid(p->position + d * r + dvec3(0, 8, 0))) r += 2;
                if (r > best) best = r, eye = p->position + d * (r - 5);
            }
            if (best < 22) continue;
            double fy = p->position.y + 16;
            for (int k = 0; k < 40 && !solid({eye.x, fy, eye.z}); ++k) fy -= 1;
            if (!solid({eye.x, fy, eye.z})) continue; // over a drop
            eye.y = fy + 1;
            const dvec3 w = p->position - eye;
            const double yaw = std::atan2(w.x, -w.z) * 57.29578, pitch = std::atan2(p->position.y + (glm::length(p->normal) > 0.1f && !p->mark ? 9 : 3) - eye.y - 16.5, std::hypot(w.x, w.z)) * 57.29578;
            fprintf(stderr, "%s_%d %s %.1f %.1f %.1f\n", kind.c_str(), n + 1, p->stateLabel.c_str(), p->position.x * 0.1, p->position.y * 0.1, p->position.z * 0.1);
            shots.push_back({{"name", kind + "_" + std::to_string(++n)}, {"pos", {eye.x * 0.1, eye.y * 0.1 + 0.05, eye.z * 0.1}}, {"look", {std::round(yaw), std::round(pitch)}}});
        }
    }
    std::ofstream(argv[1]) << nlohmann::json{{"shots", shots}}.dump(1);
}
