#include "world/SandStorm.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
float smooth(float a, float b, float x) { // also for a > b
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

void SandStorm::Params::load(const nlohmann::json& j) {
    auto pair = [&](const char* key, vec2& v) {
        if (j.contains(key)) v = vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>());
    };
    strength = std::clamp(j.value("strength", strength), 0.0f, 5.0f);
    drift = std::clamp(j.value("drift", drift), 0.0f, 5.0f);
    perDay = std::max(j.value("perDay", perDay), 0.0f);
    pair("aridity", aridity);
    pair("temperature", temperature);
    speed = std::max(j.value("speed", speed), 1.0f);
    distance = std::max(j.value("distance", distance), 100.0f);
    length = std::max(j.value("length", length), 200.0f);
    width = std::max(j.value("width", width), 1000.0f);
    height = std::max(j.value("height", height), 20.0f);
    ground = std::max(j.value("ground", ground), 0.0f);
    groundHeight = std::max(j.value("groundHeight", groundHeight), 0.5f);
    body = std::max(j.value("body", body), 0.0f);
    wind = std::max(j.value("wind", wind), 0.0f);
    rest = std::clamp(j.value("rest", rest), 0.0f, 1.0f);
    settle = std::max(j.value("settle", settle), 1.0f);
}

void SandStorm::spawn(dvec2 observer, float windDir, float distance, bool hold) {
    windDir_ = windDir;
    const float d = glm::radians(windDir);
    axis_ = vec2(std::sin(d), -std::cos(d)); // as windDir: 0 = towards north (-z), 90 = towards east (+x)
    // It passes a little to the left or right of the observer, in tests with its middle.
    const float side = hold ? 0.0f : rng_.range(-0.2f, 0.2f) * params.width;
    front_ = observer - dvec2(axis_) * static_cast<double>(distance) + dvec2(-axis_.y, axis_.x) * static_cast<double>(side);
    alive_ = true;
    hold_ = hold;
    past_ = -distance;
    rest_ = 1.0f;
    pause_ = 12.0f;
}

void SandStorm::reset() {
    end();
    look_ = {};
    sampled_ = false;
    loose_ = rate_ = inside_ = gale_ = 0.0f;
}

void SandStorm::apply(AtmosphereState& s) const {
    if (gale_ <= 0.0f) return;
    // The outflow bends the wind into its own direction.
    const float turn = std::remainder(windDir_ - s.windDir, 360.0f);
    s.windDir = std::fmod(s.windDir + turn * std::min(1.5f * gale_, 1.0f) + 360.0f, 360.0f);
    s.windSpeed = std::max(s.windSpeed, s.windSpeed + (params.wind - s.windSpeed) * gale_);
    s.windGust = std::max(s.windGust, 0.75f * gale_);
    s.fogDensity *= 1.0f - gale_;
}

void SandStorm::update(float dt, float gameHours, const AtmosphereState& s, const Place& p, dvec2 observer, const SoilFn& soil) {
    // The ground around: one place now and then, in rings up to 1.5 km away.
    sampleClock_ -= dt;
    if (!sampled_ || sampleClock_ <= 0.0f) {
        const int n = sampled_ ? 1 : 12;
        for (int i = 0; i < n; ++i, ++sample_) {
            const float a = static_cast<float>(sample_) * 2.399963f, r = 1500.0f * std::sqrt((static_cast<float>(sample_ % 12u) + 0.3f) / 12.0f);
            const Heat::Soil g = soil(observer + dvec2(std::cos(a) * r, std::sin(a) * r));
            const float k = sampled_ ? 0.12f : 1.0f / static_cast<float>(i + 1);
            loose_ += (g.dust - loose_) * k;
            if (g.dust > 0.1f) color_ += (g.color - color_) * k;
        }
        sampled_ = true;
        sampleClock_ = 1.0f;
    }
    // Dry climate, warm air, nothing wet: only there sand can fly.
    const float limit = 20.0f * std::max(p.meanTemperature, 0.0f) + 200.0f;
    const float dryGround = (1.0f - smooth(0.05f, 0.3f, s.wetness)) * (1.0f - smooth(0.0f, 0.05f, s.rain + s.snow + s.snowCover));
    dry_ = smooth(params.aridity.x, params.aridity.y, p.precipitation / limit) * dryGround;
    // A windy day raises one more often; mostly in the afternoon, when the ground is hottest.
    rate_ = params.strength > 0.0f ? params.perDay * dry_ * smooth(0.15f, 0.6f, loose_) * smooth(params.temperature.x, params.temperature.y, p.temperature) *
                                         (0.6f + 0.8f * smooth(4.0f, 11.0f, s.windSpeed))
                                   : 0.0f;
    const float day = 24.0f / 7.0f * smooth(10.0f, 13.0f, p.hour) * (1.0f - smooth(17.0f, 20.0f, p.hour)); // its mean over the day is 1
    pause_ = std::max(pause_ - gameHours, 0.0f);
    if (!alive_ && p.simulated && pause_ <= 0.0f && rng_.uniform() < rate_ * day * gameHours / 24.0f)
        spawn(observer, s.windDir + rng_.range(-20.0f, 20.0f), params.distance, false);

    look_.drift = params.drift * dry_ * smooth(0.1f, 0.5f, loose_);
    look_.color = color_;
    look_.time = std::fmod(look_.time + dt, 3600.0f);
    inside_ = gale_ = 0.0f;
    look_.strength = 0.0f;
    look_.above = 0.0f;
    if (!alive_) return;

    if (!hold_) front_ += dvec2(axis_) * static_cast<double>(params.speed * dt);
    const dvec2 rel = observer - front_;
    const float along = static_cast<float>(rel.x * axis_.x + rel.y * axis_.y);
    look_.side = static_cast<float>(rel.x * -axis_.y + rel.y * axis_.x);
    past_ = -along;
    const float beside = 1.0f - smooth(0.4f * params.width, 0.55f * params.width, std::abs(look_.side));
    const float bow = look_.side * look_.side / (1.7f * params.width); // the front is bent back at the sides
    const float s0 = past_ - bow;
    const float back = 1.0f - smooth(0.6f * params.length, params.length, s0);
    inside_ = smooth(-20.0f, 60.0f, s0) * back * beside;
    // The wind freshens some hundred meters ahead of the wall and is strongest behind it.
    gale_ = std::max(inside_, 0.35f * smooth(-700.0f, -50.0f, s0) * back * beside);
    if (s0 > params.length) rest_ *= hold_ ? 1.0f : std::exp(-dt / params.settle); // what is left falls down
    const float restHere = params.rest * rest_ * smooth(0.0f, 60.0f, s0) * beside;

    look_.strength = params.strength;
    look_.past = past_;
    look_.axis = axis_;
    const float ground = soil(observer).height;
    look_.ground = look_.ground == 0.0f || hold_ ? ground : look_.ground + (ground - look_.ground) * (1.0f - std::exp(-dt / 3.0f));
    look_.rest = params.rest * rest_;
    look_.above = params.strength * (params.body * params.height * 0.85f * std::max(inside_, restHere) + params.ground * params.groundHeight * inside_);
    if ((s0 > params.length && rest_ < 0.02f) || std::abs(past_) > params.length + params.distance * 3.0f + 5000.0f || beside <= 0.0f) alive_ = false;
}

} // namespace vox
