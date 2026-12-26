#include "world/Tornado.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
float smooth(float a, float b, float x) { // also for a > b
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
constexpr float TWO_PI = 6.2831853f;
} // namespace

void Tornado::Params::load(const nlohmann::json& j) {
    auto pair = [&](const char* key, vec2& v) {
        if (j.contains(key)) v = vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>());
    };
    strength = std::clamp(j.value("strength", strength), 0.0f, 3.0f);
    perStormHour = std::max(j.value("perStormHour", perStormHour), 0.0f);
    spoutsPerHour = std::max(j.value("spoutsPerHour", spoutsPerHour), 0.0f);
    pair("temperature", temperature);
    pair("radius", radius);
    pair("spoutRadius", spoutRadius);
    wind = std::clamp(j.value("wind", wind), 0.0f, 120.0f);
    spoutWind = std::clamp(j.value("spoutWind", spoutWind), 0.0f, 120.0f);
    reach = std::max(j.value("reach", reach), 50.0f);
    pair("distance", distance);
    pair("passing", passing);
    pair("life", life);
    form = std::max(j.value("form", form), 1.0f);
    fade = std::max(j.value("fade", fade), 1.0f);
}

void Tornado::spawn(dvec2 xz, vec2 velocity, bool hold, const Place& place, const GroundFn& ground) {
    const Ground g = ground(xz);
    spout_ = g.water;
    alive_ = true;
    hold_ = hold;
    velocity_ = hold ? vec2(0.0f) : velocity;
    age_ = 0.0f;
    life_ = rng_.range(params.life.x, params.life.y) * (spout_ ? 1.4f : 1.0f);
    sign_ = place.latitude < 0.0f ? -1.0f : 1.0f;
    const vec2 r = spout_ ? params.spoutRadius : params.radius;
    size_ = hold ? 0.5f * (r.x + r.y) : rng_.range(r.x, r.y);
    look_ = {};
    look_.foot = dvec3(xz.x, g.height, xz.y);
    look_.water = g.water ? 1.0f : 0.0f;
    look_.dust = g.dust;
    look_.color = g.color;
    wander_ = rng_.range(0.0f, 100.0f);
    const float a = rng_.range(0.0f, TWO_PI), lean = rng_.range(0.1f, 0.3f);
    look_.lean = vec2(std::cos(a), std::sin(a)) * lean;
    if (glm::length(velocity) > 0.1f) look_.lean = glm::normalize(velocity) * lean; // the cloud runs ahead of the foot
    pause_ = 4.0f;
}

WindField::Vortex Tornado::vortex() const {
    WindField::Vortex v;
    if (!alive_ || strength_ <= 0.0f) return v;
    v.center = dvec2(look_.foot.x, look_.foot.z);
    v.speed = sign_ * (spout_ ? params.spoutWind : params.wind) * strength_ * smooth(0.3f, 1.0f, look_.reach);
    v.radius = 1.3f * look_.radius;
    v.reach = params.reach * (spout_ ? 0.45f : 1.0f);
    return v;
}

void Tornado::update(float dt, float gameHours, const AtmosphereState& s, const Place& p, dvec2 observer, vec2 wind, const GroundFn& ground) {
    pause_ = std::max(pause_ - gameHours, 0.0f);
    if (!alive_) {
        if (!p.simulated || pause_ > 0.0f || params.strength <= 0.0f) return;
        // Where one would come down: upwind, so that it travels past the observer.
        const float warm = smooth(params.temperature.x, params.temperature.y, p.temperature);
        const float severe = smooth(0.35f, 0.75f, s.storm) * smooth(0.3f, 0.7f, s.rain);
        const float showers = smooth(0.05f, 0.35f, s.rain) * std::clamp(s.cloudCumulus, 0.0f, 1.0f) * (1.0f - smooth(12.0f, 18.0f, s.windSpeed));
        const float most = std::max(params.perStormHour * severe, params.spoutsPerHour * std::max(showers, severe)) * warm;
        if (most <= 0.0f || rng_.uniform() >= most * gameHours) return;
        const float speed = glm::length(wind);
        const vec2 dir = speed > 0.5f ? wind / speed : vec2(1.0f, 0.0f), side(-dir.y, dir.x);
        const float along = rng_.range(params.distance.x, params.distance.y);
        const float beside = rng_.range(params.passing.x, params.passing.y) * (rng_.uniform() < 0.5f ? -1.0f : 1.0f);
        const dvec2 at = observer + dvec2(-dir * along * 0.8f + side * beside);
        const Ground g = ground(at);
        // The rate above is the larger one of the two; here the kind that fits the place decides.
        float share = g.water ? params.spoutsPerHour * std::max(showers, severe) : params.perStormHour * severe * (0.25f + 0.75f * g.open);
        if (g.water) // open water all around, no pond
            for (int i = 0; i < 4 && share > 0.0f; ++i)
                if (!ground(at + dvec2(std::cos(i * 1.5708) * 180.0, std::sin(i * 1.5708) * 180.0)).water) share = 0.0f;
        if (p.cloudBase - g.height < 150.0f || rng_.uniform() >= share * warm / most) return;
        spawn(at, dir * std::clamp(speed * 0.7f, 4.0f, 13.0f), false, p, ground);
    }

    age_ += dt;
    look_.spin = std::fmod(look_.spin + sign_ * dt * (spout_ ? 3.2f : 2.2f), TWO_PI * 512.0f);
    if (!hold_) {
        // It wavers on its way.
        const float turn = 0.5f * std::sin(age_ * 0.05f + wander_) + 0.3f * std::sin(age_ * 0.13f + 2.0f * wander_);
        const vec2 v(velocity_.x * std::cos(turn) - velocity_.y * std::sin(turn), velocity_.x * std::sin(turn) + velocity_.y * std::cos(turn));
        look_.foot += dvec3(v.x, 0.0, v.y) * static_cast<double>(dt);
    }
    const dvec2 at(look_.foot.x, look_.foot.z);
    const Ground g = ground(at);
    const float k = hold_ ? 1.0f : 1.0f - std::exp(-dt / 1.5f);
    look_.foot.y += (g.height - look_.foot.y) * k;
    look_.water += ((g.water ? 1.0f : 0.0f) - look_.water) * k;
    look_.dust += (std::max(g.dust, 0.35f) * (0.6f + 0.4f * g.open) - look_.dust) * k;
    look_.color += (g.color - look_.color) * k;
    // A spout dies on the shore, both do when the storm is over or the clouds touch the mountains.
    const bool lost = (spout_ && !g.water) || (s.rain < 0.03f && s.storm < 0.05f && p.simulated) || p.cloudBase - look_.foot.y < 120.0f;
    if (lost && !hold_) life_ = std::min(life_, age_);
    const float grown = hold_ ? 1.0f : smooth(0.0f, params.form, age_), left = hold_ ? 1.0f : 1.0f - smooth(life_, life_ + params.fade, age_);
    look_.reach = grown;
    strength_ = left;
    look_.strength = params.strength * std::min(1.0f, 4.0f * grown) * smooth(0.0f, 0.6f, left);
    look_.radius = size_ * (0.35f + 0.65f * left) * (0.8f + 0.2f * std::sin(age_ * 0.21f + wander_));
    look_.top = look_.radius * (spout_ ? 6.0f : 4.5f);
    look_.rope = size_ * ((spout_ ? 1.2f : 0.5f) + 3.0f * (1.0f - left));
    if (!hold_ && (age_ > life_ + params.fade || glm::length(at - observer) > 9000.0)) end(), look_.strength = 0.0f;
}

} // namespace vox
