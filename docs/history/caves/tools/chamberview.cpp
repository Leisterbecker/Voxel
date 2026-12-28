// A chamber (D-H34) alone, without the caves around it: evenly lit views in seconds, for work on its shape.
// Usage: chamberview outdir treasury|mushroom_garden|ice_tomb|cave_hermitage|buried_forest [seed = 1] [style = 0] [state = 0] [level = 0]   -> outdir/<view>.ppm
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 3) return 1;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    const std::string name = argv[2];
    auto arg = [&](int i, int d) { return argc > i ? atoi(argv[i]) : d; };
    CaveChamber c;
    ChamberStyle style;
    const nlohmann::json all = loadAsset("caves.json");
    for (const auto& t : all["chambers"]["types"]) if (t["name"] == name) {
        c.kind = name == "treasury" ? CaveChamber::Kind::Treasury : name == "ice_tomb" ? CaveChamber::Kind::IceTomb : name == "cave_hermitage" ? CaveChamber::Kind::Hermitage : name == "buried_forest" ? CaveChamber::Kind::Forest : CaveChamber::Kind::Garden;
        c.half = vec3(t["size"][0].get<float>(), t["size"][2].get<float>(), t["size"][1].get<float>()) * 10.0f;
        style = loadChamberStyle(c.kind, t["styles"][arg(4, 0)], mats);
    }
    if (c.half.x == 0.0f) return 1;
    c.valid = true, c.depth = chamberDepth(c.kind), c.seed = arg(3, 1) * 7919ull, c.state = arg(5, 0), c.wall = 14, c.neck = c.kind == CaveChamber::Kind::Treasury ? 54 : 44;
    c.lo = dvec3(-1000), c.hi = dvec3(1000);
    const int level = arg(6, 0), step = 1 << level;
    const MaterialId clear = mats.id("ice_clear"), glass = mats.id("glass_clear");
    const i64vec3 lo(-256, -64, -256), hi(256, 192, 256), n = (hi - lo) / i64(32 * step);
    std::vector<std::vector<MaterialId>> chunks(n.x * n.y * n.z);
    const MaterialId ground = mats.id("stone"), rock[3] = {ground, mats.id("stone_dark"), ground};
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        for (size_t k; (k = next++) < chunks.size();) {
            const i64vec3 cell(k % n.x, k / n.x % n.y, k / n.x / n.y), o = lo + cell * i64(32 * step);
            auto& ws = chunks[k]; ws.assign(32768, ground);
            drawChamber(ws.data(), level, o, c, style, rock, mats);
        }
    });
    for (auto& t : pool) t.join();
    auto get = [&](vec3 p) -> MaterialId {
        const i64vec3 q = i64vec3(glm::floor(p)) - lo;
        if (q.x < 0 || q.y < 0 || q.z < 0 || q.x >= hi.x - lo.x || q.y >= hi.y - lo.y || q.z >= hi.z - lo.z) return p.y < 0 ? ground : AIR;
        const i64vec3 v = q / i64(step), c = v / i64(32);
        return chunks[c.x + n.x * (c.y + n.y * c.z)][voxelIndex(int(v.x & 31), int(v.y & 31), int(v.z & 31))];
    };
    struct View { const char* name; vec3 eye, to; };
    std::vector<View> views;
    if (c.kind == CaveChamber::Kind::Treasury) views = {{"entry", {-92, 17, 0}, {60, 20, 0}}, {"end", {20, 24, -8}, {90, 18, 2}}, {"over", {80, 66, 30}, {-60, 0, -14}}, {"side", {-50, 20, 6}, {-30, 14, -50}}, {"corridor", {-120, 14, -2}, {-60, 12, 0}}, {"crack", {-c.half.x - c.neck - 4, 16, 6}, {-c.half.x - 38, 12, 0}}, {"statue", {0, 20, 0}, {44, 30, 34}}};
    else if (c.kind == CaveChamber::Kind::Garden) views = {{"entry", {-150, 18, 2}, {40, 18, -6}}, {"over", {128, 68, 60}, {-60, 0, -10}}, {"house", {-60, 20, -8}, {-90, 22, -60}}, {"inside", {-86, 16, -42}, {-86, 8, -74}}, {"racks", {-128, 18, 14}, {-60, 12, 48}}, {"beds", {-20, 28, 24}, {30, 8, 60}}, {"grave", {76, 34, -24}, {108, 18, -54}}, {"spring", {70, 36, 4}, {135, 24, 0}}, {"stairs", {-70, 18, 0}, {40, 14, 14}}};
    else if (c.kind == CaveChamber::Kind::Hermitage) views = {{"entry", {-140, 17, 0}, {-60, 14, 0}}, {"shelf", {-94, 18, 14}, {-105, 11, -34}}, {"bed", {-90, 19, -14}, {-118, 6, 34}}, {"stove", {-104, 18, -4}, {-94, 9, 34}}, {"window", {-98, 19, -8}, {-60, 16, 2}}, {"desk", {-88, 18, -6}, {-72, 10, -30}}, {"ledge", {-50, 17, 10}, {60, 20, -20}}, {"hall", {110, 20, 50}, {-60, 10, 0}}, {"stairs", {10, -8, 60}, {-55, 0, 10}}};
    else if (c.kind == CaveChamber::Kind::Forest) views = {{"entry", {-150, 18, 2}, {0, 30, 0}}, {"middle", {-60, 20, 6}, {60, 24, -40}}, {"back", {130, 30, 20}, {0, 24, 0}}, {"over", {60, 85, 70}, {-30, 0, -20}}, {"nest", {50, 30, c.seed & 1 ? 30 : -30}, {82, 8, c.seed & 1 ? 77 : -77}}, {"ribs", {-10, 24, c.seed & 1 ? -50 : 50}, {25, 14, c.seed & 1 ? -95 : 95}}, {"ground", {-90, 50, 0}, {-60, 0, 4}}};
    else views = {{"entry", {-150, 18, 2}, {0, 38, 0}}, {"left", {-60, 20, 118}, {0, 40, 0}}, {"right", {-40, 20, -118}, {0, 40, 0}}, {"back", {112, 26, 20}, {0, 40, 0}}, {"over", {-90, 90, -60}, {0, 30, 0}}, {"notch", {-96, 22, -40}, {-40, 14, -18}}, {"digger", {-70, 18, -40}, {-72, 8, -80}}};
    for (const View& v : views) {
        constexpr int W = 480, H = 400;
        std::vector<u8> img(W * H * 3);
        const vec3 fw = glm::normalize(v.to - v.eye), rt = glm::normalize(glm::cross(fw, vec3(0, 1, 0))), up = glm::cross(rt, fw), sun = glm::normalize(vec3(-0.45f, 0.8f, 0.5f));
        std::atomic<int> row{0};
        std::vector<std::thread> th;
        for (int t = 0; t < 4; ++t) th.emplace_back([&] {
            for (int y; (y = row++) < H;) for (int x = 0; x < W; ++x) {
                const vec3 d = glm::normalize(fw + rt * ((x - W * 0.5f) / (H * 0.75f)) - up * ((y - H * 0.5f) / (H * 0.75f)));
                int thick = 0;
                auto cast = [&](vec3 o, vec3 dir, float far, vec3& nor, float& t) -> MaterialId {
                    vec3 cell = glm::floor(o / float(step)); const vec3 inv = 1.0f / dir, sg = glm::sign(dir);
                    vec3 tm = (cell * float(step) + glm::max(sg, vec3(0)) * float(step) - o) * inv;
                    for (int i = 0; i < 2200 / step; ++i) {
                        const int a = tm.x < tm.y ? (tm.x < tm.z ? 0 : 2) : (tm.y < tm.z ? 1 : 2);
                        if (tm[a] > far) return AIR;
                        t = tm[a];
                        cell[a] += sg[a], tm[a] += std::abs(inv[a]) * step;
                        if (const MaterialId m = get((cell + 0.5f) * float(step)); m == clear) thick += 1; else if (m != AIR && m != glass) { nor = vec3(0), nor[a] = -sg[a]; return m; }
                    }
                    return AIR;
                };
                float b = 0, unused = 0;
                vec3 nor(0), dummy, col(0.10f, 0.12f, 0.16f);
                const MaterialId m = cast(v.eye, d, 2000, nor, b);
                const int seen = thick;
                if (m != AIR) {
                    const vec3 p = v.eye + d * b + nor * 0.6f;
                    const float light = 0.35f + 0.1f * nor.y + (cast(p, sun, 700, dummy, unused) == AIR ? 0.75f * std::max(glm::dot(nor, sun), 0.0f) : 0.0f);
                    col = vec3(mats.get(m).color) * (light + std::min(mats.get(m).emissive, 1.5f));
                }
                if (seen) col = glm::mix(col, vec3(0.25f, 0.55f, 0.7f), 0.12f + 0.5f * (1.0f - std::exp(-0.01f * seen)));
                for (int k = 0; k < 3; ++k) img[(y * W + x) * 3 + k] = u8(std::clamp(std::pow(col[k], 1 / 2.2f), 0.0f, 1.0f) * 255);
            }
        });
        for (auto& t : th) t.join();
        std::ofstream o(std::string(argv[1]) + "/" + v.name + ".ppm", std::ios::binary);
        o << "P6\n" << W << " " << H << "\n255\n"; o.write(reinterpret_cast<char*>(img.data()), img.size());
    }
}
