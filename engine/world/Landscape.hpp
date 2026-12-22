#pragma once
// Landscape regions with character (docs/ideas/landschaftscharakter.md step 1, D-G23).
//
// Between the planet map (climate, relief at kilometre scale) and the biomes the world is split into irregular regions
// of a few to ~40 km, like real landscapes (Swabian Alb, Lueneburg Heath, a lake district). Every region draws one
// character ("type") from the climate at its seed: beech hills, oak farmland, pine sands, heath ... The type changes
// what grows and lies there (biomes.json "landscapes"); geology, water style, catena and stands build on the same
// regions in later steps.
//
// Partition: multiplicatively weighted Voronoi cells on a jittered grid in planet meters (wraps with the torus),
// domain-warped borders. Sizes vary through the seed weights and through neighbouring seeds that copy a character
// (cohesion): many middle-sized regions, a few very large ones, some small enclaves. Borders are broad transitions
// whose width differs per region (250 m .. 1.5 km). Everything is a pure function of (definition, planet, seed); the
// seed table is built once and shared between generators like the planet map.
#include "core/Types.hpp"

#include <nlohmann/json.hpp>

#include <memory>
#include <string>
#include <vector>

namespace vox {

class PlanetMap;

struct LandscapeType {
    std::string name, label;
    vec3 mapColor{0.5f}; // sRGB
    float weight = 1.0f; // rarity: common 1, occasional ~0.35, rare ~0.1, very rare ~0.03
    // Soft climate windows at the seed (lo, hi, soft edge): annual mean (deg C at the land height), precipitation
    // (mm/a), planet elevation (m).
    vec3 temperature{-100, 100, 1.5f}, precipitation{0, 1e6f, 100}, elevation{-1e5f, 1e5f, 100};
    // Rock provinces (D-G32) ask the tectonics too: annual mean at sea level (deg C) and distance to a plate boundary
    // (km); `boost` multiplies the weight within `boostKm` of a boundary (volcanoes). Open windows change nothing.
    vec3 seaTemperature{-100, 100, 1.5f}, boundaryKm{0, 1e6f, 50};
    float boost = 1.0f, boostKm = 150.0f;
    float size = 1.0f;     // seed weight factor (larger or smaller regions)
    float cohesion = 1.0f; // factor on the chance that a neighbouring seed takes over this character
    nlohmann::json effects; // the type's JSON; the world generator reads the effects it knows
};

// Landscape types at one position: up to three, weights sum to 1, strongest first.
struct LandMix {
    int n = 0;
    u8 type[3] = {0, 0, 0};
    float w[3] = {0, 0, 0};
    u32 region = 0; // index of the nearest seed (identifies the region, for maps and the inspector)
};

// The same partition serves two maps: landscape types (biomes.json "landscapes") and rock provinces (worldgen.json
// "geology", D-G32, Geology.cpp), each with its own seed ("salt").
class LandscapeMap {
public:
    LandscapeMap(const nlohmann::json& def, const PlanetMap& planet, int seed);

    // Types at planet coordinates (meters). Pure, thread-safe.
    LandMix at(double xMeters, double zMeters) const;

    int typeCount() const { return static_cast<int>(types_.size()); }
    const LandscapeType& type(int i) const { return types_[i]; }
    int fallback() const { return fallback_; }
    double cellMeters() const { return cell_; }
    int regionType(u32 region) const { return seeds_[region].type; }

private:
    struct Seed {
        float x = 0, z = 0;  // meters inside the planet
        float invS = 1;      // 1 / seed weight
        float border = 500;  // m, full width of the transition into neighbouring regions
        u8 type = 0;
    };
    std::vector<LandscapeType> types_;
    std::vector<Seed> seeds_;
    int n_ = 0;        // seeds per side
    double cell_ = 6000, size_ = 0;
    float warpA_ = 0.35f, warpB_ = 0.08f; // warp amplitudes (share of a cell) at 1.5 and 0.3 cells
    int fallback_ = 0;
    u64 seed_ = 0;
    const Seed& seedAt(i64 i, i64 j) const;
};

// Builds or reuses the map for (definition, planet, seed). Null if the definition is missing or disabled.
std::shared_ptr<const LandscapeMap> sharedLandscapes(const nlohmann::json& def, const nlohmann::json& planetDef,
                                                     const std::shared_ptr<const PlanetMap>& planet, int seed);

} // namespace vox
