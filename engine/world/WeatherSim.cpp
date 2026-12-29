#include "world/WeatherSim.hpp"

#include "world/Hurricane.hpp"
#include "world/Orography.hpp"
#include "world/Planet.hpp"
#include "world/WaterStage.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace vox {

namespace {

constexpr double TWO_PI = 2.0 * std::numbers::pi;

u32 mix32(u32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}
float unit(u32 h, u32 k) { return static_cast<float>(mix32(h ^ (k * 0x9E3779B9u)) & 0xFFFFFFu) / 16777216.0f; }

float smooth01(float x) {
    x = std::clamp(x, 0.0f, 1.0f);
    return x * x * (3.0f - 2.0f * x);
}
float smoothstepf(float e0, float e1, float x) { return smooth01((x - e0) / (e1 - e0)); }

// Smooth 1D value noise over time (hours), 0..1.
float noise1(double t, u32 seed) {
    const double fl = std::floor(t);
    const u32 i = static_cast<u32>(static_cast<i64>(fl));
    const float f = smooth01(static_cast<float>(t - fl));
    return unit(seed, i) * (1.0f - f) + unit(seed, i + 1) * f;
}

const char* SEASON_NAMES[4] = {"Winter", "Fruehling", "Sommer", "Herbst"};

} // namespace

