#include "audio/WeatherSounds.hpp"

#include "audio/Acoustics.hpp"
#include "audio/AudioSystem.hpp"
#include "core/Hash.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <format>

namespace vox::audio {

namespace {

constexpr float TWO_PI = 6.2831853f;

// Smooth value noise in [-1, 1] over time, deterministic per seed.
float valueNoise(double t, double period, u64 seed) {
    const double x = t / period;
    const i64 i = static_cast<i64>(std::floor(x));
    const float f = static_cast<float>(x - static_cast<double>(i)), u = f * f * (3 - 2 * f);
    const float a = hashToFloat(hash2(i, 0, seed)) * 2 - 1, b = hashToFloat(hash2(i + 1, 0, seed)) * 2 - 1;
    return a + (b - a) * u;
}

float ramp(float x, float lo, float hi) { return std::clamp((x - lo) / std::max(hi - lo, 1e-3f), 0.0f, 1.0f); }

} // namespace

void SmoothLoop::update(AudioSystem& audio, float target, dvec3 position, float dt, float riseSeconds) {
    gain += (target - gain) * (1.0f - std::exp(-dt / std::max(riseSeconds, 0.01f)));
    if (gain > 0.002f) {
        silentFor = 0.0f;
        if (!handle) handle = audio.createLoop(event, position, gain);
        else audio.setLoop(handle, position, gain);
        return;
    }
    silentFor += dt;
    if (handle) {
        audio.setLoop(handle, position, gain);
        if (silentFor > 2.0f) stop(audio);
    }
}

void SmoothLoop::stop(AudioSystem& audio) {
    if (handle) audio.destroyLoop(handle, 500.0f);
    handle = 0;
    gain = 0.0f;
}

// ---------------------------------------------------------------------------------------------------------------
// Wind
// ---------------------------------------------------------------------------------------------------------------

WindSounds::WindSounds(const SoundBank& bank, const nlohmann::json& cfg) {
    bed_.event = bank.id(cfg.value("bed", "wind.bed"));
    strong_.event = bank.id(cfg.value("strong", "wind.strong"));
    grass_.event = bank.id(cfg.value("grass", "wind.grass"));
    const EventId leaves = bank.id(cfg.value("leaves", "wind.leaves")), needles = bank.id(cfg.value("needles", "wind.needles"));
    for (int k = 0; k < 6; ++k) {
        SmoothLoop l;
        l.event = k < 3 ? leaves : needles;
        foliage_.push_back(l);
    }
    minSpeed_ = cfg.value("minSpeed", minSpeed_);
    fullSpeed_ = cfg.value("fullSpeed", fullSpeed_);
    strongFrom_ = cfg.value("strongFrom", strongFrom_);
    foliageRadius_ = cfg.value("foliageRadius", foliageRadius_);
    altitudeBoost_ = cfg.value("altitudeBoost", altitudeBoost_);
    raysPerUpdate_ = cfg.value("raysPerUpdate", raysPerUpdate_);
    hits_.resize(static_cast<size_t>(cfg.value("foliageSamples", 48)));
}

void WindSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.environment || !ctx.acoustics) return;
    const EnvironmentState& env = *ctx.environment;
    const AcousticState& ac = *ctx.acoustics;
    const float vs = ctx.voxelSize, dt = ctx.dt;
    if (needleMaterial_.size() != ctx.materials->count()) {
        needleMaterial_.assign(ctx.materials->count(), 0);
        for (size_t m = 0; m < needleMaterial_.size(); ++m) {
            const std::string& n = ctx.materials->get(static_cast<MaterialId>(m)).name;
            needleMaterial_[m] = n.find("needle") != std::string::npos ? 1 : 0;
        }
    }

    // Gusts: smooth noise on two time scales, scaled by the gustiness of the weather.
    // Wind at a place: the weather's wind field (gusts travelling across the land, D-W7) when available, otherwise
    // the mean wind with gusts of our own (smooth noise on two time scales).
    const float ownGust = std::max(0.3f, 1.0f + env.gustiness * (0.7f * valueNoise(ctx.time, 2.7, 0x6057) + 0.3f * valueNoise(ctx.time, 0.8, 0x6058)));
    auto windAt = [&](dvec3 pos) {
        if (env.hasLocalWind && ctx.environmentAt) {
            const EnvironmentState e = ctx.environmentAt->environmentAt(pos, ctx.time);
            if (e.hasLocalWind) return glm::length(e.localWind);
        }
        return env.windSpeed * ownGust;
    };
    const float wind = env.hasLocalWind ? glm::length(env.localWind) : env.windSpeed * ownGust;
    gust_ = env.windSpeed > 0.1f ? wind / env.windSpeed : 1.0f;
    // Exposure of the listener: open sky and few obstacles around; hills and mountains are windier.
    const float altitude = static_cast<float>(ctx.listener.y) * vs - ctx.generator->seaLevelVoxels() * vs;
    const float boost = 1.0f + 0.4f * ramp(altitude, 0.0f, altitudeBoost_);
    exposure_ = ac.underwater ? 0.0f : std::clamp(0.65f * ac.skyOpen + 0.35f * (1.0f - ac.enclosure), 0.0f, 1.0f) * boost;

    const float level = ramp(wind, minSpeed_, fullSpeed_);
    bed_.update(audio, std::pow(level, 1.2f) * exposure_, ctx.listener, dt, 0.4f);
    strong_.update(audio, ramp(wind, strongFrom_, fullSpeed_ + 6.0f) * exposure_, ctx.listener, dt, 0.4f);

    // Foliage: rays find leaves and needles around the listener; they rustle where they are.
    if (env.windSpeed >= minSpeed_ && !hits_.empty()) {
        for (int k = 0; k < raysPerUpdate_; ++k) {
            rng_ = splitmix64(rng_);
            const float y = -0.4f + 1.3f * hashToFloat(rng_), a = TWO_PI * hashToFloat(hashCombine(rng_, 1));
            const float r = std::sqrt(std::max(0.0f, 1.0f - y * y));
            const Acoustics::Hit h = ctx.rays->cast(*ctx.world, ctx.listener, dvec3(std::cos(a) * r, y, std::sin(a) * r),
                                                    foliageRadius_ / vs);
            if (y < -0.1f) grassiness_ += (std::min(h.foliage / 0.6f, 1.0f) - grassiness_) * 0.05f;
            if (!h.hit || audio.bank().categoryOf(h.material).name != "foliage") continue;
            hits_[nextHit_] = {dvec3(h.voxel) + 0.5, needleMaterial_[h.material] != 0, ctx.time};
            nextHit_ = (nextHit_ + 1) % hits_.size();
        }
    }
    // Three sectors around the listener per kind (leaves / needles), each a loop at the centroid of its hits.
    dvec3 sum[6] = {};
    int count[6] = {};
    for (const FoliageHit& h : hits_) {
        if (ctx.time - h.time > 12.0) continue;
        const dvec3 d = h.position - ctx.listener;
        if (glm::length(d) * vs > foliageRadius_ * 1.2) continue;
        const float ang = std::atan2(static_cast<float>(d.z), static_cast<float>(d.x)) + 3.14159265f;
        const int sector = std::min(2, static_cast<int>(ang / TWO_PI * 3.0f));
        const int k = (h.needles ? 3 : 0) + sector;
        sum[k] += h.position;
        count[k]++;
    }
    for (int k = 0; k < 6; ++k) {
        const dvec3 pos = count[k] > 0 ? sum[k] / static_cast<double>(count[k]) : ctx.listener;
        // Each group of trees rustles with the wind where it stands: a gust sweeps through the forest audibly.
        const float leafLevel = count[k] > 0 ? std::pow(ramp(windAt(pos), 0.5f, 12.0f), 0.7f) : 0.0f;
        const float target = count[k] > 0 ? leafLevel * std::min(1.0f, count[k] / 6.0f) : 0.0f;
        foliage_[k].update(audio, target, pos, dt, 0.6f);
    }
    grass_.update(audio, std::pow(ramp(wind, minSpeed_, 11.0f), 0.8f) * std::min(grassiness_ * 1.5f, 1.0f) * std::min(exposure_, 1.0f),
                  ctx.listener, dt, 0.6f);
}

