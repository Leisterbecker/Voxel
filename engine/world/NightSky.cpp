#include "world/NightSky.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
constexpr float TAU = 6.2831853f;
vec3 turnAbout(vec3 v, vec3 axis, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return v * c + glm::cross(axis, v) * s + axis * glm::dot(axis, v) * (1.0f - c);
}
} // namespace

void NightSkyParams::load(const nlohmann::json& j) {
    moonDays = std::max(j.value("moonDays", moonDays), 0.0f);
    moonStartDay = j.value("moonStartDay", moonStartDay);
    milkyWay = std::clamp(j.value("milkyWay", milkyWay), 0.0f, 5.0f);
    starlight = std::clamp(j.value("starlight", starlight), 0.0f, 1.0f);
    meteors = std::clamp(j.value("meteors", meteors), 0.0f, 20.0f);
    sporadic = std::max(j.value("sporadic", sporadic), 0.0f);
    if (j.contains("eclipses")) {
        const auto& e = j.at("eclipses");
        eclipses.on = e.value("on", eclipses.on);
        for (auto [key, v] : {std::pair{"solar", &eclipses.solar}, std::pair{"lunar", &eclipses.lunar}})
            if (e.contains(key)) *v = vec2(e.at(key).at(0).get<float>(), e.at(key).at(1).get<float>());
        eclipses.shiftHours = e.value("shiftHours", eclipses.shiftHours);
        eclipses.tilt = std::max(e.value("tilt", eclipses.tilt), 7.0f);
    }
    if (j.contains("streams")) {
        streams.clear();
        for (const auto& s : j.at("streams")) {
            Stream m;
            m.name = s.value("name", m.name);
            m.phase = s.value("phase", m.phase);
            m.width = std::max(s.value("width", m.width), 0.001f);
            m.rate = s.value("rate", m.rate);
            m.declination = s.value("declination", m.declination);
            m.ascension = s.value("ascension", m.ascension);
            streams.push_back(std::move(m));
        }
    }
}

int NightSkyParams::halfMoon(float start, double hours) const {
    return moonDays <= 0.0f ? 0 : static_cast<int>(std::floor(2.0 * (start + (hours / 24.0 - moonStartDay) / moonDays) + 0.5));
}

// Every fifth or so, evenly spread: the fractions of multiples of the golden ratio.
NightSkyParams::Eclipse NightSkyParams::eclipseAt(int half) const {
    if (!eclipses.on || moonDays <= 0.0f) return Eclipse::None;
    const bool full = half & 1;
    const double v = std::floor(half * 0.5) * 0.3819660113 + (full ? 0.72 : 0.33);
    const float f = static_cast<float>(v - std::floor(v));
    const vec2 share = full ? eclipses.lunar : eclipses.solar;
    return f < share.x ? Eclipse::Total : f < share.x + share.y ? Eclipse::Partial : Eclipse::None;
}

double NightSkyParams::eclipseTime(float start, int half) const {
    return ((0.5 * half - start) * moonDays + moonStartDay) * 24.0 + eclipses.shiftHours * std::sin(2.4 * half);
}

NightSkyParams::Moon NightSkyParams::moon(float start, double hours) const {
    if (moonDays <= 0.0f) return aside(start);
    double p = start + (hours / 24.0 - moonStartDay) / moonDays;
    const int near = halfMoon(start, hours);
    if (eclipseAt(near) != Eclipse::None) {
        const float x = static_cast<float>(hours - eclipseTime(start, near)), t = std::clamp((std::abs(x) - 3.5f) / 5.5f, 0.0f, 1.0f);
        const double own = 0.5 * near + eclipseWay(std::clamp(x, -9.0f, 9.0f)) / 360.0;
        p = own + (p - own) * (t * t * (3.0f - 2.0f * t));
    }
    const auto away = [&](int half) {
        const Eclipse e = eclipseAt(half);
        const float side = (half * 7) % 3 ? 1.0f : -1.0f;
        return e == Eclipse::Total ? 0.0f : side * (e == Eclipse::Partial ? (half & 1 ? 4.0f : 1.3f) : eclipses.tilt);
    };
    const int below = static_cast<int>(std::floor(2.0 * p));
    const float t = std::clamp((static_cast<float>(2.0 * p - below) - 0.25f) * 2.0f, 0.0f, 1.0f), a = away(below), b = away(below + 1);
    return {static_cast<float>(p - std::floor(p)), a + (b - a) * t * t * (3.0f - 2.0f * t)};
}

