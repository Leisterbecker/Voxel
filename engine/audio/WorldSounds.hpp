#pragma once
// Sound causes of the inanimate world that already exist in the simulation:
//   * WaterFlowSounds: flowing water in rivers (hydrology: river water level and its slope, water voxels), and
//                      waves at the shores of still water when there is wind (fetch over the water, wind speed).
//   * CaveDripSounds:  water dripping from cave ceilings (ceiling above air, seepage of the underground biome,
//                      surface humidity).
// Still water (lakes, sea) is silent without wind.
#include "audio/SoundCauses.hpp"
#include "audio/WeatherSounds.hpp"
#include "core/Hash.hpp"
#include "world/Chunk.hpp"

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
        u32 cave = 0;    // brook of a cave it belongs to (D-H40), 0 = under the sky
    };

private:
    // Still water (lakes, ponds, the sea) touching dry land: where waves break when there is wind.
    struct ShoreCell {
        float x, z, level; // level-0 voxels
        int i, j;          // grid cell
        bool sea;          // open sea (large fetch beyond the scan)
    };
    struct Scan {
        std::atomic<bool> done{false};
        std::vector<Cell> cells;
        dvec3 center{0};
        std::vector<ShoreCell> shore;
        std::vector<u8> still; // per grid cell: 1 = still water
        std::vector<float> level; // per grid cell: surface of still water (level-0 voxels)
        int n = 0;
        float cell = 1.0f;     // voxels
    };
    struct ShoreEmitter {
        SmoothLoop loop;
        float target = 0.0f;
        dvec3 position{0};
    };
    void updateShore(const CauseContext& ctx, AudioSystem& audio);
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
    int lastCells_ = 0, lastCave_ = 0;
    float caveReach_ = 25.0f, caveGain_ = 1.0f; // D-H40: m above and below the listener
    // Waves
    EventId lap_ = NO_EVENT, surf_ = NO_EVENT;
    float waveMinWind_ = 1.5f, surfFetch_ = 300.0f, surfWind_ = 6.0f;
    int maxShore_ = 4;
    std::shared_ptr<Scan> shoreScan_; // latest scan (shore cells and still-water grid)
    std::unordered_map<u64, ShoreEmitter> shoreEmitters_;
    double nextShoreUpdate_ = 0.0;
    float maxSlope_ = 0.0f;
    // Ice (D-W29): 1 = open water .. 0 = closed sheet, at the height of a water surface (level-0 voxels).
    float openWater(const CauseContext& ctx, MaterialId water, double level) const;
    void updateIce(const CauseContext& ctx, AudioSystem& audio);
    float underIce_ = 0.12f, boomTemperature_ = -4.0f, boomIce_ = 0.08f;
    vec2 boomPeriod_{18.0f, 80.0f};
    EventId boom_ = NO_EVENT;
    double nextBoom_ = -1.0;
    int booms_ = 0;
    Rng iceRng_{0x1CEB};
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

// Registers every world sound cause that exists so far: water, cave drips and the weather (sounds.json sections
// "water", "caves", "wind", "rain", "thunder").
void addWorldSoundCauses(AudioSystem& audio);

} // namespace vox::audio
