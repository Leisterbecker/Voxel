// Dwarven forge (D-H33) alone, without the cave around it: evenly lit views in seconds, for work on its shape.
// Usage: forgeview outdir [seed = 1] [style = 0] [level = 0]   -> outdir/<view>.ppm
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
    if (argc < 2) return 1;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    const nlohmann::json styles = loadAsset("caves.json")["wonders"]["forge"]["styles"];
    const ForgeStyle style = loadForgeStyle(styles[argc > 3 ? atoi(argv[3]) : 0], mats);
    const int level = argc > 4 ? atoi(argv[4]) : 0, step = 1 << level;
    CaveForm f; f.type = CaveForm::Type::ForgeHall, f.a = 500, f.h = 400;
    Wonder w; w.kind = Wonder::Kind::Forge, w.form = &f, w.seed = argc > 2 ? atoi(argv[2]) : 1;
    layForge(w);
    const i64vec3 lo(-512, -96, -512), hi(512, 416, 512), n = (hi - lo) / i64(32 * step);
    std::vector<std::vector<MaterialId>> chunks(n.x * n.y * n.z);
    const MaterialId ground = mats.id("limestone_dark");
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        for (size_t k; (k = next++) < chunks.size();) {
            const i64vec3 c(k % n.x, k / n.x % n.y, k / n.x / n.y), o = lo + c * i64(32 * step);
            auto& ws = chunks[k]; ws.assign(32768, AIR);
            for (int z = 0; z < 32; ++z) for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) if (float past = 0.0f; float(o.y + y * step) < forgeFloor(f, vec3(o.x + x * step, 0, o.z + z * step), past)) ws[voxelIndex(x, y, z)] = ground;
            drawForge(ws.data(), level, o, w, style, mats);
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
    const View views[] = {{"entry", {-440, 17, 4}, {0, 60, -60}}, {"face", {30, 60, -90}, {0, 120, -372}}, {"over", {-330, 260, 330}, {40, 20, -80}}, {"quay", {-190, 24, 60}, {130, 60, 180}}, {"hearth", {-150, 20, -110}, {-215, 24, -220}},
                          {"anvil", {-80, 40, 90}, {0, 50, 0}}, {"mouth", {-60, 30, -250}, {0, 80, -372}}, {"back", {300, 120, -300}, {-60, 40, 60}}, {"lake", {60, 30, 400}, {0, 60, 0}}, {"top", {0, 405, 60}, {0, 0, -30}}};
    for (const View& v : views) {
        constexpr int W = 480, H = 400;
        std::vector<u8> img(W * H * 3);
        const vec3 fw = glm::normalize(v.to - v.eye), rt = glm::normalize(glm::cross(fw, vec3(0, 1, 0))), up = glm::cross(rt, fw), sun = glm::normalize(vec3(-0.45f, 0.8f, 0.5f));
        std::atomic<int> row{0};
        std::vector<std::thread> th;
        for (int t = 0; t < 4; ++t) th.emplace_back([&] {
            for (int y; (y = row++) < H;) for (int x = 0; x < W; ++x) {
                const vec3 d = glm::normalize(fw + rt * ((x - W * 0.5f) / (H * 0.75f)) - up * ((y - H * 0.5f) / (H * 0.75f)));
                auto cast = [&](vec3 o, vec3 dir, float far, vec3& nor, float& t) -> MaterialId {
                    vec3 cell = glm::floor(o / float(step)); const vec3 inv = 1.0f / dir, sg = glm::sign(dir);
                    vec3 tm = (cell * float(step) + glm::max(sg, vec3(0)) * float(step) - o) * inv;
                    for (int i = 0; i < 2200 / step; ++i) {
                        const int a = tm.x < tm.y ? (tm.x < tm.z ? 0 : 2) : (tm.y < tm.z ? 1 : 2);
                        if (tm[a] > far) return AIR;
                        t = tm[a];
                        cell[a] += sg[a], tm[a] += std::abs(inv[a]) * step;
                        if (const MaterialId m = get((cell + 0.5f) * float(step)); m != AIR) { nor = vec3(0), nor[a] = -sg[a]; return m; }
                    }
                    return AIR;
                };
                float b = 0, unused = 0;
                vec3 nor(0), dummy, col(0.10f, 0.12f, 0.16f);
                const MaterialId m = cast(v.eye, d, 2000, nor, b);
                if (m != AIR) {
                    const vec3 p = v.eye + d * b + nor * 0.6f;
                    const float light = 0.35f + 0.1f * nor.y + (cast(p, sun, 700, dummy, unused) == AIR ? 0.75f * std::max(glm::dot(nor, sun), 0.0f) : 0.0f);
                    col = vec3(mats.get(m).color) * (light + mats.get(m).emissive);
                }
                for (int k = 0; k < 3; ++k) img[(y * W + x) * 3 + k] = u8(std::clamp(std::pow(col[k], 1 / 2.2f), 0.0f, 1.0f) * 255);
            }
        });
        for (auto& t : th) t.join();
        std::ofstream o(std::string(argv[1]) + "/" + v.name + ".ppm", std::ios::binary);
        o << "P6\n" << W << " " << H << "\n255\n"; o.write(reinterpret_cast<char*>(img.data()), img.size());
    }
    printf("seed %llu, broken %u\n", (unsigned long long)w.seed, w.broken);
}
