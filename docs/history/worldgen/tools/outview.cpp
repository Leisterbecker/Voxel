// outview outdir : camera poses above ground without a GPU, a few seconds per view (coarser voxels in the distance, flat light).
// Reads commands from stdin, so one start serves many views:
//   v name x z up yaw pitch   feet `up` m above ground or water; prints the pose as JSON, writes outdir/name.ppm
//   V name x y z yaw pitch    absolute feet height
//   s x z                     ground, water, biome
// VARIANTS=2 in the environment bakes only that many variants of each structure (fast start).
//   k kind x z radius         nearest small spot (D-G44) of a kind around a place, seen from close by; writes outdir/kind.ppm
//   c x z radius              small spots around a place: number per hectare, share of the ground, kinds
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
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
        if (cmd == "c") {
            double r; in >> x >> z >> r; std::map<std::string, int> kinds; double area = 0;
            const auto all = gen.spotsNear(x * 10, z * 10, r * 10);
            for (const auto& k : all) kinds[k.name]++, area += 3.1416 * k.radius * k.radius * 0.01;
            const double ha = 3.1416 * r * r / 1e4; printf("c %.0f %.0f biome %d: %.1f per ha, %.1f %% of the ground:", x, z, gen.surfaceAt(x * 10, z * 10).biome, all.size() / ha, area / ha / 100);
            for (const auto& [n, c] : kinds) printf(" %s %d", n.c_str(), c);
            printf("\n"); fflush(stdout); continue;
        }
        if (cmd == "k") {
            double r; in >> name >> x >> z >> r; const WorldGenerator::SpotInfo* best = nullptr; const auto all = gen.spotsNear(x * 10, z * 10, r * 10);
            for (const auto& k : all) if (k.name == name && (!best || glm::length(k.center - dvec2(x, z) * 10.0) < glm::length(best->center - dvec2(x, z) * 10.0))) best = &k;
            if (!best) { printf("%s: none\n", name.c_str()); fflush(stdout); continue; }
            // From the side where the ground allows a free look down on it.
            const double at = best->radius * 0.1 + 4.5, gy = gen.surfaceAt(best->center.x, best->center.y).height * 0.1; double top = -1e9;
            for (int a = 0; a < 8; ++a) {
                const double az = a * 0.7854, ex = best->center.x * 0.1 + std::sin(az) * at, ez = best->center.y * 0.1 + std::cos(az) * at;
                const auto s = gen.surfaceAt(ex * 10, ez * 10); const double g = std::max(s.height, s.water) * 0.1;
                if (g - gy > top) top = g - gy, x = ex, z = ez, y = g + 0.5 + 0.2 * at, yawD = float(-az * 57.2958);
            }
            pitchD = float(-std::atan2(y + 1.65 - gy, at) * 57.2958 * 0.85);
        } else if (cmd == "v") { in >> name >> x >> z >> up >> yawD >> pitchD; const auto s = gen.surfaceAt(x * 10, z * 10); y = std::max(s.height, s.water) * 0.1 + up; }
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
        const float reach[] = {250, 700, 1800, 4500, 9000, 16000}; // voxels of level 0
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
