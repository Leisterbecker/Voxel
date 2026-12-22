// Finds test spots under water around a position: per lake character and for rivers the nearest column with a given
// depth window, plus a camera spot on the bank looking at it. Usage: uwfind x z radius [minDepth maxDepth]
// Build like uwhash.cpp; run from the repo root.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double cx = atof(argv[1]), cz = atof(argv[2]), r = atof(argv[3]);
    const float dMin = argc > 4 ? atof(argv[4]) : 2.0f, dMax = argc > 5 ? atof(argv[5]) : 6.0f;
    std::map<std::string, int> found;
    for (double d = 0; d <= r; d += 12)
        for (int k = 0, n = std::max(1, int(d * 6.283 / 12)); k < n; ++k) {
            const double a = k * 6.283 / n, x = cx + std::cos(a) * d, z = cz + std::sin(a) * d;
            const auto s = gen.surfaceAt(x / vs, z / vs);
            const float depth = (s.water - s.height) * vs;
            if (depth < dMin || depth > dMax || s.water <= gen.seaLevelVoxels()) continue;
            std::string key = s.river > 0.3f ? "Fluss" : gen.lakeCharacterLabel(gen.lakeCharacter(x / vs, z / vs, s.water, s.biome));
            if (found[key]++ >= 2) continue;
            // Camera: 6 m back towards the nearest dry ground, 1.6 m above the water, looking at the spot.
            double bx = x, bz = z; bool dry = false;
            for (double rr = 2; rr < 60 && !dry; rr += 2)
                for (int j = 0; j < 16 && !dry; ++j) {
                    const double px = x + std::cos(j * 0.3927) * rr, pz = z + std::sin(j * 0.3927) * rr;
                    const auto q = gen.surfaceAt(px / vs, pz / vs);
                    if (q.height > q.water) bx = px, bz = pz, dry = true;
                }
            printf("%-12s spot %.1f %.1f depth %.1f water %.2f  bank %.1f %.1f\n", key.c_str(), x, z, depth, s.water * vs, bx, bz);
        }
}
