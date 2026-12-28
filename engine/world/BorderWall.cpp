// Old border wall (D-G41): a wall with ditch, wall-walk, patrol track and rubble that runs for many kilometres. Its line
// is a contour of a very wide noise, so any place can tell alone how far away the wall is; it survives in stretches and
// is broken down to rubble in others. Unlike other ruins it is no stamped model: the column pass marks where it stands
// (WallColumn), `generate` fills it with masonry of the local rock. Towers and gates are places (pointsOfInterest with
// seek "wall"). Data: worldgen.json "borderWall". Planet world only.
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/Planet.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace vox {

namespace {
constexpr double SEGMENT = 4.0; // m: the top of the wall is level this far, then steps with the ground
float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
// Gradient noise in double precision: the wall must not jitter a million metres from the origin.
double gradientNoise(double x, double z, u64 seed) {
    const double fx = std::floor(x), fz = std::floor(z), dx = x - fx, dz = z - fz;
    const auto corner = [&](int i, int j) {
        const double a = 6.283185307179586 * hashToFloat(hash2(static_cast<i64>(fx) + i, static_cast<i64>(fz) + j, seed));
        return std::cos(a) * (dx - i) + std::sin(a) * (dz - j);
    };
    const auto fade = [](double t) { return t * t * t * (t * (t * 6.0 - 15.0) + 10.0); };
    const double u = fade(dx), v = fade(dz);
    return glm::mix(glm::mix(corner(0, 0), corner(1, 0), u), glm::mix(corner(0, 1), corner(1, 1), u), v) * 1.41;
}
} // namespace

void WorldGenerator::loadBorderWall(const nlohmann::json& j) {
    WallDef& w = wall_;
    if (!planet_ || !j.value("enabled", true)) return;
    const float toVox = 1.0f / voxelSize_;
    w.scale = j.value("scale", 90000.0) * toVox;
    w.half = j.value("thickness", 2.4f) * 0.5f * toVox;
    w.height = j.value("height", 4.6f) * toVox;
    w.share = j.value("share", 0.4f);
    w.maxElevation = j.value("maxElevation", 1900.0f) * toVox;
    w.minTemperature = j.value("minTemperature", -2.0f);
    w.ditch = j.value("ditch", 1.5f) * toVox;
    if (j.contains("rubble")) {
        w.rubble = structures_.index(j["rubble"].get<std::string>());
        if (w.rubble < 0) throw std::runtime_error("worldgen.json: borderWall: unknown structure " + j["rubble"].get<std::string>());
    }
    // One contour passes this point (m), so that there is a wall within a day's walk of the start.
    w.through = dvec2(j.at("through")[0].get<double>(), j.at("through")[1].get<double>()) * static_cast<double>(toVox);
    w.offset = 0.0;
    w.offset = wallField(w.through);
    w.steepest = 3.2 / w.scale * (1.0 + 0.3 / 0.27 + 0.05 / 0.07);
    wallMoss_ = mats_.id("moss"), wallIvy_ = mats_.id("ivy");
    w.on = true;
}

float WorldGenerator::planetTemperature(dvec2 p) const { return planet_->climateAt(p.x, p.y).tempMean; }

double WorldGenerator::wallField(dvec2 p) const {
    const u64 s = static_cast<u64>(seed_) ^ 0xB0DE;
    const dvec2 q = p / wall_.scale;
    return gradientNoise(q.x, q.y, s) + 0.3 * gradientNoise(q.x / 0.27, q.y / 0.27, s + 1) + 0.05 * gradientNoise(q.x / 0.07, q.y / 0.07, s + 2) - wall_.offset;
}

WorldGenerator::WallLine WorldGenerator::wallLine(dvec2 p, double reach) const {
    WallLine l;
    if (!wall_.on) return l;
    l.value = wallField(p);
    if (std::abs(l.value) > reach * wall_.steepest) return l;
    const double e = 5.0 / voxelSize_;
    l.gradient = dvec2(wallField(p + dvec2(e, 0)) - wallField(p - dvec2(e, 0)), wallField(p + dvec2(0, e)) - wallField(p - dvec2(0, e))) / (2.0 * e);
    const double g = glm::length(l.gradient);
    if (g < 0.12 / wall_.scale || std::abs(l.value) > reach * g) return l; // saddles: two walls would meet
    l.near = true;
    return l;
}

// How much of the wall is left here, 0..1 (long stretches, planet map only).
float WorldGenerator::wallStretch(dvec2 p) const {
    const float home = static_cast<float>(1.0 - std::min(1.0, glm::length(p - wall_.through) * voxelSize_ / 14000.0));
    const float region = 0.5f + 0.5f * vnoise(p.x, p.y, 60000.0f / voxelSize_, 0xB0D1) + 0.9f * home;
    const float lasting = 0.5f + 0.5f * vnoise(p.x, p.y, 900.0f / voxelSize_, 0xB0D2);
    return smooth(1.0f - wall_.share, 1.0f - wall_.share + 0.12f, region) * smooth(0.1f, 0.42f, lasting + 0.12f * home);
}

// The same box is asked for every cell of every type in turn: the last answer is kept per thread.
bool WorldGenerator::wallNearBox(double x0, double z0, double x1, double z1) const {
    struct Last { const WorldGenerator* gen = nullptr; double a = 0, b = 0, c = 0, d = 0; bool near = false; };
    thread_local Last last;
    if (last.gen != this || last.a != x0 || last.b != z0 || last.c != x1 || last.d != z1) {
        const dvec2 mid((x0 + x1) * 0.5, (z0 + z1) * 0.5);
        const double r = glm::length(dvec2(x1 - x0, z1 - z0)) * 0.5 + 200.0 / voxelSize_; // a place on the wall with its path
        last = {this, x0, z0, x1, z1, wallLine(mid, r).near};
    }
    return last.near;
}

// A piece of 4 m, found by the axis the wall mostly follows, its index along it and roughly where it crosses.
const WorldGenerator::WallSegment& WorldGenerator::wallSegment(bool alongX, i64 index, double across) const {
    const SandScope still(0.0f); // remembered: dunes where they began (D-G51)
    const double len = SEGMENT / voxelSize_;
    const u64 key = hash3(index, alongX ? 1 : 0, static_cast<i64>(std::floor(across / (40.0 * len))), 0xB0D3);
    {
        std::lock_guard lock(wallMutex_);
        if (auto it = wallSegments_.find(key); it != wallSegments_.end()) return *it->second;
    }
    auto seg = std::make_unique<WallSegment>();
    const double at = (static_cast<double>(index) + 0.5) * len;
    dvec2 p = alongX ? dvec2(at, across) : dvec2(across, at);
    dvec2 normal(0.0);
    for (int k = 0; k < 6; ++k) { // onto the contour, along the other axis
        const WallLine l = wallLine(p, 60.0 * len);
        const double g = alongX ? l.gradient.y : l.gradient.x;
        if (!l.near || std::abs(g) < 1e-14) break;
        (alongX ? p.y : p.x) -= l.value / g;
        normal = glm::normalize(l.gradient);
    }
    p = glm::floor(p) + 0.5;
    seg->center = p;
    const float stretch = wallStretch(p);
    const auto look = [&](dvec2 q) { return compose(sampleRaw(q.x, q.y), q.x, q.y, false); };
    if (stretch > 0.0f && normal != dvec2(0.0)) {
        const Composed c = look(p);
        seg->ground = c.rawHeight;
        const dvec2 along(-normal.y, normal.x);
        const auto dry = [&](const Composed& q) { return q.river < 0.01f && q.rawHeight > std::max(seaLevel_, q.water) + 0.4f / voxelSize_; };
        int free = 0;
        for (int k = -3; k <= 3; ++k) {
            const dvec2 q = p + along * (k * 7.0 / voxelSize_);
            free += dry(look(q)) && dry(look(q + normal * (9.0 / voxelSize_)));
        }
        seg->ditch = smooth(0.55f, 1.0f, static_cast<float>(free) / 7.0f) * stretch;
        bool stands = dry(c) && glm::length(c.gradient) < 1.3f && c.rawHeight < wall_.maxElevation && c.biome != nivalBiome_;
        if (stands && planet_) {
            const dvec2 pp = planetPosition(p.x, p.y);
            stands = planetTemperature(pp) > wall_.minTemperature;
        }
        if (stands) { // other places are older or newer: the stones went into them
            std::vector<dvec3> circles;
            reservedCircles(p.x, p.y, p.x, p.y, circles, wall_.firstPlace);
            for (const dvec3& o : circles) stands &= glm::length(dvec2(o.x, o.y) - p) > o.z + 3.0 / voxelSize_;
        }
        const double m = 1.0 / voxelSize_;
        for (int t = wall_.firstPlace; stands && t < static_cast<int>(poiDefs_.size()); ++t) { // no wall, ditch or rubble inside a fort (D-G55)
            const PoiDef& d = poiDefs_[t];
            if (d.seek != PoiDef::Seek::Wall || d.joint.x <= 0.0f) continue;
            const double r = glm::length(d.joint);
            for (i64 cz = static_cast<i64>(std::floor((p.y - r) / d.cellSize)); cz <= static_cast<i64>(std::floor((p.y + r) / d.cellSize)); ++cz)
                for (i64 cx = static_cast<i64>(std::floor((p.x - r) / d.cellSize)); cx <= static_cast<i64>(std::floor((p.x + r) / d.cellSize)); ++cx)
                    if (poiReaches(t, cx, cz, p.x - r, p.y - r, p.x + r, p.y + r))
                        if (const Poi& o = poi(t, cx, cz); o.valid) stands &= !wallJoint(d, o).covers(p, -3.0 * m);
        }
        if (stands) {
            const float wear = 0.5f * vnoise(p.x, p.y, 70.0f / voxelSize_, 0xB0D4) + 0.35f * vnoise(p.x, p.y, 17.0f / voxelSize_, 0xB0D5);
            const float left = stretch * smooth(-0.42f, 0.02f, wear + 0.45f * stretch - 0.42f);
            seg->height = std::floor(wall_.height * left / 3.0f) * 3.0f;
            seg->rock = rockMap_ ? static_cast<u8>(rockTypeAt(p.x, p.y)) : 255;
            if (seg->height < 0.4f / voxelSize_) seg->height = 0.0f;
        } else {
            seg->ditch *= 0.0f;
        }
    }
    std::lock_guard lock(wallMutex_);
    auto [it, inserted] = wallSegments_.emplace(key, std::move(seg));
    return *it->second;
}

const WorldGenerator::WallSegment& WorldGenerator::wallSegmentAt(dvec2 p, const WallLine& l, dvec2* foot) const {
    const double g2 = glm::dot(l.gradient, l.gradient);
    const dvec2 q = p - l.gradient * (l.value / g2);
    if (foot) *foot = q;
    const bool alongX = std::abs(l.gradient.y) > std::abs(l.gradient.x);
    return wallSegment(alongX, static_cast<i64>(std::floor((alongX ? q.x : q.y) * voxelSize_ / SEGMENT)), alongX ? q.y : q.x);
}

// Ditch in front of the wall (the side where the field rises): how much lower the ground is, voxels.
float WorldGenerator::wallDitch(dvec2 p) const {
    const double m = 1.0 / voxelSize_;
    const WallLine l = wallLine(p, 11.0 * m);
    if (!l.near) return 0.0f;
    return ditchDepth(p, l);
}

float WorldGenerator::ditchDepth(dvec2 p, const WallLine& l) const {
    const double d = l.value / glm::length(l.gradient) * voxelSize_; // m
    if (d < 3.6 || d > 10.4) return 0.0f;
    const float bowl = smooth(3.6f, 6.2f, static_cast<float>(d)) * (1.0f - smooth(7.4f, 10.4f, static_cast<float>(d)));
    const float silted = 0.75f + 0.25f * vnoise(p.x, p.y, 14.0f / voxelSize_, 0xB0D6);
    return wallSegmentAt(p, l).ditch * wall_.ditch * bowl * silted;
}

WorldGenerator::WallJoint WorldGenerator::wallJoint(const PoiDef& d, const Poi& p) const {
    const Placement& a = p.members[0];
    WallJoint j{dvec2(a.anchor.x, a.anchor.z), d.pad * 0.8, dvec2(d.joint)};
    if (a.rotation & 1) std::swap(j.half.x, j.half.y);
    return j;
}

// Marks the cells of a column that the wall fills. `x0`, `z0` = first cell, voxels.
std::unique_ptr<WorldGenerator::WallColumn> WorldGenerator::wallColumn(int level, i64 x0, i64 z0, const float* height) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const double extent = N * step, m = 1.0 / voxelSize_;
    const dvec2 mid(static_cast<double>(x0) + extent * 0.5, static_cast<double>(z0) + extent * 0.5);
    const WallLine c = wallLine(mid, extent * 0.72 + wall_.half + 1.0 * m);
    if (!c.near) return nullptr;
    // Towers and gates: the wall ends at their outside.
    std::vector<WallJoint> towers;
    if (wall_.firstPlace < static_cast<int>(poiDefs_.size()))
        for (int t = wall_.firstPlace; t < static_cast<int>(poiDefs_.size()); ++t) {
            const PoiDef& d = poiDefs_[t];
            if (d.seek != PoiDef::Seek::Wall) continue;
            const double r = 8.0 * m;
            for (i64 cz = static_cast<i64>(std::floor((z0 - r) / d.cellSize)); cz <= static_cast<i64>(std::floor((z0 + extent + r) / d.cellSize)); ++cz)
                for (i64 cx = static_cast<i64>(std::floor((x0 - r) / d.cellSize)); cx <= static_cast<i64>(std::floor((x0 + extent + r) / d.cellSize)); ++cx) {
                    if (!poiReaches(t, cx, cz, x0 - r, z0 - r, x0 + extent + r, z0 + extent + r)) continue;
                    if (const Poi& p = poi(t, cx, cz); p.valid) towers.push_back(wallJoint(d, p));
                }
        }
    auto w = std::make_unique<WallColumn>();
    std::fill(std::begin(w->top), std::end(w->top), -1e30f);
    bool any = false;
    const double g = glm::length(c.gradient);
    const dvec2 n = c.gradient / g, t(-n.y, n.x);
    const float reach = wall_.half + 0.25f / voxelSize_, coarse = level > 2 ? 0.5f * step : 0.0f;
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const dvec2 p(static_cast<double>(x0 + i * step) + step * 0.5, static_cast<double>(z0 + j * step) + step * 0.5);
            WallLine l = c;
            if (level > 2) { // the line bends within a large column
                l = wallLine(p, reach + coarse);
                if (!l.near) continue;
            } else {
                l.value = c.value + glm::dot(c.gradient, p - mid);
            }
            const float d = static_cast<float>(l.value / glm::length(l.gradient));
            if (std::abs(d) > reach + coarse) continue;
            bool inTower = false;
            for (const WallJoint& o : towers) inTower |= o.covers(p, 0.0);
            if (inTower) continue;
            dvec2 foot;
            const WallSegment& s = wallSegmentAt(p, l, &foot);
            if (s.height <= 0.0f) continue;
            const int o = i + j * N;
            const float along = static_cast<float>(glm::dot(foot - glm::floor(foot / 640.0) * 640.0, t)) + 700.0f;
            const bool full = s.height >= wall_.height * 0.93f;
            float top = std::floor(s.ground / 3.0f) * 3.0f + s.height;
            if (!full) top -= 5.0f * std::max(0.0f, vnoise(p.x, p.y, 1.1f / voxelSize_, 0xB0D7)) + 3.5f * std::abs(d) / wall_.half * std::max(0.0f, vnoise(p.x, p.y, 2.5f / voxelSize_, 0xB0D8) + 0.4f);
            if (std::abs(d) > wall_.half + coarse) top = std::min(top, height[o] + 0.5f / voxelSize_); // plinth
            else if (full && d > wall_.half - 0.45f / voxelSize_) top += (static_cast<int>(along) / 10) % 2 ? 0.45f / voxelSize_ : 1.2f / voxelSize_; // battlements
            if (top <= height[o]) continue;
            w->top[o] = top;
            w->along[o] = along;
            w->across[o] = d;
            w->rock[o] = s.rock;
            any = true;
        }
    if (!any) return nullptr;
    return w;
}

