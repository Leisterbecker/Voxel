#include "world/PlaceMood.hpp"

#include "core/Hash.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

namespace vox {

namespace {
constexpr double STEP = 8.0;     // m of travel after which the places are read again
constexpr double FLY_CELL = 3.0; // m, at most one home per cell
constexpr int FLY_CELLS = 14;    // cells to every side (42 m)

float smooth(float a, float b, float x) { // also for a > b
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
float unit(u64 seed, u64 k) { return hashToFloat(hashCombine(seed, k)); }
} // namespace

void PlaceMood::Params::load(const nlohmann::json& j) {
    mist = j.value("mist", mist);
    shafts = j.value("shafts", shafts);
    dew = j.value("dew", dew);
    fireflies = j.value("fireflies", fireflies);
    mushrooms = j.value("mushrooms", mushrooms);
    mistDensity = j.value("mistDensity", mistDensity);
    mistFalloff = std::max(j.value("mistFalloff", mistFalloff), 0.01f);
    mistDepth = j.value("mistDepth", mistDepth);
    canopyHaze = j.value("canopyHaze", canopyHaze);
}

PlaceMood::Map PlaceMood::read(dvec2 center, const PlaceFn& place) {
    Map m;
    m.center = center;
    // The air here: mean over a few dozen meters.
    float wet = 0.0f, canopy = 0.0f, meadow = 0.0f;
    int n = 0;
    for (int j = -2; j <= 2; ++j)
        for (int i = -2; i <= 2; ++i, ++n) {
            const Place p = place(center.x + i * 12.0, center.y + j * 12.0);
            wet += p.moisture, canopy += p.canopy, meadow += p.meadow;
        }
    m.moisture = wet / static_cast<float>(n);
    m.canopy = canopy / static_cast<float>(n);
    m.meadow = meadow / static_cast<float>(n);
    // Homes of fireflies on a world grid: the same insect is found from everywhere.
    const i64 cx = static_cast<i64>(std::floor(center.x / FLY_CELL)), cz = static_cast<i64>(std::floor(center.y / FLY_CELL));
    for (i64 z = cz - FLY_CELLS; z <= cz + FLY_CELLS; ++z)
        for (i64 x = cx - FLY_CELLS; x <= cx + FLY_CELLS; ++x) {
            const u64 h = hash2(x, z, 0x6C0F17u);
            const float rank = unit(h, 1);
            if (rank > 0.4f) continue;
            const dvec2 xz((static_cast<double>(x) + unit(h, 2)) * FLY_CELL, (static_cast<double>(z) + unit(h, 3)) * FLY_CELL);
            const Place p = place(xz.x, xz.y);
            if (p.habitat <= 0.0f || rank > 0.4f * p.habitat) continue;
            m.homes.push_back({dvec3(xz.x, p.ground, xz.y), rank / 0.4f, h});
        }
    return m;
}

PlaceMood::WetMap PlaceMood::readWet(dvec2 observer, const WetFn& wet) {
    constexpr int N = FogSurface::SIZE;
    WetMap m;
    const double snap = 4.0 * MIST_CELL;
    m.corner = glm::floor(observer / snap + 0.5) * snap - dvec2(0.5 * N * MIST_CELL);
    m.cells.resize(N * N);
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            Wet& c = m.cells[i + j * N];
            c = wet(m.corner.x + i * static_cast<double>(MIST_CELL), m.corner.y + j * static_cast<double>(MIST_CELL));
            m.share += (c.wet > 0.3f ? 1.0f : 0.0f) / static_cast<float>(N * N);
        }
    return m;
}

bool PlaceMood::waterMap(dvec2& corner, std::vector<u8>& water) const {
    if (!mistValid_ || (corner == wet_.corner && !water.empty())) return false;
    corner = wet_.corner;
    water.resize(wet_.cells.size());
    for (size_t i = 0; i < water.size(); ++i) water[i] = wet_.cells[i].water;
    return true;
}

float PlaceMood::wetAt(dvec2 xz) const {
    constexpr int N = FogSurface::SIZE;
    const dvec2 p = (xz - wet_.corner) / static_cast<double>(MIST_CELL) + 0.5;
    if (!mistValid_ || p.x < 0.0 || p.y < 0.0 || p.x >= N || p.y >= N) return 0.0f;
    return wet_.cells[static_cast<int>(p.x) + static_cast<int>(p.y) * N].wet;
}

bool PlaceMood::mistSurface(float strength, const std::function<float(dvec2)>& regionTop, float sink) {
    constexpr int N = FogSurface::SIZE;
    if (!mistValid_ || wet_.share <= 0.0f || strength <= 0.0f) return false;
    for (int j = 0; j < N; ++j)
        for (int i = 0; i < N; ++i) {
            const int c = i + j * N;
            const Wet& w = wet_.cells[c];
            const float s = strength * w.wet;
            // Dry ground: the mist stays a few meters below (deep enough to thin out, shallow enough that the surface
            // rises over the banks and not only at the middle of the water).
            constexpr float BELOW = 5.0f;
            const float k = 1.0f - std::min(s / 0.4f, 1.0f);
            const float mist = w.ground + params.mistDepth * std::min(s * 1.5f, 1.0f) - BELOW * k * k;
            mistTop_[c] = std::max(regionTop(wet_.corner + dvec2(i, j) * static_cast<double>(MIST_CELL)) - sink, mist);
        }
    mistSurface_.corner = wet_.corner;
    mistSurface_.cell = MIST_CELL;
    mistSurface_.pack(mistTop_);
    return true;
}

float PlaceMood::mistTopAt(dvec2 xz) const {
    constexpr int N = FogSurface::SIZE;
    const dvec2 p = glm::clamp((xz - mistSurface_.corner) / static_cast<double>(MIST_CELL), dvec2(0.0), dvec2(N - 1.001));
    const int i = static_cast<int>(p.x), j = static_cast<int>(p.y);
    const float fx = static_cast<float>(p.x - i), fy = static_cast<float>(p.y - j);
    const float* r = &mistTop_[i + j * N];
    return glm::mix(glm::mix(r[0], r[1], fx), glm::mix(r[N], r[N + 1], fx), fy);
}

void PlaceMood::reset() {
    if (mistPending_.valid()) mistPending_.wait();
    mistPending_ = {};
    mistValid_ = false;
    if (pending_.valid()) pending_.wait();
    pending_ = {};
    valid_ = false;
}

void PlaceMood::update(dvec2 observer, float dt, const PlaceFn& place, const WetFn& wet, const SubmitFn& submit) {
    if (mistPending_.valid() && mistPending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        wet_ = mistPending_.get();
        wetShare_ = wet_.share;
        mistValid_ = true;
    }
    const dvec2 off = glm::abs(observer - (wet_.corner + dvec2(0.5 * FogSurface::SIZE * MIST_CELL)));
    if (!mistPending_.valid() && (!mistValid_ || std::max(off.x, off.y) > 5.0 * MIST_CELL)) {
        auto task = std::make_shared<std::packaged_task<WetMap()>>([observer, wet] { return readWet(observer, wet); });
        mistPending_ = task->get_future();
        submit([task] { (*task)(); });
    }
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const bool jump = !valid_;
        const dvec2 old = map_.center;
        map_ = pending_.get();
        valid_ = true;
        if (jump || glm::length(map_.center - old) > 10.0 * STEP) moisture_ = map_.moisture, canopy_ = map_.canopy, meadow_ = map_.meadow;
    }
    const float k = 1.0f - std::exp(-dt / 4.0f);
    moisture_ += (map_.moisture - moisture_) * k;
    canopy_ += (map_.canopy - canopy_) * k;
    meadow_ += (map_.meadow - meadow_) * k;
    if (pending_.valid() || (valid_ && glm::length(observer - map_.center) < STEP)) return;
    auto task = std::make_shared<std::packaged_task<Map()>>([observer, place] { return read(observer, place); });
    pending_ = task->get_future();
    submit([task] { (*task)(); });
}

