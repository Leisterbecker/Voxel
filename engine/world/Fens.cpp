// Fens (D-G58): level basins fed by ground water, from kettle holes of less than a hectare to lowlands of about 100 km2.
// Each is a landform of its own, part of the base terrain the hydrology sees: a gently tilted floor laid into land that
// is already low and gentle. The outline is not drawn, it follows the terrain: what rises above the floor stays dry land
// with bays and headlands, what lies a little below is filled up with peat. The hydrology is told which cells are wet
// (`fenMarsh`), Bogs.cpp shapes the surface, `fenBiome` chooses what grows where.
//
// One candidate at most per cell of three grids, and it lies wholly inside its cell, so a position looks at three cells.
// Climate, rock and landscape at the centre decide how likely it is, the relief around it whether there is room for it.
// Settings: worldgen.json "fens". Only with the planet map.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

using glm::smoothstep;

namespace vox {

namespace {
constexpr int PLACES[3] = {7, 7, 28}; // tried per fen, by grid
constexpr float FRAY = 1.65f; // the outline wanders up to this many radii out
struct LastFen {             // the fen this thread asked for last, per grid: no lock for the next column
    u64 generation = 0;
    i64 cx = 0, cz = 0;
    const void* fen = nullptr;
};
thread_local LastFen lastFen[3];
} // namespace

void WorldGenerator::loadFens(const nlohmann::json& def) {
    FenParams& p = fens_;
    p.enabled = planet_ && rockMap_ && def.value("enabled", false);
    if (!p.enabled) return;
    static std::atomic<u64> generation{1};
    p.generation = generation.fetch_add(1);
    const float toVox = 1.0f / voxelSize_;
    const auto& grids = def.at("grids");
    if (grids.size() != 3) throw std::runtime_error("fens: three grids expected (small, medium, large)");
    const auto pair = [](const nlohmann::json& j, const char* key) { return vec2(j.at(key)[0].get<float>(), j.at(key)[1].get<float>()); };
    for (int i = 0; i < 3; ++i) {
        const auto& g = grids[i];
        FenParams::Grid& o = p.grid[i];
        o.cell = g.at("cellSize").get<double>() * toVox;
        o.chance = g.at("chance").get<float>();
        o.area = pair(g, "hectares"), o.stretch = pair(g, "stretch");
        o.slope = g.at("slope").get<float>(), o.relief = g.at("relief").get<float>() * toVox;
        o.skew = g.value("skew", 1.0f);
        const float reach = std::sqrt(o.area.y * 1e4f / 3.14159f * o.stretch.y) * FRAY * toVox;
        if (2.0 * reach > o.cell) throw std::runtime_error("fens: the largest fen of a grid does not fit into its cell");
    }
    p.humidity = pair(def, "humidity");
    p.minMean = def.value("minMean", p.minMean);
    p.startFree = def.value("startFree", 6000.0f) * toVox;
    p.boost = def.value("boost", p.boost);
    p.islands = pair(def, "islands");
}

const WorldGenerator::Fen& WorldGenerator::fenOf(int grid, i64 cx, i64 cz) const {
    LastFen& last = lastFen[grid];
    if (last.fen && last.generation == fens_.generation && last.cx == cx && last.cz == cz) return *static_cast<const Fen*>(last.fen);
    const u64 key = hashCombine(hash3(cx, grid, cz, 0xFE45), static_cast<u64>(seed_));
    const Fen* found = nullptr;
    {
        std::lock_guard lock(settlementMutex_);
        if (auto it = fenCache_.find(key); it != fenCache_.end()) found = it->second.get();
    }
    if (!found) {
        auto f = std::make_unique<Fen>(makeFen(grid, cx, cz, key));
        std::lock_guard lock(settlementMutex_);
        found = fenCache_.emplace(key, std::move(f)).first->second.get();
    }
    last = {fens_.generation, cx, cz, found};
    return *found;
}

WorldGenerator::Fen WorldGenerator::makeFen(int grid, i64 cx, i64 cz, u64 key) const {
    const FenParams& p = fens_;
    const FenParams::Grid& g = p.grid[grid];
    Fen f;
    const auto roll = [&](int k) { return hashToFloat(hashCombine(key, static_cast<u64>(k))); };
    if (roll(1) >= g.chance * p.boost) return f; // cheapest test first: `boost` is the most the place can add
    const float toVox = 1.0f / voxelSize_;
    // Many small ones, few large ones: areas spread evenly over the orders of magnitude.
    const float hectares = g.area.x * std::pow(g.area.y / g.area.x, std::pow(roll(2), g.skew));
    const float stretch = glm::mix(g.stretch.x, g.stretch.y, roll(3));
    const float radius = std::sqrt(hectares * 1e4f / 3.14159f) * toVox;
    f.length = radius * std::sqrt(stretch), f.width = radius / std::sqrt(stretch);
    f.reach = f.length * FRAY;
    const double room = g.cell - 2.0 * f.reach;
    float plain = 0.0f; // of a great river, highest value seen
    const auto ground = [&](dvec2 at) {
        Raw q = sampleRaw(at.x, at.y, false);
        if (grid > 0) q.hills = 0.0f, q.mount = -1.0f, q.detail = 0.0f;
        float mm;
        const float v = singleForms(at.x, at.y, mesaHeight(at.x, at.y, baseHeight(q, mm)), q);
        GreatRivers::Site s;
        if (!greatRiverAt(at.x, at.y, v, s)) return v;
        plain = std::max(plain, s.plain);
        return s.ground / voxelSize_ + seaLevel_;
    };
    // Mires gather where the water does: of a few places in the cell the lowest and most even one.
    float best = 1e30f;
    for (int k = 0; k < PLACES[grid]; ++k) {
        const dvec2 c(cx * g.cell + f.reach + room * roll(20 + 2 * k), cz * g.cell + f.reach + room * roll(21 + 2 * k));
        if (glm::length(c) < f.reach + p.startFree) continue; // the land around the start stays as it is
        plain = 0.0f;
        float low = 1e30f, high = -1e30f, sum = 0.0f;
        for (int i = 0; i < 9; ++i) {
            const double a = 0.7854 * i, d = i < 8 ? 0.8 * radius : 0.0;
            const float v = ground(c + dvec2(std::cos(a), std::sin(a)) * d);
            low = std::min(low, v), high = std::max(high, v), sum += v / 9.0f;
        }
        if (low < seaLevel_ + 2.0f * toVox || plain > 0.2f) continue; // the flood plains of great rivers have their own land
        if (const float score = high - low + 0.5f * sum; score < best) best = score, f.center = c;
    }
    if (best > 1e29f) return f;

    const Raw r = sampleRaw(f.center.x, f.center.y, true);
    if (r.planet < seaLevel_ + 6.0f * toVox || r.coast > -1.5f) return f;
    const float mean = r.tSea - lapseVox_ * std::max(r.planet, 0.0f);
    const float humidity = r.precip / (20.0f * std::max(mean, 0.0f) + 200.0f);
    if (mean < p.minMean || humidity < p.humidity.x) return f;
    if (zoneSwap(wetlandBiome_, r, r.planet, 0.0f) != wetlandBiome_) return f; // swamps of warm climates
    // Ground water needs loose or tight ground; karst swallows it. Landscapes with moors have more fens.
    const RockType& rock = rocks_[rockTypeAt(f.center.x, f.center.y)];
    if (rock.relief.city > 0.0f) return f; // rock cities stand on dry sandstone
    float share = smoothstep(p.humidity.x, p.humidity.y, humidity) * std::clamp(0.35f + 0.65f * rock.bog, 0.4f, 1.25f);
    if (r.land.n) share *= 1.0f + (p.boost / 1.25f - 1.0f) * std::min(landBlend(r.land, [](const LandFx& fx) { return 1.6f * fx.water.fen + 1.2f * fx.water.bog; }), 1.0f);
    if (roll(1) >= g.chance * std::min(share, p.boost)) return f;

    // Broad shape of the land: the least-squares plane through samples of the footprint, then how far they scatter.
    // Long fens lie along the valley: across the steepest rise of the land around them.
    const double e = 0.7 * f.length;
    const vec2 rise(ground(f.center + dvec2(e, 0)) - ground(f.center - dvec2(e, 0)), ground(f.center + dvec2(0, e)) - ground(f.center - dvec2(0, e)));
    const float angle = glm::length(rise) > 1e-3f ? std::atan2(rise.x, -rise.y) + 0.5f * (roll(6) - 0.5f) : 6.2832f * roll(6);
    f.along = vec2(std::cos(angle), std::sin(angle));
    constexpr int N = 7;
    std::array<float, N * N> h;
    std::array<dvec2, N * N> at;
    int count = 0;
    double sh = 0, sx = 0, sz = 0, sxx = 0, szz = 0, sxz = 0, shx = 0, shz = 0;
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const float u = (2.0f * i / (N - 1) - 1.0f) * 0.95f, v = (2.0f * j / (N - 1) - 1.0f) * 0.95f;
            if (u * u + v * v > 1.0f) continue;
            const vec2 d = f.along * (u * f.length) + vec2(-f.along.y, f.along.x) * (v * f.width);
            at[count] = d, h[count] = ground(f.center + dvec2(d));
            const double y = h[count];
            sh += y, sx += d.x, sz += d.y, sxx += double(d.x) * d.x, szz += double(d.y) * d.y, sxz += double(d.x) * d.y, shx += y * d.x, shz += y * d.y;
            ++count;
        }
    const double cxx = sxx - sx * sx / count, czz = szz - sz * sz / count, cxz = sxz - sx * sz / count;
    const double cx1 = shx - sh * sx / count, cz1 = shz - sh * sz / count, det = std::max(cxx * czz - cxz * cxz, 1e-6);
    vec2 tilt(static_cast<float>((cx1 * czz - cz1 * cxz) / det), static_cast<float>((cz1 * cxx - cx1 * cxz) / det));
    if (const float t = glm::length(tilt); t > g.slope) tilt *= g.slope / t;
    f.tilt = tilt;
    for (int k = 0; k < count; ++k) h[k] -= tilt.x * static_cast<float>(at[k].x) + tilt.y * static_cast<float>(at[k].y);
    std::sort(h.begin(), h.begin() + count);
    const float spread = h[count * 4 / 5] - h[count / 5];
    if (spread > g.relief) return f; // hills: no room for a level basin
    f.level = h[count * (grid == 2 ? 3 : 4) / 10];
    if (h[0] < seaLevel_ + 2.0f * toVox) return f;
    // Smaller fens keep away from the larger ones.
    for (int k = grid + 1; k < 3; ++k) {
        const double s = p.grid[k].cell;
        for (i64 z = static_cast<i64>(std::floor((f.center.y - f.reach) / s)); z <= static_cast<i64>(std::floor((f.center.y + f.reach) / s)); ++z)
            for (i64 x = static_cast<i64>(std::floor((f.center.x - f.reach) / s)); x <= static_cast<i64>(std::floor((f.center.x + f.reach) / s)); ++x)
                if (const Fen& big = fenOf(k, x, z); big.valid && glm::distance(big.center, f.center) < static_cast<double>(big.reach + f.reach)) return f;
    }
    f.radius = radius * voxelSize_;
    // How far above and below the floor the land is levelled: wide basins sit in wide swells.
    f.range = std::clamp(std::max(f.radius / 900.0f, spread * voxelSize_ / 8.0f), 0.35f, 12.0f);
    f.lime = rock.lime ? 1.0f : roll(7) < 0.35f ? 0.7f : 0.0f; // chalky till makes calcareous fens, too
    // The lowlands of the largest ones are plains: what stands above most of the land in reach stays as a hill.
    if (grid == 2) f.plain = (h[count * 17 / 20] - f.level) * voxelSize_, f.fill = std::max((f.level - h[count / 20]) * voxelSize_, 20.0f);
    f.seed = hashCombine(key, 0x5EED);
    f.valid = true;
    return f;
}

