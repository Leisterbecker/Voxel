#include "world/TerrainWind.hpp"

#include <glm/gtc/packing.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>

namespace vox {

namespace {
float smooth(vec2 e, float x) {
    const float t = std::clamp((x - e.x) / (e.y - e.x), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

void TerrainWind::Params::load(const nlohmann::json& j) {
    auto pair = [&](const char* key, vec2& v) {
        if (j.contains(key)) v = vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>());
        v.y = std::max(v.y, v.x + 1e-3f);
    };
    strength = std::clamp(j.value("strength", strength), 0.0f, 1.0f);
    ridge = std::max(j.value("ridge", ridge), 0.0f);
    ridgeMax = std::clamp(j.value("ridgeMax", ridgeMax), 0.0f, 3.0f);
    hollow = std::max(j.value("hollow", hollow), 0.0f);
    shelter = std::clamp(j.value("shelter", shelter), 0.0f, 1.0f);
    pair("shelterSlope", shelterSlope);
    channel = std::clamp(j.value("channel", channel), 0.0f, 1.0f);
    pair("channelDepth", channelDepth);
    narrow = std::clamp(j.value("narrow", narrow), 0.0f, 3.0f);
}

void TerrainWind::reset() {
    if (pending_.valid()) pending_.wait();
    pending_ = {};
    valid_ = active_ = false;
}

void TerrainWind::update(dvec2 observer, const HeightFn& heights, const SubmitFn& submit) {
    observer_ = observer;
    if (params.strength <= 0.0f) return;
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        ground_ = pending_.get();
        valid_ = true;
    }
    if (pending_.valid()) return;
    const dvec2 off = glm::abs(observer - (ground_.corner + dvec2(0.5 * GROUND * CELL)));
    if (valid_ && std::max(off.x, off.y) < TRAVEL * CELL) return;
    auto task = std::make_shared<std::packaged_task<Ground()>>([observer, heights] {
        Ground g;
        // Points on multiples of the cell size: a place has the same wind wherever it is seen from.
        g.corner = (glm::floor(observer / static_cast<double>(CELL)) - dvec2(GROUND / 2 - 1)) * static_cast<double>(CELL);
        g.h.resize(static_cast<size_t>(GROUND) * GROUND);
        heights(g.h.data(), g.corner, GROUND, CELL);
        return g;
    });
    pending_ = task->get_future();
    submit([task] { (*task)(); });
}

float TerrainWind::height(vec2 p) const {
    p = glm::clamp(p, vec2(0.0f), vec2(GROUND - 1.001f));
    const ivec2 i(p);
    const vec2 f = p - vec2(i);
    const float* h = ground_.h.data() + i.x + i.y * GROUND;
    return glm::mix(glm::mix(h[0], h[1], f.x), glm::mix(h[GROUND], h[GROUND + 1], f.x), f.y);
}

vec2 TerrainWind::pointWind(vec2 c, vec2 dir) const {
    const float h0 = height(c);
    // Ridges across the wind: how far the ground falls off up- and downstream, on several scales. Summits stand in the
    // wind from every side, so half of the fall-off across it counts too. Negative: hollows.
    const vec2 side(-dir.y, dir.x);
    float top = -1e9f, sum = 0.0f;
    for (const float r : {2.0f, 4.0f, 8.0f, 16.0f}) {
        const float along = h0 - 0.5f * (height(c + dir * r) + height(c - dir * r));
        const float across = h0 - 0.5f * (height(c + side * r) + height(c - side * r));
        const float s = (along + 0.5f * std::max(across, 0.0f)) / (r * CELL);
        top = std::max(top, s);
        sum += 0.25f * s;
    }
    const float speed = top > 0.0f ? 1.0f + params.ridgeMax * (1.0f - std::exp(-params.ridge * top / std::max(params.ridgeMax, 1e-3f)))
                                   : std::max(1.0f + params.hollow * sum, 0.4f);

    // Valleys: the direction in which the ground rises most to both sides is across, the wind keeps what blows along.
    vec2 v = dir;
    for (const float r : {8.0f, 4.0f}) {
        const float hx = height(c + vec2(r, 0)) + height(c - vec2(r, 0)) - 2.0f * h0;
        const float hz = height(c + vec2(0, r)) + height(c - vec2(0, r)) - 2.0f * h0;
        const float d = r * 0.70710678f;
        const float hd = height(c + vec2(d, d)) + height(c - vec2(d, d)) - height(c + vec2(d, -d)) - height(c - vec2(d, -d));
        // Second differences as a function of the direction: mean + swing * cos(2 (a - axis)).
        const float mean = 0.5f * (hx + hz), a = 0.5f * (hx - hz), b = 0.5f * hd;
        const float swing = std::sqrt(a * a + b * b);
        const float rise = (mean + swing) / (2.0f * r * CELL); // slope of the valley sides
        const float round = std::clamp((mean - swing) / std::max(mean + swing, 1e-3f), 0.0f, 1.0f); // 1 = basin without an axis
        const float k = smooth(params.channelDepth, rise) * (1.0f - round);
        if (k <= 0.0f) continue;
        const float ang = 0.5f * std::atan2(b, a);
        const vec2 cross(std::cos(ang), std::sin(ang)), axis(-cross.y, cross.x);
        const vec2 turned = axis * glm::dot(v, axis) * (1.0f + params.narrow * k * (r < 5.0f ? 1.0f : 0.5f)) +
                            cross * glm::dot(v, cross) * (1.0f - params.channel);
        v = glm::mix(v, turned, k);
    }

    // Lee: the steepest line up to the skyline against the wind that arrives here.
    const float len = glm::length(v);
    if (len < 1e-3f) return vec2(0.0f);
    const vec2 to = v / len;
    float sky = 0.0f;
    for (float d = 2.0f; d <= static_cast<float>(REACH); d *= 1.3f) {
        const float fade = std::min(2.0f * (1.0f - d / static_cast<float>(REACH + 1)), 1.0f); // the lee ends gradually
        sky = std::max(sky, (height(c - to * d) - h0) / (d * CELL) * fade);
    }
    // Ridge and narrow valley together: at most a little over the ridge's maximum.
    const float gain = len * speed, most = 1.2f * std::max(params.ridgeMax, 0.1f);
    const float total = gain > 1.0f ? 1.0f + most * std::tanh((gain - 1.0f) / most) : gain;
    return to * total * (1.0f - params.shelter * smooth(params.shelterSlope, sky));
}

void TerrainWind::respond(vec2 region) {
    const float speed = glm::length(region);
    // The grid follows the observer in whole cells; the ground reaches far enough around it.
    const dvec2 corner = (glm::floor(observer_ / static_cast<double>(CELL)) - dvec2(SIZE / 2 - 1)) * static_cast<double>(CELL);
    const vec2 origin = vec2((corner - ground_.corner) / static_cast<double>(CELL));
    active_ = valid_ && params.strength > 0.0f && speed > 1e-3f &&
              origin.x >= REACH && origin.y >= REACH && origin.x + SIZE + REACH <= GROUND && origin.y + SIZE + REACH <= GROUND;
    if (!active_) return;
    corner_ = corner;
    for (int j = 0; j < SIZE; ++j)
        for (int i = 0; i < SIZE; ++i) {
            const vec2 v = glm::mix(region, pointWind(origin + vec2(i, j), region / speed) * speed, params.strength);
            packed_[i + j * SIZE] = glm::packHalf2x16(v);
            wind_[i + j * SIZE] = glm::unpackHalf2x16(packed_[i + j * SIZE]); // exactly what the shader reads
        }
}

vec2 TerrainWind::at(dvec2 xz, vec2 region) const {
    if (!active_) return region;
    const vec2 p = vec2((xz - corner_) / static_cast<double>(CELL));
    // The outermost cell fades to the region's wind.
    const vec2 edge = glm::min(p, vec2(SIZE - 1) - p);
    const float w = std::clamp(std::min(edge.x, edge.y), 0.0f, 1.0f);
    if (w <= 0.0f) return region;
    const ivec2 i = glm::min(ivec2(p), ivec2(SIZE - 2));
    const vec2 f = p - vec2(i);
    const vec2* q = wind_.data() + i.x + i.y * SIZE;
    return glm::mix(region, glm::mix(glm::mix(q[0], q[1], f.x), glm::mix(q[SIZE], q[SIZE + 1], f.x), f.y), w);
}

} // namespace vox
