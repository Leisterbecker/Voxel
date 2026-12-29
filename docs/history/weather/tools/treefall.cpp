// treefall [x z [count]] : trees that fall before the eyes (D-W59), checked without a GPU. A storm of force 0.6 spares everything
// around the place (m), then `count` trees fall one after the other. For each: how long it takes; does the moving model stand
// exactly where the tree stood and end exactly where the world shows it lying; are all chunks that change on the list?
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/StormWatch.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <tuple>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
using Key = std::tuple<i64, i64, i64>;
struct Shot { // the chunks of level 0 as a storm state shows them
    const WorldGenerator& gen;
    std::map<Key, WorldGenerator::Result> chunks;
    MaterialId at(i64vec3 v) {
        const i64vec3 c(v.x >> 5, v.y >> 5, v.z >> 5);
        auto it = chunks.find({c.x, c.y, c.z});
        if (it == chunks.end()) it = chunks.emplace(Key{c.x, c.y, c.z}, gen.generate(0, c)).first;
        return it->second.chunk ? it->second.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : it->second.uniform;
    }
};
int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    const double x = argc > 2 ? atof(argv[1]) : -188, z = argc > 2 ? atof(argv[2]) : -275;
    const int count = argc > 3 ? atoi(argv[3]) : 4;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st;
    auto j = loadAsset("structures.json");
    for (auto& c : j) for (auto& v : c) if (v.is_object() && v.contains("variants") && v["variants"].is_number()) v["variants"] = std::min(v["variants"].get<int>(), 2);
    st.load(j, mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const dvec3 me(x * 10, gen.surfaceAt(x * 10, z * 10).height, z * 10);
    StormWatch watch;
    StormWatch::Now now; now.hours = 10, now.windDir = 90, now.at = dvec2(x, z), now.view = vec2(1, 0);
    watch.strike(0.6f, now, 0, 0.1f, nullptr, true);
    gen.setStorm(watch.state());
    int bad = 0;
    for (int n = 0; n < count; ++n) {
        WorldGenerator::TreeFallAsk ask;
        ask.player = me, ask.view = now.view, ask.seed = n + 1, ask.mostWords = 3u << 19, ask.mostParts = 48;
        const auto t0 = std::chrono::steady_clock::now();
        const auto f = gen.nextTreeFall(*watch.state(), ask);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (!f) { printf("no tree left (%.0f ms)\n", ms); break; }
        f->prepare(0.1f, vec2(0));
        size_t words = 0; for (const auto& p : f->parts) words += p.words.size();
        printf("%s %s %.0f m from here, %.1f m: gives way after %.1f s, lands after %.1f s (%.0f m/s), %zu parts %.1f MB step %d, %.0f ms\n", st.get(f->structure).id.c_str(), f->kind == 0 ? "uprooted" : f->kind == 1 ? "snapped" : "limb",
               glm::length(f->from - me) * .1, f->height * .1, f->creak(), f->landing(), f->speed(f->landing() - 0.02f), f->parts.size(), words * 4e-6, f->step, ms);
        printf("  tree %lld %lld %lld\n", (long long)f->tree.x, (long long)f->tree.y, (long long)f->tree.z);
        const auto old = watch.state(); Shot before{gen, {}};
        // Touch every voxel of the piece in the standing pose while the tree is there.
        const auto each = [&](const TreeFall::Pose& p, auto&& fn) {
            for (const auto& part : f->parts) { size_t i = 0;
                for (int c = 0; c < part.size.z; ++c) for (int b = 0; b < part.size.y; ++b) for (int a = 0; a < part.size.x; ++a, ++i)
                    if (const MaterialId m = MaterialId(part.words[i / 2] >> (16 * (i & 1))); m != AIR)
                        fn(m, i64vec3(glm::floor(p.pos + dvec3(p.rot * ((vec3(a, b, c) - vec3(part.anchor) + 0.5f) * float(f->step))))), b - part.anchor.y);
            } };
        size_t total = 0, same = 0;
        each(f->pose(0), [&](MaterialId m, i64vec3 v, int) { if (f->kind == TreeFall::Limb && !(mats.flags(m) & MAT_FOLIAGE)) return; /* its bough is drawn anew */ ++total, same += before.at(v) == m; });
        watch.loosen(f->storm, f->tree, StormBlow::Falling);
        const auto air = watch.state(); gen.setStorm(air);
        Shot gap{gen, {}}; size_t left = 0, woods = 0;
        each(f->pose(0), [&](MaterialId m, i64vec3 v, int) { if (before.at(v) == m && !(mats.flags(m) & MAT_FOLIAGE)) ++woods, left += gap.at(v) == m && m == f->wood; });
        const bool gone = gap.at(f->probe) != f->probed && before.at(f->probe) == f->probed;
        watch.loosen(f->storm, f->tree, StormBlow::Fallen);
        const auto down = watch.state(); gen.setStorm(down);
        Shot after{gen, {}}; size_t wood = 0, lies = 0, near = 0;
        each(f->pose(1e3f), [&](MaterialId m, i64vec3 v, int) {
            if (mats.flags(m) & MAT_FOLIAGE) return;
            ++wood;
            bool here = after.at(v) == m, by = here;
            for (int k = 0; k < 27 && !by; ++k) by = after.at(v + i64vec3(k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1)) == m;
            lies += here, near += by; });
        // Every chunk looked at that changes must be on the lists.
        std::array<double, WorldGenerator::STORM_LEVELS> reach; reach.fill(3000.0);
        int missed = 0, listed = 0;
        const auto compare = [&](Shot& a, Shot& b, const StormDamage& sa, const StormDamage& sb) {
            const auto lists = gen.stormChanges(sa, sb, dvec2(me.x, me.z), reach);
            std::set<Key> on; for (const auto& c : lists[0]) on.insert({c.x, c.y, c.z});
            listed += int(on.size());
            for (const auto& [k, r] : b.chunks) { const auto it = a.chunks.find(k); if (it == a.chunks.end()) continue; bool differs = false;
                const auto v = [](const WorldGenerator::Result& q, int i) { return q.chunk ? q.chunk->get(i & 31, i >> 5 & 31, i >> 10) : q.uniform; };
                for (int i = 0; i < 32768 && !differs; ++i) differs = v(r, i) != v(it->second, i);
                if (differs && !on.contains(k) && ++missed < 4)
                    for (int i = 0; i < 32768; ++i) if (v(r, i) != v(it->second, i)) { printf("  missed %s chunk %lld %lld %lld at %d %d %d: %s -> %s; tree at %lld %lld %lld\n", &b == &gap ? "gap" : "lying", (long long)std::get<0>(k), (long long)std::get<1>(k), (long long)std::get<2>(k), i & 31, i >> 5 & 31, i >> 10,
                        mats.get(v(it->second, i)).name.c_str(), mats.get(v(r, i)).name.c_str(), (long long)f->tree.x >> 5, (long long)f->tree.y >> 5, (long long)f->tree.z >> 5); break; } }
        };
        compare(before, gap, *old, *air);
        for (const auto& [k, r] : after.chunks) if (!gap.chunks.contains(k)) { gen.setStorm(air); gap.at(i64vec3(std::get<0>(k), std::get<1>(k), std::get<2>(k)) * i64(32)); }
        compare(gap, after, *air, *down);
        gen.setStorm(down);
        const bool ok = gone && missed == 0 && (f->step > 1 || same > total * 7 / 10) && near > wood * (f->kind == TreeFall::Limb || f->step > 1 ? 6 : 8) / 10 && left < woods / 20 + 20;
        bad += !ok;
        printf("  stands: %.1f %% of the model is the tree of the world, gap %s (%zu of %zu wood left); lies: %.1f %% of the wood in place, %.1f %% within a voxel; lists: %d chunks, %d missed  %s\n", 100.0 * same / total, gone ? "open" : "NOT OPEN", left, woods,
               100.0 * lies / std::max<size_t>(wood, 1), 100.0 * near / std::max<size_t>(wood, 1), listed, missed, ok ? "ok" : "BAD");
    }
    printf("%s\n", bad ? "FAILED" : "all ok");
    return bad != 0;
}
