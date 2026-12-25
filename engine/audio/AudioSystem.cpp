#include "audio/AudioSystem.hpp"

#include "core/Hash.hpp"
#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"

#include <entt/entity/registry.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace vox::audio {

namespace {

void writeU32(std::FILE* f, u32 v) { std::fwrite(&v, 4, 1, f); }
void writeU16(std::FILE* f, u16 v) { std::fwrite(&v, 2, 1, f); }

void writeWavHeader(std::FILE* f, u32 sampleRate, u64 frames) {
    const u32 dataBytes = static_cast<u32>(std::min<u64>(frames * 4, 0xFFFFFFF0ull));
    std::fseek(f, 0, SEEK_SET);
    std::fwrite("RIFF", 1, 4, f);
    writeU32(f, 36 + dataBytes);
    std::fwrite("WAVEfmt ", 1, 8, f);
    writeU32(f, 16);
    writeU16(f, 1); // PCM
    writeU16(f, 2);
    writeU32(f, sampleRate);
    writeU32(f, sampleRate * 4);
    writeU16(f, 4);
    writeU16(f, 16);
    std::fwrite("data", 1, 4, f);
    writeU32(f, dataBytes);
}

float gainToDb(float g) { return 20.0f * std::log10(std::max(g, 1e-6f)); }

} // namespace

AudioSettings AudioSettings::fromJson(const nlohmann::json& j) {
    AudioSettings s;
    s.enabled = j.value("enabled", s.enabled);
    s.master = j.value("master", s.master);
    if (j.contains("volumes"))
        for (int b = 0; b < BUS_COUNT; ++b) s.bus[b] = j["volumes"].value(busName(static_cast<Bus>(b)), s.bus[b]);
    s.voices = j.value("voices", s.voices);
    s.occlusionRaysPerUpdate = j.value("occlusionRaysPerUpdate", s.occlusionRaysPerUpdate);
    s.minAudibility = j.value("minAudibility", s.minAudibility);
    if (j.contains("hrtf")) {
        const auto& h = j["hrtf"];
        s.hrtf = h.is_boolean() ? (h.get<bool>() ? "on" : "off") : h.get<std::string>();
    }
    s.hrtfFile = j.value("hrtfFile", s.hrtfFile);
    if (j.contains("acoustics")) {
        const auto& a = j["acoustics"];
        s.acoustics.probeRays = a.value("probeRays", s.acoustics.probeRays);
        s.acoustics.raysPerUpdate = a.value("raysPerUpdate", s.acoustics.raysPerUpdate);
        s.acoustics.probeRange = a.value("probeRange", s.acoustics.probeRange);
        s.acoustics.smoothing = a.value("smoothing", s.acoustics.smoothing);
        s.acoustics.maxOcclusionDb = a.value("maxOcclusionDb", s.acoustics.maxOcclusionDb);
    }
    return s;
}

AudioSystem::AudioSystem(const AudioSettings& settings, const nlohmann::json& soundsJson, const MaterialRegistry& materials,
                         float voxelSize, bool offline, const OfflineOutput& output)
    : s_(settings), materials_(materials), voxelSize_(voxelSize), out_(output) {
    EngineConfig ec;
    ec.offline = offline;
    ec.voices = s_.voices;
    ec.hrtfFile = paths::asset(s_.hrtfFile);
    if (s_.enabled) engine_.init(ec);
    bank_.load(soundsJson, paths::asset("sounds"), engine_.active() ? engine_.sampleRate() : 48000);
    bank_.bindMaterials(materials);
    acoustics_ = std::make_unique<Acoustics>(bank_, materials, voxelSize, s_.acoustics);
    if (const nlohmann::json& sn = bank_.section("snow"); sn.is_object()) {
        snowGroundDbPer100m_ = sn.value("groundDbPer100m", snowGroundDbPer100m_);
        snowfallAir_ = sn.value("fallingAir", snowfallAir_);
    }
    lastStart_.assign(bank_.eventCount(), -1e9);
    lastClip_.assign(bank_.eventCount(), 0xFFFFFFFFu);
    applyVolumes();
    applyHrtf();
    if (offline && !out_.wav.empty() && engine_.active()) {
        wav_ = std::fopen(out_.wav.string().c_str(), "wb");
        if (!wav_) throw std::runtime_error("Cannot write " + out_.wav.string());
        writeWavHeader(wav_, engine_.sampleRate(), 0);
    }
    if (!out_.eventLog.empty()) {
        log_ = std::fopen(out_.eventLog.string().c_str(), "w");
        if (!log_) throw std::runtime_error("Cannot write " + out_.eventLog.string());
        std::fprintf(log_, "time_s,what,event,clip,x_m,y_m,z_m,distance_m,level_db,occlusion_db,voice,info\n");
    }
}

