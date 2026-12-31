#include "world/TreeFall.hpp"

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
// Leaning by |v| radians towards v (x/z).
glm::quat leaning(vec2 v) {
    const float a = glm::length(v);
    return a < 1e-5f ? glm::quat(1, 0, 0, 0) : glm::angleAxis(a, vec3(v.y / a, 0.0f, -v.x / a));
}
} // namespace

void TreeFall::prepare(float vs, vec2 sway, float push) {
    voxelSize_ = vs;
    const float tall = std::max(height * vs, 1.0f);
    angles_.clear();
    if (kind == Limb) {
        // It tears off and falls through the air, held back by its leaves.
        creak_ = 0.25f, start_ = 0.0f, sway_ = vec2(0.0f);
        const float down = static_cast<float>(std::max(from.y - to.y, 1.0)) * vs, top = 9.0f;
        float y = 0.0f, v = 0.0f, t = 0.0f;
        while (y < down && t < 12.0f) {
            angles_.push_back(y / down);
            v += (9.81f - 9.81f * v * v / (top * top)) / RATE, y += v / RATE, t += 1.0f / RATE;
        }
        angles_.push_back(1.0f);
        landing_ = creak_ + static_cast<float>(angles_.size() - 1) / RATE;
        return;
    }
    creak_ = glm::mix(kind == Uprooted ? 1.6f + 0.05f * std::min(tall, 30.0f) : 1.3f, 0.5f, push);
    sway_ = sway / tall;
    if (glm::length(sway_) > 0.25f) sway_ *= 0.25f / glm::length(sway_);
    start_ = std::clamp(glm::dot(sway_, vec2(dir.x, dir.z)) + 0.05f, 0.07f, std::max(0.5f * angle, 0.071f));
    // A rod that topples over its lower end; the crown catches the air.
    float a = start_, w = 0.06f + 0.25f * push;
    for (int i = 0; a < angle && i < 60 * 20; ++i) {
        angles_.push_back(a);
        w += (1.5f * 9.81f / tall * std::sin(a) * 0.85f + 0.8f * push * std::cos(a) - 0.55f * w * w) / RATE;
        a += w / RATE;
    }
    angles_.push_back(angle);
    landing_ = creak_ + static_cast<float>(angles_.size() - 1) / RATE;
}

float TreeFall::at(float t) const {
    if (angles_.empty()) return 0.0f;
    const float x = std::max(t, 0.0f) * RATE;
    const size_t i = static_cast<size_t>(x);
    if (i + 1 >= angles_.size()) return angles_.back();
    return glm::mix(angles_[i], angles_[i + 1], x - static_cast<float>(i));
}

float TreeFall::speed(float t) const {
    if (t <= creak_ || t >= landing_) return 0.0f;
    const float per = (at(t - creak_ + 0.5f / RATE) - at(t - creak_ - 0.5f / RATE)) * RATE;
    return per * (kind == Limb ? static_cast<float>(from.y - to.y) : height) * voxelSize_;
}

TreeFall::Pose TreeFall::pose(float t) const {
    glm::quat rot;
    dvec3 p;
    const float after = t - landing_, bounce = after > 0.0f ? std::exp(-3.5f * after) * std::abs(std::sin(7.0f * after)) : 0.0f;
    if (kind == Limb) {
        const float k = t < creak_ ? 0.0f : at(t - creak_), turned = k * k * (3.0f - 2.0f * k);
        rot = glm::slerp(stand, lie, turned);
        p = glm::mix(from, to, dvec3(std::sqrt(k), k, std::sqrt(k)));
        p.y += 0.12 / voxelSize_ * bounce;
    } else {
        vec2 v;
        const vec2 d(dir.x, dir.z);
        if (t < creak_) { // the gusts work it loose
            const float s = std::clamp(t / creak_, 0.0f, 1.0f), e = s * s;
            v = glm::mix(sway_, d * start_, e) + d * (0.012f * std::sin(9.0f * t) * s * (1.0f - s) * 4.0f);
        } else {
            v = d * (at(t - creak_) - 0.03f * bounce);
        }
        rot = leaning(v) * stand;
        const float k = std::clamp(at(t - creak_) / angle, 0.0f, 1.0f), move = t < creak_ ? 0.0f : k;
        // A broken trunk slides off its stump late in the fall; roots tip over their edge.
        const float drop = kind == Snapped ? glm::smoothstep(0.55f, 1.0f, move) : move, out = kind == Snapped ? move * move : move;
        p = glm::mix(from, to, dvec3(out, drop * (kind == Snapped ? drop : 1.0f), out));
    }
    return {p - dvec3(rot * pivot), rot};
}

void TreeFall::axis(float t, dvec3& foot, vec3& along) const {
    const Pose q = pose(t);
    foot = q.pos + dvec3(q.rot * pivot);
    along = q.rot * vec3(0.0f, 1.0f, 0.0f);
}

} // namespace vox
