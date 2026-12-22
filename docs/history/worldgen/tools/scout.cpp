// scout x z siteRadius poiRadius: camera places for the test scenes around a point, after a move of the start (D-G29).
// Lists every POI kind, waterfalls, springs, mesas (poiRadius) and the best sites per theme (siteRadius, 20-m samples).
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <format>
#include <functional>
#include <map>
#include <mutex>
#include <thread>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
struct Cand { double score, x, z; std::string text; };
static std::mutex mtx;
static std::map<std::string, std::vector<Cand>> best;
static void add(const std::string& k, double score, double x, double z, std::string t) {
    std::lock_guard l(mtx);
    best[k].push_back({score, x, z, std::move(t)});
}
int main(int argc, char** argv) {
    const float vs = 0.1f; const int levels = 6;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, vs, levels);
    const double cx = atof(argv[1]), cz = atof(argv[2]), rs = atof(argv[3]), rp = atof(argv[4]);
    const int top = argc > 5 ? atoi(argv[5]) : 4;
    const auto H = [&](double x, double z) { return gen.surfaceAt(x / vs, z / vs); };
    // Tiles of 1 km in parallel; each does its POIs and its site samples.
    std::vector<std::pair<double, double>> tiles;
    for (double z = -rp; z < rp; z += 1000) for (double x = -rp; x < rp; x += 1000) tiles.push_back({cx + x, cz + z});
    std::sort(tiles.begin(), tiles.end(), [&](auto& a, auto& b) { return std::hypot(a.first - cx, a.second - cz) < std::hypot(b.first - cx, b.second - cz); });
    std::atomic<size_t> next{0};
    const auto inside = [](double x, double z, std::pair<double, double> t) { return x >= t.first && z >= t.second && x < t.first + 1000 && z < t.second + 1000; };
    const auto work = [&] {
        for (size_t i; (i = next++) < tiles.size();) {
            const auto t = tiles[i];
            const dvec3 mid((t.first + 500) / vs, 0, (t.second + 500) / vs);
            const auto near = [&](double x, double z) { return -std::hypot(x - cx, z - cz); };
            for (auto& p : gen.pointsOfInterest(mid, 710 / vs)) {
                const double x = p.position.x * vs, z = p.position.z * vs;
                if (p.kind == "cave" || !inside(x, z, t)) continue;
                const auto s = H(x, z); const auto si = gen.siteAt(x / vs, z / vs);
                add("poi." + p.kind, near(x, z), x, z, std::format("y={:.1f} {} age={:.2f} slope={:.2f} wd={:.0f}", p.position.y * vs, gen.biomeName(s.biome), si.age, si.slope, std::min(si.waterDist, 999.0f)));
            }
            for (auto& w : gen.waterfallsNear(mid, 710 / vs)) {
                const double x = w.lip.x * vs, z = w.lip.z * vs;
                if (inside(x, z, t) && !w.underground)
                    add("waterfall", w.drop * vs * 100 + near(x, z) * 0.1, x, z, std::format("y={:.1f} drop={:.1f} width={:.1f} dir={:.2f},{:.2f} {}", w.lip.y * vs, w.drop * vs, w.width * vs, w.dir.x, w.dir.y, gen.biomeName(H(x, z).biome)));
            }
            for (auto& w : gen.springsNear(mid, 710 / vs)) {
                const double x = w.center.x * vs, z = w.center.z * vs;
                if (inside(x, z, t)) add("spring", w.radius * vs * 300 + near(x, z), x, z, std::format("y={:.1f} r={:.1f} {}", w.center.y * vs, w.radius * vs, gen.biomeName(H(x + 12, z).biome)));
            }
            for (auto& m : gen.mesasNear(t.first / vs, t.second / vs, (t.first + 1000) / vs, (t.second + 1000) / vs))
                add("mesa", near(m.x * vs, m.z * vs), m.x * vs, m.z * vs, std::format("y={:.1f}", m.y * vs));
            if (std::max(std::abs(t.first + 500 - cx), std::abs(t.second + 500 - cz)) > rs) continue;
            for (auto& line : gen.gameTrailsNear(mid, 500 / vs))
                if (line.size() > 14) {
                    const auto a = line[line.size() - 12], b = line.back();
                    const double x = a.x * vs, z = a.y * vs;
                    if (inside(x, z, t)) {
                        const auto s = H(x, z);
                        add("trail." + gen.biomeName(s.biome), near(x, z), x, z, std::format("y={:.1f} yaw={:.0f} len={}", s.height * vs, glm::degrees(std::atan2(b.x - a.x, -(b.y - a.y))), line.size()));
                    }
                }
            for (double z = t.second; z < t.second + 1000; z += 20)
                for (double x = t.first; x < t.first + 1000; x += 20) {
                    const auto s = H(x, z);
                    const auto si = gen.siteAt(x / vs, z / vs);
                    const std::string b = gen.biomeName(s.biome);
                    const double h = s.height * vs, w = s.water * vs, d = near(x, z) / 3000; // -1 at 3 km
                    const auto txt = [&](double yaw = 0) { return std::format("y={:.1f} w={:.1f} {} yaw={:.0f} age={:.2f} moist={:.2f} sand={:.2f} peat={:.2f} north={:.2f} slope={:.2f} wd={:.0f} scree={:.2f}", h, w, b, yaw, si.age, si.moisture, si.sand, si.peat, si.north, si.slope, std::min(si.waterDist, 999.0f), si.scree); };
                    const auto uphill = [&] { return glm::degrees(std::atan2(H(x + 20, z).height - H(x - 20, z).height, -(H(x, z + 20).height - H(x, z - 20).height))); };
                    const auto onPath = [&](double px, double pz) { return gen.probe(dvec3(px / vs, h / vs, pz / vs)).ground == "old path"; };
                    if (w > h && w - h < 3 && b == "floodplain" && gen.climateAt(x / vs, z / vs).waterKind == 2) add("oxbow", d, x, z, txt());
                    if (w > h) {
                        if (w - h > 0.2 && w - h < 1.2 && gen.climateAt(x / vs, z / vs).waterKind == 2) add("lakeshore", d + si.moisture, x, z, txt());
                        continue;
                    }
                    const bool wood = b == "forest" || b == "beech_hall" || b == "birch_forest" || b == "taiga" || b.find("wood") != std::string::npos;
                    if (wood && si.slope < 0.15) {
                        add("young", 2 - 3 * si.age + d, x, z, txt()), add("old", 3 * si.age + d, x, z, txt());
                        add("moist", 3 * si.moisture + si.age + d, x, z, txt()), add("sandy", 3 * si.sand + d, x, z, txt());
                    }
                    if (wood && si.waterDist < 8 && si.slope < 0.3) add("brook", 2 * si.moisture + d, x, z, txt());
                    if (wood) add("north", 3 * std::min(si.north, 1.0f) * std::min(si.slope, 0.5f) * 2 + d, x, z, txt());
                    if (si.scree > 0.3) add("scree", 3 * si.scree + d, x, z, txt(uphill()));
                    if (si.slope > 0.15 && onPath(x, z)) { // yaw along the lane
                        int bestN = 0, bestK = 0;
                        for (int k = 0; k < 24; ++k) {
                            int n = 0;
                            for (int i = 1; i <= 12; ++i) n += onPath(x + std::sin(k * 0.2618) * i * 2, z - std::cos(k * 0.2618) * i * 2);
                            if (n > bestN) bestN = n, bestK = k;
                        }
                        add("oldpath", 4 * std::min(si.slope, 0.3f) + bestN * 0.2 + d, x, z, txt(bestK * 15) + std::format(" run={}", bestN));
                    }
                    if (b == "meadow" && si.slope < 0.15)
                        for (int k = 0; k < 4; ++k) {
                            const double dx[4] = {1, 0, -1, 0}, dz[4] = {0, 1, 0, -1};
                            const std::string n1 = gen.biomeName(H(x + dx[k] * 25, z + dz[k] * 25).biome), n2 = gen.biomeName(H(x + dx[k] * 60, z + dz[k] * 60).biome);
                            if (n1 == n2 && (n1 == "forest" || n1 == "birch_forest" || n1 == "beech_hall")) add("edge", d, x, z, txt(k == 0 ? 90 : k == 1 ? 180 : k == 2 ? -90 : 0) + " -> " + n1);
                        }
                    if (s.river > 0.5f) { // gorge: both sides high within 25 m
                        double a = 1e9;
                        for (int k = 0; k < 4; ++k) {
                            const double ang = k * 0.785, ox = std::cos(ang) * 14, oz = std::sin(ang) * 14;
                            const double m = std::min(H(x + ox, z + oz).height, H(x - ox, z - oz).height) * vs - h;
                            if (k == 0) a = m; else a = std::max(a, m);
                        }
                        if (a > 8) add("gorge", a + d * 3, x, z, txt() + std::format(" depth={:.0f}", a));
                    }
                }
        }
    };
    std::vector<std::thread> th;
    for (int i = 0; i < 4; ++i) th.emplace_back(work);
    for (auto& t : th) t.join();
    for (auto& [k, v] : best) {
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.score > b.score; });
        printf("== %s (%zu)\n", k.c_str(), v.size());
        std::vector<Cand> out;
        for (auto& c : v) {
            bool ok = true;
            for (auto& o : out) ok &= std::hypot(o.x - c.x, o.z - c.z) > (k.starts_with("poi.") ? 1 : 150);
            if (!ok) continue;
            out.push_back(c);
            printf("  %8.1f %8.1f  %s\n", c.x, c.z, c.text.c_str());
            if ((int)out.size() >= top) break;
        }
    }
}
