#include "world/BodyClimate.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace vox {

namespace {
constexpr float AREA_PER_HEAT = 1.8f / (70.0f * 3490.0f); // m² of skin per J/°C of a grown body
float share(float a, float b, float x) { return std::clamp((x - a) / (b - a), 0.0f, 1.0f); } // also for a > b
// Heat carried off by moving air (W/m²/°C) including radiation.
float airFilm(float wind) { return 4.5f + 8.3f * std::pow(std::max(wind, 0.1f), 0.6f); }
} // namespace

void BodyClimate::Params::load(const nlohmann::json& j) {
    auto pair = [&](const char* key, vec2& v) {
        if (j.contains(key)) v = vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>());
    };
    speed = std::clamp(j.value("speed", speed), 0.0f, 200.0f);
    clothing = std::clamp(j.value("clothing", clothing), 0.0f, 8.0f);
    sunHeat = std::max(j.value("sunHeat", sunHeat), 0.0f);
    soakSeconds = std::max(j.value("soakSeconds", soakSeconds), 1.0f);
    drySeconds = std::max(j.value("drySeconds", drySeconds), 1.0f);
    shiver = std::max(j.value("shiver", shiver), 0.0f);
    sweat = std::max(j.value("sweat", sweat), 0.0f);
    pair("cold", cold);
    pair("hot", hot);
}

float BodyClimate::cold() const { return share(params.cold.x, params.cold.y, core_); }
float BodyClimate::hot() const { return share(params.hot.x, params.hot.y, core_); }

const char* BodyClimate::label() const {
    if (cold() > 0.6f) return "erfriert";
    if (cold() > 0.0f) return "unterkuehlt";
    if (hot() > 0.6f) return "Hitzschlag";
    if (hot() > 0.0f) return "ueberhitzt";
    if (shivering_ > 0.35f) return "friert";
    if (sweating_ > 0.45f) return "schwitzt";
    return wet_ > 0.5f ? "nass" : "wohl";
}

void BodyClimate::update(float dt, const Surroundings& s) {
    // Clothes: rain and water soak them, warmth, sun and wind dry them.
    const float soak = (s.rain + 0.15f * s.snow) * (1.0f - std::clamp(s.waterproof, 0.0f, 1.0f)) / params.soakSeconds;
    const float dry = (0.35f + 0.65f * share(0.0f, 20.0f, s.air) + 1.2f * s.sun + 0.12f * std::min(s.wind, 10.0f) + 0.12f * std::min(s.radiant, 30.0f)) *
                      (1.25f - 0.75f * s.humidity) / params.drySeconds;
    if (s.rain > 0.02f) wet_ = std::min(wet_ + soak * dt, 1.0f);
    else wet_ = std::clamp(wet_ + (soak - dry) * dt, 0.0f, 1.0f);
    wet_ = std::max(wet_, std::min(1.4f * s.submerged, 1.0f)); // wading wets the legs, swimming everything

    // Heat made by the body: resting 60 W/m², walking about 150, running 350.
    const float work = 60.0f + 62.0f * std::min(s.speed, 4.0f) + 25.0f * std::max(s.speed - 4.0f, 0.0f);
    shivering_ = std::max(share(36.9f, 36.0f, core_), balance_ < -40.0f ? 0.3f : 0.0f) * share(31.0f, 33.0f, core_) * std::clamp(s.fed, 0.0f, 1.0f);
    const float made = std::min(work, 420.0f) + params.shiver * shivering_;

    // Heat lost through clothes and the air at them; the skin cools down to save heat and warms to shed it.
    const float around = s.air + params.sunHeat * s.sun + s.radiant;
    const float skin = std::clamp(33.5f + 6.0f * (core_ - 37.0f), 24.0f, 36.0f);
    const float clo = std::max((params.clothing + s.clothing) * (1.0f - 0.65f * wet_), 0.05f);
    // Wind also blows through the clothes.
    const float resist = 0.155f * clo / (1.0f + 0.035f * std::min(s.wind, 20.0f)) + 1.0f / airFilm(s.wind);
    float lost = (skin - around) / resist;
    lost += 45.0f * wet_ * (1.0f + 0.12f * std::min(s.wind, 10.0f)) * share(-10.0f, 25.0f, around) * (1.0f - s.humidity * 0.6f); // it evaporates
    if (s.submerged > 0.0f) {
        const float flow = (skin - s.water) / (0.03f * std::min(params.clothing + s.clothing, 3.0f) + 1.0f / 110.0f);
        lost = glm::mix(lost, flow, std::min(s.submerged, 1.0f));
    }
    // Sweat, as much as the air takes up. Damp heat is worse than dry heat.
    const float over = made - lost + 90.0f * (core_ - 37.0f);
    const float most = params.sweat * std::clamp(s.watered, 0.0f, 1.0f) * (1.0f - s.submerged) * (1.0f - 0.6f * share(0.45f, 1.0f, s.humidity) * share(22.0f, 32.0f, around));
    const float sweat = std::clamp(over, 0.0f, most);
    sweating_ = params.sweat > 0.0f ? sweat / params.sweat : 0.0f;

    balance_ = made - lost - sweat;
    // Close to 37 °C the body finds back by itself.
    const float rest = std::abs(balance_) < 25.0f || balance_ * (core_ - 37.0f) < 0.0f ? 0.0025f * (37.0f - core_) * share(31.0f, 34.0f, core_) : 0.0f;
    core_ = std::clamp(core_ + dt * params.speed * (balance_ * AREA_PER_HEAT + rest / 12.0f), 20.0f, 45.0f);

    // Felt temperature: wind chill as weather services give it, muggy air, sun and fires, wet clothes; in water the water.
    float felt = s.air;
    const float kmh = 3.6f * s.wind;
    if (s.air < 10.0f && kmh > 4.8f) {
        const float v = std::pow(kmh, 0.16f);
        felt = 13.12f + 0.6215f * s.air - 11.37f * v + 0.3965f * s.air * v;
    } else if (s.air > 20.0f) {
        felt += 6.0f * share(20.0f, 35.0f, s.air) * (share(0.4f, 1.0f, s.humidity) - 0.15f);
    }
    felt += params.sunHeat * s.sun + s.radiant - 7.0f * wet_ * share(30.0f, 15.0f, s.air) * (0.5f + 0.05f * std::min(s.wind, 10.0f));
    felt_ = glm::mix(felt, s.water - 3.0f, std::clamp(s.submerged, 0.0f, 1.0f));
}

} // namespace vox
