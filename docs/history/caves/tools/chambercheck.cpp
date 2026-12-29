// Chambers beside the passages (D-H34).
// `chambercheck count radius_m x z [x z ...]`: how many of each kind around these places (m), per km2, time to lay them out, list.
// `chambercheck near radius_m x z [max]`: the chambers there in real chunks: can a walker get in from the passage (a treasury must
// be closed, its crack open to the eye), is the shell tight, does everything stand; camera spots. With `[max] shots.json`: a scene of them.
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc < 5) return 1;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    auto trees = loadAsset("structures.json"); // one variant of each is enough here: 25 s less
    for (auto& t : trees["structures"]) if (t.contains("variants")) t["variants"] = 1;
    StructureLibrary st; st.load(trees, mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double radius = atof(argv[2]) * 10.0;
    const bool count = !strcmp(argv[1], "count");
    const auto kinds = gen.chamberKinds();
    auto look = [&](double x, double z) { // all depths, columns in parallel
        std::vector<ChamberInfo> all;
        std::mutex mu;
        const double ground = double(gen.surfaceAt(i64(x), i64(z)).height), tile = 1000.0;
        const int n = std::max(1, int(std::ceil(2.0 * radius / tile)));
        std::atomic<int> next{0};
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
            for (int k; (k = next++) < n * n;) {
                const dvec3 half(radius / n, 6000.0, radius / n), c(x - radius + (2 * (k % n) + 1) * half.x, ground - 5200.0, z - radius + (2 * (k / n) + 1) * half.z);
                std::vector<ChamberInfo> f;
                gen.chambersNear(c, half, f);
                std::lock_guard l(mu);
                for (auto& i : f) if (std::none_of(all.begin(), all.end(), [&](const auto& o) { return o.chamber == i.chamber; })) all.push_back(i);
            }
        });
        for (auto& t : pool) t.join();
        std::sort(all.begin(), all.end(), [&](const auto& a, const auto& b) { return glm::distance(dvec2(a.entry.x, a.entry.z), dvec2(x, z)) < glm::distance(dvec2(b.entry.x, b.entry.z), dvec2(x, z)); });
        return all;
    };
    for (int a = 3; a + 1 < argc; a += 2) {
        const double x = atof(argv[a]) * 10.0, z = atof(argv[a + 1]) * 10.0, t0 = now();
        auto all = look(x, z);
        if (const char* only = getenv("ONLY")) std::erase_if(all, [&](const auto& i) { return i.label.find(only) == std::string::npos; }); // part of a label
        std::map<int, int> per;
        for (const auto& i : all) ++per[i.chamber->type];
        printf("around %.0f,%.0f m (%.0f m high), %.1f s:", x * 0.1, z * 0.1, double(gen.surfaceAt(i64(x), i64(z)).height) * 0.1, now() - t0);
        for (const auto& [t, n] : per) printf(" %s %d (%.0f per km2)", kinds[size_t(t)].first.c_str(), n, n / std::pow(radius * 2e-4, 2.0));
        printf("\n");
        for (size_t i = 0; i < std::min<size_t>(all.size(), count ? 6 : 0); ++i) printf("  %-28s entry %.1f,%.1f,%.1f\n", all[i].label.c_str(), all[i].entry.x * 0.1, all[i].entry.y * 0.1, all[i].entry.z * 0.1);
        if (count) continue;
        int bad = 0;
        nlohmann::json shots = nlohmann::json::array();
        const size_t most = argc > a + 2 ? size_t(atoi(argv[a + 2])) : 6;
        for (size_t i = 0; i < std::min(all.size(), most); ++i) {
            const CaveChamber& c = *all[i].chamber;
            const double t1 = now();
            const i64vec3 lo = floorDiv(i64vec3(glm::floor(c.lo)), i64(32)), hi = floorDiv(i64vec3(glm::floor(c.hi)), i64(32)), n = hi - lo + i64(1);
            std::vector<WorldGenerator::Result> chunks(size_t(n.x * n.y * n.z));
            std::atomic<size_t> next{0};
            std::vector<std::thread> pool;
            for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < chunks.size();) chunks[k] = gen.generate(0, lo + i64vec3(i64(k) % n.x, i64(k) / n.x % n.y, i64(k) / n.x / n.y)); });
            for (auto& t : pool) t.join();
            const double made = now() - t1;
            auto at = [&](i64vec3 p) -> MaterialId {
                const i64vec3 k = i64vec3(p.x >> 5, p.y >> 5, p.z >> 5) - lo;
                if (k.x < 0 || k.y < 0 || k.z < 0 || k.x >= n.x || k.y >= n.y || k.z >= n.z) return MaterialId(1);
                const auto& r = chunks[size_t(k.x + n.x * (k.y + n.y * k.z))];
                return r.chunk ? r.chunk->get(int(p.x & 31), int(p.y & 31), int(p.z & 31)) : r.uniform;
            };
            auto voxel = [&](vec3 q) { return i64vec3(glm::floor(c.world(q))); };
            auto solid = [&](i64vec3 p) { const MaterialId v = at(p); return v != AIR && !mats.isPlant(v) && !mats.isLiquid(v); };
            auto fits = [&](i64vec3 p) { for (int y = 0; y < 17; ++y) for (int dz = -2; dz <= 2; ++dz) for (int dx = -2; dx <= 2; ++dx) if (solid(p + i64vec3(dx, y, dz))) return false; return true; };
            auto stands = [&](i64vec3 p) { for (int dz = -2; dz <= 2; ++dz) for (int dx = -2; dx <= 2; ++dx) if (solid(p + i64vec3(dx, -1, dz))) return true; return false; };
            { // What can be heard (D-H36): every voice in the air, beside a voxel that makes it.
                static const char* NAMES[] = {"fire", "kettle", "fall", "chime", "dripPool", "dripStone", "creak", "ash", "ice"};
                std::vector<ChamberVoice> voices;
                gen.chamberVoicesNear(c.origin, dvec3(1.0), voices);
                std::map<std::string, std::pair<int, int>> heard; // right, wrong
                for (const ChamberVoice& v : voices) {
                    const i64vec3 p(glm::floor(v.cause));
                    bool there = v.material == 0 && mats.isSolid(at(p));
                    if (v.material != 0) for (int k = 0; k < 27; ++k) there |= at(p + i64vec3(k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1)) == v.material;
                    const bool ok = there && !solid(i64vec3(glm::floor(v.at)));
                    if (!ok) printf("  %s wrong: cause %s at %.1f,%.1f,%.1f %s, sounds in %s\n", NAMES[size_t(v.kind)], mats.get(at(p)).name.c_str(), v.cause.x, v.cause.y, v.cause.z, there ? "ok" : "missing", mats.get(at(i64vec3(glm::floor(v.at)))).name.c_str());
                    ++(ok ? heard[NAMES[size_t(v.kind)]].first : heard[NAMES[size_t(v.kind)]].second);
                }
                printf("  sounds:");
                for (const auto& [name, k] : heard) printf(" %s %d%s", name.c_str(), k.first, k.second ? (" (WRONG " + std::to_string(k.second) + ")").c_str() : "");
                printf("%s\n", voices.empty() ? " none" : "");
            }
            // Walk from the passage: steps of 4 voxels up or down.
            std::unordered_set<u64> seen;
            std::deque<i64vec3> todo;
            auto add = [&](i64vec3 p) { if (seen.insert(hash3(p.x, p.y, p.z, 5)).second) todo.push_back(p); };
            for (int dx = 0; dx < 16 && todo.empty(); ++dx) for (int y = -6; y < 9 && todo.empty(); ++y) if (const i64vec3 p = voxel({-c.half.x - c.neck + dx, float(y) + 0.5f, 0.5f}); fits(p) && stands(p)) add(p);
            const bool start = !todo.empty();
            float deepest = -1e9f;
            size_t inside = 0;
            while (!todo.empty()) {
                const i64vec3 p = todo.front(); todo.pop_front();
                const vec3 q = c.local(dvec3(p) + 0.5);
                deepest = std::max(deepest, q.x);
                if (q.x > -c.half.x && glm::abs(q.z) < c.half.z + 8.0f && q.y < c.half.y + 8.0f && chamberAir(c, q) > -3.0f) { // not a passage that runs past beside or below it
                    if (!inside++ && c.kind == CaveChamber::Kind::Treasury) printf("  inside: first at local %.0f,%.0f,%.0f of half %.0f,%.0f,%.0f, air %.1f\n", q.x, q.y, q.z, c.half.x, c.half.y, c.half.z, chamberAir(c, q));
                }
                for (const i64vec3 d : {i64vec3(1, 0, 0), i64vec3(-1, 0, 0), i64vec3(0, 0, 1), i64vec3(0, 0, -1)})
                    for (int up = 5; up >= -5; --up) if (const i64vec3 to = p + d + i64vec3(0, up, 0); stands(to) && fits(to)) { if (glm::abs(c.local(dvec3(to)).z) < c.half.z * 1.2f) add(to); break; }
            }
            // The shell: 3 to 9 voxels behind every wall there is rock.
            vec3 holeLo(1e9f), holeHi(-1e9f);
            size_t holes = 0, wet = 0, shell = 0;
            for (float qz = -c.half.z - 12; qz <= c.half.z + 12; qz += 2) for (float qy = -11 - c.depth; qy < c.half.y + 14; qy += 2) for (float qx = -c.half.x + 2; qx <= c.half.x + 12; qx += 2) {
                const vec3 q(std::floor(qx) + 0.5f, qy + 0.5f, std::floor(qz) + 0.5f); // middle of a voxel
                if (const float d = chamberAir(c, q); d < -3.0f && d > -9.0f) { const MaterialId v = at(voxel(q)); ++shell, holes += v == AIR, wet += mats.isLiquid(v); if (v == AIR) holeLo = glm::min(holeLo, q), holeHi = glm::max(holeHi, q); }
            }
            // Treasury: rays through the crack.
            int through = 0;
            if (c.kind == CaveChamber::Kind::Treasury)
                for (float y = 4; y < 26; y += 1) for (float z = -7; z <= 7; z += 1) {
                    bool free = true;
                    for (float s = 0; s < 1.0f && free; s += 0.01f) free = !solid(voxel(glm::mix(vec3(-c.half.x - c.neck + c.wall - 4, 16, z), vec3(-c.half.x - 27.0f, y, z * 0.4f), s)));
                    through += free;
                }
            const bool ok = start && (c.kind == CaveChamber::Kind::Treasury ? !inside && through > 0 : inside > 3000) && !holes && (!wet || c.kind == CaveChamber::Kind::Garden || c.kind == CaveChamber::Kind::Hermitage);
            bad += !ok;
            if (holes) printf("  holes in %.0f..%.0f, %.0f..%.0f, %.0f..%.0f of %.0f %.0f %.0f\n", holeLo.x, holeHi.x, holeLo.y, holeHi.y, holeLo.z, holeHi.z, c.half.x, c.half.y, c.half.z);
            struct View { const char* name; vec3 from, at; };
            std::vector<View> views;
            const float hx = c.half.x, mouth = -c.half.x - c.neck;
            if (c.kind == CaveChamber::Kind::Treasury) views = {{"riss", {mouth - 3, 16, 5}, {mouth + c.wall + 2, 13, 0}}, {"halle", {-hx + 4, 17, 0}, {60, 20, 0}}, {"thron", {22, 26, -8}, {hx - 10, 20, 2}}, {"hort", {-52, 20, 4}, {-30, 14, -50}}};
            else if (c.kind == CaveChamber::Kind::Garden) views = {{"eingang", {-hx + 6, 17, 2}, {40, 18, -6}}, {"haus", {-58, 18, -8}, {-88, 24, -60}}, {"stube", {-86, 16, -44}, {-86, 8, -76}}, {"gestelle", {-128, 18, 14}, {-60, 12, 48}}, {"beete", {-26, 30, 24}, {30, 8, 60}}, {"quelle", {70, 36, 4}, {135, 24, 0}}};
            else if (c.kind == CaveChamber::Kind::Hermitage) views = {{"eingang", {-hx + 5, 17, 0}, {-hx + 82, 14, 0}}, {"fenster", {-hx + 42, 19, -8}, {-hx + 80, 16, 2}}, {"buecher", {-hx + 46, 18, 14}, {-hx + 35, 11, -34}}, {"ofen", {-hx + 40, 18, -10}, {-hx + 46, 9, 34}}, {"balkon", {-hx + 96, 17, 10}, {60, 14, -20}}, {"halle", {60, -8, 40}, {-hx + 88, 12, 0}}};
            else if (c.kind == CaveChamber::Kind::Forest) { const float t = c.seed & 1 ? 1.0f : -1.0f; views = {{"eingang", {-hx + 10, 18, 2}, {0, 32, 0}}, {"mitte", {-60, 24, 6}, {60, 24, -40}}, {"hinten", {0.75f * hx, 34, 10}, {0, 26, 0}}, {"nest", {0.32f * hx, 32, t * 0.2f * c.half.z}, {0.5f * hx, 8, t * 0.55f * c.half.z}}, {"gerippe", {-0.06f * hx, 28, t * -0.36f * c.half.z}, {0.15f * hx, 12, t * -0.68f * c.half.z}}}; }
            else views = {{"eingang", {-hx + 4, 18, 2}, {0, 44, 0}}, {"seite", {-60, 20, 0.78f * c.half.z}, {0, 42, 0}}, {"hinten", {0.74f * hx, 26, 20}, {0, 42, 0}}, {"grabung", {-96, 22, -40}, {-40, 14, -18}}, {"graeber", {-66, 20, -36}, {-72, 6, -80}}};
            for (const View& v : views) {
                const dvec3 from = c.world(v.from) * 0.1, d = c.world(v.at) * 0.1 - from;
                if (const MaterialId m = at(voxel(v.from)); m != AIR) printf("  %s: camera inside %s\n", v.name, mats.get(m).name.c_str());
                auto r = [](double f) { return std::round(f * 100.0) / 100.0; };
                // Off the edges of the voxels: from exactly there the renderer sees a hairline through everything.
                shots.push_back({{"name", all[i].label.substr(0, all[i].label.find(" (")) + std::to_string(i) + "_" + v.name}, {"pos", {r(from.x + 0.03), r(from.y - 1.59), r(from.z + 0.04)}}, {"look", {r(std::atan2(d.x, -d.z) * 57.29578), r(std::atan2(d.y, std::hypot(d.x, d.z)) * 57.29578)}}, {"hour", 12}, {"fly", true}});
            }
            const dvec3 e = all[i].entry * 0.1;
            const double yaw = std::atan2(c.along.x, -c.along.y) * 57.29578;
            printf("%s %-28s style %d entry %.1f,%.1f,%.1f yaw %.0f neck %.0f wall %.0f; start %d reach x %.0f, %zu places inside, shell %zu: %zu holes %zu wet, crack rays %d (%zu chunks %.1f s, all %.1f s)\n", ok ? "ok  " : "BAD ", all[i].label.c_str(), c.style, e.x, e.y, e.z, yaw, c.neck, c.wall, start, deepest, inside, shell, holes, wet, through, chunks.size(), made, now() - t1);
        }
        if (argc > a + 3) std::ofstream(argv[a + 3]) << nlohmann::json{{"shots", shots}}.dump(1);
        printf("%d of %zu bad\n", bad, std::min(all.size(), most));
        break;
    }
}
