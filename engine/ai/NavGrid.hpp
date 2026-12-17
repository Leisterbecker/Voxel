#pragma once
// Navigation on the voxel world (D-C5): a 2.5D grid of 0.5-m cells, built lazily in 16-m tiles from the loaded
// level-0 voxels around where it is needed, and A* over it with per-agent limits (height, step, drop, water).
//
// A cell stores the walkable ground height under its center (first solid voxel scanning down; leaves and trunks
// count as obstacles, not as ground, so tree crowns do not become floors), the free height above it (lowest solid
// voxel over the center and four side columns) and whether the ground is water. Tiles keep the reference height
// they were built at; a request far above or below it rebuilds the tile. Tiles expire after a while so edits and
// streaming show up; call invalidate() after known edits.
#include "core/Types.hpp"

#include <unordered_map>
#include <vector>

namespace vox {

class World;
class MaterialRegistry;

struct NavAgent {
    float height = 1.0f;   // m of free space needed above the ground
    float maxStep = 0.5f;  // m the agent can climb from one cell to the next (steps, jumps)
    float maxDrop = 2.0f;  // m the agent is willing to drop
    bool avoidWater = true;
    float stepCost = 2.0f; // extra cost per m of rise (prefers flat ground)
};

class NavGrid {
public:
    static constexpr int TILE = 32;          // cells per tile side
    static constexpr float CELL_M = 0.5f;    // cell size in meters

    NavGrid(const MaterialRegistry& materials, float voxelSize);
    // Materials that are never ground and always obstacles (tree trunks, leaves), by material id.
    void setObstacleMaterials(std::vector<bool> obstacle) { obstacle_ = std::move(obstacle); }

    enum class Status : u8 { Found, Partial, Pending, Failed };
    struct Path {
        Status status = Status::Failed;
        std::vector<dvec3> points; // level-0 voxels (feet), smoothed, from the start (excluded) to the goal
        int expanded = 0;          // A* nodes
        double ms = 0;
        double length = 0;         // m
    };
    // Finds a path from `from` to `to` (level-0 voxels). Needs the tiles around both; missing tiles are built within
    // the frame's budget (see beginFrame), otherwise the result is Pending and the caller asks again later. A goal that
    // cannot be reached gives the path to the closest reachable cell (Partial).
    Path findPath(const World& world, dvec3 from, dvec3 to, const NavAgent& agent, int maxNodes = 8000);

    // Per frame: tile build budget (ms) and the clock for tile expiry.
    void beginFrame(const World& world, double time, double buildBudgetMs = 4.0);
    void invalidate() { tiles_.clear(); }
    void invalidateAround(dvec3 p, double radiusVoxels);

    // Ground height (voxels) and flags at a position if its tile exists (debug, inspector).
    struct CellInfo {
        bool known = false;
        float ground = 0, clearance = 0; // voxels
        bool water = false, blocked = false;
    };
    CellInfo cellAt(dvec3 p) const;

    struct Stats {
        size_t tiles = 0;
        u64 tilesBuilt = 0, requests = 0, found = 0, partial = 0, pending = 0, failed = 0;
        double buildMs = 0, searchMs = 0;
    };
    const Stats& stats() const { return stats_; }

private:
    struct Cell {
        float h = 0;        // ground height (voxels, absolute)
        u8 clear = 0;       // free height above the ground in voxels (capped at 255)
        u8 flags = 0;       // NONE (no ground found), WATER
    };
    static constexpr u8 HAS_GROUND = 1, WATER = 2;
    struct Tile {
        std::vector<Cell> cells; // TILE * TILE
        double refY = 0;         // voxels
        double built = 0;
    };
    struct I64Vec2Hash {
        size_t operator()(const i64vec2& v) const noexcept;
    };

    const Tile* tile(i64vec2 t) const;
    bool buildTile(const World& world, i64vec2 t, double refY);
    const Cell* cell(i64vec2 c) const;
    bool walkable(const Cell& c, const NavAgent& a) const;
    bool canStep(const Cell& a, const Cell& b, const NavAgent& agent) const;

    const MaterialRegistry& mats_;
    float voxelSize_;
    int cellVox_; // voxels per cell side
    std::vector<bool> obstacle_;
    std::unordered_map<i64vec2, Tile, I64Vec2Hash> tiles_;
    const World* world_ = nullptr;
    double time_ = 0, budgetMs_ = 4.0, spentMs_ = 0;
    Stats stats_;
};

} // namespace vox
