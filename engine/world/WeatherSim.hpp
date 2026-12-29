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
#include "world/Frost.hpp"
#include "world/Phenology.hpp"
#include "world/WeatherForecast.hpp"

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <string>
#include <vector>

namespace vox {

class Hurricanes;
class Orography;

class WeatherSim {
public:
    // `simulation` section of assets/weather.json; presets come from the controller (by name).
    void load(const nlohmann::json& simJson, const std::vector<WeatherPreset>& presets);
    bool loaded() const { return !regimes_.empty(); }

    // Climate at the observer (D-W19, planet-klima.md C): mean and half annual range of the temperature (deg C) at the
    // altitude the simulation's heights refer to (its datum), precipitation (mm per year) and latitude (degrees).
    // Defaults come from weather.json (climate); the game sets the planet map's climate at the player.
    struct LocalClimate {
        float meanTemp = 9.0f, seasonAmp = 10.0f, precipitation = 800.0f;
        double latitude = 50.0;
        float continentality = 0.5f; // 0 maritime .. 1 deep inland: days and nights differ more inland (D-W30)
        float monsoon = 0.0f;        // 0..1 (world/Monsoon.hpp)
        float elevation = 0.0f;      // m of the datum above the sea (sea ice, D-W45)
        bool operator==(const LocalClimate&) const = default;
    };
    // A different climate rebuilds the regime timeline (weights by local temperature and precipitation) and spins
    // the ground state up again at the next advance, as after a jump in time.
    void setClimate(const LocalClimate& c);
    // Climate `distance` m west, east, north and south of `at` (world xz, m): shows where the ice on the sea ends (D-W45).
    void setSeaAround(dvec2 at, const std::array<LocalClimate, 4>& around, float distance);
    const LocalClimate& climate() const { return climate_; }
    const LocalClimate& defaultClimate() const { return defaultClimate_; }
    // Distance (m) the observer may move before the game samples the climate again.
    double climateUpdateMeters() const { return climateUpdateMeters_; }

    // Advances to `timeHours`; `groundAltitude` (m) is where the ground state is evaluated (valley floor).
    void advance(double timeHours, float groundAltitude);

    // Fronts (D-W13): the weather regimes travel across the map with the prevailing flow, so a place downstream
    // gets the same weather later. Shift (hours) of the regime timeline at world xz (m); day and season are local.
    double frontShiftHours(dvec2 xz) const;
    void setObserver(dvec2 xz) { observer_ = xz; }
    // Terrain effects (D-W23) on what reaches the ground at the observer: rain, snow, warmth; state() stays without.
    void setOrography(const Orography* o) { oro_ = o; }
    // Hurricanes (D-W54), on top of the regimes; owned by the caller.
    void setHurricanes(Hurricanes* h) { hurricanes_ = h; }
    Hurricanes* hurricanes() const { return hurricanes_; }
    // Weather in the air (no ground state) at time t with the regime timeline shifted by `shiftHours`.
    AtmosphereState airAt(double t, double shiftHours) { return air(t, shiftHours); }
    float yearPhase(double t) const; // calendar: 0 = northern midwinter, 0.5 northern midsummer (game time in hours)
    float seasonPhase(double t) const;
    // Rainy season (D-W30): rain of the season relative to the annual mean (1 = evenly spread), and 0..1 how far the
    // summer monsoon has set in.
    float rainSeason(double t) const;
    float monsoonAt(double t) const;
    float seasonMean(double t) const { return seasonTemperature(t); } // deg C at the datum, without weather and time of day
    float dailyAmplitude(double t) const; // half the difference between day and night under a clear sky (deg C)
    int daysPerYear() const { return static_cast<int>(daysPerYear_); } // local season: 0 = midwinter; half a year after the calendar south of the equator
    vec2 frontAxis() const;                    // unit vector (x, z) the fronts move along
    float frontSpeed() const { return frontSpeed_; } // m/s
    const AtmosphereState& state() const { return state_; }
    float gustAt(double t) { const AtmosphereState a = airHere(t); return a.windSpeed * (1.0f + a.windGust); } // m/s at the observer (D-W58)

