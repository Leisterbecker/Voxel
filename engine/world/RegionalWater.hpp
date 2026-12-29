#pragma once
// Regional water map (D-G25): large lakes that do not fit into a 2-km hydrology tile.
//
// The fine hydrology (Hydrology, D27) works on 2-km tiles with a 0.8-km margin, so every basin it sees drains over
// the tile border, and lakes larger than ~1-2 km were cut off at tile borders or never formed. This map works on
// a coarse grid (default 128 m) over large tiles (default 32 km core + 12 km margin) of the smooth terrain (planet map,
// continental noise, upland relief, mesas - no hills or detail): priority-flood gives every closed basin its spill
// level; basins large and deep enough keep their water (lake level = spill level, optionally capped in depth).
//
// A lake belongs to the tile whose core contains its lowest cell; lakes that reach the outer border of their tile's
// grid are dropped (their spill level would be an artefact of the border), so every lake is complete and every tile
// that sees a lake sees the same one. The fine hydrology asks `lakeGrid` for the lake level over its own grid and
// treats the lake as an outlet at that level (rivers end in it, its shore follows the fine terrain, D-G3); `outlets`
// gives the overflow point of each lake with its catchment, so the outflowing river carries the lake's water.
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

namespace hydro {
// Priority-flood (Barnes 2014): fills depressions, returns receivers (drainage tree), pop order (outlets first) and
// filled heights. Outlets are the grid border and every cell below its outlet level (`outlet` per cell, or `sea`
// everywhere if null): the sea, and lakes of the regional water map (D-G25). With `cellHash` water crosses flats and filled
// basins along random winding ways (first-passage percolation) instead of straight lines (D-G32).
void priorityFlood(const std::vector<float>& h, int n, float sea, std::vector<float>& filled, std::vector<int>& recv,
                   std::vector<int>& order, const float* outlet = nullptr, const u64* cellHash = nullptr);
} // namespace hydro

// Water style of a landscape (D-G26): factors on the hydrology's rules at a position, blended across region borders.
// All 1 (silt 0) = the rules as they are.
struct WaterStyle {
    float lakes = 1.0f;   // share of basins that keep their water (regional keep chance, fine lakes vs bogs)
    float compact = 1.0f; // factor on the regional minimum compactness (low: long, thin lakes like glacial channels)
    float breach = 1.0f;  // factor on the fine breach depth (low: more closed basins with ponds and bogs)
    float ponds = 1.0f;   // factor on the chance that a small basin holds a pond
    float streams = 1.0f; // factor on the catchment a stream needs (high: dry valleys, karst)
    float springs = 1.0f; // factor on the chance of karst springs
    float wet = 1.0f;     // factor on the wetness of silted basins (moor, fen)
    float silt = 0.0f;    // 0..1: drained regional basins silt up instead of getting a notch (wide fens)
    float fen = 0.0f;     // 0..1: wetness of flat valley floors with much drainage (fen, carr woodland)
    float minRain = 1.0f; // factor on the rain a basin needs to hold water (low: fed by snow melt, D-G27)
    float bog = 0.0f;     // 0..1: share and strength of wide, levelled moors on gentle ground (D-G28)
    float erosion = 1.0f; // factor on the stream erosion (hard rock below 1, D-G32)
    float talus = 1.0f;   // factor on the steepest valley side erosion leaves (hard rock above 1, D-G32)
    float flood = 1.0f;   // factor on the width of floodplains along rivers (0 = none, D-G28)
};
using WaterStyleFn = std::function<WaterStyle(double x, double z)>;
// Water surface (voxels) of the great rivers (D-G47) on an n*n grid, -1e30 off their channels; false = none here.
// Wetness 0..1 per grid cell of ground that is wet by itself; h = base terrain. False if there is none (D-G58).
using MarshFn = std::function<bool(float* out, const float* h, i64 x0, i64 z0, int n, int step)>;
using RiverLevelFn = std::function<bool(float* out, i64 x0, i64 z0, int n, int step)>;

class RegionalWater {
public:
    // Same contract as Hydrology::BaseFn: base terrain (voxels), regional datum, relative rain on an n*n grid.
    using BaseFn = std::function<void(float* out, float* datum, float* rain, i64 x0, i64 z0, int n, int step)>;

    RegionalWater(const nlohmann::json& cfg, float voxelSize, float seaLevelVox, BaseFn base, WaterStyleFn style = {}, RiverLevelFn rivers = {});
    ~RegionalWater();

