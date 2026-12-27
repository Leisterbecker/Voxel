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
    snowCoverMin_ = cfg.value("snowCoverMin", snowCoverMin_);
    snowCategory_ = bank.categoryIndex(cfg.value("snowCategory", "snow"));
    rain_.load(bank, cfg, "rain");
    if (cfg.contains("hail")) hail_.load(bank, cfg["hail"], "hail");
    grid_.resize(static_cast<size_t>(std::max(8, samples_)));
}

void RainSounds::Fall::load(const SoundBank& bank, const nlohmann::json& cfg, const char* fallback) {
    std::unordered_map<std::string, int> kindOfEvent;
    auto kindFor = [&](const std::string& ev) {
        if (auto it = kindOfEvent.find(ev); it != kindOfEvent.end()) return it->second;
        Kind k;
        k.name = ev;
        k.loop.event = bank.id(ev);
        kinds.push_back(k);
        return kindOfEvent[ev] = static_cast<int>(kinds.size()) - 1;
    };
    defaultKind = kindFor(cfg.value("default", std::string(fallback) + ".soft"));
    if (cfg.contains("onSnow")) {
        snowNear = cfg["onSnow"].at(0).get<float>();
        snowDistant = cfg["onSnow"].at(1).get<float>();
    }
    if (cfg.contains("surfaces"))
        for (const auto& [cat, ev] : cfg["surfaces"].items()) kindOfCategory[bank.categoryIndex(cat)] = kindFor(ev.get<std::string>()); // throws on unknown
    distant.event = bank.id(cfg.value("distant", std::string(fallback) + ".distant"));
}

int RainSounds::Fall::kindOf(int category) const {
    const auto it = kindOfCategory.find(category);
    return it != kindOfCategory.end() ? it->second : defaultKind;
}

void RainSounds::Fall::stop(AudioSystem& audio, const CauseContext& ctx) {
    for (Kind& k : kinds) k.loop.update(audio, 0.0f, ctx.listener, ctx.dt);
    distant.update(audio, 0.0f, ctx.listener, ctx.dt);
}

void RainSounds::Fall::update(AudioSystem& audio, const CauseContext& ctx, const std::vector<Sample>& grid, int snowCategory, bool snowy,
                              float target) {
    const float dt = ctx.dt;
    intensity += (target - intensity) * (1.0f - std::exp(-dt / 2.0f));
    if (kinds.empty() || (intensity < 0.01f && target <= 0.0f)) {
        stop(audio, ctx);
        return;
    }
    for (Kind& k : kinds) k.count = 0;
    std::vector<dvec3> sum(kinds.size(), dvec3(0));
    std::vector<int> onSnow(kinds.size(), 0);
    for (const Sample& s : grid) {
        if (s.category < 0) continue;
        // Snow lies on everything open to the sky except water and crowns: drops land on snow there.
        const bool snow = snowy && s.open;
        const int k = kindOf(snow ? snowCategory : s.category);
        kinds[k].count++;
        sum[k] += s.position;
        onSnow[k] += snow ? 1 : 0;
    }
    // Each loop sits at the real drop nearest to the centroid of its kind, a little above it: the centroid itself lies
    // inside the ground on a ridge or a slope, and the loop would be occluded by it.
    std::vector<dvec3> at(kinds.size(), ctx.listener);
    std::vector<double> best(kinds.size(), 1e30);
    for (const Sample& s : grid) {
        if (s.category < 0) continue;
        const int k = kindOf(snowy && s.open ? snowCategory : s.category);
        const double d = glm::length(s.position - sum[k] / static_cast<double>(kinds[k].count));
        if (d < best[k]) {
            best[k] = d;
            at[k] = s.position + dvec3(0.0, 0.5 / ctx.voxelSize, 0.0);
        }
    }
    const float level = std::pow(intensity, 0.8f);
    for (size_t i = 0; i < kinds.size(); ++i) {
        Kind& k = kinds[i];
        const float share = static_cast<float>(k.count) / static_cast<float>(grid.size());
        const dvec3 pos = k.count ? at[i] : ctx.listener;
        const float soft = k.count ? 1.0f + (snowNear - 1.0f) * static_cast<float>(onSnow[i]) / static_cast<float>(k.count) : 1.0f;
        k.loop.update(audio, std::min(1.0f, level * share * 1.6f * soft), pos, dt);
    }
    // Further away: a soft hiss, heard where the sky is open (gone in caves).
    const AcousticState& ac = *ctx.acoustics;
    const float open = std::clamp(ac.skyOpen * 1.2f, 0.0f, 1.0f) * 0.8f + 0.2f * (1.0f - ac.enclosure);
    distant.update(audio, level * (ac.underwater ? 0.0f : open) * (snowy ? snowDistant : 1.0f), ctx.listener, dt);
}

void RainSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.environment || !ctx.acoustics) return;
    const EnvironmentState& env = *ctx.environment;
    const float vs = ctx.voxelSize;
    // Snow falls (almost) silently: only rain and hail are heard here.
    const float rainTarget = env.snow ? 0.0f : env.precipitation, hailTarget = std::clamp(env.hail, 0.0f, 1.0f);
    if (rain_.intensity < 0.01f && hail_.intensity < 0.01f && rainTarget <= 0.0f && hailTarget <= 0.0f) {
        rain_.stop(audio, ctx);
        hail_.stop(audio, ctx);
        for (Sample& s : grid_) s.category = -1;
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
        s.category = -1;
        if (!h.hit || h.distance < 1.0) continue; // nothing below, or the column starts inside rock (overhang)
        const std::string& cat = audio.bank().categoryOf(h.material).name;
        s.category = audio.bank().categoryIndexOf(h.material);
        // Leaves, crowns and water carry no snow; the first hit from the sky is open by construction.
        s.open = cat != "foliage" && cat != "leaves" && cat != "thatch" && cat != "water" && !ctx.materials->isPlant(h.material);
        s.position = dvec3(h.voxel) + dvec3(0.5, 1.0, 0.5);
    }
    const bool snowy = env.snowCover >= snowCoverMin_ && snowCategory_ >= 0;
    rain_.update(audio, ctx, grid_, snowCategory_, snowy, rainTarget);
    hail_.update(audio, ctx, grid_, snowCategory_, snowy, hailTarget);
}

std::string RainSounds::status() const {
    if (rain_.intensity < 0.01f && hail_.intensity < 0.01f) return "kein Regen";
    std::string s;
    for (const Fall* f : {&rain_, &hail_}) {
        if (f->intensity < 0.01f) continue;
        s += std::format("{}{} {:.2f}:", s.empty() ? "" : " | ", f == &rain_ ? "Regen" : "Hagel", f->intensity);
        for (const Kind& k : f->kinds)
            if (k.count) s += std::format(" {} {}", k.name.substr(k.name.find('.') + 1), k.count);
    }
    return s;
}

// ---------------------------------------------------------------------------------------------------------------
// Blowing snow
// ---------------------------------------------------------------------------------------------------------------

SnowDriftSounds::SnowDriftSounds(const SoundBank& bank, const nlohmann::json& cfg) {
    bed_.event = bank.id(cfg.value("bed", "snow.drift"));
    pelt_.event = bank.id(cfg.value("pelt", "snow.pelt"));
    const EventId streak = bank.id(cfg.value("streak", "snow.streak"));
    for (SmoothLoop& l : streaks_) l.event = streak;
    streakDistance_ = cfg.value("streakDistance", streakDistance_);
    streakAngle_ = cfg.value("streakAngle", streakAngle_);
    if (cfg.contains("blizzard")) {
        blizzardFrom_ = cfg["blizzard"].at(0).get<float>();
        blizzardFull_ = cfg["blizzard"].at(1).get<float>();
    }
}

void SnowDriftSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.environment || !ctx.acoustics) return;
    const EnvironmentState& env = *ctx.environment;
    const AcousticState& ac = *ctx.acoustics;
    const float vs = ctx.voxelSize, dt = ctx.dt;
    auto windAt = [&](dvec3 pos) {
        if (env.hasLocalWind && ctx.environmentAt) {
            const EnvironmentState e = ctx.environmentAt->environmentAt(pos, ctx.time);
            if (e.hasLocalWind) return glm::length(e.localWind);
        }
        return env.windSpeed;
    };
    const float wind = env.hasLocalWind ? glm::length(env.localWind) : env.windSpeed;
    // Blowing snow lies low over open ground: under crowns and roofs, in caves and under water it is gone (as in the image,
    // where the streaks need the open sky).
    exposure_ = ac.underwater ? 0.0f : std::clamp(0.75f * ac.skyOpen + 0.25f * (1.0f - ac.enclosure), 0.0f, 1.0f);
    const vec2 w = env.snowDriftWind;
    drift_ = std::clamp(env.snowLoose, 0.0f, 1.0f) * ramp(wind, w.x, w.y);
    // Falling snow in strong wind: the flakes themselves race past (blizzard), also where no snow lies yet.
    blizzard_ = (env.snow ? std::clamp(env.precipitation, 0.0f, 1.0f) : 0.0f) * ramp(wind, blizzardFrom_, blizzardFull_);
    const float level = std::clamp(drift_ + 0.7f * blizzard_, 0.0f, 1.0f) * exposure_;
    bed_.update(audio, std::pow(level, 0.8f), ctx.listener, dt, 0.5f);
    // Grains pelting hood and clothes once the gusts are strong.
    pelt_.update(audio, std::max(drift_, blizzard_) * ramp(wind, w.y - 3.0f, w.y + 5.0f) * exposure_, ctx.listener, dt, 0.3f);
    // Streaks upwind on the ground, each at its own gusts: they sweep past audibly.
    const float wl = std::max(glm::length(vec2(env.windDirection.x, env.windDirection.z)), 1e-3f);
    const vec2 up = -vec2(env.windDirection.x, env.windDirection.z) / wl;
    for (int k = 0; k < 2; ++k) {
        const float a = glm::radians(k ? streakAngle_ : -streakAngle_);
        const vec2 d(up.x * std::cos(a) - up.y * std::sin(a), up.x * std::sin(a) + up.y * std::cos(a));
        dvec3 pos = ctx.listener + dvec3(d.x, 0.0, d.y) * static_cast<double>(streakDistance_ / vs);
        pos.y = std::max(ctx.listener.y - 1.4 / vs, static_cast<double>(ctx.generator->surfaceAt(pos.x, pos.z).height) + 0.2 / vs);
        const float local = std::clamp(env.snowLoose, 0.0f, 1.0f) * ramp(windAt(pos), w.x, w.y) + 0.5f * blizzard_;
        streaks_[k].update(audio, std::clamp(local, 0.0f, 1.0f) * exposure_, pos, dt, 0.35f);
    }
}

