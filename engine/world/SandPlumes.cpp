#include "world/SandPlumes.hpp"

#include "core/Profiler.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <nlohmann/json.hpp>

namespace vox {

namespace {
constexpr int G = SandPlumes::SIZE + 2 * SandPlumes::MARGIN;
constexpr int S = 4; // cells between two looks at the kind of ground
constexpr int GS = G / S + 2;

float smooth(float a, float b, float v) {
    const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float bilinear(const std::vector<float>& f, int n, float x, float z) {
    x = std::clamp(x, 0.0f, n - 1.001f), z = std::clamp(z, 0.0f, n - 1.001f);
    const int i = static_cast<int>(x), j = static_cast<int>(z);
    const float u = x - i, v = z - j;
    const float* a = &f[i + static_cast<size_t>(j) * n];
    return glm::mix(glm::mix(a[0], a[1], u), glm::mix(a[n], a[n + 1], u), v);
}
} // namespace

void SandPlumes::Params::load(const nlohmann::json& j) {
    const auto pair = [&](const char* k, vec2& v) {
        if (j.contains(k)) v = vec2(j[k].at(0).get<float>(), j[k].at(1).get<float>());
    };
    strength = j.value("strength", strength);
    length = j.value("length", length);
    density = j.value("density", density);
    range = j.value("range", range);
    pair("wind", wind), pair("drop", drop);
}

std::shared_ptr<const SandPlumes::Ground> SandPlumes::read(dvec2 observer, float shift, const HeightFn& heights, const SandFn& sand) {
    VOX_PROFILE_SCOPE("Sandfahnen: Gelaende");
    auto g = std::make_shared<Ground>();
    g->corner = glm::floor(observer / static_cast<double>(CELL)) * static_cast<double>(CELL) - dvec2(0.5 * G * CELL);
    g->shift = shift;
    g->sand.resize(static_cast<size_t>(GS) * GS);
    for (int j = 0; j < GS; ++j)
        for (int i = 0; i < GS; ++i) {
            const float s = sand(g->corner.x + i * S * CELL, g->corner.y + j * S * CELL);
            g->sand[i + static_cast<size_t>(j) * GS] = s;
            g->dunes |= s > 0.05f;
        }
    if (!g->dunes) return g;
    g->height.resize(static_cast<size_t>(G) * G);
    heights(g->height.data(), g->corner, G, CELL);
    return g;
}

std::shared_ptr<const SandPlumes::Map> SandPlumes::blow(const Ground& g, vec2 dir, const Params& p) {
    if (!g.dunes) return nullptr;
    VOX_PROFILE_SCOPE("Sandfahnen: Wind");
    auto m = std::make_shared<Map>();
    m->corner = g.corner + dvec2(MARGIN * CELL);
    m->dir = dir;
    m->base = *std::min_element(g.height.begin(), g.height.end()) - 5.0f;
    m->words.assign(WORDS, 0u);
    // Crests: the ground rises to them with the wind and falls away behind.
    std::vector<float> crest(g.height.size(), 0.0f);
    for (int j = 2; j < G - 2; ++j)
        for (int i = 2; i < G - 2; ++i) {
            const float h = g.height[i + static_cast<size_t>(j) * G];
            const auto at = [&](float cells) { return bilinear(g.height, G, i + dir.x * cells, j + dir.y * cells); };
            const float behind = (h - at(1.5f)) / (1.5f * CELL), before = (h - at(-1.5f)) / (1.5f * CELL);
            if (behind <= p.drop.x || before < -0.02f) continue;
            // A long run up brings more sand than a ripple.
            const float run = smooth(0.8f, 5.0f, h - at(-9.0f));
            const float loose = bilinear(g.sand, GS, static_cast<float>(i) / S, static_cast<float>(j) / S);
            crest[i + static_cast<size_t>(j) * G] = smooth(p.drop.x, p.drop.y, behind) * smooth(-0.02f, 0.1f, before) * run * smooth(0.05f, 0.4f, loose);
        }
    // The edge runs between the cells: closed to an even line, or the veil would be combed.
    std::vector<float> even(crest.size(), 0.0f);
    for (int j = 1; j < G - 1; ++j)
        for (int i = 1; i < G - 1; ++i) {
            const float* c = &crest[i + static_cast<size_t>(j) * G];
            even[i + static_cast<size_t>(j) * G] = std::min(1.0f, 1.8f * (0.25f * c[0] + 0.125f * (c[1] + c[-1] + c[G] + c[-G]) + 0.0625f * (c[1 + G] + c[1 - G] + c[-1 + G] + c[-1 - G])));
        }
    crest = std::move(even);
    // Every cell takes the crest upwind whose sand is densest there.
    const int reach = std::min(static_cast<int>(MARGIN), static_cast<int>(std::ceil(3.0f * p.length / CELL)));
    std::vector<u32> lo(static_cast<size_t>(BLOCKS) * BLOCKS, 0xFFFFu), hi(lo.size(), 0u);
    for (int j = 0; j < SIZE; ++j)
        for (int i = 0; i < SIZE; ++i) {
            const float x = static_cast<float>(i + MARGIN), z = static_cast<float>(j + MARGIN);
            const float ground = g.height[(i + MARGIN) + static_cast<size_t>(j + MARGIN) * G];
            float best = 0.0f, height = 0.0f, way = 0.0f;
            for (int k = 0; k <= 2 * reach; ++k) {
                const float s = 0.5f * static_cast<float>(k), qx = x - dir.x * s, qz = z - dir.y * s;
                const float c = bilinear(crest, G, qx, qz) * std::exp(-s * CELL / p.length);
                if (c <= best) continue;
                best = c, way = s * CELL;
                // Up a little behind the edge, then the sand sinks.
                height = bilinear(g.height, G, qx, qz) + 0.4f + 0.2f * way - 0.004f * way * way;
            }
            const u32 a = static_cast<u32>(std::min(best, 1.0f) * 255.0f + 0.5f);
            if (a == 0) continue;
            height = std::max(height, ground + 0.15f);
            const u32 y = static_cast<u32>(std::clamp((height - m->base) * 20.0f, 1.0f, 65000.0f));
            m->words[i + static_cast<size_t>(j) * SIZE] = y | (a << 16) | (static_cast<u32>(std::min(way * 4.0f, 255.0f)) << 24);
            m->strongest = std::max(m->strongest, best);
            // The shader mixes neighbouring cells: a cell counts for the blocks on both sides of a border.
            for (int q = 0; q < 4; ++q) {
                const int bi = std::max(i - (q & 1), 0) / BLOCK, bj = std::max(j - (q >> 1), 0) / BLOCK;
                u32 &l = lo[bi + static_cast<size_t>(bj) * BLOCKS], &t = hi[bi + static_cast<size_t>(bj) * BLOCKS];
                l = std::min(l, y), t = std::max(t, y);
            }
        }
    for (size_t b = 0; b < lo.size(); ++b) m->words[static_cast<size_t>(SIZE) * SIZE + b] = lo[b] | (hi[b] << 16);
    m->lowest = 0.05f * static_cast<float>(*std::min_element(lo.begin(), lo.end())), m->highest = 0.05f * static_cast<float>(*std::max_element(hi.begin(), hi.end()));
    return m->strongest > 0.0f ? m : nullptr;
}

void SandPlumes::update(dvec2 observer, vec2 wind, float shift, const HeightFn& heights, const SandFn& sand, const SubmitFn& submit) {
    const float speed = glm::length(wind);
    amount_ = params.strength * smooth(params.wind.x, params.wind.y, speed);
    if (pending_.valid() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        Result r = pending_.get();
        ground_ = std::move(r.ground), map_ = std::move(r.map);
    }
    if (pending_.valid() || params.strength <= 0.0f) return;
    const dvec2 off = ground_ ? glm::abs(observer - ground_->corner - dvec2(0.5 * G * CELL)) : dvec2(1e9);
    const bool moved = std::max(off.x, off.y) > 0.16 * SIZE * CELL || (ground_->dunes && std::abs(shift - ground_->shift) > 0.9f);
    const vec2 dir = speed > 0.1f ? wind / speed : vec2(1.0f, 0.0f);
    const bool turned = ground_ && ground_->dunes && amount_ > 0.0f && (!map_ || glm::dot(map_->dir, dir) < 0.985f); // 10 degrees
    if (!moved && !turned) return;
    auto task = std::make_shared<std::packaged_task<Result()>>([=, old = moved ? nullptr : ground_, p = params] {
        Result r;
        r.ground = old ? old : read(observer, shift, heights, sand);
        r.map = blow(*r.ground, dir, p);
        return r;
    });
    pending_ = task->get_future();
    submit([task] { (*task)(); });
}

void SandPlumes::reset() {
    if (pending_.valid()) pending_.wait(), pending_ = {};
    ground_ = nullptr, map_ = nullptr;
}

} // namespace vox
