// warmsites [type ...] : for landscape types (default: those of the warm climates, D-G42) places not too far from the start that lie
// in the middle of such a region, with ground height and the biomes in a 600 m square around them. For test views.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Planet.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cstdio>
#include <future>
#include <map>
#include <string>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static size_t places = 1; // per type
int main(int argc, char** argv) {
    std::vector<std::string> want(argv + 1, argv + argc);
    if (want.empty()) want = {"acacia_plains", "grass_plains", "baobab_land", "thorn_bush", "dry_forest_land", "kopje_land", "olive_hills", "cypress_hills", "macchia_land", "stone_pine_land", "lavender_upland", "cork_pasture"};
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    nlohmann::json slim = loadAsset("structures.json"); // only the climate is asked: one variant each is enough
    for (auto& s : slim["structures"]) if (s.contains("variants")) s["variants"] = 1;
    StructureLibrary st; st.load(slim, mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    struct Site { double d, x, z; };
    std::map<std::string, std::vector<Site>> found;
    for (double z = -1200e3; z <= 1200e3; z += 8e3)
        for (double x = -1200e3; x <= 1200e3; x += 8e3) {
            const LandMix m = gen.landscapeAt(x * 10, z * 10);
            const std::string& n = gen.landscapes()->type(m.type[0]).name;
            if (m.n != 1 || std::find(want.begin(), want.end(), n) == want.end()) continue;
            const dvec2 p = gen.planetPosition(x * 10, z * 10);
            if (gen.planet()->elevationAt(p.x, p.y) > 5) found[n].push_back({std::hypot(x, z), x, z});
        }
    std::vector<std::future<std::string>> jobs;
    for (auto& [n, v] : found) {
        std::sort(v.begin(), v.end(), [](const Site& a, const Site& b) { return a.d < b.d; });
        std::vector<Site> kept;
        for (size_t k = v.size() / 8; k < v.size(); ++k) { // not the very first ones: those lie at the edge of the climate
            const Site& s = v[k];
            if (kept.size() >= places) break;
            if (std::none_of(kept.begin(), kept.end(), [&](const Site& q) { return std::hypot(q.x - s.x, q.z - s.z) < 30e3; })) kept.push_back(s);
        }
        for (const Site& s : kept) jobs.push_back(std::async([&gen, n = n, s] {
            std::map<std::string, int> seen;
            for (int j = -1; j <= 1; ++j) for (int i = -1; i <= 1; ++i) ++seen[gen.biomeName(gen.surfaceAt((s.x + i * 150) * 10, (s.z + j * 150) * 10).biome)];
            char b[200]; snprintf(b, sizeof b, "%-16s %8.0f %8.0f  %4.0f km %5.0f m ", n.c_str(), s.x, s.z, s.d / 1000, gen.surfaceAt(s.x * 10, s.z * 10).height * 0.1f);
            std::string out = b;
            for (auto& [k, c] : seen) out += " " + k + ":" + std::to_string(c * 100 / 9);
            return out;
        }));
    }
    for (auto& j : jobs) puts(j.get().c_str()), fflush(stdout);
}