std::string WindSounds::status() const {
    int leaves = 0;
    for (const SmoothLoop& l : foliage_) leaves += l.handle ? 1 : 0;
    return std::format("Boeen x{:.2f}, ausgesetzt {:.2f}, Laub {} Quellen, Gras {:.2f}", gust_, exposure_, leaves, grassiness_);
}

// ---------------------------------------------------------------------------------------------------------------
// Rain
// ---------------------------------------------------------------------------------------------------------------

RainSounds::RainSounds(const SoundBank& bank, const nlohmann::json& cfg) {
    radius_ = cfg.value("radius", radius_);
    dropHeight_ = cfg.value("dropHeight", dropHeight_);
    samples_ = cfg.value("samples", samples_);
    raysPerUpdate_ = cfg.value("raysPerUpdate", raysPerUpdate_);
    distant_.event = bank.id(cfg.value("distant", "rain.distant"));
    // "surfaces": acoustic category -> event; "default": event for every other category.
    std::unordered_map<std::string, int> kindOfEvent;
    auto kindFor = [&](const std::string& ev) {
        if (auto it = kindOfEvent.find(ev); it != kindOfEvent.end()) return it->second;
        Kind k;
        k.name = ev;
        k.loop.event = bank.id(ev);
        kinds_.push_back(k);
        return kindOfEvent[ev] = static_cast<int>(kinds_.size()) - 1;
    };
    defaultKind_ = kindFor(cfg.value("default", "rain.soft"));
    hailLoop_.event = bank.id(cfg.value("hail", "rain.hail"));
    if (cfg.contains("surfaces"))
        for (const auto& [cat, ev] : cfg["surfaces"].items()) {
            bank.categoryIndex(cat); // throws on unknown categories
            kindOfCategory_[cat] = kindFor(ev.get<std::string>());
        }
    grid_.resize(static_cast<size_t>(std::max(8, samples_)));
}

void RainSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.environment || !ctx.acoustics) return;
    const EnvironmentState& env = *ctx.environment;
    const AcousticState& ac = *ctx.acoustics;
    const float vs = ctx.voxelSize, dt = ctx.dt;
    // Hail (D-W35): stones knock on everything around the listener, muffled under a roof, gone in caves.
    const float exposed = 0.15f + 0.85f * std::clamp(0.6f * ac.skyOpen + 0.4f * (1.0f - ac.enclosure), 0.0f, 1.0f);
    hail_ += (env.hail - hail_) * (1.0f - std::exp(-dt / 1.5f));
    hailLoop_.update(audio, ac.underwater || hail_ < 0.01f ? 0.0f : std::pow(hail_, 0.7f) * exposed, ctx.listener, dt);
    // Snow falls (almost) silently: only rain is heard here.
    const float target = env.snow ? 0.0f : env.precipitation;
    intensity_ += (target - intensity_) * (1.0f - std::exp(-dt / 2.0f));
    if (intensity_ < 0.01f && target <= 0.0f) {
        for (Kind& k : kinds_) k.loop.update(audio, 0.0f, ctx.listener, dt);
        distant_.update(audio, 0.0f, ctx.listener, dt);
        for (Sample& s : grid_) s.kind = -1;
        return;
    }
    // Where do the drops land? Rays from above at random points of a disk around the listener.
    for (int k = 0; k < raysPerUpdate_; ++k) {
        rng_ = splitmix64(rng_);
        const float r = radius_ / vs * std::sqrt(hashToFloat(rng_)), a = TWO_PI * hashToFloat(hashCombine(rng_, 1));
        // Drops come from the sky: start above the terrain surface (or above the listener, whichever is higher), so
        // caves and overhangs below the surface get no rain of their own.
        dvec3 origin = ctx.listener + dvec3(std::cos(a) * r, 0.0, std::sin(a) * r);
        const double surface = ctx.generator->climateAt(origin.x, origin.z).height;
        origin.y = std::max(ctx.listener.y, surface) + dropHeight_ / vs;
        const Acoustics::Hit h = ctx.rays->cast(*ctx.world, origin, dvec3(0, -1, 0), 2.0 * dropHeight_ / vs);
        Sample& s = grid_[next_];
        next_ = (next_ + 1) % grid_.size();
        s.kind = -1;
        if (!h.hit || h.distance < 1.0) continue; // nothing below, or the column starts inside rock (overhang)
        const auto it = kindOfCategory_.find(audio.bank().categoryOf(h.material).name);
        s.kind = it != kindOfCategory_.end() ? it->second : defaultKind_;
        s.position = dvec3(h.voxel) + dvec3(0.5, 1.0, 0.5);
    }
    for (Kind& k : kinds_) k.count = 0;
    std::vector<dvec3> sum(kinds_.size(), dvec3(0));
    for (const Sample& s : grid_)
        if (s.kind >= 0) {
            kinds_[s.kind].count++;
            sum[s.kind] += s.position;
        }
    const float level = std::pow(intensity_, 0.8f);
    for (size_t i = 0; i < kinds_.size(); ++i) {
        Kind& k = kinds_[i];
        const float share = static_cast<float>(k.count) / static_cast<float>(grid_.size());
        const dvec3 pos = k.count ? sum[i] / static_cast<double>(k.count) : ctx.listener;
        k.loop.update(audio, std::min(1.0f, level * share * 1.6f), pos, dt);
    }
    // Rain further away: a soft hiss, heard where the sky is open (gone in caves).
    const float open = std::clamp(ac.skyOpen * 1.2f, 0.0f, 1.0f) * 0.8f + 0.2f * (1.0f - ac.enclosure);
    distant_.update(audio, level * (ac.underwater ? 0.0f : open), ctx.listener, dt);
}