float PlaceMood::mist(const AtmosphereState& s, const Air& a) const {
    // Rises when the ground cools towards sunset, stays over night, dissolves in the morning sun.
    const float sun = a.morning ? 1.0f - smooth(4.0f, 20.0f, a.sunElevation) : 1.0f - smooth(-3.0f, 7.0f, a.sunElevation);
    return std::clamp(params.mist * sun * smooth(6.0f, 2.5f, s.windSpeed) * smooth(0.42f, 0.62f, s.humidity) *
                          (1.0f - 0.7f * smooth(0.5f, 1.0f, s.cloudCover)) * (1.0f - smooth(0.05f, 0.4f, std::max(s.rain, s.snow))) *
                          smooth(-6.0f, 1.0f, a.temperature), 0.0f, 1.0f);
}

float PlaceMood::haze(const AtmosphereState& s, const Air& a) const {
    // Low sun into the humid air between the trunks; stronger in the morning, when the night's damp still hangs there.
    const float sun = smooth(1.0f, 6.0f, a.sunElevation) * (1.0f - smooth(28.0f, 48.0f, a.sunElevation)) * (a.morning ? 1.0f : 0.55f);
    return params.shafts * params.canopyHaze * sun * smooth(0.45f, 0.85f, canopy_) * smooth(0.35f, 0.65f, moisture_) *
           smooth(0.4f, 0.65f, s.humidity) * (1.0f - smooth(0.6f, 0.95f, s.cloudCover)) * smooth(9.0f, 4.0f, s.windSpeed);
}