AudioSystem::~AudioSystem() {
    providers_.clear();
    if (wav_) {
        writeWavHeader(wav_, engine_.sampleRate(), wavFrames_);
        std::fclose(wav_);
        log::info("Audio: wrote {} ({:.1f} s)", out_.wav.string(), static_cast<double>(wavFrames_) / engine_.sampleRate());
    }
    if (log_) std::fclose(log_);
    engine_.shutdown();
}

void AudioSystem::applyVolumes() { engine_.setVolumes(s_.master, s_.bus); }

bool AudioSystem::applyHrtf() {
    bool on = s_.hrtf == "on";
    if (s_.hrtf == "auto") {
        // There is no portable way to ask whether headphones are plugged in; the device name usually says so.
        std::string name = engine_.deviceDescription();
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        for (const char* key : {"headphone", "kopfh", "headset", "earphone", "earbud", "airpods", "buds", "casque", "auricular"})
            if (name.find(key) != std::string::npos) on = true;
    } else if (s_.hrtf != "off") {
        log::warn("Audio: audio.hrtf '{}' unbekannt (auto|on|off)", s_.hrtf);
    }
    if (on != engine_.hrtf()) log::info("Audio: HRTF {} ({})", on ? "an" : "aus", engine_.hrtfDescription());
    engine_.setHrtf(on);
    return on;
}

void AudioSystem::playTestTone() {
    const EventId e = bank_.find("ui.test");
    if (e != NO_EVENT) playOneShot(e, frame_.listener, 1.0f, 1.0f, SELF);
}

void AudioSystem::addProvider(std::unique_ptr<SoundCauseProvider> p) { providers_.push_back(std::move(p)); }

u32 AudioSystem::pickClip(EventId e) {
    const EventDef& d = bank_.event(e);
    const u32 n = static_cast<u32>(d.clips.size());
    rng_ = splitmix64(rng_);
    u32 i = static_cast<u32>(rng_ % n);
    if (n > 1 && d.clips[i] == lastClip_[e]) i = (i + 1 + static_cast<u32>((rng_ >> 32) % (n - 1))) % n;
    lastClip_[e] = d.clips[i];
    return d.clips[i];
}

void AudioSystem::playOneShot(EventId e, dvec3 position, float gain, float pitch, u32 flags) {
    if (e == NO_EVENT) return;
    const EventDef& d = bank_.event(e);
    if (d.cooldown > 0.0f && now_ - lastStart_[e] < d.cooldown) return;
    lastStart_[e] = now_;
    Source s;
    s.event = e;
    s.position = position;
    rng_ = splitmix64(rng_);
    const float j1 = hashToFloat(rng_), j2 = hashToFloat(hashCombine(rng_, 1));
    s.gain = gain * (1.0f + d.gainJitter * (j1 * 2.0f - 1.0f));
    s.pitch = pitch * (d.pitch.x + (d.pitch.y - d.pitch.x) * j2);
    s.self = (flags & SELF) != 0;
    s.startTime = now_;
    s.handle = 0;
    s.clip = pickClip(e);
    if (frame_.world && d.occlude && !s.self) {
        s.occlusionTarget = s.occlusionDb = acoustics_->transmissionDb(*frame_.world, frame_.listener, position);
        s.occlusionKnown = true;
    }
    s.audibility = audibility(s, frame_);
    if (s.audibility < s_.minAudibility) {
        stats_.dropped++;
        logEvent("inaudible", s, frame_);
        return;
    }
    startVoice(s, frame_);
    if (!s.voice) {
        stats_.dropped++;
        logEvent(engine_.active() ? "no_voice" : "event", s, frame_);
        return;
    }
    sources_.push_back(s);
}

