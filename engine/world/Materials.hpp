#pragma once
// Material registry, loaded from assets/materials.json.
// Imported MagicaVoxel models may add extra "color materials" at load time.
#include "core/Types.hpp"
#include "world/Chunk.hpp"

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace vox {

enum MaterialFlags : u32 {
    MAT_SOLID = 1u << 0,   // blocks movement
    MAT_LIQUID = 1u << 1,  // rendered transparent with absorption, swimmable later
    MAT_PLANT = 1u << 2,   // visible but does not collide (grass blades, flowers)
    MAT_EMISSIVE = 1u << 3,
    MAT_FALL = 1u << 4,  // falling water: streaks run downward (rendering, D-R10)
    MAT_FOAM = 1u << 5,  // churning foam: flickers (rendering, D-R10)
    MAT_BLADES = 1u << 7,    // plant voxels drawn as thin blades near the camera (rendering, D-R17)
    MAT_DECIDUOUS = 1u << 6, // leaves that drop in autumn: a foliage window over the year (rendering, D-R12)
    MAT_FREEZES = 1u << 8, // still water: a sheet of ice in frost (D-W25)
    MAT_FLOWS = 1u << 9,   // flowing water: freezes later and thinner (D-W25)
    MAT_CLOSES = 1u << 14, // blossoms that close at night and before rain (rendering, D-W53)
    MAT_CLEAR = 1u << 15,  // clear ice: solid, but the renderer looks through it like water (D-H34)
    MAT_ICICLE = 1u << 10, // place where an icicle hangs in frost, otherwise air (D-W26)
    MAT_FOLIAGE = 1u << 12, // leaves and needles of crowns: water drips through them (D-W39)
    MAT_BARK = 1u << 13, // trunks and branches: snow stays on them (D-W49)
    MAT_MOLTEN = 1u << 11, // lava: drifting crust over a glowing melt, with MAT_FALL a lava fall (rendering, D-H10)
};

struct MaterialDef {
    std::string name;
    vec3 color{1.0f};    // linear RGB
    float variation = 0.08f; // per-voxel brightness jitter
    float emissive = 0.0f;
    // Glows in damp nights (D-W33): emission at full strength, scaled by the game (GpuWorld::setGlow); by day an ordinary
    // material without MAT_EMISSIVE.
    float nightGlow = 0.0f;
    float tint = 0.1f;       // strength of low-frequency color patches
    float sway = 0.0f;       // bends in the wind (plants; 0 = rigid, 1 = grass), D-R4
    u32 flags = MAT_SOLID;
    std::string acoustic; // sound category (sounds.json); empty = default for the material type
    // Color over the year (rendering, D-R11): up to 4 keys (year phase 0..1, 0 = midwinter; linear RGB), cyclic.
    std::vector<std::pair<float, vec3>> season;
    // Foliage over the year (rendering, D-R12): phases where leaf-out starts/ends and leaf fall starts/ends.
    // Only for MAT_DECIDUOUS materials; the voxels thin out by a hash outside the full-foliage span.
    vec4 foliage{-1.0f};
    // Dry color of grass (rendering, D-R14): linear RGB, w = 1 if set. With the phenology on, the brown-grass share
    // of the place (winter rest, drought) mixes the curve's green toward it; w < 0 = not grass.
    vec4 dry{-1.0f};
    // Blossom in spring (D-W37): linear RGB, w = share of leaf voxels in full bloom (0..0.99) + 100 x share of plants
    // that bloom, in whole percent (0 = none).
    vec4 blossom{0.0f};
};

// Foliage share (0..1) of a foliage window at year phase p (0 = midwinter), see MaterialDef::foliage.
float foliageAmount(vec4 window, float phase);

// Season data of one material for the GPU: 4 color keys (linear RGB, phase; phase < 0 = unused key, D-R11) and the
// foliage window (leaf-out start/end, leaf fall start/end; x < 0 = keeps its leaves, D-R12) and the dry color of
// grass (rgb, w > 0 = follows the brown grass of the phenology, D-R14). SEASON_STRIDE in shaders/common.glsl.
struct GpuSeason {
    vec4 key[4];
    vec4 foliage;
    vec4 dry;
    vec4 blossom; // MaterialDef::blossom (D-W37)
};

// Layout must match `Material` in shaders/common.glsl (std430).
struct GpuMaterial {
    vec4 color;  // rgb, variation
    vec4 params; // emissive, flags, tint, sway
};

class MaterialRegistry {
public:
    MaterialRegistry();
    void loadFromJson(const nlohmann::json& j);

    MaterialId id(const std::string& name) const;   // throws if missing
    MaterialId find(const std::string& name) const; // AIR if missing
    MaterialId addColorMaterial(const std::string& baseName, vec3 linearColor);

    const MaterialDef& get(MaterialId id) const { return defs_[id]; }
    size_t count() const { return defs_.size(); }
    bool isSolid(MaterialId m) const { return (flags_[m] & MAT_SOLID) != 0; }
    bool isLiquid(MaterialId m) const { return (flags_[m] & MAT_LIQUID) != 0; }
    bool isLava(MaterialId m) const { return (flags_[m] & (MAT_LIQUID | MAT_MOLTEN)) == (MAT_LIQUID | MAT_MOLTEN); } // D-H10
    bool isWater(MaterialId m) const { return (flags_[m] & (MAT_LIQUID | MAT_MOLTEN)) == MAT_LIQUID; }
    bool isPlant(MaterialId m) const { return (flags_[m] & MAT_PLANT) != 0; }
    u32 flags(MaterialId m) const { return flags_[m]; }

    std::vector<GpuMaterial> gpuData() const;
    std::vector<GpuSeason> seasonData() const;

private:
    std::vector<MaterialDef> defs_;
    std::vector<u32> flags_;
    std::unordered_map<std::string, MaterialId> byName_;
};

vec3 srgbHexToLinear(const std::string& hex);

} // namespace vox
