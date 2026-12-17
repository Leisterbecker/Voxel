#pragma once
// Interfaces for the causes of sound.
//
// Rule (docs/SOUND.md): a sound only plays if its cause exists in the simulation. There are two ways a cause
// makes itself heard:
//   * Entities (animals, NPCs, projectiles, later also the player's tools) carry a `SoundEmitter` component.
//     The audio system plays it at the entity's position; the owning system decides when it sounds
//     (an owl calls because the owl entity's behavior says so, not because it is night in a forest).
//   * World-state causes without entities (flowing water, cave drips; later wind, rain, waves) are
//     `SoundCauseProvider`s. They inspect the world/environment around the listener each update and keep a
//     small set of ambient sources alive or fire one-shots.
#include "audio/AudioTypes.hpp"

#include <string>
#include <vector>

namespace vox {
class World;
class MaterialRegistry;
class WorldGenerator;
class JobSystem;
} // namespace vox

namespace vox::audio {

class AudioSystem;
class Acoustics;

// ECS component: an entity that makes a sound. Position in level-0 voxels (the owning system keeps it in sync
// with its transform each frame). For one-shots, set `trigger` and the audio system clears it after playing.
struct SoundEmitter {
    EventId event = NO_EVENT;
    dvec3 position{0};
    float gain = 1.0f, pitch = 1.0f;
    bool loop = false;    // continuous sound while the component exists and `active` is set
    bool active = true;   // loops only
    bool trigger = false; // one-shots: play once, then reset by the audio system
    u32 source = 0;       // internal: ambient source handle of a loop (0 = none)
};

// What a provider gets to look at each update. All pointers stay valid during the call.
struct CauseContext {
    const World* world = nullptr;
    const MaterialRegistry* materials = nullptr;
    const WorldGenerator* generator = nullptr;
    JobSystem* jobs = nullptr; // for analysis that only needs the (thread-safe) generator
    const EnvironmentState* environment = nullptr;          // at the listener
    const EnvironmentProvider* environmentAt = nullptr;     // query at other places (local wind), may be null
    const AcousticState* acoustics = nullptr;
    Acoustics* rays = nullptr; // voxel ray queries (main thread)
    dvec3 listener{0};         // level-0 voxels (eye)
    float voxelSize = 0.1f;
    double time = 0.0;
    float dt = 0.0f;
};

class SoundCauseProvider {
public:
    virtual ~SoundCauseProvider() = default;
    virtual const char* name() const = 0;
    virtual void update(const CauseContext& ctx, AudioSystem& audio) = 0;
    // Short status line for the debug UI and test logs.
    virtual std::string status() const { return {}; }
};

} // namespace vox::audio
