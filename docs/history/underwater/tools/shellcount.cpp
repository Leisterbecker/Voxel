// shellcount x z radiusM [x z radiusM ...]: shell drift (uw_shell_drift, D-U37, D-U39) around places (m): count per sea character and
// depth band, and how many lie within 3 m of a mussel bed (uw_mussel_bed) – the share a random spread would give is printed beside it.
// Build: TOOLS=/tmp/tools docs/history/worldgen/tools/build.sh $PWD/docs/history/underwater/tools/shellcount.cpp /tmp/tools/shellcount
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc, char** argv) {
    if (argc < 4) { fprintf(stderr, "shellcount x z radiusM ...\n"); return 1; }
    const float vs = 0.1f;
    MaterialRegistry mats; mats.loadFromJson(L("materials.json"));
    StructureLibrary st; st.load(L("structures.json"), mats, 6, vs);
    WorldGenerator gen(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), mats, st, vs, 6);
    const int shell = st.index("uw_shell_drift"), bed = st.index("uw_mussel_bed");
    for (int a = 1; a + 2 < argc; a += 3) {
        const double x = atof(argv[a]) / vs, z = atof(argv[a + 1]) / vs, r = atof(argv[a + 2]) / vs;
        const auto ps = gen.placementsNear(dvec3(x, 0.0, z), r, 0);
        std::vector<dvec2> shells, beds;
        std::map<std::string, int> per;
        for (const auto& p : ps) {
            const dvec2 q(static_cast<double>(p.anchor.x), static_cast<double>(p.anchor.z));
            if (glm::length(q - dvec2(x, z)) > r) continue;
            if (p.structure == bed) beds.push_back(q);
            if (p.structure != shell) continue;
            shells.push_back(q);
            const float depth = gen.seaLevelVoxels() - static_cast<float>(p.anchor.y);
            const int c = gen.seaCharacter(q.x, q.y, 0.0f, depth);
            const float dm = depth * vs;
            const char* band = dm < 1.0f ? "0-1 m" : dm < 3.0f ? "1-3 m" : dm < 15.0f ? "3-15 m" : "15+ m";
            per[(c >= 0 ? gen.seaCharacterLabel(c) : std::string("-")) + ", " + band]++;
        }
        auto nearBed = [&](dvec2 q) {
            for (const dvec2& b : beds) if (glm::length(b - q) < 3.0 / vs) return true;
            return false;
        };
        int near = 0;
        for (const dvec2& q : shells) near += nearBed(q);
        // Random points on the same disc for comparison.
        int rnear = 0, rn = 0;
        for (int i = 0; i < 2000; ++i) {
            const double t = i * 2.39996, rr = r * std::sqrt((i + 0.5) / 2000.0);
            rnear += nearBed(dvec2(x + rr * std::cos(t), z + rr * std::sin(t))), ++rn;
        }
        printf("== (%s, %s) r %s m: %zu Schillstreu, %zu Muschelbänke; an Muschelbänken %.0f %% (Zufall %.0f %%)\n", argv[a], argv[a + 1], argv[a + 2],
               shells.size(), beds.size(), shells.empty() ? 0.0 : 100.0 * near / shells.size(), 100.0 * rnear / rn);
        for (auto& [k, v] : per) printf("  %s: %d\n", k.c_str(), v);
        std::sort(shells.begin(), shells.end(), [&](dvec2 a, dvec2 b) { return glm::length(a - dvec2(x, z)) < glm::length(b - dvec2(x, z)); });
        for (size_t i = 0; i < shells.size() && i < 3; ++i) printf("  nahe: %.1f %.1f\n", shells[i].x * vs, shells[i].y * vs);
        fflush(stdout);
    }
}