std::string SnowDriftSounds::status() const {
    if (drift_ < 0.01f && blizzard_ < 0.01f) return "kein Treiben";
    return std::format("Treiben {:.2f}, Sturm {:.2f}, ausgesetzt {:.2f}", drift_, blizzard_, exposure_);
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

// ---------------------------------------------------------------------------------------------------------------
// Avalanches
// ---------------------------------------------------------------------------------------------------------------

AvalancheSounds::AvalancheSounds(const SoundBank& bank, const nlohmann::json& cfg) {
    roar_.event = bank.find(cfg.value("roar", "avalanche.roar"));
    crack_ = bank.find(cfg.value("crack", "avalanche.crack"));
    reach_ = std::max(cfg.value("reach", reach_), 100.0f);
}

void AvalancheSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.environment || !ctx.acoustics || roar_.event == NO_EVENT) return;
    const EnvironmentState& env = *ctx.environment;
    if (!initialized_) seen_ = env.avalancheCracks, initialized_ = true;
    const AcousticState& ac = *ctx.acoustics;
    const float shelter = 0.05f + 0.95f * std::clamp(ac.skyOpen + (1.0f - ac.enclosure) * 0.5f, 0.0f, 1.0f);
    // Loudness from the real distance, the source close by in its direction (as the thunder): panning and occlusion apply.
    const auto towards = [&](dvec3 at, float& meters) {
        const dvec3 d = at - ctx.listener;
        meters = static_cast<float>(glm::length(d)) * ctx.voxelSize;
        return ctx.listener + d * (std::min(1.0, 80.0 / std::max(static_cast<double>(meters), 1.0))) + dvec3(0.0, 4.0 / ctx.voxelSize, 0.0);
    };
    const auto loudness = [&](float meters) { return std::clamp(260.0f / (meters + 180.0f), 0.0f, 1.2f) * std::clamp(2.0f - 2.0f * meters / reach_, 0.0f, 1.0f); };
    while (seen_ < env.avalancheCracks) {
        ++seen_;
        float meters = 0.0f;
        towards(env.avalancheStart, meters);
        pending_.emplace_back(ctx.time + meters / 343.0, env.avalancheStart);
    }
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (ctx.time < it->first) {
            ++it;
            continue;
        }
        float meters = 0.0f;
        const dvec3 from = towards(it->second, meters);
        if (crack_ != NO_EVENT) audio.playOneShot(crack_, from, loudness(meters) * shelter);
        it = pending_.erase(it);
    }
    const dvec3 from = towards(env.avalancheFront, distance_);
    roar_.update(audio, env.avalanche > 0.0f ? env.avalanche * loudness(distance_) * shelter : 0.0f, from, ctx.dt, 1.2f);
}

std::string AvalancheSounds::status() const { return roar_.gain < 0.002f ? "keine" : std::format("Grollen {:.2f} aus {:.0f} m", roar_.gain, distance_); }

void addWeatherSoundCauses(AudioSystem& audio) {
    const SoundBank& b = audio.bank();
    audio.addProvider(std::make_unique<WindSounds>(b, b.section("wind")));
    audio.addProvider(std::make_unique<RainSounds>(b, b.section("rain")));
    audio.addProvider(std::make_unique<SnowDriftSounds>(b, b.section("snowDrift")));
    audio.addProvider(std::make_unique<ThunderSounds>(b, b.section("thunder")));
    audio.addProvider(std::make_unique<AvalancheSounds>(b, b.section("avalanche")));
}

} // namespace vox::audio
