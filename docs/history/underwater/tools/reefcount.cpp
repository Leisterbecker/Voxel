// Reef life around a point (D-U7): voxels of coral, sponge, clam and fan materials in level-0 chunks. Args: x y z R(chunks).
// Build like uwhash.cpp; run from the repo root.
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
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
    const double x = atof(argv[1]) / vs, y = atof(argv[2]) / vs, z = atof(argv[3]) / vs; const int R = atoi(argv[4]);
    std::map<std::string, int> cnt;
    const i64 cx = i64(std::floor(x / 32)), cy = i64(std::floor(y / 32)), cz = i64(std::floor(z / 32));
    for (int dz = -R; dz <= R; ++dz) for (int dy = -4; dy <= 2; ++dy) for (int dx = -R; dx <= R; ++dx) {
        auto r = gen.generate(0, i64vec3(cx + dx, cy + dy, cz + dz));
        if (!r.chunk) continue;
        for (int i = 0; i < 32 * 32 * 32; ++i) { auto m = r.chunk->get(i % 32, (i / 32) % 32, i / 1024); if (m != AIR) cnt[mats.get(m).name]++; }
    }
    for (auto& [k, v] : cnt) if (k.find("coral") != std::string::npos || k.find("sponge") != std::string::npos || k.find("clam") != std::string::npos || k.find("reef") != std::string::npos || k.find("seagrass") != std::string::npos) printf("%s %d\n", k.c_str(), v);
}