// Fills the marked cells: coursed blocks of the local rock, moss on top, ivy strands on some faces.
void WorldGenerator::drawBorderWall(MaterialId* ws, const WallColumn& w, const Column& col, int level, i64vec3 origin) const {
    constexpr int N = CHUNK_SIZE;
    const int step = 1 << level;
    const MaterialId plain[3] = {stone_, stoneDark_, stoneLight_};
    for (int z = 0; z < N; ++z)
        for (int x = 0; x < N; ++x) {
            const int ci = x + z * N;
            if (w.top[ci] < -1e29f) continue;
            const float base = col.height[ci] - 1.5f / voxelSize_;
            const MaterialId* stones = w.rock[ci] != 255 ? rocks_[w.rock[ci]].stones : plain;
            const bool face = std::abs(w.across[ci]) > wall_.half - 1.2f;
            const double wx = static_cast<double>(origin.x + x * step), wz = static_cast<double>(origin.z + z * step);
            const bool arid = dunes_.enabled && sandDrift(col.biome[ci], 0, 0) > 0.0f; // nothing green on it in the desert (D-G55)
            const float damp = static_cast<float>(col.moisture[ci]) / 255.0f;
            const float strand = face && level <= 2 ? vnoise(wx + wz, wx - wz, 0.5f / voxelSize_, 0xB0D9) + 0.6f * vnoise(wx, wz, 11.0f / voxelSize_, 0xB0DA) : -1.0f;
            for (int y = 0; y < N; ++y) {
                const float wy = static_cast<float>(origin.y) + (static_cast<float>(y) + 0.5f) * step;
                if (wy < base) continue;
                if (wy >= w.top[ci]) break;
                const i64 row = static_cast<i64>(std::floor(wy / 3.0f));
                const i64 block = static_cast<i64>(std::floor((w.along[ci] + static_cast<float>(hash2(row, 7, 0xB0DB) % 6)) / static_cast<float>(5 + (row & 1))));
                const float h = hashToFloat(hash3(row, block, static_cast<i64>(std::floor(w.across[ci] / 6.0f)), 0xB0DC));
                MaterialId m = h < 0.16f ? stones[1] : h > 0.9f ? stones[2] : stones[0];
                if (arid) {} // bare
                else if (wallMoss_ != AIR && wy + step >= w.top[ci] && vnoise(wx, wz, 0.9f / voxelSize_, 0xB0DD) < 1.5f * damp - 0.75f) m = wallMoss_;
                else if (wallIvy_ != AIR && wy > col.height[ci] && strand > 1.25f - 0.8f * damp + 0.2f * (wy - col.height[ci]) / wall_.height) m = wallIvy_;
                ws[voxelIndex(x, y, z)] = m;
            }
        }
}

