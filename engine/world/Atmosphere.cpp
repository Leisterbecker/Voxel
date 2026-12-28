#include "world/Hurricane.hpp"
#include "world/Atmosphere.hpp"
#include "world/Orography.hpp"
#include "world/SandStorm.hpp"
#include "world/WeatherSim.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vox {

namespace {

struct FloatField {
    const char* name;
    float AtmosphereState::*member;
};
constexpr FloatField FLOAT_FIELDS[] = {
    {"hazeDensity", &AtmosphereState::hazeDensity},   {"hazeFalloff", &AtmosphereState::hazeFalloff},
    {"fogDensity", &AtmosphereState::fogDensity},     {"fogTop", &AtmosphereState::fogTop},
    {"fogFalloff", &AtmosphereState::fogFalloff},     {"fogNoise", &AtmosphereState::fogNoise},
    {"fogValley", &AtmosphereState::fogValley},
    {"cloudCover", &AtmosphereState::cloudCover},     {"cloudDensity", &AtmosphereState::cloudDensity},
    {"cloudBase", &AtmosphereState::cloudBase},       {"cloudThickness", &AtmosphereState::cloudThickness},
    {"cloudCumulus", &AtmosphereState::cloudCumulus}, {"cloudStratus", &AtmosphereState::cloudStratus},
    {"cloudCirrus", &AtmosphereState::cloudCirrus},   {"windDir", &AtmosphereState::windDir},
    {"windSpeed", &AtmosphereState::windSpeed},       {"windGust", &AtmosphereState::windGust},
    {"rain", &AtmosphereState::rain},                 {"snow", &AtmosphereState::snow},
    {"wetness", &AtmosphereState::wetness},           {"snowCover", &AtmosphereState::snowCover},
    {"storm", &AtmosphereState::storm},
    {"hail", &AtmosphereState::hail},                 {"hailCover", &AtmosphereState::hailCover},
    {"temperature", &AtmosphereState::temperature},   {"lapseRate", &AtmosphereState::lapseRate},
    {"humidity", &AtmosphereState::humidity},         {"snowLine", &AtmosphereState::snowLine},
    {"snowLineCover", &AtmosphereState::snowLineCover}, {"snowDepth", &AtmosphereState::snowDepth},
    {"treeSnow", &AtmosphereState::treeSnow}, {"driftX", &AtmosphereState::driftX}, {"driftZ", &AtmosphereState::driftZ},
    {"ice", &AtmosphereState::ice}, {"frost", &AtmosphereState::frost}, {"icicles", &AtmosphereState::icicles},
    {"seaIce", &AtmosphereState::seaIce}, {"seaIceOpen", &AtmosphereState::seaIceOpen},
    {"waterStage", &AtmosphereState::waterStage}, {"waterMark", &AtmosphereState::waterMark},
    {"seaRise", &AtmosphereState::seaRise}, {"seaMark", &AtmosphereState::seaMark},
    {"pressure", &AtmosphereState::pressure}, {"pressureTrend", &AtmosphereState::pressureTrend}, {"flowersShut", &AtmosphereState::flowersShut},
};
struct ColorField {
    const char* name;
    vec3 AtmosphereState::*member;
};
constexpr ColorField COLOR_FIELDS[] = {{"hazeTint", &AtmosphereState::hazeTint}, {"fogTint", &AtmosphereState::fogTint}};

float smooth01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Wind direction blends along the shorter arc.
float lerpAngle(float a, float b, float t) {
    float d = std::fmod(b - a + 540.0f, 360.0f) - 180.0f;
    return std::fmod(a + d * t + 360.0f, 360.0f);
}

} // namespace

float* atmosphereField(AtmosphereState& state, std::string_view name) {
    for (const auto& f : FLOAT_FIELDS)
        if (name == f.name) return &(state.*f.member);
    return nullptr;
}
std::vector<std::string> atmosphereFieldNames() {
    std::vector<std::string> names;
    for (const auto& f : FLOAT_FIELDS) names.emplace_back(f.name);
    return names;
}

AtmosphereState lerp(const AtmosphereState& a, const AtmosphereState& b, float t) {
    AtmosphereState r;
    for (const auto& f : FLOAT_FIELDS) r.*f.member = a.*f.member + (b.*f.member - a.*f.member) * t;
    for (const auto& f : COLOR_FIELDS) r.*f.member = a.*f.member + (b.*f.member - a.*f.member) * t;
    r.windDir = lerpAngle(a.windDir, b.windDir, t);
    return r;
}