bool WorldGenerator::fenAt(double x, double z, FenSite& out) const {
    if (!fens_.enabled) return false;
    struct Last {
        u64 generation = 0;
        double x = 0.0, z = 0.0;
        bool found = false;
        FenSite site;
    };
    thread_local Last last; // compose() asks several times for one column
    if (last.generation != fens_.generation || last.x != x || last.z != z) {
        last.site = {};
        last.found = findFen(x, z, last.site);
        last.generation = fens_.generation, last.x = x, last.z = z;
    }
    if (last.found) out = last.site;
    return last.found;
}

bool WorldGenerator::findFen(double x, double z, FenSite& out) const {
    for (int i = 2; i >= 0; --i) {
        const double s = fens_.grid[i].cell;
        const Fen& f = fenOf(i, static_cast<i64>(std::floor(x / s)), static_cast<i64>(std::floor(z / s)));
        if (!f.valid) continue;
        const vec2 d(dvec2(x, z) - f.center);
        if (glm::dot(d, d) >= f.reach * f.reach) continue;
        const float u = glm::dot(d, f.along) / f.length, v = (d.y * f.along.x - d.x * f.along.y) / f.width;
        const float size = std::sqrt(f.length * f.width);
        const float q = std::sqrt(u * u + v * v) * (1.0f + 0.23f * vnoiseTurned(x, z, size * 0.75f, f.seed) + 0.11f * vnoiseTurned(x, z, size * 0.27f, f.seed + 1) + 0.05f * vnoise(x, z, size * 0.1f, f.seed + 6));
        if (q >= 1.0f) continue;
        out.fen = &f;
        out.in = 1.0f - smoothstep(0.78f, 1.0f, q);
        out.floor = f.level + glm::dot(f.tilt, d);
        out.island = 0.0f;
        if (f.radius > 350.0f && out.in > 0.6f) { // sandy rises that the peat never covered
            const float mpv = 1.0f / voxelSize_;
            const float n = vnoiseTurned(x, z, 170.0f * mpv, f.seed + 2) + 0.35f * vnoiseTurned(x, z, 48.0f * mpv, f.seed + 3) + 0.3f * vnoise(x, z, 900.0f * mpv, f.seed + 4);
            out.island = smoothstep(0.66f, 1.1f, n) * smoothstep(0.6f, 0.9f, out.in);
        }
        return true;
    }
    return false;
}

