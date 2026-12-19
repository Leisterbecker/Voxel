// planet relief around the start: elevation profile and local relief (max-min in 10 km) in a 400 km square
#include "core/Paths.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <algorithm>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main() {
    auto wg = loadAsset("worldgen.json");
    PlanetMap pm(wg["planet"], wg.value("seed", 1337));
    ivec2 sc = pm.startCell(); double cm = pm.cellMeters();
    double ox = (sc.x + 0.5) * cm, oz = (sc.y + 0.5) * cm;
    printf("profile x (km: m):");
    for (int k = -100; k <= 100; k += 10) printf(" %d:%.0f", k, pm.elevationAt(ox + k * 1000, oz));
    printf("\n");
    std::vector<float> rel;
    for (int j = -200; j < 200; j += 10) for (int i = -200; i < 200; i += 10) {
        float lo = 1e9, hi = -1e9;
        for (int b = 0; b < 10; ++b) for (int a = 0; a < 10; ++a) { float e = pm.elevationAt(ox + (i + a) * 1000, oz + (j + b) * 1000); lo = std::min(lo, e); hi = std::max(hi, e); }
        if (lo > 0) rel.push_back(hi - lo);
    }
    std::sort(rel.begin(), rel.end());
    printf("local relief in 10 km windows (land): p10 %.0f p50 %.0f p90 %.0f max %.0f m\n", rel[rel.size()/10], rel[rel.size()/2], rel[rel.size()*9/10], rel.back());
}