// Rubble of the fallen pieces, on both sides.
void WorldGenerator::wallRubble(std::vector<Placement>& out, i64 x0, i64 z0, i64 extent) const {
    if (wall_.rubble < 0) return;
    const double len = SEGMENT / voxelSize_, m = 1.0 / voxelSize_, reach = 6.0 * m;
    const dvec2 mid(static_cast<double>(x0) + extent * 0.5, static_cast<double>(z0) + extent * 0.5);
    if (!wallLine(mid, extent * 0.72 + reach + 5.0 * m).near) return;
    const Structure& s = structures_.get(wall_.rubble);
    std::vector<const WallSegment*> seen;
    for (double z = z0 - reach; z <= z0 + extent + reach; z += len * 0.5)
        for (double x = x0 - reach; x <= x0 + extent + reach; x += len * 0.5) {
            const WallLine l = wallLine(dvec2(x, z), len);
            if (!l.near) continue;
            const WallSegment& seg = wallSegmentAt(dvec2(x, z), l);
            if (std::find(seen.begin(), seen.end(), &seg) != seen.end()) continue;
            seen.push_back(&seg);
            if (seg.height <= 0.0f || seg.height > wall_.height * 0.8f) continue;
            const u64 h = hash2(static_cast<i64>(seg.center.x), static_cast<i64>(seg.center.y), 0xB0DE);
            if (hashToFloat(h) > 0.6f) continue;
            const dvec2 n = glm::normalize(l.gradient);
            const double side = hashToFloat(hashCombine(h, 1)) < 0.5f ? -1.0 : 1.0;
            const dvec2 p = seg.center + n * side * (1.0 + 2.2 * hashToFloat(hashCombine(h, 2))) * m;
            if (p.x < x0 - reach || p.x > x0 + extent + reach || p.y < z0 - reach || p.y > z0 + extent + reach) continue;
            Placement pl;
            pl.structure = wall_.rubble;
            pl.variant = static_cast<int>(hashCombine(h, 3) % s.variants.size());
            pl.rotation = static_cast<int>(hashCombine(h, 4) % 4);
            const float ground = compose(sampleRaw(p.x, p.y), p.x, p.y, false).rawHeight - wallDitch(p);
            pl.anchor = i64vec3(static_cast<i64>(p.x), static_cast<i64>(std::ceil(ground - 0.5f)) - s.sink, static_cast<i64>(p.y));
            out.push_back(pl);
        }
}

