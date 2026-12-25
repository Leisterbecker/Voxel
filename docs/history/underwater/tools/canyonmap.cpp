// Canyon check (D-U14): find the continental slope along a ray from the start (planet map, 40 km off the coast), then
// hillshade the sea floor around it (out.ppm) and the canyon cut against a generator without canyons (out.ppm.cut.ppm,
// red = cut / 400 m, green = cut / 60 m, blue = built up / 30 m: reefs D-U16); prints a depth row through the middle.
// The comparison world has no canyons, seamounts (D-U15) or reefs. FULL=1 puts canyons and reef systems everywhere.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/canyonmap.cpp /tmp/tools/canyonmap
// Run from the repo root: canyonmap out.ppm [dirDeg] [sizeKm] [stepM] [cx cz]   (dir 0 = +x, 90 = +z; ≈ 4 min for 40 km at 120 m)
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <vector>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    auto uwOn = L("underwater.json"); if (getenv("FULL")) { uwOn["sea"]["canyons"]["share"] = 1.5; uwOn["sea"]["reefs"]["barrier"]["share"] = 1.5; uwOn["sea"]["reefs"]["atolls"]["share"] = 1.5; }
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), uwOn, mats, st, vs, 6);
    auto uwOff = L("underwater.json"); uwOff["sea"]["canyons"]["enabled"] = false; uwOff["sea"]["seamounts"]["enabled"] = false; uwOff["sea"]["reefs"]["enabled"] = false;
    WorldGenerator off(L("worldgen.json"), L("biomes.json"), L("caves.json"), uwOff, mats, st, vs, 6);
    const double dir = (argc > 2 ? atof(argv[2]) : 90.0) * 3.14159265 / 180.0;
    const double sizeKm = argc > 3 ? atof(argv[3]) : 60.0, step = argc > 4 ? atof(argv[4]) : 100.0;
    auto depthAt = [&](double x, double z) { return (gen.seaLevelVoxels() - gen.surfaceAt(x / vs, z / vs).height) * vs; };
    double cx = 0, cz = 0;
    if (argc > 6) { cx = atof(argv[5]); cz = atof(argv[6]); }
    else {
        for (double r = 0; r < 4.0e6; r += 1000) { // planet map only: the slope lies 20-60 km off the coast
            const double x = r * std::cos(dir), z = r * std::sin(dir);
            const dvec2 p = gen.planetPosition(x / vs, z / vs);
            if (gen.planet()->coastDistanceKm(p.x, p.y) > 40) { cx = x; cz = z; break; }
        }
    }
    printf("center %.0f %.0f depth %.0f\n", cx, cz, depthAt(cx, cz));
    const int n = static_cast<int>(sizeKm * 1000 / step);
    std::vector<float> d(n * n), c(n * n);
    std::vector<std::future<void>> jobs;
    for (int t = 0; t < 16; ++t) jobs.push_back(std::async(std::launch::async, [&, t] {
        for (int j = t; j < n; j += 16) for (int i = 0; i < n; ++i)
        {   const double x = cx + (i - n / 2) * step, z = cz + (j - n / 2) * step;
            d[j * n + i] = depthAt(x, z);
            c[j * n + i] = d[j * n + i] - (off.seaLevelVoxels() - off.surfaceAt(x / vs, z / vs).height) * vs; }
    }));
    for (auto& f : jobs) f.get();
    FILE* f = fopen(argv[1], "wb"); fprintf(f, "P6 %d %d 255\n", n, n);
    float lo = 1e9, hi = -1e9;
    for (float v : d) { lo = std::min(lo, v); hi = std::max(hi, v); }
    printf("depth %.0f .. %.0f\n", lo, hi);
    for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
        const float v = d[j * n + i];
        const float dx = d[j * n + std::min(i + 1, n - 1)] - d[j * n + std::max(i - 1, 0)], dz = d[std::min(j + 1, n - 1) * n + i] - d[std::max(j - 1, 0) * n + i];
        const float shade = std::clamp(0.6f + (dx - dz) / (2.0f * (float)step) * 2.5f, 0.0f, 1.0f); // light from the NW onto the bed
        unsigned char c[3];
        if (v <= 0) { c[0] = 90 * shade + 60; c[1] = 140 * shade + 50; c[2] = 60 * shade + 30; }
        else { const float t = std::clamp(v / 3000.0f, 0.0f, 1.0f); c[0] = (1 - t) * 120 * shade + 10; c[1] = ((1 - t) * 170 + 40) * shade + 10; c[2] = (230 - 120 * t) * shade + 20; }
        fwrite(c, 1, 3, f);
    }
    fclose(f);
    printf("row:"); for (int i = 0; i < n; i += std::max(1, n / 64)) printf(" %.0f", d[(n / 2) * n + i]); printf("\n");
    printf("cutrow:"); for (int i = 0; i < n; i += std::max(1, n / 64)) printf(" %.1f", c[(n / 2) * n + i]); printf("\n");
    float cmax = 0; for (float v : c) cmax = std::max(cmax, v);
    printf("cut max %.0f m\n", cmax);
    f = fopen((std::string(argv[1]) + ".cut.ppm").c_str(), "wb"); fprintf(f, "P6 %d %d 255\n", n, n);
    for (float v : c) { unsigned char q[3] = {(unsigned char)std::clamp(v / 400.0f * 255.0f, 0.0f, 255.0f), (unsigned char)std::clamp(v / 60.0f * 255.0f, 0.0f, 255.0f), (unsigned char)std::clamp(-v / 30.0f * 255.0f, 0.0f, 255.0f)}; fwrite(q, 1, 3, f); }
    fclose(f);
}
