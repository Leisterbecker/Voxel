#include "RiverDrift.hpp"

#include "world/Materials.hpp"
#include "world/VoxelModel.hpp"
#include "world/World.hpp"

#include <algorithm>
#include <cmath>

namespace game {

namespace {
constexpr double NEAREST = 13.0, SPAWN = 42.0, FARTHEST = 58.0; // m from the observer
constexpr u32 FIRST_ID = 0x52000000u; // instance ids no animal has

struct Shape {
    ivec3 size;
    std::vector<MaterialId> v;
    explicit Shape(ivec3 s) : size(s), v(static_cast<size_t>(s.x) * s.y * s.z, AIR) {}
    void set(int x, int y, int z, MaterialId m) {
        if (x >= 0 && y >= 0 && z >= 0 && x < size.x && y < size.y && z < size.z) v[static_cast<size_t>(x) + static_cast<size_t>(y) * size.x + static_cast<size_t>(z) * size.x * size.y] = m;
    }
    VoxelModel model(ivec3 anchor) const { return VoxelModel(size, anchor, v); }
};
} // namespace

void RiverDrift::bind(const MaterialRegistry& mats, const RegisterFn& add) {
    for (auto& m : models_) m.clear();
    const auto put = [&](Kind k, const Shape& s, ivec3 anchor, float scale, float out) {
        if (const int id = add(s.model(anchor)); id >= 0) models_[k].push_back({id, scale, out});
    };
    Rng rng(0x5EA7);
    // Leaves, single or a few that stick together, in voxels of 4 cm.
    for (const char* name : {"oak_leaves", "beech_leaves", "maple_leaves", "birch_leaves", "leaf_litter"})
        if (const MaterialId m = mats.find(name); m != AIR)
            for (const int n : {1, 5}) {
                Shape s({7, 1, 7});
                for (int k = 0; k < n; ++k) {
                    const int x = n == 1 ? 3 : rng.rangeInt(0, 5), z = n == 1 ? 3 : rng.rangeInt(0, 5);
                    s.set(x, 0, z, m), s.set(x + 1, 0, z, m), s.set(x, 0, z + 1, m);
                }
                put(Leaf, s, {3, 0, 3}, 0.5f, 0.0f);
            }
    const MaterialId wood = mats.find("driftwood"), dead = mats.find("deadwood"), bark = mats.find("oak_bark"), green = mats.find("oak_leaves_dark");
    for (int k = 0; k < 3; ++k) {
        Shape s({9, 2, 7});
        for (int x = 0; x < 9; ++x) s.set(x, 0, 3 + (x > 4 && k == 1), k == 2 ? wood : dead);
        for (int q = 1; q <= 2 + k; ++q) s.set(3 + q, q > 2, 3 - q, dead);
        put(Twig, s, {4, 0, 3}, 0.5f, 0.0f);
    }
    if (const MaterialId reed = mats.find("reed_dry"); reed != AIR)
        for (int k = 0; k < 2; ++k) {
            Shape s({14, 2, 5});
            for (int q = 0; q < 3 + 2 * k; ++q) {
                const int z = rng.rangeInt(0, 4), from = rng.rangeInt(0, 4);
                for (int x = from; x < from + 9; ++x) s.set(x, q & 1, z, reed);
            }
            put(Reed, s, {7, 0, 2}, 0.6f, 0.0f);
        }
    for (int k = 0; k < 3; ++k) { // broken off in the storm that brought the flood
        Shape s({20, 9, 17});
        for (int x = 0; x < 20; ++x) s.set(x, 1, 8 + (x > 9 ? 1 : 0), bark), s.set(x, x < 8 ? 2 : 1, 8 + (x > 9 ? 1 : 0), bark);
        for (int side = -1; side <= 1; side += 2)
            for (int q = 1; q <= 5 + k; ++q) {
                const int x = (side > 0 ? 10 : 6) + q, z = 8 + side * q, y = 1 + (q + k) / 3;
                s.set(x, y, z, bark);
                if (k && q > 2)
                    for (int l = 0; l < 6; ++l) s.set(x + rng.rangeInt(-2, 2), y + rng.rangeInt(0, 2), z + rng.rangeInt(-2, 2), green);
            }
        put(Branch, s, {10, 1, 8}, 1.0f, 0.2f);
    }
    if (const MaterialId earth = mats.find("dirt"), grass = mats.find("grass_blade"); earth != AIR) {
        Shape s({8, 5, 7});
        for (int z = 0; z < 7; ++z)
            for (int x = 0; x < 8; ++x) {
                const float d = glm::length(vec2((static_cast<float>(x) - 3.5f) / 4.0f, (static_cast<float>(z) - 3.0f) / 3.5f));
                if (d > 1.0f) continue;
                s.set(x, 0, z, earth);
                if (grass != AIR)
                    for (int y = 1; y <= rng.rangeInt(0, 3); ++y) s.set(x, y, z, grass);
            }
        put(Sod, s, {4, 0, 3}, 1.0f, -0.4f);
    }
    for (int k = 0; k < 3; ++k) { // trunks of 2.4 to 3.8 m with the stubs of their branches
        const int len = 24 + 7 * k;
        Shape s({len, 7, 7});
        const MaterialId skin = k == 1 ? mats.find("oak_bark_dark") : k == 2 ? bark : dead;
        for (int x = 0; x < len; ++x) { // thinner towards the top and a little crooked, bark gone in places
            const float t = static_cast<float>(x) / static_cast<float>(len - 1), r = glm::mix(2.0f, 1.0f, t) + (x < 2 ? 0.7f : 0.0f);
            const vec2 c(2.7f, 3.0f + 0.9f * std::sin(t * 3.6f + static_cast<float>(k)));
            for (int y = 0; y < 7; ++y)
                for (int z = 0; z < 7; ++z)
                    if (glm::length(vec2(static_cast<float>(y), static_cast<float>(z)) - c) <= r) s.set(x, y, z, x == 0 || rng.chance(0.12f) ? wood : skin);
        }
        for (const int x : {len / 4, len / 2, 3 * len / 4}) { // stubs
            const int side = rng.chance(0.5f) ? 1 : -1;
            for (int q = 1; q <= 3; ++q) s.set(x + q / 2, 3 + q / 2, 3 + side * q, skin);
        }
        s.set(len / 3, 5, 3, skin), s.set(len / 3 + 1, 6, 3, skin);
        put(Trunk, s, {len / 2, 3, 3}, 1.0f, -0.4f);
    }
    if (const MaterialId ice = mats.find("ice"), snow = mats.find("snow"); ice != AIR)
        for (int k = 0; k < 3; ++k) {
            const int n = 7 + 5 * k;
            Shape s({n, 2, n});
            const float turn = rng.uniform() * 6.0f, c = 0.5f * static_cast<float>(n - 1);
            for (int z = 0; z < n; ++z)
                for (int x = 0; x < n; ++x) {
                    const vec2 p(static_cast<float>(x) - c, static_cast<float>(z) - c);
                    const float r = c * (0.82f + 0.18f * std::cos(3.0f * std::atan2(p.y, p.x) + turn));
                    if (glm::length(p) > r + 0.3f) continue;
                    s.set(x, 0, z, ice);
                    if (glm::length(p) < 0.7f * r) s.set(x, 1, z, snow);
                }
            put(Floe, s, {n / 2, 0, n / 2}, 1.0f, -0.4f);
        }
    bound_ = true;
}

// Uppermost water around the height `near` with nothing on it.
bool RiverDrift::top(const World& world, const MaterialRegistry& mats, double x, double z, double near, double& y) const {
    i64vec3 p(static_cast<i64>(std::floor(x)), static_cast<i64>(std::floor(near)) + 6, static_cast<i64>(std::floor(z)));
    MaterialId above = world.voxel(p);
    for (int k = 0; k < 40; ++k) {
        --p.y;
        const MaterialId m = world.voxel(p);
        if (mats.isWater(m)) {
            y = static_cast<double>(p.y + 1);
            return above == AIR || mats.isPlant(above);
        }
        if (m != AIR && !mats.isPlant(m) && k > 8) return false;
        above = m;
    }
    return false;
}

void RiverDrift::spawn(const Scene& s, const World& world, const MaterialRegistry& mats, const CurrentFn& current, const SurfaceFn& surface, float voxelSize, bool close) {
    const double vs = voxelSize, a = rng_.uniform() * 6.2831853, r = close ? 4.0 + (SPAWN - 4.0) * rng_.uniform() : NEAREST + (SPAWN - NEAREST) * std::sqrt(rng_.uniform());
    const dvec2 off(std::cos(a) * r, std::sin(a) * r), at = dvec2(s.observer.x, s.observer.z) + off / vs;
    const vec2 v = current(at.x, at.y);
    const float speed = glm::length(v);
    if (speed < 0.15f) return;
    if (!close && glm::dot(vec2(off), v) > 0.0f && rng_.chance(0.75f)) return; // rather from upstream, it comes by then
    Piece p;
    p.pos = {at.x, 0.0, at.y};
    if (!top(world, mats, at.x, at.y, surface(at.x, at.y), p.pos.y)) return;
    const float flood = glm::smoothstep(0.2f, 1.1f, s.flood);
    const float share[KINDS] = {0.5f + 2.5f * s.leaves, 0.45f + 0.5f * flood, 0.2f + 0.5f * flood, 1.5f * flood, 0.6f * flood, 0.35f * flood * glm::smoothstep(0.5f, 1.2f, speed), 5.0f * s.floes};
    float sum = 0.0f;
    for (int k = 0; k < KINDS; ++k) sum += models_[k].empty() ? 0.0f : share[k];
    float pick = rng_.uniform() * sum;
    for (int k = 0; k < KINDS; ++k) {
        if (models_[k].empty()) continue;
        p.kind = static_cast<Kind>(k);
        if ((pick -= share[k]) <= 0.0f) break;
    }
    if (models_[p.kind].empty()) return;
    p.model = static_cast<u8>(rng_.rangeInt(0, static_cast<int>(models_[p.kind].size()) - 1));
    p.goal = p.pos.y, p.vel = v;
    p.yaw = p.kind == Trunk ? std::atan2(-v.y, v.x) + rng_.range(-0.4f, 0.4f) : rng_.uniform() * 6.28f;
    p.spin = rng_.range(-0.5f, 0.5f), p.phase = rng_.uniform() * 6.28f, p.id = FIRST_ID + (next_++ & 0xFFFFFu);
    if (close) p.age = 10.0f;
    pieces_.push_back(p);
}

void RiverDrift::update(float dt, const Scene& s, const World& world, const MaterialRegistry& mats, const CurrentFn& current, const SurfaceFn& surface, float voxelSize) {
    if (!bound_) return;
    const float want = s.amount * (7.0f + 16.0f * s.leaves + 22.0f * glm::smoothstep(0.2f, 1.1f, s.flood) + 26.0f * s.floes);
    if (fill_ && s.amount > 0.0f) {
        for (int k = 0; k < 3000 && static_cast<float>(pieces_.size()) < want; ++k) spawn(s, world, mats, current, surface, voxelSize, true);
        fill_ = pieces_.empty();
    } else if ((wait_ -= dt) <= 0.0f && static_cast<float>(pieces_.size()) < want) {
        wait_ = 0.12f;
        for (int k = 0; k < 3; ++k) spawn(s, world, mats, current, surface, voxelSize, false);
    }
    const double toV = 1.0 / voxelSize;
    for (Piece& p : pieces_) {
        p.age += dt, p.look -= dt;
        vec2 v = current(p.pos.x, p.pos.z);
        const float speed = glm::length(v);
        double y = p.pos.y;
        if (speed > 0.02f) { // round the banks and stones
            const float reach = p.kind == Trunk ? 1.2f : 0.5f, a0 = std::atan2(v.y, v.x);
            bool free = false;
            for (const float turn : {0.0f, 0.6f, -0.6f, 1.2f, -1.2f}) {
                const float a = a0 + (static_cast<int>(p.id) & 1 ? turn : -turn);
                if (!top(world, mats, p.pos.x + std::cos(a) * reach * toV, p.pos.z + std::sin(a) * reach * toV, p.pos.y, y)) continue;
                v = vec2(std::cos(a), std::sin(a)) * speed * (turn == 0.0f ? 1.0f : 0.8f), free = true;
                break;
            }
            if (!free) v = vec2(0.0f);
        }
        p.vel += (dvec2(v) - p.vel) * (1.0 - std::exp(-dt / (p.kind == Trunk ? 1.2 : 0.4)));
        p.pos.x += p.vel.x * dt * toV, p.pos.z += p.vel.y * dt * toV;
        p.stuck = glm::length(p.vel) < 0.05 ? p.stuck + dt : 0.0f;
        if (p.look <= 0.0f) {
            p.look = 0.1f;
            if (!top(world, mats, p.pos.x, p.pos.z, p.pos.y, p.goal)) p.stuck += 0.1f, p.goal = p.pos.y;
        }
        const double fall = 4.0 * dt * toV; // over a step it drops, it does not jump
        p.pos.y += std::clamp((p.goal - p.pos.y) * (1.0 - std::exp(-dt * 6.0)), -fall, fall);
        if (p.kind == Trunk) { // long ones turn into the current
            const float to = std::atan2(-static_cast<float>(p.vel.y), static_cast<float>(p.vel.x));
            float d = std::remainder(to - p.yaw, 6.2831853f);
            if (std::abs(d) > 1.5708f) d -= std::copysign(3.1415927f, d); // either end first
            p.yaw += d * (1.0f - std::exp(-dt * 0.5f * speed)) + p.spin * 0.05f * dt;
        } else p.yaw += p.spin * std::min(speed, 1.5f) * dt;
        const double away = glm::length(dvec2(p.pos.x - s.observer.x, p.pos.z - s.observer.z)) * voxelSize;
        if (p.stuck > 14.0f || p.age > 300.0f || s.amount <= 0.0f) p.gone += dt * 0.7f;
        if (away > FARTHEST) p.gone = 2.0f;
    }
    std::erase_if(pieces_, [](const Piece& p) { return p.gone >= 1.0f; });
}

void RiverDrift::append(std::vector<VoxelInstance>& out, float voxelSize) const {
    const double unit = 0.1 / voxelSize; // level-0 voxels per 0.1 m
    for (const Piece& p : pieces_) {
        const Model& m = models_[p.kind][p.model];
        VoxelInstance v;
        v.model = static_cast<u32>(m.id);
        // Comes up from below and goes down there again.
        const float sunk = std::max(1.0f - std::min(p.age / 1.5f, 1.0f), p.gone);
        const double bob = p.kind == Leaf ? 0.1 : 0.35 * std::sin(p.age * 1.7f + p.phase) * std::min(1.0, 0.3 + glm::length(p.vel));
        v.pos = p.pos + dvec3(0.0, (m.out + bob - 6.0 * sunk) * unit, 0.0);
        const float sway = p.kind == Leaf || p.kind == Trunk ? 0.02f : 0.06f;
        v.rot = glm::angleAxis(p.yaw, vec3(0, 1, 0)) * glm::angleAxis(sway * std::sin(p.age * 1.3f + p.phase), vec3(0, 0, 1)) * glm::angleAxis(sway * std::sin(p.age * 1.9f), vec3(1, 0, 0));
        v.scale = m.scale * static_cast<float>(unit);
        v.id = p.id;
        out.push_back(v);
    }
}

} // namespace game
