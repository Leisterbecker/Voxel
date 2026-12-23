// Mines (D-H15): lists them, walks through them from the entrance with the player's body, writes camera spots.
// Usage: minecheck out.json [x z = 0 0 m] [radius m = 3000] [walk at most n mines = 6] [spots of at most n mines = 3] [only these, e.g. 2,4]
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static u64 key(i64vec3 c) { return hash3(c.x, c.y, c.z, 1); }
int main(int argc, char** argv) {
    const double X = argc > 3 ? atof(argv[2]) * 10 : 0, Z = argc > 3 ? atof(argv[3]) * 10 : 0, radius = (argc > 4 ? atof(argv[4]) : 3000) * 10;
    const size_t walk = argc > 5 ? atoi(argv[5]) : 6, shown = argc > 6 ? atoi(argv[6]) : 3;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    auto now = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
    std::unordered_set<MaterialId> timber;
    for (const char* n : {"timber_dark", "planks_old", "iron_rust", "iron_rust_dark", "iron_dark"}) timber.insert(mats.id(n));
    double t0 = now();
    // Blocks of 2 km, one per thread: neighbouring questions share their hydrology tiles.
    std::atomic<size_t> adits{0}, block{0};
    std::vector<MineInfo> mines;
    std::mutex found;
    std::vector<dvec2> blocks;
    for (double z = Z - radius + 10000; z < Z + radius; z += 20000) for (double x = X - radius + 10000; x < X + radius; x += 20000) blocks.push_back({x, z});
    std::vector<std::thread> search;
    for (int t = 0; t < 4; ++t) search.emplace_back([&] {
        for (size_t k; (k = block++) < blocks.size();) {
            const dvec2 c = blocks[k];
            auto inside = [&](double x, double z) { return std::abs(x - c.x) <= 10000 && std::abs(z - c.y) <= 10000; };
            for (const auto& p : gen.pointsOfInterest({c.x, 0, c.y}, 14200)) adits += p.kind == "mine_adit" && inside(p.position.x, p.position.z);
            std::vector<MineInfo> some;
            gen.minesNear(dvec3(c.x, 0, c.y), 14200, some);
            std::lock_guard l(found);
            for (auto& m : some) if (inside(m.portal.x, m.portal.z)) mines.push_back(std::move(m));
        }
    });
    for (auto& t : search) t.join();
    std::sort(mines.begin(), mines.end(), [&](auto& a, auto& b) { return glm::length(dvec2(a.portal.x - X, a.portal.z - Z)) < glm::length(dvec2(b.portal.x - X, b.portal.z - Z)); });
    printf("%zu adits, %zu mines, found in %.1f s\n", adits.load(), mines.size(), now() - t0);
    nlohmann::json shots = nlohmann::json::array();
    std::map<int, int> perState;
    const std::string only = argc > 7 ? std::string(",") + argv[7] + "," : ""; // e.g. 2,4,5
    using P = Mine::Part;
    for (size_t i = 0; i < mines.size(); ++i) {
        const Mine& m = *mines[i].mine;
        float metres = 0; int stopes = 0, stairs = 0;
        for (const P& p : m.parts) metres += p.type == P::Type::Drift || p.type == P::Type::Stairs ? p.len * 0.1f : 0, stopes += p.type == P::Type::Stope, stairs += p.type == P::Type::Stairs;
        printf("%2zu  %-26s %-10s at %.0f,%.1f,%.0f  %d levels, %.0f m of drifts, %d stopes, %d into caves, %zu parts, water %.1f\n", i, mines[i].label.c_str(), mines[i].ore.c_str(), m.origin.x * 0.1, m.origin.y * 0.1, m.origin.z * 0.1, stairs + 1, metres, stopes, m.breakthroughs, m.parts.size(), std::max(m.water, -9999.f) * 0.1);
        if (only.empty() ? i >= walk : only.find("," + std::to_string(i) + ",") == std::string::npos) continue;
        // Chunks around the workings, made by all threads first.
        std::vector<i64vec3> list;
        std::unordered_set<u64> seen;
        for (const P& p : m.parts) {
            const i64vec3 a = floorDiv(i64vec3(glm::floor(m.origin + dvec3(p.lo) - 4.0)), i64(32)), b = floorDiv(i64vec3(glm::floor(m.origin + dvec3(p.hi) + 4.0)), i64(32));
            for (i64 z = a.z; z <= b.z; ++z) for (i64 y = a.y; y <= b.y; ++y) for (i64 x = a.x; x <= b.x; ++x) {
                const vec3 c = vec3(dvec3(x * 32 + 16, y * 32 + 16, z * 32 + 16) - m.origin);
                if (gen.mineAir(m, m.origin + dvec3(c)) < -30 && glm::length(vec2(c.x, c.z)) > 130) continue;
                if (seen.insert(key({x, y, z})).second) list.push_back({x, y, z});
            }
        }
        std::unordered_map<u64, WorldGenerator::Result> chunks;
        std::mutex mu; std::atomic<size_t> next{0};
        t0 = now();
        std::vector<std::thread> pool;
        for (int t = 0; t < 4; ++t) pool.emplace_back([&] { for (size_t k; (k = next++) < list.size();) { auto r = gen.generate(0, list[k]); std::lock_guard l(mu); chunks.emplace(key(list[k]), std::move(r)); } });
        for (auto& t : pool) t.join();
        const double made = now() - t0;
        auto at = [&](i64 x, i64 y, i64 z) -> MaterialId {
            const i64vec3 c(x >> 5, y >> 5, z >> 5);
            auto it = chunks.find(key(c));
            if (it == chunks.end()) it = chunks.emplace(key(c), gen.generate(0, c)).first;
            return it->second.chunk ? it->second.chunk->get(int(x & 31), int(y & 31), int(z & 31)) : it->second.uniform;
        };
        auto solid = [&](i64 x, i64 y, i64 z) { const MaterialId v = at(x, y, z); return v != AIR && !mats.isPlant(v) && !mats.isLiquid(v); };
        // Nothing may be cut at chunk borders: rock/air and material changes across the border and across the middle of the chunks
        // agree within noise. Level floors fall on one plane, so y is only a hint.
        size_t edge[3][2] = {}, colour[3][2] = {};
        for (const i64vec3& c : list) for (int axis = 0; axis < 3; ++axis) for (int side = 0; side < 2; ++side) for (int a = 0; a < 32; ++a) for (int b = 0; b < 32; ++b) {
            i64vec3 q;
            q[axis] = c[axis] * 32 + (side ? 15 : 31), q[(axis + 1) % 3] = c[(axis + 1) % 3] * 32 + a, q[(axis + 2) % 3] = c[(axis + 2) % 3] * 32 + b;
            i64vec3 r = q; r[axis] += 1;
            if (gen.mineAir(m, dvec3(q) + 0.5) < -14) continue;
            const MaterialId v = at(q.x, q.y, q.z), w = at(r.x, r.y, r.z);
            if ((v == AIR) != (w == AIR)) ++edge[axis][side]; else if (v != w) ++colour[axis][side];
        }
        // Water must not stand beside air.
        int leaks = 0;
        for (const i64vec3& c : list) {
            const auto& r = chunks.at(key(c));
            if (!r.chunk) continue;
            for (int z = 0; z < 32; ++z) for (int y = 0; y < 32; ++y) for (int x = 0; x < 32; ++x) {
                if (!mats.isWater(r.chunk->get(x, y, z))) continue;
                const i64 X0 = c.x * 32 + x, Y0 = c.y * 32 + y, Z0 = c.z * 32 + z;
                if (gen.mineAir(m, dvec3(X0, Y0, Z0) + 0.5) < -12) continue;
                leaks += at(X0 + 1, Y0, Z0) == AIR || at(X0 - 1, Y0, Z0) == AIR || at(X0, Y0, Z0 + 1) == AIR || at(X0, Y0, Z0 - 1) == AIR || at(X0, Y0 - 1, Z0) == AIR;
            }
        }
        // Body of 6 x 18 x 6 voxels on a raster of 2 (13 high when crouched), steps up 6, down 10. Returns the height of the feet or a low number.
        auto stand = [&](i64 x, i64 z, i64 y, int tall = 13) -> i64 {
            i64 f = -1000000;
            for (i64 h = y + 6; h >= y - 10 && f == -1000000; --h)
                for (int a = -3; a < 3 && f == -1000000; ++a) for (int b = -3; b < 3; ++b) if (solid(x + a, h - 1, z + b)) { f = h; break; }
            if (f == -1000000) return f;
            for (i64 h = f; h < std::max(f, y) + tall; ++h) for (int a = -3; a < 3; ++a) for (int b = -3; b < 3; ++b) if (solid(x + a, h, z + b)) return -1000000;
            return f;
        };
        // Everything a walker reaches from a place (feet), at most `most` places.
        struct Walk { std::unordered_map<u64, std::vector<i64>> cells; std::vector<i64vec3> list; bool full = false; };
        auto explore = [&](i64vec3 from, size_t most) {
            Walk w;
            std::deque<i64vec3> open{from};
            w.cells[key({from.x, 0, from.z})].push_back(from.y);
            while (!open.empty()) {
                const i64vec3 p = open.front(); open.pop_front();
                w.list.push_back(p);
                if (w.list.size() >= most) { w.full = true; break; }
                for (const ivec2 d : {ivec2(2, 0), ivec2(-2, 0), ivec2(0, 2), ivec2(0, -2)}) {
                    const i64 x = p.x + d.x, z = p.z + d.y, y = stand(x, z, p.y);
                    if (y == -1000000 || (gen.mineAir(m, dvec3(x, y + 4, z)) < -6 && glm::length(dvec2(x - m.origin.x, z - m.origin.z)) > 110)) continue;
                    auto& v = w.cells[key({x, 0, z})];
                    bool known = false; for (i64 h : v) known = known || std::abs(h - y) < 5;
                    if (!known) v.push_back(y), open.push_back({x, y, z});
                }
            }
            return w;
        };
        const P& adit = m.parts.front();
        const vec2 in = adit.u;
        const i64vec3 s0(glm::floor(m.origin + dvec3(in.x * 50.0, 1.0, in.y * 50.0)));
        const i64 sx = s0.x & ~1ll, sz = s0.z & ~1ll, sy = stand(sx, sz, s0.y);
        if (sy == -1000000) { printf("      ENTRANCE BLOCKED\n"); continue; }
        const Walk walked = explore({sx, sy, sz}, 3000000);
        const auto& reached = walked.cells;
        if (walked.full) printf("      walk cut short, mine only partly checked\n");
        bool explained = false;
        // Where does the way to this part end? Closest places of both sides, and a section along the line between them.
        auto explain = [&](const P& p) {
            i64 x = 0, y = -1000000, z = 0;
            for (float t = 0.5f; t > 0.0f && y == -1000000; t -= 0.03f) for (int c = -4; c <= 4 && y == -1000000; c += 2) {
                const vec3 q = p.a + vec3(p.u.x, 0, p.u.y) * (p.len * t) + vec3(-p.u.y, 0, p.u.x) * float(c);
                x = i64(std::floor(m.origin.x + q.x)) & ~1ll, z = i64(std::floor(m.origin.z + q.z)) & ~1ll;
                y = stand(x, z, i64(std::floor(m.origin.y + glm::mix(p.a.y, p.b.y, p.type == P::Type::Room ? 0.f : t))) + 1);
            }
            if (y == -1000000) {
                printf("      no place to stand in it: %.0f %.0f %.0f to %.0f %.0f %.0f, half %.0f, height %.0f; along the axis:\n", p.a.x, p.a.y, p.a.z, p.b.x, p.b.y, p.b.z, p.half, p.height);
                for (int h = 30; h >= -10; h -= 2) {
                    printf("      ");
                    for (float t = -20; t < std::min(p.len, 200.f); t += 2) {
                        const dvec3 q = m.origin + dvec3(p.a + (p.b - p.a) * (t / p.len)) + dvec3(0, h, 0);
                        const MaterialId v = at(i64(std::floor(q.x)), i64(std::floor(q.y)), i64(std::floor(q.z)));
                        putchar(v == AIR ? '.' : mats.isLiquid(v) ? '~' : mats.isPlant(v) ? ',' : timber.count(v) ? 'H' : '#');
                    }
                    printf(" %+d\n", h);
                }
                return;
            }
            const Walk other = explore({x, y, z}, 60000);
            double best = 1e18; i64vec3 A(0), B(0);
            for (size_t k = 0; k < other.list.size(); k += 3) for (const P& near : {p}) {
                (void)near;
                const i64vec3 c = other.list[k];
                for (i64 dx = -60; dx <= 60; dx += 4) for (i64 dz = -60; dz <= 60; dz += 4)
                    if (auto it = reached.find(key({c.x + dx, 0, c.z + dz})); it != reached.end()) for (i64 h : it->second) {
                        const double d = double(dx * dx + dz * dz) + 2.0 * double((h - c.y) * (h - c.y));
                        if (d < best) best = d, A = {c.x + dx, h, c.z + dz}, B = c;
                    }
            }
            if (best > 1e17) { printf("      nothing reached within 6 m of the cut-off side\n"); return; }
            const dvec3 la = dvec3(A) - m.origin, lb = dvec3(B) - m.origin;
            printf("      cut off between %.0f %.0f %.0f and %.0f %.0f %.0f (relative); nearest parts:", la.x, la.y, la.z, lb.x, lb.y, lb.z);
            for (size_t k = 0; k < m.parts.size(); ++k) {
                const P& o = m.parts[k];
                if (glm::all(glm::greaterThan(la, dvec3(o.lo) - 3.0)) && glm::all(glm::lessThan(la, dvec3(o.hi) + 3.0))) printf(" A#%zu", k);
                if (glm::all(glm::greaterThan(lb, dvec3(o.lo) - 3.0)) && glm::all(glm::lessThan(lb, dvec3(o.hi) + 3.0))) printf(" B#%zu", k);
            }
            printf("\n");
            // Plan: a walked side, b cut-off side, digits = height of the lowest obstacle above the feet (0-9 dm, # floor to waist and up).
            for (int dz = -40; dz <= 40; dz += 2) {
                printf("      ");
                for (int dx = -60; dx <= 60; dx += 2) {
                    const i64 X0 = A.x + dx, Z0 = A.z + dz;
                    char c = 0;
                    auto near = [&](const Walk& w) { auto it = w.cells.find(key({X0, 0, Z0})); if (it != w.cells.end()) for (i64 h : it->second) if (std::abs(h - A.y) < 12) return true; return false; };
                    if (near(walked)) c = 'a'; else if (near(other)) c = 'b';
                    else { int low = 99, open = 0; for (int h = 0; h < 18; ++h) if (solid(X0, A.y + h, Z0)) low = std::min(low, h); else ++open; c = low == 99 ? '.' : open < 4 ? '#' : low < 10 ? char('0' + low) : '+'; if (!solid(X0, A.y - 1, Z0) && low == 99) c = solid(X0, A.y - 6, Z0) ? '_' : 'O'; }
                    putchar(c);
                }
                printf("\n");
            }
        };
        int total = 0, got = 0, crouch = 0; std::string missing;
        for (size_t k = 0; k < m.parts.size(); ++k) {
            const P& p = m.parts[k];
            if (p.type != P::Type::Drift && p.type != P::Type::Stairs && p.type != P::Type::Room) continue;
            int n = 0, ok = 0, low = 0;
            for (float t = p.type == P::Type::Room ? -p.len + 6 : 6; t < p.len - 5; t += 8) {
                ++n;
                bool hit = false, tall = false;
                for (int a = -4; a <= 4 && !tall; ++a) for (int b = -4; b <= 4 && !tall; ++b) {
                    const vec3 q = p.a + vec3(p.u.x, 0, p.u.y) * t + (p.type == P::Type::Room ? vec3(-p.u.y, 0, p.u.x) * (0.75f * p.half) : vec3(0));
                    const i64 x = (i64(std::floor(m.origin.x + q.x)) & ~1ll) + 2 * a, z = (i64(std::floor(m.origin.z + q.z)) & ~1ll) + 2 * b;
                    if (auto it = reached.find(key({x, 0, z})); it != reached.end()) for (i64 h : it->second)
                        if (std::abs(double(h) - m.origin.y - glm::mix(p.a.y, p.b.y, p.type == P::Type::Room ? 0.f : t / p.len)) < 18) hit = true, tall = tall || stand(x, z, h, 18) != -1000000;
                }
                ok += hit, low += hit && !tall;
            }
            total += n, got += ok;
            if (p.use != P::Use::Adit && p.use != P::Use::Rough) crouch += low;
            if (n > 3 && p.type != P::Type::Room && ok < n * 0.7 && !explained) explained = true, explain(p);
            if (n && ok < n * 0.7) missing += " #" + std::to_string(k) + (p.type == P::Type::Room ? "room" : p.type == P::Type::Stairs ? "stairs" : p.use == P::Use::Rough ? "rough" : "drift") + "(" + std::to_string(ok) + "/" + std::to_string(n) + (p.a.y < m.water ? " wet" : "") + ")";
        }
        printf("      %zu chunks in %.1f s; on foot %d of %d spots, %d of them only crouched; leaks %d%s%s\n", list.size(), made, got, total, crouch, leaks, missing.empty() ? "" : "; not reached:", missing.c_str());
        printf("      border/middle: rock-air x %.2f y %.2f z %.2f, colours x %.2f y %.2f z %.2f\n", double(edge[0][0]) / edge[0][1], double(edge[1][0]) / edge[1][1], double(edge[2][0]) / edge[2][1], double(colour[0][0]) / colour[0][1], double(colour[1][0]) / colour[1][1], double(colour[2][0]) / colour[2][1]);
        // Air around the first workings that belongs to the slope, not to a cave: a hole into the open. The model's gallery is left out.
        int holes = 0;
        for (size_t k = 0; k < m.parts.size() && k < 5; ++k) {
            const P& p = m.parts[k];
            const vec2 in = m.parts.front().u;
            for (i64 z = i64(p.lo.z); z <= i64(p.hi.z); ++z) for (i64 x = i64(p.lo.x); x <= i64(p.hi.x); ++x) {
                if (std::abs(double(x) * in.y - double(z) * in.x) < 13 && double(x) * in.x + double(z) * in.y < 100) continue;
                const dvec3 c = m.origin + dvec3(x, 0, z);
                const double top = gen.surfaceAt(c.x, c.z).height;
                for (i64 y = i64(p.lo.y); y <= i64(p.hi.y); ++y) {
                    const dvec3 q = c + dvec3(0, y + 0.5, 0);
                    if (q.y < top) continue;
                    const float d = gen.mineAir(m, q);
                    if (d < -1.5f && d > -3.0f) holes += !solid(i64(std::floor(q.x)), i64(std::floor(q.y)), i64(std::floor(q.z)));
                }
            }
        }
        printf("      holes into the open near the entrance: %d\n", holes);
        // From here on the walker counts as underground (3 m below the ground, the lantern goes on).
        for (size_t k = 0; k < m.parts.size() && k < 5; ++k) {
            printf(k ? " | #%zu" : "      depth along the way in (m): #%zu", k);
            const P& p = m.parts[k];
            if (p.type == P::Type::Room) continue;
            for (float t = 0; t <= p.len; t += 10) { const dvec3 q = m.origin + dvec3(p.a + (p.b - p.a) * (t / p.len)); printf(" %.0f", (gen.surfaceAt(q.x, q.z).height - q.y) * 0.1); }
        }
        printf("\n");
        if (perState[int(m.state)]++ * 3 >= int(shown)) continue;
        std::map<std::string, int> names;
        for (const auto& s : m.spots) {
            const int n = ++names[s.label];
            if (n > 1) continue;
            dvec3 e = m.origin + dvec3(s.at);
            i64 y = -1000000;
            const dvec3 e0 = e;
            for (int k = 0; k < 49 && y == -1000000; ++k) { // the place itself first, then beside it
                static const int shift[7] = {0, 3, -3, 6, -6, 9, -9};
                e = e0 + dvec3(shift[k % 7], 0, shift[k / 7]);
                y = stand(i64(std::floor(e.x)), i64(std::floor(e.z)), i64(std::floor(e.y)) + 1, 18);
            }
            if (y == -1000000) { printf("      no room at %s\n", s.label.c_str()); continue; }
            shots.push_back({{"name", std::to_string(i) + "_" + s.label.substr(0, s.label.find(' '))}, {"pos", {e.x * 0.1, y * 0.1 + 0.05, e.z * 0.1}}, {"look", {std::round(std::atan2(s.look.x, -s.look.y) * 57.29578), s.label == "Abbau" ? 25 : s.label == "Treppengang" ? -25 : -6}}});
        }
    }
    std::ofstream(argv[1]) << nlohmann::json{{"shots", shots}}.dump(1);
}
