// Cave statistics per depth: share of cave air/liquid and of each underground biome on a grid of point queries
// (sampleCaves, the same as the cave map). Usage: cavestats [radius m = 1000] [step m = 10]
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const double radius = argc > 1 ? atof(argv[1]) : 1000.0, stepM = argc > 2 ? atof(argv[2]) : 10.0;
    nlohmann::json settings = loadAsset("settings.json");
    const float vs = settings.value("voxelSize", 0.1f);
    const int levels = settings["world"].value("levels", 6);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    std::vector<double> xs, zs; std::vector<float> hs; std::vector<BiomeId> bs;
    for (double z = -radius; z <= radius; z += stepM)
        for (double x = -radius; x <= radius; x += stepM) {
            const auto s = gen.surfaceAt(x / vs, z / vs);
            xs.push_back(x / vs); zs.push_back(z / vs); hs.push_back(s.height); bs.push_back(BiomeId(s.biome));
        }
    const int n = int(xs.size()), nb = gen.undergroundBiomeCount();
    printf("depth  air%%  liquid%%  | biome shares %%\n");
    for (double d : {8.0, 20.0, 40.0, 80.0, 120.0, 180.0, 250.0, 350.0, 500.0}) {
        std::vector<double> ys(n);
        for (int i = 0; i < n; ++i) ys[i] = hs[i] - d / vs;
        std::vector<CaveSample> out(n);
        gen.sampleCaves(n, xs.data(), ys.data(), zs.data(), hs.data(), bs.data(), out.data());
        int air = 0, liq = 0; std::vector<int> cnt(nb);
        for (auto& c : out) { air += c.state == CaveSample::AIR; liq += c.state == CaveSample::LIQUID; cnt[c.underground]++; }
        printf("%5.0f %5.1f %6.1f   |", d, 100.0 * air / n, 100.0 * liq / n);
        for (int b = 0; b < nb; ++b) if (cnt[b]) printf(" %s %.0f", gen.undergroundBiomeInfo(b).name.c_str(), 100.0 * cnt[b] / n);
        printf("\n");
    }
}