    // Vegetation over the year (D-W17) at `altitude` (m): climate of the season plus the drought memory.
    // Climate of the place (D-W20): mean and annual range from setClimate, season half a year later in the south.
    Phenology phenology(double t, float altitude) const { return phenologyAt(pheno_, seasonPhase(t), altitude, drought_); }
    PhenologyProfile phenologyProfile(double t) const { return vox::phenologyProfile(pheno_, seasonPhase(t), drought_); }
    const PhenologyParams& phenologyParams() const { return pheno_; }
    float drought() const { return drought_; }
    float riverFlow() const { return 0.35f * (quick_ + slow_) + 0.3f * springs_; } // D-W51: 1 = the usual flow of this climate
    // Ice and hoarfrost in the altitude bands (D-W25), altitudes relative to the climate's datum.
    const FrostProfile& frostProfile() const { return frost_; }
    const SeaIceState& seaIce() const { return sea_; }
    const SeaIceParams& seaIceParams() const { return seaParams_; }

    // What comes (D-W53): pressure at sea level (hPa) and the coming day at the observer, made anew every quarter of an hour.
    float pressureAt(double t);
    WeatherOutlook outlook() const { return outlook_.later(time_); }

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
        int front = 0; // how this regime arrives (D-W18): 0 plain transition, 1 warm front, 2 cold front
        // Weight factor (P / referencePrecipitation)^wet (D-W19): > 0 more frequent in wet climates, < 0 in dry ones.
        float wet = 0.0f;
        bool monsoon = false; // only while the summer monsoon blows (D-W30)
    };
    struct Segment {
        double start, end;
        int regime;
        u32 seed;
    };

    const Segment& segmentAt(double t);
    float seasonWeight(const Regime& r, double t) const;
    // Weather at time t without the ground state (pure); regimes at t - shiftHours, day and season at t.
    AtmosphereState air(double t, double shiftHours);
    void updateOutlook(double t);
    float flowersShut(double t) const; // 0 open .. 1 closed: at night and before rain
    AtmosphereState airHere(double t); // at the observer, with a hurricane
    void stepGround(double t, double dtHours, float groundAltitude);
    void stepFrost(double t, float dt, const AtmosphereState& a);
    vec2 sunHours(double t) const; // sunrise and sunset (hour of the day) at the place and season

    std::vector<WeatherPreset> presets_;
    std::vector<Regime> regimes_;
    std::vector<Segment> segments_;
    int mistPreset_ = -1;
    u32 seed_ = 1;
    float daysPerYear_ = 40.0f;
    LocalClimate climate_, defaultClimate_;
    float dailyAmp_ = 5.0f, lapse_ = 0.0065f;
    float referencePrecip_ = 800.0f;           // mm per year: regimes keep their weights (D-W19)
    // Tropics (D-W19): below tropicsTo_ degrees every season weighs like summer (blend from tropicsFrom_);
    // tropicalRainSeason_ of the rain of the dry season falls in the rainy season instead (D-W30).
    float tropicsFrom_ = 30.0f, tropicsTo_ = 18.0f, tropicalRainSeason_ = 0.8f;
    // Rainy season as year phase (0.5 = local midsummer): onset, full, fading, over; no dry season at the equator.
    float rainOnset_ = 0.40f, rainFull_ = 0.46f, rainFade_ = 0.68f, rainEnd_ = 0.78f, equatorial_ = 4.0f;
    float monsoonWind_ = 45.0f, preMonsoonHeat_ = 3.0f; // deg (as windDir, mirrored in the south), deg C
    // Daily range (D-W30): factors for sea air and deep inland, per halving of the rain, and the upper limit (deg C).
    float dailySea_ = 0.6f, dailyInland_ = 0.92f, dailyDry_ = 0.32f, dailyMax_ = 11.0f;
    float convectionFrom_ = 13.0f, convectionTo_ = 22.0f; // season temperature: showers follow the day (D-W30)
    float rainWindow(double t) const;
    float seasonTemperature(double t) const;
    double climateUpdateMeters_ = 20000.0;
    float transitionHours_ = 3.0f;
    float wetRate_ = 2.0f, dryRate_ = 0.12f, snowRate_ = 0.3f, meltRate_ = 0.04f, snowLineWidth_ = 150.0f;
    float memoryHours_ = 36.0f;
    float frontDir_ = 90.0f, frontSpeed_ = 8.0f; // direction the fronts move to (as windDir), m/s
    // Front types (D-W18): a cold front passes in coldHours behind a wall of towering clouds (wallHours wide, with a
    // squall line); a warm front announces itself leadHours ahead with cirrus, then a thickening sheet.
    float coldHours_ = 0.8f, wallHours_ = 0.7f, warmLeadHours_ = 10.0f;
    dvec2 observer_{0.0};
    const Orography* oro_ = nullptr;
    Hurricanes* hurricanes_ = nullptr;
    AtmosphereState atObserver(AtmosphereState s) const; // with the terrain's effects
    float snowDepthRate_ = 0.03f, settleHours_ = 120.0f, meltDepthRate_ = 0.004f; // m/h, h, m/(°C h)
    PhenologyParams pheno_;
    float droughtHours_ = 96.0f; // memory of dry, warm weather (browns the grass, D-W17)

