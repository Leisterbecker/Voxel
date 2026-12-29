#pragma once
// Weather state: the single source for everything in the air (haze, fog, clouds, wind, precipitation, ground
// wetness and snow, storms). The renderer derives sky colors, sun and ambient light from it plus the time of day;
// nothing about weather is hard-wired in the renderer.
//
// Every field is a float (or a color), so two states blend linearly: transitions between presets, the time-of-day
// schedule and, later, the weather simulation (D10) all produce states by interpolation.
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <string>
#include <string_view>
#include <vector>

namespace vox {

struct AtmosphereState {
    // Haze (aerosols): aerial perspective near the ground, also thickens the sky's Mie scattering.
    float hazeDensity = 0.0002f; // extinction per meter at the region's ground (climate datum, D-W24)
    float hazeFalloff = 0.012f;  // 1/m: density decays with altitude
    vec3 hazeTint{1.0f};
    // Ground fog: constant up to `fogTop` above the valley floor around the camera, exponential decay above.
    float fogDensity = 0.0f; // extinction per meter inside the fog
    float fogTop = 15.0f;    // meters above the valley floor
    float fogFalloff = 0.15f; // 1/m above the top
    float fogNoise = 0.5f;   // patchiness 0..1
    float fogValley = 0.3f;  // 0..1: how far fog has filled the valleys (D-W24); flat country keeps fogTop
    vec3 fogTint{1.0f};
    // Clouds: one layer; the type weights blend puffy cumulus, flat stratus and thin, high cirrus.
    float cloudCover = 0.35f;   // 0..1
    float cloudDensity = 0.8f;  // opacity of covered areas 0..1
    float cloudBase = 1400.0f;  // meters above sea level
    float cloudThickness = 900.0f;
    float cloudCumulus = 1.0f;
    float cloudStratus = 0.0f;
    float cloudCirrus = 0.3f;
    // Wind: direction it blows towards (degrees, 0 = north (-z), 90 = east (+x)), speed in m/s, gustiness 0..1.
    float windDir = 70.0f;
    float windSpeed = 4.0f;
    float windGust = 0.3f;
    // Precipitation intensities 0..1 (separate so that rain can turn into snow smoothly).
    float rain = 0.0f;
    float snow = 0.0f;
    // Ground: wetness and snow cover 0..1.
    float wetness = 0.0f;
    float snowCover = 0.0f;
    // Thunderstorm: lightning frequency 0..1.
    float storm = 0.0f;
    // Hail (D-W35): intensity in the air 0..1 and stones lying on open ground 0..1.
    float hail = 0.0f;
    float hailCover = 0.0f;
    // Climate (D-W9): air temperature at sea level (°C), its drop with altitude (°C per m; the planet map's 6.5 °C per km, D-W19), relative
    // humidity 0..1, and the altitude (m) above which the ground keeps snow (freezing level
    // of the last days; very high = none).
    float temperature = 15.0f;
    float lapseRate = 0.0065f;
    float humidity = 0.6f;
    float snowLine = 10000.0f;
    float snowLineCover = 0.0f;
    float treeSnow = 0.0f; // snow on the branches 0..1 (D-W49): comes with snowfall, goes with wind, sun and thaw
    float driftX = 0.0f, driftZ = 0.0f; // wind that carried the snow (D-W48, world/SnowDrift.hpp): direction it blew to, length 0..1
    float snowDepth = 0.0f; // m of snow on open ground (D-W10: tracks, sinking in) // snow cover 0..1 above the snow line (precipitation fell as snow up there)
    float ice = 0.0f;       // m of ice on still water (D-W25); the simulation knows it per altitude (FrostProfile)
    float frost = 0.0f;     // hoarfrost 0..1
    float icicles = 0.0f;   // icicles 0..1 of their full length (D-W26)
    float seaIce = 0.0f;     // m of ice on the sea around (D-W45, world/SeaIce.hpp)
    float waterStage = 0.0f; // m the rivers stand above (rain, thaw) or below (drought) their normal level (D-W51, world/WaterStage.hpp)
    float waterMark = 0.0f;  // m the last flood reached; its silt lies there until rain and grass have taken it
    float seaRise = 0.0f;    // m a storm has raised the sea at the coast (storm surge, D-W55)
    float seaMark = 0.0f;    // m the last storm surge reached; its sand lies there for some days
    // Signs of the weather to come (D-W53, world/WeatherForecast.hpp): air pressure at sea level (hPa), its change in three hours, and
    // how far the flowers of the meadows have closed (at night, before rain).
    float pressure = 1013.0f, pressureTrend = 0.0f, flowersShut = 0.0f;
    float seaIceOpen = 0.0f; // 0 = closed sheet .. 1 = open water between the last floes
};

AtmosphereState lerp(const AtmosphereState& a, const AtmosphereState& b, float t);
// Overwrites the fields present in `j` (others keep their value); unknown keys throw with the key's name.
void readAtmosphereState(const nlohmann::json& j, AtmosphereState& state);
// Float fields of the state by their JSON name (console variables `weather.<name>`); nullptr if unknown.
float* atmosphereField(AtmosphereState& state, std::string_view name);
std::vector<std::string> atmosphereFieldNames();

struct WeatherPreset {
    std::string name;  // identifier used in JSON and on the command line
    std::string label; // shown in the UI
    AtmosphereState state;
};

// Clouds along the axis the fronts travel on, around the observer (D-W13): the weather that is coming (upstream,
// negative offsets) and the weather that has passed. Constant unless the weather simulation drives the state.
struct FrontProfile {
    static constexpr int SIZE = 64;
    struct Sample {
        float cover = 0.0f, density = 0.0f, cumulus = 1.0f, stratus = 0.0f, cirrus = 0.0f, rain = 0.0f;
    };
    vec2 axis{0.0f, -1.0f}; // unit (x, z): the direction the fronts move to
    float step = 1000.0f;   // m between samples; sample i lies (i - (SIZE - 1) / 2) * step along the axis
    std::array<Sample, SIZE> samples{};
};

// Chooses the current atmosphere state and blends smoothly towards it. Sources by priority: a manually edited
// state (debug UI), a fixed preset (debug UI, --weather), the time-of-day schedule from assets/weather.json.
// Later a weather simulation sets the target via setTarget().
class WeatherSim;
class Orography;
class SandStorm;
class Hurricanes;

class WeatherController {
public:
    enum class Source { Schedule, Preset, Manual, Simulation };

