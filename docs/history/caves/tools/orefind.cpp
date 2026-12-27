// Ore deposits (D-H25) around a point: count per kind, time to lay them out, camera shots for cavepreview.
// Usage: orefind radius_m from_m to_m (below the ground, negative = above) out.json shots_per_kind x,z [x,z ...] (m)
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 7) return 1;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    nlohmann::json out; out["shots"] = nlohmann::json::array();
    const double r = atof(argv[1]) * 10, from = atof(argv[2]) * 10, to = atof(argv[3]) * 10;
    const int most = atoi(argv[5]);
    for (int site = 6; site < argc; ++site) {
    double x = 0, z = 0;
    if (sscanf(argv[site], "%lf,%lf", &x, &z) != 2) return 1;
    x *= 10, z *= 10;
    const float top = gen.surfaceAt(x, z).height;
    const double y0 = top - from, y1 = top - to;
    const int rock = gen.rockTypeAt(x, z);
    std::vector<OreInfo> found;
    const auto t0 = std::chrono::steady_clock::now();
    gen.oresNear(dvec3(x, 0.5 * (y0 + y1), z), dvec3(r, 0.5 * std::abs(y0 - y1), r), found);
    const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const double cells = std::pow(std::ceil(2 * r / 400 + 1.6), 2) * (std::abs(y0 - y1) / 260 + 2.6);
    std::map<std::string, std::pair<int, int>> n;
    int pieces = 0;
    for (const auto& o : found) (o.outcrop ? n[o.label].second : n[o.label].first)++, pieces += o.pieces;
    printf("%s: ground %.0f m, belt from %.0f m down, %s: %zu deposits, %.1f pieces each, about %.0f cells, %.2f s (%.2f ms per cell)\n", argv[site], top * 0.1, gen.beltAt(x, z).x, gen.rocks() ? gen.rocks()->type(rock).name.c_str() : "-", found.size(), found.empty() ? 0.0 : double(pieces) / found.size(), cells, s, 1000 * s / cells);
    for (const auto& [k, v] : n) printf("  %s: %d in caves, %d in cliffs\n", k.c_str(), v.first, v.second);
    std::map<std::string, int> used;
    std::sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return glm::length(a.look) * 20 + a.pieces > glm::length(b.look) * 20 + b.pieces; });
    for (const auto& o : found) {
        const std::string key = gen.oreKinds()[size_t(o.kind)].first + (o.outcrop ? "_cliff" : "");
        if (used[key]++ >= most) continue;
        const dvec3 eye = o.outcrop ? o.position - dvec3(glm::normalize(o.look + vec3(0, -4, 0)) * 40.0f) : o.position;
        const vec3 to = glm::normalize(vec3(o.position + dvec3(o.look) - eye));
        out["shots"].push_back({{"name", key + "_" + std::to_string(site - 5) + "_" + std::to_string(used[key])}, {"pos", {eye.x * 0.1, eye.y * 0.1 - 1.65, eye.z * 0.1}}, {"look", {glm::degrees(std::atan2(to.x, -to.z)), glm::degrees(std::asin(to.y))}}});
        printf("  %s_%d_%d at %.1f %.1f %.1f, %.0f m deep, %d pieces\n", key.c_str(), site - 5, used[key], o.position.x * 0.1, o.position.y * 0.1, o.position.z * 0.1, o.depth * 0.1f, o.pieces);
    }
    fflush(stdout);
    }
    std::ofstream(argv[4]) << out.dump(1);
}
