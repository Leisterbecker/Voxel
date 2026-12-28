// borderwall [km] [step m] [places] : follows the border wall (D-G41) from its point near the start in both directions: position, direction, what is left of it;
// then lists its forts, towers and gates there (with a third argument only these, much faster) and how much of the planet's land has a wall within 10 km.
#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <future>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <vector>
#define private public
#include "world/WorldGenerator.hpp"
#undef private
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include <cstdio>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double km = argc > 1 ? atof(argv[1]) : 3.0, step = argc > 2 ? atof(argv[2]) : 100.0;
    int count = 0, whole = 0, low = 0;
    std::vector<dvec2> line;
    const bool walls = argc < 4; // a third argument: only the places
    for (const double way : {-1.0, 1.0}) {
        dvec2 p = gen.wall_.through;
        for (double at = 0; at <= km * 1000.0; at += 4.0) {
            const auto l = gen.wallLine(p, 1e6);
            if (!l.near) { printf("line ends\n"); break; }
            const dvec2 n = glm::normalize(l.gradient), t(-n.y, n.x);
            static const WorldGenerator::WallSegment none;
            const auto& s = walls ? gen.wallSegmentAt(p, l) : none;
            ++count, whole += s.height > gen.wall_.height * 0.9f, low += s.height > 0.0f;
            line.push_back(p);
            if (walls && std::fmod(at, step) < 4.0) printf("%6.0f m  %.0f %.0f  outer side %.0f deg  ground %.1f  wall %.1f m  ditch %.1f  stretch %.2f\n", at * way, p.x / 10, p.y / 10, glm::degrees(std::atan2(n.x, -n.y)), s.ground / 10, s.height / 10, s.ditch * gen.wall_.ditch / 10, gen.wallStretch(p));
            p += t * (way * 40.0);
            const auto b = gen.wallLine(p, 1e6);
            if (b.near) p -= b.gradient * (b.value / glm::dot(b.gradient, b.gradient));
        }
    }
    printf("# %d pieces of 4 m: %.0f %% whole, %.0f %% standing at all\n", count, 100.0 * whole / count, 100.0 * low / count);
    // Places on the wall: only the cells the line runs through.
    std::set<std::array<i64, 3>> cells;
    for (int t = 0; t < static_cast<int>(gen.poiDefs_.size()); ++t)
        if (const auto& d = gen.poiDefs_[t]; d.seek == WorldGenerator::PoiDef::Seek::Wall)
            for (const dvec2& p : line) cells.insert({t, static_cast<i64>(std::floor(p.x / d.cellSize)), static_cast<i64>(std::floor(p.y / d.cellSize))});
    const std::vector<std::array<i64, 3>> list(cells.begin(), cells.end());
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int k = 0; k < 4; ++k) pool.emplace_back([&] { for (size_t q; (q = next++) < list.size();) gen.poi(static_cast<int>(list[q][0]), list[q][1], list[q][2]); });
    for (auto& t : pool) t.join();
    for (const auto& [t, x, z] : list)
        if (const auto& p = gen.poi(static_cast<int>(t), x, z); p.valid)
            printf("%-12s x %8.0f z %8.0f  ground %5.1f  front to %3d deg  variant %d\n", gen.poiDefs_[t].kind.c_str(), p.center.x / 10, p.center.z / 10, p.center.y / 10, std::array<int, 4>{0, 90, 180, 270}[p.members[0].rotation & 3], p.members[0].variant);
    int land = 0, with = 0;
    Rng rng(7);
    for (int i = 0; i < 4000; ++i) {
        const dvec2 p(rng.range(-2.5e7f, 2.5e7f), rng.range(-2.5e7f, 2.5e7f)), pp = gen.planetPosition(p.x, p.y);
        if (gen.planet_->elevationAt(pp.x, pp.y) < 5) continue;
        ++land;
        const auto l = gen.wallLine(p, 1e5);
        if (l.near && gen.wallStretch(p - l.gradient * (l.value / glm::dot(l.gradient, l.gradient))) > 0.0f) ++with;
    }
    printf("# %.1f %% of the land has a wall within 10 km\n", 100.0 * with / land);
}
