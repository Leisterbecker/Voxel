#pragma once
// Audio system: owns the engine, the sound bank, the acoustics and the cause providers, and turns sound sources
// into voices.
//
// Sources are positional sounds in the world (level-0 voxel coordinates): one-shots (a footstep, a drip) and
// loops (a stretch of river). Every update each source gets an audibility estimate (event gain, distance,
// occlusion); the most audible ones get real voices, the rest stay virtual (loops keep their phase and come back
// when audible). Occlusion rays are spread over frames.
#include "audio/Acoustics.hpp"
#include "audio/AudioEngine.hpp"
#include "audio/SoundBank.hpp"
#include "audio/SoundCauses.hpp"

#include <entt/entity/fwd.hpp>
#include <nlohmann/json_fwd.hpp>

#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vox {
class JobSystem;
}

namespace vox::audio {

struct AudioSettings {
    bool enabled = true;
    float master = 0.8f;
    float bus[BUS_COUNT] = {1.0f, 0.8f, 0.6f, 0.8f};
    int voices = 48;
    int occlusionRaysPerUpdate = 6;
    float minAudibility = 0.0015f; // below this a source stays virtual (≈ -56 dB)
    // Binaural rendering for headphones (D-S7): "auto" (on when the output device looks like headphones), "on", "off".
    std::string hrtf = "auto";
    std::string hrtfFile = "sounds/hrtf/sadie_ku100.hrtf"; // relative to assets/
    AcousticsSettings acoustics;
    static AudioSettings fromJson(const nlohmann::json& j);
};

struct OfflineOutput {
    std::filesystem::path wav;      // mix as 16-bit stereo WAV (empty: none)
    std::filesystem::path eventLog; // CSV of every started/dropped sound and the acoustic state (empty: none)
};

class AudioSystem {
public:
    // offline: no device, the mix is rendered in step with update() (tests). Throws on invalid sound data.
    AudioSystem(const AudioSettings& settings, const nlohmann::json& soundsJson, const MaterialRegistry& materials,
                float voxelSize, bool offline, const OfflineOutput& output = {});
    ~AudioSystem();

    struct Frame {
        const World* world = nullptr;
        const WorldGenerator* generator = nullptr;
        JobSystem* jobs = nullptr;
        entt::registry* registry = nullptr; // SoundEmitter components (optional)
        dvec3 listener{0};                  // eye, level-0 voxels
        vec3 forward{0, 0, -1};
        double time = 0.0;
        float dt = 0.0f;
        float hour = 12.0f;
    };
    void update(const Frame& f);

    // One-shot at a world position. flags: SELF = the listener's own body (no occlusion, no distance panning).
    enum : u32 { SELF = 1u };
    void playOneShot(EventId e, dvec3 position, float gain = 1.0f, float pitch = 1.0f, u32 flags = 0);
    // Persistent (looping) sources, e.g. owned by a cause provider. Handles are never 0.
    u32 createLoop(EventId e, dvec3 position, float gain = 1.0f, float pitch = 1.0f);
    void setLoop(u32 handle, dvec3 position, float gain);
    void destroyLoop(u32 handle, float fadeMs = 300.0f);

    void addProvider(std::unique_ptr<SoundCauseProvider> p);
    void setEnvironmentProvider(const EnvironmentProvider* p) { envProvider_ = p; }
    const EnvironmentState& environment() const { return env_; }

    SoundBank& bank() { return bank_; }
    const SoundBank& bank() const { return bank_; }
    Acoustics& acoustics() { return *acoustics_; }
    const AcousticState& acousticState() const { return acoustics_->state(); }
    AudioSettings& settings() { return s_; }
    void applyVolumes();
    // Applies s_.hrtf ("auto" decides by the device name). Returns whether HRTF is now on.
    bool applyHrtf();
    bool hrtfOn() const { return engine_.hrtf(); }
    std::string hrtfDescription() const { return engine_.hrtfDescription(); }
    bool active() const { return engine_.active(); }
    // Diagnostics for the debug UI: output device ("WASAPI: …"), output peak (linear), a short test tone on the UI bus.
    std::string deviceDescription() const { return engine_.deviceDescription(); }
    float outputPeak() const { return engine_.outputPeak(); }
    void playTestTone();

    struct Stats {
        int sources = 0, voices = 0, virtualSources = 0, voiceCapacity = 0;
        u64 started = 0, dropped = 0;
        float peak = 0.0f, rms = 0.0f; // offline: last second of the mix (linear)
        // Main-thread cost per phase (ms): probe, providers, occlusion, voices. Max since start and running average.
        float maxMs[4] = {}, avgMs[4] = {};
    };
    Stats stats() const;
    std::vector<std::string> providerStatus() const;

private:
    struct Source {
        EventId event = NO_EVENT;
        dvec3 position{0};
        float gain = 1.0f, pitch = 1.0f;
        bool loop = false, self = false;
        double startTime = 0.0;   // loops: phase reference
        VoiceId voice = 0;
        float occlusionDb = 0.0f; // smoothed
        float occlusionTarget = 0.0f;
        bool occlusionKnown = false;
        float audibility = 0.0f;
        bool dying = false;
        u32 handle = 0;
        u32 clip = 0;
    };
    void startVoice(Source& s, const Frame& f);
    VoiceParams voiceParams(const Source& s, const Frame& f) const;
    float audibility(const Source& s, const Frame& f) const;
    void updateEmitters(const Frame& f);
    void renderOffline(float dt);
    void logEvent(const char* what, const Source& s, const Frame& f, const char* extra = "");
    u32 pickClip(EventId e);

    AudioSettings s_;
    AudioEngine engine_;
    SoundBank bank_;
    const MaterialRegistry& materials_;
    float voxelSize_;
    std::unique_ptr<Acoustics> acoustics_;
    std::vector<std::unique_ptr<SoundCauseProvider>> providers_;
    const EnvironmentProvider* envProvider_ = nullptr;
    EnvironmentState env_;
    // Muffled snow world (D-S8, sounds.json "snow"): extra loss over snow-covered ground and in falling snow.
    float snowGroundDbPer100m_ = 8.0f, snowfallAir_ = 4.0f;
    float weatherGain(float distanceMeters) const; // level loss of a spatial source from the snow world

    std::vector<Source> sources_;
    std::vector<Source> pendingOneShots_;
    u32 nextHandle_ = 1;
    std::unordered_set<u32> emitterLoops_; // loop handles owned by SoundEmitter components
    size_t occlusionCursor_ = 0;
    std::vector<double> lastStart_; // per event, for cooldowns
    std::vector<u32> lastClip_;
    u64 rng_ = 0x5EED;
    double now_ = 0.0;
    Frame frame_;
    Stats stats_;

    // Offline output.
    OfflineOutput out_;
    std::FILE* wav_ = nullptr;
    u64 wavFrames_ = 0;
    std::FILE* log_ = nullptr;
    double renderDebt_ = 0.0;
    std::vector<float> mixBuf_;
    double meterTime_ = 0.0, meterSum_ = 0.0;
    u64 meterCount_ = 0;
    float meterPeak_ = 0.0f;
    double nextAcousticLog_ = 0.0;
};

} // namespace vox::audio
