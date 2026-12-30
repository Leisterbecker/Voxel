// lanefollow [x z [direction [radius]]] : a tornado walks through the forest (D-W60), checked without a GPU. Its lane grows as in
// the game; after every step only the chunks of WorldGenerator::stormChanges are made anew. In the end they must be the same as
// chunks made from the finished lane without any memory. Prints per step: chunks, time; then how many trees fell, which way.
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/StormWatch.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <thread>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    const double x = argc > 2 ? atof(argv[1]) : -188, z = argc > 2 ? atof(argv[2]) : -275;
    const float dir = glm::radians(argc > 3 ? float(atof(argv[3])) : 90.0f), radius = argc > 4 ? float(atof(argv[4])) : 30.0f;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st;
    auto j = loadAsset("structures.json");
    for (auto& c : j) for (auto& v : c) if (v.is_object() && v.contains("variants") && v["variants"].is_number()) v["variants"] = std::min(v["variants"].get<int>(), 2);
    st.load(j, mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double y0 = gen.surfaceAt(x * 10, z * 10).height;
    std::map<std::array<i64, 3>, WorldGenerator::Result> world;
    const double R = 70.0; // m around the place
    for (i64 cz = i64(std::floor((z - R) / 3.2)); cz <= i64((z + R) / 3.2); ++cz) for (i64 cy = i64(y0 / 32) - 5; cy <= i64(y0 / 32) + 11; ++cy) for (i64 cx = i64(std::floor((x - R) / 3.2)); cx <= i64((x + R) / 3.2); ++cx) world[{cx, cy, cz}];
    const auto make = [&](const std::vector<std::pair<std::array<i64, 3>, WorldGenerator::Result*>>& todo) {
        std::atomic<size_t> next{0}; std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < todo.size();) *todo[k].second = gen.generate(0, {todo[k].first[0], todo[k].first[1], todo[k].first[2]}); });
        for (auto& t : pool) t.join();
    };
    std::vector<std::pair<std::array<i64, 3>, WorldGenerator::Result*>> all;
    for (auto& [k, r] : world) all.emplace_back(k, &r);
    make(all);
    printf("%zu chunks around %.0f %.0f\n", world.size(), x, z);
    StormWatch watch; watch.params.load(loadAsset("weather.json").at("stormDamage"));
    StormWatch::Now now; now.hours = 10, now.at = dvec2(x + 400, z + 400);
    std::shared_ptr<const StormDamage> have = std::make_shared<StormDamage>();
    std::array<double, WorldGenerator::STORM_LEVELS> reach; reach.fill(4500.0);
    const dvec2 on(std::sin(dir), -std::cos(dir));
    int steps = 0; double worst = 0.0;
    for (double t = -25.0; t < 26.0; t += 0.1) { // 9 m/s
        StormWatch::Funnel f{dvec2(x, z) + on * (9.0 * t), radius, t > 25.0 ? 0.0f : 45.0f};
        if (!watch.whirl(0.1f, f, now, 0.1f, nullptr)) continue;
        const auto want = watch.state();
        const auto t0 = std::chrono::steady_clock::now();
        const auto lists = gen.stormChanges(*have, *want, dvec2(x, z) * 10.0, reach);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); worst = std::max(worst, ms);
        gen.setStorm(want), have = want;
        std::vector<std::pair<std::array<i64, 3>, WorldGenerator::Result*>> todo;
        for (const auto& c : lists[0]) if (const auto it = world.find({c.x, c.y, c.z}); it != world.end()) todo.emplace_back(it->first, &it->second);
        make(todo);
        printf("  %.1f s: %zu chunks change on level 0, %zu of them here, list %.0f ms\n", t, lists[0].size(), todo.size(), ms), ++steps;
    }
    // The same lane, but nothing remembered fits it.
    auto fresh = std::make_shared<StormDamage>(*have); fresh->version += 1000; fresh->blows.back().spare += 0.001f; gen.setStorm(fresh);
    std::map<std::array<i64, 3>, WorldGenerator::Result> check; std::vector<std::pair<std::array<i64, 3>, WorldGenerator::Result*>> again;
    for (const auto& [k, r] : world) again.emplace_back(k, &check[k]);
    make(again);
    size_t wrong = 0;
    const auto get = [](const WorldGenerator::Result& c, int i) { return c.chunk ? c.chunk->get(i & 31, i >> 5 & 31, i >> 10) : c.uniform; };
    for (const auto& [k, r] : world) for (int i = 0; i < 32768; ++i) if (get(r, i) != get(check[k], i)) { ++wrong; break; }
    // Which way they lie, right and left of the path.
    std::array<std::array<int, 8>, 2> rose{}; int fell = 0, limbs = 0;
    for (const auto& w : gen.stormWrecksNear(dvec3(x * 10, y0, z * 10), 2500.0)) {
        const dvec2 d(w.at.x - x * 10, w.at.z - z * 10), way(w.top.x - w.at.x, w.top.z - w.at.z); const dvec2 right(-on.y, on.x);
        if (std::string(w.kind) == "Ast verloren") { ++limbs; continue; }
        const double a = std::atan2(glm::dot(way, right), glm::dot(way, on)); ++fell, ++rose[glm::dot(d, right) > 0][int(std::floor(a / 0.785398 + 0.5) + 8) % 8];
    }
    printf("%d trees down, %d lost a limb within 250 m\n", fell, limbs);
    for (int s = 0; s < 2; ++s) { printf("  %s of the path: ahead %d, ahead-right %d, right %d, back-right %d, back %d, back-left %d, left %d, ahead-left %d\n", s ? "right" : "left", rose[s][0], rose[s][1], rose[s][2], rose[s][3], rose[s][4], rose[s][5], rose[s][6], rose[s][7]); }
    // The forest closes it after a year, once the player is out of sight.
    const auto wait = [&](double days, double away) { now.at = dvec2(x + away, z); now.gust = 0.0f; for (double h = 0; h < days * 24; h += 0.2) now.hours += 0.2, watch.update(0.1f, now, 0.1f, nullptr); return watch.state()->blows.size(); };
    const size_t early = wait(30, 5000), near = wait(11, 900), gone = wait(0.1, 5000);
    const bool heals = early == 1 && near == 1 && gone == 0; wrong += !heals;
    printf("lanes left: %zu after 30 days, %zu after 41 days nearby, %zu once the player is away: %s\n", early, near, gone, heals ? "ok" : "WRONG");
    printf("%d steps, list at most %.0f ms, %zu chunks WRONG\n", steps, worst, wrong);
    return wrong != 0;
}
