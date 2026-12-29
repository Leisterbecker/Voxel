// Rhythm of the passages (D-H38): narrow places, rooms and lookouts around a place; can one walk through every narrow place and
// up to every window (in the finished voxels), and does the window look into the open? Writes camera spots.
// Usage: rhythmcheck out.json [x z = 0 0 m] [half size m = 200] [shots per kind = 6] [most to check per kind = 60] [bare = 1: no growth]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <tuple>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
struct Job {
    int kind; // 0 narrow, 1 room, 2 lookout
    const CaveForm* f;
    CaveBeat beat;
};
int main(int argc, char** argv) {
    if (argc < 2) return 1;
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, half = (argc > 4 ? atof(argv[4]) : 200) * 10;
    const int per = argc > 5 ? atoi(argv[5]) : 6, most = argc > 6 ? atoi(argv[6]) : 60;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    nlohmann::json caves = loadAsset("caves.json");
    if (argc > 7 && atoi(argv[7]) != 0) // bare: the shape of the space without rooms and growth
        for (auto& u : caves["underground"]) u["features"] = nlohmann::json::array(), u.erase("rooms"), u["rock"].erase("patches");
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), caves, loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double top = gen.surfaceAt(X, Z).height;
    std::vector<const CaveForm*> all;
    gen.formsNear(dvec3(X - half, top - 2600, Z - half), dvec3(X + half, top, Z + half), all);
    std::vector<Job> jobs;
    int count[3] = {0, 0, 0}, passages = 0, paced = 0;
    for (const CaveForm* f : all) {
        if (f->type == CaveForm::Type::Gallery) ++passages, paced += f->beatCount > 0;
        for (int i = 0; i < f->beatCount; ++i)
            if (const int k = f->beats[size_t(i)].size > 0 ? 1 : 0; count[k]++ < most) jobs.push_back({k, f, f->beats[size_t(i)]});
        if (f->type == CaveForm::Type::Lookout && count[2]++ < most) jobs.push_back({2, f, {}});
    }
    printf("%d passages, %d with rhythm: %d narrow places, %d rooms, %d lookouts\n", passages, paced, count[0], count[1], count[2]);
    std::atomic<size_t> next{0};
    std::mutex m;
    std::map<std::string, nlohmann::json> shots;
    int bad[3] = {0, 0, 0}, taken[3] = {0, 0, 0};
    auto work = [&] {
        for (size_t i; (i = next++) < jobs.size();) {
            const Job& j = jobs[i];
            const CaveForm& f = *j.f;
            std::map<std::tuple<i64, i64, i64>, WorldGenerator::Result> cache;
            auto solid = [&](dvec3 p) {
                const i64vec3 q(glm::floor(p));
                const std::tuple key{q.x >> 5, q.y >> 5, q.z >> 5};
                auto it = cache.find(key);
                if (it == cache.end()) it = cache.emplace(key, gen.generate(0, {q.x >> 5, q.y >> 5, q.z >> 5})).first;
                const MaterialId v = it->second.chunk ? it->second.chunk->get(int(q.x & 31), int(q.y & 31), int(q.z & 31)) : it->second.uniform;
                return v != AIR && !mats.isLiquid(v) && mats.isSolid(v);
            };
            const dvec3 to = f.to - f.origin;
            const double l = std::hypot(to.x, to.z);
            auto floorAt = [&](double at) { return j.kind == 2 ? f.origin + dvec3(to.x, 0, to.z) * (at / l) : galleryFloor(f, float(at / l)); };
            const double from = j.kind == 2 ? 2 : std::max<double>(j.beat.at - j.beat.half - 20, 4), end = j.kind == 2 ? l - 12 : std::min<double>(j.beat.at + j.beat.half + 20, l - 4);
            // Stands of a body 0.6 m wide and 1.8 m high on a grid along and across the way; from one to the next: steps up to 0.7 m,
            // falls up to 1 m. All stands within the first 2 m count as reached.
            constexpr int W = 37, Y0 = -13, YN = 36;
            const int A = std::max(static_cast<int>((end - from) / 2.0) + 1, 1);
            std::vector<u8> stand(size_t(A * W * YN), 0); // 1 = one can stand here, 2 = reached
            for (int a = 0; a < A; ++a) {
                const double at = from + 2 * a;
                const dvec3 c = floorAt(at), d = floorAt(std::min(at + 2, l)) - floorAt(std::max(at - 2, 0.0));
                const dvec2 n = glm::normalize(dvec2(-d.z, d.x));
                for (int s = 0; s < W; ++s) {
                    const dvec3 p = c + dvec3(n.x, 0, n.y) * double(s - W / 2) * 1.5;
                    int open[9] = {0, 0, 0, 0, 0, 0, 0, 0, 0}; // open voxels above, per point of the body, from the top down
                    std::array<bool, 9> under{};
                    for (int y = YN + 17; y >= -1; --y) {
                        int least = 99;
                        bool foot = false;
                        for (int k = 0; k < 9; ++k) {
                            under[size_t(k)] = solid(dvec3(p.x + (k % 3 - 1) * 2.9, std::floor(c.y) + Y0 + y, p.z + (k / 3 - 1) * 2.9));
                            foot = foot || under[size_t(k)], least = std::min(least, open[k]);
                        }
                        if (y + 1 < YN && foot && least >= 18) stand[size_t((a * W + s) * YN + y + 1)] = 1;
                        for (int k = 0; k < 9; ++k) open[k] = under[size_t(k)] ? 0 : open[k] + 1;
                    }
                }
            }
            std::vector<int> heap;
            for (int i = 0; i < std::min(A, 11) * W * YN; ++i)
                if (stand[size_t(i)]) stand[size_t(i)] = 2, heap.push_back(i);
            int far = -1;
            auto levelAt = [&](int a) { return std::floor(floorAt(from + 2 * a).y); };
            while (!heap.empty()) {
                const int i = heap.back(), a = i / YN / W, s = i / YN % W, y = i % YN;
                heap.pop_back();
                far = std::max(far, a);
                for (const ivec2 o : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1), ivec2(1, 1), ivec2(1, -1)}) {
                    const int a1 = a + o.x, s1 = s + o.y;
                    if (a1 < 0 || a1 >= A || s1 < 0 || s1 >= W) continue;
                    const int shift = static_cast<int>(levelAt(a) - levelAt(a1));
                    for (int dy = -10; dy <= 7; ++dy) {
                        const int y1 = y + shift + dy;
                        if (y1 < 0 || y1 >= YN) continue;
                        const int n = (a1 * W + s1) * YN + y1;
                        if (stand[size_t(n)] == 1) stand[size_t(n)] = 2, heap.push_back(n);
                    }
                }
            }
            const double stuck = far >= A - 1 ? -1 : from + 2 * far;
            if (stuck >= 0 && getenv("RHYTHM_DUMP")) { // the passage where it ends: # rock, o reached stands, . stands out of reach
                std::lock_guard lock(m);
                for (int a = far; a <= std::min(far + 3, A - 1); a += 3) {
                    const double at = from + 2 * a;
                    const dvec3 c = floorAt(at), d = floorAt(std::min(at + 2, l)) - floorAt(std::max(at - 2, 0.0));
                    const dvec2 n = glm::normalize(dvec2(-d.z, d.x));
                    printf("at %.0f, %s of %.1f %.1f %.1f\n", at, j.kind ? "room/lookout" : "narrow", c.x * .1, c.y * .1, c.z * .1);
                    for (int y = YN + 8; y >= 0; --y) {
                        for (int s = 0; s < W; ++s) {
                            const u8 v = y < YN ? stand[size_t((a * W + s) * YN + y)] : 0;
                            putchar(solid(dvec3(c.x + n.x * (s - W / 2) * 1.5, std::floor(c.y) + Y0 + y, c.z + n.y * (s - W / 2) * 1.5)) ? '#' : v == 2 ? 'o' : v ? '.' : ' ');
                        }
                        printf("%s\n", y == -Y0 ? "  < floor" : "");
                    }
                }
            }
            double view = 0;
            if (j.kind == 2)
                for (view = 0; view < 600 && !solid(f.to + dvec3(to.x, 0, to.z) / l * (view + 4) + dvec3(0, 16, 0)); view += 3) {}
            const bool fail = stuck >= 0 || (j.kind == 2 && view < 60);
            std::lock_guard lock(m);
            const dvec3 mid = floorAt(j.kind == 2 ? l : j.beat.at);
            static const char* names[] = {"narrow", "room", "lookout"};
            const std::string biome = gen.undergroundBiomes()[size_t(gen.undergroundBiomeAt(mid))].name;
            static const char* kinds[] = {"none", "water", "fracture", "collapse", "fire"};
            if (fail) ++bad[j.kind], printf("  BAD %s (%s, %s) at %.1f %.1f %.1f: stuck at %.0f of %.0f..%.0f, view %.0f m\n", names[j.kind], kinds[int(f.genesis)], biome.c_str(), mid.x * .1, mid.y * .1, mid.z * .1, stuck, from, end, view * .1);
            if (taken[j.kind]++ < per * 3 && !fail) {
                auto shot = [&](const std::string& n, double at, double ahead, double pitch) {
                    const dvec3 p = floorAt(std::clamp(at, 0.0, l)), q = floorAt(std::clamp(ahead, 0.0, l)), d = q - p;
                    if (solid(p + dvec3(0, 16, 0)) || solid(p + dvec3(0, 10, 0))) return;
                    shots[n] = {{"name", n}, {"kind", kinds[int(f.genesis)]}, {"biome", biome}, {"pos", {p.x * .1, p.y * .1 + .1, p.z * .1}}, {"look", {std::atan2(d.x, -d.z) * 57.29578, pitch}}};
                };
                char n[64]; snprintf(n, sizeof n, "%s%02d", names[j.kind], taken[j.kind]);
                const double sign = j.beat.at < l / 2 ? 1 : -1; // towards the middle of the passage
                if (j.kind == 0) shot(n, j.beat.at + sign * (j.beat.half + 32), j.beat.at - sign * 10, -4), shot(std::string(n) + "_in", j.beat.at + sign * 6, j.beat.at - sign * 40, 0);
                if (j.kind == 1) shot(n, j.beat.at - 1.3 * j.beat.half, j.beat.at + j.beat.half, 6);
                if (j.kind == 2) shot(n, l - 14, l, -14), shot(std::string(n) + "_way", 4, l, 0);
            }
        }
    };
    std::vector<std::thread> threads;
    for (int i = 0; i < (getenv("THREADS") ? atoi(getenv("THREADS")) : 4); ++i) threads.emplace_back(work);
    for (auto& t : threads) t.join();
    printf("bad: %d narrow, %d rooms, %d lookouts\n", bad[0], bad[1], bad[2]);
    nlohmann::json out = nlohmann::json::array();
    for (auto& [n, s] : shots) out.push_back(s);
    std::ofstream(argv[1]) << nlohmann::json{{"shots", out}}.dump(1);
}
