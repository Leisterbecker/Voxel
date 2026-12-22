#include "world/MountainClouds.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

namespace vox {

namespace {
float smooth(vec2 e, float x) { // also for e.x > e.y
    const float t = std::clamp((x - e.x) / (e.y - e.x), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

void MountainClouds::Params::load(const nlohmann::json& j) {
    auto pair = [&](const char* key, vec2& v) {
        if (j.contains(key)) v = vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>());
    };
    banners = j.value("banners", banners);
    bands = j.value("bands", bands);
    bannerLength = std::clamp(j.value("bannerLength", bannerLength), 50.0f, 3000.0f);
    pair("bannerWind", bannerWind);
    pair("bandHumidity", bandHumidity);
    pair("bandWind", bandWind);
    pair("prominence", prominence);
    pair("relief", relief);
}

MountainClouds::Map MountainClouds::read(dvec2 observer, const Params& p, const HeightFn& heights, const PointFn& exact) {
    Map m;
    // Cells on multiples of their size: the same summit is found from everywhere.
    m.corner = (glm::floor(observer / static_cast<double>(CELL)) - dvec2(SIZE / 2 - 1)) * static_cast<double>(CELL);
    std::vector<float> h(HEIGHTS * HEIGHTS);
    heights(h.data(), m.corner - dvec2(MARGIN * CELL), HEIGHTS, CELL);
    auto at = [&](int i, int j) { return h[(i + MARGIN) + (j + MARGIN) * HEIGHTS]; };

    std::vector<float> sorted;
    sorted.reserve(SIZE * SIZE);
    for (int j = 0; j < SIZE; ++j)
        for (int i = 0; i < SIZE; ++i) sorted.push_back(at(i, j));
    std::sort(sorted.begin(), sorted.end());
    m.base = sorted.front();
    m.unit = std::max(sorted.back() - sorted.front(), 1.0f) / 255.0f;
    m.valley = sorted[sorted.size() / 10];
    m.relief = sorted.back() - m.valley;
    for (int j = 0; j < SIZE; ++j)
        for (int i = 0; i < SIZE; ++i) {
            const int c = i + j * SIZE;
            const u32 q = static_cast<u32>(std::clamp(std::lround((at(i, j) - m.base) / m.unit), 0l, 255l));
            m.packed[c / 4] |= q << (8 * (c % 4));
        }

    // Summits: highest cell within 4 cells, well above the mean height of a ring 7 cells away.
    constexpr int R = 4, RING = 7;
    for (int j = 0; j < SIZE; ++j)
        for (int i = 0; i < SIZE; ++i) {
            const float y = at(i, j);
            bool top = true;
            for (int b = -R; b <= R && top; ++b)
                for (int a = -R; a <= R; ++a)
                    if ((a || b) && (at(i + a, j + b) > y || (at(i + a, j + b) == y && (b < 0 || (b == 0 && a < 0))))) {
                        top = false;
                        break;
                    }
            if (!top) continue;
            float ring = 0.0f;
            constexpr int N = 16;
            for (int k = 0; k < N; ++k) {
                const float w = 6.2831853f * static_cast<float>(k) / N;
                ring += at(i + static_cast<int>(std::lround(RING * std::cos(w))), j + static_cast<int>(std::lround(RING * std::sin(w)))) / N;
            }
            const float s = smooth(p.prominence, y - ring);
            if (s > 0.0f) m.peaks.push_back({m.corner + dvec2(i, j) * static_cast<double>(CELL), y, s});
        }
    std::stable_sort(m.peaks.begin(), m.peaks.end(), [](const Peak& a, const Peak& b) { return a.strength > b.strength; });
    if (m.peaks.size() > PEAKS) m.peaks.resize(PEAKS);
    // The coarse ground misses the summit by some dozen meters: climb to the real one.
    for (Peak& q : m.peaks) {
        q.y = exact(q.xz.x, q.xz.y);
        for (double step = 40.0; step > 6.0; step *= 0.5)
            for (int tries = 0; tries < 4; ++tries) {
                Peak best = q;
                for (int k = 0; k < 8; ++k) {
                    const double w = 0.785398163 * k;
                    const dvec2 x = q.xz + dvec2(std::cos(w), std::sin(w)) * step;
                    if (const float y = exact(x.x, x.y); y > best.y) best.xz = x, best.y = y;
                }
                if (best.y <= q.y) break;
                q = best;
            }
    }
    return m;
}

void MountainClouds::reset() {
    if (pending_.valid()) pending_.wait();
    pending_ = {};
    valid_ = false;
}

void MountainClouds::update(dvec2 observer, float dt, const HeightFn& heights, const PointFn& exact, const SubmitFn& submit) {
    const float k = 1.0f - std::exp(-dt / 15.0f);
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const dvec2 old = map_.corner;
        const bool jump = !valid_;
        map_ = pending_.get();
        valid_ = true;
        if (jump || glm::length(map_.corner - old) > 0.5 * SIZE * CELL) valley_ = map_.valley, relief_ = map_.relief;
    }
    valley_ += (map_.valley - valley_) * k;
    relief_ += (map_.relief - relief_) * k;
    if (pending_.valid()) return;
    const dvec2 off = glm::abs(observer - (map_.corner + dvec2((SIZE / 2 - 0.5) * CELL)));
    if (valid_ && std::max(off.x, off.y) < 5.0 * CELL) return;
    auto task = std::make_shared<std::packaged_task<Map()>>(
        [observer, p = params, heights, exact] { return read(observer, p, heights, exact); });
    pending_ = task->get_future();
    submit([task] { (*task)(); });
}

float MountainClouds::bannerStrength(const AtmosphereState& s) const {
    if (!valid_ || map_.peaks.empty()) return 0.0f;
    // Wind over the summit in moist air; under a closed deck the summits have clouds of their own.
    return std::clamp(params.banners * smooth(params.bannerWind, s.windSpeed) * smooth(vec2(0.35f, 0.6f), s.humidity) *
                          (1.0f - smooth(vec2(0.75f, 0.97f), s.cloudCover)), 0.0f, 1.0f);
}

float MountainClouds::bandStrength(const AtmosphereState& s) const {
    if (!valid_) return 0.0f;
    // Damp air over wet ground, or the morning's valley fog lifting along the slopes; wind blows the bands away.
    const float damp = std::max(smooth(vec2(0.2f, 0.7f), s.wetness), 0.8f * smooth(vec2(0.0005f, 0.004f), s.fogDensity));
    return std::clamp(params.bands * damp * smooth(params.bandHumidity, s.humidity) * smooth(params.bandWind, s.windSpeed) *
                          smooth(params.relief, relief_), 0.0f, 1.0f);
}

} // namespace vox
