#include "world/Waves.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

void Waves::Params::load(const nlohmann::json& j) {
    strength = std::clamp(j.value("strength", strength), 0.0f, 2.0f);
    foam = std::clamp(j.value("foam", foam), 0.0f, 3.0f);
    if (j.contains("whitecaps")) whitecaps = vec2(j.at("whitecaps").at(0).get<float>(), j.at("whitecaps").at(1).get<float>());
}

void Waves::setWater(dvec2 corner, float cell, const std::vector<u8>& water) {
    if (water.size() != static_cast<size_t>(SIZE) * SIZE) return;
    corner_ = corner;
    cell_ = cell;
    water_ = water;
    valid_ = dirty_ = true;
}

u32 Waves::encode(float fetch) {
    return static_cast<u32>(std::clamp(std::log2(1.0f + fetch / 8.0f) / 12.3f, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// Open water from a point against the wind until land. The point itself counts as water, so the shore the waves run
// up to keeps their fetch and only the shore in the lee has none.
float Waves::march(int i, int j, vec2 upwind) const {
    u8 last = water_[i + j * SIZE];
    for (int k = 1;; ++k) {
        const int x = static_cast<int>(std::lround(static_cast<float>(i) + upwind.x * static_cast<float>(k)));
        const int z = static_cast<int>(std::lround(static_cast<float>(j) + upwind.y * static_cast<float>(k)));
        const float run = static_cast<float>(k - 1) * cell_;
        if (x < 0 || z < 0 || x >= SIZE || z >= SIZE) return run + (last == OCEAN ? SEA : last == INLAND ? LAKE : 0.0f);
        const u8 w = water_[x + z * SIZE];
        if (w == NONE) return run;
        last = w;
    }
}

void Waves::update(vec2 wind) {
    const float speed = glm::length(wind);
    if (!valid_ || speed < 0.05f) return;
    const vec2 dir = wind / speed;
    if (!dirty_ && glm::dot(dir, dir_) > 0.9986f) return; // 3 degrees
    dir_ = dir;
    dirty_ = false;
    fetch_.assign(water_.size(), 0.0f);
    packed_.fill(0);
    // Waves come from a sector, not from a line.
    constexpr float ANGLE[3] = {-0.45f, 0.0f, 0.45f}, WEIGHT[3] = {0.25f, 0.5f, 0.25f};
    vec2 up[3];
    for (int a = 0; a < 3; ++a) {
        const float c = std::cos(ANGLE[a]), s = std::sin(ANGLE[a]);
        up[a] = -vec2(dir.x * c - dir.y * s, dir.x * s + dir.y * c);
    }
    for (int j = 0; j < SIZE; ++j)
        for (int i = 0; i < SIZE; ++i) {
            float f = 0.0f;
            for (int a = 0; a < 3; ++a) f += WEIGHT[a] * march(i, j, up[a]);
            const int c = i + j * SIZE;
            fetch_[c] = f;
            packed_[c / 4] |= encode(f) << (8 * (c % 4));
        }
}

float Waves::fetchAt(dvec2 xz) const {
    const dvec2 p = (xz - corner_) / static_cast<double>(cell_) + 0.5;
    if (!valid_ || fetch_.empty() || p.x < 0.0 || p.y < 0.0 || p.x >= SIZE || p.y >= SIZE) return 0.0f;
    return fetch_[static_cast<int>(p.x) + static_cast<int>(p.y) * SIZE];
}

float Waves::height(float wind, float fetch) {
    return std::min(0.0016f * wind * std::sqrt(fetch / 9.81f), 0.0214f * wind * wind); // JONSWAP, fully grown
}

float Waves::length(float wind, float fetch) {
    if (wind < 0.1f) return 0.0f;
    const float f = 3.5f * 9.81f / wind * std::pow(std::max(9.81f * fetch / (wind * wind), 1.0f), -0.33f);
    return 1.56f / (std::max(f, 0.13f * 9.81f / wind) * std::max(f, 0.13f * 9.81f / wind));
}

} // namespace vox
