// Trails (D-H30, D-H31): lists the signs of every wonder, mine, catacomb and smugglers' cave around a place, how far they
// reach and how long they take to lay out.
// Usage: trailcheck x z radius_m [shots.json [part of the label]]   -> scene with camera spots for cavepreview / --scene, looking along the way
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
static double now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
int main(int argc, char** argv) {
    if (argc < 4) return 1;
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, 6, 0.1f);
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), loadAsset("caves.json"), loadAsset("underwater.json"), mats, st, 0.1f, 6);
    std::vector<WorldGenerator::TrailInfo> all;
    const double start = now();
    gen.trailsNear(dvec3(atof(argv[1]) * 10, 0, atof(argv[2]) * 10), atof(argv[3]) * 10, all);
    printf("%zu goals, all laid out in %.1f s\n", all.size(), now() - start);
    if (argc > 5) std::erase_if(all, [&](const auto& t) { return t.label.find(argv[5]) == std::string::npos; });
    nlohmann::json shots = nlohmann::json::array();
    std::map<std::array<i64, 3>, WorldGenerator::Result> chunks;
    auto open = [&](dvec3 q) {
        const i64vec3 v(glm::floor(q)), c(v.x >> 5, v.y >> 5, v.z >> 5);
        auto it = chunks.find({c.x, c.y, c.z});
        if (it == chunks.end()) it = chunks.emplace(std::array<i64, 3>{c.x, c.y, c.z}, gen.generate(0, c)).first;
        const auto& r = it->second;
        return (r.chunk ? r.chunk->get(int(v.x & 31), int(v.y & 31), int(v.z & 31)) : r.uniform) == AIR;
    };
    int w = 0;
    for (const auto& i : all) {
        const auto& signs = i.signs;
        double far = 0, top = 1e9;
        std::map<std::string, int> kinds;
        for (const auto& s : signs) far = std::max(far, glm::length(s.position - i.goal)), top = std::min(top, double(gen.climateAt(s.position.x, s.position.z).height) - s.position.y), ++kinds[s.kind];
        printf("%s at %.0f %.0f %.0f: %d doors, %zu signs, %d arrows, up to %.0f m away, at least %.0f m below ground\n", i.label.c_str(), i.goal.x / 10, i.goal.y / 10, i.goal.z / 10, i.doors, signs.size(),
               kinds["trail_arrow"], far / 10, top / 10);
        for (size_t k = 1; k < signs.size(); k += std::max<size_t>(signs.size() / 14, 1)) {
            const auto& s = signs[k];
            // A spot in the open, somewhat behind the sign, from which one sees it.
            dvec3 eye(0.0);
            bool found = false;
            for (int c = 0; c < 24 && !found; ++c) {
                const double turn = (c % 6 + 1) / 2 * (c % 2 ? 0.45 : -0.45), back = 34.0 - 7.0 * (c / 6);
                const dvec2 d(s.normal.x * std::cos(turn) - s.normal.z * std::sin(turn), s.normal.x * std::sin(turn) + s.normal.z * std::cos(turn));
                eye = s.position - dvec3(d.x, 0.0, d.y) * back + dvec3(0, 17, 0);
                found = true;
                for (double t = 0.0; t < 0.8 && found; t += 0.04) found = open(glm::mix(eye, s.position + dvec3(0, 5, 0), t));
                for (int q = 0; q < 4 && found; ++q) found = open(eye + dvec3(q == 0 ? 3 : q == 1 ? -3 : 0, 0, q == 2 ? 3 : q == 3 ? -3 : 0));
            }
            if (!found) continue;
            const dvec3 look = s.position + dvec3(s.normal) * 12.0 + dvec3(0, 4, 0) - eye;
            const double yaw = std::atan2(look.x, -look.z) * 57.29578, pitch = std::atan2(look.y, std::hypot(look.x, look.z)) * 57.29578;
            shots.push_back({{"name", "w" + std::to_string(w) + "_" + s.kind + "_" + std::to_string(k)}, {"pos", {eye.x / 10, (eye.y - 16.5) / 10, eye.z / 10}}, {"look", {yaw, pitch}}});
        }
        ++w;
    }
    if (argc > 4) std::ofstream(argv[4]) << nlohmann::json{{"size", {640, 360}}, {"defaults", {{"hour", 12}, {"debugView", 0}}}, {"shots", shots}}.dump(1);
}
