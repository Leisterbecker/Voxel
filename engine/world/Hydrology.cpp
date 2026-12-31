#include "world/Hydrology.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <nlohmann/json.hpp>
#include <atomic>
#include <queue>

namespace vox {

namespace {

constexpr float NONE = -1e30f;
constexpr int DX[8] = {1, -1, 0, 0, 1, 1, -1, -1};
constexpr int DZ[8] = {0, 0, 1, -1, 1, -1, 1, -1};

u64 tileKey(i64 tx, i64 tz) { return (static_cast<u64>(tx) << 32) ^ (static_cast<u64>(tz) & 0xFFFFFFFFull); }

float smooth01(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct Node {
    vec2 p;
    float water, area;
};

// Chaikin corner cutting, endpoints kept.
std::vector<Node> chaikin(const std::vector<Node>& in) {
    if (in.size() < 3) return in;
    std::vector<Node> out;
    out.reserve(in.size() * 2);
    out.push_back(in.front());
    auto mix = [](const Node& a, const Node& b, float t) {
        return Node{glm::mix(a.p, b.p, t), glm::mix(a.water, b.water, t), glm::mix(a.area, b.area, t)};
    };
    for (size_t i = 0; i + 1 < in.size(); ++i) {
        out.push_back(mix(in[i], in[i + 1], 0.25f));
        out.push_back(mix(in[i], in[i + 1], 0.75f));
    }
    out.push_back(in.back());
    return out;
}

// Smooth value noise in [0, 1) (two octaves) for irregular zone borders; spacing in voxels.
float valueNoise(double x, double z, double spacing, u64 seed) {
    float sum = 0.0f, amp = 0.0f, a = 1.0f;
    for (int o = 0; o < 2; ++o, spacing *= 0.37, a *= 0.5f) {
        const double gx = x / spacing, gz = z / spacing;
        const i64 ix = static_cast<i64>(std::floor(gx)), iz = static_cast<i64>(std::floor(gz));
        const float fx = smooth01(0.0f, 1.0f, static_cast<float>(gx - ix)), fz = smooth01(0.0f, 1.0f, static_cast<float>(gz - iz));
        auto v = [&](i64 i, i64 k) { return hashToFloat(hash2(i, k, seed + o)); };
        sum += a * glm::mix(glm::mix(v(ix, iz), v(ix + 1, iz), fx), glm::mix(v(ix, iz + 1), v(ix + 1, iz + 1), fx), fz);
        amp += a;
    }
    return sum / amp;
}

} // namespace

void hydro::priorityFlood(const std::vector<float>& h, int n, float sea, std::vector<float>& filled, std::vector<int>& recv,
                          std::vector<int>& order, const float* outlet, const u64* cellHash) {
    const size_t N = static_cast<size_t>(n) * n;
    filled.assign(N, 0.0f);
    recv.assign(N, -1);
    order.clear();
    order.reserve(N);
    std::vector<u8> done(N, 0);
    struct Item {
        float h, way; // filled height; random length of the way across level ground
        int k;
        bool operator>(const Item& o) const { return h != o.h ? h > o.h : way != o.way ? way > o.way : k > o.k; }
    };
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const int k = i + j * n;
            if (i == 0 || j == 0 || i == n - 1 || j == n - 1 || h[k] < (outlet ? outlet[k] : sea)) {
                filled[k] = h[k];
                done[k] = 1;
                pq.push({h[k], 0.0f, k});
            }
        }
    const float EPS = cellHash ? 0.0f : 1e-3f;
    while (!pq.empty()) {
        const auto [hc, way, k] = pq.top();
        pq.pop();
        order.push_back(k);
        const int i = k % n, j = k / n;
        for (int d = 0; d < 8; ++d) {
            const int ni = i + DX[d], nj = j + DZ[d];
            if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
            const int nk = ni + nj * n;
            if (done[nk]) continue;
            done[nk] = 1;
            filled[nk] = std::max(h[nk], hc + EPS);
            recv[nk] = k;
            float w = 0.0f;
            if (cellHash && filled[nk] == hc) {
                const float u = static_cast<float>(cellHash[nk] >> 48) / 65535.0f; // few slow cells: winding ways
                w = way + 0.05f + 4.0f * u * u * u * u;
            }
            pq.push({filled[nk], w, nk});
        }
    }
}

Hydrology::Hydrology(const nlohmann::json& cfg, float voxelSize, float seaLevelVox, BaseFn base, BaseFn regionalBase,
                     WaterStyleFn style, RiverLevelFn rivers, MarshFn marsh)
    : voxelSize_(voxelSize), sea_(seaLevelVox), base_(std::move(base)), style_(std::move(style)), marsh_(std::move(marsh)), rivers_(std::move(rivers)) {
    if (regionalBase && cfg.contains("regional") && cfg["regional"].value("enabled", false) && cfg.value("enabled", false))
        regional_ = std::make_unique<RegionalWater>(cfg["regional"], voxelSize, seaLevelVox, std::move(regionalBase), style_, rivers_);
    static std::atomic<u64> instances{0};
    instanceId_ = ++instances;
    enabled_ = cfg.value("enabled", false);
    const float toVox = 1.0f / voxelSize;
    cellVox_ = std::max(1, static_cast<int>(std::lround(cfg.value("cellSize", 8.0f) * toVox)));
    coreCells_ = static_cast<int>(cfg.value("tileSize", 2048.0f) * toVox / cellVox_);
    marginCells_ = static_cast<int>(cfg.value("margin", 768.0f) * toVox / cellVox_);
    erosionIters_ = cfg.value("erosionIterations", 8);
    erosionK_ = cfg.value("erosionK", 0.12f);
    erosionM_ = cfg.value("erosionM", 0.5f);
    if (cfg.contains("valleys")) {
        const auto& v = cfg["valleys"];
        routeJitter_ = v.value("jitter", 0.0f);
        rillFlow_ = std::pow(v.value("rillArea", 0.0f) * 1e4f / ((cellVox_ * voxelSize) * (cellVox_ * voxelSize)), erosionM_);
        talus_ = v.value("talus", 0.0f);
        maxCut_ = v.value("maxCut", 0.0f) * toVox;
    }
    rainMountain_ = cfg.value("rainMountain", 2.0f);
    rainHeight_ = cfg.value("rainHeight", 80.0f) * toVox;
    // Catchment thresholds in km^2 -> cells (rain-weighted).
    const float cellKm2 = (cellVox_ * voxelSize) * (cellVox_ * voxelSize) / 1e6f;
    streamArea_ = cfg.value("streamArea", 0.15f) / cellKm2;
    riverArea_ = cfg.value("riverArea", 6.0f) / cellKm2;
    minWidth_ = cfg.value("minWidth", 1.0f) * toVox;
    maxWidth_ = cfg.value("maxWidth", 16.0f) * toVox;
    minDepth_ = cfg.value("minDepth", 0.3f) * toVox;
    maxDepth_ = cfg.value("maxDepth", 2.5f) * toVox;
    bankWidth_ = cfg.value("bankWidth", 4.0f) * toVox;
    bankHeight_ = cfg.value("bankHeight", 0.4f) * toVox;
    lakeMinDepth_ = cfg.value("lakeMinDepth", 0.3f) * toVox;
    breachDepth_ = cfg.value("breachDepth", 0.0f) * toVox;
    breachLength_ = cfg.value("breachLength", 400.0f) * toVox;
    lakeMinRain_ = cfg.value("lakeMinRain", 0.0f);
    bankSlope_ = cfg.value("bankSlope", 1.0f);
    bankMax_ = cfg.value("bankMax", 20.0f) * toVox;
    if (cfg.contains("waterfalls") && cfg["waterfalls"].value("enabled", true)) {
        const auto& f = cfg["waterfalls"];
        fallsOn_ = true;
        fallSlope_ = f.value("slope", 0.2f);
        fallChance_ = f.value("chance", 1.0f);
        fallHeight_ = vec2(f.at("height")[0].get<float>(), f.at("height")[1].get<float>()) * toVox;
        plungeDepth_ = f.value("plungeDepth", 1.5f) * toVox;
        plungeLength_ = f.value("plungeLength", 8.0f) * toVox;
        plungeWiden_ = f.value("plungeWiden", 0.6f);
        curtainFoam_ = f.value("foam", 3.0f) * toVox;
    }
    if (cfg.contains("springs") && cfg["springs"].value("enabled", true)) {
        const auto& sp = cfg["springs"];
        springsOn_ = true;
        springChance_ = sp.value("chance", 0.3f);
        springRise_ = sp.value("rise", 6.0f) * toVox;
        springProbe_ = sp.value("probe", 24.0f) * toVox;
        springRim_ = sp.value("rim", 1.5f) * toVox;
        springRadius_ = vec2(sp.at("radius")[0].get<float>(), sp.at("radius")[1].get<float>()) * toVox;
        springDepth_ = vec2(sp.at("depth")[0].get<float>(), sp.at("depth")[1].get<float>()) * toVox;
    }
    const float cellArea = (cellVox_ * voxelSize) * (cellVox_ * voxelSize);
    if (cfg.contains("shores")) {
        const auto& s = cfg["shores"];
        minIsland_ = static_cast<int>(s.value("minIsland", 0.0f) / cellArea);
        minPond_ = static_cast<int>(s.value("minPond", 0.0f) / cellArea);
        shoalDepth_ = s.value("shoalDepth", 0.5f) * toVox;
        shoreBand_ = s.value("band", 0.0f) * toVox;
        shoreDamp_ = s.value("damp", 0.8f);
    }
    if (cfg.contains("bogs")) {
        const auto& b = cfg["bogs"];
        bogScale_ = b.value("scale", 0.0f) * toVox;
        bogRadius_ = std::max(1, static_cast<int>(b.value("radius", 100.0f) * toVox / cellVox_));
        bogSlope_ = vec2(b.at("slope")[0].get<float>(), b.at("slope")[1].get<float>());
    }
    if (cfg.contains("floodplain")) {
        const auto& f = cfg["floodplain"];
        floodArea_ = f.value("area", 0.0f) / cellKm2;
        floodWidth_ = vec2(f.at("width")[0].get<float>(), f.at("width")[1].get<float>()) * toVox;
        floodHeight_ = f.value("height", 0.7f) * toVox;
        floodRise_ = vec2(f.at("rise")[0].get<float>(), f.at("rise")[1].get<float>()) * toVox;
        floodSlope_ = f.value("maxSlope", 0.01f);
        oxbowChance_ = f.value("oxbowChance", 0.0f);
        oxbowRadius_ = vec2(f.at("oxbowRadius")[0].get<float>(), f.at("oxbowRadius")[1].get<float>()) * toVox;
    }
    if (cfg.contains("gorges") && cfg["gorges"].value("enabled", true)) {
        const auto& g = cfg["gorges"];
        gorgeDepth_ = vec2(g.at("depth")[0].get<float>(), g.at("depth")[1].get<float>()) * toVox;
        gorgeBand_ = g.value("band", 20.0f) * toVox;
        gorgeMaxHalfWidth_ = g.value("maxWidth", 10.0f) * 0.5f * toVox;
        gorgeWall_ = g.value("wall", 1.0f) * toVox;
    }
    lakeDepth_ = cfg.value("lakeDepth", 4.0f) * toVox;
    lakeArea_ = cfg.value("lakeArea", 0.01f) * 1e6f / ((cellVox_ * voxelSize) * (cellVox_ * voxelSize)); // km^2 -> cells
    pondDepth_ = cfg.value("pondDepth", 1.2f) * toVox;
    pondChance_ = cfg.value("pondChance", 0.25f);
    meander_ = cfg.value("meander", 0.35f);
    const float cellM = cellVox_ * voxelSize;
    lakeReach_ = cfg.value("lakeReach", 16.0f) / cellM;
    lakeCap_ = lakeReach_ + 3.0f;
    shoreSlope_ = cfg.value("shoreSlope", 0.6f);
    if (cfg.contains("gameTrails")) {
        const auto& gt = cfg["gameTrails"];
        trailsOn_ = gt.value("enabled", true);
        trailSpacing_ = std::max(1, static_cast<int>(std::lround(gt.value("spacing", 64.0f) * toVox / cellVox_)));
        trailChance_ = gt.value("chance", 0.5f);
        trailMaxLen_ = std::max(2, static_cast<int>(gt.value("maxLength", 400.0f) * toVox / cellVox_));
        trailMaxSlope_ = gt.value("maxSlope", 0.5f);
        trailW0_ = gt.value("width", nlohmann::json::array({0.25, 0.5}))[0].get<float>() * toVox;
        trailW1_ = gt.value("width", nlohmann::json::array({0.25, 0.5}))[1].get<float>() * toVox;
        trailReach_ = std::min(static_cast<float>(trailMaxLen_) * cellVox_ * 1.5f, 0.45f * coreCells_ * cellVox_);
    }
    waterCap_ = std::min(15.0f, cfg.value("waterReach", 96.0f) / cellM);
    seamBlend_ = std::min(cfg.value("seamBlend", 64.0f) * toVox, 0.25f * coreCells_ * cellVox_);
}

Hydrology::~Hydrology() = default;

std::shared_ptr<const Hydrology::Tile> Hydrology::cachedTile(i64 tx, i64 tz) const {
    struct Entry {
        u64 owner = 0, key = 0;
        std::shared_ptr<const Tile> tile;
    };
    thread_local Entry cache[8];
    thread_local int next = 0;
    const u64 key = tileKey(tx, tz);
    for (Entry& e : cache)
        if (e.owner == instanceId_ && e.key == key && e.tile) return e.tile;
    Entry& e = cache[next];
    next = (next + 1) & 7;
    e.owner = instanceId_, e.key = key, e.tile = tile(tx, tz);
    return e.tile;
}

Hydrology::Stats Hydrology::stats() const {
    std::lock_guard lock(mutex_);
    return stats_;
}

std::shared_ptr<const Hydrology::Tile> Hydrology::tile(i64 tx, i64 tz) const {
    const u64 key = tileKey(tx, tz);
    std::promise<std::shared_ptr<const Tile>> promise;
    std::shared_future<std::shared_ptr<const Tile>> fut;
    bool build = false;
    {
        std::lock_guard lock(mutex_);
        auto it = tiles_.find(key);
        if (it != tiles_.end()) {
            fut = it->second;
            lru_.erase(std::find(lru_.begin(), lru_.end(), key)); // most recently used at the back
            lru_.push_back(key);
        } else {
            fut = promise.get_future().share();
            tiles_.emplace(key, fut);
            lru_.push_back(key);
            build = true;
            // Keep memory bounded (~4 MB per tile). The coarsest level alone can touch 5 x 5 tiles plus their
            // neighbours for trails; fewer than that and every pass over the world builds them again. Twice as many since jumps
            // work out the target while the place one leaves goes on (D-G61): with 48 both kept pushing each other out.
            while (lru_.size() > 80) {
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
        log::info("Hydrology tile ({}, {}) built in {:.0f} ms", tx, tz, ms);
    }
    return fut.get();
}

// From a place to a tile along x or z, the larger one.
static double tileGap(i64 tx, i64 tz, double size, double x, double z) {
    auto gap = [&](i64 t, double v) { return std::max({0.0, static_cast<double>(t) * size - v, v - static_cast<double>(t + 1) * size}); };
    return std::max(gap(tx, x), gap(tz, z));
}

bool Hydrology::touches(const TileRef& t, double x, double z, double radius) const { return tileGap(t.x, t.z, static_cast<double>(coreCells_) * cellVox_, x, z) <= radius; }

std::vector<Hydrology::TileRef> Hydrology::unbuiltTiles(double x, double z, double radius) const {
    std::vector<TileRef> out;
    if (!enabled_) return out;
    const double size = static_cast<double>(coreCells_) * cellVox_;
    auto index = [&](double v) { return static_cast<i64>(std::floor(v / size)); };
    {
        std::lock_guard lock(mutex_);
        for (i64 tz = index(z - radius); tz <= index(z + radius); ++tz)
            for (i64 tx = index(x - radius); tx <= index(x + radius); ++tx)
                if (!tiles_.contains(tileKey(tx, tz))) out.push_back({tx, tz, tileGap(tx, tz, size, x, z)});
    }
    std::sort(out.begin(), out.end(), [](const TileRef& a, const TileRef& b) { return a.distance < b.distance; });
    return out;
}

std::shared_ptr<Hydrology::Tile> Hydrology::buildTile(i64 tx, i64 tz) const {
    auto t = std::make_shared<Tile>();
    const i64 tileVox = static_cast<i64>(coreCells_) * cellVox_;
    const int n = coreCells_ + 2 * marginCells_ + 1;
    t->n = n;
    t->x0 = tx * tileVox - static_cast<i64>(marginCells_) * cellVox_;
    t->z0 = tz * tileVox - static_cast<i64>(marginCells_) * cellVox_;
    const size_t N = static_cast<size_t>(n) * n;

    std::vector<float> h0(N), datum(N, 0.0f), rainF(N, 1.0f);
    base_(h0.data(), datum.data(), rainF.data(), t->x0, t->z0, n, cellVox_);
    std::vector<float> h = h0;

    // Regional lakes (D-G25): cells below the level of a large lake are outlets like the sea; rivers end in them.
    // `outlet` is the level below which a cell is open water that drains the land (sea level elsewhere).
    std::vector<float> outlet(N, sea_), regional, inflow;
    struct Outflow {
        std::vector<vec2> path; // lake shore .. inflow cell (voxels)
        float level, area;      // lake level (voxels), catchment (cells)
        int cell;               // inflow cell
    };
    std::vector<Outflow> outflows;
    const float* outletPtr = nullptr;
    if (regional_ && regional_->enabled()) {
        regional.resize(N);
        regional_->lakeGrid(regional.data(), t->x0, t->z0, n, cellVox_);
        // Notches of large basins the regional map drained (lowered terrain, part of this tile's delta).
        std::vector<float> carve(N);
        regional_->carveGrid(carve.data(), t->x0, t->z0, n, cellVox_);
        for (size_t k = 0; k < N; ++k) h[k] += carve[k];
        for (size_t k = 0; k < N; ++k) outlet[k] = std::max(sea_, regional[k]);
        outletPtr = outlet.data();
        // The outflowing river carries the water of the lake's whole catchment, most of it from beyond this tile.
        std::vector<RegionalWater::Lake> lakes;
        const double x1 = static_cast<double>(t->x0 + static_cast<i64>(n - 1) * cellVox_);
        const double z1 = static_cast<double>(t->z0 + static_cast<i64>(n - 1) * cellVox_);
        regional_->lakesNear(static_cast<double>(t->x0), static_cast<double>(t->z0), x1, z1, lakes);
        const float cellKm2 = (cellVox_ * voxelSize_) * (cellVox_ * voxelSize_) / 1e6f;
        for (const RegionalWater::Lake& l : lakes) {
            if (l.catchment <= 0.0f) continue;
            const int i = static_cast<int>(std::lround((l.outlet.x - static_cast<float>(t->x0)) / cellVox_));
            const int j = static_cast<int>(std::lround((l.outlet.y - static_cast<float>(t->z0)) / cellVox_));
            if (i < 1 || j < 1 || i >= n - 1 || j >= n - 1) continue;
            const int k = i + j * n;
            if (h[k] < outlet[k]) continue;
            if (inflow.empty()) inflow.assign(N, 0.0f);
            inflow[k] += l.catchment / cellKm2;
            outflows.push_back({l.outflow, l.level, l.catchment / cellKm2, k});
        }
    }

    std::vector<float> great(N); // great rivers (D-G47): outlets as well, their beds and banks are part of the terrain
    if (!rivers_ || !rivers_(great.data(), t->x0, t->z0, n, cellVox_)) great.clear();
    if (!great.empty()) {
        for (size_t k = 0; k < N; ++k) outlet[k] = std::max(outlet[k], great[k]);
        outletPtr = outlet.data();
    }

    // Water style of the landscape (D-G26) on a grid every 8 cells (world-aligned, so neighbouring tiles agree),
    // bilinear in between. Without a style function every factor is exactly 1.
    constexpr int SS = 8;
    const int sm = (n - 1) / SS + 2;
    std::vector<WaterStyle> sgrid;
    if (style_) {
        sgrid.resize(static_cast<size_t>(sm) * sm);
        for (int j = 0; j < sm; ++j)
            for (int i = 0; i < sm; ++i)
                sgrid[i + static_cast<size_t>(j) * sm] =
                    style_(static_cast<double>(t->x0 + static_cast<i64>(i) * SS * cellVox_), static_cast<double>(t->z0 + static_cast<i64>(j) * SS * cellVox_));
    }
    auto styleAt = [&](int k) -> WaterStyle {
        if (sgrid.empty()) return WaterStyle{};
        const int ci = k % n, cj = k / n;
        const int i = ci / SS, j = cj / SS;
        const float fx = static_cast<float>(ci - i * SS) / SS, fz = static_cast<float>(cj - j * SS) / SS;
        const WaterStyle &a = sgrid[i + static_cast<size_t>(j) * sm], &b = sgrid[i + 1 + static_cast<size_t>(j) * sm];
        const WaterStyle &c = sgrid[i + static_cast<size_t>(j + 1) * sm], &d = sgrid[i + 1 + static_cast<size_t>(j + 1) * sm];
        auto bl = [&](float WaterStyle::*f) {
            const float u = a.*f + (b.*f - a.*f) * fx, v = c.*f + (d.*f - c.*f) * fx; // exact where the corners agree
            return u + (v - u) * fz;
        };
        WaterStyle s;
        s.lakes = bl(&WaterStyle::lakes), s.compact = bl(&WaterStyle::compact), s.breach = bl(&WaterStyle::breach);
        s.ponds = bl(&WaterStyle::ponds), s.streams = bl(&WaterStyle::streams), s.springs = bl(&WaterStyle::springs);
        s.wet = bl(&WaterStyle::wet), s.silt = bl(&WaterStyle::silt), s.fen = bl(&WaterStyle::fen);
        s.erosion = bl(&WaterStyle::erosion), s.talus = bl(&WaterStyle::talus);
        s.minRain = bl(&WaterStyle::minRain), s.bog = bl(&WaterStyle::bog), s.flood = bl(&WaterStyle::flood);
        return s;
    };

    // Shallow shores (D-G28): the hills of the fine terrain cut the level of a regional lake into specks where the lake
    // is flat. Tiny islands go just below the surface (reeds grow there), tiny ponds beside the lake silt up.
    std::vector<u8> marsh; // 0..255 extra wetness of moors and silted shores
    auto addMarsh = [&](int k, float v) {
        if (marsh.empty()) marsh.assign(N, 0);
        marsh[k] = std::max(marsh[k], static_cast<u8>(std::clamp(v, 0.0f, 1.0f) * 255.0f));
    };
    std::vector<float> fen; // 0..1, empty = none in reach
    if (marsh_) {
        fen.resize(N);
        if (!marsh_(fen.data(), h0.data(), t->x0, t->z0, n, cellVox_)) fen.clear();
        for (size_t k = 0; k < fen.size(); ++k)
            if (fen[k] > 0.0f) addMarsh(static_cast<int>(k), fen[k]);
    }
    // Mean height over bogRadius_: two box blurs, rows and columns.
    auto blurred = [&](const std::vector<float>& src) {
        std::vector<float> mean = src, tmp(N);
        const int r = bogRadius_;
        for (int pass = 0; pass < 2; ++pass) { // two box blurs: rows, then columns
            for (int axis = 0; axis < 2; ++axis) {
                const int step = axis ? n : 1, line = axis ? 1 : n;
                for (int l = 0; l < n; ++l) {
                    const int b = l * line;
                    double sum = 0.0;
                    for (int q = -r; q <= r; ++q) sum += mean[b + std::clamp(q, 0, n - 1) * step];
                    for (int q = 0; q < n; ++q) {
                        tmp[b + q * step] = static_cast<float>(sum / (2 * r + 1));
                        sum += mean[b + std::min(q + r + 1, n - 1) * step] - mean[b + std::max(q - r, 0) * step];
                    }
                }
                mean.swap(tmp);
            }
        }
        return mean;
    };
    if (!regional.empty() && (minIsland_ > 0 || minPond_ > 0)) {
        // Around the shoreline the hills fade out, so the shore follows the broad shape of the basin.
        if (shoreBand_ > 0.0f && std::any_of(regional.begin(), regional.end(), [](float v) { return v != NONE; })) {
            const std::vector<float> mean = blurred(h);
            for (size_t k = 0; k < N; ++k) {
                if (regional[k] == NONE) continue;
                const float s = shoreDamp_ * (1.0f - smooth01(0.4f, 1.0f, std::abs(mean[k] - regional[k]) / shoreBand_));
                if (s > 0.0f) h[k] = glm::mix(h[k], mean[k], s);
            }
        }
        std::vector<u8> seen(N, 0);
        std::vector<int> cells, stack;
        for (size_t s0 = 0; s0 < N; ++s0) {
            if (seen[s0] || regional[s0] == NONE) continue;
            const bool water = h[s0] < regional[s0];
            bool open = false; // reaches the tile border or land outside the lake zone: not a speck
            cells.clear();
            seen[s0] = 1;
            stack.push_back(static_cast<int>(s0));
            while (!stack.empty()) {
                const int k = stack.back();
                stack.pop_back();
                cells.push_back(k);
                const int i = k % n, j = k / n;
                if (i == 0 || j == 0 || i == n - 1 || j == n - 1) {
                    open = true;
                    continue;
                }
                for (int d = 0; d < 4; ++d) {
                    const int q = (i + DX[d]) + (j + DZ[d]) * n;
                    if (regional[q] == NONE) {
                        if (!water) open = true;
                        continue;
                    }
                    if (seen[q] || (h[q] < regional[q]) != water) continue;
                    seen[q] = 1;
                    stack.push_back(q);
                }
            }
            if (open || static_cast<int>(cells.size()) >= (water ? minPond_ : minIsland_)) continue;
            for (int k : cells) {
                const double x = static_cast<double>(t->x0 + static_cast<i64>(k % n) * cellVox_), z = static_cast<double>(t->z0 + static_cast<i64>(k / n) * cellVox_);
                const float u = valueNoise(x, z, 4.0 * cellVox_, 0x5E0A);
                if (water) h[k] = regional[k] + (0.2f + 0.4f * u) / voxelSize_, addMarsh(k, 0.75f);
                else h[k] = regional[k] - shoalDepth_ * (0.4f + 1.2f * u);
            }
        }
    }
    // Moors (D-G28): where the landscape has a bog style, patches of gentle ground lose their hills (mean over bogRadius_).
    if (bogScale_ > 0.0f && std::any_of(sgrid.begin(), sgrid.end(), [](const WaterStyle& s) { return s.bog > 0.0f; })) {
        const std::vector<float> mean = blurred(h);
        for (int j = 1; j < n - 1; ++j)
            for (int i = 1; i < n - 1; ++i) {
                const int k = i + j * n;
                const float bog = styleAt(k).bog;
                if (bog <= 0.0f || mean[k] < outlet[k]) continue;
                const double x = static_cast<double>(t->x0 + static_cast<i64>(i) * cellVox_), z = static_cast<double>(t->z0 + static_cast<i64>(j) * cellVox_);
                const float u = valueNoise(x, z, bogScale_, 0xB06);
                const float t0 = 0.5f + (0.5f - bog) * 0.45f; // noise threshold for a share of about `bog`
                const float m = smooth01(t0, t0 + 0.08f, u);
                if (m <= 0.0f) continue;
                const float gx = (mean[k + 1] - mean[k - 1]) / (2.0f * cellVox_), gz = (mean[k + n] - mean[k - n]) / (2.0f * cellVox_);
                const float flat = 1.0f - smooth01(bogSlope_.x, bogSlope_.y, std::sqrt(gx * gx + gz * gz));
                const float s = m * flat;
                if (s <= 0.0f) continue;
                h[k] = glm::mix(h[k], mean[k], 0.92f * s);
                addMarsh(k, s * 0.9f);
            }
    }

    std::vector<float> filled, area(N);
    std::vector<int> recv, order;
    auto rain = [&](float hh) { return 1.0f + rainMountain_ * std::clamp((hh - sea_) / rainHeight_, 0.0f, 1.0f); };
    std::vector<u64> routeHash; // eight random bytes per cell, one per direction; the same in all tiles
    if (routeJitter_ > 0.0f) {
        routeHash.resize(N);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) routeHash[i + j * n] = hash2(t->x0 / cellVox_ + i, t->z0 / cellVox_ + j, 0x4077);
    }
    auto priorityFlood = [&](const std::vector<float>& hh, int nn, float sea, std::vector<float>& f, std::vector<int>& r,
                             std::vector<int>& o) {
        hydro::priorityFlood(hh, nn, sea, f, r, o, outletPtr, routeHash.empty() ? nullptr : routeHash.data());
        if (routeJitter_ <= 0.0f) return;
        // The flood hands every cell to its lowest neighbour, on an even slope always the diagonal one, and erosion
        // would cut straight parallel furrows (D-G30). Where water runs freely, follow the steepest way instead
        // (drop per distance), with a fixed random preference per cell and direction: rills join up into branching
        // valleys. The receiver still lies lower, so it comes earlier in `o`.
        for (int k : o) {
            if (r[k] < 0 || f[k] > hh[k]) continue;
            const int i = k % nn, j = k / nn;
            float best = 0.0f;
            for (int d = 0; d < 8; ++d) {
                const int ni = i + DX[d], nj = j + DZ[d];
                if (ni < 0 || nj < 0 || ni >= nn || nj >= nn) continue;
                const int q = ni + nj * nn;
                const float drop = (f[k] - f[q]) * (d < 4 ? 1.0f : 0.7071f);
                if (drop <= 0.0f) continue;
                const float w = 1.0f + routeJitter_ * (static_cast<float>((routeHash[k] >> (8 * d)) & 255) / 127.5f - 1.0f);
                if (drop * w > best) best = drop * w, r[k] = q;
            }
        }
    };
    auto accumulate = [&] {
        for (size_t k = 0; k < N; ++k) area[k] = rain(h[k] - datum[k]) * rainF[k];
        if (!inflow.empty())
            for (size_t k = 0; k < N; ++k) area[k] += inflow[k];
        for (auto it = order.rbegin(); it != order.rend(); ++it)
            if (recv[*it] >= 0) area[recv[*it]] += area[*it];
    };

    // Depression breaching (D-G19): on high ground no sea drains the noise terrain, so most closed basins would hold
    // lakes. A stream cuts a notch through the rim instead: from each pit (lowest first) along the drainage path out
    // of the basin, the ground is lowered to a gently falling level until the path runs below it. Basins whose notch
    // would be deeper than breachDepth or longer than breachLength keep their water (lakes, ponds) or silt up.
    // Several passes: what one pass drained is an outlet for the basins behind it in the next.
    for (int pass = 0; pass < (breachDepth_ > 0.0f ? 3 : 0); ++pass) {
        priorityFlood(h, n, sea_, filled, recv, order);
        std::vector<int> pits;
        for (int j = 1; j < n - 1; ++j)
            for (int i = 1; i < n - 1; ++i) {
                const int k = i + j * n;
                if (filled[k] - h[k] <= lakeMinDepth_ || h[k] < outlet[k]) continue;
                bool pit = true;
                for (int d = 0; d < 8 && pit; ++d) pit = h[(i + DX[d]) + (j + DZ[d]) * n] >= h[k];
                if (pit) pits.push_back(k);
            }
        std::sort(pits.begin(), pits.end(), [&](int a, int b) { return h[a] < h[b]; });
        const float fall = 0.02f / voxelSize_; // per cell along the notch
        const int maxSteps = static_cast<int>(breachLength_ / cellVox_) + 1;
        std::vector<std::pair<int, float>> path;
        for (int p : pits) {
            if (filled[p] - h[p] <= lakeMinDepth_) continue; // drained by an earlier notch? (filled is stale; check path)
            path.clear();
            float level = h[p], cut = 0.0f;
            const float breachDepth = breachDepth_ * styleAt(p).breach;
            bool ok = false;
            for (int k = recv[p], steps = 0; k >= 0 && steps < maxSteps; k = recv[k], ++steps) {
                level = std::max(level - fall, std::min(level, sea_)); // never cuts below the sea (D-G47)
                // Runs downhill from here - but only outside every basin: a notch into a lower basin that keeps its
                // water would just extend that lake along the notch, so it continues through it and over its rim.
                if (h[k] < level && filled[k] - h[k] <= lakeMinDepth_) {
                    ok = true;
                    break;
                }
                cut = std::max(cut, h[k] - level);
                if (cut > breachDepth) break;
                path.emplace_back(k, level);
                if (recv[k] < 0) {
                    ok = true; // reached an outlet (tile border)
                    break;
                }
            }
            if (!ok) continue;
            for (const auto& [k, lv] : path) {
                h[k] = std::min(h[k], lv);
                // A notch, not a slot: the four neighbours come down half way.
                const int i = k % n, j = k / n;
                for (int d = 0; d < 4; ++d) {
                    const int ni = i + DX[d], nj = j + DZ[d];
                    if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
                    float& hn = h[ni + nj * n];
                    if (hn > lv) hn = lv + 0.5f * (hn - lv);
                }
            }
        }
    }

    // Hard rock (D-G32) resists the streams and stands in steeper valley sides.
    std::vector<float> hardK, sideK;
    if (!sgrid.empty() && std::any_of(sgrid.begin(), sgrid.end(), [](const WaterStyle& s) { return s.erosion != 1.0f || s.talus != 1.0f; })) {
        hardK.resize(N), sideK.resize(N);
        for (int k = 0; k < static_cast<int>(N); ++k) {
            const WaterStyle s = styleAt(k);
            hardK[k] = s.erosion;
            // Buttresses and gullies: an even slope limit would leave smooth cones around every stream cell.
            const float v = valueNoise(static_cast<double>(t->x0 / cellVox_ + k % n), static_cast<double>(t->z0 / cellVox_ + k / n), 7.0, 0x7A15);
            sideK[k] = s.talus * (0.55f + 0.9f * v);
        }
    }
    if (!fen.empty()) { // peat grows as fast as the slow water could cut (D-G58)
        if (hardK.empty()) hardK.assign(N, 1.0f), sideK.assign(N, 1.0f);
        for (size_t k = 0; k < N; ++k) hardK[k] *= 1.0f - 0.95f * std::min(fen[k], 1.0f);
    }
    // A stream never cuts deeper than maxCut (times the rock's erosion factor, D-G32): the outflow of a lake high above a
    // valley would saw a crater into the hillside, and a neighbouring tile that does not know the lake would not.
    std::vector<float> floorH;
    if (maxCut_ > 0.0f) {
        floorH.resize(N);
        for (size_t k = 0; k < N; ++k) floorH[k] = h[k] - maxCut_ * (hardK.empty() ? 1.0f : hardK[k]);
    }
    // Stream-power erosion: h_i <- (h_i + F h_r) / (1 + F), F = K A^m / dist, processed from the outlets upwards.
    for (int it = 0; it < erosionIters_; ++it) {
        priorityFlood(h, n, sea_, filled, recv, order);
        accumulate();
        for (int k : order) {
            const int r = recv[k];
            if (r < 0 || h[k] < outlet[k] || filled[k] > h[k] + lakeMinDepth_) continue;
            const int di = std::abs(k % n - r % n) + std::abs(k / n - r / n);
            const float dist = cellVox_ * (di == 2 ? 1.4142f : 1.0f);
            const float F = erosionK_ * std::max(std::pow(area[k], erosionM_) - rillFlow_, 0.0f) * cellVox_ / dist / 8.0f * (hardK.empty() ? 1.0f : hardK[k]);
            float hn = (h[k] + F * h[r]) / (1.0f + F);
            if (!floorH.empty()) hn = std::max(hn, std::min(floorH[k], h[k]));
            h[k] = std::max(hn, std::max(h[r], std::max(outlet[k], outlet[r]) - 1.0f)); // never cut below the receiver (no new pits)
        }
    }
    // Valley sides (D-G30): the cut is one cell wide; its walls slide until they stand no steeper than talus_ (or a
    // little steeper than the hillside was before, so that a deep cut does not lower a steep slope up to its ridge). Upwards from the outlets, so one pass is enough.
    if (talus_ > 0.0f) {
        priorityFlood(h, n, sea_, filled, recv, order);
        for (int k : order) {
            if (h[k] < outlet[k]) continue;
            const int i = k % n, j = k / n;
            for (int d = 0; d < 8; ++d) {
                const int ni = i + DX[d], nj = j + DZ[d];
                if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
                const int q = ni + nj * n;
                const float rise = std::max(talus_ * (sideK.empty() ? 1.0f : sideK[q]) * cellVox_ * (d < 4 ? 1.0f : 1.4142f), 1.25f * (h0[q] - h0[k]));
                h[q] = std::min(h[q], h[k] + rise);
            }
        }
    }
    // Basins: connected regions where the flood fill stands above the terrain. Large deep ones stay lakes, some
    // small deep ones stay ponds, the rest silts up (terrain raised to just below the spill level) -> wetlands.
    priorityFlood(h, n, sea_, filled, recv, order);
    t->wet.assign(N, 0);
    std::vector<u8> keepWater(N, 0);
    {
        std::vector<int> comp(N, -1), stack;
        for (size_t s0 = 0; s0 < N; ++s0) {
            if (comp[s0] >= 0 || h[s0] < outlet[s0] || filled[s0] - h[s0] <= lakeMinDepth_) continue;
            const int id = static_cast<int>(s0);
            std::vector<int> cells;
            float maxDepth = 0.0f, rainSum = 0.0f;
            stack.push_back(id);
            comp[s0] = id;
            while (!stack.empty()) {
                const int k = stack.back();
                stack.pop_back();
                cells.push_back(k);
                maxDepth = std::max(maxDepth, filled[k] - h[k]);
                rainSum += rainF[k];
                const int i = k % n, j = k / n;
                for (int d = 0; d < 8; ++d) {
                    const int ni = i + DX[d], nj = j + DZ[d];
                    if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
                    const int nk = ni + nj * n;
                    if (comp[nk] >= 0 || h[nk] < outlet[nk] || filled[nk] - h[nk] <= lakeMinDepth_) continue;
                    comp[nk] = id;
                    stack.push_back(nk);
                }
            }
            const u64 hh = hash2(static_cast<i64>(id % n) + t->x0 / cellVox_, static_cast<i64>(id / n) + t->z0 / cellVox_, 0xB0D1);
            // Dry climate (D-G20): basins dry out instead of holding lakes or bogs.
            // Water style (D-G26): fens keep fewer open lakes (bog instead), lake districts more ponds.
            const WaterStyle st = styleAt(id);
            const bool moist = rainSum >= lakeMinRain_ * st.minRain * static_cast<float>(cells.size());
            const bool lake = moist && maxDepth >= lakeDepth_ && cells.size() >= lakeArea_ && hashToFloat(hashCombine(hh, 7)) < st.lakes;
            const bool pond = moist && !lake && maxDepth >= pondDepth_ && hashToFloat(hh) < pondChance_ * st.ponds;
            const bool bog = moist && cells.size() >= 10; // only larger basins become wetlands; small ones just silt up
            for (int k : cells) {
                if (lake || pond) {
                    keepWater[k] = 1;
                } else {
                    const float depth = filled[k] - h[k];
                    if (bog) t->wet[k] = static_cast<u8>(std::min(std::clamp(depth / (pondDepth_ * 2.0f), 0.3f, 1.0f) * st.wet, 1.0f) * 255.0f);
                    h[k] = filled[k] - 0.05f * depth; // silted up, a hair below the spill level
                }
            }
            // Wetland only well inside the basin: rim cells (a neighbor outside) stay dry.
            if (bog)
                for (int k : cells) {
                    const int i = k % n, j = k / n;
                    for (int d = 0; d < 4; ++d) {
                        const int ni = i + DX[d], nj = j + DZ[d];
                        if (ni < 0 || nj < 0 || ni >= n || nj >= n || comp[ni + nj * n] != id) {
                            t->wet[k] = 0;
                            break;
                        }
                    }
                }
        }
    }
    priorityFlood(h, n, sea_, filled, recv, order);
    accumulate();
    if (!marsh.empty())
        for (size_t k = 0; k < N; ++k)
            if (!keepWater[k] && h[k] >= outlet[k]) t->wet[k] = std::max(t->wet[k], marsh[k]);

    // Floodplains (D-G28): along gently flowing rivers the ground is levelled a little above the water, out to a
    // width that grows with the catchment (nearest river cell by breadth-first distance).
    std::vector<int> floodSrc;
    if (floodArea_ > 0.0f) {
        std::vector<float> dist(N, 1e9f), width(N, 0.0f);
        using Item = std::pair<float, int>;
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> pq;
        for (size_t k = 0; k < N; ++k) {
            if (area[k] < floodArea_ || h[k] < outlet[k] || keepWater[k]) continue;
            // Water slope over the next cells downstream.
            int q = static_cast<int>(k), steps = 0;
            for (; steps < 8 && recv[q] >= 0; ++steps) q = recv[q];
            if (steps < 4 || (filled[k] - filled[q]) / (static_cast<float>(steps) * cellVox_) > floodSlope_) continue;
            const float f = styleAt(static_cast<int>(k)).flood;
            const float u = std::sqrt(std::clamp((area[k] - floodArea_) / std::max(riverArea_ - floodArea_, 1.0f), 0.0f, 1.0f));
            width[k] = f * glm::mix(floodWidth_.x, floodWidth_.y, u) / cellVox_;
            if (width[k] < 1.5f) continue;
            if (floodSrc.empty()) floodSrc.assign(N, -1);
            floodSrc[k] = static_cast<int>(k), dist[k] = 0.0f;
            pq.push({0.0f, static_cast<int>(k)});
        }
        while (!pq.empty()) {
            const auto [dk, k] = pq.top();
            pq.pop();
            if (dk > dist[k]) continue;
            const int i = k % n, j = k / n, src = floodSrc[k];
            for (int d = 0; d < 8; ++d) {
                const int ni = i + DX[d], nj = j + DZ[d];
                if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
                const int q = ni + nj * n;
                const float nd = dk + (d < 4 ? 1.0f : 1.4142f);
                if (nd >= dist[q] || nd > width[src] || h[q] < outlet[q] || keepWater[q] || h[q] - filled[src] > floodRise_.y) continue;
                dist[q] = nd, floodSrc[q] = src;
                pq.push({nd, q});
            }
        }
        if (!floodSrc.empty()) {
            t->flood.assign(N, 0);
            for (size_t k = 0; k < N; ++k) {
                const int src = floodSrc[k];
                if (src < 0) continue;
                const float u = dist[k] / width[src], rise = h[k] - filled[src];
                const float s = (1.0f - smooth01(0.6f, 1.0f, u)) * (1.0f - smooth01(floodRise_.x, floodRise_.y, rise));
                t->flood[k] = static_cast<u8>(s * 255.0f);
                const float target = filled[src] + floodHeight_ * (0.8f + 0.6f * u);
                if (static_cast<int>(k) != src && h[k] > target) h[k] = glm::mix(h[k], target, s);
            }
        }
    }

    // How far inside the wet ground a cell lies (D-G48): mires bulge or sag from their edge.
    if (std::any_of(t->wet.begin(), t->wet.end(), [](u8 v) { return v > 114; })) {
        std::vector<float> d(N, 0.0f);
        for (size_t k = 0; k < N; ++k)
            if (t->wet[k] > 114) d[k] = 25.0f;
        const auto relax = [&](int k, int i, int j, int di, int dj, float c) {
            const int ni = i + di, nj = j + dj;
            if (ni >= 0 && nj >= 0 && ni < n && nj < n) d[k] = std::min(d[k], d[ni + nj * n] + c);
        };
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i)
                if (const int k = i + j * n; d[k] > 0.0f) relax(k, i, j, -1, 0, 1.0f), relax(k, i, j, 0, -1, 1.0f), relax(k, i, j, -1, -1, 1.414f), relax(k, i, j, 1, -1, 1.414f);
        for (int j = n - 1; j >= 0; --j)
            for (int i = n - 1; i >= 0; --i)
                if (const int k = i + j * n; d[k] > 0.0f) relax(k, i, j, 1, 0, 1.0f), relax(k, i, j, 0, 1, 1.0f), relax(k, i, j, 1, 1, 1.414f), relax(k, i, j, -1, 1, 1.414f);
        t->wetInside.resize(N);
        for (size_t k = 0; k < N; ++k) t->wetInside[k] = static_cast<u8>(d[k] * 10.0f);
    }

    t->delta.resize(N);
    if (gorgeBand_ > 0.0f) t->coarse = h;
    t->lake.assign(N, NONE);
    for (size_t k = 0; k < N; ++k) {
        t->delta[k] = h[k] - h0[k];
        if (keepWater[k] && h[k] >= sea_ && filled[k] - h[k] > lakeMinDepth_) t->lake[k] = filled[k];
        if (!regional.empty() && h[k] < regional[k] && regional[k] > sea_) t->lake[k] = regional[k];
        if (!great.empty() && h[k] < great[k] && great[k] > sea_) t->lake[k] = great[k];
    }
    // Lakes need some area: drop single-cell puddles (their noise detail would make them look random).
    for (size_t k = 0; k < N; ++k) {
        if (t->lake[k] == NONE) continue;
        const int i = static_cast<int>(k) % n, j = static_cast<int>(k) / n;
        int nb = 0;
        for (int d = 0; d < 8; ++d) {
            const int ni = i + DX[d], nj = j + DZ[d];
            if (ni >= 0 && nj >= 0 && ni < n && nj < n && t->lake[ni + nj * n] != NONE) ++nb;
        }
        if (nb < 2) t->lake[k] = NONE;
    }
    // Lake zones (D-G3): chamfer distance (cells) to the nearest lake cell and that lake's surface, two passes.
    t->lakeDist.assign(N, lakeCap_);
    t->lakeLevel.assign(N, NONE);
    for (size_t k = 0; k < N; ++k)
        if (t->lake[k] != NONE) t->lakeDist[k] = 0.0f, t->lakeLevel[k] = t->lake[k];
    {
        constexpr float D1 = 1.0f, D2 = 1.41421356f;
        auto relax = [&](int k, int i, int j, int di, int dj, float c) {
            const int ni = i + di, nj = j + dj;
            if (ni < 0 || nj < 0 || ni >= n || nj >= n) return;
            const int q = ni + nj * n;
            if (t->lakeLevel[q] != NONE && t->lakeDist[q] + c < t->lakeDist[k]) {
                t->lakeDist[k] = t->lakeDist[q] + c;
                t->lakeLevel[k] = t->lakeLevel[q];
            }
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
            if (t->lakeDist[k] >= lakeCap_) t->lakeDist[k] = lakeCap_, t->lakeLevel[k] = NONE;
    }

    // Rivers: chains of cells above the stream threshold, from each head downstream to the sea, a lake or a junction.
    std::vector<u8> isRiver(N, 0), visited(N, 0);
    std::vector<int> donors(N, 0);
    for (size_t k = 0; k < N; ++k) {
        // Moors soak up small brooks (D-G28).
        if (!marsh.empty() && marsh[k] > 100 && area[k] < 4.0f * streamArea_) continue;
        if (area[k] >= (sgrid.empty() ? streamArea_ : streamArea_ * styleAt(static_cast<int>(k)).streams) && h[k] >= outlet[k]) isRiver[k] = 1;
    }
    for (size_t k = 0; k < N; ++k)
        if (isRiver[k] && recv[k] >= 0) donors[recv[k]]++;

    std::vector<float> stageGain, stageLow; // D-W51
    buildStage(*t, h, filled, area, recv, isRiver, outlet, great, stageGain, stageLow);
    buildSurge(*t, h, filled, isRiver); // D-W55

    // Site context (D-G5): drainage index, coarse gradient and distance to water, per grid cell.
    {
        // Drainage: log catchment from a single cell (ridge, 0) up to the stream threshold (1).
        const float lo = std::log(std::max(rain(sea_), 1.0f)), hi = std::log(std::max(streamArea_, 2.0f));
        t->flow.resize(N);
        for (size_t k = 0; k < N; ++k)
            t->flow[k] = static_cast<u8>(std::clamp((std::log(std::max(area[k], 1.0f)) - lo) / (hi - lo), 0.0f, 1.0f) * 255.0f);
        // Gradient by central differences over two cells (~16 m baseline per side): hillside aspect, not noise.
        t->gradX.assign(N, 0);
        t->gradZ.assign(N, 0);
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const int i0 = std::max(i - 1, 0), i1 = std::min(i + 1, n - 1), j0 = std::max(j - 1, 0), j1 = std::min(j + 1, n - 1);
                const float gx = (h[i1 + j * n] - h[i0 + j * n]) / (static_cast<float>(i1 - i0) * cellVox_);
                const float gz = (h[i + j1 * n] - h[i + j0 * n]) / (static_cast<float>(j1 - j0) * cellVox_);
                t->gradX[i + j * n] = static_cast<i8>(std::lround(std::clamp(gx, -1.0f, 1.0f) * 127.0f));
                t->gradZ[i + j * n] = static_cast<i8>(std::lround(std::clamp(gz, -1.0f, 1.0f) * 127.0f));
            }
        // Place on the hill (D-G50): height above the mean of the surroundings, measured against how rough they are, once for
        // the single hill and once for the ridge it belongs to. Level country has neither crest nor foot.
        t->position.assign(N, 0);
        {
            std::vector<float> mean, rough, dev(N), sum(N, 0.0f);
            const auto blur = [&](const std::vector<float>& in, int r, std::vector<float>& out) {
                std::vector<float> mid(N);
                out.resize(N);
                const auto line = [&](const float* src, float* dst, int step) {
                    double s = 0.0;
                    for (int k = -r; k <= r; ++k) s += src[std::clamp(k, 0, n - 1) * step];
                    for (int k = 0; k < n; ++k) {
                        dst[k * step] = static_cast<float>(s / (2 * r + 1));
                        s += src[std::min(k + r + 1, n - 1) * step] - src[std::max(k - r, 0) * step];
                    }
                };
                for (int j = 0; j < n; ++j) line(in.data() + static_cast<size_t>(j) * n, mid.data() + static_cast<size_t>(j) * n, 1);
                for (int i = 0; i < n; ++i) line(mid.data() + i, out.data() + i, n);
            };
            const float cell = static_cast<float>(cellVox_) * voxelSize_;
            const std::vector<float> ground(h.begin(), h.end());
            for (const auto& [radius, weight] : {std::pair{60.0f, 0.55f}, std::pair{190.0f, 0.7f}}) {
                const int r = std::max(2, static_cast<int>(std::lround(radius / cell)));
                blur(ground, r, mean);
                for (size_t k = 0; k < N; ++k) dev[k] = std::abs(ground[k] - mean[k]);
                blur(dev, r, rough);
                for (size_t k = 0; k < N; ++k) {
                    const float m = rough[k] * voxelSize_, high = (ground[k] - mean[k]) * voxelSize_;
                    sum[k] += weight * std::clamp(high / (1.7f * m + 0.5f), -1.2f, 1.2f) * smooth01(0.012f * radius, 0.035f * radius, m);
                }
            }
            for (size_t k = 0; k < N; ++k) t->position[k] = static_cast<i8>(std::lround(std::clamp(sum[k], -1.0f, 1.0f) * 127.0f));
        }
        // Scree (D-G8): rock falls off steep slopes and collects at their foot. A cell is scree ground if it is fairly
        // flat itself and a higher neighbour within two cells is steep.
        t->scree.assign(N, 0);
        {
            auto slopeAt = [&](int k) {
                return std::sqrt(static_cast<float>(t->gradX[k]) * t->gradX[k] + static_cast<float>(t->gradZ[k]) * t->gradZ[k]) / 127.0f;
            };
            for (int j = 2; j < n - 2; ++j)
                for (int i = 2; i < n - 2; ++i) {
                    const int k = i + j * n;
                    if (h[k] < outlet[k]) continue;
                    const float own = slopeAt(k);
                    if (own > 0.5f) continue;
                    float steep = 0.0f;
                    for (int dj = -2; dj <= 2; ++dj)
                        for (int di = -2; di <= 2; ++di) {
                            const int q = k + di + dj * n;
                            if (h[q] > h[k] + cellVox_ * 0.5f) steep = std::max(steep, slopeAt(q));
                        }
                    const float v = smooth01(0.7f, 1.0f, steep) * (1.0f - smooth01(0.25f, 0.5f, own));
                    t->scree[k] = static_cast<u8>(v * 255.0f);
                }
        }
        // Fens (D-G26): in landscapes with a fen style, flat valley floors with much drainage are wet ground
        // (Niedermoor, Erlenbruch) - not only silted basins.
        if (!sgrid.empty())
            for (int j = 1; j < n - 1; ++j)
                for (int i = 1; i < n - 1; ++i) {
                    const int k = i + j * n;
                    if (h[k] < outlet[k] || isRiver[k] || t->lake[k] != NONE) continue;
                    const float fen = styleAt(k).fen;
                    if (fen <= 0.0f) continue;
                    const float slope = std::sqrt(static_cast<float>(t->gradX[k]) * t->gradX[k] + static_cast<float>(t->gradZ[k]) * t->gradZ[k]) / 127.0f;
                    const float v = fen * (1.0f - smooth01(0.08f, 0.22f, slope)) * smooth01(0.5f, 0.8f, t->flow[k] / 255.0f);
                    t->wet[k] = std::max(t->wet[k], static_cast<u8>(std::min(v, 1.0f) * 255.0f));
                }
        // Chamfer distance to the nearest stream or lake cell.
        std::vector<float> d(N, waterCap_);
        for (size_t k = 0; k < N; ++k)
            if (isRiver[k] || t->lake[k] != NONE) d[k] = 0.0f;
        constexpr float D1 = 1.0f, D2 = 1.41421356f;
        auto relax = [&](int k, int i, int j, int di, int dj, float c) {
            const int ni = i + di, nj = j + dj;
            if (ni < 0 || nj < 0 || ni >= n || nj >= n) return;
            d[k] = std::min(d[k], d[ni + nj * n] + c);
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
        t->waterDist.resize(N);
        for (size_t k = 0; k < N; ++k)
            t->waterDist[k] = d[k] >= waterCap_ ? 255 : static_cast<u8>(std::min(254.0f, d[k] * 16.0f));
    }
    auto cellPos = [&](int k) {
        return vec2(static_cast<float>(t->x0 + static_cast<i64>(k % n) * cellVox_),
                    static_cast<float>(t->z0 + static_cast<i64>(k / n) * cellVox_));
    };
    auto halfWidth = [&](float a) {
        const float s = std::sqrt(std::clamp((a - streamArea_) / (riverArea_ - streamArea_), 0.0f, 1.0f));
        return 0.5f * glm::mix(minWidth_, maxWidth_, s);
    };
    auto depthOf = [&](float a) {
        const float s = std::sqrt(std::clamp((a - streamArea_) / (riverArea_ - streamArea_), 0.0f, 1.0f));
        return glm::mix(minDepth_, maxDepth_, s);
    };
    const int bpc = t->bucketCells;
    t->bucketsPerSide = (n + bpc - 1) / bpc;
    t->buckets.assign(static_cast<size_t>(t->bucketsPerSide) * t->bucketsPerSide, {});
    const u64 seed = hashCombine(static_cast<u64>(tx) * 31 + static_cast<u64>(tz), 0x41D0);
    auto addSegment = [&](const Segment& s) {
        const int idx = static_cast<int>(t->segs.size());
        t->segs.push_back(s);
        // Insert into every bucket its influence box touches.
        const float reach = std::max(std::max(s.ra, s.rb) * 2.5f + bankWidth_ + bankMax_, gorgeBand_) + cellVox_;
        const vec2 lo = glm::min(s.a, s.b) - reach, hi = glm::max(s.a, s.b) + reach;
        const float bv = static_cast<float>(bpc * cellVox_);
        const int bi0 = std::max(0, static_cast<int>(std::floor((lo.x - t->x0) / bv)));
        const int bj0 = std::max(0, static_cast<int>(std::floor((lo.y - t->z0) / bv)));
        const int bi1 = std::min(t->bucketsPerSide - 1, static_cast<int>(std::floor((hi.x - t->x0) / bv)));
        const int bj1 = std::min(t->bucketsPerSide - 1, static_cast<int>(std::floor((hi.y - t->z0) / bv)));
        for (int bj = bj0; bj <= bj1; ++bj)
            for (int bi = bi0; bi <= bi1; ++bi) t->buckets[bi + bj * t->bucketsPerSide].push_back(idx);
    };
    for (size_t it = 0; it < N + outflows.size(); ++it) {
        const size_t head = std::min(it, N - 1);
        std::vector<Node> chain;
        if (it >= N) {
            // Outflow of a regional lake (D-G25): from the shore over the spill down to the cell where the lake's
            // water joins the fine drainage (the lake is an outlet here, so no fine river leaves it).
            const Outflow& o = outflows[it - N];
            const float end = filled[o.cell];
            if (o.path.size() < 2 || end > o.level) continue;
            float len = 0.0f;
            for (size_t q = 1; q < o.path.size(); ++q) len += glm::length(o.path[q] - o.path[q - 1]);
            float run = 0.0f;
            for (size_t q = 0; q < o.path.size(); ++q) {
                if (q) run += glm::length(o.path[q] - o.path[q - 1]);
                chain.push_back({o.path[q], glm::mix(o.level, end, run / std::max(len, 1.0f)), o.area});
            }
            chain.back().p = cellPos(o.cell);
        }
        if (it < N && (!isRiver[head] || donors[head] != 0)) continue;
        int k = it < N ? static_cast<int>(head) : -1;
        while (k >= 0) {
            const bool join = visited[k];
            const bool sea = h[k] < outlet[k];
            // Meander: offset interior nodes sideways by hashed amounts (cells), breaks the D8 zig-zag.
            vec2 p = cellPos(k);
            if (!join && !sea && !chain.empty()) {
                const u64 hh = hash2(k % n, k / n, seed);
                p += (vec2(hashToFloat(hh), hashToFloat(hashCombine(hh, 1))) - 0.5f) * (2.0f * meander_ * cellVox_);
            }
            chain.push_back({p, sea ? outlet[k] : filled[k], area[k]});
            if (join || sea) break;
            visited[k] = 1;
            k = recv[k];
        }
        if (chain.size() < 2) continue;
        // River mouth (D-U23): the chain ends in the sea (not in a regional lake). Core cells only, so each is reported once.
        if (k >= 0 && h[k] < outlet[k] && outlet[k] <= sea_ + 0.5f) {
            const vec2 m = chain.back().p, d = m - chain[chain.size() - 2].p;
            const i64 core = static_cast<i64>(coreCells_) * cellVox_;
            if (m.x >= tx * core && m.x < (tx + 1) * core && m.y >= tz * core && m.y < (tz + 1) * core && glm::dot(d, d) > 1e-6f)
                t->mouths.push_back({m, glm::normalize(d), halfWidth(chain.back().area)});
        }
        // Karst spring (D-G14): a source at the foot of a slope (the ground rises steeply behind it in several
        // directions) sometimes wells up in a deep, round pot instead of trickling out of the hillside.
        // The stream must run off for a while (>= 8 cells, no lake or sea there), not drain straight into a lake.
        auto lakeCell = [&](vec2 q) {
            const int qi = std::clamp(static_cast<int>(std::lround((q.x - t->x0) / cellVox_)), 0, n - 1);
            const int qj = std::clamp(static_cast<int>(std::lround((q.y - t->z0) / cellVox_)), 0, n - 1);
            return t->lake[qi + qj * n] != NONE || h[qi + qj * n] < outlet[qi + qj * n];
        };
        bool runsOff = chain.size() >= 8;
        for (size_t q = 0; q < std::min<size_t>(chain.size(), 8) && runsOff; ++q) runsOff = !lakeCell(chain[q].p);
        if (springsOn_ && it < N && runsOff && filled[head] > sea_ + 1.0f / voxelSize_) {
            const u64 hs = hash2(static_cast<i64>(head % n), static_cast<i64>(head / n), seed + 0x5B1);
            if (hashToFloat(hs) < springChance_ * styleAt(static_cast<int>(head)).springs) {
                const vec2 c = chain[0].p;
                int higher = 0;
                float top = -1e30f;
                for (int d = 0; d < 8; ++d) {
                    const float a = d * 0.785398f;
                    const vec2 q = c + vec2(std::cos(a), std::sin(a)) * springProbe_;
                    const int qi = std::clamp(static_cast<int>(std::lround((q.x - t->x0) / cellVox_)), 0, n - 1);
                    const int qj = std::clamp(static_cast<int>(std::lround((q.y - t->z0) / cellVox_)), 0, n - 1);
                    const float hq = h[qi + qj * n];
                    top = std::max(top, hq);
                    if (hq > filled[head] + springRise_ * 0.5f) ++higher;
                }
                if (top > filled[head] + springRise_ && higher >= 3) {
                    const float u = hashToFloat(hashCombine(hs, 1)), v = hashToFloat(hashCombine(hs, 2));
                    t->springs.push_back({c, filled[head], glm::mix(springRadius_.x, springRadius_.y, u),
                                          glm::mix(springDepth_.x, springDepth_.y, v)});
                }
            }
        }
        // Junction: the joined river is wider; keep the tributary's own width up to the junction.
        auto smooth = chaikin(chaikin(chain));
        const size_t S = smooth.size();
        // Waterfalls (D-G13): a run of rapids (water slope >= fallSlope_) becomes a staircase of falls of 3-12 m with
        // flat stretches between them: the water drops vertically at the step segment, pools below are deeper and
        // wider, and the rock around falls and pools stands in walls.
        std::vector<u8> fallSeg(S, 0);
        std::vector<float> plunge(S, 0.0f), wallN(S, 0.0f);
        if (fallsOn_ && S > 3) {
            auto segLen = [&](size_t i) { return std::max(glm::length(smooth[i + 1].p - smooth[i].p), 1.0f); };
            auto slopeAt = [&](size_t i) { return (smooth[i].water - smooth[i + 1].water) / segLen(i); };
            auto open = [&](size_t i) { return smooth[i].water > sea_ + 0.5f / voxelSize_; };
            size_t i = 1; // never at the very source
            while (i + 1 < S) {
                if (!open(i + 1) || slopeAt(i) < fallSlope_) {
                    ++i;
                    continue;
                }
                size_t j = i + 1;
                while (j + 1 < S && open(j + 1) && slopeAt(j) >= fallSlope_ * 0.5f) ++j;
                // Only some runs become falls (a resistant rock step); the others stay rapids and cascades.
                if (fallChance_ < 1.0f &&
                    hashToFloat(hash2(static_cast<i64>(smooth[i].p.x), static_cast<i64>(smooth[i].p.y), seed + 91)) >= fallChance_) {
                    i = j;
                    continue;
                }
                size_t b = i;
                while (b < j) {
                    const float target = glm::mix(fallHeight_.x, fallHeight_.y,
                                                  hashToFloat(hash2(static_cast<i64>(smooth[b].p.x), static_cast<i64>(smooth[b].p.y), seed + 77)));
                    size_t e = b + 1;
                    while (e < j && smooth[b].water - smooth[e].water < target) ++e;
                    if (smooth[b].water - smooth[e].water < fallHeight_.x * 0.7f) break; // too small: stays a rapid
                    for (size_t k = b + 1; k <= e; ++k) smooth[k].water = smooth[e].water;
                    fallSeg[b] = 1;
                    // Plunge pool and walls downstream, walls also a little upstream of the lip.
                    float d = 0.0f;
                    for (size_t k = b + 1; k < S && d < plungeLength_ * 1.6f; ++k) {
                        plunge[k] = std::max(plunge[k], 1.0f - smooth01(plungeLength_ * 0.5f, plungeLength_, d));
                        wallN[k] = std::max(wallN[k], 1.0f - smooth01(plungeLength_, plungeLength_ * 1.6f, d));
                        if (k + 1 < S) d += segLen(k);
                    }
                    wallN[b] = 1.0f;
                    if (b > 0) wallN[b - 1] = std::max(wallN[b - 1], 0.6f);
                    b = e;
                }
                i = j;
            }
        }
        // Gorges (D-G12): per node, the lower of the two terrain heights at gorgeBand_ across the river. A river that
        // cuts through a ridge (both sides high) gets a narrow slot instead of a V-shaped valley. Smoothed along the
        // river so gorges start and end gradually.
        std::vector<float> gNode(smooth.size(), 0.0f), rimNode(smooth.size(), 0.0f);
        if (gorgeBand_ > 0.0f) {
            auto heightAt = [&](vec2 p) { // eroded terrain, bilinear
                const float gx = std::clamp((p.x - static_cast<float>(t->x0)) / cellVox_, 0.0f, n - 1.001f);
                const float gz = std::clamp((p.y - static_cast<float>(t->z0)) / cellVox_, 0.0f, n - 1.001f);
                const int i0 = static_cast<int>(gx), j0 = static_cast<int>(gz);
                const float fx = gx - i0, fz = gz - j0;
                const int k0 = i0 + j0 * n;
                return glm::mix(glm::mix(h[k0], h[k0 + 1], fx), glm::mix(h[k0 + n], h[k0 + n + 1], fx), fz);
            };
            for (size_t i = 0; i < smooth.size(); ++i) {
                const vec2 d = smooth[std::min(i + 1, smooth.size() - 1)].p - smooth[i > 0 ? i - 1 : 0].p;
                if (glm::dot(d, d) < 1e-6f || smooth[i].water <= sea_) continue;
                const vec2 perp = glm::normalize(vec2(-d.y, d.x)) * gorgeBand_;
                const float rim = std::min(heightAt(smooth[i].p + perp), heightAt(smooth[i].p - perp));
                const float near = std::min(heightAt(smooth[i].p + perp * 0.5f), heightAt(smooth[i].p - perp * 0.5f));
                const float w = smooth[i].water;
                // Both sides high, and not just a hillside: half way out the ground is already well above the water.
                float g = smooth01(gorgeDepth_.x, gorgeDepth_.y, rim - w) * smooth01(0.3f, 0.6f, (near - w) / std::max(rim - w, 1.0f));
                g *= 1.0f - smooth01(gorgeMaxHalfWidth_ * 0.7f, gorgeMaxHalfWidth_, halfWidth(smooth[i].area));
                gNode[i] = g * smooth01(2.0f, 8.0f, static_cast<float>(i)); // not at the source: starts below it
                rimNode[i] = rim;
            }
            std::vector<float> gs = gNode; // along-river smoothing (+-2 nodes) of the strength
            for (size_t i = 0; i < smooth.size(); ++i) {
                float sum = 0.0f, wsum = 0.0f;
                for (int o = -2; o <= 2; ++o) {
                    const long q = static_cast<long>(i) + o;
                    if (q < 0 || q >= static_cast<long>(smooth.size())) continue;
                    const float wq = 3.0f - std::abs(static_cast<float>(o));
                    sum += wq * gNode[static_cast<size_t>(q)], wsum += wq;
                }
                gs[i] = std::min(gNode[i] + 0.25f, sum / wsum); // no gorge grows into plain valleys
            }
            gNode = gs;
        }
        // Speed of the water (D-W52) from the fall of its surface over some 15 m up and down the river, its depth and size.
        const auto speedAt = [&](size_t i) {
            size_t up = i, down = i;
            float len = 0.0f;
            const float reach = 15.0f / voxelSize_;
            for (float d = 0.0f; up > 0 && d < reach; --up) d += glm::length(smooth[up].p - smooth[up - 1].p), len += glm::length(smooth[up].p - smooth[up - 1].p);
            for (float d = 0.0f; down + 1 < S && d < reach; ++down) d += glm::length(smooth[down + 1].p - smooth[down].p), len += glm::length(smooth[down + 1].p - smooth[down].p);
            const float slope = std::clamp((smooth[up].water - smooth[down].water) / std::max(len, 1.0f), 0.0f, 0.2f);
            const float size = std::clamp((halfWidth(smooth[i].area) - 0.5f * minWidth_) / std::max(0.5f * (maxWidth_ - minWidth_), 1.0f), 0.0f, 1.0f);
            return std::clamp(0.25f + 0.35f * size + 9.0f * std::sqrt(slope) * std::pow(depthOf(smooth[i].area) * voxelSize_, 0.6667f), 0.2f, 3.0f);
        };
        for (size_t i = 0; i + 1 < smooth.size(); ++i) {
            const Node& a = smooth[i];
            const Node& b = smooth[i + 1];
            // Inside a lake the lake provides the water; no channel.
            auto lakeAt = [&](vec2 p) {
                const int ci = std::clamp(static_cast<int>(std::lround((p.x - t->x0) / cellVox_)), 0, n - 1);
                const int cj = std::clamp(static_cast<int>(std::lround((p.y - t->z0) / cellVox_)), 0, n - 1);
                return t->lake[ci + cj * n] != NONE;
            };
            if (lakeAt(a.p) && lakeAt(b.p)) continue;
            Segment s;
            s.a = a.p, s.b = b.p;
            s.wa = std::max(a.water, sea_), s.wb = std::max(b.water, sea_);
            s.ra = halfWidth(a.area), s.rb = halfWidth(b.area);
            s.da = depthOf(a.area), s.db = depthOf(b.area);
            const float len = std::max(glm::length(b.p - a.p), 1.0f);
            s.fall = (s.wa - s.wb) / len > 0.35f;
            s.ga = gNode[i], s.gb = gNode[i + 1];
            s.step = fallSeg[i] != 0;
            s.pa = plunge[i], s.pb = plunge[i + 1];
            s.walla = wallN[i], s.wallb = wallN[i + 1];
            for (size_t k = i + 1; k < std::min(S - 1, i + 5); ++k)
                if (fallSeg[k]) {
                    s.beforeFall = true;
                    s.lipP = (smooth[k].p + smooth[k + 1].p) * 0.5f;
                    s.lipD = glm::normalize(smooth[k + 1].p - smooth[k].p);
                    break;
                }
            if (s.step) {
                const vec2 lip = (a.p + b.p) * 0.5f;
                const i64 core = static_cast<i64>(coreCells_) * cellVox_;
                const i64 cx0 = tx * core, cz0 = tz * core;
                if (lip.x >= cx0 && lip.x < cx0 + core && lip.y >= cz0 && lip.y < cz0 + core)
                    t->falls.push_back({lip, glm::normalize(b.p - a.p), s.wa, s.wb, std::max(s.ra, s.rb)});
            }
            s.rimA = rimNode[i], s.rimB = rimNode[i + 1];
            s.va = speedAt(i), s.vb = speedAt(i + 1);
            addSegment(s);
        }
    }
    finishStage(*t, stageGain, stageLow);
    // Oxbow lakes (D-G28): horseshoes of standing water beside the river, chosen by the world position of a river cell.
    if (!t->flood.empty() && oxbowChance_ > 0.0f) {
        std::vector<vec3> placed; // centre, radius
        for (int j = 8; j < n - 8; ++j)
            for (int i = 8; i < n - 8; ++i) {
                const int k = i + j * n;
                if (floodSrc[k] != k || recv[k] < 0 || recv[recv[k]] < 0) continue;
                const u64 hh = hash2(i + t->x0 / cellVox_, j + t->z0 / cellVox_, 0x0B0A);
                if (hashToFloat(hh) >= oxbowChance_) continue;
                const vec2 p = cellPos(k), dir = glm::normalize(cellPos(recv[recv[k]]) - p);
                const float a1 = hashToFloat(hashCombine(hh, 2)) < 0.5f ? -1.0f : 1.0f, span = glm::mix(1.7f, 2.3f, hashToFloat(hashCombine(hh, 3)));
                // Try both sides and smaller loops until a long enough arc lies on the plain, clear of other water.
                std::vector<vec2> arc, best;
                vec2 c(0.0f);
                float R = 0.0f, hw = 0.0f;
                for (int attempt = 0; attempt < 6 && best.empty(); ++attempt) {
                    R = std::max(glm::mix(oxbowRadius_.x, oxbowRadius_.y, hashToFloat(hashCombine(hh, 1))) * (attempt < 2 ? 1.0f : attempt < 4 ? 0.7f : 0.5f), oxbowRadius_.x * 0.75f);
                    hw = std::clamp(halfWidth(area[k]) * 0.8f, 2.0f / voxelSize_, R * 0.3f);
                    const vec2 side = vec2(-dir.y, dir.x) * (attempt % 2 ? -a1 : a1);
                    c = p + side * (R + hw + halfWidth(area[k]) + 0.8f * cellVox_);
                    bool apart = true;
                    for (const vec3& o : placed) apart = apart && glm::length(vec2(o) - c) > (o.z + R) * 1.3f;
                    if (!apart) continue;
                    const float a0 = std::atan2(side.y, side.x);
                    arc.clear();
                    for (int q = 0; q <= 13; ++q) {
                        bool ok = q < 13;
                        vec2 at(0.0f);
                        if (ok) {
                            const float a = a0 - span + 2.0f * span * static_cast<float>(q) / 12.0f;
                            const float wob = 1.0f + 0.25f * (valueNoise(c.x + R * std::cos(a), c.y + R * std::sin(a), R * 0.8, 0x0B0B) - 0.5f);
                            at = c + vec2(std::cos(a), std::sin(a)) * R * wob;
                            const int ci = static_cast<int>(std::lround((at.x - t->x0) / cellVox_)), cj = static_cast<int>(std::lround((at.y - t->z0) / cellVox_));
                            ok = ci >= 1 && cj >= 1 && ci < n - 1 && cj < n - 1;
                            const int m = ok ? ci + cj * n : 0;
                            ok = ok && t->flood[m] > 60 && !isRiver[m] && t->lake[m] == NONE && std::abs(h[m] - filled[k]) < 2.5f * floodHeight_;
                            for (int dj = -2; dj <= 2 && ok; ++dj) // two cells clear of any channel
                                for (int di = -2; di <= 2 && ok; ++di)
                                    if (ci + di >= 0 && cj + dj >= 0 && ci + di < n && cj + dj < n) ok = !isRiver[m + di + dj * n];
                        }
                        if (ok) arc.push_back(at);
                        else {
                            if (arc.size() >= 7 && arc.size() > best.size()) best = arc;
                            arc.clear();
                        }
                    }
                }
                if (best.empty()) continue;
                arc = best;
                placed.push_back(vec3(c, R));
                for (size_t q = 0; q + 1 < arc.size(); ++q) {
                    Segment s{};
                    s.a = arc[q], s.b = arc[q + 1];
                    s.wa = s.wb = filled[k];
                    // Narrow, silted ends.
                    auto taper = [&](size_t v) { return hw * smooth01(-1.5f, 3.0f, static_cast<float>(std::min(v, arc.size() - 1 - v))); };
                    s.ra = taper(q), s.rb = taper(q + 1);
                    s.da = s.db = std::clamp(depthOf(area[k]) * 0.7f, 0.6f / voxelSize_, 1.6f / voxelSize_);
                    s.still = true;
                    addSegment(s);
                }
            }
    }
    // Springs into the bucket grid (D-G14).
    t->springBuckets.assign(t->buckets.size(), {});
    for (size_t si = 0; si < t->springs.size(); ++si) {
        const Spring& sp = t->springs[si];
        const float reach = sp.radius + springRim_ + bankWidth_ + cellVox_;
        const float bv = static_cast<float>(bpc * cellVox_);
        const int bi0 = std::max(0, static_cast<int>(std::floor((sp.center.x - reach - t->x0) / bv)));
        const int bj0 = std::max(0, static_cast<int>(std::floor((sp.center.y - reach - t->z0) / bv)));
        const int bi1 = std::min(t->bucketsPerSide - 1, static_cast<int>(std::floor((sp.center.x + reach - t->x0) / bv)));
        const int bj1 = std::min(t->bucketsPerSide - 1, static_cast<int>(std::floor((sp.center.y + reach - t->z0) / bv)));
        for (int bj = bj0; bj <= bj1; ++bj)
            for (int bi = bi0; bi <= bi1; ++bi) t->springBuckets[bi + bj * t->bucketsPerSide].push_back(static_cast<int>(si));
    }
    // Game trails (D-G7): from start points spread over the tile core, follow the drainage tree downhill to the first
    // stream, lake or sea cell. Paths that get there (not too steep, not too long) become trails; where several meet,
    // the trail gets wider. Emitted like rivers: each path up to the first cell an earlier path already emitted.
    if (trailsOn_) {
        std::vector<std::vector<int>> paths;
        std::vector<u16> use(N, 0);
        const int c0 = marginCells_, c1 = marginCells_ + coreCells_;
        auto water = [&](int k) { return isRiver[k] || t->lake[k] != NONE || h[k] < outlet[k]; };
        for (int bj = c0; bj < c1; bj += trailSpacing_)
            for (int bi = c0; bi < c1; bi += trailSpacing_) {
                const u64 hh = hash2(bi + t->x0 / cellVox_, bj + t->z0 / cellVox_, 0x7A11);
                if (hashToFloat(hh) >= trailChance_) continue;
                const int i = bi + static_cast<int>(hashToFloat(hashCombine(hh, 1)) * trailSpacing_);
                const int j = bj + static_cast<int>(hashToFloat(hashCombine(hh, 2)) * trailSpacing_);
                if (i >= n || j >= n) continue;
                int k = i + j * n;
                if (water(k)) continue;
                std::vector<int> path{k};
                bool ok = false;
                for (int step = 0; step < trailMaxLen_; ++step) {
                    const int r = recv[k];
                    if (r < 0) break;
                    if (water(r)) {
                        path.push_back(r);
                        ok = true;
                        break;
                    }
                    const int di = std::abs(k % n - r % n) + std::abs(k / n - r / n);
                    if (std::abs(h[r] - h[k]) / (cellVox_ * (di == 2 ? 1.4142f : 1.0f)) > trailMaxSlope_) break;
                    k = r;
                    path.push_back(k);
                }
                if (!ok || path.size() < 4) continue;
                for (size_t q = 0; q + 1 < path.size(); ++q) use[path[q]]++;
                paths.push_back(std::move(path));
            }
        t->trailBucketsPerSide = (n + t->trailBucketCells - 1) / t->trailBucketCells;
        t->trailBuckets.assign(static_cast<size_t>(t->trailBucketsPerSide) * t->trailBucketsPerSide, {});
        std::vector<u8> emitted(N, 0);
        const u64 tseed = hashCombine(seed, 0x7A12);
        for (const auto& path : paths) {
            // Points: cell centres with a hashed sideways offset per cell (shared by merging paths); the last point is
            // the water cell itself (the generator stops the trail where the ground meets the water).
            std::vector<vec3> pts; // x, z, half width
            for (size_t q = 0; q < path.size(); ++q) {
                const int c = path[q];
                vec2 p = cellPos(c);
                if (q + 1 < path.size()) {
                    const u64 hh = hash2(c % n, c / n, tseed);
                    p += (vec2(hashToFloat(hh), hashToFloat(hashCombine(hh, 1))) - 0.5f) * (0.7f * cellVox_);
                }
                const float u = std::clamp(std::log2(static_cast<float>(std::max<u16>(use[c], 1))) / 3.0f, 0.0f, 1.0f);
                pts.push_back(vec3(p.x, p.y, glm::mix(trailW0_, trailW1_, u)));
                const bool join = emitted[c] != 0;
                emitted[c] = 1;
                if (join) break;
            }
            if (pts.size() < 2) continue;
            for (int it = 0; it < 2 && pts.size() >= 3; ++it) { // Chaikin, endpoints kept
                std::vector<vec3> o{pts.front()};
                for (size_t q = 0; q + 1 < pts.size(); ++q) {
                    o.push_back(glm::mix(pts[q], pts[q + 1], 0.25f));
                    o.push_back(glm::mix(pts[q], pts[q + 1], 0.75f));
                }
                o.push_back(pts.back());
                pts.swap(o);
            }
            const int pathIdx = static_cast<int>(t->trailPaths.size());
            std::vector<vec2> poly;
            for (const vec3& p : pts) poly.push_back(vec2(p.x, p.y));
            t->trailPaths.push_back(std::move(poly));
            for (size_t q = 0; q + 1 < pts.size(); ++q) {
                Tile::TrailSeg sg{vec2(pts[q].x, pts[q].y), vec2(pts[q + 1].x, pts[q + 1].y), 0.5f * (pts[q].z + pts[q + 1].z),
                                  pathIdx};
                const int idx = static_cast<int>(t->trailSegs.size());
                t->trailSegs.push_back(sg);
                const float reach = sg.halfWidth * 1.5f + 4.0f;
                const vec2 lo = glm::min(sg.a, sg.b) - reach, hi = glm::max(sg.a, sg.b) + reach;
                const float bv = static_cast<float>(t->trailBucketCells * cellVox_);
                const int bi0 = std::max(0, static_cast<int>(std::floor((lo.x - t->x0) / bv)));
                const int bj0 = std::max(0, static_cast<int>(std::floor((lo.y - t->z0) / bv)));
                const int bi1 = std::min(t->trailBucketsPerSide - 1, static_cast<int>(std::floor((hi.x - t->x0) / bv)));
                const int bj1 = std::min(t->trailBucketsPerSide - 1, static_cast<int>(std::floor((hi.y - t->z0) / bv)));
                for (int bj = bj0; bj <= bj1; ++bj)
                    for (int bi = bi0; bi <= bi1; ++bi) t->trailBuckets[bi + bj * t->trailBucketsPerSide].push_back(idx);
            }
        }
    }
    return t;
}

void Hydrology::tilesForTrails(double x, double z, std::shared_ptr<const Tile>* out, int& count) const {
    // A trail starts in a tile's core and runs at most trailReach_ from there, so only tiles whose core lies within
    // that distance can hold one passing (x, z).
    const i64 tileVox = static_cast<i64>(coreCells_) * cellVox_;
    auto range = [&](double v, i64& a, i64& b) {
        a = static_cast<i64>(std::floor((v - trailReach_) / static_cast<double>(tileVox)));
        b = static_cast<i64>(std::floor((v + trailReach_) / static_cast<double>(tileVox)));
    };
    i64 x0, x1, z0, z1;
    range(x, x0, x1);
    range(z, z0, z1);
    count = 0;
    for (i64 tz = z0; tz <= z1; ++tz)
        for (i64 tx = x0; tx <= x1; ++tx) out[count++] = cachedTile(tx, tz);
}

Hydrology::Trail Hydrology::gameTrail(double x, double z) const {
    Trail out;
    if (!enabled_ || !trailsOn_) return out;
    std::shared_ptr<const Tile> tiles[4];
    int count = 0;
    tilesForTrails(x, z, tiles, count);
    const vec2 p(static_cast<float>(x), static_cast<float>(z));
    float best = 1e9f; // distance relative to the half width
    for (int c = 0; c < count; ++c) {
        const Tile& t = *tiles[c];
        const double bv = static_cast<double>(t.trailBucketCells) * cellVox_;
        const int bi = static_cast<int>(std::floor((x - t.x0) / bv)), bj = static_cast<int>(std::floor((z - t.z0) / bv));
        if (bi < 0 || bj < 0 || bi >= t.trailBucketsPerSide || bj >= t.trailBucketsPerSide) continue;
        for (int si : t.trailBuckets[bi + bj * t.trailBucketsPerSide]) {
            const Tile::TrailSeg& s = t.trailSegs[si];
            const vec2 ab = s.b - s.a;
            const float u = std::clamp(glm::dot(p - s.a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
            const float d = glm::length(p - (s.a + ab * u));
            if (d / s.halfWidth < best) best = d / s.halfWidth, out.dist = d, out.halfWidth = s.halfWidth;
        }
    }
    return out;
}

bool Hydrology::gameTrailsInBox(double x0, double z0, double x1, double z1) const {
    if (!enabled_ || !trailsOn_) return false;
    std::shared_ptr<const Tile> tiles[4];
    int count = 0;
    tilesForTrails(0.5 * (x0 + x1), 0.5 * (z0 + z1), tiles, count);
    for (int c = 0; c < count; ++c) {
        const Tile& t = *tiles[c];
        const double bv = static_cast<double>(t.trailBucketCells) * cellVox_;
        const int bi0 = std::max(0, static_cast<int>(std::floor((x0 - t.x0) / bv)));
        const int bj0 = std::max(0, static_cast<int>(std::floor((z0 - t.z0) / bv)));
        const int bi1 = std::min(t.trailBucketsPerSide - 1, static_cast<int>(std::floor((x1 - t.x0) / bv)));
        const int bj1 = std::min(t.trailBucketsPerSide - 1, static_cast<int>(std::floor((z1 - t.z0) / bv)));
        for (int bj = bj0; bj <= bj1; ++bj)
            for (int bi = bi0; bi <= bi1; ++bi)
                if (!t.trailBuckets[bi + bj * t.trailBucketsPerSide].empty()) return true;
    }
    return false;
}

void Hydrology::gameTrailsNear(double x0, double z0, double x1, double z1, std::vector<std::vector<vec2>>& out) const {
    if (!enabled_ || !trailsOn_) return;
    std::shared_ptr<const Tile> tiles[4];
    int count = 0;
    // Tiles around the box centre; boxes are expected to be small compared to the trail reach.
    tilesForTrails(0.5 * (x0 + x1), 0.5 * (z0 + z1), tiles, count);
    const vec2 lo(static_cast<float>(x0), static_cast<float>(z0)), hi(static_cast<float>(x1), static_cast<float>(z1));
    for (int c = 0; c < count; ++c)
        for (const auto& path : tiles[c]->trailPaths)
            for (const vec2& q : path)
                if (q.x >= lo.x && q.x <= hi.x && q.y >= lo.y && q.y <= hi.y) {
                    out.push_back(path);
                    break;
                }
}

void Hydrology::sampleRivers(const Tile& t, double x, double z, float weight, Sample& out, Shore& shore) const {
    // A river that only one of two blended tiles knows tapers off over the outer half of the seam band.
    const float scale = std::min(1.0f, 2.0f * weight);
    if (scale <= 0.0f) return;
    const int n = t.n;
    const int i = std::clamp(static_cast<int>(std::floor((x - t.x0) / cellVox_)), 0, n - 2);
    const int j = std::clamp(static_cast<int>(std::floor((z - t.z0) / cellVox_)), 0, n - 2);
    const int bi = std::clamp(i / t.bucketCells, 0, t.bucketsPerSide - 1);
    const int bj = std::clamp(j / t.bucketCells, 0, t.bucketsPerSide - 1);
    const vec2 p(static_cast<float>(x), static_cast<float>(z));
    const auto& bucket = t.buckets[bi + bj * t.bucketsPerSide];
    // Gorges (D-G12), first pass: fill the valley around the slot up to the rim, so the carving below leaves walls.
    float raise = 0.0f;
    if (gorgeBand_ > 0.0f && !t.coarse.empty())
        for (int si : bucket) {
            const Segment& s = t.segs[si];
            if (s.ga <= 0.0f && s.gb <= 0.0f) continue;
            const vec2 ab = s.b - s.a;
            const float u = std::clamp(glm::dot(p - s.a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
            const float dist = glm::length(p - (s.a + ab * u));
            if (dist >= gorgeBand_) continue;
            const float f = glm::mix(s.ga, s.gb, u) * scale * (1.0f - smooth01(gorgeBand_ * 0.55f, gorgeBand_, dist));
            // Raise the coarse ground to the rim, keep the fine relief on top of it.
            const float rim = glm::mix(s.rimA, s.rimB, u);
            const float gx = std::clamp((p.x - static_cast<float>(t.x0)) / cellVox_, 0.0f, n - 1.001f);
            const float gz = std::clamp((p.y - static_cast<float>(t.z0)) / cellVox_, 0.0f, n - 1.001f);
            const int i0 = static_cast<int>(gx), j0 = static_cast<int>(gz), k0 = i0 + j0 * n;
            const float fx = gx - i0, fz = gz - j0;
            const float coarse = glm::mix(glm::mix(t.coarse[k0], t.coarse[k0 + 1], fx),
                                          glm::mix(t.coarse[k0 + n], t.coarse[k0 + n + 1], fx), fz);
            if (rim > coarse) raise = std::max(raise, (rim - coarse) * f);
        }
    out.height += raise * weight; // blended tiles each add their share
    // The rim dam falls off faster than the hillside, else it would hang over a steep slope as a flat ledge that ends
    // at the border of the segment buckets (D-G30).
    const float rimSlope = talus_ > 0.0f ? shoreSlope_ + 2.0f * glm::length(out.gradient) : shoreSlope_;
    // Beside a river that runs over the edge of a rock wall the ground lies far below it: the dam also gets steeper with
    // the distance (1 m lower after 3 m, 10 m after 10 m), or it would fill the foot of the wall with rubble (D-G32).
    const float rimCurve = talus_ > 0.0f ? 0.1f * voxelSize_ : 0.0f;
    for (int si : bucket) {
        const Segment& s = t.segs[si];
        const vec2 ab = s.b - s.a;
        const float u = std::clamp(glm::dot(p - s.a, ab) / std::max(glm::dot(ab, ab), 1e-6f), 0.0f, 1.0f);
        const float dist = glm::length(p - (s.a + ab * u));
        const float plunge = glm::mix(s.pa, s.pb, u);
        const float r = std::max(glm::mix(s.ra, s.rb, u) * (1.0f + plungeWiden_ * plunge) * scale, 1e-3f);
        float w = glm::mix(s.wa, s.wb, u);
        if (s.step) {
            // Waterfall (D-G13): the level drops at the middle of the segment. Columns just below the lip get the
            // falling curtain, the pool below gets foam.
            const float len = std::sqrt(std::max(glm::dot(ab, ab), 1e-6f));
            const vec2 dir = ab / len;
            const float along = glm::dot(p - s.a, dir) - 0.5f * len; // > 0 downstream of the lip
            const float across = std::abs(dir.x * (p.y - s.a.y) - dir.y * (p.x - s.a.x));
            w = along < 0.0f ? s.wa : s.wb;
            if (along >= 0.0f && along < 4.0f / voxelSize_ && across < r * 1.05f + 0.3f / voxelSize_ && scale > 0.5f) {
                out.fallTop = std::max(out.fallTop, s.wa);
                out.fallDist = std::min(out.fallDist, along);
            }
            const float reachFoam = r * 1.5f + curtainFoam_;
            const float dl = glm::length(p - (s.a + dir * (0.5f * len)));
            if (along >= 0.0f && dl < reachFoam) out.foam = std::max(out.foam, (1.0f - dl / reachFoam) * scale);
        }
        // Bank width grows with the height of the terrain above the water: slopes of at most ~45 degrees instead of
        // gorges along every stream (steep walls remain where the valley is narrower than that, e.g. in mountains).
        float bank = (bankWidth_ + r * 1.5f + std::clamp((out.height - w) * bankSlope_, 0.0f, bankMax_)) * scale;
        const float gorge = std::max(glm::mix(s.ga, s.gb, u), glm::mix(s.walla, s.wallb, u));
        const float wallW = gorgeWall_ > 0.0f ? gorgeWall_ : bankWidth_ * 0.3f;
        if (gorge > 0.0f) bank = glm::mix(bank, wallW + r * 0.3f, gorge); // near-vertical walls
        const float zone = r + bank * 0.35f;
        if (s.beforeFall && glm::dot(p - s.lipP, s.lipD) > 0.0f) continue; // the pool below a fall is not ours
        shore.near(dist - zone, w, scale);
        if (dist >= zone) shore.rim = std::max(shore.rim, w + bankHeight_ - (rimSlope + rimCurve * (dist - zone)) * (dist - zone));
        else {
            shore.water = std::max(shore.water, w);
            if (s.still) out.lake = 1.0f; // standing water (D-G28)
        }
        if (dist > r + bank) continue;
        const float depth = (glm::mix(s.da, s.db, u) + plungeDepth_ * plunge) * scale;
        float carved;
        if (dist < r) {
            const float q = dist / r;
            carved = w - depth * (1.0f - q * q);
        } else {
            // Banks: slope from just above the water up to the natural terrain.
            carved = glm::mix(w + bankHeight_, out.height, smooth01(0.0f, 1.0f, (dist - r) / bank));
        }
        if (carved < out.height) out.height = carved;
        const float infl = (1.0f - smooth01(r, r + bank, dist)) * scale;
        if (infl > out.river) {
            out.river = infl;
            out.width = r * 2.0f;
        }
    }
    // Karst springs (D-G14): a round pot with steep sides; the rim stands a little above the water.
    if (!t.springBuckets.empty())
        for (int si : t.springBuckets[bi + bj * t.bucketsPerSide]) {
            const Spring& sp = t.springs[si];
            const float d = glm::length(p - sp.center);
            const float r = sp.radius * (1.0f + 0.12f * (valueNoise(x, z, 2.0 / voxelSize_, 0x5B2) - 0.5f));
            if (d > r + springRim_ + bankWidth_) continue;
            out.spring = std::max(out.spring, (1.0f - smooth01(r, r + springRim_, d)) * scale);
            shore.near(d - r, sp.level, scale);
            if (d < r) {
                shore.water = std::max(shore.water, sp.level);
                const float q = d / r;
                out.height = std::min(out.height, sp.level - sp.depth * std::sqrt(std::max(0.0f, 1.0f - q * q * q * q)) * scale);
            } else {
                shore.rim = std::max(shore.rim, sp.level + bankHeight_ - (rimSlope + rimCurve * (d - r)) * (d - r));
            }
        }
}

int Hydrology::tilesAt(double x, double z, std::shared_ptr<const Tile>* tiles, float* weights) const {
    // Tiles touching the column, with blend weights near tile borders (product of one weight per axis).
    const i64 tileVox = static_cast<i64>(coreCells_) * cellVox_;
    auto axis = [&](double v, i64* ts, float* ws) {
        const i64 t = static_cast<i64>(std::floor(v / static_cast<double>(tileVox)));
        const float l = static_cast<float>(v - static_cast<double>(t * tileVox));
        ts[0] = t, ws[0] = 1.0f;
        if (seamBlend_ <= 0.0f) return 1;
        if (l < seamBlend_) {
            ws[0] = smooth01(-1.0f, 1.0f, l / seamBlend_);
            ts[1] = t - 1, ws[1] = 1.0f - ws[0];
            return 2;
        }
        if (l > static_cast<float>(tileVox) - seamBlend_) {
            ws[1] = smooth01(-1.0f, 1.0f, (l - static_cast<float>(tileVox)) / seamBlend_);
            ts[1] = t + 1, ws[0] = 1.0f - ws[1];
            return 2;
        }
        return 1;
    };
    i64 txs[2], tzs[2];
    float wxs[2], wzs[2];
    const int nx = axis(x, txs, wxs), nz = axis(z, tzs, wzs);
    int count = 0;
    for (int a = 0; a < nz; ++a)
        for (int b = 0; b < nx; ++b) {
            const float w = wxs[b] * wzs[a];
            if (w <= 0.0f) continue;
            tiles[count] = tile(txs[b], tzs[a]);
            weights[count++] = w;
        }
    return count;
}

Hydrology::Sample Hydrology::sample(double x, double z, float h) const {
    Sample out;
    out.height = h;
    if (!enabled_) return out;
    std::shared_ptr<const Tile> tiles[4];
    float weights[4];
    const int count = tilesAt(x, z, tiles, weights);

    // Coarse fields: erosion delta, wetness, lake distance and surface (bilinear, blended across tiles).
    float delta = 0.0f, wet = 0.0f, lakeDist = 0.0f, levelSum = 0.0f, levelW = 0.0f;
    float flow = 0.0f, waterDist = 0.0f, scree = 0.0f, flood = 0.0f, position = 0.0f;
    vec2 grad(0.0f);
    float ground = 0.0f, groundW = 0.0f; // D-G48
    float stage = 0.0f, stageW = 0.0f, stageLo = 1e30f, stageHi = -1e30f, share = 1.0f; // D-W51
    float sill = 255.0f, loss = 0.0f, reached = 0.0f; // D-W55
    for (int c = 0; c < count; ++c) {
        const Tile& t = *tiles[c];
        const float tw = weights[c];
        const int n = t.n;
        const double gx = (x - t.x0) / cellVox_, gz = (z - t.z0) / cellVox_;
        const int i = std::clamp(static_cast<int>(std::floor(gx)), 0, n - 2);
        const int j = std::clamp(static_cast<int>(std::floor(gz)), 0, n - 2);
        const float fx = std::clamp(static_cast<float>(gx - i), 0.0f, 1.0f), fz = std::clamp(static_cast<float>(gz - j), 0.0f, 1.0f);
        const int k = i + j * n;
        const int ks[4] = {k, k + 1, k + n, k + n + 1};
        const float bw[4] = {(1 - fx) * (1 - fz), fx * (1 - fz), (1 - fx) * fz, fx * fz};
        float lw = 0.0f, ls = 0.0f;
        for (int q = 0; q < 4; ++q) {
            delta += tw * bw[q] * t.delta[ks[q]];
            wet += tw * bw[q] * t.wet[ks[q]] / 255.0f;
            lakeDist += tw * bw[q] * t.lakeDist[ks[q]];
            flow += tw * bw[q] * t.flow[ks[q]] / 255.0f;
            scree += tw * bw[q] * t.scree[ks[q]] / 255.0f;
            position += tw * bw[q] * t.position[ks[q]] / 127.0f;
            if (!t.flood.empty()) flood += tw * bw[q] * t.flood[ks[q]] / 255.0f;
            grad += tw * bw[q] * vec2(t.gradX[ks[q]], t.gradZ[ks[q]]) / 127.0f;
            waterDist += tw * bw[q] * (t.waterDist[ks[q]] == 255 ? waterCap_ + 2.0f : t.waterDist[ks[q]] / 16.0f);
            if (t.lakeLevel[ks[q]] != NONE) lw += bw[q], ls += bw[q] * t.lakeLevel[ks[q]];
        }
        if (lw > 0.0f) levelSum += tw * ls / lw, levelW += tw;
        if (!t.seaSill.empty()) // D-W55: the lowest way in counts (a cliff next to the beach holds nothing back)
            for (int q = 0; q < 4; ++q)
                if (const float w = tw * bw[q], from = static_cast<float>(t.seaSill[ks[q]]); w > 0.0f && from < 255.0f)
                    sill = std::min(sill, from), loss += w * static_cast<float>(t.seaLoss[ks[q]]), reached += w;
        if (!t.stage.empty()) { // D-W51
            float sw = 0.0f, ss = 0.0f;
            for (int q = 0; q < 4; ++q) {
                if (t.stage[ks[q]] != NONE) sw += bw[q], ss += bw[q] * t.stage[ks[q]];
                out.stage.gain += tw * bw[q] * t.stageGain[ks[q]] / 255.0f, out.stage.low += tw * bw[q] * t.stageLow[ks[q]] / 255.0f;
            }
            if (sw > 0.001f) stage += tw * ss / sw, stageW += tw, stageLo = std::min(stageLo, ss / sw), stageHi = std::max(stageHi, ss / sw), share = std::min(share, tw);
        }
        if (!t.wetInside.empty() && !t.coarse.empty()) { // quadratic B-spline: bilinear ground would show the cells as facets in a level mire
            const int ci = std::clamp(static_cast<int>(std::lround(gx)), 1, n - 2), cj = std::clamp(static_cast<int>(std::lround(gz)), 1, n - 2);
            const float u = static_cast<float>(gx - ci), v = static_cast<float>(gz - cj);
            const float wu[3] = {0.5f * (0.5f - u) * (0.5f - u), 0.75f - u * u, 0.5f * (0.5f + u) * (0.5f + u)}, wv[3] = {0.5f * (0.5f - v) * (0.5f - v), 0.75f - v * v, 0.5f * (0.5f + v) * (0.5f + v)};
            for (int b = 0; b < 3; ++b)
                for (int a = 0; a < 3; ++a) {
                    const int m = ci + a - 1 + (cj + b - 1) * n;
                    ground += tw * wu[a] * wv[b] * t.coarse[m], out.wetInside += tw * wu[a] * wv[b] * t.wetInside[m] * 0.1f * cellVox_;
                }
            groundW += tw;
        }
    }
    out.height = h + delta;
    out.wet = wet;
    if (groundW > 0.999f) out.ground = ground;
    out.flow = flow;
    out.scree = scree;
    out.position = position;
    out.flood = flood;
    out.gradient = grad;
    out.waterDist = waterDist >= waterCap_ ? 1e9f : waterDist * cellVox_;
    Shore shore;
    shore.range = 10.0f / voxelSize_;
    if (levelW > 0.0f) {
        const float level = levelSum / levelW;
        // Irregular zone border: a straight rim would show wherever the fine terrain stays below the lake level.
        const float reach = lakeReach_ + (valueNoise(x, z, 3.0 * cellVox_, 0x5A0E) - 0.5f) * 1.5f;
        shore.near((lakeDist - reach) * cellVox_, level, std::min(1.0f, 2.0f * levelW));
        if (lakeDist <= reach) {
            shore.water = level;
            out.lake = 1.0f;
        } else {
            shore.rim = level + bankHeight_ - shoreSlope_ * (lakeDist - reach) * cellVox_;
        }
    }
    for (int c = 0; c < count; ++c) sampleRivers(*tiles[c], x, z, weights[c], out, shore);
    // Watertight: a column inside a water zone is water where its ground lies below the level; any other column is
    // raised to the rim of nearby water bodies, so water never ends in a vertical face above lower dry ground.
    out.water = shore.water;
    if (!(shore.water > out.height)) out.height = std::max(out.height, shore.rim);
    if (reached > 0.0f) out.stage.seaSill = sill * 0.025f, out.stage.seaLoss = loss / reached * 0.025f;
    // Water stage (D-W51): close to the water its own level counts, further out the one of the cells. A river is known for at
    // least bankWidth + a cell beyond its zone (addSegment).
    const float m = 1.0f / voxelSize_, away = std::max(shore.edge, 0.0f);
    if (stageHi > stageLo) { // tiles that put the same brook at different heights: the water stays as it is there
        const float calm = 1.0f - smooth01(0.4f * m, 1.2f * m, stageHi - stageLo) * smooth01(0.0f, 0.01f, share);
        out.stage.gain *= calm, out.stage.low *= calm;
    }
    if (shore.water > -1e29f) {
        out.stage.base = shore.water, out.stage.own = true;
    } else if (shore.weights > 0.0f || stageW > 0.0f) {
        const float cells = stageW > 0.0f ? stage / stageW : NONE;
        const float level = shore.weights > 0.0f ? shore.levels / shore.weights : cells;
        if (cells == NONE) out.stage.base = level - 0.5f * std::max(away - 2.0f * m, 0.0f);
        else out.stage.base = glm::mix(level, cells, smooth01(1.5f * m, shore.range, away));
        out.stage.dip = std::min(0.75f * away * voxelSize_, 1.2f);
    }
    return out;
}

void Hydrology::springsNear(double x0, double z0, double x1, double z1, std::vector<Spring>& out) const {
    if (!enabled_ || !springsOn_) return;
    const double tileVox = static_cast<double>(coreCells_) * cellVox_;
    for (i64 tz = static_cast<i64>(std::floor(z0 / tileVox)); tz <= static_cast<i64>(std::floor(z1 / tileVox)); ++tz)
        for (i64 tx = static_cast<i64>(std::floor(x0 / tileVox)); tx <= static_cast<i64>(std::floor(x1 / tileVox)); ++tx) {
            const auto t = tile(tx, tz);
            const double cx0 = static_cast<double>(tx) * tileVox, cz0 = static_cast<double>(tz) * tileVox;
            for (const Spring& sp : t->springs)
                if (sp.center.x >= cx0 && sp.center.x < cx0 + tileVox && sp.center.y >= cz0 && sp.center.y < cz0 + tileVox &&
                    sp.center.x >= x0 && sp.center.x <= x1 && sp.center.y >= z0 && sp.center.y <= z1)
                    out.push_back(sp);
        }
}

void Hydrology::fallsNear(double x0, double z0, double x1, double z1, std::vector<Fall>& out) const {
    if (!enabled_ || !fallsOn_) return;
    const double tileVox = static_cast<double>(coreCells_) * cellVox_;
    for (i64 tz = static_cast<i64>(std::floor(z0 / tileVox)); tz <= static_cast<i64>(std::floor(z1 / tileVox)); ++tz)
        for (i64 tx = static_cast<i64>(std::floor(x0 / tileVox)); tx <= static_cast<i64>(std::floor(x1 / tileVox)); ++tx) {
            const auto t = tile(tx, tz);
            for (const Fall& f : t->falls)
                if (f.lip.x >= x0 && f.lip.x <= x1 && f.lip.y >= z0 && f.lip.y <= z1) out.push_back(f);
        }
}

void Hydrology::mouthsNear(double x0, double z0, double x1, double z1, std::vector<Mouth>& out) const {
    if (!enabled_) return;
    const double tileVox = static_cast<double>(coreCells_) * cellVox_;
    for (i64 tz = static_cast<i64>(std::floor(z0 / tileVox)); tz <= static_cast<i64>(std::floor(z1 / tileVox)); ++tz)
        for (i64 tx = static_cast<i64>(std::floor(x0 / tileVox)); tx <= static_cast<i64>(std::floor(x1 / tileVox)); ++tx) {
            const auto t = cachedTile(tx, tz);
            for (const Mouth& m : t->mouths)
                if (m.p.x >= x0 && m.p.x <= x1 && m.p.y >= z0 && m.p.y <= z1) out.push_back(m);
        }
}

} // namespace vox

