// Bit-exactness check for underwater refactors: chunks on levels 0..3 around lakes, rivers and coasts (from above the
// water surface down to 40 m below the ground) plus surfaceAt on a grid; one FNV-1a hash per place and a total.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/uwhash.cpp /tmp/tools/uwhash
// Run from the repo root (assets/).
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <future>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static u64 fnv(u64 h, u64 v) { for (int i = 0; i < 8; ++i) { h ^= (v >> (8 * i)) & 255; h *= 1099511628211ull; } return h; }
int main() {
    nlohmann::json settings = loadAsset("settings.json");
    const float vs = settings.value("voxelSize", 0.1f);
    const int levels = settings["world"].value("levels", 6);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    // Places (m): Erlenbach, Seenplatte, lake at the sea grotto, Riesensee, Trogsee, a sea inlet and its coast.
    const std::vector<dvec2> places = {{292, 1380}, {-525, -5850}, {-761, -5060}, {-35000, 57060},
                                       {265300, 250750}, {227686, 227686}, {226272, 226272}};
    u64 total = 1469598103934665603ull;
    for (dvec2 p : places) {
        // Snap to the nearest column with at least 1.5 m of water (spiral, 8 m steps, up to 800 m).
        bool found = false;
        for (double d = 0; d <= 800 && !found; d += 8)
            for (int k = 0, m = std::max(1, int(d * 6.283 / 8)); k < m && !found; ++k) {
                const double a = k * 6.283 / m, qx = p.x + std::cos(a) * d, qz = p.y + std::sin(a) * d;
                const auto q = gen.surfaceAt(qx / vs, qz / vs);
                if (q.water - q.height > 1.5f / vs) { p = {qx, qz}; found = true; }
            }
        const auto s = gen.surfaceAt(p.x / vs, p.y / vs);
        u64 h = 1469598103934665603ull;
        for (int lvl = 0; lvl < 4; ++lvl) {
            const int n = lvl == 0 ? 6 : 4;
            const i64 cs = 32 << lvl;
            const i64 cx = i64(std::floor(p.x / vs / cs)), cz = i64(std::floor(p.y / vs / cs));
            const float top = std::max(s.height, s.water) + 2.0f / vs, bot = s.height - 40.0f / vs;
            const i64 cyTop = i64(std::floor(top / cs)), cyBot = i64(std::floor(bot / cs));
            std::vector<std::future<u64>> fs;
            for (int z = 0; z < n; ++z)
                fs.push_back(std::async(std::launch::async, [&, z, lvl, n, cx, cz, cyTop, cyBot] {
                    u64 hz = 1469598103934665603ull;
                    for (int x = 0; x < n; ++x)
                        for (i64 y = cyBot; y <= cyTop; ++y) {
                            auto r = gen.generate(lvl, i64vec3(cx - n / 2 + x, y, cz - n / 2 + z));
                            if (!r.chunk) { hz = fnv(hz, 0xA0000 + r.uniform); continue; }
                            for (int vz = 0; vz < 32; ++vz) for (int vy = 0; vy < 32; ++vy) for (int vx = 0; vx < 32; ++vx)
                                hz = fnv(hz, r.chunk->get(vx, vy, vz));
                        }
                    return hz;
                }));
            for (auto& f : fs) h = fnv(h, f.get());
        }
        u64 hs = 1469598103934665603ull; // surface queries on a 64 x 64 grid, 4 m apart
        for (int j = 0; j < 64; ++j)
            for (int i = 0; i < 64; ++i) {
                const auto q = gen.surfaceAt((p.x + (i - 32) * 4.0) / vs, (p.y + (j - 32) * 4.0) / vs);
                u32 a, b; std::memcpy(&a, &q.height, 4); std::memcpy(&b, &q.water, 4);
                hs = fnv(fnv(fnv(hs, a), b), q.biome);
            }
        printf("%9.1f %9.1f  ground %7.2f water %7.2f  chunks %016llx  surface %016llx\n", p.x, p.y, s.height * vs, s.water * vs,
               (unsigned long long)h, (unsigned long long)hs);
        total = fnv(fnv(total, h), hs);
    }
    printf("total %016llx\n", (unsigned long long)total);
}
