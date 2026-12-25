// borderwall [km] [step m] : follows the border wall (D-G41) from its point near the start in both directions: position, direction, what is left of it;
// then lists its towers and gates near that stretch and how much of the planet's land has a wall within 10 km.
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
    dvec2 lo(1e18), hi(-1e18);
    for (const double way : {-1.0, 1.0}) {
        dvec2 p = gen.wall_.through;
        for (double at = 0; at <= km * 1000.0; at += 4.0) {
            const auto l = gen.wallLine(p, 1e6);
            if (!l.near) { printf("line ends\n"); break; }
            const dvec2 n = glm::normalize(l.gradient), t(-n.y, n.x);
            const auto& s = gen.wallSegmentAt(p, l);
            ++count, whole += s.height > gen.wall_.height * 0.9f, low += s.height > 0.0f;
            lo = glm::min(lo, p), hi = glm::max(hi, p);
            if (std::fmod(at, step) < 4.0) printf("%6.0f m  %.0f %.0f  outer side %.0f deg  ground %.1f  wall %.1f m  ditch %.1f  stretch %.2f\n", at * way, p.x / 10, p.y / 10, glm::degrees(std::atan2(n.x, -n.y)), s.ground / 10, s.height / 10, s.ditch * gen.wall_.ditch / 10, gen.wallStretch(p));
            p += t * (way * 40.0);
            const auto b = gen.wallLine(p, 1e6);
            if (b.near) p -= b.gradient * (b.value / glm::dot(b.gradient, b.gradient));
        }
    }
    printf("# %d pieces of 4 m: %.0f %% whole, %.0f %% standing at all\n", count, 100.0 * whole / count, 100.0 * low / count);
    const dvec2 mid = (lo + hi) * 0.5;
    for (const auto& p : gen.pointsOfInterest(dvec3(mid.x, 0, mid.y), glm::length(hi - lo) * 0.5 + 500)) if (p.kind == "watchtower" || p.kind == "wall_gate") printf("%s %.0f %.0f %.0f\n", p.kind.c_str(), p.position.x / 10, p.position.y / 10, p.position.z / 10);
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
