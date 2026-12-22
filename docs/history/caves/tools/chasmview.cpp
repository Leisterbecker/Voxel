// CPU view of the chasm (D-H11) for shape and colour work: one level of detail, daylight fading with depth, no GPU.
// Usage: chasmview outdir level name dx,dy,dz yaw,pitch [name dx,dy,dz yaw,pitch ...]   (m, relative to the first site's rim centre;
//        env SITE=1 for the second) -> outdir/<name>.ppm. Also prints generation time per chunk and the share of openings that reach caves.
#include "core/Hash.hpp"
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
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 6) return 1;
    const int level = atoi(argv[2]);
    const double st0 = 1 << level;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    nlohmann::json caves = loadAsset("caves.json");
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), caves, loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const int W = 720, H = 405;
    if (gen.chasms().sites().empty()) return puts("no chasm"), 1;
    const auto& site = gen.chasms().sites()[getenv("SITE") ? atoi(getenv("SITE")) % gen.chasms().sites().size() : 0];
    // Where the path starts: on the rim, a few steps outside.
    for (const auto& s : gen.chasms().sites())
        for (double r = 0.5 * s.radius; r < 2.0 * s.radius; r += 5) {
            const double turn = double(hashToFloat(s.seed)) * 6.2831853;
            const dvec3 p = s.center + dvec3(std::cos(turn) * r, 0, std::sin(turn) * r);
            if (gen.chasms().rimDistance(p.x, p.z) < 60.0f) continue;
            printf("rim of %s: %.1f,%.1f,%.1f look %.0f,-20\n", s.name.c_str(), p.x * 0.1, gen.surfaceAt(p.x, p.z).height * 0.1 + 0.2, p.z * 0.1, std::atan2(-std::cos(turn), std::sin(turn)) * 57.29578);
            break;
        }
    // Standing on the winding path at the depths of env PATH (m, comma separated), looking across the hole.
    if (const char* list = getenv("PATH_AT"))
        for (const auto& s : gen.chasms().sites())
            for (const char* q = list; q; q = strchr(q, ',') ? strchr(q, ',') + 1 : nullptr) {
                const double depth = atof(q) * 10, pitch = loadAsset("caves.json")["chasm"]["pathPitch"].get<double>() * 10, turn = 6.2831853 * (depth / pitch + double(hashToFloat(s.seed)));
                const double r = gen.chasms().pathRadius(s, float(depth), float(std::fmod(turn, 6.2831853))) - 24;
                const dvec3 p = s.center + dvec3(std::cos(turn) * r, -depth + 3, std::sin(turn) * r);
                printf("path of %s at %.0f m: %.1f,%.1f,%.1f look %.0f\n", s.name.c_str(), depth * 0.1, p.x * 0.1, p.y * 0.1, p.z * 0.1, std::atan2(-std::cos(turn), std::sin(turn)) * 57.29578);
            }
    for (int arg = 3; arg + 2 < argc; arg += 3) {
        const std::string name = argv[arg];
        dvec3 rel; float look[2];
        sscanf(argv[arg + 1], "%lf,%lf,%lf", &rel.x, &rel.y, &rel.z), sscanf(argv[arg + 2], "%f,%f", look, look + 1);
        if (argv[arg + 1][0] == 'm') { // "m<number>,<distance>": towards an opening, look = offset from facing it
            int id = 0; double away = 100;
            sscanf(argv[arg + 1], "m%d,%lf", &id, &away);
            const auto& m = site.mouths[id % site.mouths.size()];
            dvec3 in = dvec3(m.a - m.b); in.y = 0; in = glm::normalize(in);
            rel = dvec3(m.a) * 0.1 + in * away + dvec3(0, 0.15 * away, 0);
            look[0] += float(std::atan2(-in.x, in.z) * 57.29578), look[1] -= 8.0f;
            printf("opening %d: depth %.0f m, radius %.0f m, eye %.0f,%.0f,%.0f\n", id, -m.a.y * 0.1, m.ra * 0.1, rel.x, rel.y, rel.z);
        }
        const dvec3 eye = (site.center + rel * 10.0) / st0;
        const float yaw = look[0] * 0.0174533f, pitch = look[1] * 0.0174533f;
        const vec3 fw(std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch));
        const vec3 rt = glm::normalize(glm::cross(fw, vec3(0, 1, 0))), up = glm::cross(rt, fw);
        // Chunks in a dense window around the eye, generated on demand.
        const int R = 44, D = 2 * R + 1;
        struct Slot { std::once_flag once; WorldGenerator::Result r; };
        std::unique_ptr<Slot[]> slots(new Slot[D * D * D]);
        const i64vec3 c0(i64(std::floor(eye.x / 32)) - R, i64(std::floor(eye.y / 32)) - R, i64(std::floor(eye.z / 32)) - R);
        auto at = [&](i64vec3 v, bool& in) -> MaterialId {
            const i64vec3 c = i64vec3(v.x >> 5, v.y >> 5, v.z >> 5) - c0;
            in = c.x >= 0 && c.y >= 0 && c.z >= 0 && c.x < D && c.y < D && c.z < D;
            if (!in) return AIR;
            Slot& s = slots[c.x + c.y * D + c.z * D * D];
            std::call_once(s.once, [&] { s.r = gen.generate(level, c + c0); });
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
                int axis = 1; float dist = 0; vec3 col(0.02f, 0.02f, 0.03f), glow(0.0f);
                for (int i = 0; i < 5000; ++i) {
                    bool in; const MaterialId m = at(v, in);
                    if (!in) { col = d.y > -0.05f ? vec3(0.45f, 0.6f, 0.8f) : vec3(0.01f, 0.012f, 0.02f); break; }
                    if (m != AIR) {
                        const auto& def = mats.get(m);
                        vec3 n(0.0f); n[axis] = float(-s[axis]);
                        // Corner darkening from the neighbours in front of the face.
                        int occ = 0; const i64vec3 fv = v + i64vec3(n);
                        for (int a = -1; a <= 1; ++a) for (int b = -1; b <= 1; ++b) { i64vec3 q = fv; q[(axis + 1) % 3] += a; q[(axis + 2) % 3] += b; bool ii; occ += at(q, ii) != AIR; }
                        const float depth = std::max(float((site.center.y / st0 - double(v.y)) * st0 * 0.1), 0.0f), far = dist * float(st0) * 0.1f;
                        const float day = 0.12f + 0.88f * std::exp(-depth / 420.0f), lamp = 0.9f / (1.0f + far * far / 60000.0f);
                        const vec3 sun = glm::normalize(vec3(0.45f, 0.8f, 0.4f));
                        const float light = ((0.35f + 0.65f * std::max(glm::dot(n, sun), 0.0f) + 0.15f * n.y) * day + (0.3f + 0.5f * std::abs(glm::dot(n, d))) * lamp * (1.0f - day)) * (1.0f - 0.06f * occ);
                        const u64 h = hash3(v.x, v.y, v.z, 5);
                        col = def.color * light * (1.0f + def.variation * (hashToFloat(h) - 0.5f) * 2.0f) + def.color * std::min(def.emissive, 1.5f);
                        const float mist = 1.0f - std::exp(-far / 2600.0f);
                        col = glm::mix(col, vec3(0.5f, 0.6f, 0.7f) * day, mist);
                        break;
                    }
                    axis = tm.x < tm.y ? (tm.x < tm.z ? 0 : 2) : (tm.y < tm.z ? 1 : 2);
                    dist = tm[axis]; tm[axis] += inv[axis]; v[axis] += s[axis];
                }
                for (int k = 0; k < 3; ++k) img[(x + y * W) * 3 + k] = (unsigned char)(std::pow(std::clamp(col[k], 0.0f, 1.0f), 1 / 2.2f) * 255);
            }
        });
        for (auto& t : pool) t.join();
        const std::string out = std::string(argv[1]) + "/" + name + ".ppm";
        FILE* o = fopen(out.c_str(), "wb"); fprintf(o, "P6 %d %d 255\n", W, H); fwrite(img.data(), 1, img.size(), o); fclose(o);
        printf("%s\n", out.c_str());
    }
}