float WorldGenerator::fenGround(double x, double z, float h, const Raw& r, float plain) const {
    FenSite s;
    if (!fenAt(x, z, s)) return h;
    const float m = 1.0f / voxelSize_;
    float broad = h; // the land without its hills: they would cut a wide floor into specks
    if (s.fen->radius > 260.0f) {
        Raw q = r;
        q.hills = 0.0f, q.mount = -1.0f;
        float mm;
        broad += baseHeight(q, mm) - baseHeight(r, mm);
    }
    const float d = (broad - s.floor) * voxelSize_; // m above the floor
    const float k = s.fen->range;
    const float up = s.fen->plain, fill = up > 0.0f ? s.fen->fill : 13.0f * std::min(k, 3.0f);
    const float level = s.in * (1.0f - smoothstep(0.1f, 0.5f, plain)) * (up > 0.0f ? 1.0f - smoothstep(2.0f * up + 6.0f, 4.0f * up + 20.0f, d) : 1.0f - smoothstep(4.0f * k, 11.0f * k, d)) *
                        smoothstep(-2.0f * fill, -fill, d);
    if (level <= 0.0f) return h;
    float side = d > 0.0f ? d * smoothstep(1.2f * k, 8.0f * k, d) : 0.0f;
    if (const float t = d - up; up > 0.0f) side = t > 0.0f ? t * t / (t + 0.5f * up + 3.0f) : 0.0f;
    const float target = s.floor + (side + glm::mix(fens_.islands.x, fens_.islands.y, std::clamp(0.5f + 0.6f * vnoise(x, z, 700.0f * m, s.fen->seed + 5), 0.0f, 1.0f)) * s.island) * m + 0.02f * (h - broad);
    return glm::mix(h, target, level);
}

