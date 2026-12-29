#include "render/TreeWind.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>

namespace vox {

void TreeWind::reset() {
    if (pending_.valid()) pending_.wait();
    pending_ = {};
    map_.reset();
    states_.clear();
    filled_.fill(nullptr);
    center_ = dvec3(1e18);
}

std::shared_ptr<TreeWind::Map> TreeWind::build(Field field, i64vec2 min, float voxelSize) {
    auto map = std::make_shared<Map>();
    map->min = min;
    std::vector<TreeInfo> rigid;
    for (TreeInfo& t : field.trees) (t.flex > 0.0f ? map->trees : rigid).push_back(t);
    std::vector<TreeInfo>& trees = map->trees;
    if (trees.empty()) return map;
    if (trees.size() > 0xFFFF) trees.resize(0xFFFF);
    map->baseY = static_cast<i64>(trees[0].base.y);
    const float texel = MAP_TEXEL / voxelSize; // voxels
    const float margin = 1.5f / voxelSize;     // the bend fades out over this distance around the crown
    // Calls f(cell index, distance to the center in voxels) for the cells of a circle.
    const auto circle = [&](const TreeInfo& t, float r, auto&& f) {
        const vec2 c = vec2(dvec2(t.base.x, t.base.z) - dvec2(min)) / texel;
        r /= texel;
        const ivec2 lo = glm::max(ivec2(glm::floor(c - r)), ivec2(0)), hi = glm::min(ivec2(glm::ceil(c + r)), ivec2(MAP_SIZE - 1));
        for (int z = lo.y; z <= hi.y; ++z)
            for (int x = lo.x; x <= hi.x; ++x)
                f(static_cast<size_t>(z) * MAP_SIZE + x, glm::length(vec2(x, z) + 0.5f - c) * texel);
    };
    std::vector<Texel> cells(static_cast<size_t>(MAP_SIZE) * MAP_SIZE, Texel{0, {0, 0}, {0.0f, 0.0f}, 1.0f, 0.0f, 0.0f});
    for (size_t t = 0; t < trees.size(); ++t) {
        const TreeInfo& tree = trees[t];
        const float crown = tree.radius * voxelSize;
        circle(tree, tree.radius + margin, [&](size_t i, float d) {
            // 1 at the trunk, about a half at the edge of the crown: where crowns meet, the nearer tree wins smoothly.
            const float w = 1.0f - glm::smoothstep(0.4f * tree.radius, tree.radius + margin, d);
            if (w <= 0.0f) return;
            Texel& cell = cells[i];
            const float m = d * voxelSize;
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
        });
    }
    // Walls and rocks under a crown must not be dragged along.
    const float clear = 1.0f / voxelSize;
    for (const TreeInfo& r : rigid)
        circle(r, r.radius + 3.0f * clear, [&](size_t i, float d) {
            const float k = glm::smoothstep(r.radius + clear, r.radius + 3.0f * clear, d);
            cells[i].weight[0] *= k;
            cells[i].weight[1] *= k;
        });
    for (size_t i = 0; i < cells.size(); ++i) {
        Texel c = cells[i];
        if (c.weight[0] <= 0.0f) continue;
        c.cell = static_cast<u32>(i);
        // Fade towards the border of the map, so trees do not start to move at a visible line.
        const vec2 p = vec2(static_cast<float>(i % MAP_SIZE), static_cast<float>(i / MAP_SIZE)) + 0.5f - MAP_SIZE * 0.5f;
        const float fade = 1.0f - glm::smoothstep(MAP_SIZE * 0.34f, MAP_SIZE * 0.46f, glm::length(p));
        if (fade <= 0.0f) continue;
        const float sum = c.weight[0] + c.weight[1];
        // Base and top of the two trees, mixed by weight; a slope rising above the base counts as ground.
        const TreeInfo &a = trees[c.tree[0]], &b = trees[c.weight[1] > 0.0f ? c.tree[1] : c.tree[0]];
        const float share = c.weight[1] / sum;
        const float baseA = static_cast<float>(a.base.y - static_cast<double>(map->baseY));
        const float baseB = static_cast<float>(b.base.y - static_cast<double>(map->baseY));
        const float base = glm::mix(baseA, baseB, share), top = glm::mix(baseA + a.height, baseB + b.height, share);
        c.ground = i < field.ground.size() ? std::max(base, field.ground[i] - static_cast<float>(map->baseY)) : base;
        c.height = top - c.ground;
        if (c.height < 1.0f) continue; // a bush below a cliff
        const float k = fade / std::max(sum, 1.0f);
        c.weight[0] *= k;
        c.weight[1] *= k;
        c.flutter = std::clamp(c.flutter * std::min(sum, 1.0f) * fade, 0.0f, 0.99f);
        map->texels.push_back(c);
    }
    return map;
}

void TreeWind::follow(dvec3 center, float voxelSize, const Gather& gather, const Submit& submit, const Standing& standing) {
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
        filled_.fill(nullptr);
        checkNext_ = 0;
    }
    if (map_ && !states_.empty() && standing) {
        // A few trees per frame, all of them within a second or so.
        for (size_t k = 0; k < std::min<size_t>(states_.size(), 32); ++k) {
            checkNext_ = (checkNext_ + 1) % states_.size();
            const TreeInfo& t = map_->trees[checkNext_];
            if (t.trunk >= 0) states_[checkNext_].standing = standing(i64vec3(glm::floor(t.base)) + i64vec3(0, t.trunk, 0));
        }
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
    submit([promise, gather, min, texel, voxelSize] { promise->set_value(build(gather(min, MAP_SIZE, texel), min, voxelSize)); });
}

void TreeWind::update(float dt, float time, const std::function<vec3(dvec3)>& wind, std::span<const Body> bodies) {
    if (!map_) return;
    for (size_t i = 0; i < states_.size(); ++i) {
        const TreeInfo& t = map_->trees[i];
        const float h = t.height * voxelSize_;
        const vec3 w = wind((t.base + dvec3(0.0, t.height, 0.0)) * static_cast<double>(voxelSize_));
        const float speed = glm::length(vec2(w.x, w.z));
        // Wind pressure grows with the square of the speed; the lean saturates (crowns streamline).
        const float push = 0.00035f * speed * speed;
        const float most = 0.06f + 0.09f * glm::smoothstep(20.0f, 38.0f, speed); // a hurricane bends them down (D-W54)
        const float lean = h * t.flex * push / (1.0f + push / most);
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
        vec2 target = (dir * (1.0f + along) + vec2(-dir.y, dir.x) * across) * lean;
        if (h < BUSH_HEIGHT)
            for (const Body& b : bodies) {
                const dvec3 d = b.position - t.base * static_cast<double>(voxelSize_);
                const float reach = t.radius * voxelSize_ + b.radius;
                if (std::abs(d.y) > h || glm::length(dvec2(d.x, d.z)) > reach) continue;
                target += b.velocity * (0.05f * (1.0f - 0.5f * static_cast<float>(glm::length(dvec2(d.x, d.z))) / reach));
            }
        const int steps = std::clamp(static_cast<int>(std::ceil(dt * omega / 0.3f)), 1, 16);
        const float k = std::min(dt, 0.25f) / static_cast<float>(steps);
        for (int j = 0; j < steps; ++j) {
            s.vel += k * (omega * omega * (target - s.pos) - 2.0f * 0.25f * omega * s.vel);
            s.pos += k * s.vel;
        }
    }
}

vec2 TreeWind::swayOf(dvec3 base) const {
    if (!map_ || strength <= 0.0f) return vec2(0.0f);
    for (size_t i = 0; i < states_.size(); ++i)
        if (const dvec3 d = map_->trees[i].base - base; std::abs(d.x) < 1.0 && std::abs(d.z) < 1.0) return states_[i].standing ? states_[i].pos * strength : vec2(0.0f);
    return vec2(0.0f);
}

float TreeWind::write(std::span<vec4> out, int buffer, i64 originY, float scale) {
    float top = -1e30f;
    if (!map_) return top;
    if (filled_[buffer] != map_.get()) {
        std::fill(out.begin(), out.end(), vec4(0.0f));
        filled_[buffer] = map_.get();
    }
    std::span<vec4> change = out.subspan(out.size() / 2);
    thread_local std::vector<vec4> tip; // of every tree: sway, change
    tip.resize(states_.size());
    const float toVoxels = strength * scale / voxelSize_;
    for (size_t i = 0; i < states_.size(); ++i) {
        State& s = states_[i];
        const vec2 now = s.standing ? s.pos * toVoxels : vec2(0.0f);
        tip[i] = vec4(now, s.known ? now - s.written : vec2(0.0f));
        s.written = now;
        s.known = true;
    }
    const float offset = static_cast<float>(map_->baseY - originY);
    for (const Texel& c : map_->texels) {
        const vec4 sway = tip[c.tree[0]] * c.weight[0] + tip[c.tree[1]] * c.weight[1];
        // Mapped memory: whole values, never read back.
        out[c.cell] = vec4(sway.x, sway.y, c.ground + offset, std::floor(c.height * 8.0f) + c.flutter);
        change[c.cell] = vec4(sway.z, sway.w, 0.0f, 0.0f);
        top = std::max(top, c.ground + offset + c.height);
    }
    return top;
}

} // namespace vox