float PlaceMood::dew(const AtmosphereState& s, const Air& a) const {
    // Clear, calm nights; gone two or three hours after sunrise. Frost takes its place below zero.
    const float sun = a.morning ? smooth(-14.0f, -4.0f, a.sunElevation) * (1.0f - smooth(14.0f, 30.0f, a.sunElevation)) : 0.0f;
    return std::clamp(params.dew * sun * smooth(6.0f, 3.0f, s.windSpeed) * smooth(0.4f, 0.6f, s.humidity) *
                          (1.0f - smooth(0.6f, 0.95f, s.cloudCover)) * (1.0f - smooth(0.1f, 0.5f, s.wetness)) * smooth(0.5f, 3.0f, a.temperature) *
                          (0.6f + 0.4f * smooth(0.3f, 0.6f, moisture_)), 0.0f, 1.0f);
}

float PlaceMood::fireflies(const AtmosphereState& s, const Air& a) const {
    // From dusk on, most in the first hours of the night, fewer towards morning.
    const float night = (1.0f - smooth(-9.0f, -3.0f, a.sunElevation)) * (a.morning ? 0.35f : 1.0f);
    return std::clamp(params.fireflies * night * a.summer * smooth(10.0f, 15.0f, a.temperature) * smooth(5.0f, 2.5f, s.windSpeed) *
                          (1.0f - smooth(0.02f, 0.2f, s.rain)), 0.0f, 1.0f);
}

float PlaceMood::mushrooms(const AtmosphereState& s, const Air& a) const {
    // The fungus always glows a little; it shows once it is dark, brighter in damp air and after rain, not in frost.
    const float dark = 1.0f - smooth(-8.0f, 0.0f, a.sunElevation);
    const float damp = 0.45f + 0.55f * std::max(smooth(0.45f, 0.75f, s.humidity), smooth(0.1f, 0.6f, s.wetness));
    return std::max(params.mushrooms, 0.0f) * dark * damp * smooth(0.0f, 6.0f, a.temperature);
}

void PlaceMood::flies(dvec3 eye, double t, float strength, std::vector<Fly>& out) const {
    out.clear();
    if (strength <= 0.01f) return;
    for (const Home& h : map_.homes) {
        if (h.rank > strength) continue;
        // Slow loops around the home, half a meter to two meters above the ground.
        const double p = 6.2831853 * unit(h.seed, 4), f = 0.10 + 0.12 * unit(h.seed, 5);
        const double w = t * 6.2831853 * f * 0.35;
        Fly q;
        q.pos = h.pos + dvec3(1.3 * std::sin(w + p) + 0.5 * std::sin(2.3 * w + 2.0 * p), 0.5 + 1.5 * unit(h.seed, 6) + 0.35 * std::sin(1.7 * w + p),
                              1.3 * std::cos(0.9 * w + 1.7 * p) + 0.5 * std::sin(1.9 * w + p));
        // A flash every few seconds, swelling and fading; dark in between.
        const double period = 2.2 + 3.5 * unit(h.seed, 7), x = t / period + unit(h.seed, 8);
        const float phase = static_cast<float>(x - std::floor(x));
        q.light = smooth(0.0f, 0.12f, phase) * (1.0f - smooth(0.2f, 0.45f, phase));
        const float d = static_cast<float>(glm::length(q.pos - eye));
        q.light *= 1.0f - smooth(28.0f, 40.0f, d);
        if (q.light > 0.01f) out.push_back(q);
    }
    if (out.size() > FLIES) {
        std::nth_element(out.begin(), out.begin() + FLIES, out.end(),
                         [&](const Fly& a, const Fly& b) { return glm::length(a.pos - eye) < glm::length(b.pos - eye); });
        out.resize(FLIES);
    }
}

} // namespace vox