u32 AudioSystem::createLoop(EventId e, dvec3 position, float gain, float pitch) {
    Source s;
    s.event = e;
    s.position = position;
    s.gain = gain;
    s.pitch = pitch;
    s.loop = true;
    s.startTime = now_ - hashToFloat(splitmix64(nextHandle_ * 7919ull)) * 60.0; // random phase per loop
    s.handle = nextHandle_++;
    s.clip = pickClip(e);
    sources_.push_back(s);
    logEvent("loop_create", s, frame_);
    return s.handle;
}

void AudioSystem::setLoop(u32 handle, dvec3 position, float gain) {
    for (Source& s : sources_)
        if (s.handle == handle && !s.dying) {
            s.position = position;
            s.gain = gain;
            return;
        }
}

void AudioSystem::destroyLoop(u32 handle, float fadeMs) {
    for (Source& s : sources_)
        if (s.handle == handle && !s.dying) {
            s.dying = true;
            if (s.voice) engine_.stop(s.voice, fadeMs);
            logEvent("loop_destroy", s, frame_);
            return;
        }
}

float AudioSystem::audibility(const Source& s, const Frame& f) const {
    const EventDef& d = bank_.event(s.event);
    float g = d.gain * s.gain;
    if (d.spatial) {
        const float dist = static_cast<float>(glm::length(s.position - f.listener)) * voxelSize_;
        if (dist > d.maxDistance) return 0.0f;
        const float c = std::clamp(dist, d.minDistance, d.maxDistance);
        g *= d.minDistance / (d.minDistance + d.rolloff * (c - d.minDistance)) * weatherGain(dist);
    }
    float og = 1.0f, lp = 20000.0f;
    Acoustics::occlusionToFilter(s.occlusionDb, s_.acoustics.maxOcclusionDb, og, lp);
    return g * og;
}

float AudioSystem::weatherGain(float distanceMeters) const {
    // Sound grazing over fresh snow loses level with distance (porous ground, D-S8). Near sounds (< 5 m) stay as they are;
    // in a closed room the ground plays no part. Falling snow adds a little on its own.
    const float snowfall = env_.snow ? env_.precipitation : 0.0f;
    const float ground = std::clamp(env_.snowCover, 0.0f, 1.0f) * (1.0f - 0.8f * acoustics_->state().enclosure) + 0.3f * snowfall;
    const float db = snowGroundDbPer100m_ * ground * std::max(distanceMeters - 5.0f, 0.0f) / 100.0f;
    return db > 0.0f ? std::pow(10.0f, -std::min(db, 30.0f) / 20.0f) : 1.0f;
}

