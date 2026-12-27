// Where does the sand blow off the crests (D-G52)?  plumeview out.ppm x z [windDir_deg] [shift_m]
// Top view (1024 m, 2 px per cell): hill shading of the ground, the veil in white by density. Prints the time of the two steps and places at the crests.
#include "core/Paths.hpp"
#include "world/SandPlumes.hpp"
#include "world/WorldGenerator.hpp"

#include <chrono>
#include <cstdio>
#include <nlohmann/json.hpp>

using namespace vox;

int main(int argc, char** argv) {
    if (argc < 4) return std::puts("plumeview out.ppm x z [windDir] [shift]"), 1;
    const dvec2 at(atof(argv[2]), atof(argv[3]));
    const double dirDeg = argc > 4 ? atof(argv[4]) : 115.0, a = dirDeg * 0.0174533;
    auto load = [](const char* n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); };
    MaterialRegistry mats;
    mats.loadFromJson(load("materials.json"));
    StructureLibrary structures;
    structures.load(load("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(load("worldgen.json"), load("biomes.json"), load("caves.json"), load("underwater.json"), mats, structures, 0.1f, 6);
    if (argc > 5) gen.setSandShift(static_cast<float>(atof(argv[5])));
    SandPlumes plumes;
    if (const auto w = load("weather.json"); w.contains("sandPlumes")) plumes.params.load(w["sandPlumes"]);
    std::vector<float> ground(256 * 256);
    double ms = 0;
    const auto heights = [&](float* out, dvec2 c, int n, float s) { gen.surfaceHeights(out, c, n, s); };
    const auto run = [&](std::function<void()> job) {
        const auto t = std::chrono::steady_clock::now();
        job();
        ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    };
    const auto step = [&](double angle) {
        const vec2 wind = 14.0f * vec2(std::sin(angle), -std::cos(angle));
        for (int i = 0; i < 2; ++i) plumes.update(at, wind, gen.sandShift(), heights, [&](double x, double z) { return gen.movingSand(x * 10, z * 10); }, run);
    };
    step(a + 1.0);
    std::printf("ground and wind: %.0f ms (with tiles that were missing)\n", ms);
    step(a);
    std::printf("wind alone: %.0f ms\n", ms);
    const auto m = plumes.map();
    if (!m) return std::puts("no crests here"), 0;
    gen.surfaceHeights(ground.data(), m->corner, 256, 4.0f);
    FILE* f = std::fopen(argv[1], "wb");
    std::fprintf(f, "P6 512 512 255\n");
    int covered = 0;
    for (int y = 0; y < 512; ++y)
        for (int x = 0; x < 512; ++x) {
            const int i = std::min(x / 2, 254), j = std::min(y / 2, 254);
            const float h = ground[i + j * 256], gx = (ground[i + 1 + j * 256] - h) / 4, gz = (ground[i + (j + 1) * 256] - h) / 4;
            const float l = 0.5f + 0.9f * (gx * 0.7f + gz * 0.7f), v = ((m->words[i + j * 256] >> 16) & 255) / 255.0f;
            covered += v > 0.1f;
            const vec3 c = glm::mix(vec3(0.86f, 0.68f, 0.42f) * std::clamp(l, 0.1f, 1.2f), vec3(0.2f, 0.4f, 1.0f), v);
            for (int k = 0; k < 3; ++k) std::fputc(static_cast<int>(std::clamp(c[k], 0.0f, 1.0f) * 255), f);
        }
    std::fclose(f);
    // Places to look at: ground of a crest and of the lee behind it, every 150 m.
    for (int j = 20; j < 250; j += 37)
        for (int i = 4; i < 240; ++i)
            if (const u32 w = m->words[i + j * 256]; ((w >> 16) & 255) > 200 && (w >> 24) < 8) {
                const vec2 lee = m->dir * 6.0f;
                std::printf("crest %.0f %.1f %.0f, lee %.0f %.1f %.0f\n", m->corner.x + i * 4, ground[i + j * 256], m->corner.y + j * 4, m->corner.x + (i + lee.x) * 4,
                            ground[static_cast<int>(i + lee.x) + static_cast<int>(j + lee.y) * 256], m->corner.y + (j + lee.y) * 4);
                i += 40;
            }
    std::printf("veil over %.1f %% of the area, strongest %.2f\n", covered / 2621.44, m->strongest);
}