void WeatherSim::load(const nlohmann::json& j, const std::vector<WeatherPreset>& presets) {
    presets_ = presets;
    auto presetIndex = [&](const std::string& name) {
        for (size_t i = 0; i < presets_.size(); ++i)
            if (presets_[i].name == name) return static_cast<int>(i);
        throw std::runtime_error("weather.json simulation: unknown preset " + name);
    };
    seed_ = j.value("seed", 1u);
    daysPerYear_ = std::max(j.value("daysPerYear", daysPerYear_), 1.0f);
    transitionHours_ = std::max(j.value("transitionHours", transitionHours_), 0.1f);
    if (j.contains("climate")) {
        const auto& c = j.at("climate");
        defaultClimate_.meanTemp = c.value("meanTemperature", defaultClimate_.meanTemp);
        defaultClimate_.seasonAmp = c.value("seasonAmplitude", defaultClimate_.seasonAmp);
        defaultClimate_.precipitation = c.value("precipitation", defaultClimate_.precipitation);
        defaultClimate_.latitude = c.value("latitude", defaultClimate_.latitude);
        referencePrecip_ = std::max(c.value("referencePrecipitation", referencePrecip_), 1.0f);
        if (c.contains("tropics")) {
            tropicsFrom_ = c.at("tropics").at(0).get<float>();
            tropicsTo_ = c.at("tropics").at(1).get<float>();
        }
        tropicalRainSeason_ = std::clamp(c.value("tropicalRainSeason", tropicalRainSeason_), 0.0f, 1.0f);
        climateUpdateMeters_ = std::max(c.value("updateKm", climateUpdateMeters_ / 1000.0), 0.1) * 1000.0;
        dailyAmp_ = c.value("dailyAmplitude", dailyAmp_);
        if (c.contains("dailyRange")) {
            const auto& d = c.at("dailyRange");
            dailySea_ = d.value("sea", dailySea_);
            dailyInland_ = d.value("inland", dailyInland_);
            dailyDry_ = d.value("dry", dailyDry_);
            dailyMax_ = d.value("max", dailyMax_);
        }
        if (c.contains("convection")) {
            convectionFrom_ = c.at("convection").at(0).get<float>();
            convectionTo_ = c.at("convection").at(1).get<float>();
        }
        if (c.contains("rainSeason")) {
            const auto& r = c.at("rainSeason");
            rainOnset_ = r.at("window").at(0).get<float>(), rainFull_ = r.at("window").at(1).get<float>();
            rainFade_ = r.at("window").at(2).get<float>(), rainEnd_ = r.at("window").at(3).get<float>();
            equatorial_ = r.value("equatorial", equatorial_);
            monsoonWind_ = r.value("monsoonWind", monsoonWind_);
            preMonsoonHeat_ = r.value("preMonsoonHeat", preMonsoonHeat_);
        }
        lapse_ = c.value("lapseRate", lapse_);
    }
    if (j.contains("ground")) {
        const auto& g = j.at("ground");
        wetRate_ = g.value("wetRate", wetRate_);
        hailRate_ = g.value("hailRate", hailRate_);
        hailMelt_ = g.value("hailMelt", hailMelt_);
        dryRate_ = g.value("dryRate", dryRate_);
        snowRate_ = g.value("snowRate", snowRate_);
        meltRate_ = g.value("meltRate", meltRate_);
        snowLineWidth_ = g.value("snowLineWidth", snowLineWidth_);
        memoryHours_ = std::max(g.value("memoryHours", memoryHours_), 1.0f);
        snowDepthRate_ = g.value("snowDepthRate", snowDepthRate_);
        settleHours_ = std::max(g.value("settleHours", settleHours_), 1.0f);
        meltDepthRate_ = g.value("meltDepthRate", meltDepthRate_);
        driftHours_ = std::max(g.value("driftHours", driftHours_), 0.1f);
        driftBury_ = std::max(g.value("driftBury", driftBury_), 0.01f);
        treeFull_ = std::max(g.value("treeFull", treeFull_), 0.001f);
        treeHours_ = std::max(g.value("treeHours", treeHours_), 0.1f);
        if (g.contains("treeWind")) treeWind_ = vec2(g["treeWind"][0].get<float>(), g["treeWind"][1].get<float>());
        if (g.contains("driftWind")) driftWind_ = vec2(g["driftWind"][0].get<float>(), g["driftWind"][1].get<float>());
    }
    if (j.contains("seaIce")) seaParams_.load(j.at("seaIce"));
    if (j.contains("ice")) {
        const auto& i = j.at("ice");
        iceGrowth_ = i.value("growth", iceGrowth_);
        iceMelt_ = i.value("melt", iceMelt_);
        iceDays_ = std::max(i.value("daysPerDay", iceDays_), 0.0f);
        waterLagHours_ = std::max(i.value("waterLagHours", waterLagHours_), 0.1f);
        frostHours_ = std::max(i.value("frostHours", frostHours_), 0.1f);
        icicleHours_ = std::max(i.value("icicleHours", icicleHours_), 0.1f);
        frost_.flowShare = i.value("flowShare", frost_.flowShare);
        frost_.flowDelay = i.value("flowDelay", frost_.flowDelay);
        frost_.carry = std::max(i.value("carry", frost_.carry), 0.01f);
    }
    if (j.contains("fronts")) {
        const auto& f = j.at("fronts");
        frontDir_ = f.value("direction", frontDir_);
        frontSpeed_ = std::max(f.value("speedKmh", frontSpeed_ * 3.6f) / 3.6f, 0.5f);
        coldHours_ = std::max(f.value("coldHours", coldHours_), 0.1f);
        wallHours_ = std::max(f.value("wallHours", wallHours_), 0.0f);
        warmLeadHours_ = std::max(f.value("warmLeadHours", warmLeadHours_), 0.0f);
    }
    pheno_ = PhenologyParams{};
    if (j.contains("phenology")) {
        pheno_.load(j.at("phenology"));
        droughtHours_ = std::max(j.at("phenology").value("droughtHours", droughtHours_), 1.0f);
    }
    if (j.contains("rivers")) { // D-W51
        const auto& r = j.at("rivers");
        quickHours_ = std::max(r.value("quickHours", quickHours_), 0.5f), slowHours_ = std::max(r.value("slowHours", slowHours_), 1.0f), springHours_ = std::max(r.value("springHours", springHours_), 1.0f);
        markDays_ = std::max(r.value("siltDays", markDays_), 0.1f);
        if (r.contains("flood")) floodFlow_ = {r.at("flood")[0].get<float>(), r.at("flood")[1].get<float>()};
        if (r.contains("low")) lowFlow_ = {r.at("low")[0].get<float>(), r.at("low")[1].get<float>()};
    }
    pheno_.meanTemp = defaultClimate_.meanTemp;
    pheno_.seasonAmp = defaultClimate_.seasonAmp;
    pheno_.lapse = lapse_;
    frost_.base = pheno_.bandBase;
    frost_.step = pheno_.bandStep;
    mistPreset_ = j.contains("mistPreset") ? presetIndex(j.at("mistPreset").get<std::string>()) : -1;
    regimes_.clear();
    for (const auto& [name, r] : j.at("regimes").items()) {
        if (name.starts_with("//")) continue;
        Regime g;
        g.name = name;
        g.label = r.value("label", name);
        g.preset = presetIndex(r.at("preset").get<std::string>());
        if (r.contains("seasons"))
            for (int k = 0; k < 4; ++k) g.weights[k] = r.at("seasons").at(k).get<float>();
        if (r.contains("hours")) {
            g.minHours = r.at("hours").at(0).get<float>();
            g.maxHours = std::max(r.at("hours").at(1).get<float>(), g.minHours);
        }
        g.tempOffset = r.value("temperature", 0.0f);
        g.humidity = r.value("humidity", g.humidity);
        g.showers = r.value("showers", 0.0f);
        g.minTemp = r.value("minSeasonTemperature", -1e9f);
        g.maxTemp = r.value("maxSeasonTemperature", 1e9f);
        const std::string front = r.value("front", std::string());
        g.front = front == "warm" ? 1 : front == "cold" ? 2 : 0;
        if (!front.empty() && g.front == 0) throw std::runtime_error("weather.json simulation: unknown front type " + front);
        g.wet = r.value("wet", 0.0f);
        g.monsoon = r.value("monsoon", false);
        regimes_.push_back(g);
    }
    if (j.contains("signs")) { // D-W53
        const auto& g = j.at("signs");
        auto pair = [&](const char* key, vec2& v) { if (g.contains(key)) v = vec2(g.at(key).at(0).get<float>(), g.at(key).at(1).get<float>()); };
        pair("lullHours", lullHours_);
        pair("clearHours", clearHours_);
        pair("shutHours", shutHours_);
        lullCalm_ = g.value("lull", lullCalm_);
        clearAir_ = g.value("clearAir", clearAir_);
    }
    if (regimes_.empty()) throw std::runtime_error("weather.json simulation: no regimes");
    climate_ = defaultClimate_;
    setClimate(defaultClimate_);
    segments_.clear();
    outlook_.at = -1e9;
    time_ = -1e9;
}

void WeatherSim::setClimate(const LocalClimate& c) {
    const bool changed = !(c == climate_);
    climate_ = c;
    pheno_.meanTemp = c.meanTemp; // vegetation follows the local climate too (D-W20)
    pheno_.seasonAmp = c.seasonAmp;
    if (changed) {
        usualWater_ = -1.0f;
        segments_.clear(); // the timeline depends on the climate: rebuild it lazily from day 0
        time_ = -1e9;      // and spin the ground state up again
    }
}

vec2 WeatherSim::frontAxis() const {
    // Fronts move with the wind belt at the observer's latitude (D-W19): eastwards in the westerlies, westwards in
    // the trade winds and polar easterlies. `fronts.direction` is the direction in the westerlies.
    const float dir = frontDir_ + (PlanetMap::windFromWest(climate_.latitude) > 0 ? 0.0f : 180.0f);
    const float d = dir * static_cast<float>(TWO_PI) / 360.0f;
    return vec2(std::sin(d), -std::cos(d)); // same convention as windDir
}

