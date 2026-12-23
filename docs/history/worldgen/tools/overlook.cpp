// overlook kind x z radiusKm [n] : camera poses for coasts from the base terrain (seconds): fjord (over the water, along the
// arm between high walls), cliff (off the shore, along the face), isles (above a beach, towards most small islands)
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include <nlohmann/json.hpp>
#include <array>
#include <atomic>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <vector>
#define private public // baseHeight, landforms
#include "world/WorldGenerator.hpp"
#undef private
#include <cstdio>
#include <thread>
#include <atomic>
#include <algorithm>
#include <cmath>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; { auto j = loadAsset("structures.json"); st.load(j, mats, 6, 0.1f); }
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    const std::string kind = argv[1];
    const double cx = atof(argv[2]), cz = atof(argv[3]), R = atof(argv[4]) * 1000;
    const int want = argc > 5 ? atoi(argv[5]) : 2, n = 420;
    const double s = 2 * R / n;
    std::vector<float> h(size_t(n) * n);
    std::atomic<int> row{0};
    std::vector<std::thread> t;
    for (int k = 0; k < 4; ++k) t.emplace_back([&] { for (int j; (j = row++) < n;) for (int i = 0; i < n; ++i) {
        const double x = (cx - R + i * s) * 10, z = (cz - R + j * s) * 10; const auto r = gen.sampleRaw(x, z, false); float mm;
        h[i + size_t(j) * n] = (gen.landforms(x, z, gen.baseHeight(r, mm), r) - gen.seaLevel_) * 0.1f; } });
    for (auto& x : t) x.join();
    const auto at = [&](double i, double j) { const int a = std::clamp(int(std::lround(i)), 0, n - 1), b = std::clamp(int(std::lround(j)), 0, n - 1); return h[a + size_t(b) * n]; };
    struct Pose { float score; double i, j; float up, yaw, pitch; };
    std::vector<Pose> all;
    for (int j = 10; j < n - 10; j += 2) for (int i = 10; i < n - 10; i += 2) {
        const float here = at(i, j);
        if (kind == "isles" ? (here < 1 || here > 30) : here > (kind == "fjord" ? -40 : -3)) continue;
        for (int a = 0; a < 24; ++a) {
            const double y = a * 15 * 0.0174533, dx = std::sin(y), dz = -std::cos(y);
            float score = 0; const float up = kind == "fjord" ? 110 : kind == "cliff" ? 35 : std::max(here, 0.0f) + 45;
            double open = 0; for (double d = s; d < 4000; d += s) { if (at(i + dx * d / s, j + dz * d / s) > up - 15) break; open = d; }
            if (kind == "fjord") { if (open < 2500) continue;
                for (double d = 300; d < 2600; d += 150) for (int side : {-1, 1}) { float top = 0; for (double q = 150; q < 900; q += 100) top = std::max(top, at(i + (dx * d - dz * q * side) / s, j + (dz * d + dx * q * side) / s)); score += std::min(top, 900.0f) / 900; } }
            else if (kind == "cliff") { if (open < 900) continue;
                for (double d = 100; d < 900; d += 60) { float before = 0, best = 0; for (double q = 20; q < 260; q += s) { const float e = at(i + (dx * d + dz * q) / s, j + (dz * d - dx * q) / s); best = std::max(best, e - before); before = std::max(e, 0.0f); } score += best; } }
            else { if (open < 700) continue; int land = 0, change = 0; for (double d = 150; d < 2500; d += s) for (int w = -6; w <= 6; ++w) { const double q = y + w * 0.075; const bool l = at(i + std::sin(q) * d / s, j - std::cos(q) * d / s) > 0, p = at(i + std::sin(q) * (d - s) / s, j - std::cos(q) * (d - s) / s) > 0; land += l; change += l != p; } score = change - 0.02f * land; }
            all.push_back({score, double(i), double(j), up, a * 15.0f, kind == "cliff" ? 2.0f : kind == "fjord" ? 1.0f : -9.0f});
        }
    }
    std::sort(all.begin(), all.end(), [](const Pose& a, const Pose& b) { return a.score > b.score; });
    std::vector<Pose> kept;
    printf("{");
    for (const Pose& p : all) {
        if (int(kept.size()) >= want) break;
        if (std::any_of(kept.begin(), kept.end(), [&](const Pose& q) { return std::hypot(p.i - q.i, p.j - q.j) * s < R * 0.35; })) continue;
        kept.push_back(p);
        printf("%s\"%s_%zu\": {\"pos\": [%.0f, %.0f, %.0f], \"look\": [%.0f, %.0f]}", kept.size() > 1 ? ",\n " : "", kind.c_str(), kept.size(), cx - R + p.i * s, p.up + gen.seaLevel_ * 0.1f, cz - R + p.j * s, p.yaw > 180 ? p.yaw - 360 : p.yaw, p.pitch);
    }
    printf("}\n");
}