    bool enabled() const { return enabled_; }

    struct Lake {
        vec2 pit{0.0f};       // lowest cell (voxels, x/z)
        vec2 outlet{0.0f};    // overflow: a point on the outflowing river below the lake (voxels)
        float level = 0;      // water surface (voxels)
        float areaKm2 = 0;    // surface area
        float maxDepth = 0;   // voxels, on the coarse grid
        float catchment = 0;  // rain-weighted catchment at the outlet (km^2)
        vec2 boxMin{0.0f}, boxMax{0.0f}; // extent of the water (voxels)
        // Course of the outflow from the last lake cell over the spill to `outlet` (voxels, coarse cells), empty for
        // lakes that do not spill (capped depth).
        std::vector<vec2> outflow;
    };
    // Lakes whose extent touches the box (voxels). Each lake reported once.
    void lakesNear(double x0, double z0, double x1, double z1, std::vector<Lake>& out) const;
    // Lake level (voxels) on an n*n grid at (x0 + i*step, z0 + j*step), -1e30 outside every lake zone. The zone is the
    // lake's coarse cells plus `reach` around them, so the fine shore can follow the fine terrain.
    void lakeGrid(float* out, i64 x0, i64 z0, int n, int step) const;
    // Lake level at one point (same rules as lakeGrid).
    float lakeLevel(double x, double z) const;
    // Terrain change (voxels) of large basins without a lake, bilinear on an n*n grid: notches through their rims and
    // silted-up floors. Added to the terrain by the fine hydrology before it floods, so it never finds these basins
    // closed at its tile borders.
    void carveGrid(float* out, i64 x0, i64 z0, int n, int step) const;

    struct Stats {
        int tiles = 0;
        double buildMs = 0;
    };
    Stats stats() const;

private:
    struct Tile {
        i64 x0 = 0, z0 = 0; // voxel coords of grid sample (0, 0)
        int n = 0;
        std::vector<float> level; // lake surface per cell including the zone (voxels), -inf elsewhere
        std::vector<Lake> lakes;  // lakes owned by this tile
        std::vector<float> carve; // notches of drained basins owned by this tile (voxels, <= 0), empty if none
        std::vector<float> fill;  // silted-up floors of drained basins (voxels, >= 0), empty with carve
    };
    std::shared_ptr<const Tile> tile(i64 tx, i64 tz) const;
    bool begun(i64 tx, i64 tz) const; // someone has built it or is about to
    std::shared_ptr<Tile> buildTile(i64 tx, i64 tz) const;
    // Tiles whose grid covers the box (at most 4 for a box smaller than the core minus twice the margin).
    std::vector<std::shared_ptr<const Tile>> tilesFor(double x0, double z0, double x1, double z1) const;
    static float levelIn(const Tile& t, double x, double z, int cellVox);

    bool enabled_ = false;
    float voxelSize_, sea_;
    BaseFn base_;
    WaterStyleFn style_;
    RiverLevelFn rivers_;
    int cellVox_ = 1280, coreCells_ = 256, marginCells_ = 96;
    float minArea_ = 0;      // km^2: smaller basins are left to the fine hydrology
    float minDepth_ = 0;     // voxels: shallower basins are drained
    float deepDepth_ = 0;    // voxels: basins at least this deep keep their water more often (keepDeep_)
    float minCompact_ = 0;   // shallow basins: area / circle around the farthest cell; flooded valley floors are drained
    float carveSlope_ = 0.002f; // fall of a notch per voxel
    float carveMax_ = 0;     // voxels: deepest notch through the rim of a drained basin; below it the basin silts up
    float maxDepth_ = 1e30f; // voxels: deeper basins are filled only this far above their lowest cell
    float minRain_ = 0;      // relative rain (mean over the basin) below which basins stay dry
    float keep_ = 0.15f, keepDeep_ = 0.35f; // share of the qualifying basins that hold water (shallow, deep)
    float reach_ = 0.75f;    // coarse cells around the lake cells that belong to the lake zone
    u64 instanceId_ = 0;

    mutable std::mutex mutex_;
    mutable std::unordered_map<u64, std::shared_future<std::shared_ptr<const Tile>>> tiles_;
    mutable std::list<u64> lru_;
    mutable Stats stats_;
};

} // namespace vox