VoiceParams AudioSystem::voiceParams(const Source& s, const Frame& f) const {
    const EventDef& d = bank_.event(s.event);
    VoiceParams p;
    p.spatial = d.spatial;
    p.minDistance = d.minDistance;
    p.maxDistance = d.maxDistance;
    p.rolloff = d.rolloff;
    const dvec3 rel = (s.position - f.listener) * static_cast<double>(voxelSize_);
    p.position = vec3(rel);
    float og = 1.0f, lp = 20000.0f;
    Acoustics::occlusionToFilter(s.occlusionDb, s_.acoustics.maxOcclusionDb, og, lp);
    // Air absorption over distance; weather (fog, rain) strengthens it. Neutral while there is no weather system.
    const float dist = static_cast<float>(glm::length(rel));
    // Falling snow scatters and swallows the highs more than rain (D-S8).
    const float snowfall = env_.snow ? env_.precipitation : 0.0f;
    // Snow on the ground takes the highs of sound grazing over it as well.
    const float snowGround = std::clamp(env_.snowCover, 0.0f, 1.0f) * (1.0f - 0.8f * acoustics_->state().enclosure);
    const float airScale = 300.0f / (1.0f + 3.0f * env_.fog + 2.0f * (env_.precipitation - snowfall) + snowfallAir_ * snowfall + 1.5f * snowGround);
    lp = std::min(lp, 20000.0f / (1.0f + dist / airScale));
    const float snowLoss = d.spatial ? weatherGain(dist) : 1.0f;
    const AcousticState& as = acoustics_->state();
    if (as.underwater) lp = std::min(lp, 700.0f);
    p.lowpassHz = lp;
    p.volume = d.gain * s.gain * og * snowLoss * (as.underwater ? 0.6f : 1.0f);
    const AcousticState& a = acoustics_->state();
    // Occluded sounds reach the listener mostly through the room: relatively more reverb.
    const float occlusionBoost = 1.0f + std::min(s.occlusionDb, 20.0f) / 20.0f;
    p.send = std::clamp(d.reverb * a.reverbWet * occlusionBoost, 0.0f, 1.5f) * s_.bus[static_cast<int>(d.bus)];
    return p;
}

void AudioSystem::startVoice(Source& s, const Frame& f) {
    const EventDef& d = bank_.event(s.event);
    const double phase = s.loop ? now_ - s.startTime : 0.0;
    s.voice = engine_.start(bank_, s.clip, d.bus, voiceParams(s, f), s.pitch, s.loop, phase);
    if (s.voice) {
        stats_.started++;
        logEvent(s.loop ? "loop_voice" : "play", s, f);
    }
}

void AudioSystem::updateEmitters(const Frame& f) {
    if (!f.registry) return;
    std::unordered_set<u32> seen;
    auto view = f.registry->view<SoundEmitter>();
    for (auto entity : view) {
        SoundEmitter& e = view.get<SoundEmitter>(entity);
        if (e.event == NO_EVENT) continue;
        if (e.trigger) {
            playOneShot(e.event, e.position, e.gain, e.pitch);
            e.trigger = false;
        }
        if (e.loop && e.active) {
            if (e.source == 0) {
                e.source = createLoop(e.event, e.position, e.gain, e.pitch);
                emitterLoops_.insert(e.source);
            } else {
                setLoop(e.source, e.position, e.gain);
            }
            seen.insert(e.source);
        } else if (e.source) {
            destroyLoop(e.source);
            emitterLoops_.erase(e.source);
            e.source = 0;
        }
    }
    // Loops of entities that were destroyed (or lost their component) stop as well.
    for (auto it = emitterLoops_.begin(); it != emitterLoops_.end();) {
        if (seen.contains(*it)) {
            ++it;
            continue;
        }
        destroyLoop(*it);
        it = emitterLoops_.erase(it);
    }
}

