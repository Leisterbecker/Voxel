// cliffsurf outdir x z name [x z name ...] : surf (D-R33) around places in m, with and without its impact on cliffs (D-G57). Per place a picture (land and depth, without, with; green = height, red = white water).
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <functional>
#include <future>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <vector>
#define private public
#include "world/WorldGenerator.hpp"
#include "world/Surf.hpp"
#undef private
#include <algorithm>
#include <cmath>
#include <cstdio>
using namespace vox;
static nlohmann::json A(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(A("materials.json"));
    StructureLibrary st; { auto j = A("structures.json"); for (auto& s : j["structures"]) s["variants"] = 1; st.load(j, mats, 6, 0.1f); }
    WorldGenerator g(A("worldgen.json"), A("biomes.json"), A("caves.json"), A("underwater.json"), mats, st, 0.1f, 6);
    Surf::Params p; p.load(A("weather.json")["surf"]);
    std::vector<std::thread> pool; std::mutex mx;
    for (int a = 2; a + 2 < argc; a += 3) pool.emplace_back([&, a] {
        auto depth = [&](float* o, dvec2 c, int n, float sp) { g.seaDepths(o, llround(c.x * 10), llround(c.y * 10), n, (int)lround(sp * 10)); };
        auto walls = [&](u8* o, dvec2 c, int n, float sp) { g.seaWalls(o, llround(c.x * 10), llround(c.y * 10), n, (int)lround(sp * 10)); };
        auto f = Surf::read(dvec2(atof(argv[a]), atof(argv[a + 1])), depth, walls);
        if (!f->sea) { std::lock_guard l(mx); printf("%s: no sea\n", argv[a + 2]); return; }
        auto q = p; q.cliffs = vec2(1e6f, 2e6f);
        const float swell = 2.9f;
        const auto t0 = std::chrono::steady_clock::now();
        auto on = Surf::run(*f, swell, p); const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        auto off = Surf::run(*f, swell, q);
        int slope[6] = {}, shore = 0, changed = 0; double h0 = 0, b0 = 0, h1 = 0, b1 = 0; int nc = 0; float foot = 0;
        std::vector<std::pair<float, int>> best;
        for (int j = 13; j < 243; ++j) for (int i = 13; i < 243; ++i) {
            const int k = i + j * 256; if (f->depth[k] <= 0.05f) continue; float s = 0;
            for (int e : {k - 1, k + 1, k - 256, k + 256}) if (f->depth[e] <= 0.05f) s = std::max(s, (f->depth[k] - f->depth[e]) / 8);
            if (s <= 0) continue; ++shore; ++slope[std::min(int(s / 0.2f), 5)];
            if (s < 0.9f) continue; ++nc, foot += f->depth[k];
            auto rd = [&](const auto& m, int sh, float mul) { return m ? (m->words[2 * k + 1] >> sh & 255) / 255.f * mul : 0.f; };
            h0 += rd(off, 0, 5), b0 += rd(off, 8, 1), h1 += rd(on, 0, 5), b1 += rd(on, 8, 1); best.push_back({rd(on, 8, 1) * rd(on, 0, 5), k});
        }
        if (on && off) for (int k = 0; k < 65536; ++k) changed += on->words[2 * k + 1] != off->words[2 * k + 1];
        std::sort(best.rbegin(), best.rend());
        std::lock_guard l(mx);
        printf("%-12s run %.0f ms; shore cells %d, slope <.2 %d <.4 %d <.6 %d <.8 %d <1 %d more %d; cells changed %d; at cliffs (%d, depth %.1f m): wave %.2f -> %.2f m, white %.2f -> %.2f", argv[a + 2], ms, shore, slope[0], slope[1], slope[2], slope[3], slope[4], slope[5], changed, nc, foot / std::max(nc, 1), h0 / std::max(nc, 1), h1 / std::max(nc, 1), b0 / std::max(nc, 1), b1 / std::max(nc, 1));
        for (int t = 0; t < 2 && t * 40 < (int)best.size(); ++t) { const int k = best[t * 40].second; printf(" | %.0f %.0f", f->corner.x + (k % 256) * 8, f->corner.y + (k / 256) * 8); }
        puts("");
        if (!on) return;
        FILE* o = fopen((std::string(argv[1]) + "/" + argv[a + 2] + ".ppm").c_str(), "wb"); fprintf(o, "P6 768 256 255\n");
        for (int j = 0; j < 256; ++j) for (int v = 0; v < 3; ++v) for (int i = 0; i < 256; ++i) {
            const int k = i + j * 256; const float d = f->depth[k]; u8 c[3];
            const auto& m = v == 1 && off ? off : on; const u32 w = m->words[2 * k + 1];
            if (v == 0) { if (d > 0.05f) c[0] = 20, c[1] = u8(std::max(160 - d * 5, 30.f)), c[2] = u8(std::max(220 - d * 5, 80.f)); else { const float e = std::min(-d / 60.f, 1.f); c[0] = u8(120 + 135 * e), c[1] = u8(130 + 100 * e), c[2] = u8(70 + 150 * e); } }
            else { const float h = (w & 255) / 255.f * 5 / 3, b = (w >> 8 & 255) / 255.f; c[0] = u8(std::min(255 * b, 255.f)), c[1] = u8(std::min(200 * h, 255.f)), c[2] = d > 0.05f ? 110 : 0; }
            fwrite(c, 1, 3, o);
        }
        fclose(o);
    });
    for (auto& t : pool) t.join();
}
