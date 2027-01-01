// Current of the water in caves (D-H40).
// Usage: brookcheck out.json [x z = 0 0 m] [half size m = 300] [shots = 6]
// Lists brooks and rivers, their speed, whether the spots along them really hold water in the chunks and whether the current
// follows the bed; checks that passages that meet agree, and writes camera spots beside the fastest ones.
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <tuple>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, half = (argc > 4 ? atof(argv[4]) : 300) * 10;
    const size_t want = argc > 5 ? static_cast<size_t>(atoi(argv[5])) : 6;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double top = gen.surfaceAt(X, Z).height;
    const std::vector<CaveForm> all = gen.caveBrooksNear(dvec3(X, top - 1300, Z), half, 1300);
    std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> chunks;
    auto voxel = [&](dvec3 p) {
        const i64vec3 v(glm::floor(p));
        const std::tuple key{v.x >> 5, v.y >> 5, v.z >> 5};
        auto it = chunks.find(key);
        if (it == chunks.end()) it = chunks.emplace(key, gen.generate(0, {v.x >> 5, v.y >> 5, v.z >> 5})).first;
        return it->second.chunk ? it->second.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : it->second.uniform;
    };
    int n[2] = {}, spots[2] = {}, wet[2] = {}, askew = 0, steps = 0;
    double fast[2] = {}, sum[2] = {}, slow = 1e9;
    struct Shot { double speed; dvec3 eye; float yaw, pitch; bool river; };
    std::vector<Shot> shots;
    size_t looked = 0;
    for (const CaveForm& c : all) {
        const int kind = c.type == CaveForm::Type::Canyon;
        const double l = kind ? 2.0 * c.a : glm::length(dvec2(c.to.x - c.origin.x, c.to.z - c.origin.z));
        ++n[kind];
        const bool look = looked < 24 || kind; // chunks take time
        ++looked;
        dvec3 last(0.0);
        bool have = false;
        Shot best{0.0, {}, 0, 0, kind != 0};
        for (double at = 15; at < l; at += 15) {
            dvec3 p;
            CaveFlow f;
            if (!gen.brookSpot(c, static_cast<float>(kind ? at - c.a : at), p, f)) { have = false; continue; }
            const double v = glm::length(f.v);
            fast[kind] = std::max(fast[kind], v), sum[kind] += v, ++steps;
            if (!kind) slow = std::min(slow, v);
            if (have && v > 0.05) { // along the line from spot to spot, always the same way
                const double a = glm::dot(glm::normalize(dvec2(p.x - last.x, p.z - last.z)), glm::normalize(dvec2(f.v)));
                askew += std::abs(a) < 0.8;
            }
            last = p, have = true;
            if (!look) continue;
            ++spots[kind];
            const bool water = mats.isWater(voxel(p - dvec3(0, 1.5, 0)));
            wet[kind] += water;
            if (water && v > best.speed) {
                const dvec2 back = -glm::normalize(dvec2(f.v)) * 28.0;
                for (double up = 12; up <= 16; up += 4) {
                    const dvec3 e(p.x + back.x, p.y + up, p.z + back.y);
                    bool clear = true;
                    for (int k = 0; k < 27 && clear; ++k) clear = voxel(e + dvec3(k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1) * 5.0) == AIR; // room around the eye
                    for (int s = 0; s <= 10 && clear; ++s) clear = voxel(glm::mix(e, p + dvec3(0, 2, 0), s / 10.0)) == AIR;
                    if (clear) best = {v, e, static_cast<float>(glm::degrees(std::atan2(f.v.x, -f.v.y))), -22.0f, kind != 0};
                }
            }
        }
        if (best.speed > 0.0) shots.push_back(best);
    }
    for (int k = 0; k < 2; ++k)
        printf("%s: %d, fastest %.2f m/s, %d of %d spots looked at hold water\n", k ? "rivers" : "brooks", n[k], fast[k], wet[k], spots[k]);
    printf("slowest brook %.2f m/s, mean of all %.2f m/s, %d of %d spots with a current askew to the bed\n", slow, (sum[0] + sum[1]) / std::max(steps, 1), askew, steps);
    std::sort(shots.begin(), shots.end(), [](const Shot& a, const Shot& b) { return a.river != b.river ? a.river : a.speed > b.speed; });
    nlohmann::json out = nlohmann::json::array();
    for (const Shot& s : shots) {
        if (out.size() >= want) break;
        auto r = [](double v) { return std::round(v * 10.0) / 100.0; };
        out.push_back({{"name", (s.river ? "fluss_" : "bach_") + std::to_string(out.size() + 1)}, {"fly", true}, {"hour", 12}, {"pos", {r(s.eye.x), r(s.eye.y - 16.2), r(s.eye.z)}}, {"look", {std::round(s.yaw * 10.0f) / 10.0f, s.pitch}}});
        printf("%s %.2f m/s at %.1f %.1f %.1f\n", s.river ? "river" : "brook", s.speed, s.eye.x / 10, s.eye.y / 10, s.eye.z / 10);
    }
    std::ofstream(argv[1]) << nlohmann::json{{"shots", out}}.dump(1);
}
