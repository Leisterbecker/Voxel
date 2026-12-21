#include "audio/AudioEngine.hpp"

#include "audio/Hrtf.hpp"
#include "audio/SoundBank.hpp"
#include "core/Log.hpp"

#include <miniaudio.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <vector>

namespace vox::audio {

namespace {

constexpr float PI = 3.14159265f;

// ---------------------------------------------------------------------------------------------------------------
// VoiceNode: per-voice occlusion gain and one-pole low-pass, with a dry output (bus) and a wet output (reverb).
// Parameters are atomics written by the main thread and ramped per block on the audio thread (no zipper noise).
// With HRTF (D-S7) the voice is filtered as mono and the dry output comes from the HRTF convolver (the sound's own
// panning is off then); the reverb send stays unfiltered.
// ---------------------------------------------------------------------------------------------------------------
struct VoiceNode {
    ma_node_base base; // must be first
    std::atomic<float> gain{1.0f}, send{0.0f}, coef{1.0f};
    std::atomic<bool> hrtf{false};
    float curGain = 1.0f, curSend = 0.0f, curCoef = 1.0f;
    float z[2] = {0, 0};
    bool reset = true;
    bool curHrtf = false;
    const HrtfSet* set = nullptr;
    HrtfConvolver conv;
};

void voiceProcess(ma_node* node, const float** in, ma_uint32*, float** out, ma_uint32* frameCountOut) {
    VoiceNode* v = static_cast<VoiceNode*>(node);
    const ma_uint32 n = *frameCountOut;
    const float tg = v->gain.load(std::memory_order_relaxed), ts = v->send.load(std::memory_order_relaxed),
                tc = v->coef.load(std::memory_order_relaxed);
    const bool hrtf = v->set && v->hrtf.load(std::memory_order_relaxed);
    if (v->reset || hrtf != v->curHrtf) {
        v->curGain = tg;
        v->curSend = ts;
        v->curCoef = tc;
        v->z[0] = v->z[1] = 0.0f;
        v->conv.reset();
        v->curHrtf = hrtf;
        v->reset = false;
    }
    const float inv = n > 0 ? 1.0f / static_cast<float>(n) : 0.0f;
    const float dg = (tg - v->curGain) * inv, ds = (ts - v->curSend) * inv, dc = (tc - v->curCoef) * inv;
    const float* x = in[0];
    float* dry = out[0];
    float* wet = out[1];
    float g = v->curGain, s = v->curSend, c = v->curCoef;
    if (hrtf) {
        for (ma_uint32 i = 0; i < n; ++i) {
            g += dg;
            s += ds;
            c += dc;
            v->z[0] += c * ((x[i * 2] + x[i * 2 + 1]) * 0.5f - v->z[0]);
            const float y = v->z[0] * g;
            v->conv.process(*v->set, y, dry[i * 2], dry[i * 2 + 1]);
            wet[i * 2] = wet[i * 2 + 1] = y * s;
        }
        v->curGain = tg;
        v->curSend = ts;
        v->curCoef = tc;
        return;
    }
    for (ma_uint32 i = 0; i < n; ++i) {
        g += dg;
        s += ds;
        c += dc;
        for (int ch = 0; ch < 2; ++ch) {
            v->z[ch] += c * (x[i * 2 + ch] - v->z[ch]);
            const float y = v->z[ch] * g;
            dry[i * 2 + ch] = y;
            wet[i * 2 + ch] = y * s;
        }
    }
    v->curGain = tg;
    v->curSend = ts;
    v->curCoef = tc;
}

ma_node_vtable VOICE_VTABLE = {voiceProcess, nullptr, 1, 2, 0};

// ---------------------------------------------------------------------------------------------------------------
// ReverbNode: 8-line feedback delay network (Householder mixing), one-pole damping in the loop, pre-delay.
// Room size scales the delay lengths (smoothly, fractional delays), the decay time sets the loop gains.
// ---------------------------------------------------------------------------------------------------------------
struct ReverbNode {
    ma_node_base base; // must be first
    static constexpr int N = 8;
    std::atomic<float> size{0.5f}, rt60{0.5f}, damping{0.5f}, predelay{0.01f};
    float sr = 48000.0f;
    std::vector<float> line[N];
    u32 mask[N] = {};
    float delay[N] = {};
    float lp[N] = {};
    std::vector<float> pre;
    u32 preMask = 0;
    u32 pos = 0;
    float preDelay = 0.0f;
};

// Delay lengths in samples at 48 kHz for size 1 (mutually prime, 30..58 ms).
constexpr float REVERB_BASE[ReverbNode::N] = {1433, 1601, 1867, 2053, 2251, 2399, 2617, 2797};
constexpr float REVERB_SCALE_MIN = 0.25f, REVERB_SCALE_MAX = 2.2f;

u32 nextPow2(u32 v) {
    u32 p = 1;
    while (p < v) p <<= 1;
    return p;
}

void reverbAlloc(ReverbNode& r, u32 sampleRate) {
    r.sr = static_cast<float>(sampleRate);
    for (int i = 0; i < ReverbNode::N; ++i) {
        const u32 len = nextPow2(static_cast<u32>(REVERB_BASE[i] * REVERB_SCALE_MAX * r.sr / 48000.0f) + 8);
        r.line[i].assign(len, 0.0f);
        r.mask[i] = len - 1;
        r.delay[i] = REVERB_BASE[i] * 0.5f * r.sr / 48000.0f;
    }
    const u32 preLen = nextPow2(static_cast<u32>(0.12f * r.sr) + 8);
    r.pre.assign(preLen, 0.0f);
    r.preMask = preLen - 1;
}

inline float readFrac(const std::vector<float>& buf, u32 mask, u32 pos, float d) {
    const float rp = static_cast<float>(pos) - d;
    const float fl = std::floor(rp);
    const float f = rp - fl;
    const u32 i0 = static_cast<u32>(static_cast<i64>(fl)) & mask;
    const u32 i1 = (i0 + 1) & mask;
    return buf[i0] + (buf[i1] - buf[i0]) * f;
}

void reverbProcess(ma_node* node, const float** in, ma_uint32*, float** out, ma_uint32* frameCountOut) {
    ReverbNode* r = static_cast<ReverbNode*>(node);
    constexpr int N = ReverbNode::N;
    const ma_uint32 n = *frameCountOut;
    const float size = std::clamp(r->size.load(std::memory_order_relaxed), 0.0f, 1.0f);
    const float rt = std::clamp(r->rt60.load(std::memory_order_relaxed), 0.1f, 12.0f);
    const float damp = std::clamp(r->damping.load(std::memory_order_relaxed), 0.0f, 0.95f);
    const float preTarget = std::clamp(r->predelay.load(std::memory_order_relaxed), 0.0f, 0.1f) * r->sr;
    const float scale = REVERB_SCALE_MIN + (REVERB_SCALE_MAX - REVERB_SCALE_MIN) * size;
    float target[N], gain[N];
    for (int i = 0; i < N; ++i) {
        target[i] = REVERB_BASE[i] * scale * r->sr / 48000.0f;
        gain[i] = std::pow(10.0f, -3.0f * target[i] / (rt * r->sr));
    }
    const float* x = in ? in[0] : nullptr;
    float* y = out[0];
    const float lpA = 1.0f - damp;
    for (ma_uint32 f = 0; f < n; ++f) {
        const float mono = x ? (x[f * 2] + x[f * 2 + 1]) * 0.5f : 0.0f;
        r->pre[r->pos & r->preMask] = mono;
        r->preDelay += (preTarget - r->preDelay) * 0.001f;
        const float xin = readFrac(r->pre, r->preMask, r->pos, r->preDelay);
        float v[N], sum = 0.0f, outL = 0.0f, outR = 0.0f;
        for (int i = 0; i < N; ++i) {
            r->delay[i] += (target[i] - r->delay[i]) * 0.0002f;
            const float d = readFrac(r->line[i], r->mask[i], r->pos, r->delay[i]);
            if (i & 1) outR += (i & 2) ? -d : d;
            else outL += (i & 2) ? -d : d;
            r->lp[i] += lpA * (d - r->lp[i]);
            v[i] = r->lp[i] * gain[i];
            sum += v[i];
        }
        sum *= 2.0f / N;
        for (int i = 0; i < N; ++i) r->line[i][r->pos & r->mask[i]] = v[i] - sum + xin * ((i & 1) ? -0.5f : 0.5f);
        y[f * 2] = outL * 0.35f;
        y[f * 2 + 1] = outR * 0.35f;
        r->pos++;
    }
}

ma_node_vtable REVERB_VTABLE = {reverbProcess, nullptr, 1, 1,
                                MA_NODE_FLAG_CONTINUOUS_PROCESSING | MA_NODE_FLAG_ALLOW_NULL_INPUT};

float lowpassCoef(float hz, float sr) {
    if (hz >= sr * 0.45f) return 1.0f;
    return 1.0f - std::exp(-2.0f * PI * std::max(hz, 20.0f) / sr);
}

// Output meter, fed from the engine's process callback (audio thread).
void meterProcess(void* user, float* frames, ma_uint64 frameCount) {
    auto* peak = static_cast<std::atomic<float>*>(user);
    float p = peak->load(std::memory_order_relaxed) * 0.9f; // decays per callback (~10 ms)
    for (ma_uint64 i = 0; i < frameCount * 2; ++i) p = std::max(p, std::abs(frames[i]));
    peak->store(p, std::memory_order_relaxed);
}

} // namespace

struct AudioEngine::Impl {
    struct Voice {
        ma_sound sound{};
        ma_audio_buffer_ref ref{};
        VoiceNode node{};
        bool soundInit = false;
        bool busy = false;
        u32 generation = 0;
    };
    EngineConfig cfg;
    ma_engine engine{};
    bool engineInit = false;
    ma_sound_group groups[BUS_COUNT]{};
    ReverbNode reverb{};
    bool reverbInit = false;
    std::vector<std::unique_ptr<Voice>> voices;
    u32 rate = 48000;
    std::atomic<float> peak{0.0f};
    std::string device;
    HrtfSet hrtf;
    bool hrtfOn = false;
    vec3 forward{0, 0, -1}, up{0, 1, 0};

