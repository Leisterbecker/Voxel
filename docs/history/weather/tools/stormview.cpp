// stormview outdir : storm damage (D-W58) without a GPU: pictures from the CPU, lists and a check. Reads commands from stdin:
//   storm x z force direction age wrack   a storm over x/z (m; force 0..1, direction = degrees the wind blows to, as windDir, age 0..2, wrack m above the sea); force 0 = none
//   lane x z direction radius age         the lane of a tornado through x/z (m), direction as windDir (D-W60)
//   near x z radius                       what it left there: number per kind, the nearest ones with a place to look at them from
//   check x z radius                      are all chunks that change on World::remake's list? time it takes, share that changes
//   m x y z yaw pitch length               materials along a line
//   V name x y z yaw pitch / v name x z up yaw pitch / s x z   as outview (docs/history/worldgen/tools)
// VARIANTS=2 bakes only that many variants of each structure (fast start, other trees than in the game).
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/StormWatch.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <iostream>
#include <map>
#include <sstream>
#include <shared_mutex>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st;
    {
        auto j = loadAsset("structures.json");
        if (const char* q = getenv("VARIANTS")) { // few variants of every structure: starts much faster, good enough for terrain
            const int most = atoi(q);
            for (auto& c : j) for (auto& v : c) if (v.is_object() && v.contains("variants") && v["variants"].is_number()) v["variants"] = std::min(v["variants"].get<int>(), most);
        }
        st.load(j, mats, 6, 0.1f);
    }
    const nlohmann::json biomes = loadAsset("biomes.json");
    WorldGenerator gen(loadAsset("worldgen.json"), biomes, loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const int W = 480, H = 270;
    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream in(line); std::string cmd, name; double x, y = 0, z, up = 0; float yawD, pitchD;
        in >> cmd;
        if (cmd == "s") { in >> x >> z; const auto s = gen.surfaceAt(x * 10, z * 10); printf("s %.1f %.1f ground %.1f water %.1f biome %d\n", x, z, s.height * .1, s.water * .1, s.biome); fflush(stdout); continue; }
        if (cmd == "storm") {
            float force, dir, wrack; int age; in >> x >> z >> force >> dir >> age >> wrack;
            auto d = std::make_shared<StormDamage>(); static u32 version = 0; d->version = ++version;
            if (force > 0) { StormBlow b; b.storm = 1; b.center = dvec2(x, z) * 10.0; b.reach = 1e6f; b.force = force; const float r = dir * 0.0174533f; b.angle = std::atan2(-std::cos(r), std::sin(r)); b.age = age; b.wrack = wrack; d->blows.push_back(b); }
            gen.setStorm(d); continue;
        }
        if (cmd == "lane") {
            float dir, radius; int age; in >> x >> z >> dir >> radius >> age;
            static StormWatch watch; StormWatch::Now now; now.at = dvec2(x + 500, z + 500); const float r = dir * 0.0174533f;
            watch.clear(); watch.drawLane(dvec2(x, z), std::atan2(-std::cos(r), std::sin(r)), 2400, radius, now, 0.1f, nullptr);
            auto d = std::make_shared<StormDamage>(*watch.state()); d->blows.back().age = age; static u32 v = 1000; d->version = ++v; gen.setStorm(d); continue;
        }
        if (cmd == "m") { // materials along a line of 0.1 m steps
            double yaw, pitch, len; in >> x >> y >> z >> yaw >> pitch >> len; const double a = yaw * 0.0174533, b = pitch * 0.0174533; std::string last;
            for (double k = 0; k < len * 10; k += 0.5) {
                const i64vec3 v(glm::floor(dvec3(x * 10 + std::sin(a) * std::cos(b) * k, y * 10 + std::sin(b) * k, z * 10 - std::cos(a) * std::cos(b) * k))); const i64vec3 c(v.x >> 5, v.y >> 5, v.z >> 5);
                const auto r = gen.generate(0, c); const std::string now = mats.get(r.chunk ? r.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : r.uniform).name;
                if (now != last) printf("  %.1f m %s\n", k / 10, now.c_str()); last = now;
            }
            fflush(stdout); continue;
        }
        if (cmd == "near") {
            double r; in >> x >> z >> r; const auto all = gen.stormWrecksNear(dvec3(x, 0, z) * 10.0, r * 10); std::map<std::string, int> kinds;
            for (const auto& w : all) kinds[w.kind]++;
            for (const auto& [k, n] : kinds) printf("%s %d (%.1f/ha)  ", k.c_str(), n, n / (3.1416 * r * r / 1e4));
            printf("\n"); std::map<std::string, int> shown;
            for (const auto& w : all) if (shown[w.kind]++ < 6) printf("  %-12s %-16s %.1f m bei %.1f %.1f %.1f, Ende %.1f %.1f %.1f\n", w.kind, st.get(w.structure).id.c_str(), w.length, w.at.x * .1, w.at.y * .1, w.at.z * .1, w.top.x * .1, w.top.y * .1, w.top.z * .1);
            fflush(stdout); continue;
        }
        if (cmd == "check") {
            double r; in >> x >> z >> r; const auto now = gen.storm(); const auto none = std::make_shared<StormDamage>();
            const auto t0 = std::chrono::steady_clock::now(); std::array<double, WorldGenerator::STORM_LEVELS> reach; reach.fill(r * 10 + 600);
            const auto lists = gen.stormChanges(*none, *now, dvec2(x, z) * 10.0, reach); const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            const double y0 = gen.surfaceAt(x * 10, z * 10).height;
            for (int l = 0; l < WorldGenerator::STORM_LEVELS; ++l) {
                const double size = 32 << l; std::vector<i64vec3> keys; const i64vec3 a(glm::floor((dvec3(x * 10 - r * 10, y0 - 250, z * 10 - r * 10)) / size)), b(glm::floor((dvec3(x * 10 + r * 10, y0 + 450, z * 10 + r * 10)) / size));
                for (i64 kz = a.z; kz <= b.z; ++kz) for (i64 ky = a.y; ky <= b.y; ++ky) for (i64 kx = a.x; kx <= b.x; ++kx) keys.push_back({kx, ky, kz});
                std::map<std::array<i64, 3>, bool> listed; for (const auto& k : lists[l]) listed[{k.x, k.y, k.z}] = true;
                std::vector<WorldGenerator::Result> was(keys.size()); std::vector<char> diff(keys.size(), 0); std::array<double, 2> took{};
                for (int pass = 0; pass < 2; ++pass) {
                    if (pass) gen.setStorm(now); else gen.setStorm(nullptr);
                    const auto t1 = std::chrono::steady_clock::now(); std::atomic<size_t> next{0}; std::vector<std::thread> pool;
                    for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < keys.size();) { auto res = gen.generate(l, keys[k]); if (!pass) was[k] = std::move(res); else for (int q = 0; q < CHUNK_VOLUME && !diff[k]; ++q) {
                        const auto get = [&](const WorldGenerator::Result& c) { return c.chunk ? c.chunk->get(q % 32, q / 32 % 32, q / 1024) : c.uniform; }; diff[k] = get(res) != get(was[k]); } } });
                    for (auto& t : pool) t.join(); took[pass] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count() * 4 / keys.size();
                }
                size_t changed = 0, missed = 0, inBox = 0; for (size_t k = 0; k < keys.size(); ++k) { const bool on = listed.count({keys[k].x, keys[k].y, keys[k].z}); inBox += on; changed += diff[k]; missed += diff[k] && !on; }
                printf("check level %d: %zu chunks, %zu differ, %zu listed, %zu MISSED; %.2f / %.2f ms per chunk without / with\n", l, keys.size(), changed, inBox, missed, took[0], took[1]);
            }
            printf("  list: %.0f ms\n", ms); fflush(stdout); continue;
        }
        if (cmd == "v") { in >> name >> x >> z >> up >> yawD >> pitchD; const auto s = gen.surfaceAt(x * 10, z * 10); y = std::max(s.height, s.water) * 0.1 + up; }
        else if (cmd == "V") in >> name >> x >> y >> z >> yawD >> pitchD;
        else continue;
        const dvec3 eye(x * 10, y * 10 + 16.5, z * 10);
        const float yaw = yawD * 0.0174533f, pitch = pitchD * 0.0174533f;
        const vec3 fw(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
        const vec3 rt = glm::normalize(glm::cross(fw, vec3(0, 1, 0))), upv = glm::cross(rt, fw), sun = glm::normalize(vec3(-0.5f, 0.75f, 0.35f));
        struct Slot { std::once_flag once; WorldGenerator::Result r; };
        std::unordered_map<u64, std::unique_ptr<Slot>> slots; std::shared_mutex lock;
        auto chunkOf = [&](int l, i64vec3 c) -> const WorldGenerator::Result& {
            const u64 key = hash3(c.x, c.y, c.z, 77 + l); Slot* s = nullptr;
            { std::shared_lock g(lock); auto it = slots.find(key); if (it != slots.end()) s = it->second.get(); }
            if (!s) { std::unique_lock g(lock); auto& p = slots[key]; if (!p) p = std::make_unique<Slot>(); s = p.get(); }
            std::call_once(s->once, [&] { s->r = gen.generate(l, c); });
            return s->r;
        };
        const float reach[] = {450, 1100, 2200, 4500, 9000, 16000}; // voxels of level 0
        std::vector<unsigned char> img(W * H * 3); std::atomic<int> row{0}; std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
            for (int py; (py = row++) < H;) for (int px = 0; px < W; ++px) {
                const vec3 d = glm::normalize(fw + rt * ((px + 0.5f) / W * 2 - 1) * 0.95f + upv * (1 - (py + 0.5f) / H * 2) * (0.95f * float(H) / float(W)));
                const vec3 sky = glm::mix(vec3(0.62f, 0.74f, 0.86f), vec3(0.25f, 0.45f, 0.8f), std::clamp(d.y * 1.5f, 0.0f, 1.0f));
                vec3 col = sky; double dist = 0, wet = -1; bool hit = false; vec3 n(0, 1, 0);
                for (int l = 0; l < 6 && !hit; ++l) {
                    const double s = double(1 << l); const dvec3 o = (eye + dvec3(d) * dist) / s;
                    i64vec3 v(i64(std::floor(o.x)), i64(std::floor(o.y)), i64(std::floor(o.z)));
                    const vec3 inv = 1.0f / glm::max(glm::abs(d), vec3(1e-6f)); const ivec3 sg(d.x > 0 ? 1 : -1, d.y > 0 ? 1 : -1, d.z > 0 ? 1 : -1);
                    vec3 tm; for (int k = 0; k < 3; ++k) { const double fr = o[k] - std::floor(o[k]); tm[k] = float(sg[k] > 0 ? 1 - fr : fr) * inv[k]; }
                    const double from = dist, end = (reach[l] - dist) / s; int axis = 1; float at = 0;
                    i64vec3 have(INT64_MAX); const WorldGenerator::Result* r = nullptr;
                    while (at < end) {
                        const i64vec3 c(v.x >> 5, v.y >> 5, v.z >> 5);
                        if (c != have) have = c, r = &chunkOf(l, c);
                        const MaterialId m = r->chunk ? r->chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : r->uniform;
                        if (mats.isWater(m)) { if (wet < 0) wet = from + at * s; }
                        else if (m != AIR) {
                            const auto& def = mats.get(m); n = vec3(0.0f); n[axis] = float(-sg[axis]);
                            const float light = 0.42f + 0.62f * std::max(glm::dot(n, sun), 0.0f) + 0.12f * n.y;
                            col = def.color * light * (1.0f + def.variation * (hashToFloat(hash3(v.x, v.y, v.z, 5)) - 0.5f) * 2.0f) + def.color * std::min(def.emissive, 1.5f);
                            hit = true; at = std::max(at, 0.0f); dist = from + at * s; break;
                        }
                        axis = tm.x < tm.y ? (tm.x < tm.z ? 0 : 2) : (tm.y < tm.z ? 1 : 2);
                        at = tm[axis]; tm[axis] += inv[axis]; v[axis] += sg[axis];
                    }
                    if (!hit) dist = reach[l];
                }
                if (wet >= 0 && wet < 2.0) col = glm::mix(vec3(0.10f, 0.32f, 0.42f), col, hit ? float(std::exp(-dist / 220.0)) : 0.0f), hit = false; // diving
                else if (wet >= 0) col = glm::mix(glm::mix(vec3(0.05f, 0.2f, 0.28f), sky, 0.25f), col, hit ? 0.75f * float(std::exp(-(dist - wet) / 90.0)) : 0.0f), dist = wet, hit = true;
                if (hit) col = glm::mix(sky, col, float(std::exp(-dist / 14000.0)));
                for (int k = 0; k < 3; ++k) img[(px + py * W) * 3 + k] = (unsigned char)(std::pow(std::clamp(col[k], 0.0f, 1.0f), 1 / 2.2f) * 255);
            }
        });
        for (auto& t : pool) t.join();
        FILE* o = fopen((std::string(argv[1]) + "/" + name + ".ppm").c_str(), "wb"); fprintf(o, "P6 %d %d 255\n", W, H); fwrite(img.data(), 1, img.size(), o); fclose(o);
        printf("{\"name\": \"%s\", \"pos\": [%.1f, %.1f, %.1f], \"look\": [%g, %g]}\n", name.c_str(), x, y, z, yawD, pitchD); fflush(stdout);
    }
}
