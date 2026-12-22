// Height of generated voxels above the terrain surface around a point: heights x z halfsize_m step_m
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstdlib>
#include <map>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const float vs = 0.1f; const int levels = 6;
    const int level = getenv("LEVEL") ? atoi(getenv("LEVEL")) : 0;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    const double x = atof(argv[1]), z = atof(argv[2]), half = atof(argv[3]), step = atof(argv[4]);
    std::map<std::tuple<i64,i64,i64>, WorldGenerator::Result> cache;
    const i64 cs = 32LL << level;
    auto at = [&](i64 vx, i64 vy, i64 vz) -> MaterialId {
        auto key = std::make_tuple((vx >= 0 ? vx : vx - cs + 1) / cs, (vy >= 0 ? vy : vy - cs + 1) / cs, (vz >= 0 ? vz : vz - cs + 1) / cs);
        auto it = cache.find(key);
        if (it == cache.end()) it = cache.emplace(key, gen.generate(level, i64vec3(std::get<0>(key), std::get<1>(key), std::get<2>(key)))).first;
        const auto& r = it->second;
        if (!r.chunk) return r.uniform;
        const i64 l = 1LL << level;
        return r.chunk->get(int((vx - std::get<0>(key) * cs) / l), int((vy - std::get<1>(key) * cs) / l), int((vz - std::get<2>(key) * cs) / l));
    };
    for (double dz = -half; dz <= half; dz += step) {
        for (double dx = -half; dx <= half; dx += step) {
            const i64 vx = i64((x + dx) / vs), vz = i64((z + dz) / vs);
            const auto s = gen.surfaceAt(double(vx), double(vz));
            i64 top = i64(s.height);
            const char* want = getenv("MAT");
            bool hit = false;
            for (i64 vy = i64(s.height) + 400; vy > i64(s.height) - 40; vy -= (1 << level)) {
                const MaterialId m = at(vx, vy, vz);
                if (want && m != AIR && mats.get(m).name.rfind(want, 0) == 0) hit = true;
                if (!want && m != AIR && (mats.get(m).flags & MAT_SOLID)) { top = vy; break; }
            }
            if (want) { printf("%c", hit ? '#' : '.'); continue; }
            printf("%4.0f", getenv("ABS") ? top * vs : (top - s.height) * vs);
        }
        printf("\n");
    }
}