// Wetness (0..1) of the cells of a hydrology tile; h = base terrain. False if no fen touches the grid.
bool WorldGenerator::fenMarsh(float* out, const float* h, i64 x0, i64 z0, int n, int step) const {
    if (!fens_.enabled) return false;
    bool any = false;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const size_t k = static_cast<size_t>(j) * n + i;
            FenSite s;
            out[k] = 0.0f;
            if (!fenAt(static_cast<double>(x0 + static_cast<i64>(i) * step), static_cast<double>(z0 + static_cast<i64>(j) * step), s) || s.in < 0.3f) continue;
            const float above = (h[k] - s.floor) * voxelSize_;
            out[k] = 0.95f * smoothstep(0.3f, 0.75f, s.in) * (1.0f - smoothstep(0.55f, 1.3f, above)) * smoothstep(-6.0f, -2.0f, above);
            any = any || out[k] > 0.0f;
        }
    return any;
}

// What grows where: rings from the edge, then a mosaic whose patches grow with the fen.
int WorldGenerator::fenBiome(double x, double z, const FenSite& s, float inside, float* reedy) const {
    const BogParams& b = bogs_;
    const Fen& f = *s.fen;
    const float mpv = 1.0f / voxelSize_;
    const float size = std::clamp(std::sqrt(f.radius / 700.0f), 0.28f, 1.7f);
    const auto n = [&](float scale, u64 k) { return vnoiseTurned(x, z, scale * size * mpv, f.seed + k) + 0.22f * vnoiseTurned(x, z, scale * size * 0.22f * mpv, f.seed + k + 1); };
    const float edge = inside - 11.0f * n(70.0f, 10);
    const float wood = n(520.0f, 20), wet = n(430.0f, 30), mix = n(260.0f, 40), rare = n(240.0f, 50);
    if (reedy) *reedy = wet;
    if (f.radius > 120.0f && edge < 34.0f * size && wood < 0.25f) return edge < 12.0f || wood < -0.1f ? b.moorGrass : b.willow; // drier margin
    if (wood > 0.38f) return wood < 0.5f ? b.willow : b.carr; // carr woodland behind a mantle of willows
    if (wet > 0.3f) return wet < 0.42f && rare > 0.2f ? b.iris : b.reed;
    if (rare > 0.6f) return b.iris;
    if (f.lime > 0.0f) {
        if (wet < -0.42f) return b.sawSedge;
        if (mix < -0.3f * f.lime) return rare < -0.35f ? b.orchid : b.brownMoss;
    } else if (rare < -0.72f) return b.orchid;
    if (mix > 0.05f) return b.sedge;
    return b.fen;
}

