// straitfind x z sizeKm [stepKm] [depths]: the squeezed current of narrow waters (D-U38) around a world position (m).
// Text map, rows = z (north up), columns = x: ' ' land, '.' sea without, '1'..'9' strength, then the strongest places
// (one per 10 km) with strength, axis and, with `depths`, the bed depth there (builds hydrology: slow).
// Without the planet map or without `channels.straits` nothing is found.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/straitfind.cpp /tmp/tools/straitfind
#include <any>
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <sstream>
#include <unordered_map>
#include <nlohmann/json.hpp>
#define private public
#include "world/WorldGenerator.hpp"
#undef private
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Planet.hpp"
#include "world/Structures.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "straitfind x z sizeKm [stepKm] [depths]\n"); return 1; }
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 1, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const UnderwaterDef::Character* ch = nullptr;
    for (const auto& c : gen.uw_.sea) if (c.straitMax > 0.0f) ch = &c;
    if (!ch || !gen.planet()) { fprintf(stderr, "keine Meerengen (channels.straits) oder keine Planetenkarte\n"); return 1; }
    const double cx = atof(argv[1]), cz = atof(argv[2]), size = atof(argv[3]) * 1000.0;
    const double step = (argc > 4 ? atof(argv[4]) : 1.0) * 1000.0;
    const bool depths = argc > 5 && !strcmp(argv[5], "depths");
    const int n = static_cast<int>(size / step);
    struct Hit { double x, z; float s; vec2 ax; };
    std::vector<Hit> hits;
    int sea = 0, strait = 0;
    for (int j = 0; j < n; ++j) {
        std::string row;
        for (int i = 0; i < n; ++i) {
            const double x = cx + (i - n / 2) * step, z = cz + (j - n / 2) * step;
            const dvec2 p = gen.planetPosition(x / vs, z / vs) + gen.shoreWarp(x / vs, z / vs);
            if (gen.planet()->coastDistanceKm(p.x, p.y) <= 0.0f) { row += ' '; continue; }
            ++sea;
            vec2 ax;
            const float s = gen.straitCurrent(*ch, x / vs, z / vs, &ax);
            if (s < 0.05f) { row += '.'; continue; }
            ++strait;
            row += static_cast<char>('0' + std::clamp(static_cast<int>(s * 9.0f + 0.5f), 1, 9));
            hits.push_back({x, z, s, ax});
        }
        printf("%s\n", row.c_str());
    }
    printf("Meer %d Zellen, davon Meerenge %d (%.1f %%)\n", sea, strait, sea ? 100.0 * strait / sea : 0.0);
    std::sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.s > b.s; });
    std::vector<Hit> keep;
    for (const Hit& h : hits) {
        bool near = false;
        for (const Hit& k : keep) near |= std::hypot(h.x - k.x, h.z - k.z) < 10000.0;
        if (!near) keep.push_back(h);
        if (keep.size() >= 15) break;
    }
    for (const Hit& h : keep) {
        printf("(%.0f, %.0f) Stärke %.2f Achse %.0f°", h.x, h.z, h.s, std::atan2(h.ax.y, h.ax.x) * 57.2958f);
        if (depths) {
            const float d = gen.seaLevelVoxels() - gen.surfaceAt(h.x / vs, h.z / vs).height;
            const int c = gen.seaCharacter(h.x / vs, h.z / vs, 0.0f, d);
            printf(" Tiefe %.1f m, %s", d * vs, c >= 0 ? gen.seaCharacterLabel(c).c_str() : "-");
        }
        printf("\n");
        fflush(stdout);
    }
}