std::string RainSounds::status() const {
    if (intensity_ < 0.01f) return "kein Regen";
    std::string s = std::format("Staerke {:.2f}:", intensity_);
    if (hail_ > 0.01f) s += std::format(" Hagel {:.2f}", hail_);
    for (const Kind& k : kinds_)
        if (k.count) s += std::format(" {} {}", k.name.substr(k.name.find('.') + 1), k.count);
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// Thunder
// ---------------------------------------------------------------------------------------------------------------

ThunderSounds::ThunderSounds(const SoundBank& bank, const nlohmann::json& cfg)
    : near_(bank.id(cfg.value("near", "thunder.near"))), far_(bank.id(cfg.value("far", "thunder.far"))) {
    nearDistance_ = cfg.value("nearDistance", nearDistance_);
}

void ThunderSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.environment || !ctx.acoustics) return;
    const EnvironmentState& env = *ctx.environment;
    if (!initialized_) {
        seen_ = env.lightningCount; // strikes before the audio started are not heard
        initialized_ = true;
    }
    while (seen_ < env.lightningCount) {
        seen_++;
        pending_.push_back({ctx.time + env.lightningDistance / 343.0, env.lightningDistance, env.lightningDirection}); // speed of sound
    }
    const AcousticState& ac = *ctx.acoustics;
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (ctx.time < it->time) {
            ++it;
            continue;
        }
        // Louder when near; indoors it is muffled, deep in caves almost gone.
        const float gain = std::clamp(1500.0f / (it->distance + 500.0f), 0.2f, 1.5f);
        const float shelter = 0.05f + 0.95f * std::clamp(ac.skyOpen + (1.0f - ac.enclosure) * 0.5f, 0.0f, 1.0f);
        // From the strike's direction (D-W6): a source 80 m away that way, so panning and the terrain in between
        // (occlusion) apply; the loudness comes from the real distance above.
        const dvec3 from = ctx.listener + dvec3(it->direction) * (80.0 / ctx.voxelSize) + dvec3(0, 20.0 / ctx.voxelSize, 0);
        audio.playOneShot(it->distance < nearDistance_ ? near_ : far_, from, gain * shelter);
        played_++;
        it = pending_.erase(it);
    }
}

std::string ThunderSounds::status() const {
    return std::format("{} Donner, {} unterwegs", played_, pending_.size());
}

void addWeatherSoundCauses(AudioSystem& audio) {
    const SoundBank& b = audio.bank();
    audio.addProvider(std::make_unique<WindSounds>(b, b.section("wind")));
    audio.addProvider(std::make_unique<RainSounds>(b, b.section("rain")));
    audio.addProvider(std::make_unique<ThunderSounds>(b, b.section("thunder")));
}

} // namespace vox::audio