NightSkyParams::Moon NightSkyParams::aside(float phase) const {
    const float d = std::abs(2.0f * phase - std::round(2.0f * phase)) * 0.5f, t = std::clamp((0.07f - d) / 0.05f, 0.0f, 1.0f);
    return {phase, eclipses.tilt * t * t * (3.0f - 2.0f * t)};
}

const char* NightSkyParams::moonName(float p) {
    static const char* names[8] = {"Neumond", "zunehmende Sichel", "zunehmender Halbmond", "zunehmender Mond",
                                   "Vollmond", "abnehmender Mond", "abnehmender Halbmond", "abnehmende Sichel"};
    return names[static_cast<int>(std::floor(p * 8.0f + 0.5f)) & 7];
}

const NightSkyParams::Stream* NightSkyParams::stream(float yearPhase, float* rate) const {
    const Stream* best = nullptr;
    float most = 0.0f;
    for (const Stream& s : streams) {
        float d = std::abs(yearPhase - s.phase);
        d = std::min(d, 1.0f - d) / s.width;
        const float r = s.rate * std::exp2(-d * d);
        if (r > most && d < 2.5f) most = r, best = &s;
    }
    if (rate) *rate = most;
    return best;
}

void Meteors::start(vec3 from, vec3 to, float brightness) {
    trail_.from = glm::normalize(from);
    trail_.to = glm::normalize(to);
    trail_.progress = 0.0f;
    trail_.brightness = brightness;
    // 12 to 60 degrees in 0.4 to 1.2 s.
    life_ = std::clamp(std::acos(std::clamp(glm::dot(trail_.from, trail_.to), -1.0f, 1.0f)) * rng_.range(1.0f, 1.8f), 0.35f, 1.3f);
    hold_ = false;
}

void Meteors::spawn(vec3 around, bool hold) {
    const vec3 side = glm::normalize(glm::cross(around, vec3(0.0f, 1.0f, 0.01f)));
    start(around - side * 0.16f + vec3(0.0f, 0.10f, 0.0f), around + side * 0.16f - vec3(0.0f, 0.06f, 0.0f), 1.6f);
    hold_ = hold;
    if (hold) trail_.progress = 0.75f;
}

void Meteors::update(float dt, const NightSkyParams& p, float night, float yearPhase, vec3 axis, float turn) {
    if (trail_.brightness > 0.0f) {
        if (hold_) return;
        trail_.progress += dt / (trail_.progress < 1.0f ? life_ : 0.9f); // then the train glows for a moment
        if (trail_.progress >= 2.0f) trail_.brightness = 0.0f;
        return;
    }
    if (night <= 0.3f || p.meteors <= 0.0f) return;
    float shower = 0.0f;
    const NightSkyParams::Stream* s = p.stream(yearPhase, &shower);
    // The place in the star sky a stream comes from, turned into the sky of this hour. Below the horizon it sends none.
    vec3 radiant(0.0f, -1.0f, 0.0f);
    if (s) {
        const float dec = glm::radians(s->declination), ra = glm::radians(s->ascension);
        const vec3 u = glm::normalize(glm::cross(axis, vec3(1.0f, 0.0f, 0.0f))), v = glm::cross(axis, u);
        radiant = turnAbout(axis * std::sin(dec) + (u * std::cos(ra) + v * std::sin(ra)) * std::cos(dec), axis, -turn);
        shower *= std::max(radiant.y, 0.0f);
    }
    const float rate = p.meteors * night * (p.sporadic + shower);
    if (rng_.uniform() >= rate * dt / 60.0f) return;
    const bool ofStream = rng_.uniform() * (p.sporadic + shower) < shower;
    // Where it lights up: anywhere above the haze, mostly at medium height.
    const float az = rng_.range(0.0f, TAU), el = glm::radians(rng_.range(18.0f, 75.0f));
    const vec3 from(std::cos(el) * std::cos(az), std::sin(el), std::cos(el) * std::sin(az));
    vec3 away = ofStream ? from - radiant * glm::dot(from, radiant) - (radiant - from * glm::dot(from, radiant))
                         : vec3(rng_.range(-1.0f, 1.0f), rng_.range(-1.0f, 0.2f), rng_.range(-1.0f, 1.0f));
    away -= from * glm::dot(from, away);
    if (glm::dot(away, away) < 1e-4f) return;
    const float len = rng_.range(0.12f, 0.45f);
    const float rare = rng_.uniform();
    start(from, from * std::cos(len) + glm::normalize(away) * std::sin(len), 0.35f + 0.9f * rare * rare + (rare > 0.96f ? 3.0f : 0.0f));
}

} // namespace vox
