#include "render/TreeWind.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace vox {

void TreeWind::reset() {
    if (pending_.valid()) pending_.wait();
    pending_ = {};
    map_.reset();
    states_.clear();
    center_ = dvec3(1e18);
}

std::shared_ptr<TreeWind::Map> TreeWind::build(std::vector<TreeInfo> trees, i64vec2 min, float voxelSize) {
    auto map = std::make_shared<Map>();
    map->min = min;
    if (trees.size() > 0xFFFF) trees.resize(0xFFFF);
    const float texel = MAP_TEXEL / voxelSize; // voxels
    const float margin = 1.5f / voxelSize;     // the bend fades out over this distance around the crown
    std::vector<Texel> cells(static_cast<size_t>(MAP_SIZE) * MAP_SIZE, Texel{0, {0, 0}, {0.0f, 0.0f}, 1.0f});
    for (size_t t = 0; t < trees.size(); ++t) {
        const TreeInfo& tree = trees[t];
        const vec2 c = vec2(dvec2(tree.base.x, tree.base.z) - dvec2(min)) / texel;
        const float r = (tree.radius + margin) / texel;
        const ivec2 lo = glm::max(ivec2(glm::floor(c - r)), ivec2(0)), hi = glm::min(ivec2(glm::ceil(c + r)), ivec2(MAP_SIZE - 1));
        for (int z = lo.y; z <= hi.y; ++z)
            for (int x = lo.x; x <= hi.x; ++x) {
                const float d = glm::length(vec2(x, z) + 0.5f - c) * texel;
                // 1 at the trunk, about a half at the edge of the crown: where crowns meet, the nearer tree wins smoothly.
                const float w = 1.0f - glm::smoothstep(0.4f * tree.radius, tree.radius + margin, d);
                if (w <= 0.0f) continue;
                Texel& cell = cells[static_cast<size_t>(z) * MAP_SIZE + x];
                const float m = d * voxelSize, crown = tree.radius * voxelSize;
                cell.flutter = std::min(cell.flutter, crown < 2.0f ? glm::smoothstep(0.0f, 0.8f * crown, m) : glm::smoothstep(1.0f, 3.0f, m));
                if (w > cell.weight[0]) {
                    cell.tree[1] = cell.tree[0];
                    cell.weight[1] = cell.weight[0];
                    cell.tree[0] = static_cast<u16>(t);
                    cell.weight[0] = w;
                } else if (w > cell.weight[1]) {
                    cell.tree[1] = static_cast<u16>(t);
                    cell.weight[1] = w;
                }
            }
    }
    for (size_t i = 0; i < cells.size(); ++i)
        if (cells[i].weight[0] > 0.0f) {
            Texel c = cells[i];
            c.cell = static_cast<u32>(i);
            // Fade towards the border of the map, so trees do not start to move at a visible line.
            const vec2 p = vec2(static_cast<float>(i % MAP_SIZE), static_cast<float>(i / MAP_SIZE)) + 0.5f - MAP_SIZE * 0.5f;
            const float fade = 1.0f - glm::smoothstep(MAP_SIZE * 0.36f, MAP_SIZE * 0.48f, glm::length(p));
            const float sum = c.weight[0] + c.weight[1];
            const float k = fade / std::max(sum, 1.0f);
            c.weight[0] *= k;
            c.weight[1] *= k;
            c.flutter *= std::min(sum, 1.0f) * fade;
            if (fade > 0.0f) map->texels.push_back(c);
        }
    map->trees = std::move(trees);
    return map;
}