// Trees keep off the glacis, bushes off the wall and its track. Role: 1 canopy, 2 understory, 0 floor.
bool WorldGenerator::wallBlocks(int role, dvec2 p) const {
    const double m = 1.0 / voxelSize_;
    const WallLine l = wallLine(p, 14.0 * m);
    if (!l.near) return false;
    const double d = l.value / glm::length(l.gradient) * voxelSize_;
    const float left = wallStretch(p);
    if (left <= 0.0f) return false;
    if (role == 1) return d > -9.0 && d < 13.0 && hashToFloat(hash2(static_cast<i64>(p.x), static_cast<i64>(p.y), 0xB0DF)) < 0.55f + left;
    if (role == 2) return d > -2.2 && d < 2.2;
    return std::abs(d) < 1.5;
}

// Places on the wall (towers, gates): from a point in the cell onto the line. `towards` = the inner side.
bool WorldGenerator::seekWall(double& x, double& z, dvec2& towards, double radius, float aligned) const {
    const dvec2 start(x, z);
    dvec2 p = start;
    for (int k = 0; k < 8; ++k) {
        const WallLine l = wallLine(p, radius * 1.5);
        if (!l.near) return false;
        p -= l.gradient * (l.value / glm::dot(l.gradient, l.gradient));
        towards = -glm::normalize(l.gradient);
    }
    if (glm::length(p - start) > radius || wallStretch(p) < 0.3f) return false;
    if (std::max(std::abs(towards.x), std::abs(towards.y)) < aligned) return false;
    x = p.x, z = p.y;
    return true;
}

