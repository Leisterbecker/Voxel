#include "world/GreatRivers.hpp"

#include "core/Hash.hpp"
#include "world/Planet.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <unordered_map>

using glm::smoothstep;

namespace vox {

namespace {

constexpr float PI = 3.14159265f;
constexpr double STEP = 500.0;       // m between the points of a course
constexpr float SIDE = 2600.0f;      // m beyond the flood plain a valley side can reach
constexpr double VALLEY_CELL = 1000.0, CHANNEL_CELL = 400.0; // m, buckets

float noise(dvec2 p, float scale, u64 seed) { // value noise, -1..1
    const double gx = p.x / scale, gz = p.y / scale;
    const double fx = std::floor(gx), fz = std::floor(gz);
    const i64 ix = static_cast<i64>(fx), iz = static_cast<i64>(fz);
    float tx = static_cast<float>(gx - fx), tz = static_cast<float>(gz - fz);
    tx = tx * tx * (3.0f - 2.0f * tx), tz = tz * tz * (3.0f - 2.0f * tz);
    const float a = hashToFloat(hash2(ix, iz, seed)), b = hashToFloat(hash2(ix + 1, iz, seed));
    const float c = hashToFloat(hash2(ix, iz + 1, seed)), d = hashToFloat(hash2(ix + 1, iz + 1, seed));
    return glm::mix(glm::mix(a, b, tx), glm::mix(c, d, tx), tz) * 2.0f - 1.0f;
}
// Turned grid: borders made of it do not line up with the axes.
float turned(dvec2 p, float scale, u64 seed) {
    const double a = 0.35 + 0.61 * static_cast<double>(seed % 7), c = std::cos(a), s = std::sin(a);
    return noise(dvec2(c * p.x - s * p.y, s * p.x + c * p.y), scale, seed);
}

void smooth(std::vector<float>& v, int reach) { // box filter, ends stay; keeps a falling sequence falling
    if (v.size() < 3) return;
    std::vector<double> sum(v.size() + 1, 0.0);
    for (size_t i = 0; i < v.size(); ++i) sum[i + 1] = sum[i] + v[i];
    const int n = static_cast<int>(v.size());
    for (int i = 0; i < n; ++i) {
        const int r = std::min({reach, i, n - 1 - i});
        v[i] = static_cast<float>((sum[i + r + 1] - sum[i - r]) / (2 * r + 1));
    }
}

u64 bucketKey(i64 x, i64 z) { return (static_cast<u64>(x) << 32) ^ (static_cast<u64>(z) & 0xFFFFFFFFull); }

// Sine-generated curve (Langbein and Leopold): the direction of a meandering channel swings like a sine along its length.
// Swing of the curve to one side, in units of its length per bend pair.
float swing(float omega) {
    float v = 0.0f;
    for (int i = 0; i < 16; ++i) v += std::sin(omega * std::sin(PI * (i + 0.5f) / 16.0f));
    return v / 32.0f; // half a period
}
float progress(float omega) { // progress along the valley per length of the curve
    float u = 0.0f;
    for (int i = 0; i < 16; ++i) u += std::cos(omega * std::sin(PI * (i + 0.5f) / 16.0f));
    return u / 16.0f;
}

} // namespace

struct GreatRivers::River {
    std::once_flag once;
    dvec2 origin{0.0}; // planet meters; all positions below are relative to it
    struct Node { // of the course, every STEP
        vec2 pos;
        float level, plain, bank; // water surface; half width of the flood plain; height of the ground above the water
        float half, tidal, flow;
        float fill;  // 1 on land, 0 at sea: no dam into the water
        float brine; // 0..1
    };
    struct Point { // of a channel
        vec2 pos;
        float level, half, bend, along; // bend: -1..1, > 0 turns left; along: from the first point in half widths
        float braid, depth, tidal, flow;
        Kind kind;
        bool end; // no segment to the next point
    };
    std::vector<Node> course;
    std::vector<Point> points;
    struct Fan {
        bool on = false;
        vec2 apex{0.0f}, axis{1.0f, 0.0f};
        float radius = 0.0f, flow = 0.0f;
    } fan;
    std::unordered_map<u64, std::vector<int>> valley, channel; // segments per bucket
    float lengthKm = 0.0f;
    u64 seed = 0;