double WeatherSim::frontShiftHours(dvec2 xz) const {
    const vec2 u = frontAxis();
    return (xz.x * u.x + xz.y * u.y) / (static_cast<double>(frontSpeed_) * 3600.0);
}

float WeatherSim::yearPhase(double t) const {
    const double days = t / 24.0;
    const double y = std::fmod(days, static_cast<double>(daysPerYear_)) / daysPerYear_;
    return static_cast<float>(y < 0.0 ? y + 1.0 : y);
}

float WeatherSim::seasonPhase(double t) const {
    const float p = yearPhase(t) + (climate_.latitude < 0.0 ? 0.5f : 0.0f);
    return p >= 1.0f ? p - 1.0f : p;
}

float WeatherSim::seasonTemperature(double t) const {
    return climate_.meanTemp - climate_.seasonAmp * std::cos(static_cast<float>(TWO_PI) * seasonPhase(t));
}

// Share of the rainy season, 0 dry .. 1 full: it breaks in quickly and fades slowly.
float WeatherSim::rainWindow(double t) const {
    const float p = seasonPhase(t);
    return smoothstepf(rainOnset_, rainFull_, p) * (1.0f - smoothstepf(rainFade_, rainEnd_, p));
}

float WeatherSim::monsoonAt(double t) const { return climate_.monsoon * rainWindow(t); }

float WeatherSim::rainSeason(double t) const {
    const float lat = static_cast<float>(std::abs(climate_.latitude));
    const float tropics = smoothstepf(tropicsFrom_, tropicsTo_, lat) * smoothstepf(equatorial_, equatorial_ + 6.0f, lat);
    const float strength = std::max(tropicalRainSeason_ * tropics, 0.92f * climate_.monsoon);
    // The year's total stays: what the dry season lacks falls in the rainy season (the ramps count half).
    const float share = 0.5f * (rainFade_ + rainEnd_ - rainOnset_ - rainFull_);
    const float dry = 1.0f - strength, wet = (1.0f - dry * (1.0f - share)) / share;
    return dry + (wet - dry) * rainWindow(t);
}

// Day and night differ most under the dry sky of deserts and deep inland, little at the sea, and hardly in the
// polar night, when the sun does not come up at all.
float WeatherSim::dailyAmplitude(double t) const {
    const float decl = -glm::radians(23.44f) * std::cos(static_cast<float>(TWO_PI) * yearPhase(t));
    const float noon = std::sin(std::max(glm::half_pi<float>() - std::abs(glm::radians(static_cast<float>(climate_.latitude)) - decl), 0.0f));
    const float sun = 0.25f + 1.15f * noon; // about 1 on average at the latitude of the start region
    const float dry = std::clamp(-std::log2(std::max(climate_.precipitation * rainSeason(t), 1.0f) / referencePrecip_), -1.0f, 2.5f);
    const float inland = dailySea_ + (dailyInland_ - dailySea_) * climate_.continentality;
    return std::min(dailyAmp_ * sun * inland * (1.0f + dailyDry_ * dry), dailyMax_);
}

// Weight of a regime at time t: the four season weights interpolated around the year (season centers at 0, 1/4, ...).
// Local climate (D-W19): in the tropics every season counts as summer; wet regimes are more frequent where it rains
// more, fair weather where it is dry, and in the tropics the rain follows the sun (rainy and dry season).
float WeatherSim::seasonWeight(const Regime& r, double t) const {
    const float phase = seasonPhase(t);
    const float p = phase * 4.0f;
    const int a = static_cast<int>(std::floor(p)) % 4;
    const float f = smooth01(p - std::floor(p));
    const float calendar = r.weights[a] * (1.0f - f) + r.weights[(a + 1) % 4] * f;
    const float tropics = smoothstepf(tropicsFrom_, tropicsTo_, static_cast<float>(std::abs(climate_.latitude)));
    const float w = calendar + (r.weights[2] - calendar) * tropics;
    const float ratio = std::max(climate_.precipitation * rainSeason(t), 1.0f) / referencePrecip_;
    if (r.monsoon) return w * monsoonAt(t) * std::clamp(ratio, 0.0f, 4.0f);
    return w * std::clamp(std::pow(ratio, r.wet), 0.05f, 4.0f);
}

const WeatherSim::Segment& WeatherSim::segmentAt(double t) {
    t = std::max(t, 0.0);
    while (segments_.empty() || segments_.back().end <= t) {
        const double start = segments_.empty() ? 0.0 : segments_.back().end;
        const int prev = segments_.empty() ? -1 : segments_.back().regime;
        const u32 h = mix32(seed_ * 0x51ED27u ^ mix32(static_cast<u32>(segments_.size()) + 0x1234u));
        // Weighted choice by season; the same regime rarely follows itself.
        float total = 0.0f;
        std::vector<float> w(regimes_.size());
        for (size_t i = 0; i < regimes_.size(); ++i) {
            // Regimes need a fitting season temperature (no summer haze in winter, no snowfall in summer).
            const Regime& r = regimes_[i];
            const float seasonTemp = seasonTemperature(start);
            const bool fits = seasonTemp >= r.minTemp && seasonTemp <= r.maxTemp;
            w[i] = fits ? seasonWeight(r, start) * (static_cast<int>(i) == prev ? 0.15f : 1.0f) : 0.0f;
            total += w[i];
        }
        if (total <= 0.0f) { // nothing fits: take the first regime
            w[0] = 1.0f;
            total = 1.0f;
        }
        float pick = unit(h, 1) * total;
        int chosen = 0;
        for (size_t i = 0; i < w.size(); ++i) {
            chosen = static_cast<int>(i);
            if ((pick -= w[i]) <= 0.0f) break;
        }
        const Regime& r = regimes_[chosen];
        const double length = r.minHours + (r.maxHours - r.minHours) * unit(h, 2);
        segments_.push_back({start, start + length, chosen, h});
    }
    auto it = std::upper_bound(segments_.begin(), segments_.end(), t, [](double v, const Segment& s) { return v < s.end; });
    return *it;
}

