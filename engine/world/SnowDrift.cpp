#include "world/SnowDrift.hpp"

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
float hashF(ivec3 p) {
    const u32 h = hash32(static_cast<u32>(p.x) * 73856093u ^ hash32(static_cast<u32>(p.y) * 19349663u ^ hash32(static_cast<u32>(p.z) * 83492791u)));
    return static_cast<float>(h & 0xFFFFFFu) / 16777216.0f;
}
float valueNoise2(dvec2 p) {
    const dvec2 fl = glm::floor(p);
    const ivec2 i(fl);
    vec2 f(p - fl);
    f = f * f * (3.0f - 2.0f * f);
    return glm::mix(glm::mix(hashF(ivec3(i, 0)), hashF(ivec3(i + ivec2(1, 0), 0)), f.x),
                    glm::mix(hashF(ivec3(i + ivec2(0, 1), 0)), hashF(ivec3(i + ivec2(1, 1), 0)), f.x), f.y);
}
float smooth(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

} // namespace

SnowDrift snowDriftAt(const std::function<float(dvec2)>& top, dvec2 xz, vec2 drift, float base, float step) {
    SnowDrift r;
    const float s = std::min(glm::length(drift), 1.0f);
    if (s < 0.02f || base <= 0.0f) return r;
    const vec2 w = glm::normalize(drift), side(-w.y, w.x);
    const float here = top(xz);
    if (here < -1e6f) return r;
    const auto above = [&](vec2 off) {
        const float h = top(xz + dvec2(off));
        return h < -1e6f ? 0.0f : h - here;
    };
    float lee[3] = {}, ahead = 0.0f, share = 1.0f;
    for (float d = step; d < 9.1f; d += step) { // close enough together to meet a thin wall
        const float down = above(w * d), up = above(-w * d);
        // Behind an obstacle: a gap at its foot, the drift, then a long tail. A slope as a whole is none.
        const float slope = std::max(-down, 0.0f);
        for (int j = -1; j <= 1; ++j) {
            const float H = std::min((j == 0 ? up : above(-(w + side * (0.3f * static_cast<float>(j))) * d)) - slope, 6.0f);
            if (H < 0.12f) continue;
            const float x = d / H;
            lee[j + 1] = std::max(lee[j + 1], 0.5f * H * smooth(0.1f, 0.9f, x) * (1.0f - smooth(1.5f, 6.0f, x)));
        }
        // In front of one: the wind digs a moat along its foot and leaves a low bank further out.
        if (const float H = std::min(down - std::max(-up, 0.0f), 6.0f); H >= 0.12f) {
            const float x = d / H;
            share = std::min(share, 1.0f - 0.8f * (1.0f - smooth(0.15f, 0.5f, x)));
            ahead = std::max(ahead, 0.2f * H * smooth(0.4f, 0.9f, x) * (1.0f - smooth(1.2f, 2.6f, x)));
        }
    }
    for (const float edge : {1.2f, 4.5f}) // edges and crests are swept
        share *= 1.0f - 0.7f * smooth(0.15f, 0.9f, -0.5f * (above(w * edge) + above(-w * edge)));
    for (const float far : {14.0f, 30.0f}) { // the lie of the land: knolls bare, hollows filled
        const float bulge = -0.5f * (above(w * far) + above(-w * far)) / far;
        share *= bulge > 0.0f ? 1.0f - 0.55f * smooth(0.03f, 0.18f, bulge) : 1.0f + 0.5f * smooth(0.03f, 0.18f, -bulge);
    }
    // Open snow: ribs along the wind, long low waves across it.
    float ribs = 0.0f, waves = 0.0f;
    for (int k = -2; k <= 2; ++k) {
        ribs += 0.2f * valueNoise2((xz + dvec2(w * (0.7f * static_cast<float>(k)))) / 0.55);
        waves += 0.2f * valueNoise2((xz + dvec2(side * (1.7f * static_cast<float>(k)))) / 3.4);
    }
    share *= std::clamp(1.0f + 1.5f * (ribs - 0.5f) + 2.6f * (waves - 0.5f), 0.25f, 2.0f);
    const float extra = std::min(std::max(0.25f * lee[0] + 0.5f * lee[1] + 0.25f * lee[2], ahead), std::min(6.0f * base, 1.2f));
    r.share = glm::mix(1.0f, share, s);
    r.extra = extra * s;
    return r;
}

} // namespace vox
