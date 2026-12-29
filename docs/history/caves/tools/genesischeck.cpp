// Genesis of cave systems (D-H37): passages per origin around a place, how level their storeys are, slopes, headroom on the
// way and brooks; writes camera spots (for cavepreview and as a scene).
// Usage: genesischeck out.json [x z = 0 0 m] [half size m = 300] [shots per origin = 2]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, half = (argc > 4 ? atof(argv[4]) : 300) * 10;
    const size_t per = argc > 5 ? static_cast<size_t>(atoi(argv[5])) : 2;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double top = gen.surfaceAt(X, Z).height;
    std::vector<const CaveForm*> all;
    gen.formsNear(dvec3(X - half, top - 2600, Z - half), dvec3(X + half, top, Z + half), all);
    static const char* names[] = {"none", "water", "fracture", "collapse", "fire"};
    nlohmann::json shots = nlohmann::json::array();
    std::map<int, std::vector<const CaveForm*>> kinds;
    for (const CaveForm* f : all)
        if (f->type == CaveForm::Type::Gallery) kinds[static_cast<int>(f->genesis)].push_back(f);
    for (auto& [k, v] : kinds) {
        size_t storeys = 0, brooks = 0, n = 0, low = 0, blocked = 0;
        double length = 0, level = 0, steep = 0;
        std::set<long> heights;
        std::sort(v.begin(), v.end(), [](const CaveForm* a, const CaveForm* b) { return a->stream != b->stream ? a->stream : a->storey != b->storey ? a->storey : a->w > b->w; });
        for (const CaveForm* f : v) {
            const float l = static_cast<float>(glm::length(dvec2(f->to.x - f->origin.x, f->to.z - f->origin.z)));
            length += l * 0.1, storeys += f->storey, brooks += f->stream;
            if (f->storey) level += (l - f->ramp.x - f->ramp.y) * 0.1, heights.insert(std::lround(f->origin.y + f->level));
            dvec3 last(0.0);
            std::vector<double> x, y, z;
            for (float at = 12; at < l - 12; at += 5) {
                // Foot of the way: stepping over the path's floor, up to 0.5 m beside it.
                const dvec3 p = galleryFloor(*f, at / l);
                if (at > 12) steep = std::max(steep, std::abs(p.y - last.y) / glm::length(dvec2(p.x - last.x, p.z - last.z)));
                last = p;
                bool free = false;
                for (int side = -2; side <= 2 && !free; ++side)
                    for (int foot = 1; foot <= 9 && !free; foot += 4) {
                        free = true;
                        for (int h = 0; h <= 17 && free; h += 4) free = f->genesis != CaveGenesis::Kind::None ? genesisProfile(*f, at, l, side * 4.0f, static_cast<float>(foot + h), gallerySpot(*f, p).r).air > 0 : true;
                    }
                ++n, blocked += !free;
            }
            (void)low;
            if (shots.size() < 400 && std::count_if(shots.begin(), shots.end(), [&](const auto& s) { return s["kind"] == names[k]; }) < static_cast<long>(per)) {
                const float at = f->storey ? f->ramp.x + 0.25f * (l - f->ramp.x - f->ramp.y) : 0.3f * l;
                const dvec3 p = galleryFloor(*f, at / l), q = galleryFloor(*f, std::min(at + 60.0f, l) / l), d = q - p;
                // Not in a hall: rock beside and above the passage.
                const dvec3 along = glm::normalize(dvec3(d.x, 0, d.z)), across(-along.z, 0, along.x);
                const double far = 3.2 * f->w + 12, xs[4] = {p.x + across.x * far, p.x - across.x * far, p.x, p.x + along.x * 40}, zs[4] = {p.z + across.z * far, p.z - across.z * far, p.z, p.z + along.z * 40},
                             ys[4] = {p.y + 14, p.y + 14, p.y + 6.5 * f->w + 12, p.y + 14};
                const float ground[4] = {float(top), float(top), float(top), float(top)};
                const BiomeId sb[4] = {0, 0, 0, 0};
                CaveSample cs[4];
                gen.sampleCaves(4, xs, ys, zs, ground, sb, cs);
                if (cs[0].state != CaveSample::ROCK || cs[1].state != CaveSample::ROCK || cs[2].state != CaveSample::ROCK || cs[3].state == CaveSample::ROCK) continue;
                const std::string biome = gen.undergroundBiomes()[gen.undergroundBiomeAt(p)].name;
                shots.push_back({{"name", std::string(names[k]) + std::to_string(shots.size())}, {"kind", names[k]}, {"biome", biome}, {"stream", f->stream}, {"pos", {p.x * 0.1, p.y * 0.1 + 0.1, p.z * 0.1}},
                                 {"look", {std::atan2(d.x, -d.z) * 57.29578, 0.0}}});
                printf("  %s: %s %.1f,%.1f,%.1f %s r %.1f\n", shots.back()["name"].get<std::string>().c_str(), biome.c_str(), p.x * 0.1, p.y * 0.1, p.z * 0.1, f->stream ? "brook" : "", f->w * 0.1);
            }
        }
        printf("%-9s %3zu passages %6.0f m | on a storey %3zu, level %5.0f m (%.0f %%), %zu heights | brooks %zu | steepest %.2f | way blocked %.1f %%\n", names[k], v.size(), length, storeys, level, 100 * level / length, heights.size(),
               brooks, steep, 100.0 * static_cast<double>(blocked) / static_cast<double>(std::max<size_t>(n, 1)));
    }
    // Do the brooks lie tight? Every water voxel around them: no air beside or below it.
    std::vector<const CaveForm*> brooks;
    for (const CaveForm* f : all)
        if (f->stream && f->type == CaveForm::Type::Gallery && brooks.size() < 48) brooks.push_back(f);
    std::atomic<size_t> next{0};
    std::atomic<long> wet{0}, open{0}, drop{0}, leaky{0};
    std::mutex print;
    auto work = [&] {
        for (size_t i; (i = next++) < brooks.size();) {
            const CaveForm& f = *brooks[i];
            std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> cache;
            auto get = [&](i64 x, i64 y, i64 z) {
                const std::tuple key{x >> 5, y >> 5, z >> 5};
                auto it = cache.find(key);
                if (it == cache.end()) it = cache.emplace(key, gen.generate(0, {x >> 5, y >> 5, z >> 5})).first;
                return it->second.chunk ? it->second.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : it->second.uniform;
            };
            const float l = static_cast<float>(glm::length(dvec2(f.to.x - f.origin.x, f.to.z - f.origin.z)));
            long w = 0, o = 0, d = 0;
            i64vec3 first(0);
            std::set<std::tuple<i64, i64, i64>> seen;
            for (float at = f.ramp.x; at < l - f.ramp.y; at += 4) {
                const i64vec3 c(glm::floor(galleryFloor(f, at / l)));
                for (i64 z = c.z - 14; z <= c.z + 14; ++z)
                    for (i64 x = c.x - 14; x <= c.x + 14; ++x)
                        for (i64 y = c.y - 8; y < c.y; ++y) {
                            if (!mats.isWater(get(x, y, z)) || !seen.insert({x, y, z}).second) continue;
                            ++w;
                            const bool side = get(x + 1, y, z) == AIR || get(x - 1, y, z) == AIR || get(x, y, z + 1) == AIR || get(x, y, z - 1) == AIR, below = get(x, y - 1, z) == AIR;
                            if ((side || below) && o + d == 0) first = {x, y, z};
                            o += side, d += below;
                        }
            }
            wet += w, open += o, drop += d, leaky += o + d > 0;
            if (o + d > 0) {
                std::lock_guard lock(print);
                printf("  leak: brook at %.1f,%.1f,%.1f: %ld wet, %ld open beside, %ld below;", first.x * 0.1, first.y * 0.1, first.z * 0.1, w, o, d);
                std::vector<const CaveForm*> near;
                gen.formsNear(dvec3(first) - 3.0, dvec3(first) + 3.0, near);
                for (const CaveForm* g : near)
                    if (const GallerySpot s = g->type == CaveForm::Type::Gallery ? gallerySpot(*g, dvec3(first) + 0.5) : GallerySpot{}; g == &f || g->type != CaveForm::Type::Gallery || std::abs(s.y) < 40)
                        printf(" [%s%s y %.1f side %.1f r %.1f at %.0f/%.0f]", g->label->c_str(), g == &f ? "*" : g->stream ? "~" : "", s.y, s.side, s.r, s.at, s.l);
                printf("\n");
            }
        }
    };
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) threads.emplace_back(work);
    for (auto& t : threads) t.join();
    printf("%zu brooks: %ld water voxels, %ld open beside, %ld below, %ld leaky\n", brooks.size(), wet.load(), open.load(), drop.load(), leaky.load());
    std::ofstream(argv[1]) << nlohmann::json{{"shots", shots}}.dump(1);
}