// Stems of closed stands. Every level asks the same noise for gaps and heights, so the outline stays when a level takes over;
// coarse voxels are filled more often, as one of them covers many stems.
void WorldGenerator::growThickets(MaterialId* ws, int level, const i64vec3& origin, const Column& col) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const float yMin = static_cast<float>(origin.y);
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            const int ci = x + z * N;
            const SurfaceBiome& biome = surface_[col.biome[ci]];
            const SurfaceBiome::Thicket& t = biome.thicket;
            if (t.materials.empty() || level < t.fromLevel || (col.flags[ci] & (COL_PATH | COL_RIVERBED | COL_COBBLE))) continue;
            const float h = col.height[ci], water = col.water[ci];
            if (water - h > t.wade || col.slope[ci] > biome.cliffSlope) continue;
            const i64 wx = origin.x + x * step, wz = origin.z + z * step;
            const u64 hs = hash2(wx, wz, static_cast<u64>(seed_) ^ 0x7C1C);
            const float fill = 1.0f - std::pow(1.0f - t.density, static_cast<float>(1 << std::min(level, 3)));
            if (hashToFloat(hs) > fill) continue;
            const double x0 = static_cast<double>(wx), z0 = static_cast<double>(wz);
            const float gap = vnoise(x0, z0, t.scale, 0x7C1D) + 0.35f * vnoise(x0, z0, 0.3f * t.scale, 0x7C1E);
            float in = smoothstep(-0.18f, 0.18f, gap + 1.5f * t.share - 0.75f);
            if (const u16 spot = col.spot[ci]) in *= std::min(spotKinds_[spot - 1].grass, 1.0f);
            if ((col.flags[ci] & COL_TRAIL) || in < 0.05f || hashToFloat(hashCombine(hs, 1)) > in) continue;
            const float wave = std::clamp(0.5f + 0.7f * vnoise(x0, z0, 2.6f * t.scale, 0x7C1F), 0.0f, 1.0f);
            const float tall = glm::mix(t.height.x, t.height.y, wave) * (0.55f + 0.45f * in) * (0.8f + 0.4f * hashToFloat(hashCombine(hs, 2)));
            const float base = std::max(h, water);
            const int first = static_cast<int>(std::ceil((h - yMin) / static_cast<float>(step) - 0.5f));
            const int end = static_cast<int>(std::ceil((base + tall - yMin) / static_cast<float>(step) - 0.5f));
            if (end <= 0 || first >= N || (first > 0 && ws[voxelIndex(x, first - 1, z)] == AIR)) continue; // cave opening
            const u64 clump = hash2(floorDiv(wx, static_cast<i64>(9)), floorDiv(wz, static_cast<i64>(9)), 0x7C20);
            const MaterialId stem = t.materials[(hashToFloat(hashCombine(hs, 3)) < 0.6f ? clump >> 8 : hs >> 20) % t.materials.size()];
            const bool head = t.head != AIR && level <= 1 && hashToFloat(hashCombine(hs, 4)) < 0.35f;
            for (int y = std::max(first, 0); y < std::min(end, N); ++y) {
                MaterialId& m = ws[voxelIndex(x, y, z)];
                const bool dry = yMin + (static_cast<float>(y) + 0.5f) * static_cast<float>(step) >= water;
                if (dry ? m == AIR || y < first + 3 : level == 0) m = head && y >= end - (level ? 1 : 2) ? t.head : stem;
            }
        }
}

} // namespace vox
