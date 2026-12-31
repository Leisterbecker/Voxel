#include "world/Orography.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <numbers>

namespace vox {

void OrographyParams::load(const nlohmann::json& j) {
    enabled = j.value("enabled", enabled);
    upwindKm = std::max(j.value("upwindKm", upwindKm), 0.5f);
    threshold = std::max(j.value("threshold", threshold), 0.0f);
    cloudUp = std::max(j.value("cloudUp", cloudUp), 1.0f);
    cloudDown = std::max(j.value("cloudDown", cloudDown), 1.0f);
    rainUp = std::max(j.value("rainUp", rainUp), 1.0f);
    rainDown = std::max(j.value("rainDown", rainDown), 1.0f);
    foehnWarming = j.value("foehnWarming", foehnWarming);
}

Orography::Heights Orography::read(dvec2 observer, const HeightFn& heights) {
    Heights r;
    // Cells on whole kilometers: the same ground gives the same weather from everywhere.
    r.corner = (glm::floor(observer / static_cast<double>(CELL)) - dvec2(SIZE / 2 - 1)) * static_cast<double>(CELL);
    std::vector<float> h(HEIGHTS * HEIGHTS);
    heights(h.data(), r.corner - dvec2(MARGIN * CELL), HEIGHTS, CELL);
    // The flow follows the ground smoothed over about two kilometers.
    r.h.resize(h.size());
    for (int j = 0; j < HEIGHTS; ++j)
        for (int i = 0; i < HEIGHTS; ++i) {
            float sum = 0.0f;
            for (int b = -1; b <= 1; ++b)
                for (int a = -1; a <= 1; ++a)
                    sum += h[std::clamp(i + a, 0, HEIGHTS - 1) + std::clamp(j + b, 0, HEIGHTS - 1) * HEIGHTS] *
                           static_cast<float>((2 - std::abs(a)) * (2 - std::abs(b)));
            r.h[i + j * HEIGHTS] = sum / 16.0f;
        }
    return r;
}

void Orography::reset() {
    if (pending_.valid()) pending_.wait();
    pending_ = {};
    valid_ = false;
}

void Orography::offer(Heights h) {
    corner_ = h.corner;
    heights_ = std::move(h.h);
    windDir_ = 1e4f; // the lift is computed anew
    stale_ = pending_.valid();
    valid_ = true;
}

void Orography::update(dvec2 observer, float windDir, const HeightFn& heights, const SubmitFn& submit) {
    if (!params.enabled) return;
    const dvec2 off = glm::abs(observer - (corner_ + dvec2(0.5 * (SIZE - 1) * CELL)));
    const double away = std::max(off.x, off.y);
    bool dirty = false;
    auto take = [&](Heights&& r) {
        corner_ = r.corner;
        heights_ = std::move(r.h);
        dirty = true;
    };
    if (!valid_ || away > 0.4 * SIZE * CELL) {
        if (pending_.valid()) pending_.wait(), pending_ = {}, stale_ = false;
        take(read(observer, heights));
    } else if (pending_.valid()) {
        if (pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            Heights r = pending_.get();
            if (!stale_) take(std::move(r));
            stale_ = false;
        }
    } else if (away > 6.0 * CELL) {
        if (submit) {
            auto task = std::make_shared<std::packaged_task<Heights()>>([observer, heights] { return read(observer, heights); });
            pending_ = task->get_future();
            submit([task] { (*task)(); });
        } else {
            take(read(observer, heights));
        }
    }
    if (dirty || windDir_ > 999.0f || std::abs(std::remainder(windDir - windDir_, 360.0f)) > 3.0f) {
        windDir_ = windDir;
        computeLift();
    }
    valid_ = true;
}

void Orography::computeLift() {
    const float d = windDir_ * std::numbers::pi_v<float> / 180.0f;
    const vec2 dir(std::sin(d), -std::cos(d)); // the wind blows towards dir (x, z)
    float w[MARGIN], total = 0.0f;
    for (int k = 1; k < MARGIN; ++k) total += w[k] = std::exp(-static_cast<float>(k) * CELL / 1000.0f / params.upwindKm);
    packed_.fill(0);
    strongest_ = 0.0f;
    for (int j = 0; j < SIZE; ++j)
        for (int i = 0; i < SIZE; ++i) {
            float mean = 0.0f;
            for (int k = 1; k < MARGIN; ++k) {
                const float x = static_cast<float>(i + MARGIN) - dir.x * static_cast<float>(k);
                const float y = static_cast<float>(j + MARGIN) - dir.y * static_cast<float>(k);
                const int ix = static_cast<int>(x), iy = static_cast<int>(y);
                const float fx = x - static_cast<float>(ix), fy = y - static_cast<float>(iy);
                const float* r = &heights_[ix + iy * HEIGHTS];
                mean += w[k] * glm::mix(glm::mix(r[0], r[1], fx), glm::mix(r[HEIGHTS], r[HEIGHTS + 1], fx), fy);
            }
            const float lift = heightAt(i, j) - mean / total;
            const int q = std::clamp(static_cast<int>(std::lround(lift / LIFT_STEP)) + 128, 0, 255);
            const int c = i + j * SIZE;
            lift_[c] = static_cast<float>(q - 128) * LIFT_STEP;
            strongest_ = std::max(strongest_, std::abs(lift_[c]));
            packed_[c / 4] |= static_cast<u32>(q) << (8 * (c % 4));
        }
}

float Orography::liftAt(dvec2 xz) const {
    if (!active()) return 0.0f;
    const dvec2 p = (xz - corner_) / static_cast<double>(CELL);
    if (p.x < 0.0 || p.y < 0.0 || p.x >= SIZE - 1 || p.y >= SIZE - 1) return 0.0f;
    const int i = static_cast<int>(p.x), j = static_cast<int>(p.y);
    const float fx = static_cast<float>(p.x - i), fy = static_cast<float>(p.y - j);
    const float* r = &lift_[i + j * SIZE];
    return glm::mix(glm::mix(r[0], r[1], fx), glm::mix(r[SIZE], r[SIZE + 1], fx), fy);
}

void Orography::apply(AtmosphereState& s, float lift, const OrographyParams& p) {
    const float up = std::max(lift - p.threshold, 0.0f), down = std::max(-lift - p.threshold, 0.0f);
    if (up <= 0.0f && down <= 0.0f) return;
    const float moist = std::clamp((s.humidity - 0.3f) / 0.4f, 0.0f, 1.0f);
    const float rise = std::min(up / p.cloudUp, 1.0f) * moist * std::min(s.cloudCover * 5.0f, 1.0f);
    const float sink = std::min(down / p.cloudDown, 1.0f);
    s.cloudCover = (s.cloudCover + (1.0f - s.cloudCover) * rise) * (1.0f - 0.85f * sink);
    s.cloudStratus += 0.6f * rise;
    s.cloudDensity = (s.cloudDensity + (1.0f - s.cloudDensity) * 0.5f * rise) * (1.0f - 0.5f * sink);
    const float rain = up > 0.0f ? 1.0f + std::min(up / p.rainUp, 1.0f) : 1.0f - std::min(down / p.rainDown, 0.95f);
    s.rain = std::min(s.rain * rain, 1.0f);
    s.snow = std::min(s.snow * rain, 1.0f);
    s.storm *= std::min(rain, 1.0f);
    s.hail *= std::min(rain, 1.0f);
    s.temperature += p.foehnWarming * down;
    s.humidity = std::clamp(s.humidity + 0.15f * rise - 0.35f * sink, 0.1f, 1.0f);
}

} // namespace vox
