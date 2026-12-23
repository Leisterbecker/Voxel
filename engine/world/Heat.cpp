#include "world/Heat.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
float smooth(vec2 e, float x) { // also for e.x > e.y
    const float t = std::clamp((x - e.x) / (e.y - e.x), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

void Heat::Params::load(const nlohmann::json& j) {
    auto pair = [&](const char* key, vec2& v) {
        if (j.contains(key)) v = vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>());
    };
    shimmer = std::clamp(j.value("shimmer", shimmer), 0.0f, 5.0f);
    haze = std::clamp(j.value("haze", haze), 0.0f, 5.0f);
    devils = std::clamp(j.value("devils", devils), 0.0f, 10.0f);
    pair("temperature", temperature);
    pair("wind", wind);
    hazeGain = std::max(j.value("hazeGain", hazeGain), 0.0f);
    devilsPerMinute = std::max(j.value("devilsPerMinute", devilsPerMinute), 0.0f);
    pair("devilRadius", devilRadius);
    pair("devilHeight", devilHeight);
    pair("devilLife", devilLife);
}

void Heat::spawn(dvec2 xz, bool hold, const SoilFn& soil) {
    const Soil g = soil(xz);
    devil_.alive = true;
    devil_.foot = dvec3(xz.x, g.height, xz.y);
    devil_.radius = rng_.range(params.devilRadius.x, params.devilRadius.y);
    devil_.height = rng_.range(params.devilHeight.x, params.devilHeight.y);
    devil_.seed = rng_.range(0.0f, 1000.0f);
    devil_.color = g.color;
    devil_.strength = hold ? 1.0f : 0.0f;
    dust_ = hold ? 1.0f : g.dust;
    age_ = 0.0f;
    life_ = rng_.range(params.devilLife.x, params.devilLife.y);
    drift_ = dvec2(rng_.range(-0.8f, 0.8f), rng_.range(-0.8f, 0.8f));
    hold_ = hold;
}

void Heat::update(float dt, const AtmosphereState& s, const Place& p, dvec2 observer, vec2 wind, const SoilFn& soil) {
    // Sun on the ground: high sun, few clouds, no rain, dry surface.
    const float sun = smooth(vec2(18.0f, 42.0f), p.sunElevation) * (1.0f - 0.9f * smooth(vec2(0.45f, 0.9f), s.cloudCover)) *
                      (1.0f - smooth(vec2(0.0f, 0.1f), s.rain + s.snow)) * (1.0f - smooth(vec2(0.1f, 0.5f), s.wetness)) *
                      (1.0f - smooth(vec2(0.0f, 0.1f), s.snowCover));
    heat_ = smooth(params.temperature, p.temperature) * sun;
    const float calm = smooth(params.wind, glm::length(wind));
    shimmer_ = std::min(params.shimmer * heat_ * calm * (1.0f - 0.85f * p.canopy) * (1.0f - 0.6f * smooth(vec2(0.55f, 0.85f), p.moisture)), 2.0f);

    devil_.spin = std::fmod(devil_.spin + dt * 5.0f / std::max(devil_.radius, 0.3f), 6.2831853f * 64.0f);
    if (devil_.alive) {
        if (hold_) return;
        age_ += dt;
        // It wanders with the wind and fades where the ground gives no dust, or when the heat is over.
        devil_.foot += dvec3(wind.x * 0.6 + drift_.x, 0.0, wind.y * 0.6 + drift_.y) * static_cast<double>(dt);
        const Soil g = soil(dvec2(devil_.foot.x, devil_.foot.z));
        const float k = 1.0f - std::exp(-dt / 0.6f);
        devil_.foot.y += (g.height - devil_.foot.y) * k;
        devil_.color += (g.color - devil_.color) * k;
        dust_ += (std::min(g.dust, 4.0f * heat_) - dust_) * (1.0f - std::exp(-dt / 2.0f));
        devil_.strength = smooth(vec2(0.0f, 4.0f), age_) * (1.0f - smooth(vec2(life_ - 6.0f, life_), age_)) * smooth(vec2(0.02f, 0.35f), dust_);
        const double far = glm::length(dvec2(devil_.foot.x, devil_.foot.z) - observer);
        if (age_ > life_ || far > 250.0 || (age_ > 5.0f && dust_ < 0.02f)) devil_.alive = false;
        return;
    }
    // Light wind sets them off, a strong one tears them apart.
    const float breeze = glm::length(wind);
    const float rate = params.devils * params.devilsPerMinute * heat_ * smooth(vec2(0.45f, 0.8f), heat_) * (1.0f - smooth(vec2(6.0f, 10.0f), breeze));
    if (rate <= 0.0f || rng_.uniform() >= rate * dt / 60.0f) return;
    const float a = rng_.range(0.0f, 6.2831853f), r = rng_.range(18.0f, 90.0f);
    const dvec2 at = observer + dvec2(std::cos(a) * r, std::sin(a) * r);
    if (rng_.uniform() < soil(at).dust) spawn(at, false, soil);
}

} // namespace vox
