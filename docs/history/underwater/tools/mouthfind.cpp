// mouthfind x0 z0 sizeKm stepM: river mouths (D-U23) in a box: cells where the brackish plume is strongest (estuaryAt > 0.9),
// one line per 300 m cluster, with ground, water and the sea character there. Also an ASCII map of the plume around the first.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/mouthfind.cpp /tmp/tools/mouthfind
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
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
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double x0 = atof(argv[1]), z0 = atof(argv[2]), size = atof(argv[3]) * 1000, step = atof(argv[4]);
    std::vector<std::pair<double, double>> found;
    for (double z = z0 - size / 2; z <= z0 + size / 2; z += step)
        for (double x = x0 - size / 2; x <= x0 + size / 2; x += step) {
            float hw = 0;
            const float e = gen.estuaryAt(x / vs, z / vs, &hw);
            if (e < 0.9f) continue;
            bool near = false;
            for (auto& f : found) near |= std::hypot(f.first - x, f.second - z) < 300;
            if (near) continue;
            found.push_back({x, z});
            const auto s = gen.surfaceAt(x / vs, z / vs);
            const float depth = gen.seaLevelVoxels() - s.height;
            const int c = depth > 0 ? gen.seaCharacter(x / vs, z / vs, 0.0f, depth) : -1;
            printf("%.0f %.0f river %.1f m wide, plume %.2f ground %.1f water %.1f %s\n", x, z, 2 * hw * vs, e, s.height * vs, s.water * vs,
                   c >= 0 ? gen.seaCharacterLabel(c).c_str() : "land");
        }
    if (found.empty()) return 0;
    // Map 3 x 3 km around the first: # land, ~ river/lake, B brackish sea, . other sea.
    const double cx = found[0].first, cz = found[0].second;
    for (double z = cz - 1500; z <= cz + 1500; z += 60) {
        for (double x = cx - 1500; x <= cx + 1500; x += 30) {
            const auto s = gen.surfaceAt(x / vs, z / vs);
            const float depth = gen.seaLevelVoxels() - s.height;
            char ch = '#';
            if (s.water > s.height && s.water > gen.seaLevelVoxels() + 1) ch = '~';
            else if (depth > 0) ch = '.';
            if (depth > 0 && gen.seaCharacterLabel(gen.seaCharacter(x / vs, z / vs, 0.0f, depth)).rfind("Brack", 0) == 0) ch = 'B';
            putchar(ch);
        }
        putchar('\n');
    }
}