    Voice* get(VoiceId id) {
        if (id == 0) return nullptr;
        const u32 index = (id & 0xFFFFu) - 1;
        if (index >= voices.size()) return nullptr;
        Voice* v = voices[index].get();
        return v->busy && v->generation == (id >> 16) ? v : nullptr;
    }
    void release(Voice& v) {
        if (v.soundInit) {
            ma_sound_uninit(&v.sound);
            v.soundInit = false;
        }
        ma_node_set_state(&v.node, ma_node_state_stopped);
        v.busy = false;
    }
};

AudioEngine::AudioEngine() : impl_(std::make_unique<Impl>()) {}
AudioEngine::~AudioEngine() { shutdown(); }

bool AudioEngine::init(const EngineConfig& config) {
    Impl& m = *impl_;
    m.cfg = config;
    ma_engine_config ec = ma_engine_config_init();
    ec.channels = 2;
    ec.listenerCount = 1;
    ec.onProcess = meterProcess;
    ec.pProcessUserData = &m.peak;
    if (config.offline) {
        // Offline: no device; render() pulls the mix. Streams still decode on miniaudio's resource manager thread
        // (ma_sound waits for a stream's first page, which needs that thread).
        ec.noDevice = MA_TRUE;
        ec.sampleRate = config.sampleRate;
    }
    if (ma_engine_init(&ec, &m.engine) != MA_SUCCESS) {
        log::warn("Audio: no output device available, sound is off");
        shutdown();
        return false;
    }
    m.engineInit = true;
    m.rate = ma_engine_get_sample_rate(&m.engine);
    ma_engine_listener_set_position(&m.engine, 0, 0, 0, 0);
    ma_engine_listener_set_world_up(&m.engine, 0, 0, 1, 0);

    for (int b = 0; b < BUS_COUNT; ++b)
        ma_sound_group_init(&m.engine, MA_SOUND_FLAG_NO_SPATIALIZATION, nullptr, &m.groups[b]);

    ma_node_graph* graph = ma_engine_get_node_graph(&m.engine);
    const ma_uint32 stereo[2] = {2, 2};
    {
        reverbAlloc(m.reverb, m.rate);
        ma_node_config nc = ma_node_config_init();
        nc.vtable = &REVERB_VTABLE;
        nc.pInputChannels = stereo;
        nc.pOutputChannels = stereo;
        if (ma_node_init(graph, &nc, nullptr, &m.reverb) != MA_SUCCESS) {
            log::error("Audio: reverb node init failed");
            shutdown();
            return false;
        }
        m.reverbInit = true;
        ma_node_attach_output_bus(&m.reverb, 0, ma_engine_get_endpoint(&m.engine), 0);
    }
    m.voices.resize(static_cast<size_t>(std::max(1, config.voices)));
    for (auto& v : m.voices) {
        v = std::make_unique<Impl::Voice>();
        ma_node_config nc = ma_node_config_init();
        nc.vtable = &VOICE_VTABLE;
        nc.initialState = ma_node_state_stopped;
        nc.pInputChannels = stereo;
        nc.pOutputChannels = stereo;
        if (ma_node_init(graph, &nc, nullptr, &v->node) != MA_SUCCESS) {
            log::error("Audio: voice node init failed");
            v.reset();
            m.voices.pop_back();
            break;
        }
        ma_node_attach_output_bus(&v->node, 0, &m.groups[0], 0);
        ma_node_attach_output_bus(&v->node, 1, &m.reverb, 0);
    }
    if (ma_device* dev = ma_engine_get_device(&m.engine)) {
        char name[256] = {};
        ma_device_get_name(dev, ma_device_type_playback, name, sizeof(name), nullptr);
        m.device = std::string(ma_get_backend_name(dev->pContext->backend)) + ": " + name;
    }
    if (config.hrtfFile.empty() || !m.hrtf.load(config.hrtfFile, m.rate)) m.hrtf.makeSpherical(m.rate);
    for (auto& v : m.voices) v->node.set = &m.hrtf;
    log::info("Audio: {} mode, {} Hz, {} voices{}{}", config.offline ? "offline" : "device", m.rate, m.voices.size(),
              m.device.empty() ? "" : ", ", m.device);
    return true;
}

void AudioEngine::shutdown() {
    Impl& m = *impl_;
    if (m.engineInit) {
        for (auto& v : m.voices)
            if (v) {
                if (v->soundInit) ma_sound_uninit(&v->sound);
                ma_node_uninit(&v->node, nullptr);
            }
        m.voices.clear();
        if (m.reverbInit) ma_node_uninit(&m.reverb, nullptr);
        m.reverbInit = false;
        for (auto& g : m.groups) ma_sound_group_uninit(&g);
        ma_engine_uninit(&m.engine);
        m.engineInit = false;
    }
}

bool AudioEngine::active() const { return impl_->engineInit; }
bool AudioEngine::offline() const { return impl_->cfg.offline; }
u32 AudioEngine::sampleRate() const { return impl_->rate; }
int AudioEngine::voiceCapacity() const { return static_cast<int>(impl_->voices.size()); }
std::string AudioEngine::deviceDescription() const { return impl_->device; }
float AudioEngine::outputPeak() const { return impl_->peak.load(std::memory_order_relaxed); }

int AudioEngine::busyVoices() const {
    int n = 0;
    for (const auto& v : impl_->voices) n += v->busy ? 1 : 0;
    return n;
}

VoiceId AudioEngine::start(const SoundBank& bank, u32 clipIndex, Bus bus, const VoiceParams& p, float pitch, bool loop,
                           double startSeconds) {
    Impl& m = *impl_;
    if (!m.engineInit) return 0;
    size_t index = m.voices.size();
    for (size_t i = 0; i < m.voices.size(); ++i)
        if (!m.voices[i]->busy) {
            index = i;
            break;
        }
    if (index == m.voices.size()) return 0;
    Impl::Voice& v = *m.voices[index];
    if (v.soundInit) {
        ma_sound_uninit(&v.sound);
        v.soundInit = false;
    }
    const Clip& clip = bank.clip(clipIndex);
    ma_uint32 flags = MA_SOUND_FLAG_NO_DEFAULT_ATTACHMENT;
    if (!p.spatial) flags |= MA_SOUND_FLAG_NO_SPATIALIZATION;
    ma_result r;
    if (clip.stream) {
        const std::string path = (bank.soundDir() / clip.path).string();
        // Opens the file and waits for the first page (decoded on the resource manager thread); the rest streams.
        r = ma_sound_init_from_file(&m.engine, path.c_str(), flags | MA_SOUND_FLAG_STREAM, nullptr, nullptr, &v.sound);
    } else {
        ma_audio_buffer_ref_init(ma_format_f32, 1, clip.pcm.data(), clip.pcm.size(), &v.ref);
        v.ref.sampleRate = m.rate;
        r = ma_sound_init_from_data_source(&m.engine, &v.ref, flags, nullptr, &v.sound);
    }
    if (r != MA_SUCCESS) {
        log::warn("Audio: cannot start {} ({})", clip.path, static_cast<int>(r));
        return 0;
    }
    v.soundInit = true;
    v.busy = true;
    v.generation = (v.generation + 1) & 0xFFFFu;
    ma_node_attach_output_bus(&v.sound, 0, &v.node, 0);
    ma_node_attach_output_bus(&v.node, 0, &m.groups[static_cast<int>(bus)], 0);
    v.node.reset = true;
    ma_sound_set_pitch(&v.sound, pitch);
    ma_sound_set_looping(&v.sound, loop ? MA_TRUE : MA_FALSE);
    if (p.spatial) {
        ma_sound_set_attenuation_model(&v.sound, ma_attenuation_model_inverse);
        ma_sound_set_doppler_factor(&v.sound, 0.0f);
    }
    const VoiceId id = (v.generation << 16) | static_cast<u32>(index + 1);
    update(id, p);
    if (startSeconds > 0.0) {
        ma_uint64 len = 0;
        ma_sound_get_length_in_pcm_frames(&v.sound, &len);
        if (len > 0) ma_sound_seek_to_pcm_frame(&v.sound, static_cast<ma_uint64>(startSeconds * m.rate) % len);
    }
    ma_node_set_state(&v.node, ma_node_state_started);
    ma_sound_start(&v.sound);
    return id;
}

void AudioEngine::update(VoiceId id, const VoiceParams& p) {
    Impl::Voice* v = impl_->get(id);
    if (!v) return;
    Impl& m = *impl_;
    ma_sound_set_volume(&v->sound, p.volume);
    float gain = 1.0f;
    // HRTF needs a direction; sounds at the listener's own position (own body) stay centred.
    const float dist = glm::length(p.position);
    const bool hrtf = p.spatial && m.hrtfOn && m.hrtf.valid() && dist >= HRTF_MIN_DISTANCE;
    if (p.spatial) {
        ma_sound_set_position(&v->sound, p.position.x, p.position.y, p.position.z);
        ma_sound_set_min_distance(&v->sound, p.minDistance);
        ma_sound_set_max_distance(&v->sound, p.maxDistance);
        ma_sound_set_rolloff(&v->sound, p.rolloff);
        ma_sound_set_spatialization_enabled(&v->sound, hrtf ? MA_FALSE : MA_TRUE);
    }
    if (hrtf) {
        // Same inverse distance model as miniaudio's spatializer, which is bypassed for this voice.
        const float c = std::clamp(dist, p.minDistance, std::max(p.maxDistance, p.minDistance));
        gain = p.minDistance / (p.minDistance + p.rolloff * (c - p.minDistance));
        const vec3 f = glm::normalize(m.forward);
        vec3 r = glm::cross(f, m.up);
        r = glm::length(r) > 1e-4f ? glm::normalize(r) : vec3(1, 0, 0);
        const vec3 u = glm::cross(r, f);
        v->node.conv.setDirection(vec3(glm::dot(p.position, r), glm::dot(p.position, u), glm::dot(p.position, f)));
    }
    v->node.hrtf.store(hrtf, std::memory_order_relaxed);
    v->node.gain.store(gain, std::memory_order_relaxed);
    v->node.send.store(p.send, std::memory_order_relaxed);
    v->node.coef.store(lowpassCoef(p.lowpassHz, static_cast<float>(impl_->rate)), std::memory_order_relaxed);
}

void AudioEngine::stop(VoiceId id, float fadeMs) {
    Impl::Voice* v = impl_->get(id);
    if (!v) return;
    if (fadeMs > 0.0f) ma_sound_stop_with_fade_in_milliseconds(&v->sound, static_cast<ma_uint64>(fadeMs));
    else impl_->release(*v);
}

bool AudioEngine::playing(VoiceId id) const {
    Impl::Voice* v = impl_->get(id);
    return v && ma_sound_is_playing(&v->sound);
}

void AudioEngine::collect() {
    for (auto& v : impl_->voices)
        if (v->busy && v->soundInit && !ma_sound_is_playing(&v->sound)) impl_->release(*v);
}

void AudioEngine::setListener(vec3 forward, vec3 up) {
    if (!impl_->engineInit) return;
    if (glm::length(forward) > 1e-6f) impl_->forward = forward;
    impl_->up = up;
    ma_engine_listener_set_direction(&impl_->engine, 0, forward.x, forward.y, forward.z);
    ma_engine_listener_set_world_up(&impl_->engine, 0, up.x, up.y, up.z);
}

void AudioEngine::setHrtf(bool on) { impl_->hrtfOn = on; }
bool AudioEngine::hrtf() const { return impl_->hrtfOn; }
std::string AudioEngine::hrtfDescription() const { return impl_->hrtf.description(); }

void AudioEngine::setReverb(const AcousticState& s) {
    ReverbNode& r = impl_->reverb;
    r.size.store(s.reverbSize, std::memory_order_relaxed);
    r.rt60.store(s.reverbTime, std::memory_order_relaxed);
    r.damping.store(s.damping, std::memory_order_relaxed);
    r.predelay.store(std::min(s.meanDistance * 2.0f / 343.0f, 0.08f), std::memory_order_relaxed);
}

void AudioEngine::setVolumes(float master, const float* bus) {
    if (!impl_->engineInit) return;
    ma_engine_set_volume(&impl_->engine, master);
    for (int b = 0; b < BUS_COUNT; ++b) ma_sound_group_set_volume(&impl_->groups[b], bus[b]);
}

void AudioEngine::render(float* out, u32 frames) {
    Impl& m = *impl_;
    if (!m.engineInit || !m.cfg.offline) {
        std::fill(out, out + frames * 2, 0.0f);
        return;
    }
    ma_uint64 read = 0;
    ma_engine_read_pcm_frames(&m.engine, out, frames, &read);
    if (read < frames) std::fill(out + read * 2, out + frames * 2, 0.0f);
}

} // namespace vox::audio
