// rocksalt first count : tries seeds ("salt") of the rock map (D-G32): neutral marl within 4.5 km of the start, many
// different rocks within 25 km. Prints the best salts with the rocks and their nearest distance (km).
#include "core/Paths.hpp"
#include "world/Landscape.hpp"
#include "world/Planet.hpp"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <thread>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const auto w = loadAsset("worldgen.json");
    const int seed = w.value("seed", 1337), first = atoi(argv[1]), count = atoi(argv[2]);
    const auto planet = std::make_shared<const PlanetMap>(w["planet"], seed);
    const double cm = planet->cellMeters(); const ivec2 sc = planet->startCell();
    const dvec2 o((sc.x + 0.5) * cm, (sc.y + 0.5) * cm);
    const double nz = planet->latitudeOfRow(sc.y + 1.0) > planet->latitudeOfRow(sc.y) ? -1.0 : 1.0;
    std::vector<std::pair<double, std::string>> res; std::mutex m;
    for (int s = first; s < first + count; ++s) {
        auto d = w["geology"]; d["salt"] = s;
        const LandscapeMap map(d, *planet, seed);
        auto at = [&](double x, double z) { return map.at(o.x + x, o.y + nz * z); };
        bool ok = true;
        for (double r : {0.0, 2000.0, 4500.0}) for (int a = 0; a < 12 && ok; ++a) {
            const LandMix q = at(r * std::cos(a * 0.5236), r * std::sin(a * 0.5236));
            ok = q.type[0] == map.fallback() && q.n == 1;
        }
        if (!ok) continue;
        std::map<int, double> near;
        for (double r = 5000; r <= 25000; r += 1000) for (int a = 0; a < 48; ++a) {
            const double x = r * std::cos(a * 0.1309), z = r * std::sin(a * 0.1309); const LandMix q = at(x, z);
            if (planet->elevationAt(o.x + x, o.y + nz * z) > 0 && q.n && !near.count(q.type[0])) near[q.type[0]] = r / 1000;
        }
        double score = 0; std::string t = "salt " + std::to_string(s) + ":";
        for (auto& [k, r] : near) if (k != map.fallback()) score += 1.5 - r / 25.0, t += " " + map.type(k).name + " " + std::to_string(int(r));
        res.push_back({score, t});
    }
    std::sort(res.rbegin(), res.rend());
    for (size_t i = 0; i < std::min<size_t>(res.size(), 12); ++i) printf("%.2f %s\n", res[i].first, res[i].second.c_str());
    printf("%zu of %d fit\n", res.size(), count);
}