AtmosphereState WeatherSim::air(double t, double shiftHours) {
    // Regime timeline at the shifted time (fronts arrive later downstream); hour of day and season stay local.
    const double ts = std::max(t - shiftHours, 0.0);
    segmentAt(ts + warmLeadHours_); // generate ahead first: segmentAt may grow the vector (references below)
    const Segment& seg = segmentAt(ts);
    const Segment* prevSeg = &seg == &segments_.front() ? &seg : &seg - 1;
    const Segment* nextSeg = &seg + 1 < segments_.data() + segments_.size() ? &seg + 1 : nullptr;
    const Regime& r = regimes_[seg.regime];
    const Regime& q = regimes_[prevSeg->regime];
    // The new regime moves in over a few hours (front passage); a cold front sweeps through quickly (D-W18).
    const bool coldFront = r.front == 2 && &seg != prevSeg;
    const float since = static_cast<float>(ts - seg.start);
    const float b = smoothstepf(0.0f, coldFront ? coldHours_ : transitionHours_, since);
    AtmosphereState s = lerp(presets_[q.preset].state, presets_[r.preset].state, b);
    // The presets' wind belongs to the westerlies; trade winds and polar easterlies blow the other way (D-W23).
    if (PlanetMap::windFromWest(climate_.latitude) < 0) s.windDir = std::fmod(s.windDir + 180.0f, 360.0f);
    // Summer monsoon (D-W30): the wind turns and blows from the sea towards the heated land in the direction of the pole.
    const float monsoon = monsoonAt(t);
    if (monsoon > 0.0f) {
        const float target = climate_.latitude >= 0.0 ? monsoonWind_ : 180.0f - monsoonWind_;
        s.windDir = std::fmod(s.windDir + std::remainder(target - s.windDir, 360.0f) * smoothstepf(0.0f, 0.5f, monsoon) + 360.0f, 360.0f);
    }
    // Warm front ahead: cirrus first, then the sheet lowers and thickens towards the front (D-W18).
    float lead = 0.0f;
    if (nextSeg && regimes_[nextSeg->regime].front == 1 && warmLeadHours_ > 0.0f)
        lead = smoothstepf(static_cast<float>(nextSeg->start) - warmLeadHours_, static_cast<float>(nextSeg->start),
                           static_cast<float>(ts));
    if (lead > 0.0f) {
        s.cloudCirrus = std::max(s.cloudCirrus, 0.9f * smoothstepf(0.0f, 0.4f, lead));
        const float sheet = smoothstepf(0.4f, 1.0f, lead);
        s.cloudCover = std::max(s.cloudCover, 0.85f * sheet);
        s.cloudStratus = s.cloudStratus + (1.0f - s.cloudStratus) * sheet;
        s.cloudCumulus *= 1.0f - 0.7f * sheet;
        s.cloudDensity = std::max(s.cloudDensity, 0.6f * sheet);
    }
    // Signs of what is coming (D-W53): the air clears before rain, distant hills look near; the wind drops before a cold front.
    if (nextSeg) {
        const float ahead = static_cast<float>(nextSeg->start - ts);
        const AtmosphereState& next = presets_[regimes_[nextSeg->regime].preset].state;
        if (std::max(next.rain, next.snow) > 0.2f && std::max(s.rain, s.snow) < 0.2f)
            s.hazeDensity *= 1.0f - clearAir_ * smoothstepf(clearHours_.x, clearHours_.y, ahead);
        if (regimes_[nextSeg->regime].front == 2) {
            const float lull = smoothstepf(lullHours_.x, lullHours_.y, ahead) * smoothstepf(0.0f, 0.12f, ahead);
            s.windSpeed *= 1.0f - lullCalm_ * lull;
            s.windGust *= 1.0f - 0.8f * lull;
        }
    }
    // Cold front: a wall of towering clouds with a squall line at the leading edge.
    const float wall = coldFront && wallHours_ > 0.0f
                           ? smoothstepf(0.0f, 0.25f * wallHours_, since) * (1.0f - smoothstepf(0.4f * wallHours_, wallHours_, since))
                           : 0.0f;
    if (wall > 0.0f) {
        s.cloudCover = s.cloudCover + (1.0f - s.cloudCover) * wall;
        s.cloudDensity = s.cloudDensity + (1.0f - s.cloudDensity) * wall;
        s.cloudCumulus = s.cloudCumulus + (1.0f - s.cloudCumulus) * wall;
        s.cloudStratus *= 1.0f - 0.6f * wall;
        s.cloudThickness += 1200.0f * wall; // towers (at the observer; the profile carries cover and type)
        s.windSpeed *= 1.0f + 0.8f * wall;
        s.windGust = std::max(s.windGust, 0.9f * wall);
    }

    const float hour = static_cast<float>(std::fmod(t, 24.0));
    const float tempOffset = q.tempOffset + (r.tempOffset - q.tempOffset) * b;
    const float humidityBase = q.humidity + (r.humidity - q.humidity) * b;
    // Temperature at sea level: season (coldest at midwinter), day (coldest at sunrise, warmest at 15 h, damped under
    // clouds), regime. The heat peaks just before the monsoon breaks in.
    const float seasonTemp = seasonTemperature(t);
    const float dawn = std::clamp(sunHours(t).x, 3.0f, 9.0f), sinceDawn = hour < dawn ? hour + 24.0f - dawn : hour - dawn;
    const float up = 15.0f - dawn, pi = std::numbers::pi_v<float>;
    const float daily = (sinceDawn < up ? -std::cos(pi * sinceDawn / up) : std::cos(pi * (sinceDawn - up) / (24.0f - up))) *
                        (1.0f - 0.6f * s.cloudCover);
    const float phase = seasonPhase(t);
    const float heat = climate_.monsoon * smoothstepf(rainOnset_ - 0.12f, rainOnset_, phase) * (1.0f - smoothstepf(rainOnset_, rainFull_, phase));
    s.temperature = seasonTemp + preMonsoonHeat_ * heat + dailyAmplitude(t) * daily + tempOffset;
    s.lapseRate = lapse_;
    // Humidity: highest before dawn.
    s.humidity = std::clamp(humidityBase + 0.15f * std::cos(static_cast<float>(TWO_PI) * (hour - 5.0f) / 24.0f), 0.15f, 1.0f);

    // Showers: precipitation comes and goes within a regime.
    const float showers = q.showers + (r.showers - q.showers) * b;
    float shower = std::min(smoothstepf(0.35f, 0.75f, noise1(ts / 1.5, seg.seed)) * 1.3f, 1.3f);
    // Warm air rises with the sun (D-W30): clear mornings, clouds towering up around noon, downpours in the afternoon
    // and evening. In cool air the showers come with the front at any hour.
    const float warm = smoothstepf(convectionFrom_, convectionTo_, seasonTemp);
    const float afternoon = smoothstepf(11.5f, 15.0f, hour) * (1.0f - smoothstepf(19.0f, 23.0f, hour));
    shower *= 1.0f + warm * (0.1f + 1.1f * afternoon - 1.0f);
    float precipitation = std::max(s.rain, s.snow) * (1.0f - showers + showers * shower);
    // The clouds tower up in a shower and break up behind it: the sun shines on the rain that moves away (D-W28).
    if (showers > 0.5f) {
        const float k = 2.0f * showers - 1.0f, in = std::min(shower, 1.0f);
        s.cloudCover += k * ((0.4f + 0.5f * in) - s.cloudCover);
        s.cloudCumulus += k * (1.0f - s.cloudCumulus);
        s.cloudStratus *= 1.0f - k * (1.0f - 0.4f * in);
    }
    precipitation = std::max(precipitation, 0.95f * wall); // squall line of the cold front
    if (wall > 0.0f) s.storm = std::max(s.storm, 0.6f * wall * smoothstepf(10.0f, 16.0f, seasonTemp));
    // Rain or snow by temperature at the valley floor (D-W9: game-scaled lapse rate).
    const float snowShare = smoothstepf(2.0f, -1.0f, s.temperature);
    s.rain = precipitation * (1.0f - snowShare);
    s.snow = precipitation * snowShare;
    s.storm *= 1.0f - snowShare;
    // Hail (D-W35): short bursts at the height of a thunderstorm. The updraft must be strong (warm season), but in the
    // tropics the stones melt on their way down.
    const float core = smoothstepf(0.35f, 0.6f, s.storm) * smoothstepf(0.45f, 0.8f, precipitation);
    s.hail = core * smoothstepf(hailGate_.x, hailGate_.y, noise1(ts / hailHours_, seg.seed ^ 0x4A11u)) *
             smoothstepf(11.0f, 15.0f, seasonTemp) * (1.0f - smoothstepf(27.0f, 31.0f, seasonTemp)) *
             (0.2f + 0.8f * smoothstepf(18.0f, 30.0f, std::abs(climate_.latitude)));

    // Radiation fog (D-W24): on clear, calm, humid nights the ground cools, cold air drains into the valleys and fog
    // fills them until sunrise; the sun dissolves it within a few hours. Long nights (autumn) make more of it.
    if (mistPreset_ >= 0) {
        const vec2 sun = sunHours(t);
        const float rise = sun.x, set = sun.y, night = 24.0f - (set - rise);
        const float sinceSet = hour > 12.0f ? hour - set : hour + 24.0f - set; // hours of darkness so far
        const float grown = smoothstepf(2.0f, std::max(night, 4.0f), sinceSet);
        const float dissolved = hour < 12.0f ? smoothstepf(rise + 1.0f, rise + 3.5f, hour) : 0.0f;
        // The air at the ground cools to its dew point even when the day was fairly dry (high pressure); under a clear
        // night sky the wind above does not reach down into the valleys.
        const float dryClimate = std::clamp(std::log2(std::max(climate_.precipitation, 1.0f) / referencePrecip_), -2.5f, 0.0f);
        const float humid = smoothstepf(0.58f, 0.78f, s.humidity + 0.02f * (night - 10.0f) + 0.1f * dryClimate);
        const float calm = smoothstepf(5.0f, 2.0f, 0.6f * s.windSpeed), clear = 1.0f - 0.8f * smoothstepf(0.4f, 0.9f, s.cloudCover);
        const float m = humid * calm * clear * (1.0f - dissolved) * (hour < rise + 3.5f || hour > set ? grown : 0.0f);
        s.fogValley = std::max(s.fogValley * (1.0f - m), m);
        if (m > 0.0f) {
            const AtmosphereState& mist = presets_[mistPreset_].state;
            s.fogDensity = std::max(s.fogDensity, mist.fogDensity * m);
            s.fogTop = s.fogTop + (mist.fogTop - s.fogTop) * m;
            s.fogNoise = s.fogNoise + (mist.fogNoise - s.fogNoise) * m;
        }
    }
    return s;
}