void readAtmosphereState(const nlohmann::json& j, AtmosphereState& state) {
    for (const auto& [key, value] : j.items()) {
        if (key.starts_with("//") || key == "label" || key == "base") continue;
        bool found = false;
        for (const auto& f : FLOAT_FIELDS)
            if (key == f.name) {
                state.*f.member = value.get<float>();
                found = true;
            }
        for (const auto& f : COLOR_FIELDS)
            if (key == f.name) {
                state.*f.member = vec3(value.at(0).get<float>(), value.at(1).get<float>(), value.at(2).get<float>());
                found = true;
            }
        if (!found) throw std::runtime_error("Unknown atmosphere field: " + key);
    }
}

void WeatherController::load(const nlohmann::json& j) {
    transitionSeconds_ = j.value("transitionSeconds", transitionSeconds_);
    presets_.clear();
    const auto& ps = j.at("presets");
    // Presets may name a "base" preset they modify; without one they start from "clear" (or the defaults).
    auto build = [&](auto& self, const std::string& name, int depth) -> AtmosphereState {
        if (depth > 8) throw std::runtime_error("Weather preset base chain too deep: " + name);
        if (!ps.contains(name)) throw std::runtime_error("Unknown weather preset: " + name);
        const auto& p = ps.at(name);
        AtmosphereState s;
        if (p.contains("base")) s = self(self, p.at("base").get<std::string>(), depth + 1);
        else if (name != "clear" && ps.contains("clear")) s = self(self, "clear", depth + 1);
        readAtmosphereState(p, s);
        return s;
    };
    for (const auto& [name, p] : ps.items()) {
        if (name.starts_with("//")) continue;
        presets_.push_back({name, p.value("label", name), build(build, name, 0)});
    }
    if (presets_.empty()) throw std::runtime_error("weather.json: no presets");
    schedule_.clear();
    if (j.contains("daySchedule"))
        for (const auto& k : j.at("daySchedule"))
            schedule_.push_back({k.at("hour").get<float>(), presetIndex(k.at("preset").get<std::string>())});
    std::sort(schedule_.begin(), schedule_.end(), [](const Key& a, const Key& b) { return a.hour < b.hour; });
    preset_ = j.contains("default") ? presetIndex(j.at("default").get<std::string>()) : 0;
    if (schedule_.empty()) source_ = Source::Preset;
    initialized_ = false;
}

int WeatherController::presetIndex(const std::string& name) const {
    for (size_t i = 0; i < presets_.size(); ++i)
        if (presets_[i].name == name) return static_cast<int>(i);
    throw std::runtime_error("Unknown weather preset: " + name);
}

void WeatherController::usePreset(int index) {
    preset_ = std::clamp(index, 0, static_cast<int>(presets_.size()) - 1);
    source_ = Source::Preset;
}

AtmosphereState& WeatherController::manual() {
    if (source_ != Source::Manual) {
        manual_ = current_;
        source_ = Source::Manual;
    }
    return manual_;
}

void WeatherController::setTarget(const AtmosphereState& s) {
    manual_ = s;
    source_ = Source::Manual;
}

AtmosphereState WeatherController::desired(float hour) const {
    if (source_ == Source::Manual) return manual_;
    if (source_ == Source::Simulation && sim_ && sim_->loaded()) return sim_->state();
    if (source_ == Source::Preset || schedule_.empty()) return presets_[preset_].state;
    // The schedule is a closed loop over the day: blend smoothly between the surrounding keys.
    const size_t n = schedule_.size();
    size_t next = 0;
    while (next < n && schedule_[next].hour <= hour) ++next;
    const Key& b = schedule_[next % n];
    const Key& a = schedule_[(next + n - 1) % n];
    float span = b.hour - a.hour, into = hour - a.hour;
    if (span <= 0.0f) span += 24.0f;
    if (into < 0.0f) into += 24.0f;
    return lerp(presets_[a.preset].state, presets_[b.preset].state, smooth01(into / span));
}

void WeatherController::update(float dt, float hour) {
    // Day count: the hour wrapping forwards (or backwards, time command) changes the day.
    if (lastHour_ >= 0.0f) {
        if (hour < lastHour_ - 12.0f) ++day_;
        else if (hour > lastHour_ + 12.0f) day_ = std::max(day_ - 1, 0);
    }
    lastHour_ = hour;
    if (sim_ && sim_->loaded()) sim_->advance(gameTime(hour), groundAltitude_);
    if (!initialized_) return snap(hour);
    // Exponential approach: about 95 % of the way after `transitionSeconds`, from any state (preset switches,
    // schedule, manual edits all blend the same way).
    const float k = 1.0f - std::exp(-3.0f * dt / std::max(transitionSeconds_, 1e-3f));
    current_ = lerp(current_, desired(hour), k);
    updateLocal();
}

void WeatherController::setOrography(const Orography* o) {
    oro_ = o;
    if (sim_) sim_->setOrography(o);
}

