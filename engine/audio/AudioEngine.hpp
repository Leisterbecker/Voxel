#pragma once
// Thin layer over miniaudio: device (or offline rendering), bus groups, a fixed pool of voices and the
// environment reverb. Knows nothing about the world; AudioSystem decides what plays where.
//
// Signal flow per voice:  sound (decoded clip or stream, pitch, 3D panning + distance attenuation; with HRTF only
//                           the clip, distance and direction go to the VoiceNode)
//                           -> VoiceNode (occlusion gain + low-pass [+ HRTF convolution, D-S7])  --out 0-->  bus group (sfx/ambience/...) -> master
//                                                                     --out 1-->  ReverbNode (FDN, shared)       -> master
// All calls happen on the main thread; miniaudio's node graph is safe against its audio thread.
#include "audio/AudioTypes.hpp"

#include <filesystem>
#include <memory>
#include <string>

namespace vox::audio {

class SoundBank;

struct EngineConfig {
    bool offline = false;   // no device: the mix is pulled with render() (tests, WAV output)
    u32 sampleRate = 48000; // offline only; with a device the device's native rate is used
    int voices = 48;
    std::filesystem::path hrtfFile; // baked HRTF set (D-S7); missing -> spherical head model
};

constexpr float HRTF_MIN_DISTANCE = 0.25f; // m; closer sources (own body) are not HRTF-filtered

using VoiceId = u32; // 0 = none

// Voice parameters, all in listener space: the listener sits at the origin, positions are world-axis offsets in meters.
struct VoiceParams {
    vec3 position{0};
    float volume = 1.0f;
    float lowpassHz = 20000.0f;
    float send = 0.0f; // reverb send (already scaled by the bus volume)
    float minDistance = 1.0f, maxDistance = 40.0f, rolloff = 1.0f;
    bool spatial = true;
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();
    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool init(const EngineConfig& config); // false: no audio (no device and not offline)
    void shutdown();
    bool active() const;
    bool offline() const;
    u32 sampleRate() const;
    int voiceCapacity() const;
    // Diagnostics: backend and device ("WASAPI: Lautsprecher (Realtek)"), empty offline; output peak (linear,
    // decays over ~0.5 s) measured on the audio thread after the final mix.
    std::string deviceDescription() const;
    float outputPeak() const;
    int busyVoices() const;

    // Starts clip `clip` of the bank. Returns 0 if no voice is free.
    VoiceId start(const SoundBank& bank, u32 clip, Bus bus, const VoiceParams& p, float pitch, bool loop, double startSeconds);
    void update(VoiceId v, const VoiceParams& p);
    void stop(VoiceId v, float fadeMs = 30.0f);
    bool playing(VoiceId v) const;
    // Frees voices whose sound has finished. Call once per update.
    void collect();

    void setListener(vec3 forward, vec3 up);
    // Binaural rendering for headphones (D-S7): applies to spatial voices from their next update().
    void setHrtf(bool on);
    bool hrtf() const;
    std::string hrtfDescription() const;
    void setReverb(const AcousticState& s);
    void setVolumes(float master, const float* busVolumes);
    // Offline mode: mixes `frames` stereo frames (interleaved float) into `out`.
    void render(float* out, u32 frames);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace vox::audio
