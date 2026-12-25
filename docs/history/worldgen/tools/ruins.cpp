// ruins x z radius [kind ...] : places of the planet-only types (D-G35) within `radius` m: position, rotation, biome, rock, landscape; shares of cells
#include <algorithm>
#include <array>
#include <atomic>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unordered_map>
#include <thread>
#include <vector>
#define private public // poi, poiDefs_
#include "world/WorldGenerator.hpp"
#undef private
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <cstdio>
#include <nlohmann/json.hpp>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double x = atof(argv[1]) * 10, z = atof(argv[2]) * 10, r = atof(argv[3]) * 10;
    std::vector<std::string> kinds(argv + 4, argv + argc);
    for (size_t t = 0; t < gen.poiDefs_.size(); ++t) {
        const auto& d = gen.poiDefs_[t];
        if (kinds.empty() ? !d.planetOnly : std::find(kinds.begin(), kinds.end(), d.kind) == kinds.end()) continue;
        const i64 x0 = i64(std::floor((x - r) / d.cellSize)), x1 = i64(std::floor((x + r) / d.cellSize)), z0 = i64(std::floor((z - r) / d.cellSize)), z1 = i64(std::floor((z + r) / d.cellSize));
        const i64 w = x1 - x0 + 1, n = w * (z1 - z0 + 1);
        std::atomic<i64> next{0};
        std::vector<std::thread> pool;
        for (int k = 0; k < 4; ++k) pool.emplace_back([&] { for (i64 i; (i = next++) < n;) gen.poi(int(t), x0 + i % w, z0 + i / w); });
        for (auto& th : pool) th.join();
        int valid = 0;
        std::map<std::string, int> why;
        for (i64 i = 0; i < n; ++i) {
            const auto& p = gen.poi(int(t), x0 + i % w, z0 + i / w);
            if (!p.valid) { // why not
                Rng rng(0); float roll; dvec2 q = gen.poiStart(int(t), x0 + i % w, z0 + i / w, rng, roll), to(0.0);
                if (roll >= d.chance) { ++why["roll"]; continue; }
                if (d.seek != WorldGenerator::PoiDef::Seek::None && !gen.seekPoi(d, x0 + i % w, z0 + i / w, q.x, q.y, to)) { ++why["seek"]; continue; }
                const auto c = gen.compose(gen.sampleRaw(q.x, q.y), q.x, q.y, false);
                const float slope = glm::length(c.gradient);
                if (!d.span.on && (c.rawHeight < std::max(gen.seaLevel_, c.water) + 3 || c.river > 0.01f)) ++why["water"];
                else if (std::find(d.biomes.begin(), d.biomes.end(), c.biome) == d.biomes.end() && std::find(d.biomes.begin(), d.biomes.end(), gen.rootBiome(c.biome)) == d.biomes.end()) ++why["biome " + gen.surface_[c.biome].name];
                else if (slope < d.slope.x || slope > d.slope.y) ++why["slope"];
                else if (c.rawHeight - c.regional < d.minHeight || c.rawHeight - c.regional > d.maxHeight) ++why["height"];
                else ++why["land/rock/site/apart"];
                continue;
            }
            ++valid;
            const auto s = gen.surfaceAt(p.center.x, p.center.z);
            const auto& m = p.members[0];
            printf("%-17s %9.1f %7.1f %9.1f rot %d n %zu v %d  %-14s %-10s water %.1f\n", d.kind.c_str(), m.anchor.x / 10.0, m.anchor.y / 10.0, m.anchor.z / 10.0, m.rotation, p.members.size(), m.variant,
                   gen.surface_[s.biome].name.c_str(), gen.rockMap_->type(gen.rockTypeAt(p.center.x, p.center.z)).name.c_str(), s.water / 10);
            if (d.span.on) printf("    span: middle %.1f %.1f, axis %c, deck %.1f, %.1f m above the middle\n", p.center.x / 10, p.center.z / 10, m.rotation % 2 ? 'z' : 'x', p.members[0].anchor.y / 10.0, (p.members[0].anchor.y - p.center.y) / 10);
        }
        if (r < 6000) // a small radius lists every member
            for (i64 i = 0; i < n; ++i) for (const auto& m : gen.poi(int(t), x0 + i % w, z0 + i / w).members) printf("  %s %.1f %.1f %.1f rot %d\n", gen.structures_.get(m.structure).id.c_str(), m.anchor.x / 10.0, m.anchor.y / 10.0, m.anchor.z / 10.0, m.rotation);
        printf("# %s: %d of %lld cells, one per %.1f km2\n", d.kind.c_str(), valid, (long long)n, valid ? n * d.cellSize * d.cellSize / 1e8 / valid : 0.0);
        printf("#  "); for (const auto& [k, v] : why) printf(" %s %d;", k.c_str(), v); printf("\n");
    }
}
