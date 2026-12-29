// fingercheck x z sizeKm stepM: where the lava fingers (D-U33) lie and whether young lava is on the land (D-U35). Over a grid:
// sea columns of the volcanic ground with finger relief > 0.5 m (bed minus the bed of a generator without `fingers`), for the
// current data and for `youth` 0 (fingers everywhere), and land columns with a young-lava biome. Per 1-km block one line:
// share of fingers now / before, share of young lava on the land of the block and its neighbours.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/fingercheck.cpp /tmp/tools/fingercheck
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 5) { fprintf(stderr, "fingercheck x z sizeKm stepM\n"); return 1; }
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 1, vs);
    nlohmann::json uw = L("underwater.json"), any = uw, none = uw;
    for (auto& c : any["sea"]["characters"]) if (c.contains("fingers")) c["fingers"]["youth"] = 0.0;
    for (auto& c : none["sea"]["characters"]) c.erase("fingers");
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), uw, mats, st, vs, 6);
    WorldGenerator old(L("worldgen.json"), L("biomes.json"), L("caves.json"), any, mats, st, vs, 6);
    WorldGenerator ref(L("worldgen.json"), L("biomes.json"), L("caves.json"), none, mats, st, vs, 6);
    const double cx = atof(argv[1]), cz = atof(argv[2]), size = atof(argv[3]) * 1000.0, step = atof(argv[4]);
    const int nb = std::max(1, static_cast<int>(size / 1000.0)), per = static_cast<int>(1000.0 / step);
    struct Block { int sea = 0, now = 0, before = 0, land = 0, young = 0; };
    std::vector<Block> b(nb * nb);
    const double x0 = cx - size / 2, z0 = cz - size / 2;
    for (int bj = 0; bj < nb; ++bj)
        for (int bi = 0; bi < nb; ++bi)
            for (int j = 0; j < per; ++j)
                for (int i = 0; i < per; ++i) {
                    const double x = x0 + bi * 1000.0 + i * step, z = z0 + bj * 1000.0 + j * step;
                    const auto s = gen.surfaceAt(x / vs, z / vs);
                    Block& k = b[bj * nb + bi];
                    if (s.height >= gen.seaLevelVoxels()) {
                        ++k.land;
                        const std::string& n = gen.biomeName(s.biome);
                        if (n.find("lava") != std::string::npos && n != "lava_old") ++k.young;
                        continue;
                    }
                    const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, gen.seaLevelVoxels() - s.height);
                    if (c < 0 || gen.seaCharacterLabel(c) != "Vulkangrund") continue;
                    ++k.sea;
                    const float r = ref.surfaceAt(x / vs, z / vs).height;
                    if ((s.height - r) * vs > 0.5f) ++k.now;
                    if ((old.surfaceAt(x / vs, z / vs).height - r) * vs > 0.5f) ++k.before;
                }
    int sNow = 0, sBefore = 0, sSea = 0;
    for (int bj = 0; bj < nb; ++bj)
        for (int bi = 0; bi < nb; ++bi) {
            const Block& k = b[bj * nb + bi];
            int land = 0, young = 0;
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di) {
                    const int u = bi + di, v = bj + dj;
                    if (u < 0 || v < 0 || u >= nb || v >= nb) continue;
                    land += b[v * nb + u].land, young += b[v * nb + u].young;
                }
            sNow += k.now, sBefore += k.before, sSea += k.sea;
            if (k.sea == 0) continue;
            printf("block %7.0f %7.0f  volcanic sea %4d  fingers now %5.1f%%  before %5.1f%%  land near %4d young lava %5.1f%%\n",
                   x0 + bi * 1000.0 + 500, z0 + bj * 1000.0 + 500, k.sea, 100.0 * k.now / k.sea, 100.0 * k.before / k.sea, land,
                   land ? 100.0 * young / land : 0.0);
        }
    printf("all: volcanic sea %d, fingers now %d, before %d\n", sSea, sNow, sBefore);
}
