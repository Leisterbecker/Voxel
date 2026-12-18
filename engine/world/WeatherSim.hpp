#pragma once
// Weather simulation (D-W9): seasons, weather regimes (fronts, high pressure, fog spells) and the ground's memory
// of them (wetness, snow cover, freezing level). Produces the AtmosphereState that WeatherController blends towards
// when its source is the simulation.
//
// Time is game time: hours since day 0 (day * 24 + hour). The regime timeline is a pure function of the seed and
// the time (generated lazily from day 0), so the same moment always has the same weather. Only the ground state
// is integrated; after a jump in time (time command, start) it is spun up over the preceding days, so it does not
// depend on how one got there either.
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

namespace vox {

class WeatherSim {
public:
    // `simulation` section of assets/weather.json; presets come from the controller (by name).
    void load(const nlohmann::json& simJson, const std::vector<WeatherPreset>& presets);
    bool loaded() const { return !regimes_.empty(); }

    // Advances to `timeHours`; `groundAltitude` (m) is where the ground state is evaluated (valley floor).
    void advance(double timeHours, float groundAltitude);
    const AtmosphereState& state() const { return state_; }

    // For display and tests.
    struct Info {
        std::string regime, nextRegime, season;
        double regimeEnds = 0.0; // hours
        int dayOfYear = 0, daysPerYear = 0;
        float temperature = 0.0f; // °C at the ground altitude
    };
    Info info() const;
    double time() const { return time_; }

private:
    struct Regime {
        std::string name, label;
        int preset = 0;
        float weights[4] = {1, 1, 1, 1}; // winter, spring, summer, autumn
        float minHours = 6.0f, maxHours = 24.0f;
        float tempOffset = 0.0f;   // °C
        float humidity = 0.6f;
        float showers = 0.0f;      // 0..1: precipitation comes and goes
        float minTemp = -1e9f, maxTemp = 1e9f; // allowed season mean temperature (°C, sea level)
    };
    struct Segment {
        double start, end;
        int regime;
        u32 seed;
    };

    const Segment& segmentAt(double t);
    float seasonWeight(const Regime& r, double t) const;
    float yearPhase(double t) const; // 0 = midwinter
    // Weather at time t without the ground state (pure).
    AtmosphereState air(double t);
    void stepGround(double t, double dtHours, float groundAltitude);

    std::vector<WeatherPreset> presets_;
    std::vector<Regime> regimes_;
    std::vector<Segment> segments_;
    int mistPreset_ = -1;
    u32 seed_ = 1;
    float daysPerYear_ = 40.0f;
    float meanTemp_ = 9.0f, seasonAmp_ = 10.0f, dailyAmp_ = 5.0f, lapse_ = 0.03f;
    float transitionHours_ = 3.0f;
    float wetRate_ = 2.0f, dryRate_ = 0.12f, snowRate_ = 0.3f, meltRate_ = 0.04f, snowLineWidth_ = 30.0f;
    float memoryHours_ = 36.0f;
    float snowDepthRate_ = 0.03f, settleHours_ = 120.0f, meltDepthRate_ = 0.004f; // m/h, h, m/(°C h)

    double time_ = -1e9;
    float groundAltitude_ = 0.0f;
    float depth_ = 0.0f;    // snow depth on the valley floor (m)
    float highSnow_ = 0.0f; // snow above the freezing level: any precipitation there is snow
    float wet_ = 0.0f, snow_ = 0.0f, tAvg_ = 9.0f; // ground wetness, snow cover, multi-day mean temperature (sea level)
    AtmosphereState state_;
};

} // namespace vox