// Forts need level ground where the wall runs along an axis (D-G55): along the line in both directions the levelest spot
// wins. The ground before the hydrology is enough to compare; only the best few build the water around them.
bool WorldGenerator::seekFort(const PoiDef& d, dvec2 lo, dvec2 hi, double& x, double& z, dvec2& towards) const {
    const dvec2 start(x, z);
    const double m = 1.0 / voxelSize_, stride = 50.0 * m;
    const WallLine first = wallLine(start, d.seekRadius);
    if (!first.near) return false;
    const dvec2 rim = (hi - lo) * 0.08; // neighbours keep their distance
    lo += rim, hi -= rim;
    const auto onLine = [&](dvec2 p) {
        for (int k = 0; k < 4; ++k)
            if (const WallLine l = wallLine(p, d.seekRadius * 1.5); l.near) p -= l.gradient * (l.value / glm::dot(l.gradient, l.gradient));
        return p;
    };
    const auto ground = [&](dvec2 p) {
        const Raw r = sampleRaw(p.x, p.y, false);
        float mm;
        return landforms(p.x, p.y, mesaHeight(p.x, p.y, baseHeight(r, mm)), r);
    };
    struct Spot { float relief; dvec2 at, inner; };
    std::vector<Spot> spots;
    const dvec2 foot = onLine(start);
    const float most = 0.4f * d.pad;
    for (const double way : {1.0, -1.0}) {
        dvec2 p = foot;
        for (int k = 0; k < 160; ++k) {
            if (glm::length(p - start) > d.seekRadius) break;
            const WallLine l = wallLine(p, 40.0 * m);
            if (!l.near) break;
            const dvec2 n = glm::normalize(l.gradient);
            if ((k > 0 || way > 0.0) && p.x > lo.x && p.y > lo.y && p.x < hi.x && p.y < hi.y && wallStretch(p) > 0.55f && std::max(std::abs(n.x), std::abs(n.y)) >= d.aligned) {
                float low = 1e30f, high = -1e30f;
                for (int j = -1; j <= 1; ++j)
                    for (int i = -1; i <= 1; ++i) {
                        const float h = ground(p + dvec2(i, j) * static_cast<double>(d.pad * 0.8f));
                        low = std::min(low, h), high = std::max(high, h);
                    }
                if (high - low < most && low > seaLevel_ + 2.0f * m) spots.push_back({high - low, p, -n});
            }
            p = onLine(p + dvec2(-n.y, n.x) * (way * stride));
        }
    }
    std::sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.relief < b.relief; });
    for (size_t i = 0; i < std::min<size_t>(spots.size(), 8); ++i) {
        bool dry = true;
        for (int k = 0; k < 9 && dry; ++k) {
            const dvec2 q = spots[i].at + (k ? dvec2(std::cos(k * 0.785398), std::sin(k * 0.785398)) * static_cast<double>(d.pad) : dvec2(0.0));
            const Composed c = compose(sampleRaw(q.x, q.y), q.x, q.y, false);
            dry = c.river < 0.01f && c.rawHeight > std::max(seaLevel_, c.water) + 0.5f * m && (k || glm::length(c.gradient) <= d.slope.y);
        }
        if (!dry) continue;
        x = spots[i].at.x, z = spots[i].at.y, towards = spots[i].inner;
        return true;
    }
    return false;
}

} // namespace vox
