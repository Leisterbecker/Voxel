// Cave chunk benchmark: level-0/1 chunks 5..40 m below the surface around the start and two cave entrances, best of 5.
// "deep" as an argument: 230..390 m below the surface in the lava belt, gypsum caves and a cold window (D-H22) instead.
// Build like chunkhash.cpp (-DOLD_CTOR for builds before D-H1).
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <future>
#include <vector>
using namespace vox;
static nlohmann::json loadAsset(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    nlohmann::json settings = loadAsset("settings.json");
    const float vs = settings.value("voxelSize", 0.1f);
    const int levels = settings["world"].value("levels", 6);
    MaterialRegistry mats; mats.loadFromJson(loadAsset("materials.json"));
    StructureLibrary st; st.load(loadAsset("structures.json"), mats, levels, vs);
#ifdef OLD_CTOR
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), mats, st, vs, levels);
#else
    nlohmann::json caves = loadAsset("caves.json");
    const std::string without = argc > 1 ? argv[1] : ""; // "forms", "growth", "wonders", "states", "trails" or several: what they cost; "bridge" = beside two wonders, "goals" = a mine and catacombs, "land" = the ground over a smugglers' cave (D-H31)
    if (without.find("forms") != std::string::npos) caves.erase("forms");
    if (without.find("trails") != std::string::npos) caves.erase("trails");
    if (without.find("shrines") != std::string::npos) caves.erase("shrines");
    if (without.find("chambers") != std::string::npos) caves.erase("chambers");
    if (without.find("forge") != std::string::npos) caves["wonders"].erase("forge");
    if (without.find("wonders") != std::string::npos) caves.erase("wonders");
    if (without.find("states") != std::string::npos) { // every small place as it was left (D-H29)
        for (auto& [name, s] : caves["places"]["states"].items()) if (s.is_object() && s.contains("weight")) s["weight"] = name == "left" ? 1.0 : 0.0;
        for (auto& k : caves["places"]["kinds"]) k.erase("states");
    }
    if (without.find("growth") != std::string::npos)
        for (auto& u : caves["underground"]) u["features"] = nlohmann::json::array(), u.erase("rooms");
    WorldGenerator gen(loadAsset("worldgen.json"), loadAsset("biomes.json"), caves, loadAsset("underwater.json"), mats, st, vs, levels);
#endif
    const bool deep = argc > 1 && std::string(argv[1]).find("deep") != std::string::npos;
    std::vector<dvec2> places = {{0, 0}, {-667.2, -1485.9}, {215.3, -1383.2}};
    if (deep) places = {{0, 0}, {900, 500}, {44000, 418000}, {-436200, -252280}};
    if (argc > 1 && std::string(argv[1]).find("bridge") != std::string::npos) places = {{709, -1055}, {2270, -500}}; // trails (D-H30)
    if (argc > 1 && std::string(argv[1]).find("goals") != std::string::npos) places = {{3000, 760}, {672, 1035}};
    const bool land = argc > 1 && std::string(argv[1]).find("land") != std::string::npos;
    if (land) places = {{29024, -13041}, {29034, -13071}};
    const bool hall = argc > 1 && std::string(argv[1]).find("hall") != std::string::npos; // the portal shrine near the start (D-H32); "hall,shrines" = the same place without it
    if (hall) places = {{2624, 2225}};
    const bool smith = argc > 1 && std::string(argv[1]).find("smith") != std::string::npos; // a dwarven forge (D-H33); "smith,forge" = the same place without it
    if (smith) places = {{-2494, -1015}};
    const bool garden = argc > 1 && std::string(argv[1]).find("garden") != std::string::npos; // a mushroom garden (D-H34); "garden,chambers" = the same place without it
    if (garden) places = {{69, -167}};
    for (auto p : places) gen.surfaceAt(p.x / vs, p.y / vs);
    double best = 1e30;
    for (int run = 0; run < 5; ++run) {
        auto t0 = std::chrono::steady_clock::now();
        std::vector<std::future<void>> fs;
        for (auto p : places) {
            const auto s = gen.surfaceAt(p.x / vs, p.y / vs);
            for (int lvl = 0; lvl < 2; ++lvl) {
                const i64 cs = 32 << lvl, n = (lvl == 0 ? 8 : 4) / (deep ? 2 : 1);
                const i64 cx = i64(p.x / vs) / cs, cz = i64(p.y / vs) / cs;
                const i64 y0 = i64((s.height - (deep ? 3900 : hall ? 900 : smith ? 4750 : garden ? 10530 : land ? 40 : 400)) / cs), y1 = i64((s.height - (deep ? 2300 : hall ? 550 : smith ? 4250 : garden ? 10430 : land ? -40 : 50)) / cs);
                for (int z = 0; z < n; ++z) fs.push_back(std::async(std::launch::async, [&, z, lvl, n, cx, cz, y0, y1, run] {
                    for (int x = 0; x < n; ++x) for (i64 y = y0; y <= y1; ++y)
                        gen.generate(lvl, i64vec3(cx - n / 2 + x + (hall || smith || garden ? 0 : run * 16), y, cz - n / 2 + z));
                }));
            }
        }
        for (auto& f : fs) f.get();
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    printf("cave bench best %.0f ms\n", best);
}
