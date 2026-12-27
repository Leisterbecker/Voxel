// How well are the caves connected? Fills a block of the underground with 0.5 m cells that a person fits through (air for
// 1.5 m) and prints the size of the connected parts: any way (climbing and falling), and on foot (steps up to 1 m).
// Usage: cavenet [x z = 0 0] [size m = 128, a multiple of 8] [top, bottom depth m = 15 215] [without = "forms" | "net"]
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    const double X = argc > 2 ? atof(argv[1]) : 0, Z = argc > 2 ? atof(argv[2]) : 0;
    const int N = (argc > 3 ? atoi(argv[3]) : 128) * 2, top = argc > 5 ? atoi(argv[4]) : 15, bottom = argc > 5 ? atoi(argv[5]) : 215;
    const std::string without = argc > 6 ? argv[6] : "";
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    nlohmann::json caves = loadAsset("caves.json");
    if (without == "forms") caves.erase("forms");
    if (without == "net" && caves.contains("forms")) caves["forms"].erase("net");
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), caves, loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const double ground = gen.climateAt(X * 10, Z * 10).height;
    const int H = (bottom - top) * 2; // half metres in height
    std::vector<u8> open(size_t(N) * N * H);
    std::atomic<int> next{0};
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; ++t) pool.emplace_back([&] {
        std::vector<double> x(16 * H), y(16 * H), z(16 * H); std::vector<float> h(16 * H); std::vector<BiomeId> b(16 * H); std::vector<CaveSample> s(16 * H);
        for (int j; (j = next++) < N * N / 16;) {
            for (int c = 0; c < 16; ++c) {
                const double px = X * 10 + ((j * 16 + c) % N - N / 2 + 0.5) * 5, pz = Z * 10 + ((j * 16 + c) / N - N / 2 + 0.5) * 5;
                const auto cl = gen.climateAt(px, pz);
                for (int i = 0; i < H; ++i) x[c * H + i] = px, z[c * H + i] = pz, y[c * H + i] = ground - bottom * 10 + 5 * i, h[c * H + i] = cl.height, b[c * H + i] = BiomeId(cl.surfaceBiome);
            }
            gen.sampleCaves(16 * H, x.data(), y.data(), z.data(), h.data(), b.data(), s.data());
            for (int c = 0; c < 16; ++c) for (int i = 0; i + 2 < H; ++i) {
                bool ok = true;
                for (int u = 0; u < 3 && ok; ++u) ok = s[c * H + i + u].state == CaveSample::AIR;
                open[(size_t(j) * 16 + c) * H + i] = ok;
            }
        }
    });
    for (auto& t : pool) t.join();
    const std::string who = without.empty() ? "all" : "without " + without;
    std::vector<int> part(open.size(), -1); // connected part of every standing cell
    auto parts = [&](std::vector<u8> cells, bool walk) {
        std::vector<size_t> sizes, stack;
        size_t total = 0;
        for (size_t s = 0; s < cells.size(); ++s) {
            if (cells[s] != 1) continue;
            size_t n = 0;
            cells[s] = 2, stack.push_back(s);
            while (!stack.empty()) {
                const size_t c = stack.back(); stack.pop_back(); ++n;
                if (walk) part[c] = int(sizes.size());
                const int i = int(c % H), col = int(c / H), cx = col % N, cz = col / N;
                auto go = [&](int x, int z, int y) { if (x < 0 || z < 0 || y < 0 || x >= N || z >= N || y >= H) return; u8& o = cells[(size_t(z) * N + x) * H + y]; if (o == 1) o = 2, stack.push_back((size_t(z) * N + x) * H + y); };
                if (!walk) go(cx, cz, i + 1), go(cx, cz, i - 1);
                for (int d = walk ? -2 : -1; d <= (walk ? 2 : 1); ++d) go(cx + 1, cz, i + d), go(cx - 1, cz, i + d), go(cx, cz + 1, i + d), go(cx, cz - 1, i + d);
            }
            total += n;
            sizes.push_back(n);
        }
        std::sort(sizes.rbegin(), sizes.rend());
        while (!sizes.empty() && sizes.back() < (walk ? 20u : 60u)) sizes.pop_back();
        auto share = [&](size_t i) { return i < sizes.size() ? 100.0 * double(sizes[i]) / double(total) : 0.0; };
        double ten = 0;
        for (size_t i = 0; i < 10; ++i) ten += share(i);
        printf("%-14s %s: %5.1f %% of the block, %3zu parts; largest %.1f %%, next %.1f %%, %.1f %%; ten largest %.1f %%\n", who.c_str(), walk ? "on foot  " : "any way  ", 100.0 * total / cells.size(), sizes.size(), share(0), share(1), share(2), ten);
    };
    parts(open, false);
    std::vector<u8> floor(open.size()); // standing room: air above rock
    for (size_t s = 0; s < open.size(); ++s) floor[s] = open[s] && s % H > 0 && !open[s - 1];
    parts(floor, true);
    // Passages: can one walk from one end to the other?
    std::vector<const CaveForm*> forms;
    const dvec3 lo(X * 10 - N * 2.5, ground - bottom * 10, Z * 10 - N * 2.5), hi(X * 10 + N * 2.5, ground - top * 10, Z * 10 + N * 2.5);
    gen.formsNear(lo, hi, forms);
    int all[3] = {}, good[3] = {}, lost[3] = {}, shown = 0;
    auto partAt = [&](dvec3 p) { // standing cells within 1.5 m
        std::vector<int> ids;
        const i64vec3 c(glm::floor((p - lo) / 5.0));
        for (int z = -2; z <= 2; ++z) for (int x = -2; x <= 2; ++x) for (int y = -3; y <= 2; ++y) {
            const i64vec3 q = c + i64vec3(x, y, z);
            if (q.x < 0 || q.y < 0 || q.z < 0 || q.x >= N || q.z >= N || q.y >= H) continue;
            if (const int id = part[(size_t(q.z) * N + q.x) * H + q.y]; id >= 0 && std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
        }
        return ids;
    };
    for (const CaveForm* f : forms) {
        const bool window = f->type == CaveForm::Type::Shaft && f->to.y != 0.0; // through the lava belt (D-H9)
        if (f->type != CaveForm::Type::Gallery && f->type != CaveForm::Type::Spiral && !window) continue;
        if (window) printf("  cold window at %.1f,%.1f,%.1f, floor %.0f m deep, ledge ends %.0f m deep\n", f->origin.x * 0.1, f->origin.y * 0.1, f->origin.z * 0.1, (ground - f->port.y) * 0.1, (ground - f->to.y) * 0.1);
        if (glm::any(glm::lessThan(f->lo, lo)) || glm::any(glm::greaterThan(f->hi, hi))) continue;
        const int k = window ? 2 : f->type == CaveForm::Type::Spiral;
        ++all[k];
        const auto a = partAt(window ? f->port : f->origin), b = partAt(f->to);
        bool ok = false;
        for (int i : a) ok = ok || std::find(b.begin(), b.end(), i) != b.end();
        if (window && !ok) { // where the ledge breaks: how far one gets from both ends within the shaft
            int up = 0, down = H; const i64vec3 c(glm::floor((f->origin - lo) / 5.0)); const int R = int(f->w / 5) + 2;
            for (int z = -R; z <= R; ++z) for (int x = -R; x <= R; ++x) {
                if (x * x + z * z > R * R || c.x + x < 0 || c.z + z < 0 || c.x + x >= N || c.z + z >= N) continue;
                for (int y = 0; y < H; ++y) if (const int id = part[(size_t(c.z + z) * N + c.x + x) * H + y]; id >= 0) {
                    if (std::find(a.begin(), a.end(), id) != a.end()) up = std::max(up, y);
                    if (std::find(b.begin(), b.end(), id) != b.end()) down = std::min(down, y);
                }
            }
            printf("  from the floor up to %.1f m, from the top down to %.1f m (absolute height)\n", (lo.y + up * 5) * 0.1, (lo.y + down * 5) * 0.1);
        }
        good[k] += ok, lost[k] += a.empty() || b.empty();
        if (!ok && ++shown <= 14) printf("  blocked %s w %.1f rise %.1f length %.1f  %zu/%zu  from %.1f,%.1f,%.1f to %.1f,%.1f,%.1f\n", f->label->c_str(), f->w * 0.1, (f->to.y - f->origin.y) * 0.1, glm::length(f->to - f->origin) * 0.1, a.size(), b.size(),
                                          f->origin.x * 0.1, f->origin.y * 0.1, f->origin.z * 0.1, f->to.x * 0.1, f->to.y * 0.1, f->to.z * 0.1);
    }
    printf("galleries walkable %d of %d (no floor at an end: %d), ramps %d of %d (%d), cold windows %d of %d (%d)\n", good[0], all[0], lost[0], good[1], all[1], lost[1], good[2], all[2], lost[2]);
}
