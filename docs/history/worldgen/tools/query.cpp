// Batch queries on the generator (stdin, one per line):
//   s x z            -> ground, water, biome
//   p x z r          -> points of interest within r (m)
//   f biome x z r    -> nearest column of that biome (16 m spiral), "none" if not found
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <sstream>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main() {
    const float vs = 0.1f; const int levels = 6;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line);
        std::string cmd; in >> cmd;
        if (cmd == "s") {
            double x, z; in >> x >> z;
            auto s = gen.surfaceAt(x / vs, z / vs);
            printf("s %.1f %.1f %.2f %.2f %s\n", x, z, s.height * vs, s.water * vs, gen.biomeName(s.biome).c_str());
        } else if (cmd == "p") {
            double x, z, r; in >> x >> z >> r;
            for (auto& p : gen.pointsOfInterest(dvec3(x / vs, 0, z / vs), r / vs))
                printf("p %s|%s|%.1f %.1f %.1f\n", p.kind.c_str(), p.name.c_str(), p.position.x * vs, p.position.y * vs, p.position.z * vs);
            printf("p end\n");
        } else if (cmd == "f") {
            std::string b; double x, z, r; in >> b >> x >> z >> r;
            bool found = false;
            for (double d = 0; d <= r && !found; d += 16)
                for (int k = 0, n = std::max(1, (int)(d * 6.283 / 16)); k < n && !found; ++k) {
                    const double a = k * 6.283 / n, px = x + std::cos(a) * d, pz = z + std::sin(a) * d;
                    auto s = gen.surfaceAt(px / vs, pz / vs);
                    if (gen.biomeName(s.biome) == b && s.water < s.height) {
                        printf("f %s %.1f %.1f %.2f\n", b.c_str(), px, pz, s.height * vs);
                        found = true;
                    }
                }
            if (!found) printf("f %s none\n", b.c_str());
        }
        fflush(stdout);
    }
}
