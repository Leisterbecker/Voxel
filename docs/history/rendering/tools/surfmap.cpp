// Surf map around a place (world m): x z out.ppm [swell]. Red: foam, green: height, blue: crest lines; brightness of the ground: depth.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/Surf.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <bit>
#include <chrono>
#include <cstdio>
using namespace vox;
static const float WIND = std::getenv("WIND") ? (float)atof(std::getenv("WIND")) : 4.0f; // m/s
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    for (int a = 1; a + 2 < argc; a += 3) {
        Surf s; s.params.load(L("weather.json")["surf"]);
        auto t0 = std::chrono::steady_clock::now();
        s.update(dvec2(atof(argv[a]), atof(argv[a + 1])), WIND, [&](float* o, dvec2 c, int n, float sp) { auto q = std::chrono::steady_clock::now(); gen.seaDepths(o, std::llround(c.x / vs), std::llround(c.y / vs), n, (int)std::lround(sp / vs)); fprintf(stderr, "depths n %d: %.0f ms\n", n, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - q).count()); }, [&](u8* o, dvec2 c, int n, float sp) { gen.seaWalls(o, std::llround(c.x / vs), std::llround(c.y / vs), n, (int)std::lround(sp / vs)); }, [](auto f) { f(); });
        s.update(dvec2(atof(argv[a]), atof(argv[a + 1])), WIND, {}, {}, [](auto f) { f(); });
        printf("%.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
        auto m = s.map();
        if (!m) { puts("no surf"); continue; }
        printf("highest %.2f\n", m->highest);
        FILE* f = fopen(argv[a + 2], "wb"); fprintf(f, "P6\n256 256\n255\n");
        for (int k = 0; k < 65536; ++k) {
            const float T = std::bit_cast<float>(m->words[2 * k]); const u32 w = m->words[2 * k + 1];
            const float d = (w >> 24) / 255.0f; const float ph = T / 8.5f - std::floor(T / 8.5f);
            const int h = std::min(255.0f, (w & 255) * 3.0f);
            unsigned char c[3] = {(unsigned char)std::max<int>((w >> 16) & 255, d * 60), (unsigned char)std::max<int>(h, 120 - d * 110), (unsigned char)(ph < 0.2f ? 255 : 60)};
            fwrite(c, 1, 3, f);
        }
        fclose(f);
    }
}
