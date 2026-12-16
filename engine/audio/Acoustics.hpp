#pragma once
// Acoustics from the voxel world: ray queries that skip empty chunks and bricks, the listener's room probe
// (enclosure, sky, room size, absorption -> reverb) and occlusion between listener and source.
// Runs on the main thread (World's chunk map is not thread-safe); the work is spread over frames.
#include "audio/AudioTypes.hpp"
#include "world/Chunk.hpp"

#include <vector>

namespace vox {
class World;
class MaterialRegistry;
} // namespace vox

namespace vox::audio {

class SoundBank;

struct AcousticsSettings {
    int probeRays = 48;        // directions per full probe
    int raysPerUpdate = 12;    // spread over updates
    float probeRange = 60.0f;  // meters
    float smoothing = 0.35f;   // seconds, time constant of the parameter smoothing
    float maxOcclusionDb = 30.0f; // cap: sound bends around obstacles (crude diffraction)
};

class Acoustics {
public:
    Acoustics(const SoundBank& bank, const MaterialRegistry& materials, float voxelSize, const AcousticsSettings& s);

    struct Hit {
        bool hit = false;
        double distance = 0.0; // voxels
        MaterialId material = AIR;
        ivec3 normal{0};       // face normal of the hit voxel (points back towards the origin)
        i64vec3 voxel{0};
        float foliage = 0.0f;  // meters of plant voxels passed before the hit
    };
    // First solid or liquid voxel along the ray (plants are passed and counted). Origin/dir in level-0 voxels.
    Hit cast(const World& world, dvec3 origin, dvec3 dir, double maxVoxels) const;
    // Sound transmission loss in dB along the straight line a -> b (both level-0 voxels).
    float transmissionDb(const World& world, dvec3 a, dvec3 b) const;

    // Advances the room probe around `listener` and smooths the result.
    void probe(const World& world, dvec3 listener, float dt);
    const AcousticState& state() const { return state_; }
    const AcousticsSettings& settings() const { return s_; }

    // Low-pass and gain for an occlusion loss in dB (after the diffraction cap).
    static void occlusionToFilter(float lossDb, float maxDb, float& gain, float& lowpassHz);

private:
    template <typename Visit>
    void walk(const World& world, dvec3 origin, dvec3 dir, double maxT, bool skipAirOnly, Visit&& visit) const;

    struct RayResult {
        bool hit = false;
        float distance = 0.0f; // meters
        float absorption = 1.0f;
        bool foliage = false;
    };
    const SoundBank& bank_;
    const MaterialRegistry& materials_;
    float voxelSize_;
    AcousticsSettings s_;
    std::vector<vec3> directions_;
    std::vector<RayResult> results_;
    int next_ = 0;
    int cycle_ = 0;
    bool haveTarget_ = false;
    AcousticState target_, state_;
};

} // namespace vox::audio
