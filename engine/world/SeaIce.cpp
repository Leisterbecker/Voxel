#include "world/SeaIce.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {

// Bit-exact copies of hash32 / hash3i / hashF / valueNoise2 in shaders/common.glsl.
u32 hash32(u32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
u32 hash3i(ivec3 p) {
    return hash32(static_cast<u32>(p.x) * 73856093u ^ hash32(static_cast<u32>(p.y) * 19349663u ^ hash32(static_cast<u32>(p.z) * 83492791u)));
}
float hashF(ivec3 p) { return static_cast<float>(hash3i(p) & 0xFFFFFFu) / 16777216.0f; }

float valueNoise2(dvec2 p) {
    const dvec2 fl = glm::floor(p);
    const ivec2 i(fl);
    vec2 f(p - fl);
    f = f * f * (3.0f - 2.0f * f);
    const float a = hashF(ivec3(i, 0)), b = hashF(ivec3(i + ivec2(1, 0), 0));
    const float c = hashF(ivec3(i + ivec2(0, 1), 0)), d = hashF(ivec3(i + ivec2(1, 1), 0));
    return glm::mix(glm::mix(a, b, f.x), glm::mix(c, d, f.x), f.y);
}

} // namespace

void SeaIceParams::load(const nlohmann::json& j) {
    freezeAt = j.value("freezeAt", freezeAt);
    waterLagDays = std::max(j.value("waterLagDays", waterLagDays), 1.0f);
    growth = j.value("growth", growth);
    melt = j.value("melt", melt);
    maxIce = j.value("maxIce", maxIce);
    breakUp = j.value("breakUp", breakUp);
    closing = std::max(j.value("closing", closing), 1.0f);
    stormWind = std::max(j.value("stormWind", stormWind), 1.0f);
    stormOpening = j.value("stormOpening", stormOpening);
    carry = std::max(j.value("carry", carry), 0.01f);
    floeSize = std::max(j.value("floeSize", floeSize), 1.0f);
}

void SeaIceState::step(const SeaIceParams& p, float air, float wind, float days) {
    const float frost = p.freezeAt - air; // > 0: it freezes
    if (ice <= 0.0f) {
        open = frost > 0.0f || air < water ? open * std::exp(-0.15f * days) : 1.0f; // no floes left; what forms next is a closed skin
        water += (air - water) * (1.0f - std::exp(-days / p.waterLagDays));
        if (water > p.freezeAt) return;
        water = p.freezeAt;
        ice = 0.004f;
    }
    if (frost > 0.0f) {
        ice = std::min(std::sqrt(ice * ice + p.growth * p.growth * frost * days), std::max(p.maxIce, ice));
        open *= std::exp(-frost * days / p.closing);
    } else {
        const float loss = -p.melt * frost * days;
        const float left = std::max(1.0f - loss / ice, 0.0f);
        open = 1.0f - (1.0f - open) * std::pow(left, p.breakUp);
        ice = ice > loss ? ice - loss : 0.0f;
    }
    // Storms tear the sheet open; the leads freeze over again.
    const float storm = std::max(wind / p.stormWind - 1.0f, 0.0f);
    open = std::max(open, std::min(open + p.stormOpening * storm * days, 0.25f));
}

SeaIceState SeaIceState::season(const SeaIceParams& p, float mean, float amplitude, float phase) {
    constexpr int YEARS = 3, STEPS = 73;
    SeaIceState s;
    s.water = std::max(mean, p.freezeAt);
    s.ice = mean < p.freezeAt - 6.0f ? 0.5f * p.maxIce : 0.0f; // where it never melts it is old
    for (int i = -YEARS * STEPS + 1; i <= 0; ++i) {
        const float t = phase + static_cast<float>(i) / STEPS;
        s.step(p, mean - amplitude * std::cos(6.2831853f * t), 6.0f, 365.0f / STEPS);
    }
    return s;
}

float SeaIceField::thickness(dvec2 xz) const {
    const vec2 d(xz - ref);
    const float h = level + glm::dot(levelAcross, d);
    if (h < -0.06f) return 0.0f;
    const float n = valueNoise2(xz / 1700.0) * 0.6f + valueNoise2(xz / 430.0) * 0.4f - 0.5f;
    return std::max(h + n * (0.05f + 0.3f * std::clamp(h, 0.0f, 1.0f)), 0.0f);
}

float SeaIceField::openAt(dvec2 xz) const {
    const float o = std::clamp(open + glm::dot(openAcross, vec2(xz - ref)), 0.0f, 1.0f);
    return std::clamp(o + 1.8f * std::min(o, 1.0f - o) * (valueNoise2(xz / 140.0) - 0.5f), 0.0f, 1.0f);
}

float SeaIceField::floeEdge(i64vec2 column, double voxelSize) const {
    const float o = openAt((dvec2(column) + 0.5) * voxelSize);
    const int size = std::max(static_cast<int>(std::lround(floeSize / voxelSize)), 1);
    const i64vec2 cell = i64vec2(glm::floor(dvec2(column) / static_cast<double>(size)));
    const ivec2 c(cell);
    const vec2 f = (vec2(ivec2(column - cell * static_cast<i64>(size))) + 0.5f) / static_cast<float>(size);
    const auto seed = [&](ivec2 at, u32& h) {
        h = hash3i(ivec3(c + at, 6011));
        return vec2(at) + 0.15f + 0.7f * vec2(static_cast<float>(h & 1023u), static_cast<float>((h >> 10) & 1023u)) / 1023.0f;
    };
    ivec2 best(0);
    vec2 a(0.0f);
    u32 ha = 0;
    float da = 1e9f;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            u32 h;
            const vec2 s = seed(ivec2(x, y), h);
            if (const float d = glm::dot(f - s, f - s); d < da) da = d, a = s, ha = h, best = ivec2(x, y);
        }
    float edge = 1e9f;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            if (x == 0 && y == 0) continue;
            u32 h;
            const vec2 s = seed(best + ivec2(x, y), h);
            const float hold = 0.6f * static_cast<float>(hash32(ha ^ h) & 1023u) / 1023.0f; // this seam breaks at that openness
            const float gap = 0.75f * std::max(o - hold, 0.0f) / (1.0f - hold);
            edge = std::min(edge, glm::dot(0.5f * (a + s) - f, glm::normalize(s - a)) - gap);
        }
    return edge * floeSize;
}

bool SeaIceField::carries(i64vec2 column, double voxelSize) const {
    return thickness((dvec2(column) + 0.5) * voxelSize) >= carry && floeEdge(column, voxelSize) > 0.0f;
}

} // namespace vox