void WeatherController::setHurricanes(Hurricanes* h) {
    hurricanes_ = h;
    if (sim_) sim_->setHurricanes(h);
}

void WeatherController::updateLocal() {
    local_ = current_;
    if (hurricanes_ && hurricanes_->forced() && source_ != Source::Simulation) {
        const double t = gameTime(std::max(lastHour_, 0.0f));
        hurricanes_->apply(local_, observer_, t);
        const float a = glm::radians(local_.windDir); // the sea rises with it at once (D-W55)
        local_.seaRise = std::max(local_.seaRise, hurricanes_->surge(observer_, vec2(std::sin(a), -std::cos(a)) * local_.windSpeed, hurricanes_->pressure(observer_, t, 1010.0f)));
    }
    if (const Orography* o = orography(); o && o->active()) Orography::apply(local_, o->liftAt(observer_), o->params);
    if (sand_) sand_->apply(local_);
}

void WeatherController::setObserver(dvec2 xz) {
    observer_ = xz;
    if (sim_) sim_->setObserver(xz);
}

FrontProfile WeatherController::frontProfile(float hour) {
    FrontProfile p;
    auto fill = [](FrontProfile::Sample& s, const AtmosphereState& a) {
        s.cover = std::clamp(a.cloudCover, 0.0f, 1.0f);
        s.density = std::clamp(a.cloudDensity, 0.0f, 1.0f);
        s.cumulus = std::max(a.cloudCumulus, 0.0f);
        s.stratus = std::max(a.cloudStratus, 0.0f);
        s.cirrus = std::max(a.cloudCirrus, 0.0f);
        s.rain = std::clamp(std::max(a.rain, a.snow), 0.0f, 1.0f);
    };
    FrontProfile::Sample local;
    fill(local, current_);
    p.samples.fill(local);
    if (frontTestKm_ > 0.0f) {
        for (int i = 0; i < FrontProfile::SIZE; ++i) {
            const float along = (i - (FrontProfile::SIZE - 1) * 0.5f) * p.step;
            const float k = std::clamp((-along - frontTestKm_ * 1000.0f) / 3000.0f, 0.0f, 1.0f); // 3 km edge
            FrontProfile::Sample& s = p.samples[i];
            s.cover += (1.0f - s.cover) * k;
            s.density += (0.95f - s.density) * k;
            s.cumulus += (0.6f - s.cumulus) * k;
            s.stratus += (1.0f - s.stratus) * k;
            s.rain += (0.8f - s.rain) * k;
        }
        if (sim_) p.axis = sim_->frontAxis();
        return p;
    }
    if (source_ != Source::Simulation || !sim_ || !sim_->loaded()) return p;
    // The simulation's weather at each sample, relative to the observer's: the blended current state stays exact
    // at the observer, the profile adds what differs up- and downstream.
    p.axis = sim_->frontAxis();
    const double t = gameTime(hour);
    const double shift0 = sim_->frontShiftHours(observer_);
    FrontProfile::Sample center;
    fill(center, sim_->airAt(t, shift0));
    for (int i = 0; i < FrontProfile::SIZE; ++i) {
        const double along = (i - (FrontProfile::SIZE - 1) * 0.5) * p.step;
        FrontProfile::Sample s;
        fill(s, sim_->airAt(t, shift0 + along / (static_cast<double>(sim_->frontSpeed()) * 3600.0)));
        FrontProfile::Sample& o = p.samples[i];
        o.cover = std::clamp(local.cover + s.cover - center.cover, 0.0f, 1.0f);
        o.density = std::clamp(local.density + s.density - center.density, 0.0f, 1.0f);
        o.cumulus = std::max(local.cumulus + s.cumulus - center.cumulus, 0.0f);
        o.stratus = std::max(local.stratus + s.stratus - center.stratus, 0.0f);
        o.cirrus = std::max(local.cirrus + s.cirrus - center.cirrus, 0.0f);
        o.rain = std::clamp(local.rain + s.rain - center.rain, 0.0f, 1.0f);
    }
    return p;
}

void WeatherController::snap(float hour) {
    lastHour_ = hour;
    if (sim_ && sim_->loaded()) sim_->advance(gameTime(hour), groundAltitude_);
    current_ = desired(hour);
    updateLocal();
    initialized_ = true;
}

std::string WeatherController::scheduleLabel(float hour) const {
    if (schedule_.empty()) return {};
    size_t next = 0;
    while (next < schedule_.size() && schedule_[next].hour <= hour) ++next;
    const Key& a = schedule_[(next + schedule_.size() - 1) % schedule_.size()];
    const Key& b = schedule_[next % schedule_.size()];
    return presets_[a.preset].label + " -> " + presets_[b.preset].label;
}

} // namespace vox
