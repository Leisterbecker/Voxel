// Which water a place belongs to when it rises (D-W51, WaterStage.hpp): level and share of the stage per cell of a tile.
#include "world/Hydrology.hpp"

#include <algorithm>
#include <cmath>
#include <queue>

namespace vox {

namespace {
constexpr int DX[8] = {1, -1, 0, 0, 1, 1, -1, -1}, DZ[8] = {0, 0, 1, -1, 1, -1, 1, -1};
constexpr float NONE = -1e30f;
float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

void Hydrology::buildStage(Tile& t, const std::vector<float>& h, const std::vector<float>& level, const std::vector<float>& area, const std::vector<int>& recv,
                           const std::vector<u8>& isRiver, const std::vector<float>& outlet, const std::vector<float>& great, std::vector<float>& gain,
                           std::vector<float>& low) const {
    const int n = t.n;
    const size_t N = h.size();
    const float cell = static_cast<float>(cellVox_) * voxelSize_, m = 1.0f / voxelSize_; // m per cell, voxels per m
    std::vector<float> dist(N, 1e9f), reach(N, 0.0f);
    std::vector<int> src(N, -1);
    gain.assign(N, 1.0f), low.assign(N, 1.0f);
    t.stage.assign(N, NONE);
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    bool any = false;
    for (size_t k = 0; k < N; ++k) {
        float own = NONE;
        if (t.lake[k] != NONE) {
            const bool stream = !great.empty() && t.lake[k] == great[k];
            own = t.lake[k], reach[k] = stream ? 260.0f : 60.0f;
            gain[k] = stream ? 0.8f : 0.35f, low[k] = 0.8f;
        } else if (h[k] < outlet[k]) {
            gain[k] = low[k] = 0.0f; // the sea keeps its level
        } else if (isRiver[k]) {
            // Wide rivers rise most; a brook in a steep bed runs faster instead.
            const float u = std::sqrt(std::clamp((area[k] - streamArea_) / std::max(riverArea_ - streamArea_, 1.0f), 0.0f, 1.0f));
            int q = static_cast<int>(k), steps = 0;
            for (; steps < 6 && recv[q] >= 0; ++steps) q = recv[q];
            const float slope = steps > 0 ? (level[k] - level[q]) / (static_cast<float>(steps) * cellVox_) : 0.0f;
            own = level[k], reach[k] = 24.0f + 170.0f * u;
            gain[k] = (0.45f + 0.55f * u) * (1.0f - smooth(0.015f, 0.07f, slope));
        }
        if (own == NONE) continue;
        t.stage[k] = own, dist[k] = 0.0f, src[k] = static_cast<int>(k), any = true;
        open.push({0.0f, static_cast<int>(k)});
    }
    if (!any) {
        t.stage.clear();
        return;
    }
    // Outwards from the water over all ground a flood can reach, and two cells beyond, so that it is known at its edge.
    while (!open.empty()) {
        const auto [d, k] = open.top();
        open.pop();
        if (d > dist[k]) continue;
        const int i = k % n, j = k / n, s = src[k];
        const float far = std::max(d * cell - reach[s], 0.0f) + (h[k] > t.stage[s] + (WaterStage::HIGH + 0.8f) * m ? 9.0f : 0.0f);
        if (far > 0.0f && far > 2.0f * cell) continue;
        const bool edge = far > 0.0f;
        for (int e = 0; e < 8; ++e) {
            const int ni = i + DX[e], nj = j + DZ[e];
            if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
            const int q = ni + nj * n;
            const float nd = d + (e < 4 ? 1.0f : 1.4142f) + (edge ? 0.5f * reach[s] / cell : 0.0f); // past the edge soon at its end
            if (nd >= dist[q] || h[q] < outlet[q]) continue;
            dist[q] = nd, src[q] = s;
            open.push({nd, q});
        }
    }
    for (size_t k = 0; k < N; ++k) {
        if (src[k] < 0) { // no water near: well below the ground around, so that every cell has a level
            const int i = static_cast<int>(k) % n, j = static_cast<int>(k) / n;
            float ground = h[k];
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di)
                    if (i + di >= 0 && j + dj >= 0 && i + di < n && j + dj < n) ground = std::min(ground, h[k + di + dj * n]);
            t.stage[k] = ground - 4.0f * m;
        }
        if (src[k] < 0 || src[k] == static_cast<int>(k)) continue;
        const float far = dist[k] * cell / reach[src[k]];
        t.stage[k] = t.stage[src[k]] - 4.0f * m * smooth(0.7f, 1.0f, far); // dives into the ground where a flood ends
    }
}

// Storm surge (D-W55): from the sea over the lowest ground inland. A cell remembers how high the sea must stand to get there: a
// row of dunes keeps the land behind it dry until it is overrun. On the way the water loses height, so it ends somewhere.
void Hydrology::buildSurge(Tile& t, const std::vector<float>& h, const std::vector<float>& level, const std::vector<u8>& isRiver) const {
    const int n = t.n;
    const size_t N = h.size();
    if (std::none_of(h.begin(), h.end(), [&](float v) { return v < sea_; })) return;
    const float cell = static_cast<float>(cellVox_) * voxelSize_;
    const auto lost = [](float d) { return WaterStage::SURGE * std::pow(d / WaterStage::SURGE_REACH, 1.5f); };
    std::vector<float> sill(N, 1e9f), dist(N, 1e9f);
    using Item = std::pair<float, int>;
    std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
    for (int k = 0; k < static_cast<int>(N); ++k)
        if (h[k] < sea_) {
            sill[k] = dist[k] = 0.0f;
            const int i = k % n, j = k / n;
            bool shore = false;
            for (int e = 0; e < 4; ++e) {
                const int ni = i + DX[e], nj = j + DZ[e];
                shore |= ni >= 0 && nj >= 0 && ni < n && nj < n && h[ni + nj * n] >= sea_;
            }
            if (shore) open.push({0.0f, k});
        }
    while (!open.empty()) {
        const auto [s, k] = open.top();
        open.pop();
        if (s > sill[k]) continue;
        const int i = k % n, j = k / n;
        for (int e = 0; e < 8; ++e) {
            const int ni = i + DX[e], nj = j + DZ[e];
            if (ni < 0 || nj < 0 || ni >= n || nj >= n) continue;
            const int q = ni + nj * n;
            if (h[q] < sea_) continue;
            float ground = h[q];
            if (t.lake[q] != NONE) ground = std::max(ground, t.lake[q]); // up a river on its water
            else if (isRiver[q]) ground = std::max(ground, level[q]);
            const float d = dist[k] + cell * (e < 4 ? 1.0f : 1.4142f), need = std::max(s, (ground - sea_) * voxelSize_ + lost(d));
            if (need >= sill[q] || need > WaterStage::SURGE + 1.2f) continue;
            sill[q] = need, dist[q] = d;
            open.push({need, q});
        }
    }
    // The voxels have dips finer than these cells. Where a cell is held dry by nothing but its own ground, that ground may decide
    // for itself: the way to its neighbour counts. Not on a crest: low land behind it depends on it.
    {
        const std::vector<float> from = sill;
        for (int j = 1; j < n - 1; ++j)
            for (int i = 1; i < n - 1; ++i) {
                const size_t k = static_cast<size_t>(i) + static_cast<size_t>(j) * n;
                if (from[k] <= 0.0f || from[k] > 1e8f) continue;
                float lowest = from[k];
                bool crest = false;
                for (int e = 0; e < 8; ++e) {
                    const size_t q = static_cast<size_t>(i + DX[e]) + static_cast<size_t>(j + DZ[e]) * n;
                    lowest = std::min(lowest, from[q]);
                    crest |= from[q] >= from[k] && h[q] < h[k];
                }
                if (!crest) sill[k] = lowest;
            }
    }
    // Cliffs: the voxels at their foot are finer than these cells and may lie low where the cell lies high. Up to three cells into
    // ground no surge reaches, the sea in front counts, unless low land lies right behind (then it is a dune or a dike).
    const auto high = [&](size_t k) { return sill[k] > WaterStage::SURGE && h[k] - sea_ > WaterStage::SURGE / voxelSize_; };
    for (int pass = 0; pass < 3; ++pass) {
        const std::vector<float> from = sill, way = dist;
        for (int j = 1; j < n - 1; ++j)
            for (int i = 1; i < n - 1; ++i) {
                const size_t k = static_cast<size_t>(i) + static_cast<size_t>(j) * n;
                if (from[k] <= WaterStage::SURGE || !high(k)) continue;
                size_t best = k;
                bool dike = false;
                for (int e = 0; e < 8; ++e) {
                    const size_t q = static_cast<size_t>(i + DX[e]) + static_cast<size_t>(j + DZ[e]) * n;
                    if (from[q] < from[best]) best = q;
                    dike |= from[q] > WaterStage::SURGE && h[q] - sea_ <= WaterStage::SURGE / voxelSize_;
                }
                if (!dike && from[best] <= WaterStage::SURGE) sill[k] = from[best], dist[k] = way[best];
            }
    }
    t.seaSill.resize(N), t.seaLoss.resize(N);
    for (size_t k = 0; k < N; ++k) {
        t.seaSill[k] = static_cast<u8>(std::min(std::ceil(sill[k] / 0.025f), 255.0f));
        t.seaLoss[k] = static_cast<u8>(dist[k] > 1e8f ? 0.0f : std::min(lost(dist[k]) / 0.025f, 255.0f));
    }
}

void Hydrology::finishStage(Tile& t, std::vector<float>& gain, std::vector<float>& low) const {
    if (t.stage.empty()) return;
    const int n = t.n;
    const size_t N = gain.size();
    const float cell = static_cast<float>(cellVox_) * voxelSize_, m = 1.0f / voxelSize_;
    // Where a brook falls or shoots down a step the level stays: water would stand above the lip or beside the pool.
    for (const Segment& s : t.segs) {
        const float len = std::max(glm::length(s.b - s.a), 0.5f * m);
        const float calm = s.step ? 0.0f : 1.0f - smooth(0.05f, 0.16f, (s.wa - s.wb) / len);
        if (calm >= 1.0f) continue;
        for (const vec2 p : {s.a, s.b}) {
            const int i = static_cast<int>(std::lround((p.x - static_cast<float>(t.x0)) / cellVox_)), j = static_cast<int>(std::lround((p.y - static_cast<float>(t.z0)) / cellVox_));
            for (int dj = -1; dj <= 1; ++dj)
                for (int di = -1; di <= 1; ++di)
                    if (i + di >= 0 && j + dj >= 0 && i + di < n && j + dj < n) {
                        const int k = i + di + (j + dj) * n;
                        gain[k] = std::min(gain[k], calm), low[k] = std::min(low[k], calm);
                    }
        }
    }
    // Neighbouring places never differ much: 1 m of rise takes at least 70 m of way to vanish.
    const auto even = [&](std::vector<float>& f) {
        const float c = cell / 70.0f;
        const auto relax = [&](int k, int i, int j, int di, int dj, float w) {
            const int ni = i + di, nj = j + dj;
            if (ni >= 0 && nj >= 0 && ni < n && nj < n) f[k] = std::min(f[k], f[ni + nj * n] + w);
        };
        for (int j = 0; j < n; ++j)
            for (int i = 0; i < n; ++i) {
                const int k = i + j * n;
                relax(k, i, j, -1, 0, c), relax(k, i, j, 0, -1, c), relax(k, i, j, -1, -1, 1.4142f * c), relax(k, i, j, 1, -1, 1.4142f * c);
            }
        for (int j = n - 1; j >= 0; --j)
            for (int i = n - 1; i >= 0; --i) {
                const int k = i + j * n;
                relax(k, i, j, 1, 0, c), relax(k, i, j, 0, 1, c), relax(k, i, j, 1, 1, 1.4142f * c), relax(k, i, j, -1, 1, 1.4142f * c);
            }
    };
    even(gain), even(low);
    t.stageGain.resize(N), t.stageLow.resize(N);
    for (size_t k = 0; k < N; ++k) t.stageGain[k] = static_cast<u8>(gain[k] * 255.0f), t.stageLow[k] = static_cast<u8>(low[k] * 255.0f);
}

} // namespace vox
