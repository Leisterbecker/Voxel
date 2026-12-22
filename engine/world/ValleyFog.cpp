#include "world/ValleyFog.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

namespace vox {

namespace {

// Separable window filter over n x n values: op folds the 2r + 1 neighbours (clamped at the rim).
template <class Op> void window(std::vector<float>& v, int n, int r, Op op) {
    std::vector<float> t(v.size());
    for (int pass = 0; pass < 2; ++pass) {
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                float a = v[i + j * n];
                for (int k = -r; k <= r; ++k) {
                    if (k == 0) continue;
                    const int x = pass ? i : std::clamp(i + k, 0, n - 1), y = pass ? std::clamp(j + k, 0, n - 1) : j;
                    a = op(a, v[x + y * n]);
                }
                t[i + j * n] = a;
            }
        v.swap(t);
    }
}
void blur(std::vector<float>& v, int n, int r) {
    window(v, n, r, [](float a, float b) { return a + b; });
    const float k = 1.0f / static_cast<float>((2 * r + 1) * (2 * r + 1));
    for (float& x : v) x *= k;
}

} // namespace

void FogSurface::pack(const std::array<float, SIZE * SIZE>& top) {
    const auto [lo, hi] = std::minmax_element(top.begin(), top.end());
    base = *lo;
    unit = std::max((*hi - *lo) / 255.0f, 1e-3f);
    packed.fill(0);
    for (int c = 0; c < SIZE * SIZE; ++c)
        packed[c / 4] |= static_cast<u32>(std::lround((top[c] - base) / unit)) << (8 * (c % 4));
}

ValleyFog::Map ValleyFog::read(dvec2 observer, const HeightFn& heights) {
    Map m;
    const double snap = 8.0 * CELL;
    m.corner = glm::floor(observer / snap + 0.5) * snap - dvec2(0.5 * SIZE * CELL);
    std::vector<float> lo(HEIGHTS * HEIGHTS);
    heights(lo.data(), m.corner - dvec2(MARGIN * CELL), HEIGHTS, CELL);
    std::vector<float> hi = lo;
    window(lo, HEIGHTS, FLOOR_RADIUS, [](float a, float b) { return std::min(a, b); });
    window(hi, HEIGHTS, FLOOR_RADIUS, [](float a, float b) { return std::max(a, b); });
    // Twice: the surface of the fog is smooth and nearly level across a valley.
    for (int k = 0; k < 2; ++k) blur(lo, HEIGHTS, BLUR), blur(hi, HEIGHTS, BLUR);
    m.floor.resize(SIZE * SIZE);
    m.relief.resize(SIZE * SIZE);
    for (int j = 0; j < SIZE; ++j)
        for (int i = 0; i < SIZE; ++i) {
            const int s = (i + MARGIN) + (j + MARGIN) * HEIGHTS;
            m.floor[i + j * SIZE] = lo[s];
            m.relief[i + j * SIZE] = hi[s] - lo[s];
            m.maxRelief = std::max(m.maxRelief, hi[s] - lo[s]);
        }
    return m;
}

void ValleyFog::reset() {
    if (pending_.valid()) pending_.wait();
    pending_ = {};
    valid_ = active_ = false;
}

void ValleyFog::update(dvec2 observer, const HeightFn& heights, const SubmitFn& submit) {
    if (pending_.valid()) {
        if (pending_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        map_ = pending_.get();
        valid_ = true;
    }
    const dvec2 off = glm::abs(observer - (map_.corner + dvec2(0.5 * SIZE * CELL)));
    if (valid_ && std::max(off.x, off.y) < 8.0 * CELL) return;
    auto task = std::make_shared<std::packaged_task<Map()>>([observer, heights] { return read(observer, heights); });
    pending_ = task->get_future();
    submit([task] { (*task)(); });
}

bool ValleyFog::surface(float flatTop, float depth, float strength) {
    active_ = valid_ && map_.maxRelief > MIN_RELIEF;
    if (!active_) return false;
    surface_.corner = map_.corner;
    surface_.cell = CELL;
    for (int c = 0; c < SIZE * SIZE; ++c) {
        const float r = map_.relief[c];
        const float t = std::clamp((r - MIN_RELIEF) / (FULL_RELIEF - MIN_RELIEF), 0.0f, 1.0f);
        const float pool = map_.floor[c] + depth + strength * std::min(FILL * r, MAX_DEPTH);
        top_[c] = flatTop + (pool - flatTop) * t * t * (3.0f - 2.0f * t);
    }
    surface_.pack(top_);
    return true;
}

float ValleyFog::topAt(dvec2 xz, float flatTop) const {
    if (!active_) return flatTop;
    const dvec2 p = glm::clamp((xz - surface_.corner) / static_cast<double>(CELL), dvec2(0.0), dvec2(SIZE - 1.001));
    const int i = static_cast<int>(p.x), j = static_cast<int>(p.y);
    const float fx = static_cast<float>(p.x - i), fy = static_cast<float>(p.y - j);
    const float* r = &top_[i + j * SIZE];
    return glm::mix(glm::mix(r[0], r[1], fx), glm::mix(r[SIZE], r[SIZE + 1], fx), fy);
}

} // namespace vox
