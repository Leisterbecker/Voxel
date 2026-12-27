// avalanches x z [snow line m] [count] : camera places around a point (m) from which the first `avalanche now` of the game is seen freely (D-W50).
// Build with docs/history/worldgen/tools/build.sh.
#include "core/Paths.hpp"
#include "world/Avalanche.hpp"
#include "world/FarField.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <chrono>
#include <cstdio>
#include <nlohmann/json.hpp>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const dvec2 at(atof(argv[1]), atof(argv[2]));
    const float line = argc > 3 ? static_cast<float>(atof(argv[3])) : -1e5f;
    const int count = argc > 4 ? atoi(argv[4]) : 3;
    Avalanche::Terrain t;
    t.cells = [&](dvec2 c, int n, float spacing, Avalanche::Cell* out) {
        std::vector<FarSample> s(static_cast<size_t>(n) * n);
        const int step = static_cast<int>(std::lround(spacing * 10.0f));
        gen.farGrid(static_cast<i64>(std::floor(c.x * 10)), static_cast<i64>(std::floor(c.y * 10)), n, step, s.data());
        for (size_t i = 0; i < s.size(); ++i) out[i] = {s[i].height * 0.1f, s[i].trees, mats.isLiquid(s[i].ground)};
    };
    t.exact = [&](dvec2 p) { return static_cast<float>(gen.climateAt(p.x * 10, p.y * 10).height * 0.1); };
    Avalanche::Params p;
    const auto w = loadAsset("weather.json");
    if (w.contains("avalanche")) p.load(w.at("avalanche"));
    // Camera places around it: what the first `avalanche now` of the game finds from there, seen freely.
    Rng places(5);
    int shown = 0;
    for (int i = 0; i < 400 && shown < count; ++i) {
        const dvec2 xz = at + dvec2(places.range(-2500.0f, 2500.0f), places.range(-2500.0f, 2500.0f));
        const dvec3 eye(xz.x, t.exact(xz) + 2.5, xz.y);
        const auto t0 = std::chrono::steady_clock::now();
        const auto r = Avalanche::find(p, t, xz, [&](float a) { return a > line ? 1.0f : 0.0f; }, Rng(0xA7A1ull).next());
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (!r) continue;
        int seen = 0, all = 0;
        double nearest = 1e9;
        for (size_t k = 0; k < r->nodes.size(); k += 3) {
            const dvec3 to = r->nodes[k].position + dvec3(0.0, 6.0, 0.0);
            nearest = std::min(nearest, glm::length(to - eye));
            bool open = true;
            for (int q = 1; q < 40 && open; ++q) {
                const dvec3 w = glm::mix(eye, to, q / 40.0);
                open = t.exact(dvec2(w.x, w.z)) < w.y;
            }
            seen += open;
            ++all;
        }
        const auto &top = r->nodes.front().position, &foot = r->nodes.back().position;
        const dvec3 mid = 0.5 * (top + foot) - eye;
        if (seen * 10 < all * 9 || nearest < 180.0 || nearest > 800.0 || std::abs(mid.y) > 0.45 * glm::length(dvec2(mid.x, mid.z))) continue;
        ++shown;
        float fast = 0;
        for (const auto& n : r->nodes) fast = std::max(fast, n.speed);
        const auto &a = r->nodes.front().position, &b = r->nodes.back().position;
        const dvec3 look = 0.5 * (a + b) - eye;
        printf("--pos %.1f,%.1f,%.1f --look %.0f,%.0f : %.0f ms, drop %.0f m, length %.0f m, %.0f s, up to %.0f m/s, half width %.0f m, nearest %.0f m, from %.0f %.0f %.0f to %.0f %.0f %.0f\n", eye.x,
               eye.y, eye.z, glm::degrees(std::atan2(look.x, -look.z)), glm::degrees(std::atan2(look.y, glm::length(dvec2(look.x, look.z)))), ms, r->drop, r->length(), r->duration(), fast,
               r->nodes[r->nodes.size() / 2].half, nearest, a.x, a.y, a.z, b.x, b.y, b.z);
    }
}
