// chanmap x z sizeM cellM: text map of the relief the current channels (D-U34) add: bed height minus the bed of a second
// generator without `channels`. Rows = z (north up), columns = x. ' .:-=+' raise, 'o O #' lowered (channels), '?' other character.
// Then a 0.1-m profile of 6 m along x at the centre (ripples must be smooth, no column noise).
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/chanmap.cpp /tmp/tools/chanmap
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 5) { fprintf(stderr, "chanmap x z sizeM cellM\n"); return 1; }
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 1, vs);
    nlohmann::json uw = L("underwater.json"), flat = uw;
    for (auto& c : flat["sea"]["characters"]) c.erase("channels");
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), uw, mats, st, vs, 6);
    WorldGenerator ref(L("worldgen.json"), L("biomes.json"), L("caves.json"), flat, mats, st, vs, 6);
    const double cx = atof(argv[1]), cz = atof(argv[2]), size = atof(argv[3]), cell = atof(argv[4]);
    const int n = static_cast<int>(size / cell);
    const std::string up = " .:-=+*", down = "ooOO##";
    for (int j = 0; j < n; ++j) {
        std::string row;
        for (int i = 0; i < n; ++i) {
            const double x = cx + (i - n / 2) * cell, z = cz + (j - n / 2) * cell;
            const float h = gen.surfaceAt(x / vs, z / vs).height, r = ref.surfaceAt(x / vs, z / vs).height;
            const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, gen.seaLevelVoxels() - h);
            const float d = (h - r) * vs;
            if (c < 0 || gen.seaCharacterLabel(c).rfind("Strömung", 0) != 0) row += '?';
            else if (d >= 0) row += up[std::min<int>(up.size() - 1, static_cast<int>(d / 0.15f))];
            else row += down[std::min<int>(down.size() - 1, static_cast<int>(-d / 0.5f))];
        }
        printf("%s\n", row.c_str());
    }
    for (int i = 0; i < 60; ++i) {
        const double x = cx + i * 0.1;
        printf("%.2f ", (gen.surfaceAt(x / vs, cz / vs).height - ref.surfaceAt(x / vs, cz / vs).height) * vs);
    }
    printf("\n");
}
