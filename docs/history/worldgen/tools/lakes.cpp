// lakes out.ppm cx cz radiusKm px : regional lakes (D-G25) around (cx, cz) (m): terrain shade, lakes (blue), drained
// basins (green: silted floor, red: notch), lake list
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cstdio>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f; const int levels = 6;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    const double cx = atof(argv[2]), cz = atof(argv[3]), R = atof(argv[4]) * 1000; const int px = atoi(argv[5]);
    const RegionalWater* rw = gen.regionalWater();
    if (!rw) { printf("no regional water map\n"); return 1; }
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<RegionalWater::Lake> lakes;
    rw->lakesNear((cx - R) / vs, (cz - R) / vs, (cx + R) / vs, (cz + R) / vs, lakes);
    std::vector<float> carve((size_t)px * px);
    const i64 step = (i64)std::llround(2 * R / px / vs);
    rw->carveGrid(carve.data(), (i64)std::llround((cx - R) / vs), (i64)std::llround((cz - R) / vs), px, (int)step);
    FILE* f = fopen(argv[1], "wb"); fprintf(f, "P6 %d %d 255\n", px, px);
    for (int j = 0; j < px; ++j)
        for (int i = 0; i < px; ++i) {
            const double x = cx - R + (i + 0.5) * 2 * R / px, z = cz - R + (j + 0.5) * 2 * R / px;
            const dvec2 p = gen.planetPosition(x / vs, z / vs);
            const float e = gen.planet()->elevationAt(p.x, p.y);
            const float l = rw->lakeLevel(x / vs, z / vs);
            float g = std::clamp(0.25f + e / 2500.0f, 0.0f, 1.0f);
            unsigned char rgb[3] = {(unsigned char)(g * 200), (unsigned char)(g * 190), (unsigned char)(g * 160)};
            if (e < 0) rgb[0] = 20, rgb[1] = 40, rgb[2] = 110;
            const float cv = carve[(size_t)i + (size_t)j * px] * vs;
            if (cv > 0.5f) rgb[0] = 90, rgb[1] = 150, rgb[2] = 60;   // silted-up floor
            if (cv < -0.5f) rgb[0] = 220, rgb[1] = 60, rgb[2] = 40;  // notch
            if (l > -1e29f) rgb[0] = 40, rgb[1] = 110, rgb[2] = 230;
            fwrite(rgb, 1, 3, f);
        }
    fclose(f);
    std::sort(lakes.begin(), lakes.end(), [](auto& a, auto& b) { return a.areaKm2 > b.areaKm2; });
    double total = 0;
    for (auto& l : lakes) total += l.areaKm2;
    printf("%zu lakes, %.1f km2 water (%.2f %% of the area), %.1f s\n", lakes.size(), total, 100 * total / (4 * R * R / 1e6),
           std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    for (size_t i = 0; i < lakes.size() && i < 400; ++i) {
        auto& l = lakes[i];
        printf("  %7.2f km2  level %6.1f m  depth %5.1f m  extent %5.1f x %5.1f km  pit (%.0f, %.0f) m  catchment %.0f km2  outlet (%.0f, %.0f)\n", l.areaKm2,
               l.level * vs, l.maxDepth * vs, (l.boxMax.x - l.boxMin.x) * vs / 1000, (l.boxMax.y - l.boxMin.y) * vs / 1000, l.pit.x * vs, l.pit.y * vs, l.catchment, l.outlet.x * vs, l.outlet.y * vs);
    }
}
