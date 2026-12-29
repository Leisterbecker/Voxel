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
#include "world/WaterStage.hpp"
#include "core/Types.hpp"
#include "world/RegionalWater.hpp"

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
    // out: base height (voxels); datum: regional ground the rain gradient is measured from (voxels, D-G19: the planet
    // map's rise, 0 without it), so "mountain rain" means high above the surrounding land, not above the sea;
    // rain: precipitation relative to the start region (D-G20, 1 without the planet map) - dry land has fewer streams.
    using BaseFn = std::function<void(float* out, float* datum, float* rain, i64 x0, i64 z0, int n, int step)>;

    // regionalBase: smooth terrain for the regional water map (D-G25, `regional` in cfg); empty = no regional lakes.
    // style: water style of the landscape at a position (D-G26), empty = rules as configured.
    Hydrology(const nlohmann::json& cfg, float voxelSize, float seaLevelVox, BaseFn base, BaseFn regionalBase = {},
              WaterStyleFn style = {}, RiverLevelFn rivers = {}, MarshFn marsh = {});
    ~Hydrology();

    bool enabled() const { return enabled_; }
    // Large lakes (D-G25); null without the regional map.
    const RegionalWater* regional() const { return regional_ && regional_->enabled() ? regional_.get() : nullptr; }

    struct Sample {
        float height;         // voxels, after erosion and channel carving
        float water = -1e30f; // water surface (voxels) if this column is in a river, lake or pond, else -inf
        float river = 0.0f;   // 0..1 influence of a river channel/bank (biomes, vegetation, materials)
        float lake = 0.0f;    // 1 inside a lake or pond
        float width = 0.0f;   // river width (voxels) of the nearest river, 0 if none
        float ground = -1e30f; // voxels: the eroded ground on the 8-m grid, smooth (D-G48); -inf without it
        float wetInside = 0.0f; // voxels to the edge of the wet ground, up to 200 m, 0 on dry ground (D-G48)
        float wet = 0.0f;     // 0..1 silted-up basin (moor, swamp, wet meadow)
        // Site context (D-G5), from the coarse eroded grid:
        float flow = 0.0f;         // 0..1 drainage (log catchment between a ridge and a stream): valley floors, hollows
        vec2 gradient{0.0f};       // coarse terrain gradient (rise per horizontal distance) over ~16 m: aspect, slope
        float waterDist = 1e9f;    // voxels to the nearest river/stream or lake cell (capped at waterCap, then 1e9)
        float position = 0.0f;     // 1 crest, 0 slope or plain, -1 foot of the slope, hollow (D-G50)
        float scree = 0.0f;        // 0..1 foot of a steep slope: flat ground just below a steep, higher neighbour (D-G8)
        // Waterfalls (D-G13): a column in the curtain just below a lip gets falling water up to fallTop (voxels);
        // fallDist = distance (voxels) downstream of the lip, so the caller can choose the curtain thickness per LOD.
        float fallTop = -1e30f, fallDist = 1e9f;
        float foam = 0.0f;         // 0..1 foam on the plunge pool
        float spring = 0.0f;       // 0..1 inside a karst spring pool and its rock rim (D-G14)
        float flood = 0.0f;        // 0..1 floodplain of a river (D-G28)
        WaterStage stage;          // how high and low water shows here (D-W51)
    };
    // Waterfall (D-G13): a step in a river. Lip = centre of the edge the water falls over (voxels, x/z).
    struct Fall {
        vec2 lip{0.0f}, dir{0.0f}; // dir: horizontal flow direction (unit)
        float top = 0, bottom = 0; // water level above and below (voxels)
        float halfWidth = 0;       // voxels
    };
    // Karst spring (D-G14): a deep, round pool at the source of a stream at the foot of a slope.
    struct Spring {
        vec2 center{0.0f};
        float level = 0, radius = 0, depth = 0; // voxels
    };
    // Springs whose centre lies in the box (voxels). Pure, deterministic; each spring reported once.
    void springsNear(double x0, double z0, double x1, double z1, std::vector<Spring>& out) const;
    // Waterfalls whose lip lies in the box (voxels). Pure, deterministic; each fall reported once.
    void fallsNear(double x0, double z0, double x1, double z1, std::vector<Fall>& out) const;
    // River mouth (D-U23): where a river reaches the sea. p = first sea cell (voxels, x/z), dir = flow direction (unit),
    // halfWidth = river half width there (voxels). Mouths whose point lies in the box; each reported once.
    struct Mouth {
        vec2 p{0.0f}, dir{0.0f};
        float halfWidth = 0.0f;
    };
    void mouthsNear(double x0, double z0, double x1, double z1, std::vector<Mouth>& out) const;
    // h: base height (voxels) at (x, z) as produced by the noise terrain (same function as BaseFn).
    Sample sample(double x, double z, float h) const;

    // Current (D-W52, RiverCurrent.cpp): m/s towards x/z that the water of a brook or river has at a place, whether there is
    // water or not; 0 in lakes and far from rivers. `stage`: m above the normal level. Pure, a few microseconds.
    vec2 current(double x, double z, float stage) const;

    // Game trails (D-G7): paths animals wear between the land and the nearest water, following the drainage tree
    // downhill to a stream, river or lake shore, merging like the drainage itself. Distance (voxels) to the nearest
    // trail centre line and that trail's half width (voxels); dist = 1e9 if none within reach. Pure, deterministic.
    struct Trail {
        float dist = 1e9f;
        float halfWidth = 0.0f;
    };
    Trail gameTrail(double x, double z) const;
    // True if any trail segment may pass through the box (bucket test): lets callers skip per-column queries.
    bool gameTrailsInBox(double x0, double z0, double x1, double z1) const;
    // Trail polylines (voxel coords, x/z) touching a box, for other systems (fauna paths, maps).
    void gameTrailsNear(double x0, double z0, double x1, double z1, std::vector<std::vector<vec2>>& out) const;

    // A tile takes about a second to build, and whoever asks for one waits for it. Tiles that touch a square (half size
    // `radius`, voxels) and nobody has asked for yet, nearest first; `prepare` builds one of them (D-G60).
    struct TileRef {
        i64 x, z;
        double distance; // from the middle of the square along x or z (the larger one), voxels; 0 inside the tile
    };
    std::vector<TileRef> unbuiltTiles(double x, double z, double radius) const;
    void prepare(const TileRef& t) const { tile(t.x, t.z); }
    bool touches(const TileRef& t, double x, double z, double radius) const; // that square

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
        float ga = 0, gb = 0;     // gorge strength 0..1 (D-G12): the river cuts through a ridge
        float rimA = 0, rimB = 0; // gorge rim height (voxels): terrain on both sides at gorgeBand_
        bool step = false;        // waterfall (D-G13): the water drops from wa to wb at the middle of the segment
        float pa = 0, pb = 0;     // plunge pool strength 0..1 below a fall (deeper, wider)
        float walla = 0, wallb = 0; // 0..1 vertical rock walls around falls and pools
        bool beforeFall = false;  // a fall follows within a few segments: no water or rim beyond its lip
        bool still = false;       // oxbow lake (D-G28): standing water
        vec2 lipP{0.0f}, lipD{0.0f};
        float va = 0, vb = 0;     // m/s in the middle of the river at its normal level (D-W52)
    };
    struct Tile {
        i64 x0 = 0, z0 = 0; // voxel coords of grid sample (0,0)
        int n = 0;          // samples per side
        std::vector<float> delta; // erosion delta (voxels)
        std::vector<u8> wetInside; // cells * 10 to the nearest dry cell (D-G48), empty without wet ground
        std::vector<float> coarse; // eroded coarse terrain (voxels), only with gorges (D-G12)
        std::vector<float> lake;  // lake surface (voxels) or -inf
        std::vector<float> lakeDist;  // distance (grid cells) to the nearest lake cell, capped at lakeCap_
        std::vector<float> lakeLevel; // surface of that lake (voxels), -inf beyond the cap
        std::vector<u8> wet;      // 0..255 wetness of silted-up basins
        std::vector<u8> flood;    // 0..255 floodplain (D-G28), empty if the tile has none
        std::vector<u8> flow;     // 0..255 drainage index (D-G5)
        std::vector<i8> gradX, gradZ; // coarse gradient * 127 (clamped to +-1) (D-G5)
        std::vector<u8> scree;        // 0..255 foot of a steep slope (D-G8)
        std::vector<i8> position;     // place on the hill * 127 (D-G50)
        std::vector<u8> waterDist;    // distance (grid cells * 16) to the nearest river or lake cell, 255 = beyond cap
        // Water stage (D-W51, HydrologyStage.cpp): level (voxels) of the water a cell belongs to, -inf if none is near;
        // share of a rise and of a fall that arrives there (0..255). Empty without rivers and lakes.
        std::vector<float> stage;
        std::vector<u8> stageGain, stageLow;
        // Storm surge (D-W55): sill and loss in 2.5 cm (255 = never reached). Empty without the sea.
        std::vector<u8> seaSill, seaLoss;
        std::vector<Segment> segs;
        std::vector<Fall> falls; // lips in the tile core only (D-G13)
        std::vector<Mouth> mouths; // river mouths in the tile core only (D-U23)
        std::vector<Spring> springs;                 // all springs of the tile (D-G14)
        std::vector<std::vector<int>> springBuckets; // same layout as `buckets`
        std::vector<std::vector<int>> buckets; // spatial hash over the tile
        // Game trails (D-G7): segments (a, b, half width) and their buckets (same layout as the river buckets).
        struct TrailSeg {
            vec2 a, b;
            float halfWidth;
            int path; // index into trailPaths
        };
        std::vector<TrailSeg> trailSegs;
        std::vector<std::vector<vec2>> trailPaths;
        std::vector<std::vector<int>> trailBuckets;
        int trailBucketCells = 2, trailBucketsPerSide = 0; // finer than the river buckets: many short segments
        int bucketCells = 8;                   // grid cells per bucket
        int bucketsPerSide = 0;
    };
    std::shared_ptr<const Tile> tile(i64 tx, i64 tz) const;
    // Same, through a small per-thread cache (no lock): for the many per-column trail queries.
    std::shared_ptr<const Tile> cachedTile(i64 tx, i64 tz) const;
    // Per-tile contribution to a sample, weighted for seam blending.
    struct Shore {
        float water = -1e30f; // highest water level of the zones containing the column
        float rim = -1e30f;   // highest rim floor of water bodies whose zone does not contain the column
        // Water nearby (D-W51): voxels to the nearest zone (< 0 inside); levels weighted by closeness, so that nothing jumps
        // between two waters. `range`: how far away one counts (voxels).
        float edge = 1e9f, range = 1.0f, levels = 0.0f, weights = 0.0f;
        void near(float e, float l, float share = 1.0f) { // `share`: of the tile, at a seam
            e += (1.0f - share) * range;
            edge = std::min(edge, e);
            if (e >= range) return;
            const float w = 1.0f / std::max(e, 0.004f * range) - 1.0f / range;
            levels += w * w * l, weights += w * w;
        }
    };
    int tilesAt(double x, double z, std::shared_ptr<const Tile>* tiles, float* weights) const; // up to 4 that share a place
    void sampleRivers(const Tile& t, double x, double z, float weight, Sample& out, Shore& shore) const;
    std::shared_ptr<Tile> buildTile(i64 tx, i64 tz) const;
    void buildStage(Tile& t, const std::vector<float>& h, const std::vector<float>& level, const std::vector<float>& area, const std::vector<int>& recv,
                    const std::vector<u8>& isRiver, const std::vector<float>& outlet, const std::vector<float>& great, std::vector<float>& gain,
                    std::vector<float>& low) const;
    void buildSurge(Tile& t, const std::vector<float>& h, const std::vector<float>& level, const std::vector<u8>& isRiver) const; // D-W55
    void finishStage(Tile& t, std::vector<float>& gain, std::vector<float>& low) const; // once the rivers and falls are known

    bool enabled_ = false;
    float voxelSize_, sea_;
    BaseFn base_;
    std::unique_ptr<RegionalWater> regional_;
    WaterStyleFn style_;
    MarshFn marsh_;       // wet ground of fens laid into the base terrain (D-G58)
    RiverLevelFn rivers_; // great rivers (D-G47): open water like regional lakes, with a falling surface
    // Parameters (voxels unless noted).
    // Valley shapes (D-G30, hydrology.valleys): random preference in the flow routing, catchment (as A^m) below which
    // rills do not cut in, steepest valley side made by erosion (rise per distance), deepest cut of a stream. 0 = off.
    float routeJitter_ = 0.0f, rillFlow_ = 0.0f, talus_ = 0.0f, maxCut_ = 0.0f;
    int cellVox_ = 80, coreCells_ = 256, marginCells_ = 96;
    int erosionIters_ = 8;
    float erosionK_ = 0.0f, erosionM_ = 0.5f;
    float rainMountain_ = 2.0f, rainHeight_ = 0;
    float streamArea_ = 0, riverArea_ = 0; // catchment (cells * rain) for a stream / a wide river
    float minWidth_ = 0, maxWidth_ = 0, minDepth_ = 0, maxDepth_ = 0;
    float bankWidth_ = 0, bankHeight_ = 0, bankSlope_ = 1.0f, bankMax_ = 0;
    float lakeMinDepth_ = 0;
    float breachDepth_ = 0, breachLength_ = 0; // depression breaching (D-G19), voxels; 0 = off
    float lakeMinRain_ = 0;                    // basins with less rain (relative, D-G20) dry out
    float lakeDepth_ = 0, lakeArea_ = 0, pondDepth_ = 0, pondChance_ = 0; // which basins keep open water
    float meander_ = 0.3f;
    float lakeReach_ = 2.0f, lakeCap_ = 4.0f; // lake zone / distance cap (grid cells)
    float shoreSlope_ = 0.6f;                 // rim fall-off outside a water zone (height per horizontal distance)
    float seamBlend_ = 0.0f;                  // half width (voxels) of the blend band at tile borders
    float waterCap_ = 12.0f;
    // Gorges (D-G12): where the terrain on both sides of a narrow river (at gorgeBand_) stands gorgeDepth_ above the
    // water, the valley is filled up to that rim and the channel cut in with near-vertical walls.
    vec2 gorgeDepth_{1e9f, 2e9f};     // voxels: rim height above the water from none to full gorge
    float gorgeBand_ = 0.0f;          // voxels: half width of the filled band
    float gorgeMaxHalfWidth_ = 0.0f;  // voxels: wider rivers never form gorges
    float gorgeWall_ = 0.0f;          // voxels: horizontal width of the walls
    // Waterfalls (D-G13): steep runs of a river become steps of fallHeight_, with plunge pools below.
    bool fallsOn_ = false;
    float fallSlope_ = 0.2f;          // water slope (rise per distance) where a run of rapids starts
    float fallChance_ = 1.0f;         // share of such runs that become falls (the rest stay rapids, D-G24)
    vec2 fallHeight_{0.0f};           // voxels: smallest and largest single drop
    float plungeDepth_ = 0.0f, plungeLength_ = 0.0f, plungeWiden_ = 0.5f; // voxels, voxels, factor
    float curtainFoam_ = 0.0f;        // voxels: radius of the foam on the pool, as multiple of the half width added
    // Karst springs (D-G14): stream sources at the foot of a slope (terrain springRise_ higher at springProbe_ around).
    // Shallow shores (D-G28): tiny islands in regional lakes become shoals, tiny ponds beside them wet ground.
    int minIsland_ = 0, minPond_ = 0; // cells, 0 = off
    float shoalDepth_ = 0.0f;         // voxels below the lake level
    float shoreBand_ = 0.0f, shoreDamp_ = 0.8f; // hills fade by shoreDamp_ where the mean ground is this near the level (voxels)
    // Moors (D-G28): in landscapes with a bog style, patches of gentle ground are levelled into wide wet flats.
    float bogScale_ = 0.0f;           // voxels, size of the moors; 0 = off
    int bogRadius_ = 12;              // cells: the ground is levelled to its mean over this radius
    vec2 bogSlope_{0.03f, 0.09f};     // slope of the levelled ground from full moor to none
    // Floodplains (D-G28): flat ground along gently flowing rivers, with oxbow lakes.
    float floodArea_ = 0.0f;          // catchment (cells) from which a river has a floodplain; 0 = off
    vec2 floodWidth_{0.0f};           // voxels: half width at floodArea_ and at riverArea_
    float floodHeight_ = 0.0f;        // voxels: height of the plain above the river
    vec2 floodRise_{0.0f};            // voxels: ground this far above the river from fully levelled to untouched
    float floodSlope_ = 0.01f;        // water slope above which a river has none
    float oxbowChance_ = 0.0f;        // per river cell
    vec2 oxbowRadius_{0.0f};          // voxels
    bool springsOn_ = false;
    float springChance_ = 0.0f, springRise_ = 0.0f, springProbe_ = 0.0f, springRim_ = 0.0f; // voxels except chance
    vec2 springRadius_{0.0f}, springDepth_{0.0f};                                            // voxels
    // Game trails (D-G7)
    bool trailsOn_ = false;
    int trailSpacing_ = 8, trailMaxLen_ = 50; // cells
    float trailChance_ = 0.5f, trailMaxSlope_ = 0.5f, trailW0_ = 0, trailW1_ = 0; // half widths in voxels
    float trailReach_ = 0;
    u64 instanceId_ = 0; // distinguishes generator instances in the per-thread tile cache                    // voxels: max distance a trail runs from its start (tile lookup range)
    void tilesForTrails(double x, double z, std::shared_ptr<const Tile>* out, int& count) const;                  // grid cells: water distance field is computed up to this distance

    mutable std::mutex mutex_;
    mutable std::unordered_map<u64, std::shared_future<std::shared_ptr<const Tile>>> tiles_;
    mutable std::list<u64> lru_;
    mutable Stats stats_;
};

} // namespace vox
