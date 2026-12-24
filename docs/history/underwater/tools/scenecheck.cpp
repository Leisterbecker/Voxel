// Checks the shots of scenes: per shot the column under the camera (ground, water, kind, biome, sea/lake character,
// water temperature), whether the eye (feet + 1.6 m) is under water, and what the view meets: distance and depth of the
// first ground hit along the view (column heights, 1 m steps up to 400 m), plus finds within 80 m (D-U6).
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/scenecheck.cpp /tmp/tools/scenecheck
// Run from the repo root: scenecheck scenes/reef.json scenes/deep.json ...
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <fstream>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    for (int a = 1; a < argc; ++a) {
        std::ifstream f(argv[a]);
        const auto scene = nlohmann::json::parse(f, nullptr, true, true);
        printf("== %s\n", argv[a]);
        for (const auto& s : scene["shots"]) {
            const double x = s["pos"][0], y = s["pos"][1], z = s["pos"][2];
            const double eye = y + 1.6;
            const auto p = gen.probe(dvec3(x, eye, z) / (double)vs);
            const double water = p.waterY, ground = p.surfaceY, depth = water - ground;
            std::string ch;
            if (p.waterKind == "sea" && depth > 0.0) {
                const int c = gen.seaCharacter(x / vs, z / vs, 0.0f, static_cast<float>(depth / vs));
                if (c >= 0) ch = gen.seaCharacterLabel(c);
            }
            const float yaw = glm::radians(s["look"][0].get<float>()), pitch = glm::radians(s["look"][1].get<float>());
            const dvec3 fw(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
            double hitD = -1, hitY = 0;
            for (double t = 1; t <= 400; t += 1) {
                const dvec3 q = dvec3(x, eye, z) + fw * t;
                const double gy = gen.surfaceAt(q.x / vs, q.z / vs).height * vs;
                if (q.y <= gy) { hitD = t, hitY = gy; break; }
            }
            printf("%-22s ground %8.1f water %7.1f depth %6.1f %-5s %-16s eye %s (%5.1f über Grund) %-18s %4.1f°C  Blick: %s",
                   s["name"].get<std::string>().c_str(), ground, water, depth, p.waterKind.c_str(), p.surfaceBiome.c_str(),
                   eye < water ? "unter" : "über ", eye - ground, ch.c_str(), gen.seaTemperature(x / vs, z / vs),
                   hitD < 0 ? "kein Grund in 400 m" : "");
            if (hitD >= 0) printf("Grund nach %.0f m (y %.1f)", hitD, hitY);
            const auto finds = gen.underwaterFindsNear(dvec2(x, z) / (double)vs, 80.0 / vs);
            for (const auto& fd : finds) printf("  [%s]", fd.label.c_str());
            printf("\n");
        }
    }
}
