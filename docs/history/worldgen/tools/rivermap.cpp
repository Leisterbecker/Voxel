// rivermap outdir < commands : great rivers (D-G47) before the fine hydrology, seconds per picture
//   l [minKm]                     list the rivers that reach the sea: world km of the mouth and the source, discharge, length
//   s name cx cz halfM [px]       shaded relief around world meters (cx, cz) with the water of the great rivers
//   b cx cz m n                  biomes of n columns along x (with the fine hydrology)
//   p cx cz km                    profile of the ground along the x axis (m)
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <atomic>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <vector>
#define private public // baseHeight, landforms
#include "world/WorldGenerator.hpp"
#undef private
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <thread>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); std::function<void(nlohmann::json&)> one = [&](nlohmann::json& v) { if (v.is_object() && v.contains("variants")) v["variants"] = 1; for (auto& c : v) if (c.is_structured()) one(c); }; one(j); // only the names matter here
      st.load(j, mats, 6, 0.1f); }
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    std::string c;
    while (std::cin >> c) {
        const auto t0 = std::chrono::steady_clock::now();
        if (c == "l") {
            float least; std::cin >> least;
            for (const auto& m : gen.greatRivers()->mouths()) {
                if (!m.sea || m.lengthKm < least) continue;
                auto wrap = [](double v) { return v - 5.0e6 * std::round(v / 5.0e6); };
                const dvec2 a = gen.worldPosition(m.pos) * 0.1, b = gen.worldPosition(m.head) * 0.1;
                const auto cl = gen.planet()->climateAt(m.pos.x, m.pos.y);
                printf("%6.0f m3/s %5.0f km %s mouth %8.1f %8.1f km  source %8.1f %8.1f km  %5.1f C %5.0f mm\n", m.discharge, m.lengthKm, m.delta ? "delta " : "funnel", wrap(a.x) / 1000, wrap(a.y) / 1000, wrap(b.x) / 1000, wrap(b.y) / 1000, cl.tempMean, cl.precip);
            }
        } else if (c == "s") {
            std::string name; double cx, cz, H; int n = 900; std::string rest;
            std::cin >> name >> cx >> cz >> H; std::getline(std::cin, rest); if (!rest.empty()) sscanf(rest.c_str(), "%d", &n);
            const double s = 2 * H / n;
            std::vector<float> h(size_t(n + 1) * (n + 1)), w(h.size());
            std::atomic<int> row{0}; std::vector<std::thread> t;
            for (int k = 0; k < 4; ++k) t.emplace_back([&] { for (int j; (j = row++) <= n;) for (int i = 0; i <= n; ++i) {
                const double x = (cx - H + i * s) * 10, z = (cz - H + j * s) * 10; const auto r = gen.sampleRaw(x, z, false); float mm;
                const float b = gen.landforms(x, z, gen.baseHeight(r, mm), r); const size_t k2 = i + size_t(j) * (n + 1);
                GreatRivers::Site g; const float lv = gen.lastGreatRiver(x, z, g) ? g.level : -1e30f;
                h[k2] = (b - gen.seaLevel_) * 0.1f, w[k2] = std::max(0.0f, lv); } });
            for (auto& x : t) x.join();
            FILE* f = fopen((std::string(argv[1]) + "/" + name + ".ppm").c_str(), "wb"); fprintf(f, "P6 %d %d 255\n", n, n);
            for (int j = 0; j < n; ++j) for (int i = 0; i < n; ++i) {
                const size_t k = i + size_t(j) * (n + 1); const float e = h[k];
                const float ex = std::clamp(float(1.5 + s / 12.0), 1.5f, 8.0f); // exaggerated when seen from far
                const float dx = (h[k + 1] - e) / s * ex, dz = (h[k + n + 1] - e) / s * ex;
                const vec3 nn = glm::normalize(vec3(-dx, 1, -dz)); const float l = std::max(0.f, glm::dot(nn, glm::normalize(vec3(-1, 1.4f, -.6f))));
                u8 q[3] = {u8(l * 235), u8(l * 235), u8(l * 225)};
                if (e < w[k]) { const float d = std::exp((e - w[k]) / (w[k] > 0 ? 6.0f : 40.0f)); q[0] = u8(20 + 70 * d), q[1] = u8(50 + 120 * d), q[2] = u8((w[k] > 0 ? 150 : 110) + 100 * d); }
                else { const float up = std::min(e / 900.0f, 1.0f), lo = std::exp(-e / 3.0f); q[0] = u8(q[0] * (0.62f + 0.3f * up + 0.2f * lo)), q[1] = u8(q[1] * (0.85f - 0.05f * up)), q[2] = u8(q[2] * (0.5f + 0.35f * up)); }
                fwrite(q, 1, 3, f); }
            fclose(f);
        } else if (c == "b") { // b cx cz m n: n columns along x with their biome
            double cx, cz, m; int n; std::cin >> cx >> cz >> m >> n;
            for (int i = 0; i < n; ++i) { const double x = (cx + (i - n / 2) * m / n) * 10, z = cz * 10; const auto r = gen.sampleRaw(x, z, true); const auto k = gen.compose(r, x, z, false); GreatRivers::Site g; const bool on = gen.greatRiverAt(x, z, gen.seaLevel_, g);
                printf("%8.0f up %6.2f water %6.2f kind %d %-16s", x / 10, (k.height - gen.seaLevel_) * .1f, k.water < -1e29f ? -99.f : (k.water - gen.seaLevel_) * .1f, k.waterKind, gen.surface_[k.biome].name.c_str());
                if (on) printf(" plain %.2f fan %.2f tidal %.2f brine %.2f kind %d off %.0f half %.0f inner %.2f", g.plain, g.fan, g.tidal, g.brine, g.kind, g.dist - g.half, g.half, g.inner);
                printf("\n"); }
        } else if (c == "p") {
            double cx, cz, km; std::cin >> cx >> cz >> km;
            for (int i = -30; i <= 30; ++i) { const double x = (cx + i * km * 1000 / 60) * 10, z = cz * 10; const auto r = gen.sampleRaw(x, z, false); float mm; const float b0 = gen.baseHeight(r, mm), a = gen.landforms(x, z, b0, r, false), b = gen.landforms(x, z, b0, r);
                GreatRivers::Site g; gen.lastGreatRiver(x, z, g); printf("%8.0f %7.1f -> %7.1f level %7.1f dist %6.0f half %5.0f plain %.2f fan %.2f\n", x / 10, (a - gen.seaLevel_) * .1f, (b - gen.seaLevel_) * .1f, g.level, g.dist, g.half, g.plain, g.fan); }
        }
        printf("%s: %.1f s\n", c.c_str(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count()); fflush(stdout);
    }
}
