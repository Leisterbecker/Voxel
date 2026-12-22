// Elevation maps (planet map, bicubic) 120 km around given cells, with the cell marked. Args: name i j ...
// Build like uwhash.cpp; run from the repo root.
#include "core/Paths.hpp"
#include "world/Planet.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
using namespace vox;
int main(int argc, char** argv) {
    auto wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    PlanetMap pm(wg["planet"], wg["terrain"].value("seed", wg.value("seed", 1337)));
    const double cm = pm.cellMeters();
    for (int a = 1; a + 2 < argc; a += 3) {
        const int ci = std::stoi(argv[a + 1]), cj = std::stoi(argv[a + 2]);
        const int N = 480; const double span = 120000.0;
        std::string fn = std::string(argv[a]) + ".ppm";
        FILE* f = fopen(fn.c_str(), "wb"); fprintf(f, "P6 %d %d 255\n", N, N);
        for (int y = 0; y < N; ++y) for (int x = 0; x < N; ++x) {
            const double px = (ci + 0.5) * cm + (x - N / 2) * span / N, pz = (cj + 0.5) * cm + (y - N / 2) * span / N;
            const float e = pm.elevationAt(px, pz);
            float r, g, b;
            if (e < 0) { const float t = std::min(-e / 800.0f, 1.0f); r = 0.35f - 0.3f * t; g = 0.6f - 0.45f * t; b = 0.85f - 0.45f * t; }
            else { const float t = std::min(e / 1500.0f, 1.0f); r = 0.35f + 0.5f * t; g = 0.6f + 0.1f * t - 0.3f * t * t; b = 0.3f + 0.4f * t * t; }
            const bool mark = std::abs(x - N / 2) + std::abs(y - N / 2) < 5 || (std::abs(std::hypot(x - N / 2.0, y - N / 2.0) - 40) < 0.7); // ring = 10 km
            if (mark) r = 1, g = 0, b = 1;
            unsigned char c[3] = {(unsigned char)(r * 255), (unsigned char)(g * 255), (unsigned char)(b * 255)};
            fwrite(c, 1, 3, f);
        }
        fclose(f);
    }
}
