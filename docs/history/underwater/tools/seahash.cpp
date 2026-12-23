// Hash over the sea floor in front of the start (E2 zones, D-U5): surface height and material, sea character and
// `inside` on a 2 m grid, 10000..12500 x -4000..0 m. Proof that warm-sea changes (D-U7) leave the cool sea alone.
// Build like uwhash.cpp; run from the repo root.
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstring>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main() {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    u64 h = 0; int sea = 0;
    for (double z = -4000; z <= 0; z += 2) for (double x = 10000; x <= 12500; x += 2) {
        auto s = gen.surfaceAt(x / vs, z / vs);
        u32 bits; std::memcpy(&bits, &s.height, 4);
        h = hashCombine(h, bits ^ (u64(s.biome) << 32));
        if (s.height < gen.seaLevelVoxels()) {
            ++sea; float in = 0; const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, gen.seaLevelVoxels() - s.height, &in);
            std::memcpy(&bits, &in, 4);
            h = hashCombine(h, bits ^ (u64(c) << 40));
        }
    }
    printf("sea %d hash %016llx\n", sea, (unsigned long long)h);
}