    void load(const nlohmann::json& weatherJson);
    // Advances the blend; `hour` drives the schedule and, with the day count kept here, the simulation.
    void update(float dt, float hour);
    // Weather simulation (D-W9), owned by the caller; Source::Simulation uses it.
    void setSimulation(WeatherSim* sim) { sim_ = sim; }
    WeatherSim* simulation() const { return sim_; }
    // Terrain effects on the weather (D-W23): state() then holds at the observer (windward, lee); base() is the
    // weather of the region without them. Off while the weather is edited by hand.
    void setOrography(const Orography* o);
    const Orography* orography() const { return source_ == Source::Manual ? nullptr : oro_; }
    const AtmosphereState& base() const { return current_; }
    // The gale of a sandstorm at the observer (D-W42), on top of the weather from any source.
    void setSandStorm(const SandStorm* s) { sand_ = s; }
    // Hurricanes (D-W54): the simulation applies them itself, here for weather from any other source (tests).
    void setHurricanes(Hurricanes* h);
    Hurricanes* hurricanes() const { return hurricanes_; }
    void useSimulation() { if (sim_) source_ = Source::Simulation; }
    void setGroundAltitude(float meters) { groundAltitude_ = meters; }
    // Observer position (world xz, m): with the simulation, fronts reach it later the further downstream it is.
    void setObserver(dvec2 xz);
    // Clouds and rain along the front axis around the observer (D-W13).
    FrontProfile frontProfile(float hour);
    // Test (console `front test <km>`): an overcast rain front `km` upstream of the observer, sharp edge; 0 = off.
    void setFrontTest(float km) { frontTestKm_ = km; }
    int day() const { return day_; }
    void setDay(int day) { day_ = day; }
    double gameTime(float hour) const { return day_ * 24.0 + hour; }
    // Jumps to the target without blending (screenshots, start-up).
    void snap(float hour);

    const AtmosphereState& state() const { return local_; }
    const std::vector<WeatherPreset>& presets() const { return presets_; }
    int presetIndex(const std::string& name) const; // throws with the name if unknown

    Source source() const { return source_; }
    void useSchedule() { source_ = Source::Schedule; }
    void usePreset(int index);
    int activePreset() const { return preset_; }
    // Manual state, initialized from the current one when first requested; edits apply with blending.
    AtmosphereState& manual();
    void setTarget(const AtmosphereState& s); // external driver (weather simulation)
    float transitionSeconds() const { return transitionSeconds_; }
    // Schedule entry active at `hour` (for display).
    std::string scheduleLabel(float hour) const;

private:
    AtmosphereState desired(float hour) const;

    std::vector<WeatherPreset> presets_;
    struct Key {
        float hour;
        int preset;
    };
    std::vector<Key> schedule_;
    float transitionSeconds_ = 20.0f;
    Source source_ = Source::Schedule;
    int preset_ = 0;
    AtmosphereState manual_;
    AtmosphereState current_, local_; // the region's weather, at the observer with the terrain's effects
    const Orography* oro_ = nullptr;
    const SandStorm* sand_ = nullptr;
    Hurricanes* hurricanes_ = nullptr;
    void updateLocal();
    bool initialized_ = false;
    WeatherSim* sim_ = nullptr;
    float groundAltitude_ = 0.0f;
    dvec2 observer_{0.0};
    float frontTestKm_ = 0.0f;
    int day_ = 0;
    float lastHour_ = -1.0f;
};

} // namespace vox
