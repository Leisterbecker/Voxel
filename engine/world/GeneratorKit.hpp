#pragma once
// Shared drawing helpers of the structure generators (Generators.cpp, RuinModels.cpp). Code draws in design units of
// 0.1 m; see ModelBuilder. Defined in Generators.cpp.
#include "core/Hash.hpp"
#include "world/Materials.hpp"
#include "world/VoxelModel.hpp"

#include <cmath>
#include <nlohmann/json.hpp>
#include <numbers>
#include <string>
#include <vector>

namespace vox::generators::kit {

constexpr float PI = std::numbers::pi_v<float>;

struct Ctx {
    Rng& rng;
    const MaterialRegistry& mats;
    const nlohmann::json& params;

    MaterialId mat(const char* key, const char* fallback) const {
        return mats.id(params.value(key, std::string(fallback)));
    }
    float scale; // actual voxels per design unit (0.1 m / voxelSize)

    float num(const char* key, float fallback) const { return params.value(key, fallback); }
    // Length parameters: JSON in meters, fallback and result in design units (0.1 m).
    float lenNum(const char* key, float fallback) const {
        return params.contains(key) ? params[key].get<float>() * 10.0f : fallback;
    }
    float lenRange(const char* key, float lo, float hi) const {
        if (params.contains(key)) return rng.range(params[key][0].get<float>(), params[key][1].get<float>()) * 10.0f;
        return rng.range(lo, hi);
    }
    float rangeParam(const char* key, float lo, float hi) const {
        if (params.contains(key)) return rng.range(params[key][0].get<float>(), params[key][1].get<float>());
        return rng.range(lo, hi);
    }
};

using GenFn = VoxelModel (*)(Ctx&);

// ---- plants
struct Puff {
    vec3 center;
    float radius;
};

// Three leaf tones; lobes high in the crown lean to the light tone, low ones to the dark tone.
struct LeafTones {
    MaterialId dark, main, light;
    MaterialId pick(Rng& rng, float height01) const {
        const float r = rng.range(0.0f, 1.0f) + (height01 - 0.5f) * 0.6f;
        return r < 0.28f ? dark : (r < 0.78f ? main : light);
    }
    MaterialId darker(MaterialId m) const { return m == light ? main : dark; }
};

struct FoliageStyle {
    vec2 puffR{4.0f, 6.5f}; // puff radius range (design units)
    int puffsPerLobe = 14;
    float squash = 0.8f;    // vertical / horizontal puff radius
    float flatBottom = -0.45f; // underside cut (normalized puff y)
    float hole = 0.35f;     // ragged edge: chance of dropping surface voxels
    float branchR = 1.4f;   // twig radius towards each lobe
};

struct TrunkStyle {
    float gnarl = 0.3f;
    float flare = 0.5f;   // extra radius at the base (times r0), in lobes
    MaterialId barkDark = AIR;
};

vec3 dirFromAngles(float azimuth, float elevation);
std::vector<vec3> trunkPath(Rng& rng, float height, float bend, int segments);
vec3 pathPoint(const std::vector<vec3>& pts, float t);
void drawTrunk(ModelBuilder& b, const std::vector<vec3>& pts, float r0, float r1, MaterialId m);
void gnarledTrunk(ModelBuilder& b, const std::vector<vec3>& pts, float r0, float r1, MaterialId bark, u64 seed, const TrunkStyle& ts);
void roots(ModelBuilder& b, Rng& rng, float trunkR, MaterialId m);
void surfaceRoots(ModelBuilder& b, Rng& rng, float r0, MaterialId bark, int count);
std::vector<Puff> scatterPuffs(Rng& rng, vec3 center, vec3 radii, vec2 puffRadius, float shellBias, float bottomCut, float spacing, int maxPuffs);
std::vector<vec3> limb(Rng& rng, vec3 start, vec3 end, float kink);
void drawLimb(ModelBuilder& b, const std::vector<vec3>& pts, float r0, float r1, MaterialId m);
void drawLobes(ModelBuilder& b, Rng& rng, const std::vector<Puff>& lobes, const std::vector<std::vector<vec3>>& skeleton, vec3 crownCenter,
               vec3 crownRadii, MaterialId bark, const LeafTones& tones, const FoliageStyle& st);
LeafTones leafTones(Ctx& c, const char* main, const char* dark, const char* light);
FoliageStyle foliageStyle(Ctx& c, FoliageStyle st);
int extentFor(float radius);
vec3 randomInBall(Rng& rng);
void drawLobe(ModelBuilder& b, Rng& rng, const Puff& lobe, vec3 outward, float up01, const LeafTones& tones,
              const FoliageStyle& st);
void flowerSpike(ModelBuilder& b, Rng& rng, ivec3 base, int h, MaterialId stem, MaterialId bloom, MaterialId bloomAlt);
void mossTops(ModelBuilder& b, ivec3 lo, ivec3 hi, MaterialId on, MaterialId moss, float amount, u64 seed);

// ---- masonry and wood
struct WallStyle {
    MaterialId stones[3];
    MaterialId moss, vine;
    float mossAmount = 0.6f, vineChance = 0.15f;
};

WallStyle wallStyle(Ctx& c);
void stoneWall(ModelBuilder& b, Rng& rng, ivec3 start, bool alongX, int len, int maxH, int thick, const WallStyle& ws);
void rubble(ModelBuilder& b, Rng& rng, vec3 center, float spread, int count, const WallStyle& ws);
void roundLog(ModelBuilder& b, vec3 a, vec3 e, float r, MaterialId bark, MaterialId cut);
void woodStack(ModelBuilder& b, Rng& rng, vec3 o, bool alongX, float len, float height, MaterialId bark, MaterialId cut,
               MaterialId post);
void cartWheel(ModelBuilder& b, vec3 c, vec3 u, vec3 v, float r, MaterialId wood, MaterialId iron);

inline int fdiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

// Coursed masonry or bare rock in the placeholder stones that "localRock" replaces by the rock of the region.
struct Masonry {
    MaterialId main, dark, light;
    u64 seed;
    // Coursed blocks: rows of 3, staggered stones of 4-7, a few dark and light ones.
    MaterialId at(int along, int y, int depth = 0) const {
        const int row = fdiv(y, 3);
        const int off = static_cast<int>(hash3(row, 0, 7, seed) % 6);
        const u64 h = hash3(row, fdiv(along + off, 5 + static_cast<int>(row & 1)), fdiv(depth, 5), seed);
        // Single odd stones, more dark ones in weathered zones.
        const float weather = 0.5f + 0.5f * valueNoise3(vec3(along * 0.04f, y * 0.05f, 0.5f), seed);
        const float f = hashToFloat(h);
        return f < 0.03f + 0.22f * weather * weather ? dark : f > 0.9f ? light : main;
    }
};
Masonry masonry(Ctx& c);
void debris(ModelBuilder& b, Rng& rng, vec3 at, float spread, int count, const Masonry& ms);
void selfSownTree(ModelBuilder& b, Rng& rng, vec3 at, float h, MaterialId bark, const LeafTones& tones);
void shrub(ModelBuilder& b, Rng& rng, vec3 at, float r, const LeafTones& tones);
LeafTones wildLeaves(Ctx& c);
void slab(ModelBuilder& b, vec3 c, vec3 half, float yaw, float pitch, float roll, const Masonry& ms, u64 seed); // rough stone block

// Natural monuments and places out of tales (MonumentModels.cpp, D-G37): nullptr if the name is not one of them.
GenFn monumentGenerator(const std::string& name);
// Portal shrines and the find spots of their stones (ShrineModels.cpp, D-G39): nullptr likewise.
GenFn shrineGenerator(const std::string& name);
// Monastery, bays of aqueducts and bridges (LargeRuinModels.cpp, D-G40): nullptr likewise.
GenFn largeRuinGenerator(const std::string& name);
// Palms, savanna and Mediterranean plants (WarmPlants.cpp, D-G42): nullptr likewise.
GenFn warmPlantGenerator(const std::string& name);
// Feathered leaf of palms and tree ferns: rib of length `len` from `base`, rising at `elev`, drooping by `droop`.
void frond(ModelBuilder& b, Rng& rng, vec3 base, float az, float elev, float len, float droop, float leaflet, MaterialId rib, MaterialId leaf, MaterialId leafAlt);
// Plants of the wet tropics (JunglePlants.cpp, D-G43): nullptr likewise.
GenFn junglePlantGenerator(const std::string& name);
// Herbs, brambles, burrows of the small spots (WildPlants.cpp, D-G44): nullptr likewise.
GenFn wildPlantGenerator(const std::string& name);
// Swamp cypress, pampas grass, lotus (SubtropicPlants.cpp, D-G46): nullptr likewise.
GenFn subtropicPlantGenerator(const std::string& name);
// Mangroves, papyrus, giant water lilies (RiverPlants.cpp, D-G47): nullptr likewise.
GenFn riverPlantGenerator(const std::string& name);
// Cacti, saxaul, yareta, hornitos (DryPlants.cpp, D-G49): nullptr likewise.
GenFn dryPlantGenerator(const std::string& name);
// Crooked trees, dead conifers (HillPlants.cpp, D-G50): nullptr likewise.
GenFn hillPlantGenerator(const std::string& name);
// Quiver and dragon trees, whale bones, pitcher plants (RarePlants.cpp, D-G53): nullptr likewise.
GenFn rarePlantGenerator(const std::string& name);
// Forts on the border wall (FortModels.cpp, D-G55): nullptr likewise.
GenFn fortGenerator(const std::string& name);
// Ruins and traces of the past (RuinModels.cpp, D-G35): nullptr if the name is not one of them.
GenFn ruinGenerator(const std::string& name);
// Traces in caves (CaveModels.cpp, D-H13): nullptr likewise.
GenFn caveGenerator(const std::string& name);
GenFn trailGenerator(const std::string& name);

} // namespace vox::generators::kit
