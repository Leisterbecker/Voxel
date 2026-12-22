#include "ai/NavGrid.hpp"

#include "core/Hash.hpp"
#include "core/Profiler.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <queue>

namespace vox {

namespace {

using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }

i64 floorDivI(i64 a, i64 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

constexpr double TILE_LIFETIME = 45.0; // s: rebuilt after this (edits, streaming)

// Voxel reads with the last chunk cached (columns stay in one chunk for 32 voxels); World::voxel hashes every call.
struct ChunkReader {
    const World& world;
    i64vec3 key{INT64_MAX};
    const Chunk* chunk = nullptr;
    MaterialId uniform = AIR;
    bool loaded = false;
    MaterialId get(i64vec3 p, bool& ok) {
        const i64vec3 k = floorDiv(p, static_cast<i64>(CHUNK_SIZE));
        if (k != key) {
            key = k;
            chunk = world.chunk0(k, uniform, loaded);
        }
        ok = loaded;
        if (!loaded) return AIR;
        if (!chunk) return uniform;
        const i64vec3 l = p - k * static_cast<i64>(CHUNK_SIZE);
        return chunk->get(static_cast<int>(l.x), static_cast<int>(l.y), static_cast<int>(l.z));
    }
    // True if p lies in a chunk that is uniformly air (the column scan can jump below it).
    bool airChunk() const { return loaded && !chunk && uniform == AIR; }
};

} // namespace

size_t NavGrid::I64Vec2Hash::operator()(const i64vec2& v) const noexcept { return static_cast<size_t>(hash2(v.x, v.y, 0x4E41)); }

NavGrid::NavGrid(const MaterialRegistry& materials, float voxelSize)
    : mats_(materials), voxelSize_(voxelSize), cellVox_(std::max(1, static_cast<int>(std::lround(CELL_M / voxelSize)))) {}

void NavGrid::beginFrame(const World& world, double time, double buildBudgetMs) {
    if (&world != world_) {
        tiles_.clear(); // world rebuilt
        world_ = &world;
    }
    time_ = time;
    budgetMs_ = buildBudgetMs;
    spentMs_ = 0;
    std::erase_if(tiles_, [&](const auto& kv) { return time - kv.second.built > TILE_LIFETIME; });
    stats_.tiles = tiles_.size();
}

void NavGrid::invalidateAround(dvec3 p, double radiusVoxels) {
    const double tileVox = static_cast<double>(TILE) * cellVox_;
    std::erase_if(tiles_, [&](const auto& kv) {
        const dvec2 c = (dvec2(kv.first) + 0.5) * tileVox;
        return glm::length(c - dvec2(p.x, p.z)) < radiusVoxels + tileVox;
    });
}

const NavGrid::Tile* NavGrid::tile(i64vec2 t) const {
    const auto it = tiles_.find(t);
    return it == tiles_.end() ? nullptr : &it->second;
}

const NavGrid::Cell* NavGrid::cell(i64vec2 c) const {
    const Tile* t = tile(i64vec2(floorDivI(c.x, TILE), floorDivI(c.y, TILE)));
    if (!t) return nullptr;
    const i64 lx = c.x - floorDivI(c.x, TILE) * TILE, lz = c.y - floorDivI(c.y, TILE) * TILE;
    return &t->cells[static_cast<size_t>(lx + lz * TILE)];
}

bool NavGrid::buildTile(const World& world, i64vec2 t, double refY) {
    VOX_PROFILE_SCOPE("Nav: Kachel");
    const auto t0 = Clock::now();
    const double toV = 1.0 / voxelSize_;
    const i64 top = static_cast<i64>(std::floor(refY + 4.0 * toV));
    const i64 bottom = static_cast<i64>(std::floor(refY - 12.0 * toV));
    const int maxClear = static_cast<int>(std::min(255.0, 2.5 * toV));
    auto solid = [&](MaterialId m) { return mats_.isSolid(m) || (m < obstacle_.size() && obstacle_[m]); };
    bool ok = false;
    ChunkReader rd{world};
    Tile tile;
    tile.refY = refY;
    tile.built = time_;
    tile.cells.resize(TILE * TILE);
    const int half = cellVox_ / 2;
    const int side = std::max(1, cellVox_ * 2 / 5); // side probes ~0.2 m from the center
    for (int j = 0; j < TILE; ++j)
        for (int i = 0; i < TILE; ++i) {
            const i64 x = (t.x * TILE + i) * cellVox_ + half, z = (t.y * TILE + j) * cellVox_ + half;
            Cell& c = tile.cells[i + j * TILE];
            for (i64 y = top; y >= bottom; --y) {
                bool loaded = false;
                const MaterialId m = rd.get({x, y, z}, loaded);
                if (!loaded) return false;
                if (rd.airChunk()) {
                    y = rd.key.y * CHUNK_SIZE; // continue below this empty chunk
                    continue;
                }
                if (m < obstacle_.size() && obstacle_[m]) continue; // leaves and trunks are not ground
                if (mats_.isLava(m)) break; // no ground for anyone (D-H10)
                if (mats_.isLiquid(m)) {
                    c.h = static_cast<float>(y + 1);
                    c.flags = world.hasIce() && world.isIce({x, y, z}, m) ? HAS_GROUND : HAS_GROUND | WATER; // ice carries (D-W25)
                    break;
                }
                if (mats_.isSolid(m)) {
                    c.h = static_cast<float>(y + 1);
                    c.flags = HAS_GROUND;
                    break;
                }
            }
            if (!(c.flags & HAS_GROUND)) continue;
            // Free height: center column from the ground up, side columns from 0.3 m up (slopes).
            const i64 g = static_cast<i64>(c.h);
            int clear = maxClear;
            for (int dy = 0; dy < clear; ++dy)
                if (solid(rd.get({x, g + dy, z}, ok))) {
                    clear = dy;
                    break;
                }
            const i64vec2 offs[4] = {{side, 0}, {-side, 0}, {0, side}, {0, -side}};
            const int from = static_cast<int>(0.3 * toV);
            for (const i64vec2& o : offs)
                for (int dy = from; dy < clear; ++dy)
                    if (solid(rd.get({x + o.x, g + dy, z + o.y}, ok))) {
                        clear = dy;
                        break;
                    }
            c.clear = static_cast<u8>(clear);
        }
    tiles_[t] = std::move(tile);
    ++stats_.tilesBuilt;
    const double ms = msSince(t0);
    stats_.buildMs += ms;
    spentMs_ += ms;
    return true;
}

bool NavGrid::walkable(const Cell& c, const NavAgent& a) const {
    if (!(c.flags & HAS_GROUND)) return false;
    if (a.avoidWater && (c.flags & WATER)) return false;
    return c.clear * voxelSize_ >= a.height;
}

bool NavGrid::canStep(const Cell& a, const Cell& b, const NavAgent& agent) const {
    const float dh = (b.h - a.h) * voxelSize_;
    return dh <= agent.maxStep && -dh <= agent.maxDrop;
}

NavGrid::CellInfo NavGrid::cellAt(dvec3 p) const {
    CellInfo info;
    const i64vec2 c(floorDivI(static_cast<i64>(std::floor(p.x)), cellVox_), floorDivI(static_cast<i64>(std::floor(p.z)), cellVox_));
    const Cell* cl = cell(c);
    if (!cl) return info;
    info.known = true;
    info.ground = cl->h;
    info.clearance = cl->clear;
    info.water = (cl->flags & WATER) != 0;
    info.blocked = !(cl->flags & HAS_GROUND);
    return info;
}

NavGrid::Path NavGrid::findPath(const World& world, dvec3 from, dvec3 to, const NavAgent& agent, int maxNodes) {
    VOX_PROFILE_SCOPE("Nav: Pfad");
    const auto t0 = Clock::now();
    ++stats_.requests;
    Path out;
    if (&world != world_) beginFrame(world, time_, budgetMs_);
    auto cellOf = [&](dvec3 p) {
        return i64vec2(floorDivI(static_cast<i64>(std::floor(p.x)), cellVox_), floorDivI(static_cast<i64>(std::floor(p.z)), cellVox_));
    };
    const i64vec2 sc = cellOf(from);
    i64vec2 gc = cellOf(to);
    // Search window: both ends plus a margin, at most 128 cells (64 m) per side around the start.
    constexpr i64 MARGIN = 12, MAX_SIDE = 128;
    gc = glm::clamp(gc, sc - i64vec2(MAX_SIDE / 2 - MARGIN), sc + i64vec2(MAX_SIDE / 2 - MARGIN));
    const i64vec2 lo = glm::min(sc, gc) - i64vec2(MARGIN), hi = glm::max(sc, gc) + i64vec2(MARGIN);
    const i64vec2 tlo(floorDivI(lo.x, TILE), floorDivI(lo.y, TILE)), thi(floorDivI(hi.x, TILE), floorDivI(hi.y, TILE));
    // Tiles: build missing ones (nearest to the start first) within the budget.
    bool pending = false;
    std::vector<i64vec2> missing;
    for (i64 tz = tlo.y; tz <= thi.y; ++tz)
        for (i64 tx = tlo.x; tx <= thi.x; ++tx) {
            const Tile* t = tile({tx, tz});
            if (!t || std::abs(t->refY - from.y) > 6.0 / voxelSize_) missing.push_back({tx, tz});
        }
    const i64vec2 st(floorDivI(sc.x, TILE), floorDivI(sc.y, TILE));
    std::sort(missing.begin(), missing.end(), [&](i64vec2 a, i64vec2 b) {
        const i64vec2 da = a - st, db = b - st;
        return da.x * da.x + da.y * da.y < db.x * db.x + db.y * db.y;
    });
    for (const i64vec2& t : missing) {
        if (spentMs_ >= budgetMs_) {
            pending = true;
            break;
        }
        if (!buildTile(world, t, from.y)) {
            // Not loaded: fine at the window's edge, but the start tile must exist.
            if (t == st) {
                ++stats_.failed;
                out.status = Status::Failed;
                return out;
            }
        }
    }
    if (pending) {
        ++stats_.pending;
        out.status = Status::Pending;
        return out;
    }

    const i64vec2 size = hi - lo + i64vec2(1);
    const size_t n = static_cast<size_t>(size.x * size.y);
    auto index = [&](i64vec2 c) { return static_cast<size_t>((c.x - lo.x) + (c.y - lo.y) * size.x); };
    auto coord = [&](size_t i) { return lo + i64vec2(static_cast<i64>(i) % size.x, static_cast<i64>(i) / size.x); };
    std::vector<float> g(n, 1e30f);
    std::vector<int> parent(n, -1);
    std::vector<u8> closed(n, 0);
    auto heuristic = [&](i64vec2 c) {
        const double dx = std::abs(static_cast<double>(c.x - gc.x)), dz = std::abs(static_cast<double>(c.y - gc.y));
        return static_cast<float>((std::max(dx, dz) + 0.41421356 * std::min(dx, dz)) * CELL_M);
    };
    using Node = std::pair<float, size_t>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
    const size_t si = index(sc), gi = index(gc);
    g[si] = 0;
    open.push({heuristic(sc), si});
    size_t best = si;
    float bestH = heuristic(sc);
    const Cell* startCell = cell(sc);
    if (!startCell || !(startCell->flags & HAS_GROUND)) {
        ++stats_.failed;
        out.status = Status::Failed;
        return out;
    }
    static const i64vec2 dirs[8] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    int expanded = 0;
    bool reached = false;
    while (!open.empty() && expanded < maxNodes) {
        const auto [f, ci] = open.top();
        open.pop();
        if (closed[ci]) continue;
        closed[ci] = 1;
        ++expanded;
        if (ci == gi) {
            reached = true;
            best = ci;
            break;
        }
        const i64vec2 c = coord(ci);
        const float hc = heuristic(c);
        if (hc < bestH) {
            bestH = hc;
            best = ci;
        }
        const Cell* cc = cell(c);
        for (int d = 0; d < 8; ++d) {
            const i64vec2 nc = c + dirs[d];
            if (nc.x < lo.x || nc.y < lo.y || nc.x > hi.x || nc.y > hi.y) continue;
            const size_t ni = index(nc);
            if (closed[ni]) continue;
            const Cell* nb = cell(nc);
            if (!nb || !walkable(*nb, agent) || !canStep(*cc, *nb, agent)) continue;
            if (d >= 4) {
                // No corner cutting: both orthogonal neighbors must be passable.
                const Cell* a = cell(c + i64vec2(dirs[d].x, 0));
                const Cell* b = cell(c + i64vec2(0, dirs[d].y));
                if (!a || !b || !walkable(*a, agent) || !walkable(*b, agent)) continue;
            }
            const float rise = std::max(0.0f, (nb->h - cc->h) * voxelSize_);
            const float cost = (d >= 4 ? 1.41421356f : 1.0f) * CELL_M + rise * agent.stepCost +
                               ((nb->flags & WATER) ? 4.0f * CELL_M : 0.0f);
            if (g[ci] + cost < g[ni]) {
                g[ni] = g[ci] + cost;
                parent[ni] = static_cast<int>(ci);
                open.push({g[ni] + heuristic(nc), ni});
            }
        }
    }
    out.expanded = expanded;
    // Cells from the start to the goal (or the closest reached cell).
    std::vector<i64vec2> cells;
    for (int i = static_cast<int>(best); i >= 0; i = parent[i]) cells.push_back(coord(static_cast<size_t>(i)));
    std::reverse(cells.begin(), cells.end());

    // Straight-line check over cells (string pulling): every cell on the line walkable and steppable.
    auto lineClear = [&](i64vec2 a, i64vec2 b) {
        const double dx = static_cast<double>(b.x - a.x), dz = static_cast<double>(b.y - a.y);
        const int steps = static_cast<int>(std::max(std::abs(dx), std::abs(dz)) * 2.0) + 1;
        const Cell* prev = cell(a);
        for (int s = 1; s <= steps; ++s) {
            const double t = static_cast<double>(s) / steps;
            const i64vec2 c(static_cast<i64>(std::floor(a.x + 0.5 + dx * t)), static_cast<i64>(std::floor(a.y + 0.5 + dz * t)));
            const Cell* cc = cell(c);
            if (!cc || !walkable(*cc, agent) || !prev || !canStep(*prev, *cc, agent)) return false;
            prev = cc;
        }
        return true;
    };
    auto center = [&](i64vec2 c) {
        const Cell* cc = cell(c);
        return dvec3((static_cast<double>(c.x) + 0.5) * cellVox_, cc ? cc->h : from.y, (static_cast<double>(c.y) + 0.5) * cellVox_);
    };
    size_t i = 0;
    dvec3 last = from;
    while (i + 1 < cells.size()) {
        size_t j = i + 1;
        for (size_t k = cells.size() - 1; k > i + 1; --k)
            if (lineClear(cells[i], cells[k])) {
                j = k;
                break;
            }
        const dvec3 p = center(cells[j]);
        out.length += glm::length(p - last) * voxelSize_;
        last = p;
        out.points.push_back(p);
        i = j;
    }
    if (reached && !out.points.empty()) {
        // End exactly at the goal (it is in the goal cell).
        out.points.back() = dvec3(to.x, out.points.back().y, to.z);
    }
    out.status = reached ? Status::Found : Status::Partial;
    if (reached) ++stats_.found;
    else ++stats_.partial;
    out.ms = msSince(t0);
    stats_.searchMs += out.ms;
    return out;
}

} // namespace vox