void AudioSystem::update(const Frame& f) {
    using clock = std::chrono::steady_clock;
    auto tPhase = clock::now();
    auto phase = [&](int i) {
        const auto t = clock::now();
        const float ms = std::chrono::duration<float, std::milli>(t - tPhase).count();
        tPhase = t;
        stats_.maxMs[i] = std::max(stats_.maxMs[i], ms);
        stats_.avgMs[i] += (ms - stats_.avgMs[i]) * 0.01f;
    };
    now_ = f.time;
    frame_ = f;
    env_ = envProvider_ ? envProvider_->environmentAt(f.listener, f.time) : EnvironmentState{};
    env_.hour = f.hour;
    engine_.setListener(f.forward, vec3(0, 1, 0));
    if (f.world) {
        acoustics_->probe(*f.world, f.listener, f.dt, env_.snowCover);
        engine_.setReverb(acoustics_->state());
    }
    phase(0);

    CauseContext ctx;
    ctx.world = f.world;
    ctx.materials = &materials_;
    ctx.generator = f.generator;
    ctx.jobs = f.jobs;
    ctx.environment = &env_;
    ctx.environmentAt = envProvider_;
    ctx.acoustics = &acoustics_->state();
    ctx.rays = acoustics_.get();
    ctx.listener = f.listener;
    ctx.voxelSize = voxelSize_;
    ctx.time = f.time;
    ctx.dt = f.dt;
    if (f.world)
        for (auto& p : providers_) p->update(ctx, *this);
    updateEmitters(f);
    phase(1);

    // Occlusion rays, round robin over the sources that need them.
    if (f.world && !sources_.empty()) {
        int budget = s_.occlusionRaysPerUpdate;
        for (size_t k = 0; k < sources_.size() && budget > 0; ++k) {
            Source& s = sources_[(occlusionCursor_ + k) % sources_.size()];
            if (s.self || !bank_.event(s.event).occlude || s.dying) continue;
            s.occlusionTarget = acoustics_->transmissionDb(*f.world, f.listener, s.position);
            if (!s.occlusionKnown) s.occlusionDb = s.occlusionTarget;
            s.occlusionKnown = true;
            budget--;
        }
        occlusionCursor_ = (occlusionCursor_ + static_cast<size_t>(s_.occlusionRaysPerUpdate)) % std::max<size_t>(sources_.size(), 1);
    }
    phase(2);
    const float k = 1.0f - std::exp(-f.dt / 0.15f);
    for (Source& s : sources_) {
        s.occlusionDb += (s.occlusionTarget - s.occlusionDb) * k;
        s.audibility = s.dying ? 0.0f : audibility(s, f);
    }

    // Loops: virtualize inaudible ones, give voices to the most audible (steal from quieter loops if needed).
    std::vector<Source*> want;
    for (Source& s : sources_) {
        if (!s.loop || s.dying) continue;
        if (s.voice && s.audibility < s_.minAudibility * 0.5f) {
            engine_.stop(s.voice, 200.0f);
            s.voice = 0;
            logEvent("loop_virtual", s, f);
        } else if (!s.voice && s.audibility >= s_.minAudibility) {
            want.push_back(&s);
        }
    }
    std::sort(want.begin(), want.end(), [&](const Source* a, const Source* b) {
        return a->audibility * bank_.event(a->event).priority > b->audibility * bank_.event(b->event).priority;
    });
    for (Source* s : want) {
        startVoice(*s, f);
        if (s->voice) continue;
        Source* victim = nullptr;
        for (Source& o : sources_)
            if (o.loop && o.voice && !o.dying &&
                o.audibility * bank_.event(o.event).priority < s->audibility * bank_.event(s->event).priority &&
                (!victim || o.audibility < victim->audibility))
                victim = &o;
        if (!victim) break;
        engine_.stop(victim->voice, 0.0f);
        victim->voice = 0;
        logEvent("loop_stolen", *victim, f);
        startVoice(*s, f);
    }

    // Update voices, drop finished one-shots and faded loops.
    for (Source& s : sources_)
        if (s.voice && !s.dying) engine_.update(s.voice, voiceParams(s, f));
    sources_.erase(std::remove_if(sources_.begin(), sources_.end(),
                                  [&](const Source& s) {
                                      if (s.loop && !s.dying) return false;
                                      return !s.voice || !engine_.playing(s.voice);
                                  }),
                   sources_.end());
    engine_.collect();
    phase(3);

    if (log_ && f.time >= nextAcousticLog_) {
        nextAcousticLog_ = f.time + 1.0;
        const AcousticState& a = acoustics_->state();
        std::fprintf(log_, "%.3f,acoustics,%s,,,,,%.1f,,,%d,enclosure=%.2f sky=%.2f absorption=%.2f rt60=%.2f wet=%.2f size=%.2f",
                     f.time, a.label, a.meanDistance, engine_.busyVoices(), a.enclosure, a.skyOpen, a.absorption,
                     a.reverbTime, a.reverbWet, a.reverbSize);
        for (const auto& p : providers_) std::fprintf(log_, " | %s: %s", p->name(), p->status().c_str());
        std::fprintf(log_, " | peak=%.1fdB rms=%.1fdB\n", gainToDb(stats_.peak), gainToDb(stats_.rms));
    }
    if (engine_.offline()) renderOffline(f.dt);
}

