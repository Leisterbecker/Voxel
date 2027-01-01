// Current of brooks and rivers (D-W52): the segments of the hydrology know how fast their water runs; between them and across
// the bed it is blended here. Also the map of it for the renderer (RiverFlow.hpp).
#include "world/Hydrology.hpp"
#include "world/RiverFlow.hpp"
#include "world/WorldGenerator.hpp"

#include <glm/gtc/packing.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

vec2 Hydrology::current(double x, double z, float stage) const {
    if (!enabled_) return vec2(0.0f);
    std::shared_ptr<const Tile> tiles[4];
    float weights[4];
    const int count = tilesAt(x, z, tiles, weights);
    vec2 sum(0.0f);
    float all = 0.0f;
    const float m = 1.0f / voxelSize_;
    for (int c = 0; c < count; ++c) {
        const Tile& t = *tiles[c];
        const int n = t.n;
        const int i = std::clamp(static_cast<int>(std::floor((x - t.x0) / cellVox_)), 0, n - 2), j = std::clamp(static_cast<int>(std::floor((z - t.z0) / cellVox_)), 0, n - 2);
        const auto& bucket = t.buckets[std::clamp(i / t.bucketCells, 0, t.bucketsPerSide - 1) + std::clamp(j / t.bucketCells, 0, t.bucketsPerSide - 1) * t.bucketsPerSide];
        if (bucket.empty()) continue;
        const float gain = t.stageGain.empty() ? 0.0f : t.stageGain[i + j * n] / 255.0f, low = t.stageLow.empty() ? 0.0f : t.stageLow[i + j * n] / 255.0f;
        // A flood runs faster and takes the water beside the bed along, a drought leaves a trickle.
        const float rise = stage > 0.0f ? gain * stage : low * stage, over = smooth(0.35f, 1.2f, rise), haste = rise > 0.0f ? 1.0f + 0.75f * rise : 1.0f + 0.6f * rise;
        const vec2 p(static_cast<float>(x), static_cast<float>(z));
        for (const int si : bucket) {
            const Segment& s = t.segs[si];
            if (s.va <= 0.0f) continue;
            const vec2 ab = s.b - s.a;
            const float len2 = std::max(glm::dot(ab, ab), 1e-6f), u = std::clamp(glm::dot(p - s.a, ab) / len2, 0.0f, 1.0f);
            const float dist = glm::length(p - (s.a + ab * u)), r = std::max(glm::mix(s.ra, s.rb, u), 0.3f * m), q = dist / r;
            const float across = q < 1.0f ? 1.0f - 0.65f * q * q : 0.35f * std::exp(-(dist - r) / glm::mix(0.6f * m, 1.2f * r + 5.0f * m, over));
            if (across < 0.01f) continue;
            const float w = weights[c] * across * across;
            const float speed = std::max(glm::mix(s.va, s.vb, u), s.step ? 2.0f : 0.0f);
            sum += ab / std::sqrt(len2) * (w * across * (speed * haste + 0.35f * std::max(rise, 0.0f))), all += w;
        }
    }
    return all > 0.0f ? sum / all : vec2(0.0f);
}

vec2 WorldGenerator::currentAt(double x, double z) const {
    const float stage = waterStage_;
    vec2 v = hydro_ ? hydro_->current(x, z, stage) : vec2(0.0f);
    if (greatRivers_) {
        const vec2 g = greatRivers_->currentAt(planetPosition(x, z), stage);
        if (glm::dot(g, g) > glm::dot(v, v)) v = g;
    }
    return v;
}

void RiverFlow::Params::load(const nlohmann::json& j) {
    look = j.value("look", look), pull = j.value("pull", pull), drift = j.value("drift", drift);
    if (j.contains("stand")) stand = {j.at("stand")[0].get<float>(), j.at("stand")[1].get<float>()};
}

void RiverFlow::update(dvec2 observer, float stage, const CurrentFn& current, const SubmitFn& submit, double depth) {
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) map_ = pending_.get();
    if (pending_.valid()) return;
    const dvec2 off = map_ ? glm::abs(observer - map_->corner - dvec2(0.5 * SIZE * CELL)) : dvec2(1e9);
    if (std::max(off.x, off.y) < 0.12 * SIZE * CELL && std::abs(map_->stage - stage) < 0.15f && std::abs(map_->depth - depth) < 4.0) return;
    auto task = std::make_shared<std::packaged_task<std::shared_ptr<const Map>()>>([=] {
        auto m = std::make_shared<Map>();
        m->corner = (glm::floor(observer / static_cast<double>(CELL)) - dvec2(SIZE / 2)) * static_cast<double>(CELL);
        m->stage = stage, m->depth = depth;
        m->cells.resize(static_cast<size_t>(SIZE) * SIZE);
        for (int j = 0; j < SIZE; ++j)
            for (int i = 0; i < SIZE; ++i) {
                const vec2 v = current(m->corner.x + i * static_cast<double>(CELL), m->corner.y + j * static_cast<double>(CELL));
                m->strongest = std::max(m->strongest, glm::length(v));
                m->cells[static_cast<size_t>(j) * SIZE + i] = glm::packSnorm2x16(v / MOST);
            }
        return std::shared_ptr<const Map>(m);
    });
    pending_ = task->get_future();
    submit([task] { (*task)(); });
}

void RiverFlow::reset() {
    if (pending_.valid()) pending_.wait(), pending_ = {};
    map_ = nullptr;
}

float RiverFlow::grip(float depth, float speed, bool afloat) const {
    return params.pull * (afloat ? 1.0f : 0.9f * smooth(params.stand.x, params.stand.y, depth * speed));
}

} // namespace vox