void TreeWind::follow(dvec3 center, float voxelSize, const Gather& gather, const Submit& submit) {
    voxelSize_ = voxelSize;
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        std::shared_ptr<Map> next = pending_.get();
        std::unordered_map<u64, State> old;
        if (map_)
            for (size_t i = 0; i < states_.size(); ++i) old.emplace(map_->trees[i].id, states_[i]);
        states_.assign(next->trees.size(), {});
        for (size_t i = 0; i < states_.size(); ++i)
            if (const auto it = old.find(next->trees[i].id); it != old.end()) states_[i] = it->second;
        map_ = std::move(next);
    }
    if (pending_.valid() || strength <= 0.0f) return;
    const double moved = glm::length(dvec2(center.x - center_.x, center.z - center_.z)) * voxelSize;
    if (moved < 8.0) return;
    center_ = center;
    const double texel = MAP_TEXEL / voxelSize;
    const i64vec2 min(static_cast<i64>(std::floor(center.x - MAP_SIZE * 0.5 * texel)),
                      static_cast<i64>(std::floor(center.z - MAP_SIZE * 0.5 * texel)));
    auto promise = std::make_shared<std::promise<std::shared_ptr<Map>>>();
    pending_ = promise->get_future();
    submit([promise, gather, center, min, voxelSize] {
        promise->set_value(build(gather(center, (MAP_RADIUS + 8.0) / voxelSize), min, voxelSize));
    });
}

void TreeWind::update(float dt, float time, const std::function<vec3(dvec3)>& wind) {
    if (!map_) return;
    for (size_t i = 0; i < states_.size(); ++i) {
        const TreeInfo& t = map_->trees[i];
        const float h = t.height * voxelSize_;
        const vec3 w = wind((t.base + dvec3(0.0, t.height, 0.0)) * static_cast<double>(voxelSize_));
        const float speed = glm::length(vec2(w.x, w.z));
        // Wind pressure grows with the square of the speed; the lean saturates (crowns streamline).
        const float push = 0.00035f * speed * speed;
        const float lean = h * t.flex * push / (1.0f + push / 0.06f);
        const vec2 dir = speed > 1e-3f ? vec2(w.x, w.z) / speed : vec2(1.0f, 0.0f);
        const float omega = 6.2831853f * std::clamp(1.8f / std::sqrt(std::max(h, 0.5f)), 0.15f, 2.0f);
        const float phase = static_cast<float>(t.id & 0xFFFF) * (6.2831853f / 65536.0f);
        // Turbulence near the tree's own frequency keeps it swinging, along and a little across the wind.
        const float along = 0.45f * std::sin(0.93f * omega * time + phase) + 0.3f * std::sin(0.41f * omega * time + 2.7f * phase);
        const float across = 0.3f * std::sin(0.81f * omega * time + 1.9f * phase);
        State& s = states_[i];
        if (dt <= 0.0f) {
            s.pos = dir * lean;
            s.vel = vec2(0.0f);
            continue;
        }
        const vec2 target = (dir * (1.0f + along) + vec2(-dir.y, dir.x) * across) * lean;
        const int steps = std::clamp(static_cast<int>(std::ceil(dt * omega / 0.3f)), 1, 16);
        const float k = std::min(dt, 0.25f) / static_cast<float>(steps);
        for (int j = 0; j < steps; ++j) {
            s.vel += k * (omega * omega * (target - s.pos) - 2.0f * 0.25f * omega * s.vel);
            s.pos += k * s.vel;
        }
    }
}

float TreeWind::write(std::span<vec4> out, i64 originY, float scale) const {
    std::fill(out.begin(), out.end(), vec4(0.0f));
    float top = -1e30f;
    if (!map_) return top;
    const float toVoxels = strength * scale / voxelSize_;
    for (const Texel& c : map_->texels) {
        const TreeInfo& a = map_->trees[c.tree[0]];
        vec2 sway = states_[c.tree[0]].pos * c.weight[0];
        float base = static_cast<float>(a.base.y - static_cast<double>(originY)), height = a.height;
        if (c.weight[1] > 0.0f) {
            const TreeInfo& b = map_->trees[c.tree[1]];
            const float k = c.weight[1] / (c.weight[0] + c.weight[1]);
            sway += states_[c.tree[1]].pos * c.weight[1];
            base = glm::mix(base, static_cast<float>(b.base.y - static_cast<double>(originY)), k);
            height = glm::mix(height, b.height, k);
        }
        out[c.cell] = vec4(sway * toVoxels, base, std::max(std::floor(height * 8.0f), 1.0f) + std::clamp(c.flutter, 0.0f, 0.99f));
        top = std::max(top, base + height);
    }
    return top;
}

} // namespace vox
