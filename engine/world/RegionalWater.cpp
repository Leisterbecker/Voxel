#include "world/RegionalWater.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <nlohmann/json.hpp>

namespace vox {

namespace {

constexpr float NONE = -1e30f;
constexpr int DX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int DZ[8] = {0, 0, 1, -1, 1, -1, 1, -1};

u64 tileKey(i64 tx, i64 tz) { return (static_cast<u64>(tx) << 32) ^ (static_cast<u64>(tz) & 0xFFFFFFFFull); }

} // namespace

RegionalWater::RegionalWater(const nlohmann::json& cfg, float voxelSize, float seaLevelVox, BaseFn base, WaterStyleFn style, RiverLevelFn rivers)
    : voxelSize_(voxelSize), sea_(seaLevelVox), base_(std::move(base)), style_(std::move(style)), rivers_(std::move(rivers)) {
    static std::atomic<u64> instances{0};
    instanceId_ = ++instances;
    enabled_ = cfg.value("enabled", false);
    const float toVox = 1.0f / voxelSize;
    cellVox_ = std::max(1, static_cast<int>(std::lround(cfg.value("cellSize", 128.0f) * toVox)));
    coreCells_ = std::max(16, static_cast<int>(cfg.value("tileSize", 32768.0f) * toVox / cellVox_));
    marginCells_ = std::max(8, static_cast<int>(cfg.value("margin", 12288.0f) * toVox / cellVox_));
    minArea_ = cfg.value("minArea", 0.5f);
    minDepth_ = cfg.value("minDepth", 5.0f) * toVox;
    deepDepth_ = cfg.value("deepDepth", 25.0f) * toVox;
    minCompact_ = cfg.value("minCompact", 0.15f);
    carveSlope_ = cfg.value("carveSlope", 0.002f);
    carveMax_ = cfg.value("carveMax", 20.0f) * toVox;
    maxDepth_ = cfg.value("maxDepth", 1e6f) * toVox;
    minRain_ = cfg.value("minRain", 0.45f);
    keep_ = cfg.contains("keep") ? cfg["keep"][0].get<float>() : 0.15f;
    keepDeep_ = cfg.contains("keep") ? cfg["keep"][1].get<float>() : 0.35f;
    reach_ = cfg.value("reach", 96.0f) * toVox / static_cast<float>(cellVox_);
}

RegionalWater::~RegionalWater() = default;

RegionalWater::Stats RegionalWater::stats() const {
    std::lock_guard lock(mutex_);
    return stats_;
}

bool RegionalWater::begun(i64 tx, i64 tz) const {
    std::lock_guard lock(mutex_);
    return tiles_.contains(tileKey(tx, tz));
}

std::shared_ptr<const RegionalWater::Tile> RegionalWater::tile(i64 tx, i64 tz) const {
    const u64 key = tileKey(tx, tz);
    std::promise<std::shared_ptr<const Tile>> promise;
    std::shared_future<std::shared_ptr<const Tile>> fut;
    bool build = false;
    {
        std::lock_guard lock(mutex_);
        auto it = tiles_.find(key);
        if (it != tiles_.end()) {
            fut = it->second;
        } else {
            fut = promise.get_future().share();
            tiles_.emplace(key, fut);
            lru_.push_back(key);
            build = true;
            while (lru_.size() > 12) { // ~1 MB per tile
                tiles_.erase(lru_.front());
                lru_.pop_front();
            }
        }
    }
    if (build) {
        const auto t0 = std::chrono::steady_clock::now();
        promise.set_value(buildTile(tx, tz));
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        std::lock_guard lock(mutex_);
        stats_.tiles++;
        stats_.buildMs += ms;
    }
    return fut.get();
}

std::shared_ptr<RegionalWater::Tile> RegionalWater::buildTile(i64 tx, i64 tz) const {
    const auto t0 = std::chrono::steady_clock::now();
    auto t = std::make_shared<Tile>();
    const i64 tileVox = static_cast<i64>(coreCells_) * cellVox_;
    const int n = coreCells_ + 2 * marginCells_ + 1;
    t->n = n;
    t->x0 = tx * tileVox - static_cast<i64>(marginCells_) * cellVox_;
    t->z0 = tz * tileVox - static_cast<i64>(marginCells_) * cellVox_;
    const size_t N = static_cast<size_t>(n) * n;
    std::vector<float> h(N), datum(N, 0.0f), rain(N, 1.0f);
    base_(h.data(), datum.data(), rain.data(), t->x0, t->z0, n, cellVox_);
    const double msBase = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    std::vector<float> filled;
    std::vector<int> recv, order;
    // Great rivers (D-G47) take the water of the land around them like the sea does.
    std::vector<float> open(N, sea_), great;
    if (rivers_ && (great.resize(N), rivers_(great.data(), t->x0, t->z0, n, cellVox_)))
        for (size_t k = 0; k < N; ++k)
            if (great[k] > sea_) open[k] = std::max(great[k], h[k] + 1.0f);
    hydro::priorityFlood(h, n, sea_, filled, recv, order, open.data());
    const float cellKm2 = (cellVox_ * voxelSize_) * (cellVox_ * voxelSize_) / 1e6f;
    std::vector<float> area(N);
    for (size_t k = 0; k < N; ++k) area[k] = cellKm2 * rain[k];
    for (auto it = order.rbegin(); it != order.rend(); ++it)
        if (recv[*it] >= 0) area[recv[*it]] += area[*it];

    // Basins: connected cells the flood stands above the terrain. Keep the complete ones (not touching the grid border)
    // whose lowest cell lies in the tile core.
    const float eps = 0.1f / voxelSize_;
    std::vector<int> comp(N, -1), stack, cells;
    std::vector<u8> inLake(N, 0);
    t->level.assign(N, NONE);
    int basins = 0, cut = 0, small = 0, dry = 0, drained = 0;
    const int c0 = marginCells_, c1 = marginCells_ + coreCells_;
    for (size_t s0 = 0; s0 < N; ++s0) {
        if (comp[s0] >= 0 || h[s0] < open[s0] || filled[s0] - h[s0] <= eps) continue;
        const int id = static_cast<int>(s0);
        cells.clear();
        stack.push_back(id);
        comp[s0] = id;
        bool border = false;
        int pit = id;
        float rainSum = 0.0f;
        while (!stack.empty()) {
            const int k = stack.back();
            stack.pop_back();
            cells.push_back(k);
            if (h[k] < h[pit]) pit = k;
            rainSum += rain[k];
            const int i = k % n, j = k / n;
            if (i <= 1 || j <= 1 || i >= n - 2 || j >= n - 2) border = true;
            for (int d = 0; d < 8; ++d) {
                const int ni = i + DX[d], nj = j + DZ[d];
                if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
                const int nk = ni + nj * n;
                if (comp[nk] >= 0 || h[nk] < open[nk] || filled[nk] - h[nk] <= eps) continue;
                comp[nk] = id;
                stack.push_back(nk);
            }
        }
        const int pi = pit % n, pj = pit / n;
        if (pi < c0 || pi >= c1 || pj < c0 || pj >= c1) continue; // another tile's lake
        ++basins;
        if (border) {
            ++cut;
            continue;
        }
        float level = filled[pit];
        for (int k : cells) level = std::max(level, filled[k]);
        const float depth = level - h[pit];
        const float areaKm2 = static_cast<float>(cells.size()) * cellKm2;
        if (areaKm2 < minArea_) {
            ++small; // the fine hydrology handles it (fits into its tiles)
            continue;
        }
        // Which basins hold water: by chance (deep basins more often), if compact - long, thin basins are flooded
        // valley floors, which a river drains - and moist enough.
        vec2 c(0.0f);
        for (int k : cells) c += vec2(static_cast<float>(k % n), static_cast<float>(k / n));
        c /= static_cast<float>(cells.size());
        float r2 = 0.0f;
        for (int k : cells) {
            const vec2 d = vec2(static_cast<float>(k % n), static_cast<float>(k / n)) - c;
            r2 = std::max(r2, glm::dot(d, d));
        }
        const float compact = static_cast<float>(cells.size()) / (3.14159f * std::max(r2, 1.0f));
        const u64 hh = hash2(static_cast<i64>(pi) + t->x0 / cellVox_, static_cast<i64>(pj) + t->z0 / cellVox_, 0x1A4E);
        // Water style of the landscape at the lowest cell (D-G26): lake districts keep most basins, karst almost none.
        const WaterStyle st = style_ ? style_(static_cast<double>(t->x0 + static_cast<i64>(pi) * cellVox_),
                                              static_cast<double>(t->z0 + static_cast<i64>(pj) * cellVox_))
                                     : WaterStyle{};
        const bool moist = rainSum >= minRain_ * st.minRain * static_cast<float>(cells.size());
        const float chance = std::min((depth >= deepDepth_ ? keepDeep_ : keep_) * st.lakes, 0.95f);
        const bool keep = moist && depth >= minDepth_ && compact >= minCompact_ * st.compact && hashToFloat(hh) < chance;
        if (!moist) ++dry;
        if (!keep) {
            // Drain: the rim gets a notch of at most carveMax; what lies deeper silts up (a flat basin floor, a hair
            // below the new spill level, wet ground for the fine hydrology). The notch runs from the lowest cell
            // along the drainage out of the basin, gently falling once outside, until the ground lies below it (or
            // the water reaches another basin, which drains itself).
            const float lv0 = level - std::min(depth, carveMax_ * (1.0f - std::clamp(st.silt, 0.0f, 1.0f)));
            if (t->carve.empty()) t->carve.assign(N, 0.0f), t->fill.assign(N, 0.0f);
            for (int k : cells)
                if (h[k] < lv0) t->fill[k] = std::max(t->fill[k], 0.95f * (lv0 - h[k]));
            float lv = lv0;
            const float fall = carveSlope_ * cellVox_;
            bool left = false; // the path has left this basin
            for (int k = recv[pit], steps = 0; k >= 0 && steps < 400; k = recv[k], ++steps) {
                left = left || comp[k] != id;
                if (left) {
                    lv = std::max(lv - fall, std::min(lv, sea_)); // across low coastal plains a notch ends at the sea, not below it (D-G47)
                    if (h[k] < lv || (filled[k] - h[k] > eps && comp[k] != id)) break;
                }
                if (h[k] > lv) {
                    t->carve[k] = std::min(t->carve[k], lv - h[k]);
                    const int i = k % n, j = k / n;
                    for (int d = 0; d < 4; ++d) { // a valley, not a slot
                        const int ni = i + DX[d], nj = j + DZ[d];
                        if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
                        const int q = ni + nj * n;
                        if (h[q] > lv) t->carve[q] = std::min(t->carve[q], 0.5f * (lv - h[q]));
                    }
                }
                if (recv[k] < 0) break;
            }
            ++drained;
            continue;
        }
        // Very deep basins hold water only up to maxDepth above their lowest cell: the water no longer spills over.
        const bool capped = depth > maxDepth_;
        if (capped) {
            level = h[pit] + maxDepth_;
            std::vector<int> sub{pit}, st{pit};
            std::vector<u8>& seen = inLake; // reuse as visited marker, cleared below
            seen[pit] = 2;
            while (!st.empty()) {
                const int k = st.back();
                st.pop_back();
                const int i = k % n, j = k / n;
                for (int d = 0; d < 8; ++d) {
                    const int ni = i + DX[d], nj = j + DZ[d];
                    if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
                    const int nk = ni + nj * n;
                    if (seen[nk] || comp[nk] != id || h[nk] >= level) continue;
                    seen[nk] = 2;
                    sub.push_back(nk);
                    st.push_back(nk);
                }
            }
            for (int k : sub) seen[k] = 0;
            cells.swap(sub);
        }
        Lake lake;
        lake.level = level;
        lake.maxDepth = level - h[pit];
        lake.pit = vec2(static_cast<float>(t->x0 + static_cast<i64>(pi) * cellVox_), static_cast<float>(t->z0 + static_cast<i64>(pj) * cellVox_));
        int water = 0;
        vec2 lo(1e30f), hi(-1e30f);
        for (int k : cells) {
            if (h[k] >= level) continue;
            inLake[k] = 1;
            t->level[k] = level;
            ++water;
            const vec2 p(static_cast<float>(t->x0 + static_cast<i64>(k % n) * cellVox_), static_cast<float>(t->z0 + static_cast<i64>(k / n) * cellVox_));
            lo = glm::min(lo, p), hi = glm::max(hi, p);
        }
        lake.areaKm2 = static_cast<float>(water) * cellKm2;
        lake.boxMin = lo - static_cast<float>(cellVox_), lake.boxMax = hi + static_cast<float>(cellVox_);
        // Outlet: follow the drainage from the lowest cell out of the lake, then a few cells down the outflow.
        auto cellP = [&](int k) {
            return vec2(static_cast<float>(t->x0 + static_cast<i64>(k % n) * cellVox_), static_cast<float>(t->z0 + static_cast<i64>(k / n) * cellVox_));
        };
        if (!capped) {
            int k = pit, last = pit;
            while (k >= 0 && inLake[k]) last = k, k = recv[k];
            if (k >= 0) {
                lake.catchment = area[k];
                lake.outflow.push_back(cellP(last));
                lake.outflow.push_back(cellP(k));
                for (int s = 0; s < 2 && recv[k] >= 0; ++s) k = recv[k], lake.outflow.push_back(cellP(k));
                lake.outlet = cellP(k);
            }
        }
        t->lakes.push_back(lake);
    }
    // Lake zones: chamfer distance (cells) to the nearest lake cell; cells within reach get that lake's level.
    {
        const float cap = reach_ + 1.5f;
        std::vector<float> d(N, cap);
        for (size_t k = 0; k < N; ++k)
            if (inLake[k]) d[k] = 0.0f;
        constexpr float D1 = 1.0f, D2 = 1.41421356f;
        auto relax = [&](int k, int i, int j, int di, int dj, float c) {
            const int ni = i + di, nj = j + dj;
            if (ni < 0 || nj < 0 || ni >= n || nj >= n) return;
            const int q = ni + nj * n;
            if (t->level[q] != NONE && d[q] + c < d[k]) d[k] = d[q] + c, t->level[k] = t->level[q];
        };
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const int k = i + j * n;
                relax(k, i, j, -1, 0, D1), relax(k, i, j, 0, -1, D1), relax(k, i, j, -1, -1, D2), relax(k, i, j, 1, -1, D2);
            }
        for (int j = n - 1; j >= 0; --j)
            for (int i = n - 1; i >= 0; --i) {
                const int k = i + j * n;
                relax(k, i, j, 1, 0, D1), relax(k, i, j, 0, 1, D1), relax(k, i, j, 1, 1, D2), relax(k, i, j, -1, 1, D2);
            }
        for (size_t k = 0; k < N; ++k)
            if (d[k] > reach_) t->level[k] = NONE;
    }
    // Statistics: size classes of the kept lakes.
    int cls[5] = {0, 0, 0, 0, 0}; // < 1, < 5, < 25, < 100, >= 100 km^2
    for (const Lake& l : t->lakes) cls[l.areaKm2 < 1 ? 0 : l.areaKm2 < 5 ? 1 : l.areaKm2 < 25 ? 2 : l.areaKm2 < 100 ? 3 : 4]++;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    log::info("Regional water tile ({}, {}): {} basins, {} cut by the border, {} small/shallow/thin, {} dry, {} drained, {} lakes "
              "(<1 km2 {}, <5 {}, <25 {}, <100 {}, larger {}); {:.0f} ms ({:.0f} ms terrain)",
              tx, tz, basins, cut, small, dry, drained, t->lakes.size(), cls[0], cls[1], cls[2], cls[3], cls[4], ms, msBase);
    return t;
}

