// poilist : all points of interest around 28 places (start, moor, desert, warm coast), one per line. Same list = same places; for
// changes to pointsOfInterest and to how places are built (D-G60).
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <future>
#include <vector>
#include <algorithm>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    std::vector<std::future<std::vector<std::string>>> jobs;
    const int W = 4;
    for (int w = 0; w < W; ++w) jobs.push_back(std::async(std::launch::async, [&gen, w] {
        std::vector<std::string> out; char b[200];
        for (int i = w; i < 28; i += W) {
            // around the start (wall, bridges, forts), and three far climates
            const dvec2 base = i < 16 ? dvec2(0) : i < 20 ? dvec2(-12509, -11319) : i < 24 ? dvec2(44000, 418000) : dvec2(94000, 496720);
            const dvec2 at = base + dvec2((i % 4) * 2300 - 3450, (i < 16 ? i / 4 * 2300 - 3450 : 0));
            for (double r : {1500.0, 350.0}) for (const auto& p : gen.pointsOfInterest(dvec3(at.x * 10, 0, at.y * 10), r * 10)) {
                snprintf(b, 200, "%02d r%d %s %.2f %.2f %.2f", i, int(r), p.kind.c_str(), p.position.x, p.position.y, p.position.z); out.push_back(b);
            }
        }
        return out; }));
    std::vector<std::string> all; for (auto& j : jobs) for (auto& l : j.get()) all.push_back(l);
    std::stable_sort(all.begin(), all.end(), [](auto& a, auto& b) { return a.substr(0, 2) < b.substr(0, 2); });
    for (auto& l : all) puts(l.c_str());
}
