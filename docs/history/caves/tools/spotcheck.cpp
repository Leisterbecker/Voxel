// Checks camera spots of a scene or bookmark file: material at the feet, head room, ground below, layer and biome.
// Usage: spotcheck file.json [name filter...]   (entries with "pos" in m under "shots" or "bookmarks")
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdio>
#include <fstream>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    std::ifstream f(argv[1]);
    const nlohmann::json file = nlohmann::json::parse(f, nullptr, true, true);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    auto at = [&](dvec3 p) {
        const i64vec3 v(i64(std::floor(p.x)), i64(std::floor(p.y)), i64(std::floor(p.z)));
        const auto r = gen.generate(0, i64vec3(v.x >> 5, v.y >> 5, v.z >> 5));
        return r.chunk ? r.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : r.uniform;
    };
    for (const char* key : {"shots", "bookmarks"})
        if (file.contains(key))
            for (const auto& e : file[key]) {
                const std::string name = e.value("name", "");
                bool want = argc < 3;
                for (int i = 2; i < argc; ++i) want = want || name.find(argv[i]) != std::string::npos;
                if (!want || !e.contains("pos")) continue;
                const dvec3 p(e["pos"][0].get<double>() * 10, e["pos"][1].get<double>() * 10 + 0.5, e["pos"][2].get<double>() * 10);
                int head = 0, drop = 0;
                while (head < 60 && !mats.isSolid(at(p + dvec3(0, head, 0)))) ++head;
                while (drop < 60 && !mats.isSolid(at(p - dvec3(0, drop + 1, 0)))) ++drop;
                const auto pr = gen.probe(p);
                printf("%s %-24s head %.1f m, ground %.1f m below (%s), depth %.0f m, %s / %s\n", head >= 18 && drop <= 5 ? "ok " : "BAD",
                       name.c_str(), head * 0.1, drop * 0.1, mats.get(at(p - dvec3(0, drop + 1, 0))).name.c_str(), pr.depth,
                       pr.caveLayer.c_str(), pr.undergroundBiome.c_str());
            }
}
