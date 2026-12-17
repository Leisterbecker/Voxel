#pragma once
// Regional hydrology: erosion, drainage, lakes and rivers (D27).
//
// The world is split into square tiles (default 2 km core + 0.8 km margin on each side). For each tile, on first
// use, the base terrain is sampled on a coarse grid (default 8 m) and processed:
//   1. Priority-flood depression filling (Barnes 2014). The flood order gives every cell a receiver (drainage tree)
//      and the filled height: water surface for lakes, and a water level that never rises downstream for rivers.
//   2. Flow accumulation with orographic rain (more rain on high ground, so rivers start in the mountains).
//   3. Stream-power erosion (implicit, Braun & Willett 2013), a few iterations: valleys deepen where much water
//      flows, ridges stay. The terrain keeps its fine noise detail; only the coarse difference is stored.
//   4. Rivers: cells above a catchment threshold are chained from their heads downstream, smoothed into curves and
//      stored as segments (width, depth, water level) in a spatial hash.
// The voxel generator then asks `sample(x, z, h)` per column: eroded height, carved channel, water level.
// Tiles are deterministic functions of the seed and cached; building one takes well below a second.
//
// Watertight shores (D-G3): water is never allowed to end in a vertical face. Every water body has a continuous
// zone (lakes: distance to the nearest lake cell, interpolated; rivers: distance to the channel). Inside the zone a
// column is water wherever its ground lies below the water level, so the shore follows the fine terrain. Outside
// the zone the ground is raised to a rim (water level + bankHeight, falling off with `shoreSlope`) wherever it would
// otherwise lie below it. Near tile borders the neighbouring tiles are blended (`seamBlend`).
#include "core/Types.hpp"

#include <functional>
#include <future>
#include <list>
#include <memory>
#include <mutex>
#include <nlohmann/json_fwd.hpp>
#include <unordered_map>
#include <vector>

namespace vox {

class Hydrology {
public:
    // Fills out[n*n] with base terrain heights (voxels) at (x0 + i*step, z0 + j*step).
    using BaseFn = std::function<void(float* out, i64 x0, i64 z0, int n, int step)>;

    Hydrology(const nlohmann::json& cfg, float voxelSize, float seaLevelVox, BaseFn base);
    ~Hydrology();

    bool enabled() const { return enabled_; }

    struct Sample {
        float height;         // voxels, after erosion and channel carving
        float water = -1e30f; // water surface (voxels) if this column is in a river, lake or pond, else -inf
        float river = 0.0f;   // 0..1 influence of a river channel/bank (biomes, vegetation, materials)
        float lake = 0.0f;    // 1 inside a lake or pond
        float width = 0.0f;   // river width (voxels) of the nearest river, 0 if none
        float wet = 0.0f;     // 0..1 silted-up basin (moor, swamp, wet meadow)
        // Site context (D-G5), from the coarse eroded grid:
        float flow = 0.0f;         // 0..1 drainage (log catchment between a ridge and a stream): valley floors, hollows
        vec2 gradient{0.0f};       // coarse terrain gradient (rise per horizontal distance) over ~16 m: aspect, slope
        float waterDist = 1e9f;    // voxels to the nearest river/stream or lake cell (capped at waterCap, then 1e9)
    };
    // h: base height (voxels) at (x, z) as produced by the noise terrain (same function as BaseFn).
    Sample sample(double x, double z, float h) const;

    // Debug/statistics for the map tool.
    struct Stats {
        int tiles = 0;
        double buildMs = 0;
    };
    Stats stats() const;

private:
    struct Segment {
        vec2 a, b;        // voxels
        float wa, wb;     // water level (voxels)
        float ra, rb;     // half width (voxels)
        float da, db;     // depth (voxels)
        bool fall;        // steep drop: cascade/waterfall
    };
    struct Tile {
        i64 x0 = 0, z0 = 0; // voxel coords of grid sample (0,0)
        int n = 0;          // samples per side
        std::vector<float> delta; // erosion delta (voxels)
        std::vector<float> lake;  // lake surface (voxels) or -inf
        std::vector<float> lakeDist;  // distance (grid cells) to the nearest lake cell, capped at lakeCap_
        std::vector<float> lakeLevel; // surface of that lake (voxels), -inf beyond the cap
        std::vector<u8> wet;      // 0..255 wetness of silted-up basins
        std::vector<u8> flow;     // 0..255 drainage index (D-G5)
        std::vector<i8> gradX, gradZ; // coarse gradient * 127 (clamped to +-1) (D-G5)
        std::vector<u8> waterDist;    // distance (grid cells * 16) to the nearest river or lake cell, 255 = beyond cap
        std::vector<Segment> segs;
        std::vector<std::vector<int>> buckets; // spatial hash over the tile
        int bucketCells = 8;                   // grid cells per bucket
        int bucketsPerSide = 0;
    };
    std::shared_ptr<const Tile> tile(i64 tx, i64 tz) const;
    // Per-tile contribution to a sample, weighted for seam blending.
    struct Shore {
        float water = -1e30f; // highest water level of the zones containing the column
        float rim = -1e30f;   // highest rim floor of water bodies whose zone does not contain the column
    };
    void sampleRivers(const Tile& t, double x, double z, float weight, Sample& out, Shore& shore) const;
    std::shared_ptr<Tile> buildTile(i64 tx, i64 tz) const;

    bool enabled_ = false;
    float voxelSize_, sea_;
    BaseFn base_;
    // Parameters (voxels unless noted).
    int cellVox_ = 80, coreCells_ = 256, marginCells_ = 96;
    int erosionIters_ = 8;
    float erosionK_ = 0.0f, erosionM_ = 0.5f;
    float rainMountain_ = 2.0f, rainHeight_ = 0;
    float streamArea_ = 0, riverArea_ = 0; // catchment (cells * rain) for a stream / a wide river
    float minWidth_ = 0, maxWidth_ = 0, minDepth_ = 0, maxDepth_ = 0;
    float bankWidth_ = 0, bankHeight_ = 0, bankSlope_ = 1.0f, bankMax_ = 0;
    float lakeMinDepth_ = 0;
    float lakeDepth_ = 0, lakeArea_ = 0, pondDepth_ = 0, pondChance_ = 0; // which basins keep open water
    float meander_ = 0.3f;
    float lakeReach_ = 2.0f, lakeCap_ = 4.0f; // lake zone / distance cap (grid cells)
    float shoreSlope_ = 0.6f;                 // rim fall-off outside a water zone (height per horizontal distance)
    float seamBlend_ = 0.0f;                  // half width (voxels) of the blend band at tile borders
    float waterCap_ = 12.0f;                  // grid cells: water distance field is computed up to this distance

    mutable std::mutex mutex_;
    mutable std::unordered_map<u64, std::shared_future<std::shared_ptr<const Tile>>> tiles_;
    mutable std::list<u64> lru_;
    mutable Stats stats_;
};

} // namespace vox
