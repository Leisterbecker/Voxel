// Lists finds under water (wrecks, ruins, cargo, treasure, D-U6) around a position: uwfinds x z radius (m).
// Build like uwhash.cpp; run from the repo root.
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const double x = atof(argv[1]), z = atof(argv[2]), r = atof(argv[3]);
    const auto t0 = std::chrono::steady_clock::now();
    const auto finds = gen.underwaterFindsNear(dvec2(x / vs, z / vs), r / vs);
    for (const auto& f : finds) {
        const auto s = gen.surfaceAt(static_cast<double>(f.anchor.x), static_cast<double>(f.anchor.z));
        printf("%-34s %-20s %.1f %.1f %.1f  depth %.1f\n", f.label.c_str(), f.structure.c_str(), f.anchor.x * vs, f.anchor.y * vs,
               f.anchor.z * vs, (s.water - s.height) * vs);
    }
    printf("%zu finds in %.1f s\n", finds.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
}
