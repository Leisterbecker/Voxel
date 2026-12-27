#pragma once
// Shared audio types: buses, the environment state other systems publish, and the acoustic state the audio
// system derives from the voxel world. See docs/SOUND.md for the design rule: a sound only plays if its cause
// exists in the simulation.
#include "core/Types.hpp"

#include <string>

namespace vox::audio {

enum class Bus : u8 { Sfx, Ambience, Music, Ui, Count };
constexpr int BUS_COUNT = static_cast<int>(Bus::Count);
const char* busName(Bus b);
Bus busFromName(const std::string& name); // throws on unknown names

using EventId = u32;
constexpr EventId NO_EVENT = 0xFFFFFFFFu;

// State of the environment as published by the simulation. Everything that does not exist yet stays at its
// neutral value, so no sound can be caused by it: windSpeed 0 = no wind, no waves; precipitation 0 = no rain.
// A future weather system fills this in (see EnvironmentProvider).
struct EnvironmentState {
    float hour = 12.0f;          // time of day 0..24 (exists: Game)
    float windSpeed = 0.0f;      // m/s at 10 m height (no weather system yet)
    vec3 windDirection{1, 0, 0}; // direction the wind blows to (normalized, horizontal)
    // Local wind at the queried position (wind field with travelling gusts, D-W7), m/s, horizontal. Only valid with
    // `hasLocalWind`; otherwise consumers derive gusts themselves from windSpeed and gustiness.
    vec3 localWind{0.0f};
    bool hasLocalWind = false;
    float gustiness = 0.0f;      // 0..1
    float precipitation = 0.0f;  // 0..1 (rain or snow)
    bool snow = false;           // precipitation falls as snow
    float hail = 0.0f;           // 0..1 hail stones falling (D-W35); heard per surface (D-S8)
    float thunder = 0.0f;        // 0..1 storm activity
    float fog = 0.0f;            // 0..1, adds air absorption
    float temperature = 15.0f;   // °C, local (affects e.g. insects)
    float wetness = 0.0f;        // 0..1 wet ground (footsteps under the open sky, D-W5)
    float snowCover = 0.0f;      // 0..1 snow on the ground (footsteps, muffled world: absorbing ground, D-S8)
    float snowDepth = 0.0f;      // m of snow on open ground (D-W10)
    float hailCover = 0.0f;      // 0..1 hail stones lying on open ground (D-W35): footsteps crunch
    // Loose, dry snow the wind can carry (0..1, D-W34: depth and cold as for the blowing snow in the image) and the wind
    // (m/s incl. gusts) at which it starts to drift and drifts fully.
    float snowLoose = 0.0f;
    vec2 snowDriftWind{8.0f, 15.0f};
    // Lightning strikes so far (a counter: thunder follows each new strike) and the latest strike's place.
    u32 lightningCount = 0;
    float lightningDistance = 3000.0f; // meters from the listener
    vec3 lightningDirection{0, 0, -1}; // horizontal, from the listener towards the strike (D-W6)
    // An avalanche (D-W50): loudness of its roar 0..1 and where its front is; slabs broken so far (a counter) and the last place.
    float avalanche = 0.0f;
    u32 avalancheCracks = 0;
    dvec3 avalancheFront{0.0}, avalancheStart{0.0}; // level-0 voxels
};

// Anything that knows the weather implements this; until then a neutral default is used.
class EnvironmentProvider {
public:
    virtual ~EnvironmentProvider() = default;
    virtual EnvironmentState environmentAt(dvec3 position, double time) const = 0;
};

// Result of the listener's acoustic probe (rays into the voxel world), smoothed over time.
struct AcousticState {
    float enclosure = 0.0f;   // share of probe rays that hit something within range (0 open .. 1 closed room)
    float skyOpen = 1.0f;     // share of upward rays that reached the sky
    float meanDistance = 0.f; // mean distance of hits in meters (room size proxy)
    float absorption = 0.5f;  // mean absorption of the surfaces hit
    float reverbTime = 0.3f;  // estimated RT60 in seconds
    float reverbWet = 0.0f;   // send level into the reverb
    float reverbSize = 0.5f;  // 0..1 normalized room size for the reverb delay lines
    float damping = 0.5f;     // high-frequency damping of the reverb tail
    float snow = 0.0f;        // share of probe hits on snow-covered ground (D-S8)
    bool underwater = false;  // the listener's head is in a liquid: everything muffled
    const char* label = "offen";
};

} // namespace vox::audio