AtmosphereState WeatherSim::airHere(double t) {
    AtmosphereState s = air(t, frontShiftHours(observer_));
    if (hurricanes_) hurricanes_->apply(s, observer_, t);
    return s;
}

AtmosphereState WeatherSim::atObserver(AtmosphereState s) const {
    if (oro_ && oro_->active()) Orography::apply(s, oro_->liftAt(observer_), oro_->params);
    return s;
}

vec2 WeatherSim::sunHours(double t) const {
    const float decl = -glm::radians(23.44f) * std::cos(static_cast<float>(TWO_PI) * yearPhase(t));
    const float lat = glm::radians(static_cast<float>(std::clamp(climate_.latitude, -65.0, 65.0)));
    const float half = std::acos(std::clamp(-std::tan(lat) * std::tan(decl), -1.0f, 1.0f)) * 12.0f / std::numbers::pi_v<float>;
    return {12.0f - half, 12.0f + half};
}

// Ice on open water and hoarfrost per altitude band (D-W25).
void WeatherSim::stepFrost(double t, float dt, const AtmosphereState& a) {
    const float hour = static_cast<float>(std::fmod(t, 24.0));
    const vec2 sun = sunHours(t);
    const bool day = hour > sun.x + 0.5f && hour < sun.y - 0.5f;
    const float clear = 1.0f - smoothstepf(0.3f, 0.9f, a.cloudCover);
    const float calm = smoothstepf(7.0f, 2.0f, a.windSpeed);
    const float days = iceDays_ * dt / 24.0f;
    for (int i = 0; i < FrostProfile::SIZE; ++i) {
        const float temp = a.temperature - lapse_ * (frost_.base + frost_.step * static_cast<float>(i));
        // Water follows the air slowly and only freezes once it has cooled down to 0 °C.
        float& water = water_[i];
        float& ice = frost_.ice[i];
        water = std::max(water + (temp - water) * (1.0f - std::exp(-dt / waterLagHours_)), -2.0f);
        if (temp < 0.0f) {
            if (water <= 0.0f || ice > 0.0f) ice = std::sqrt(ice * ice + iceGrowth_ * iceGrowth_ * -temp * days);
        } else {
            ice = std::max(ice - (iceMelt_ * temp + 0.01f * a.rain) * days, 0.0f);
        }
        ice = std::min(ice, 1.5f);
        // Hoarfrost: the ground radiates heat under a clear, calm night sky and gets colder than the air; moist air
        // freezes onto it. Freezing fog makes the most (rime). Sun, thaw and wind take it away again.
        const float surface = temp - (day ? 0.0f : 4.0f * clear * calm);
        const float fog = smoothstepf(0.0f, 0.01f, a.fogDensity);
        const float moist = std::max(smoothstepf(0.5f, 0.75f, a.humidity) * clear * calm * (day ? 0.0f : 1.0f), 1.5f * fog);
        float& frost = frost_.frost[i];
        if (surface < 0.0f) frost += moist * smoothstepf(0.0f, -2.0f, surface) * dt / frostHours_;
        else frost -= dt * (0.4f + 0.3f * surface);
        frost -= dt * ((day ? 0.25f * clear : 0.0f) + 0.03f * a.windSpeed * (1.0f - calm) + a.rain);
        frost = std::clamp(frost, 0.0f, 1.0f);
        // Icicles (D-W26): melt water of the snow on roofs and rocks (sun, warmth of the house) or freezing rain runs to
        // the eaves and freezes there; most in light frost. They drop within hours in a thaw.
        const float snowOnRoof = water <= 0.0f ? std::max(snow_, highSnow_) : snow_;
        const float drip = std::max(snowOnRoof * (day ? 0.4f + 0.6f * clear : 0.25f) * smoothstepf(-16.0f, -3.0f, temp), a.rain);
        float& icicles = frost_.icicles[i];
        if (temp < 0.5f) icicles += (drip * smoothstepf(0.5f, -1.5f, temp) * (1.0f - 0.7f * icicles) / icicleHours_ - icicles / 250.0f) * dt;
        else icicles -= temp * dt / 25.0f; // long ones break off first: the loss does not depend on the length
        icicles = std::clamp(icicles, 0.0f, 1.0f);
    }
}

