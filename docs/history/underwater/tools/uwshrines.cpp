// Sunken portal shrines (D-U9): lists shrines and their stones within R km of a world point (meters), checks that every
// name resolves through underwaterShrineByName. Args: x z Rkm. Build like uwhash.cpp; run from the repo root.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const dvec3 c(atof(argv[1]) / vs, 0.0, atof(argv[2]) / vs);
    const double r = atof(argv[3]) * 1000.0 / vs;
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<WorldGenerator::UnderwaterShrine> sh;
    gen.underwaterShrinesNear(c, r, sh);
    int ok = 0;
    for (const auto& s : sh) {
        const auto back = gen.underwaterShrineByName(s.name);
        const bool found = back && back->id == s.id;
        ok += found;
        printf("%-30s %s %d Sockel  %.0f %.1f %.0f  Tiefe %.1f m  yaw %.0f  %s\n", s.name.c_str(), s.warm ? "warm" : "kühl", s.sockets,
               s.pos.x * vs, s.pos.y * vs, s.pos.z * vs, gen.seaLevelVoxels() * vs - s.pos.y * vs, s.yaw * 57.2958,
               found ? "byName ok" : "byName FEHLT");
    }
    std::vector<WorldGenerator::UnderwaterStone> stones;
    gen.underwaterStonesNear(c, r, stones);
    for (const auto& s : stones)
        printf("Stein -> %-28s %.0f %.1f %.0f\n", s.target.c_str(), s.pos.x * vs, s.pos.y * vs, s.pos.z * vs);
    printf("%zu Schreine (%d byName ok), %zu Steine in %.1f s\n", sh.size(), ok, stones.size(),
           std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
}