void AudioSystem::renderOffline(float dt) {
    const u32 rate = engine_.sampleRate();
    renderDebt_ += static_cast<double>(dt) * rate;
    while (renderDebt_ >= 1.0) {
        const u32 frames = static_cast<u32>(std::min(renderDebt_, 4096.0));
        mixBuf_.resize(static_cast<size_t>(frames) * 2);
        engine_.render(mixBuf_.data(), frames);
        renderDebt_ -= frames;
        for (float v : mixBuf_) {
            const float a = std::abs(v);
            meterPeak_ = std::max(meterPeak_, a);
            meterSum_ += static_cast<double>(v) * v;
        }
        meterCount_ += mixBuf_.size();
        meterTime_ += static_cast<double>(frames) / rate;
        if (meterTime_ >= 1.0) {
            stats_.peak = meterPeak_;
            stats_.rms = static_cast<float>(std::sqrt(meterSum_ / std::max<u64>(meterCount_, 1)));
            meterPeak_ = 0.0f;
            meterSum_ = 0.0;
            meterCount_ = 0;
            meterTime_ = 0.0;
        }
        if (wav_) {
            std::vector<i16> pcm(mixBuf_.size());
            for (size_t i = 0; i < pcm.size(); ++i)
                pcm[i] = static_cast<i16>(std::lround(std::clamp(mixBuf_[i], -1.0f, 1.0f) * 32767.0f));
            std::fwrite(pcm.data(), sizeof(i16), pcm.size(), wav_);
            wavFrames_ += frames;
        }
    }
}

void AudioSystem::logEvent(const char* what, const Source& s, const Frame& f, const char* extra) {
    if (!log_) return;
    const EventDef& d = bank_.event(s.event);
    const dvec3 rel = (s.position - f.listener) * static_cast<double>(voxelSize_);
    const VoiceParams p = voiceParams(s, f);
    float level = p.volume;
    if (d.spatial) {
        const float dist = static_cast<float>(glm::length(rel));
        const float c = std::clamp(dist, d.minDistance, d.maxDistance);
        level *= d.minDistance / (d.minDistance + d.rolloff * (c - d.minDistance));
    }
    std::fprintf(log_, "%.3f,%s,%s,%s,%.2f,%.2f,%.2f,%.1f,%.1f,%.1f,%d,%s\n", f.time, what, d.name.c_str(),
                 bank_.clip(s.clip).path.c_str(), rel.x, rel.y, rel.z, glm::length(rel), gainToDb(level), s.occlusionDb,
                 s.voice ? static_cast<int>(s.voice & 0xFFFF) : 0, extra);
}

AudioSystem::Stats AudioSystem::stats() const {
    Stats st = stats_;
    st.sources = static_cast<int>(sources_.size());
    st.voices = engine_.busyVoices();
    st.voiceCapacity = engine_.voiceCapacity();
    for (const Source& s : sources_) st.virtualSources += s.voice ? 0 : 1;
    return st;
}

std::vector<std::string> AudioSystem::providerStatus() const {
    std::vector<std::string> out;
    for (const auto& p : providers_) out.push_back(std::string(p->name()) + ": " + p->status());
    return out;
}

} // namespace vox::audio