SeaIceState WeatherSim::seaSeason(const LocalClimate& c, double t) const {
    return SeaIceState::season(seaParams_, c.meanTemp + lapse_ * c.elevation, c.seasonAmp, seasonPhase(t));
}

void WeatherSim::setSeaAround(dvec2 at, const std::array<LocalClimate, 4>& around, float distance) {
    seaAt_ = at;
    seaAround_ = around;
    seaDistance_ = distance;
}

// The ice around the observer: its state here (with the weather), its change across the map from the seasons there.
void WeatherSim::updateSeaField(double t) {
    SeaIceField& f = frost_.sea;
    f.ref = seaAt_;
    f.carry = seaParams_.carry;
    f.floeSize = seaParams_.floeSize;
    f.levelAcross = f.openAcross = vec2(0.0f);
    if (seaDistance_ <= 0.0f) return;
    float level[4], open[4];
    for (int i = 0; i < 4; ++i) {
        const SeaIceState s = seaSeason(seaAround_[i], t);
        level[i] = s.level(seaParams_);
        open[i] = s.open;
    }
    const float k = 0.5f / seaDistance_;
    f.levelAcross = k * vec2(level[1] - level[0], level[3] - level[2]);
    f.openAcross = k * vec2(open[1] - open[0], open[3] - open[2]);
}