std::vector<std::shared_ptr<const RegionalWater::Tile>> RegionalWater::tilesFor(double x0, double z0, double x1, double z1) const {
    // A tile's grid reaches marginCells_ beyond its core; a box can need the tiles whose extended grid touches it.
    // Lakes are owned by one tile, so all tiles whose grid can hold a lake reaching the box are asked.
    const double tileVox = static_cast<double>(coreCells_) * cellVox_;
    const double m = static_cast<double>(marginCells_) * cellVox_;
    std::vector<std::shared_ptr<const Tile>> out;
    // First those nobody has begun: several threads that need the same tiles share the work instead of waiting for each other (D-G60).
    for (const bool all : {false, true})
        for (i64 tz = static_cast<i64>(std::floor((z0 - m) / tileVox)); tz <= static_cast<i64>(std::floor((z1 + m) / tileVox)); ++tz)
            for (i64 tx = static_cast<i64>(std::floor((x0 - m) / tileVox)); tx <= static_cast<i64>(std::floor((x1 + m) / tileVox)); ++tx) {
                if (all) out.push_back(tile(tx, tz));
                else if (!begun(tx, tz)) tile(tx, tz);
            }
    return out;
}

float RegionalWater::levelIn(const Tile& t, double x, double z, int cellVox) {
    const double gx = (x - static_cast<double>(t.x0)) / cellVox, gz = (z - static_cast<double>(t.z0)) / cellVox;
    if (gx < 0.0 || gz < 0.0 || gx > t.n - 1 || gz > t.n - 1) return NONE;
    const int i = std::min(static_cast<int>(gx), t.n - 2), j = std::min(static_cast<int>(gz), t.n - 2);
    const float fx = static_cast<float>(gx - i), fz = static_cast<float>(gz - j);
    const int k = i + j * t.n;
    const float l[4] = {t.level[k], t.level[k + 1], t.level[k + t.n], t.level[k + t.n + 1]};
    const float w[4] = {(1 - fx) * (1 - fz), fx * (1 - fz), (1 - fx) * fz, fx * fz};
    // Inside the zone where the defined corners outweigh the others; the level is the highest of them (one lake).
    float inside = 0.0f, level = NONE;
    for (int q = 0; q < 4; ++q)
        if (l[q] != NONE) inside += w[q], level = std::max(level, l[q]);
    return inside >= 0.5f ? level : NONE;
}

