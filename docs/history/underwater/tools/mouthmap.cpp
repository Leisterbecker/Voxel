// mouthmap x z sizeM cellM [key]: the current channels in front of a river mouth (D-U36), text maps with and without `channels.mouths`
// (or `channels.<key>`, e.g. `straits` for narrow waters, D-U38).
// Per cell: ' ' land, 'b' brackish plume, 'o' channel field, 's' sand, 'm' mixed ground,
// 'g' seagrass, 'r' maerl, '?' other. Then the share of the channel field.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/mouthmap.cpp /tmp/tools/mouthmap
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 5) return 1;
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    auto uw = L("underwater.json");
    auto uwOff = uw;
    const std::string key = argc > 5 ? argv[5] : "mouths";
    for (auto& c : uwOff["sea"]["characters"]) if (c.contains("channels")) c["channels"].erase(key);
    const double x0 = atof(argv[1]), z0 = atof(argv[2]), size = atof(argv[3]), cell = atof(argv[4]);
    const int n = static_cast<int>(size / cell);
    for (int pass = 0; pass < 2; ++pass) {
        WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), pass ? uw : uwOff, mats, st, vs, 6);
        printf("== %s\n", pass ? ("mit " + key).c_str() : "ohne");
        int field = 0, sea = 0;
        std::vector<std::string> rows;
        for (int j = 0; j < n; ++j) {
            std::string row;
            for (int i = 0; i < n; ++i) {
                const double x = x0 - size / 2 + (i + 0.5) * cell, z = z0 - size / 2 + (j + 0.5) * cell;
                const auto s = gen.surfaceAt(x / vs, z / vs);
                const float depth = gen.seaLevelVoxels() - s.height;
                if (depth <= 0 || s.water < gen.seaLevelVoxels() - 1) { row += ' '; continue; }
                ++sea;
                const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, depth);
                const std::string nm = c >= 0 ? gen.seaCharacterLabel(c) : "";
                char ch = '?';
                if (nm.rfind("Brack", 0) == 0) ch = 'b';
                else if (nm.rfind("Strömungsrinnen", 0) == 0) ch = 'o', ++field;
                else if (nm == "Sandgrund") ch = 's';
                else if (nm.rfind("Mischgrund", 0) == 0) ch = 'm';
                else if (nm == "Seegraswiese") ch = 'g';
                else if (nm.rfind("Ma", 0) == 0) ch = 'r';
                row += ch;
            }
            rows.push_back(row);
        }
        for (auto& r : rows) printf("|%s|\n", r.c_str());
        printf("Meer %d Zellen, Rinnenfeld %d (%.0f %%)\n", sea, field, sea ? 100.0 * field / sea : 0.0);
    }
}