void WeatherSim::stepGround(double t, double dtHours, float groundAltitude) {
    const AtmosphereState a = atObserver(airHere(t));
    const float dt = static_cast<float>(dtHours);
    stepFrost(t, dt, a);
    sea_.step(seaParams_, a.temperature + lapse_ * climate_.elevation, a.windSpeed, seaDays(dtHours));
    const float temp = a.temperature - lapse_ * groundAltitude;
    // Snow falls and stays below freezing, melts above it (faster in rain); melt water wets the ground.
    // Snow depth (m, D-W10): falls with the snow intensity, settles slowly, melts above 0 °C (faster in rain).
    // The cover (0..1, shading) follows the depth: a few centimeters close it.
    const float fresh = a.snow * snowDepthRate_ * dt * (temp < 1.5f ? 1.0f : 0.3f);
    const float meltDepth = temp > 0.0f ? std::min((meltDepthRate_ * temp + 0.01f * a.rain) * dt, depth_ + fresh) : 0.0f;
    depth_ = std::max((depth_ + fresh - meltDepth) * std::exp(-dt / settleHours_), 0.0f);
    const float melt = meltDepth * 25.0f; // melt water in "wetness" units (4 cm of snow soak the ground)
    snow_ = smooth01(depth_ / 0.03f);
    // Drifts (D-W48): strong wind carries loose snow and shapes it anew, calm snowfall buries the shapes, thaw levels them.
    if (depth_ > 0.01f) {
        const float d = glm::radians(a.windDir), gale = smoothstepf(driftWind_.x, driftWind_.y, a.windSpeed * (1.0f + 0.4f * a.windGust));
        const float moved = 1.0f - std::exp(-dt * gale * smoothstepf(1.0f, -1.5f, temp) / driftHours_);
        drift_ += (vec2(std::sin(d), -std::cos(d)) - drift_) * moved;
        drift_ *= std::exp(-(fresh * (1.0f - gale) + 0.5f * meltDepth) / driftBury_);
    } else drift_ = vec2(0.0f);
    // On the branches (D-W49) snow stays only while it is cold and calm; the sun loosens it even in frost.
    treeSnow_ += (temp < 1.0f ? 1.0f : 0.2f) * fresh / treeFull_;
    treeSnow_ -= dt * (smoothstepf(treeWind_.x, treeWind_.y, a.windSpeed * (1.0f + 0.4f * a.windGust)) / treeHours_ + 0.15f * std::max(temp, 0.0f) +
                       0.5f * a.rain + 0.02f * (1.0f - a.cloudCover * a.cloudDensity));
    treeSnow_ = std::clamp(treeSnow_, 0.0f, 1.0f);
    const float drying = dryRate_ * dt * (1.0f + std::max(temp, 0.0f) / 10.0f + a.windSpeed / 8.0f) *
                         (1.2f - a.humidity) * (1.0f - 0.5f * a.cloudCover);
    stepRivers(dt, a, meltDepth);
    if (hurricanes_) { // storm surge (D-W55)
        const auto& s = hurricanes_->params.surge;
        seaRise_ += (surgeTo(a, t) - seaRise_) * (1.0f - std::exp(-dt / s.lagHours));
        if (seaRise_ < 0.02f) seaRise_ = 0.0f;
        seaMark_ = std::max(seaMark_ - dt / 24.0f * 0.5f * WaterStage::SURGE / s.sandDays, seaRise_);
    }
    wet_ = std::clamp(wet_ + a.rain * wetRate_ * dt + melt * 2.0f - drying * (1.0f - 0.8f * snow_),
                      0.0f, 1.0f);
    // Hailstones whiten the ground within minutes and melt within an hour or two.
    hailCover_ = std::clamp(hailCover_ + a.hail * hailRate_ * dt - (0.1f + hailMelt_ * std::max(temp, 0.0f)) * dt, 0.0f, 1.0f);
    tAvg_ += (a.temperature - tAvg_) * (1.0f - std::exp(-dt / memoryHours_));
    // Drought (D-W17): dry ground on warm days, remembered for days (rain resets it quickly through the wetness).
    const float dryness = (1.0f - smoothstepf(0.05f, 0.4f, wet_)) * smoothstepf(12.0f, 24.0f, temp) * (1.0f - snow_);
    drought_ += (dryness - drought_) * (1.0f - std::exp(-dt / (dryness > drought_ ? droughtHours_ : 0.25f * droughtHours_)));
    // Above the freezing level every precipitation is snow; it fades slowly (thaw from below, wind, sun).
    highSnow_ = std::clamp(highSnow_ * std::exp(-dt / (4.0f * memoryHours_)) + (a.rain + a.snow) * snowRate_ * dt, 0.0f, 1.0f);
}

// Rain and snow that fall here per hour, mean of a few years of this climate's weather.
float WeatherSim::usualWater() {
    if (usualWater_ < 0.0f) {
        double sum = 0.0;
        const int hours = static_cast<int>(3.0f * daysPerYear_) * 24;
        for (int h = 0; h < hours; h += 2) {
            const AtmosphereState a = air(h, 0.0);
            sum += a.rain + a.snow;
        }
        usualWater_ = std::max(static_cast<float>(2.0 * sum / hours), 0.004f);
    }
    return usualWater_;
}

float WeatherSim::surgeTo(const AtmosphereState& a, double t) {
    const float d = glm::radians(a.windDir);
    return hurricanes_ ? hurricanes_->surge(observer_, vec2(std::sin(d), -std::cos(d)) * a.windSpeed, hurricanes_->pressure(observer_, t, a.pressure)) : 0.0f;
}

float WeatherSim::stageOf(float flow) const {
    if (flow >= lowFlow_.x) return WaterStage::HIGH * smoothstepf(floodFlow_.x, floodFlow_.y, flow);
    return WaterStage::LOW * smoothstepf(lowFlow_.x, lowFlow_.y, flow);
}

