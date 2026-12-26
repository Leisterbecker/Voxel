// Bright CPU preview of caves for shape and material work: evenly lit from the camera, no GPU, about a second per view.
// Usage: cavepreview scene.json outdir [name filter, "" = all] [far = 1: sees ~3x as far, for placed forms (D-H6)] [bare = 1: no growth]
//          (shots with "pos" m and "look" yaw,pitch) -> outdir/<name>.ppm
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
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 3) return 1;
    std::ifstream f(argv[1]);
    const nlohmann::json scene = nlohmann::json::parse(f, nullptr, true, true);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    nlohmann::json caves = loadAsset("caves.json");
    if (argc > 5 && atoi(argv[5]) != 0) // bare: the shape of the space without rooms and growth
        for (auto& u : caves["underground"]) u["features"] = nlohmann::json::array(), u.erase("rooms"), u["rock"].erase("patches");
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), caves, loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const int W = 720, H = 405;
    const bool far = argc > 4 && atoi(argv[4]) != 0;
    const float fall = far ? 500000.0f : 40000.0f;
    for (const auto& shot : scene["shots"]) {
        const std::string name = shot["name"];
        if (argc > 3 && name.find(argv[3]) == std::string::npos) continue;
        const dvec3 eye(shot["pos"][0].get<double>() * 10, shot["pos"][1].get<double>() * 10 + 16.5, shot["pos"][2].get<double>() * 10);
        const float yaw = shot["look"][0].get<float>() * 0.0174533f, pitch = shot["look"][1].get<float>() * 0.0174533f;
        const vec3 fw(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
        const vec3 rt = glm::normalize(glm::cross(fw, vec3(0, 1, 0))), up = glm::cross(rt, fw);
        // Chunks in a dense window around the eye, generated on demand.
        const int R = far ? 27 : 14, D = 2 * R + 1;
        struct Slot { std::once_flag once; WorldGenerator::Result r; };
        std::unique_ptr<Slot[]> slots(new Slot[D * D * D]);
        const i64vec3 c0(i64(std::floor(eye.x / 32)) - R, i64(std::floor(eye.y / 32)) - R, i64(std::floor(eye.z / 32)) - R);
        auto at = [&](i64vec3 v, bool& in) -> MaterialId {
            const i64vec3 c = i64vec3(v.x >> 5, v.y >> 5, v.z >> 5) - c0;
            in = c.x >= 0 && c.y >= 0 && c.z >= 0 && c.x < D && c.y < D && c.z < D;
            if (!in) return AIR;
            Slot& s = slots[c.x + c.y * D + c.z * D * D];
            std::call_once(s.once, [&] { s.r = gen.generate(0, c + c0); });
            return s.r.chunk ? s.r.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : s.r.uniform;
        };
        std::vector<unsigned char> img(W * H * 3);
        std::atomic<int> row{0};
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
            for (int y; (y = row++) < H;) for (int x = 0; x < W; ++x) {
                const vec3 d = glm::normalize(fw + rt * ((x + 0.5f) / W * 2 - 1) * 0.95f + up * (1 - (y + 0.5f) / H * 2) * (0.95f * float(H) / float(W)));
                i64vec3 v(i64(std::floor(eye.x)), i64(std::floor(eye.y)), i64(std::floor(eye.z)));
                const ivec3 s(d.x > 0 ? 1 : -1, d.y > 0 ? 1 : -1, d.z > 0 ? 1 : -1);
                const vec3 inv = 1.0f / glm::max(glm::abs(d), vec3(1e-6f));
                vec3 tm;
                for (int k = 0; k < 3; ++k) { const double fr = eye[k] - std::floor(eye[k]); tm[k] = float(s[k] > 0 ? 1 - fr : fr) * inv[k]; }
                int axis = 1; float dist = 0, wet = 0; vec3 col(0.02f, 0.02f, 0.03f), glow(0.0f);
                for (int i = 0; i < (far ? 2400 : 1200); ++i) {
                    bool in; const MaterialId m = at(v, in);
                    if (!in) break;
                    if (mats.isWater(m)) { if (wet == 0) wet = dist + 1e-3f; } // clear, tinted below
                    else if (m != AIR) {
                        const auto& def = mats.get(m);
                        vec3 n(0.0f); n[axis] = float(-s[axis]);
                        // Corner darkening from the neighbours in front of the face.
                        int occ = 0; const i64vec3 fv = v + i64vec3(n);
                        for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) { i64vec3 q = fv; q[(axis + 1) % 3] += a; q[(axis + 2) % 3] += b; bool ii; const MaterialId o = at(q, ii); occ += o != AIR && !mats.isWater(o); }
                        const float light = (0.3f + 0.5f * std::abs(glm::dot(n, d)) + 0.2f * (0.5f + 0.5f * n.y)) * (1.0f - 0.07f * occ) * (0.25f + 1.0f / (1.0f + dist * dist / fall));
                        const u64 h = hash3(v.x, v.y, v.z, 5);
                        col = def.color * light * (1.0f + def.variation * (hashToFloat(h) - 0.5f) * 2.0f) + def.color * std::min(def.emissive, 1.5f);
                        break;
                    }
                    axis = tm.x < tm.y ? (tm.x < tm.z ? 0 : 2) : (tm.y < tm.z ? 1 : 2);
                    dist = tm[axis]; tm[axis] += inv[axis]; v[axis] += s[axis];
                }
                if (wet > 0) col = glm::mix(vec3(0.05f, 0.16f, 0.24f), col, (wet < 1.0f ? 0.95f : 0.8f) * std::exp(-(dist - wet) / (wet < 1.0f ? 320.0f : 90.0f))); // under water: clearer than in the game
                for (int k = 0; k < 3; ++k) img[(x + y * W) * 3 + k] = (unsigned char)(std::pow(std::clamp(col[k], 0.0f, 1.0f), 1 / 2.2f) * 255);
            }
        });
        for (auto& t : pool) t.join();
        const std::string out = std::string(argv[2]) + "/" + name + ".ppm";
        FILE* o = fopen(out.c_str(), "wb"); fprintf(o, "P6 %d %d 255\n", W, H); fwrite(img.data(), 1, img.size(), o); fclose(o);
        printf("%s\n", out.c_str());
    }
}