void RegionalWater::lakeGrid(float* out, i64 x0, i64 z0, int n, int step) const {
    const size_t N = static_cast<size_t>(n) * n;
    std::fill(out, out + N, NONE);
    if (!enabled_) return;
    const auto ts = tilesFor(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + static_cast<i64>(n - 1) * step),
                           static_cast<double>(z0 + static_cast<i64>(n - 1) * step));
    const int c = static_cast<int>(ts.size());
    for (int q = 0; q < c; ++q) {
        const Tile& t = *ts[q];
        if (t.lakes.empty()) continue;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const float l = levelIn(t, static_cast<double>(x0 + static_cast<i64>(i) * step), static_cast<double>(z0 + static_cast<i64>(j) * step), cellVox_);
                float& o = out[i + static_cast<size_t>(j) * n];
                o = std::max(o, l);
            }
    }
}

void RegionalWater::carveGrid(float* out, i64 x0, i64 z0, int n, int step) const {
    const size_t N = static_cast<size_t>(n) * n;
    std::fill(out, out + N, 0.0f);
    if (!enabled_) return;
    std::vector<float> lower(N, 0.0f), raise(N, 0.0f);
    const auto ts = tilesFor(static_cast<double>(x0), static_cast<double>(z0), static_cast<double>(x0 + static_cast<i64>(n - 1) * step),
                           static_cast<double>(z0 + static_cast<i64>(n - 1) * step));
    const int c = static_cast<int>(ts.size());
    for (int q = 0; q < c; ++q) {
        const Tile& t = *ts[q];
        if (t.carve.empty()) continue;
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const double gx = (static_cast<double>(x0 + static_cast<i64>(i) * step) - static_cast<double>(t.x0)) / cellVox_;
                const double gz = (static_cast<double>(z0 + static_cast<i64>(j) * step) - static_cast<double>(t.z0)) / cellVox_;
                if (gx < 0.0 || gz < 0.0 || gx > t.n - 1 || gz > t.n - 1) continue;
                const int ci = std::min(static_cast<int>(gx), t.n - 2), cj = std::min(static_cast<int>(gz), t.n - 2);
                const float fx = static_cast<float>(gx - ci), fz = static_cast<float>(gz - cj);
                const int k = ci + cj * t.n;
                auto bl = [&](const std::vector<float>& v) {
                    return glm::mix(glm::mix(v[k], v[k + 1], fx), glm::mix(v[k + t.n], v[k + t.n + 1], fx), fz);
                };
                lower[i + static_cast<size_t>(j) * n] = std::min(lower[i + static_cast<size_t>(j) * n], bl(t.carve));
                raise[i + static_cast<size_t>(j) * n] = std::max(raise[i + static_cast<size_t>(j) * n], bl(t.fill));
            }
    }
    for (size_t q = 0; q < N; ++q) out[q] = lower[q] + raise[q];
}

float RegionalWater::lakeLevel(double x, double z) const {
    if (!enabled_) return NONE;
    const auto ts = tilesFor(x, z, x, z);
    const int c = static_cast<int>(ts.size());
    float l = NONE;
    for (int q = 0; q < c; ++q) l = std::max(l, levelIn(*ts[q], x, z, cellVox_));
    return l;
}

void RegionalWater::lakesNear(double x0, double z0, double x1, double z1, std::vector<Lake>& out) const {
    if (!enabled_) return;
    const auto ts = tilesFor(x0, z0, x1, z1);
    const int c = static_cast<int>(ts.size());
    for (int q = 0; q < c; ++q)
        for (const Lake& l : ts[q]->lakes)
            if (l.boxMax.x >= x0 && l.boxMin.x <= x1 && l.boxMax.y >= z0 && l.boxMin.y <= z1) out.push_back(l);
}

} // namespace vox