void WeatherSim::stepRivers(float dt, const AtmosphereState& a, float melt) {
    // Dry, warm ground and plants keep most of the water; snow counts once it melts.
    const float in = (a.rain * dt + melt / std::max(snowDepthRate_, 1e-4f)) * (1.15f - 0.75f * drought_) / usualWater();
    quick_ = quick_ * std::exp(-dt / quickHours_) + in / quickHours_;
    slow_ = slow_ * std::exp(-dt / slowHours_) + in / slowHours_;
    springs_ += (1.0f - smoothstepf(0.1f, 0.65f, drought_) - springs_) * (1.0f - std::exp(-dt / springHours_));
    const float stage = stageOf(riverFlow());
    mark_ = std::max(mark_ - dt / 24.0f * WaterStage::HIGH / markDays_ * 0.5f, std::max(stage, 0.0f));
}

void WeatherSim::advance(double t, float groundAltitude) {
    if (!loaded()) return;
    // A jump (start, time command, large step): spin the ground state up over the preceding days.
    if (std::abs(t - time_) > 1.0) {
        const double spin = 3.0 * std::max(memoryHours_, droughtHours_);
        wet_ = 0.0f;
        snow_ = 0.0f;
        hailCover_ = 0.0f;
        depth_ = 0.0f;
        drift_ = vec2(0.0f);
        treeSnow_ = 0.0f;
        highSnow_ = 0.0f;
        drought_ = 0.0f;
        quick_ = slow_ = springs_ = 1.0f, mark_ = 0.0f, seaRise_ = seaMark_ = 0.0f;
        tAvg_ = airHere(std::max(t - spin, 0.0)).temperature;
        frost_.fill(0.0f, 0.0f, 0.0f);
        for (int i = 0; i < FrostProfile::SIZE; ++i)
            water_[i] = std::max(tAvg_ - lapse_ * (frost_.base + frost_.step * static_cast<float>(i)), 0.0f);
        sea_ = seaSeason(climate_, std::max(t - spin, 0.0));
        for (double s = std::max(t - spin, 0.0); s < t; s += 0.25) stepGround(s, std::min(0.25, t - s), groundAltitude);
        updateSeaField(t);
    } else if (t > time_) {
        for (double s = time_; s < t; s += 0.25) stepGround(s, std::min(0.25, t - s), groundAltitude);
        if (std::floor(t) != std::floor(time_)) updateSeaField(t);
    }
    frost_.sea.level = sea_.level(seaParams_);
    frost_.sea.open = sea_.open;
    time_ = t;
    groundAltitude_ = groundAltitude;
    state_ = airHere(t);
    state_.wetness = wet_;
    state_.snowCover = snow_;
    state_.hailCover = hailCover_;
    state_.snowDepth = depth_;
    state_.treeSnow = treeSnow_;
    state_.driftX = drift_.x;
    state_.driftZ = drift_.y;
    state_.ice = frost_.at(frost_.ice, groundAltitude);
    state_.frost = frost_.at(frost_.frost, groundAltitude);
    state_.icicles = frost_.at(frost_.icicles, groundAltitude);
    state_.seaIce = sea_.ice;
    state_.seaIceOpen = sea_.open;
    state_.waterStage = stageOf(riverFlow());
    state_.waterMark = mark_;
    state_.seaRise = seaRise_;
    state_.seaMark = seaMark_;
    // Freezing level of the last days: above it the ground keeps snow (mountains white while the valley is green).
    state_.snowLine = tAvg_ > 0.0f ? tAvg_ / std::max(lapse_, 1e-4f) : -1000.0f;
    state_.snowLineCover = highSnow_;
    const double shift = frontShiftHours(observer_);
    if (std::abs(t - outlook_.at) >= 0.25 || std::abs(shift - outlookShift_) > 0.1 || std::abs(groundAltitude - outlook_.altitude) > 60.0f) {
        updateOutlook(t);
        outlookShift_ = shift;
    }
    state_.pressure = outlook_.pressure;
    state_.pressureTrend = outlook_.trend;
    state_.flowersShut = flowersShut(t);
}

float WeatherSim::flowersShut(double t) const {
    const vec2 sun = sunHours(t);
    const float hour = static_cast<float>(std::fmod(t, 24.0));
    const float night = 1.0f - smoothstepf(sun.x + 0.3f, sun.x + 2.0f, hour) * (1.0f - smoothstepf(sun.y - 1.5f, sun.y + 0.2f, hour));
    const float wet = outlook_.later(t).wetIn();
    return std::max(night, wet < 0.0f ? 0.0f : smoothstepf(shutHours_.x, shutHours_.y, wet));
}

WeatherSim::Info WeatherSim::info() const {
    Info i;
    if (segments_.empty()) return i;
    // Regimes at the observer's shifted time (fronts, D-W13); the end in local game time.
    const double shift = frontShiftHours(observer_);
    const double t = std::max(time_ - shift, 0.0);
    auto it = std::upper_bound(segments_.begin(), segments_.end(), t, [](double v, const Segment& s) { return v < s.end; });
    if (it == segments_.end()) --it;
    i.regime = regimes_[it->regime].label;
    i.regimeEnds = it->end + shift;
    if (it + 1 != segments_.end()) i.nextRegime = regimes_[(it + 1)->regime].label;
    const float p = seasonPhase(time_);
    i.season = SEASON_NAMES[static_cast<int>(std::floor(p * 4.0f + 0.5f)) % 4];
    i.daysPerYear = static_cast<int>(daysPerYear_);
    i.dayOfYear = static_cast<int>(p * daysPerYear_);
    i.temperature = atObserver(state_).temperature - lapse_ * groundAltitude_;
    return i;
}

} // namespace vox
