// Bit-exactness check for cave refactors: generates chunks around the start and the first cave entrances on levels
// 0..3 (columns from the surface down to -120 m) and prints one FNV-1a hash per group plus a total.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh docs/history/caves/tools/chunkhash.cpp /tmp/tools/chunkhash
// Run from the repo root (assets/). Builds before D-H1 had no caves.json: compile with -DOLD_CTOR for them.
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <future>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static u64 fnv(u64 h, u64 v) { for (int i = 0; i < 8; ++i) { h ^= (v >> (8 * i)) & 255; h *= 1099511628211ull; } return h; }
int main(int argc, char** argv) {
    nlohmann::json settings = loadAsset("settings.json");
    const float vs = settings.value("voxelSize", 0.1f);
    const int levels = settings["world"].value("levels", 6);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
#ifdef OLD_CTOR
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), mats, st, vs, levels);
#else
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
#endif
    // Places (m): start, plus entrances/caves from the POI list near the start.
    std::vector<dvec2> places = {{0, 0}, {-531.5, -387.1}};
    for (const auto& p : gen.pointsOfInterest(dvec3(0, 0, 0), 1500.0 / vs))
        if (p.kind == "cave" && places.size() < 8) places.push_back({p.position.x * vs, p.position.z * vs});
    u64 total = 1469598103934665603ull;
    for (auto p : places) {
        const auto s = gen.surfaceAt(p.x / vs, p.y / vs);
        u64 h = 1469598103934665603ull;
        for (int lvl = 0; lvl < 4; ++lvl) {
            const int n = lvl == 0 ? 6 : 4;
            const i64 cx = i64(std::floor(p.x / vs / (32 << lvl))), cz = i64(std::floor(p.y / vs / (32 << lvl)));
            const i64 cyTop = i64(std::floor(s.height / (32 << lvl))) + 1;
            const i64 cyBot = i64(std::floor((s.height - 1200.0) / (32 << lvl))) ;
            std::vector<std::future<u64>> fs;
            for (int z = 0; z < n; ++z)
                fs.push_back(std::async(std::launch::async, [&, z, lvl, n, cx, cz, cyTop, cyBot] {
                    u64 hz = 1469598103934665603ull;
                    for (int x = 0; x < n; ++x)
                        for (i64 y = cyBot; y <= cyTop; ++y) {
                            auto r = gen.generate(lvl, i64vec3(cx - n / 2 + x, y, cz - n / 2 + z));
                            if (!r.chunk) { hz = fnv(hz, 0xA0000 + r.uniform); continue; }
                            for (int vz = 0; vz < 32; ++vz) for (int vy = 0; vy < 32; ++vy) for (int vx = 0; vx < 32; ++vx)
                                hz = fnv(hz, r.chunk->get(vx, vy, vz));
                        }
                    return hz;
                }));
            for (auto& f : fs) h = fnv(h, f.get());
        }
        printf("%9.1f %9.1f  %016llx\n", p.x, p.y, (unsigned long long)h);
        total = fnv(total, h);
    }
    // Point queries: sampleCaves + undergroundBiomeAt on a grid.
    u64 hq = 1469598103934665603ull;
    for (int i = 0; i < 4000; ++i) {
        const double x = (i % 40) * 37.3 - 700, z = (i / 40 % 10) * 41.1 - 200, d = (i / 400) * 9.7 + 2;
        const auto s = gen.surfaceAt(x / vs, z / vs);
        const dvec3 pv(x / vs, s.height - d / vs, z / vs);
        hq = fnv(hq, u64(gen.undergroundBiomeAt(pv) + 1));
        const double px = pv.x, py = pv.y, pz = pv.z; const float sh = s.height; const BiomeId sb = BiomeId(s.biome);
        CaveSample cs; gen.sampleCaves(1, &px, &py, &pz, &sh, &sb, &cs);
        hq = fnv(hq, u64(cs.state) * 256 + cs.underground);
    }
    printf("queries            %016llx\n", (unsigned long long)hq);
    printf("total              %016llx\n", (unsigned long long)fnv(total, hq));
}