    double time_ = -1e9;
    float groundAltitude_ = 0.0f;
    float depth_ = 0.0f;    // snow depth on the valley floor (m)
    float treeSnow_ = 0.0f;  // on the branches (D-W49), 0..1
    vec2 treeWind_{6.0f, 14.0f}; // m/s with gusts: branches begin to shake it off, do so within `treeHours_`
    float treeFull_ = 0.06f, treeHours_ = 5.0f; // fresh snow (m) that loads them fully
    vec2 drift_{0.0f};      // wind that shaped it (D-W48), length 0..1
    vec2 driftWind_{4.5f, 11.0f}; // m/s with gusts: loose snow begins to move, all of it
    float driftHours_ = 5.0f, driftBury_ = 0.12f; // time to shape it, calm fresh snow (m) that buries the shapes
    // Rivers (D-W51): two stores fed by rain and melt water, one runs off within hours, one within days; the springs run dry in a drought. 1 = as usual here.
    float surgeTo(const AtmosphereState& a, double t);       // m, the sea in this wind if it lasted (D-W55)
    float seaRise_ = 0.0f, seaMark_ = 0.0f;
    float quick_ = 1.0f, slow_ = 1.0f, springs_ = 1.0f, mark_ = 0.0f, usualWater_ = -1.0f; // usual: rain and snow per hour, mean of the year (< 0: to be found)
    float quickHours_ = 9.0f, slowHours_ = 80.0f, springHours_ = 60.0f, markDays_ = 4.0f;
    vec2 floodFlow_{1.6f, 4.5f}, lowFlow_{0.36f, 0.05f}; // flow at which a flood begins and is highest; low water begins and is lowest
    float usualWater();
    float stageOf(float flow) const;
    void stepRivers(float dt, const AtmosphereState& a, float melt);
    float highSnow_ = 0.0f; // snow above the freezing level: any precipitation there is snow
    float drought_ = 0.0f; // 0..1: dry, warm days lately
    // Ice (D-W25): grows with the square root of the frost sum once the water has cooled down, melts linearly. A game
    // day counts as iceDays_ days, since the short game winter would otherwise never close a lake.
    FrostProfile frost_;
    float water_[FrostProfile::SIZE] = {}; // water temperature (°C) before it freezes
    float iceGrowth_ = 0.025f, iceMelt_ = 0.008f, iceDays_ = 4.0f; // m per sqrt(°C day), m per °C day
    float waterLagHours_ = 24.0f, frostHours_ = 5.0f, icicleHours_ = 20.0f;
    SeaIceParams seaParams_;
    SeaIceState sea_;
    dvec2 seaAt_{0.0};
    std::array<LocalClimate, 4> seaAround_{};
    float seaDistance_ = 0.0f; // 0 = the same everywhere
    float seaDays(double hours) const { return static_cast<float>(hours / 24.0 * 365.0) / daysPerYear_; } // real days, by the season
    SeaIceState seaSeason(const LocalClimate& c, double t) const;
    void updateSeaField(double t);
    vec2 hailGate_{0.78f, 0.9f};  // noise 0..1: hail begins, full
    float hailHours_ = 0.6f, hailRate_ = 5.0f, hailMelt_ = 0.06f; // length of a burst, cover per hour, loss per °C and hour
    float hailCover_ = 0.0f;
    float wet_ = 0.0f, snow_ = 0.0f, tAvg_ = 9.0f; // ground wetness, snow cover, multi-day mean temperature (sea level)
    WeatherOutlook outlook_;
    double outlookShift_ = 0.0;
    vec2 lullHours_{1.4f, 0.5f};     // before a cold front: the wind drops, is calm
    float lullCalm_ = 0.65f, clearAir_ = 0.5f; // share of the wind it takes, of the haze that goes before rain
    vec2 clearHours_{9.0f, 2.5f};    // before rain: the air clears, is clearest
    vec2 shutHours_{3.0f, 1.0f};     // flowers begin to close, are closed
    AtmosphereState state_;
};

} // namespace vox
