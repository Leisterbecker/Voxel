// Drainage of the whole planet (D-G47): priority-flood from the sea over the 2-km cells, runoff from the climate, and the
// streams that carry at least `rivers.minDischarge` as lists of cells. GreatRivers turns them into ground.
#include "world/Planet.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <queue>

namespace vox {

void PlanetMap::buildRivers(const nlohmann::json& planetDef) {
    rivers_.clear();
    const nlohmann::json def = planetDef.value("rivers", nlohmann::json::object());
    const float least = def.value("minDischarge", 0.0f);
    if (least <= 0.0f) return;
    const size_t N = static_cast<size_t>(w_) * h_;
    static constexpr int D[8][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    const auto next = [&](int k, int d) {
        const int i = (k % w_ + D[d][0] + w_) % w_, j = (k / w_ + D[d][1] + h_) % h_;
        return i + j * w_;
    };
    // Every land cell drains to the neighbour the flood reached it from.
    std::vector<int> recv(N, -1), order;
    order.reserve(N / 2);
    std::vector<u8> done(N, 0);
    using Entry = std::pair<float, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
    for (size_t k = 0; k < N; ++k) {
        if (elev_[k] > 0.0f) continue;
        done[k] = 1;
        for (int d = 0; d < 8; ++d)
            if (elev_[next(static_cast<int>(k), d)] > 0.0f) {
                queue.push({0.0f, static_cast<int>(k)});
                break;
            }
    }
    while (!queue.empty()) {
        const auto [level, k] = queue.top();
        queue.pop();
        if (recv[k] >= 0) order.push_back(k);
        for (int d = 0; d < 8; ++d) {
            const int n = next(k, d);
            if (done[n]) continue;
            done[n] = 1;
            recv[n] = k;
            queue.push({std::max(elev_[n], level + 0.05f), n});
        }
    }
    // Runoff: what the rain leaves after evaporation, which grows with the warmth.
    std::vector<float> flow(N, 0.0f);
    const float cellM2 = static_cast<float>(cell_ * cell_);
    for (const int k : order) {
        const float t = std::max(temp_[k], 0.0f), rain = precip_[k];
        const float evaporation = std::min(0.9f * rain, 300.0f + 25.0f * t + 0.05f * t * t * t);
        flow[k] = std::max(rain - evaporation, 0.0f) * 0.001f * cellM2 / 3.156e7f;
    }
    for (auto it = order.rbegin(); it != order.rend(); ++it) flow[recv[*it]] += flow[*it];
    // The largest inflow continues a river upstream, the others are rivers of their own.
    std::vector<std::pair<int, int>> starts; // last cell of the river, parent
    for (const int k : order)
        if (flow[k] >= least && elev_[recv[k]] <= 0.0f) starts.push_back({k, -1});
    for (size_t s = 0; s < starts.size(); ++s) {
        const auto [last, parent] = std::pair(starts[s]);
        River r;
        std::vector<int> joins; // tributaries
        r.parent = parent;
        r.cells.push_back(recv[last]);
        r.discharge.push_back(flow[last]);
        for (int k = last; k >= 0;) {
            r.cells.push_back(k);
            r.discharge.push_back(flow[k]);
            int up = -1;
            for (int d = 0; d < 8; ++d) {
                const int n = next(k, d);
                if (recv[n] == k && flow[n] >= least && (up < 0 || flow[n] > flow[up])) up = n;
            }
            for (int d = 0; d < 8; ++d) {
                const int n = next(k, d);
                if (recv[n] == k && n != up && flow[n] >= least) joins.push_back(n);
            }
            k = up;
        }
        if (r.cells.size() < 5) continue; // hardly more than a mouth
        for (const int n : joins) starts.push_back({n, static_cast<int>(rivers_.size())});
        std::reverse(r.cells.begin(), r.cells.end());
        std::reverse(r.discharge.begin(), r.discharge.end());
        rivers_.push_back(std::move(r));
    }
}

} // namespace vox
