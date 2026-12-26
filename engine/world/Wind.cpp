#include "world/Wind.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {

// Bit-exact copies of hash32 / hash3i / hashF in shaders/common.glsl.
u32 hash32(u32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
u32 hash3i(ivec3 p) {
    return hash32(static_cast<u32>(p.x) * 73856093u ^
                  hash32(static_cast<u32>(p.y) * 19349663u ^ hash32(static_cast<u32>(p.z) * 83492791u)));
}
float hashF(ivec3 p) { return static_cast<float>(hash3i(p) & 0xFFFFFFu) / 16777216.0f; }

constexpr double GUST_PERIOD = 4096.0; // gust cells; the drift offset wraps at a multiple of it

} // namespace

float gpuValueNoise3(vec3 p) {
    const vec3 fl = glm::floor(p);
    const ivec3 i(fl);
    vec3 f = p - fl;
    f = f * f * (3.0f - 2.0f * f);
    const float a = glm::mix(hashF(i), hashF(i + ivec3(1, 0, 0)), f.x);
    const float b = glm::mix(hashF(i + ivec3(0, 1, 0)), hashF(i + ivec3(1, 1, 0)), f.x);
    const float c = glm::mix(hashF(i + ivec3(0, 0, 1)), hashF(i + ivec3(1, 0, 1)), f.x);
    const float d = glm::mix(hashF(i + ivec3(0, 1, 1)), hashF(i + ivec3(1, 1, 1)), f.x);
    return glm::mix(glm::mix(a, b, f.y), glm::mix(c, d, f.y), f.z) * 2.0f - 1.0f;
}

void WindField::load(const nlohmann::json& j) {
    settings_.gustScale = std::max(j.value("gustScale", settings_.gustScale), 1.0f);
    settings_.gustEvolve = j.value("gustEvolve", settings_.gustEvolve);
    settings_.gustAdvect = j.value("gustAdvect", settings_.gustAdvect);
    settings_.veer = j.value("veer", settings_.veer);
    if (j.contains("terrain")) terrain.params.load(j.at("terrain"));
}

void WindField::update(float dt, const AtmosphereState& w) {
    const float d = glm::radians(w.windDir); // 0 = north (-z), 90 = east (+x), direction the wind blows to
    mean_ = vec2(std::sin(d), -std::cos(d)) * std::max(w.windSpeed, 0.0f);
    gustiness_ = std::clamp(w.windGust, 0.0f, 1.0f);
    offset_ += dvec2(mean_) * static_cast<double>(settings_.gustAdvect * dt);
    const double wrap = GUST_PERIOD * settings_.gustScale;
    offset_ = glm::mod(offset_, dvec2(wrap));
    phase_ = std::fmod(phase_ + settings_.gustEvolve * dt, 1000.0f);
    terrain.respond(mean_);
}

vec4 WindField::uniformGusts() const { return vec4(vec2(offset_), phase_, settings_.veer); }

vec2 WindField::Vortex::at(dvec2 xz) const {
    if (speed == 0.0f) return vec2(0.0f);
    const vec2 d(xz - center);
    const float r = std::max(glm::length(d), 1e-3f);
    if (r >= reach) return vec2(0.0f);
    // Still in the middle, fastest at the edge, then falling off; the air also flows inwards.
    const float x = r / radius, v = (x < 1.0f ? x : std::pow(x, -0.6f)) * (1.0f - glm::smoothstep(0.4f * reach, reach, r));
    return (vec2(d.y, -d.x) * speed - d * (0.35f * std::abs(speed))) * (v / r);
}

vec3 WindField::at(dvec3 p, dvec3 gustShift) const {
    // Gust pattern coordinates: world position minus the drift, in gust cells, wrapped like the offset (the shader
    // does the same with floats relative to the same wrap).
    const dvec2 q2 = glm::mod(dvec2(p.x + gustShift.x, p.z + gustShift.z) - offset_, dvec2(GUST_PERIOD * settings_.gustScale)) /
                     static_cast<double>(settings_.gustScale);
    const vec3 q(static_cast<float>(q2.x), static_cast<float>(q2.y), phase_);
    const float n1 = gpuValueNoise3(q);
    const float n2 = gpuValueNoise3(vec3(q.x * 2.7f + 13.1f, q.y * 2.7f + 5.3f, q.z * 1.7f));
    // Gusts are skewed: short strong bursts, longer lulls.
    const float g = std::max(1.0f + gustiness_ * (0.8f * n1 + 0.4f * n2) * (n1 > 0.0f ? 1.3f : 0.8f), 0.1f);
    const float veer = settings_.veer * gustiness_ * gpuValueNoise3(vec3(q.x * 0.6f + 7.7f, q.y * 0.6f + 2.1f, q.z * 0.8f));
    const float c = std::cos(veer), s = std::sin(veer);
    const vec2 mean = localMean(p);
    const vec2 v = vec2(mean.x * c - mean.y * s, mean.x * s + mean.y * c) * g;
    return vec3(v.x, 0.0f, v.y);
}

} // namespace vox
