#pragma once
// Sound causes of the inanimate world that already exist in the simulation:
//   * WaterFlowSounds: flowing water in rivers (hydrology: river water level and its slope, water voxels).
//   * CaveDripSounds:  water dripping from cave ceilings (ceiling above air, seepage of the underground biome,
//                      surface humidity).
// Still water (lakes, sea) stays silent: waves need wind, and there is no weather system yet (docs/SOUND.md).
#include "audio/SoundCauses.hpp"

#include <atomic>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <unordered_map>
#include <vector>

namespace vox::audio {

class SoundBank;

class WaterFlowSounds : public SoundCauseProvider {
public:
    WaterFlowSounds(const SoundBank& bank, const nlohmann::json& cfg);
    ~WaterFlowSounds() override;
    const char* name() const override { return "Wasser"; }
    void update(const CauseContext& ctx, AudioSystem& audio) override;
    std::string status() const override;

    struct Cell {
        float x, z;      // level-0 voxels
        float flow;      // 0..1
        float depth;     // meters of water above the bed
        float level;     // water surface, level-0 voxels
        float slope;     // drop of the water surface per distance (m/m)
    };

private:
    struct Scan {
        std::atomic<bool> done{false};
        std::vector<Cell> cells;
        dvec3 center{0};
    };
    struct Emitter {
        u32 handle = 0;
        bool seen = false;
    };
    void apply(const CauseContext& ctx, AudioSystem& audio, const Scan& scan);

    EventId stream_, river_;
    float radius_ = 50.0f, cellSize_ = 3.0f, binSize_ = 9.0f, minFlow_ = 0.08f, deepWater_ = 1.0f;
    float rescanDistance_ = 4.0f, rescanSeconds_ = 1.0f;
    int maxSources_ = 6;
    std::shared_ptr<Scan> pending_;
    dvec3 lastScanPos_{1e30};
    double lastScanTime_ = -1e9;
    std::unordered_map<u64, Emitter> emitters_;
    int lastCells_ = 0;
    float maxSlope_ = 0.0f;
};

class CaveDripSounds : public SoundCauseProvider {
public:
    CaveDripSounds(const SoundBank& bank, const nlohmann::json& cfg);
    const char* name() const override { return "Tropfen"; }
    void update(const CauseContext& ctx, AudioSystem& audio) override;
    std::string status() const override;

private:
    struct DripPoint {
        dvec3 ceiling{0};   // level-0 voxels
        dvec3 impact{0};    // where the drop lands (sound position)
        bool pool = false;  // lands in water
        double period = 2.0, next = 0.0;
        u64 seed = 0;
        u32 count = 0;
    };
    EventId pool_, rock_;
    float searchRadius_ = 14.0f, keepRadius_ = 22.0f, minDepth_ = 4.0f, maxSkyOpen_ = 0.25f;
    vec2 period_{0.7f, 6.0f};
    float spotChance_ = 0.35f;
    int maxPoints_ = 10, raysPerUpdate_ = 2;
    std::vector<DripPoint> points_;
    u64 rng_ = 0xD21Bull;
    double nextEnvCheck_ = 0.0;
    float wetness_ = 0.0f;
    int biome_ = -1;
    std::string biomeName_;
};

// Registers every world sound cause that exists so far (configured from sounds.json "water" and "caves").
void addWorldSoundCauses(AudioSystem& audio);

} // namespace vox::audio
