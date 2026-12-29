#include "world/WeatherForecast.hpp"

#include "world/Hurricane.hpp"
#include "world/Orography.hpp"
#include "world/WaterStage.hpp"
#include "world/WeatherSim.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <numbers>

namespace vox {

namespace {
constexpr double TWO_PI = 2.0 * std::numbers::pi;
float smoothstepf(float e0, float e1, float x) {
    x = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}
constexpr double STEP = 0.25;      // h between the looks ahead
constexpr double LOOK_BACK = 4.0;  // h: thunderstorms that have passed still flicker on the horizon
constexpr float RAIN = 0.12f, SNOW = 0.12f, STORM = 0.3f, FOG = 0.012f, FLOOD = 0.35f, SURGE = 0.8f;

float after(float hours, float gone) { return hours < 0.0f ? hours : hours - gone > -0.5f ? std::max(hours - gone, 0.0f) : -1.0f; }

// When it happens, as people say it.
std::string when(float in, float hour) {
    if (in < 0.3f) return "jetzt";
    if (in < 0.75f) return "gleich";
    if (in < 3.0f) return "in den nächsten Stunden";
    const float h = std::fmod(hour + in, 24.0f);
    const bool tomorrow = hour + in >= 24.0f && h >= 5.0f;
    const std::string day = tomorrow ? "morgen " : "";
    if (h < 5.0f || h >= 22.0f) return "in der Nacht";
    if (h < 9.0f) return tomorrow ? "morgen früh" : "am Morgen";
    if (h < 12.0f) return tomorrow ? "morgen Vormittag" : "am Vormittag";
    if (h < 14.0f) return tomorrow ? "morgen Mittag" : "gegen Mittag";
    if (h < 18.0f) return tomorrow ? "morgen Nachmittag" : "am Nachmittag";
    return tomorrow ? "morgen Abend" : "am Abend";
}
} // namespace

WeatherOutlook WeatherOutlook::later(double time) const {
    WeatherOutlook o = *this;
    const float gone = static_cast<float>(time - at);
    for (float* v : {&o.rainIn, &o.snowIn, &o.stormIn, &o.galeIn, &o.frostIn, &o.fogIn, &o.floodIn, &o.surgeIn, &o.hurricaneIn, &o.eyeIn}) *v = after(*v, gone);
    if (o.stormGone >= 0.0f) o.stormGone += gone;
    o.at = time;
    return o;
}

float WeatherOutlook::wetIn() const {
    float t = -1.0f;
    for (const float v : {rainIn, snowIn, stormIn})
        if (v >= 0.0f && (t < 0.0f || v < t)) t = v;
    return t;
}

// The pressure follows the regimes with a lead: it falls hours before the front and rises behind it.
float WeatherSim::pressureAt(double t) {
    const double ts = t - frontShiftHours(observer_);
    segmentAt(std::max(ts, 0.0) + 14.0);
    float sum = 0.0f, weight = 0.0f;
    for (double k = -5.0; k <= 10.0; k += STEP) {
        const float x = static_cast<float>((k - 2.5) / 3.6), w = std::exp(-x * x);
        sum += w * presets_[regimes_[segmentAt(std::max(ts + k, 0.0)).regime].preset].state.pressure;
        weight += w;
    }
    // Little changes near the equator but for the daily tide of the air.
    const float lat = static_cast<float>(std::abs(climate_.latitude));
    const float change = 0.4f + 0.6f * smoothstepf(12.0f, 35.0f, lat);
    const float tide = (0.4f + 1.2f * smoothstepf(45.0f, 10.0f, lat)) * std::cos(static_cast<float>(TWO_PI) * static_cast<float>(std::fmod(t, 12.0) - 10.0) / 12.0f);
    const float region = 1013.0f + (sum / weight - 1013.0f) * change + tide;
    return hurricanes_ ? hurricanes_->pressure(observer_, t, region) : region;
}

void WeatherSim::updateOutlook(double t) {
    WeatherOutlook o;
    o.at = t;
    o.altitude = groundAltitude_;
    o.pressure = pressureAt(t);
    o.trend = o.pressure - pressureAt(t - 3.0);
    // The rivers of the coming day (D-W51), from the stores as they are now.
    float quick = quick_, slow = slow_, depth = depth_;
    float sea = seaRise_; // D-W55
    const float usual = usualWater(), dt = static_cast<float>(STEP);
    bool raining = false, rained = false;
    o.coldest = 1e3f;
    for (double k = 0.0; k <= WeatherOutlook::HORIZON; k += STEP) {
        const AtmosphereState a = atObserver(airHere(t + k));
        const float in = static_cast<float>(k), temp = a.temperature - lapse_ * groundAltitude_;
        const float gust = a.windSpeed * (1.0f + 0.5f * a.windGust);
        auto first = [&](float& at, bool now) { if (at < 0.0f && now) at = in; };
        if (a.rain > RAIN && !rained) {
            first(o.rainIn, true);
            raining = true;
            o.rainFor = in - o.rainIn + dt;
        } else if (raining && in - o.rainIn - o.rainFor > 1.0f) {
            rained = true; // an hour without: that was it
        }
        first(o.snowIn, a.snow > SNOW);
        first(o.stormIn, a.storm > STORM);
        first(o.galeIn, gust > WeatherOutlook::GALE);
        first(o.frostIn, temp < -0.5f);
        first(o.fogIn, a.fogDensity > FOG);
        o.galeSpeed = std::max(o.galeSpeed, gust);
        if (hurricanes_ && (o.hurricaneIn < 0.0f || o.eyeIn < 0.0f))
            if (const Hurricanes::Here h = hurricanes_->at(observer_, t + k)) {
                const Hurricanes::Shape x = hurricanes_->shape(h, observer_);
                if (o.hurricaneIn < 0.0f && x.wind > 17.0f) o.hurricaneIn = in, o.hurricane = *h.name;
                first(o.eyeIn, x.eye > 0.5f);
            }
        o.coldest = std::min(o.coldest, temp);
        if (hurricanes_) sea += (surgeTo(a, t + k) - sea) * (1.0f - std::exp(-dt / hurricanes_->params.surge.lagHours));
        first(o.surgeIn, sea > SURGE);
        o.surge = std::max(o.surge, sea);
        const float fresh = a.snow * snowDepthRate_ * dt * (temp < 1.5f ? 1.0f : 0.3f);
        const float melt = temp > 0.0f ? std::min((meltDepthRate_ * temp + 0.01f * a.rain) * dt, depth + fresh) : 0.0f;
        o.snowfall += fresh;
        depth += fresh - melt;
        const float water = (a.rain * dt + melt / std::max(snowDepthRate_, 1e-4f)) * (1.15f - 0.75f * drought_) / usual;
        quick = quick * std::exp(-dt / quickHours_) + water / quickHours_;
        slow = slow * std::exp(-dt / slowHours_) + water / slowHours_;
        const float stage = stageOf(0.35f * (quick + slow) + 0.3f * springs_);
        first(o.floodIn, stage > FLOOD);
        o.flood = std::max(o.flood, stage);
    }
    for (double k = STEP; k <= LOOK_BACK && t - k > 0.0; k += STEP)
        if (airHere(t - k).storm > STORM) {
            o.stormGone = static_cast<float>(k);
            break;
        }
    outlook_ = o;
}

std::string pressureText(const WeatherOutlook& o) {
    const char* trend = o.trend > 4.0f ? "steigt schnell" : o.trend > 1.2f ? "steigt" : o.trend < -12.0f ? "stürzt ab" : o.trend < -4.0f ? "fällt schnell" : o.trend < -1.2f ? "fällt" : "bleibt gleich";
    return std::format("Luftdruck {:.0f} hPa, {}", o.pressure, trend);
}

std::vector<std::string> outlookText(const WeatherOutlook& o, float hour) {
    std::vector<std::string> out;
    auto say = [&](const char* what, float in) { out.push_back(std::format("{} {}", what, when(in, hour))); };
    const bool big = o.hurricaneIn >= 0.0f;
    if (big) out.push_back(std::format("Hurrikan {} {}", o.hurricane, when(o.hurricaneIn, hour)));
    if (big && o.eyeIn >= 0.0f) say("Das stille Auge", o.eyeIn);
    if (o.surgeIn >= 0.0f) out.push_back(std::format("Sturmflut an der Küste {}, bis {:.0f} m", when(o.surgeIn, hour), std::max(o.surge, 1.0f))); // D-W55
    if (o.stormIn >= 0.0f && !(big && o.stormIn > o.hurricaneIn - 6.0f)) say("Gewitter", o.stormIn);
    if (o.floodIn >= 0.0f) say(o.flood > 1.2f ? "Schweres Hochwasser" : "Hochwasser", o.floodIn);
    if (o.snowIn >= 0.0f) say(o.snowfall > 0.15f ? "Viel Schnee" : "Schnee", o.snowIn);
    if (o.rainIn >= 0.0f && !big && (o.stormIn < 0.0f || std::abs(o.rainIn - o.stormIn) > 1.5f)) say(o.rainFor > 6.0f ? "Lang anhaltender Regen" : "Regen", o.rainIn);
    if (o.galeIn >= 0.0f && !big) say(o.galeSpeed > 20.0f ? "Schwerer Sturm" : "Starker Wind", o.galeIn);
    if (o.frostIn >= 0.0f && o.coldest < -0.5f) out.push_back(std::format("Frost {}, bis {:.0f} °C", when(o.frostIn, hour), o.coldest));
    if (o.fogIn >= 0.0f && out.size() < 3) say("Nebel", o.fogIn);
    if (out.empty()) out.push_back(o.trend < -1.2f ? "Noch bleibt es ruhig, aber das Wetter kippt." : "Das Wetter bleibt ruhig.");
    else if (o.wetIn() < 0.0f && !big) out.push_back("Es bleibt trocken.");
    if (out.size() > 4) out.resize(4);
    return out;
}

} // namespace vox