    // Signed distance (m) to the border of the delta, < 0 inside; `out` = 0 at the apex .. 1 at the outer rim.
    float fanDistance(vec2 p, float& out) const {
        const vec2 d = p - fan.apex;
        const float r = std::max(glm::length(d), 1.0f);
        const float a = std::atan2(fan.axis.x * d.y - fan.axis.y * d.x, glm::dot(fan.axis, d));
        const vec2 dir = d / r;
        const float rim = fan.radius * (1.0f + 0.17f * noise(dir * 700.0f, 420.0f, seed ^ 0xFA1) + 0.07f * noise(dir * 700.0f, 120.0f, seed ^ 0xFA2)) +
                          0.03f * fan.radius * noise(p, 0.08f * fan.radius, seed ^ 0xFA3);
        const float widest = 1.0f + 0.2f * noise(vec2(r, 0.0f), 0.3f * fan.radius, seed ^ (a > 0 ? 0xFA4 : 0xFA5)) + 0.07f * noise(vec2(r, 0.0f), 0.09f * fan.radius, seed ^ (a > 0 ? 0xFA6 : 0xFA7));
        const float beside = r * std::sin(std::clamp(std::abs(a) - widest, -1.5f, 1.5f));
        out = r / rim;
        return std::max(r - rim, beside);
    }
};

GreatRivers::GreatRivers(const nlohmann::json& def, std::shared_ptr<const PlanetMap> planet, int seed, Ground ground)
    : planet_(std::move(planet)), ground_(std::move(ground)), seed_(static_cast<u64>(seed)) {
    enabled_ = planet_ && def.value("enabled", false) && !planet_->rivers().empty();
    widthScale_ = def.value("width", widthScale_);
    depthScale_ = def.value("depth", depthScale_);
    if (def.contains("plain")) plainWidth_ = vec2(def["plain"][0].get<float>(), def["plain"][1].get<float>());
    deltaShare_ = def.value("deltaShare", deltaShare_);
    if (!enabled_) return;
    // Which rivers can reach a cell of the map: their own cells and some kilometers around, more at the mouths.
    const int w = planet_->width(), h = planet_->height();
    cellIndex_.assign(static_cast<size_t>(w) * h, -1);
    const auto& all = planet_->rivers();
    for (size_t id = 0; id < all.size(); ++id) {
        rivers_.push_back(std::make_unique<River>());
        const auto& cells = all[id].cells;
        for (size_t c = 0; c < cells.size(); ++c) {
            const bool mouth = all[id].parent < 0 && c + 10 > cells.size();
            const int reach = mouth ? 14 : 5;
            for (int dj = -reach; dj <= reach; ++dj)
                for (int di = -reach; di <= reach; ++di) {
                    const int i = (cells[c] % w + di + w) % w, j = (cells[c] / w + dj + h) % h;
                    int& slot = cellIndex_[i + static_cast<size_t>(j) * w];
                    if (slot < 0) slot = static_cast<int>(lists_.size()), lists_.emplace_back();
                    std::vector<int>& list = lists_[slot];
                    if (list.empty() || list.back() != static_cast<int>(id)) list.push_back(static_cast<int>(id));
                }
        }
    }
}

GreatRivers::~GreatRivers() = default;

dvec2 GreatRivers::local(dvec2 p, dvec2 origin) const {
    const double sx = planet_->sizeMeters(), sz = planet_->height() * planet_->cellMeters();
    dvec2 d = p - origin;
    d.x -= sx * std::round(d.x / sx), d.y -= sz * std::round(d.y / sz);
    return d;
}

const std::vector<int>* GreatRivers::riversAt(dvec2 p) const {
    const double cm = planet_->cellMeters();
    const int w = planet_->width(), h = planet_->height();
    const int i = ((static_cast<int>(std::floor(p.x / cm)) % w) + w) % w, j = ((static_cast<int>(std::floor(p.y / cm)) % h) + h) % h;
    const int slot = cellIndex_[i + static_cast<size_t>(j) * w];
    return slot < 0 ? nullptr : &lists_[slot];
}

bool GreatRivers::farFrom(dvec2 p, double reach) const {
    if (!enabled_) return true;
    const double cm = planet_->cellMeters();
    const int r = static_cast<int>(std::ceil(reach / cm));
    for (int j = -r; j <= r; ++j)
        for (int i = -r; i <= r; ++i)
            if (riversAt(p + dvec2(i * cm, j * cm))) return false;
    return true;
}

const GreatRivers::River& GreatRivers::river(int id) const {
    River& r = *rivers_[id];
    std::call_once(r.once, [&] { build(r, id); });
    return r;
}

void GreatRivers::build(River& r, int id) const {
    const PlanetMap::River& src = planet_->rivers()[id];
    const double cm = planet_->cellMeters();
    const int w = planet_->width();
    const auto centre = [&](int k) { return dvec2((k % w + 0.5) * cm, (k / w + 0.5) * cm); };
    r.origin = centre(src.cells.back());
    r.seed = hashCombine(seed_ ^ 0x6EA7, static_cast<u64>(src.cells.back()) * 2654435761ull + src.cells.size());
    const auto ground = [&](vec2 p) { return ground_(r.origin + dvec2(p)); };
    const bool sea = src.parent < 0;
    const River* parent = sea ? nullptr : &river(src.parent);

    // --- Course ---------------------------------------------------------------------------------------------------
    std::vector<vec2> raw;
    std::vector<float> rawFlow;
    for (size_t c = 0; c < src.cells.size(); ++c) raw.push_back(vec2(local(centre(src.cells[c]), r.origin))), rawFlow.push_back(src.discharge[c]);
    float parentLevel = 0.0f;
    if (parent) { // ends in the channel of the larger river
        const vec2 shift(local(parent->origin, r.origin));
        float best = 1e30f;
        vec2 to = raw.back();
        for (const River::Point& q : parent->points)
            if (q.kind == Channel)
                if (const float d = glm::length(q.pos + shift - raw.back()); d < best) best = d, to = q.pos + shift, parentLevel = q.level;
        raw.back() = to;
    } else { // on into open water
        const vec2 dir = glm::normalize(raw.back() - raw[raw.size() - std::min<size_t>(raw.size(), 5)]);
        for (int s = 0; s < 8 && ground(raw.back()) > -4.0f; ++s) raw.push_back(raw.back() + 2000.0f * dir), rawFlow.push_back(rawFlow.back());
    }
    std::vector<vec2> pos;
    std::vector<float> flow;
    for (size_t c = 0; c + 1 < raw.size(); ++c) {
        const float len = glm::length(raw[c + 1] - raw[c]);
        const int n = std::max(1, static_cast<int>(std::lround(len / STEP)));
        for (int s = 0; s < n; ++s) {
            const float t = static_cast<float>(s) / n;
            pos.push_back(glm::mix(raw[c], raw[c + 1], t)), flow.push_back(glm::mix(rawFlow[c], rawFlow[c + 1], t));
        }
    }
    pos.push_back(raw.back()), flow.push_back(rawFlow.back());
    const int n = static_cast<int>(pos.size());
    // Without the corners of the grid: two box filters, wide swings of their own, ends fixed.
    for (int pass = 0; pass < 2; ++pass) {
        std::vector<float> x(n), z(n);
        for (int i = 0; i < n; ++i) x[i] = pos[i].x, z[i] = pos[i].y;
        smooth(x, 6), smooth(z, 6);
        for (int i = 0; i < n; ++i) pos[i] = vec2(x[i], z[i]);
        if (pass == 0) {
            const std::vector<vec2> p = pos;
            for (int i = 0; i < n; ++i) {
                const float a = 2700.0f * std::min(1.0f, static_cast<float>(std::min(i, n - 1 - i)) / 14.0f);
                pos[i] += a * vec2(noise(p[i], 13000.0f, r.seed ^ 1) + 0.5f * noise(p[i], 5000.0f, r.seed ^ 2), noise(p[i], 13000.0f, r.seed ^ 3) + 0.5f * noise(p[i], 5000.0f, r.seed ^ 4));
            }
        }
    }
    const auto tangent = [&](int i, int reach) {
        const vec2 d = pos[std::min(i + reach, n - 1)] - pos[std::max(i - reach, 0)];
        return d / std::max(glm::length(d), 1.0f);
    };
    std::vector<float> away(n, 0.0f); // m along the course to its end
    for (int i = n - 2; i >= 0; --i) away[i] = away[i + 1] + glm::length(pos[i + 1] - pos[i]);
    r.lengthKm = away[0] * 0.001f;

    // --- Water surface: below the lower ground on both sides, never rising downstream ---------------------------------
    std::vector<float> level(n), over(n), height(n);
    for (int i = 0; i < n; ++i) {
        const vec2 t = tangent(i, 3), side(-t.y, t.x);
        float s[7];
        for (int q = 0; q < 7; ++q) s[q] = ground(pos[i] + side * (static_cast<float>(q - 3) * 450.0f));
        height[i] = s[3];
        std::sort(s, s + 7);
        level[i] = 0.5f * (s[1] + s[2]) - 3.0f;
        over[i] = s[4];
    }
    int coast = n - 1; // first point that is sea for good
    if (sea)
        while (coast > 1 && height[coast - 1] < 0.0f) --coast;
    const float end = parent ? parentLevel : 0.0f;
    for (int i = 0; i < n; ++i) {
        if (i) level[i] = std::min(level[i], level[i - 1]);
        // The last stretch runs low even below cliffs.
        const float rest = std::max(away[i] - (sea ? away[coast] + 7500.0f : 0.0f), 0.0f); // the smoothing below reaches 6.5 km
        level[i] = std::max(std::min(level[i], end + 0.0025f * rest), end);
    }
    smooth(level, 8), smooth(level, 5);
    level[n - 1] = end;

    // --- Mouth ----------------------------------------------------------------------------------------------------
    const float Q = flow[n - 1];
    const auto fullHalf = [&](float q) { return 0.5f * widthScale_ * std::sqrt(q); };
    int apexAt = n; // the course ends here in a delta (its arms go on)
    float funnel = 0.0f;
    if (sea) {
        const float fjord = planet_->fjordAt(r.origin.x, r.origin.y);
        const float radius = 3800.0f + 8500.0f * std::sqrt(Q / 2000.0f);
        // Between hills the fan fills the bay in front of them, on low land it reaches far inland.
        const float behind = ground(pos[std::max(coast - 8, 0)] ) + ground(pos[std::max(coast - 6, 0)]);
        const float inland = glm::mix(0.6f, 0.36f, smoothstep(20.0f, 120.0f, behind));
        int a = coast;
        while (a > 0 && away[a] - away[coast] < inland * radius) --a;
        const vec2 axis = tangent(std::min(a + 6, n - 1), 8);
        // Only on low land behind shallow water.
        float land = 0.0f, deep = 0.0f;
        int ln = 0, dn = 0;
        for (int ring = 1; ring <= 5; ++ring)
            for (int s = -3; s <= 3; ++s) {
                const float ang = 0.3f * static_cast<float>(s);
                const vec2 dir(axis.x * std::cos(ang) - axis.y * std::sin(ang), axis.x * std::sin(ang) + axis.y * std::cos(ang));
                const float g = ground(pos[a] + dir * (radius * 0.2f * static_cast<float>(ring)));
                if (g > 0.0f) land += std::min(g, 80.0f), ++ln;
                else deep -= g, ++dn;
            }
        land /= static_cast<float>(std::max(ln, 1)), deep /= static_cast<float>(std::max(dn, 1));
        const bool flat = deep < 45.0f && fjord < 0.25f && a > 12;
        if (flat && hashToFloat(hashCombine(r.seed, 11)) < deltaShare_) {
            r.fan = {true, pos[a], axis, radius, Q};
            apexAt = a;
            for (int i = 0; i < n; ++i) level[i] = std::min(level[i], std::max(0.0f, (away[i] - away[a]) * 0.0025f)); // at sea level from the apex on
        } else funnel = glm::mix(1.0f, 0.65f, smoothstep(30.0f, 70.0f, land)) * (1.0f - fjord);
    }

    // --- Channel and flood plain ----------------------------------------------------------------------------------
    r.course.resize(n);
    std::vector<float> plain(n), braid(n, 0.0f), half(n), omega(n), gorge(n);
    const float cold = planet_->temperature(src.cells[0] % w, src.cells[0] / w) < 4.0f ? 1.0f : 0.0f;
    for (int i = 0; i < n; ++i) {
        const float slope = (level[std::max(i - 4, 0)] - level[std::min(i + 4, n - 1)]) / (8.0f * static_cast<float>(STEP));
        const float young = smoothstep(0.0f, 14000.0f, away[0] - away[i]); // starts as an ordinary river
        gorge[i] = smoothstep(40.0f, 210.0f, over[i] - level[i]) * (sea ? 0.3f + 0.7f * smoothstep(8000.0f, 90000.0f, away[i] - away[coast]) : 1.0f); // lower courses have wide valleys
        half[i] = fullHalf(flow[i]) * (0.22f + 0.78f * young) * (1.0f - 0.35f * gorge[i]) * (1.0f + 0.18f * noise(vec2(away[i], 0.0f), 5200.0f, r.seed ^ 5));
        // Steep rivers that carry much gravel split into many threads.
        braid[i] = (1.0f - gorge[i]) * smoothstep(0.0011f, 0.0024f, slope * (1.0f + 0.7f * cold)) * smoothstep(0.35f, 0.8f, young) *
                   smoothstep(-0.2f, 0.3f, noise(vec2(away[i], 7.0f), 24000.0f, r.seed ^ 6) + 0.3f * cold);
        half[i] *= 1.0f + 1.9f * braid[i];
        const float wide = glm::mix(plainWidth_.x, plainWidth_.y, 0.5f + 0.5f * noise(vec2(away[i], 3.0f), 13000.0f, r.seed ^ 7));
        plain[i] = std::min(glm::mix(std::max(half[i] * wide, 260.0f * (0.35f + 0.65f * young)), half[i] * 1.25f + 22.0f, gorge[i]), 3400.0f);
        omega[i] = (1.15f + 1.0f * noise(vec2(away[i], 5.0f), 17000.0f, r.seed ^ 8)) * (1.0f - 0.85f * braid[i]);
        omega[i] = std::clamp(omega[i], 0.25f, 1.95f);
    }
    smooth(plain, 3), smooth(half, 2), smooth(omega, 3);
    if (funnel > 0.0f) {
        const float reach = 3200.0f + 90.0f * std::sqrt(Q);
        for (int i = 0; i < n; ++i) {
            const float f = funnel * std::exp(-std::max(away[i] - away[coast], 0.0f) / reach) * smoothstep(5.0f * reach, 3.0f * reach, away[i] - away[coast]);
            half[i] *= 1.0f + 6.5f * f;
            plain[i] = std::max(plain[i], half[i] * 1.5f + 150.0f);
            omega[i] = glm::mix(omega[i], 0.25f, std::min(f * 2.5f, 1.0f));
        }
    }
    for (int i = 0; i < n; ++i) {
        River::Node& q = r.course[i];
        q.pos = pos[i], q.level = level[i], q.half = half[i], q.flow = flow[i];
        q.tidal = sea ? 1.0f - smoothstep(0.4f, 2.5f, level[i]) : 0.0f;
        q.plain = plain[i];
        q.fill = sea ? smoothstep(-100.0f, 900.0f, away[i] - away[coast]) : 1.0f;
        q.brine = sea ? q.tidal * (1.0f - smoothstep(1800.0f, 6500.0f, away[i] - away[coast])) : 0.0f;
        q.bank = glm::mix(1.1f + 0.011f * std::min(half[i], 110.0f), 0.85f, q.tidal) + 1.2f * gorge[i];
    }

    // --- The winding channel ------------------------------------------------------------------------------------------
    const auto at = [&](float u, float& level_, float& half_, float& flow_, float& tidal_, float& braid_, float& omega_, float& plain_) {
        const float f = std::clamp(u / static_cast<float>(STEP), 0.0f, static_cast<float>(n - 1) - 0.001f);
        const int i = static_cast<int>(f);
        const float t = f - static_cast<float>(i);
        const River::Node &a = r.course[i], &b = r.course[i + 1];
        level_ = glm::mix(a.level, b.level, t), half_ = glm::mix(a.half, b.half, t), flow_ = glm::mix(a.flow, b.flow, t);
        tidal_ = glm::mix(a.tidal, b.tidal, t), braid_ = glm::mix(braid[i], braid[i + 1], t), omega_ = glm::mix(omega[i], omega[i + 1], t);
        plain_ = glm::mix(a.plain, b.plain, t);
        const vec2 dir = glm::normalize(glm::mix(tangent(i, 3), tangent(i + 1, 3), t));
        return std::pair(glm::mix(a.pos, b.pos, t), vec2(-dir.y, dir.x));
    };
    const auto depthOf = [&](float q) { return depthScale_ * std::pow(q, 0.38f); };
    const float total = static_cast<float>(apexAt < n ? apexAt : sea ? std::min(coast + 5, n - 1) : n - 1) * static_cast<float>(STEP);
    float u = 0.0f, v = 0.0f, phase = 0.0f, along = 0.0f, roll = 0.0f;
    std::vector<River::Point> loop; // the bend being drawn: some leave a cut-off loop on the other side
    float loopOmega = 0.0f;
    const auto closeLoop = [&] {
        const float chance = 0.75f * smoothstep(0.7f, 1.3f, loopOmega);
        const u64 h = hashCombine(r.seed ^ 0x0B0, static_cast<u64>(along));
        if (loop.size() > 8 && hashToFloat(h) < chance) {
            float widest = 0.0f;
            for (const River::Point& q : loop) widest = std::max(widest, std::abs(q.bend));
            const float size = 0.75f + 0.4f * hashToFloat(hashCombine(h, 1)), old = hashToFloat(hashCombine(h, 2)); // old loops are narrow and shallow
            bool open = false;
            for (River::Point q : loop) { // here `bend` still holds the offset from the course
                float a, b, c, d, e, f, g;
                const float off = -q.bend * size;
                const auto [p, side] = at(q.along, a, b, c, d, e, f, g);
                const bool keep = std::abs(q.bend) > (0.42f + 0.15f * old) * widest && std::abs(off) > 2.6f * b && std::abs(off) < 0.92f * g;
                if (!keep) {
                    if (open) r.points.back().end = true;
                    open = false;
                    continue;
                }
                q.pos = p + side * off;
                q.kind = Oxbow, q.half = b * (0.75f - 0.35f * old), q.depth *= 0.7f - 0.45f * old, q.braid = 0.0f, q.bend = 0.0f, q.end = false;
                r.points.push_back(q);
                open = true;
            }
            if (open) r.points.back().end = true;
        }
        loop.clear();
    };
    std::vector<River::Point> chan;
    while (u < total) {
        float lv, hf, fl, td, br, om, pl;
        const auto [p, side] = at(u, lv, hf, fl, td, br, om, pl);
        const float base = 23.0f * hf / (1.0f + 1.6f * br) * (1.0f + 0.25f * noise(vec2(u, 9.0f), 6000.0f, r.seed ^ 9)); // valley length of two bends
        // Bends stay on the flood plain.
        const float room = std::max(0.8f * pl - hf, 0.0f);
        for (int k = 0; k < 6 && swing(om) * base / std::max(progress(om), 0.25f) > room; ++k) om *= 0.72f;
        om *= std::min(1.0f, std::min(u, total - u) / (6.0f * hf + 400.0f));
        const float length = base / std::max(progress(om), 0.22f); // along the channel
        const float ds = std::clamp(0.6f * hf, 12.0f, 90.0f);
        const float theta = om * std::sin(phase);
        River::Point q;
        q.pos = p + side * v, q.level = lv, q.half = hf, q.flow = fl, q.tidal = td, q.braid = br, q.along = roll, q.kind = Channel, q.end = false;
        q.bend = std::clamp(om * std::cos(phase) * 2.0f * PI / length * hf * 3.0f, -1.0f, 1.0f);
        q.depth = depthOf(fl) * (0.35f + 0.65f * std::min(hf / fullHalf(fl), 1.0f)) * (1.0f - 0.55f * br);
        if (sea && apexAt >= n) q.depth *= smoothstep(away[coast] - 2300.0f, away[coast] + 400.0f, away[std::min(static_cast<int>(u / static_cast<float>(STEP)), n - 1)] - std::fmod(u, static_cast<float>(STEP))); // runs out on the sea floor
        chan.push_back(q);
        q.bend = v, q.along = u; // for the loops
        loop.push_back(q), loopOmega = om;
        u += std::max(std::cos(theta), -0.6f) * ds, v += std::sin(theta) * ds, along += ds, roll += ds / hf;
        v *= 1.0f - 0.35f * ds / length;
        const float before = phase;
        phase += 2.0f * PI * ds / length;
        if (std::floor(before / PI) != std::floor(phase / PI)) closeLoop();
        if (phase > 2.0f * PI) phase -= 2.0f * PI;
        if (chan.size() > 200000) break;
    }
    if (!chan.empty()) {
        River::Point q = chan.back();
        float a, b, c, d, e, f, g;
        q.pos = at(total, a, b, c, d, e, f, g).first, q.level = a, q.half = b, q.bend = 0.0f, q.along = roll, q.end = true;
        chan.push_back(q);
        r.points.insert(r.points.begin(), chan.begin(), chan.end());
    }

    // --- Arms of the delta --------------------------------------------------------------------------------------------
    if (r.fan.on) {
        struct Arm { vec2 pos, dir; float half; int depth; };
        const float full = r.course[apexAt].half;
        std::vector<Arm> arms{{r.fan.apex, r.fan.axis, 0.88f * full, 0}};
        for (size_t s = 0; s < arms.size() && s < 14; ++s) {
            Arm arm = arms[s];
            const u64 h = hashCombine(r.seed ^ 0xDE17A, s);
            float run = 0.0f, next = r.fan.radius * (s == 0 ? 0.03f : 0.14f + 0.2f * hashToFloat(hashCombine(h, 1)));
            int splits = 0;
            float roll2 = 0.0f;
            const float step = std::clamp(0.6f * arm.half, 14.0f, 70.0f);
            for (int k = 0; k < 4000; ++k) {
                float out;
                const float e = r.fanDistance(arm.pos, out);
                River::Point q{};
                q.pos = arm.pos, q.half = arm.half * (1.0f + 0.5f * smoothstep(0.75f, 1.05f, out)), q.level = 0.0f, q.along = roll2 + 1.0e4f * static_cast<float>(s + 1);
                q.kind = Kind::Arm, q.tidal = 1.0f, q.flow = Q, q.depth = depthOf(Q) * std::clamp(arm.half / full + 0.1f, 0.35f, 0.9f);
                r.points.push_back(q);
                if (e > 260.0f || (out > 0.3f && e > 120.0f)) break;
                // Winds, and leans outwards from the apex.
                const vec2 outward = arm.pos - r.fan.apex;
                const vec2 pull = glm::length(outward) > 300.0f ? glm::normalize(outward) : arm.dir;
                const float turn = 0.95f * noise(vec2(run, static_cast<float>(s) * 97.0f), 15.0f * arm.half + 300.0f, r.seed ^ 0xA2);
                const vec2 lead = glm::normalize(glm::mix(arm.dir, pull, 0.006f * step / 14.0f));
                arm.dir = lead;
                const vec2 go(lead.x * std::cos(turn) - lead.y * std::sin(turn), lead.x * std::sin(turn) + lead.y * std::cos(turn));
                arm.pos += go * step, run += step, roll2 += step / arm.half;
                if (run > next && arm.depth < 3 && splits < 3 && arm.half > 9.0f && out < 0.8f) {
                    const float side = (splits + static_cast<int>(s) + static_cast<int>(r.seed & 1)) & 1 ? 1.0f : -1.0f;
                    const float ang = side * (0.45f + 0.45f * hashToFloat(hashCombine(h, 10 + splits)));
                    const float share = 0.45f + 0.3f * hashToFloat(hashCombine(h, 20 + splits));
                    arms.push_back({arm.pos, vec2(go.x * std::cos(ang) - go.y * std::sin(ang), go.x * std::sin(ang) + go.y * std::cos(ang)), arm.half * share, arm.depth + 1});
                    arm.dir = glm::normalize(vec2(go.x * std::cos(-0.3f * ang) - go.y * std::sin(-0.3f * ang), go.x * std::sin(-0.3f * ang) + go.y * std::cos(-0.3f * ang)));
                    arm.half *= std::sqrt(1.0f - 0.6f * share * share);
                    ++splits;
                    next = run + r.fan.radius * (0.12f + 0.2f * hashToFloat(hashCombine(h, 30 + splits)));
                }
            }
            r.points.back().end = true;
        }
        r.course.resize(apexAt + 1); // the delta is its own plain
    }

    // --- Buckets ------------------------------------------------------------------------------------------------------
    const auto put = [](std::unordered_map<u64, std::vector<int>>& map, vec2 a, vec2 b, float reach, double cell, int id_) {
        const vec2 lo = glm::min(a, b) - reach, hi = glm::max(a, b) + reach;
        for (i64 z = static_cast<i64>(std::floor(lo.y / cell)); z <= static_cast<i64>(std::floor(hi.y / cell)); ++z)
            for (i64 x = static_cast<i64>(std::floor(lo.x / cell)); x <= static_cast<i64>(std::floor(hi.x / cell)); ++x) map[bucketKey(x, z)].push_back(id_);
    };
    for (size_t i = 0; i + 1 < r.course.size(); ++i)
        put(r.valley, r.course[i].pos, r.course[i + 1].pos, 1.35f * std::max(r.course[i].plain, r.course[i + 1].plain) + SIDE, VALLEY_CELL, static_cast<int>(i));
    for (size_t i = 0; i + 1 < r.points.size(); ++i)
        if (!r.points[i].end)
            put(r.channel, r.points[i].pos, r.points[i + 1].pos, 2.4f * std::max(r.points[i].half, r.points[i + 1].half) + 90.0f, CHANNEL_CELL, static_cast<int>(i));
}

struct GreatRivers::Near {
    const River::Point *a = nullptr, *b = nullptr;
    float t = 0.0f, side = 0.0f; // place on the segment; distance to the centre line, > 0 left of it
    vec2 q{0.0f};                // the place in the river's own coordinates
    u64 seed = 0;
    float half(float least) const { return std::max(glm::mix(a->half, b->half, t), least); }
    // Distance beyond the edge of the water (m, < 0 in the river): a frayed shoreline.
    float over(float least) const {
        const float h = half(least);
        return std::abs(side) - h + std::min(0.16f * h, 16.0f) * turned(q, 2.2f * glm::mix(a->half, b->half, 0.5f) + 12.0f, seed ^ 0x81) + std::min(0.05f * h, 2.5f) * turned(q, 11.0f, seed ^ 0x82);
    }
};

bool GreatRivers::nearestChannel(dvec2 p, const std::vector<int>& list, float minHalf, Near& out) const {
    float best = 1e30f;
    for (const int id : list) {
        const River& r = river(id);
        const vec2 q(local(p, r.origin));
        const auto it = r.channel.find(bucketKey(static_cast<i64>(std::floor(q.x / CHANNEL_CELL)), static_cast<i64>(std::floor(q.y / CHANNEL_CELL))));
        if (it == r.channel.end()) continue;
        for (const int i : it->second) {
            const River::Point &a = r.points[i], &b = r.points[i + 1];
            const vec2 ab = b.pos - a.pos, ap = q - a.pos;
            const float t = std::clamp(glm::dot(ap, ab) / std::max(glm::dot(ab, ab), 1e-3f), 0.0f, 1.0f);
            const vec2 d = ap - ab * t;
            const float d2 = glm::dot(d, d), half = std::max(glm::mix(a.half, b.half, t), minHalf), limit = best + half;
            if (limit <= 0.0f || d2 >= limit * limit) continue;
            const float dist = std::sqrt(d2);
            best = dist - half;
            out.a = &a, out.b = &b, out.t = t, out.side = ab.x * d.y - ab.y * d.x > 0.0f ? dist : -dist, out.q = q, out.seed = r.seed;
        }
    }
    return out.a != nullptr;
}

vec2 GreatRivers::currentAt(dvec2 p, float stage) const {
    const std::vector<int>* list = enabled_ ? riversAt(p) : nullptr;
    Near c;
    if (!list || !nearestChannel(p, *list, 0.0f, c) || c.a->kind == Oxbow) return vec2(0.0f);
    const vec2 ab = c.b->pos - c.a->pos;
    const float half = std::max(c.half(0.0f), 1.0f), q = std::abs(c.side) / half, tidal = glm::mix(c.a->tidal, c.b->tidal, c.t);
    // Fastest over the deep middle; a flood takes the banks along, and the tide holds the mouth up.
    const float over = smoothstep(0.35f, 1.2f, 0.8f * stage);
    const float across = q < 1.0f ? 1.0f - 0.65f * q * q : 0.35f * std::exp(-(q - 1.0f) * half / glm::mix(0.6f, 0.5f * half + 5.0f, over));
    const float speed = std::clamp(0.55f + 0.09f * std::pow(std::max(glm::mix(c.a->flow, c.b->flow, c.t), 0.0f), 0.25f), 0.5f, 1.6f) * (1.0f - 0.55f * tidal);
    return ab / std::max(glm::length(ab), 1e-3f) * (across * speed * (stage > 0.0f ? 1.0f + 0.5f * stage : 1.0f + 0.4f * stage));
}
float GreatRivers::levelAt(dvec2 p, float minHalf) const {
    const std::vector<int>* list = enabled_ ? riversAt(p) : nullptr;
    Near c;
    if (!list || !nearestChannel(p, *list, minHalf, c) || c.over(minHalf) >= 4.0f) return DRY;
    return glm::mix(c.a->level, c.b->level, c.t);
}

bool GreatRivers::at(dvec2 p, float h, Site& out, float minHalf) const {
    if (!enabled_) return false;
    const std::vector<int>* list = riversAt(p);
    if (!list) return false;

    // --- Valley: the nearest flood plains, blended where stretches of one river or two rivers meet ---------------------
    struct Side {
        float edge, level, bank, tidal, out; // edge: m beyond the border of the plain, < 0 on it
        bool fan;
        float fill, brine;
    };
    Side sides[128];
    int count = 0;
    float nearest = 1e30f;
    const auto add = [&](const Side& s) {
        if (s.edge > nearest + 220.0f) return;
        if (count < 128) sides[count++] = s;
        nearest = std::min(nearest, s.edge);
    };
    const dvec2 q0 = p; // noise that must not depend on which river is near
    const u64 seed0 = seed_ ^ 0x6EA0;
    for (const int id : *list) {
        const River& r = river(id);
        const vec2 q(local(p, r.origin));
        if (r.fan.on && glm::distance(q, r.fan.apex) < 1.3f * r.fan.radius + 2500.0f) {
            float o;
            const float e = r.fanDistance(q, o);
            if (e < 2500.0f) add({e, 0.0f, 0.8f, 1.0f, o, true, 1.0f, smoothstep(0.38f, 0.72f, o)});
        }
        const auto it = r.valley.find(bucketKey(static_cast<i64>(std::floor(q.x / VALLEY_CELL)), static_cast<i64>(std::floor(q.y / VALLEY_CELL))));
        if (it == r.valley.end()) continue;
        const float wob = 1.0f + 0.22f * turned(q, 1300.0f, r.seed ^ 0x51) + 0.1f * turned(q, 420.0f, r.seed ^ 0x52); // spurs and bays of the valley side
        for (const int i : it->second) {
            const River::Node &a = r.course[i], &b = r.course[i + 1];
            const vec2 ab = b.pos - a.pos;
            const float t = std::clamp(glm::dot(q - a.pos, ab) / std::max(glm::dot(ab, ab), 1.0f), 0.0f, 1.0f);
            const vec2 dv = q - (a.pos + ab * t);
            const float wide = wob * glm::mix(a.plain, b.plain, t), reach = nearest + 220.0f + wide;
            if (reach <= 0.0f || glm::dot(dv, dv) > reach * reach) continue;
            add({glm::length(dv) - wide, glm::mix(a.level, b.level, t), glm::mix(a.bank, b.bank, t), glm::mix(a.tidal, b.tidal, t), 0.0f, false, glm::mix(a.fill, b.fill, t), glm::mix(a.brine, b.brine, t)});
        }
    }
    if (!count || nearest > SIDE) return false;
    float level = 0.0f, bank = 0.0f, tidal = 0.0f, fan = 0.0f, rim = 0.0f, fill = 0.0f, brine = 0.0f, sum = 0.0f;
    for (int s = 0; s < count; ++s) {
        const float k = std::max(0.0f, 1.0f - (sides[s].edge - nearest) / 220.0f), wgt = k * k + 1e-9f;
        level += wgt * sides[s].level, bank += wgt * sides[s].bank, tidal += wgt * sides[s].tidal, sum += wgt, fill += wgt * sides[s].fill, brine += wgt * sides[s].brine;
        if (sides[s].fan) fan += wgt, rim = sides[s].out;
    }
    level /= sum, bank /= sum, tidal /= sum, fan /= sum, fill /= sum, brine /= sum;
    const float edge = nearest;

    // Ground of the plain: old banks and hollows, a little lower away from the river; a delta sinks towards the sea,
    // with bars along its rim and lagoons behind them.
    float floor = level + bank + (1.0f - 0.55f * tidal) * (0.55f * turned(q0, 170.0f, seed0 ^ 0x61) + 0.3f * turned(q0, 52.0f, seed0 ^ 0x62) +
                                                          0.5f * turned(q0, 900.0f, seed0 ^ 0x63));
    if (fan > 0.0f) {
        const float n = turned(q0, 620.0f, seed0 ^ 0x64) + 0.5f * turned(q0, 190.0f, seed0 ^ 0x65);
        const float bars = smoothstep(-0.25f, 0.35f, turned(q0, 2600.0f, seed0 ^ 0x66));
        const float bar = std::exp(-(edge + 70.0f) * (edge + 70.0f) / (2.0f * 45.0f * 45.0f)) * bars;
        const float open = smoothstep(1.0f, -3.0f, h); // along the sea, not where the fan leans on the old land
        const float lagoon = smoothstep(-900.0f, -450.0f, edge) * smoothstep(-110.0f, -230.0f, edge) * bars;
        floor += fan * (-0.35f * rim + 0.45f * n * smoothstep(0.2f, 0.7f, rim) + open * (1.5f * bar - 1.7f * lagoon * (0.6f + 0.6f * n)));
        // Creeks the tide keeps open, ponds between them; both die out towards the apex.
        const float wet = fan * smoothstep(0.2f, 0.55f, rim + 0.2f * n) * smoothstep(-15.0f, -60.0f, edge);
        if (wet > 0.0f) {
            const float c = std::abs(turned(q0, 430.0f, seed0 ^ 0x67) + 0.45f * turned(q0, 140.0f, seed0 ^ 0x68) + 0.15f * turned(q0, 47.0f, seed0 ^ 0x69));
            floor -= wet * 1.7f * (1.0f - smoothstep(0.012f, 0.07f, c)) * smoothstep(-0.5f, 0.0f, turned(q0, 1500.0f, seed0 ^ 0x6A));
            floor -= wet * 1.3f * smoothstep(0.55f, 0.75f, turned(q0, 105.0f, seed0 ^ 0x6B) + 0.3f * turned(q0, 33.0f, seed0 ^ 0x6C));
        }
    }

    // --- Valley sides: cut into higher ground (bluffs here, long slopes there, old terraces), fill below the plain --------
    float g = h;
    const float e = std::max(edge, 0.0f);
    const float steep = (1.0f - 0.5f * fan) * 0.09f + (1.0f - 0.6f * fan) * 0.55f * smoothstep(-0.35f, 0.6f, turned(q0, 2100.0f, seed0 ^ 0x71) + 0.3f * turned(q0, 500.0f, seed0 ^ 0x72));
    const float terrace = smoothstep(0.1f, 0.35f, turned(q0, 3300.0f, seed0 ^ 0x73)) * (1.0f - tidal);
    float gullies = 1.0f;
    if (edge > 0.0f) { // warped twice: value noise alone shows its square cells on a smooth slope
        const dvec2 w1 = q0 + 130.0 * dvec2(turned(q0, 210.0f, seed0 ^ 0x77), turned(q0, 210.0f, seed0 ^ 0x78));
        gullies += 0.34f * turned(w1, 390.0f, seed0 ^ 0x75) + 0.15f * turned(w1, 120.0f, seed0 ^ 0x76) + 0.05f * turned(q0, 40.0f, seed0 ^ 0x79);
    }
    float rise = steep * gullies * e * (1.0f + (e / 900.0f) * (e / 900.0f));
    const float step = 6.0f + 3.0f * turned(q0, 5200.0f, seed0 ^ 0x74); // height of the terrace
    const float bench = glm::mix(rise, step * smoothstep(0.0f, 45.0f, e) + std::max(0.0f, rise - steep * 420.0f), terrace);
    rise = std::max(bench, 0.0f);
    const float top = floor + rise, low = floor - 0.03f * e * (1.0f + (e / 500.0f) * (e / 500.0f));
    const float soft = std::min(0.4f * e * steep + 0.05f, 12.0f); // rounded shoulders
    const auto softMin = [](float a, float b, float k) {
        const float t = std::clamp(0.5f + 0.5f * (b - a) / k, 0.0f, 1.0f);
        return glm::mix(b, a, t) - k * t * (1.0f - t);
    };
    g = softMin(g, top, soft);
    g = -softMin(-g, -low, soft);
    if (edge <= 0.0f) g = floor;
    if (fill < 1.0f) g = glm::mix(std::min(h, g), g, fill);

    // --- Channels -----------------------------------------------------------------------------------------------------
    Site s;
    s.plain = (1.0f - smoothstep(-20.0f, 25.0f, edge)) * fill, s.fan = fan * s.plain, s.tidal = tidal, s.brine = brine;
    Near c;
    if (nearestChannel(p, *list, minHalf, c)) {
        const River::Point &a = *c.a, &b = *c.b;
        const float pt = c.t, pc = c.side;
        const vec2 pq = c.q;
        const u64 ps = c.seed;
        const float dist = std::abs(pc);
        const float half = c.half(minHalf);
        const float bend = glm::mix(a.bend, b.bend, pt);
        const float inner = std::clamp(pc > 0.0f ? bend : -bend, -1.0f, 1.0f);
        const float braid = glm::mix(a.braid, b.braid, pt), along = glm::mix(a.along, b.along, pt);
        const float wl = glm::mix(a.level, b.level, pt);
        const float depth = glm::mix(a.depth, b.depth, pt);
        const float over = c.over(minHalf);
        s.dist = dist, s.half = half, s.inner = inner, s.kind = a.kind, s.discharge = a.flow;
        // Undercut bank outside of a bend, a sand bank sloping up inside of it.
        const float sand = std::max(inner, 0.0f) * (a.kind == Channel ? 1.0f : 0.0f);
        const float bankWidth = 2.2f + 0.05f * half + (0.55f * half + 6.0f) * sand + (a.kind == Oxbow ? 9.0f : 0.0f) + 14.0f * tidal * smoothstep(30.0f, 90.0f, half);
        if (over < bankWidth) {
            const float up = std::max(over, 0.0f) / bankWidth;
            float bed;
            if (over >= 0.0f) bed = glm::mix(wl, std::max(g, wl + 0.3f), sand > 0.05f ? std::pow(up, 1.25f) : up * (2.0f - up));
            else {
                const float x = std::clamp(-over / half, 0.0f, 1.0f); // 0 at the bank .. 1 in the middle
                const float shelf = 0.55f + 0.35f * sand - 0.3f * std::max(-inner, 0.0f);
                bed = wl - depth * (0.12f * std::min(x * 12.0f, 1.0f) + 0.88f * std::pow(x, std::max(shelf, 0.2f))) * (1.0f + 0.25f * noise(vec2(along, 1.0f), 9.0f, ps ^ 0x83));
                const float across = pc / half, wide = smoothstep(24.0f, 40.0f, half) * (a.kind == Channel ? fill : 1.0f);
                if (a.kind != Oxbow && wide > 0.0f && minHalf <= 0.0f) { // islands, more of them where the river is wide
                    const float room = (1.0f - smoothstep(0.38f, 0.72f, std::abs(across)));
                    const float n = noise(vec2(along / 7.5f, across * 1.3f + 40.0f), 1.0f, ps ^ 0x84) + 0.25f * noise(vec2(along / 1.6f, across * 3.5f), 1.0f, ps ^ 0x85);
                    const float isle = wide * room * smoothstep(0.42f, 0.6f, n + 0.12f * tidal);
                    bed = glm::mix(bed, wl + 0.55f * (level + bank - wl) + 0.5f * noise(pq, 24.0f, ps ^ 0x86), isle);
                }
                if (braid > 0.02f) { // threads between gravel banks
                    const float n = noise(vec2(along / 3.4f, across * 4.2f), 1.0f, ps ^ 0x87) + 0.55f * noise(vec2(along / 1.3f, across * 9.0f), 1.0f, ps ^ 0x88);
                    const float threads = wl + 0.12f + 1.15f * n * std::min(x * 5.0f, 1.0f) - 0.5f * smoothstep(0.55f, 1.0f, x) - 0.25f;
                    bed = glm::mix(bed, std::max(threads, wl - depth), braid);
                }
                if (tidal > 0.0f && half > 90.0f) { // mud flats of a funnel: bare at the edge, creeks between them
                    const float n = turned(pq, 420.0f, ps ^ 0x89) + 0.45f * turned(pq, 130.0f, ps ^ 0x8A);
                    const float flat = tidal * (0.3f + 0.7f * fill) * smoothstep(90.0f, 220.0f, half) * (1.0f - smoothstep(0.18f, 0.5f, x + 0.12f * n));
                    bed = glm::mix(bed, wl - 0.25f + 0.55f * n, flat);
                }
            }
            const float open = std::min(g, bed); // off the coast: only where the channel lies deeper than the sea floor
            g = over < 0.0f ? glm::mix(open, std::min(bed, std::max(g, wl + 0.2f)), fan > 0.5f ? 1.0f : fill) : open;
        } else if (edge < 0.0f && a.kind == Channel) { // levee: the flood drops its sand beside the channel
            g += (0.35f + 0.25f * tidal) * std::exp(-(over - bankWidth) / (0.5f * half + 20.0f)) * (1.0f - sand);
        } else if (edge < 0.0f && a.kind == Arm) g += 0.55f * std::exp(-(over - bankWidth) / (0.6f * half + 25.0f));
        if (over < 4.0f) s.level = wl;
    }
    s.ground = g;
    out = s;
    return true;
}

bool GreatRivers::muddyAt(dvec2 p) const {
    const std::vector<int>* list = enabled_ ? riversAt(p) : nullptr;
    if (!list) return false;
    for (const int id : *list) {
        if (planet_->rivers()[id].parent >= 0) continue;
        const River& r = river(id);
        const vec2 at = r.fan.on ? r.fan.apex + r.fan.axis * (0.6f * r.fan.radius) : r.course.back().pos;
        const float reach = 3500.0f + (r.fan.on ? 0.9f * r.fan.radius : 25.0f * std::sqrt(r.course.back().flow));
        if (glm::distance(vec2(local(p, r.origin)), at) < reach) return true;
    }
    return false;
}

std::vector<GreatRivers::Mouth> GreatRivers::mouths() const {
    std::vector<Mouth> out;
    for (size_t id = 0; id < rivers_.size(); ++id) {
        const River& r = river(static_cast<int>(id));
        const auto& src = planet_->rivers()[id];
        const vec2 end = r.fan.on ? r.fan.apex + r.fan.axis * (0.6f * r.fan.radius) : r.course.back().pos;
        out.push_back({r.origin + dvec2(end), r.origin + dvec2(r.course.front().pos), src.discharge.back(), r.lengthKm, r.fan.on, src.parent < 0});
    }
    return out;
}

} // namespace vox
