#include "render/Sky.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <numbers>

namespace vox {

namespace {

constexpr float PI = std::numbers::pi_v<float>;

vec3 readVec3(const nlohmann::json& j, const char* key, vec3 fallback) {
    if (!j.contains(key)) return fallback;
    const auto& a = j.at(key);
    if (a.is_number()) return vec3(a.get<float>());
    return vec3(a.at(0).get<float>(), a.at(1).get<float>(), a.at(2).get<float>());
}

float smoothstep(float e0, float e1, float x) {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// Path of a body across the sky for a given angle (0 = rising in the east, pi/2 = highest, pi = setting). The
// path is tilted towards +z (the sun stands in the south-ish at noon), as before the atmosphere model.
vec3 orbitDir(float angle) { return glm::normalize(vec3(std::cos(angle) * 0.85f, std::sin(angle), 0.35f)); }

float luminance(vec3 c) { return glm::dot(c, vec3(0.2126f, 0.7152f, 0.0722f)); }

vec2 windVector(const AtmosphereState& w) {
    const float d = glm::radians(w.windDir);
    return vec2(std::sin(d), -std::cos(d)) * w.windSpeed;
}

} // namespace

void Sky::load(const nlohmann::json& j) {
    groundRadius_ = j.value("planetRadius", groundRadius_);
    topRadius_ = groundRadius_ + j.value("atmosphereHeight", topRadius_ - groundRadius_);
    rayleigh_ = readVec3(j, "rayleighScattering", rayleigh_);
    rayleighH_ = j.value("rayleighScaleHeight", rayleighH_);
    mieScattering_ = j.value("mieScattering", mieScattering_);
    mieAbsorption_ = j.value("mieAbsorption", mieAbsorption_);
    mieH_ = j.value("mieScaleHeight", mieH_);
    mieG_ = j.value("mieG", mieG_);
    ozone_ = readVec3(j, "ozoneAbsorption", ozone_);
    ozoneCenter_ = j.value("ozoneCenter", ozoneCenter_);
    ozoneWidth_ = j.value("ozoneWidth", ozoneWidth_);
    hazeReference_ = j.value("hazeReference", hazeReference_);
    sunIlluminance_ = j.value("sunIlluminance", 3.5f) * readVec3(j, "sunColor", vec3(1.0f));
    sunRadius_ = glm::radians(j.value("sunAngularRadiusDeg", glm::degrees(sunRadius_)));
    skyScale_ = j.value("skyScale", skyScale_);
    multipleScattering_ = j.value("multipleScattering", multipleScattering_);
    moonIlluminance_ = j.value("moonIlluminance", 0.16f) * readVec3(j, "moonColor", vec3(1.0f));
    moonPhase = moonStart_ = j.value("moonPhase", moonStart_);
    if (j.contains("nightSky")) nightSky.load(j.at("nightSky"));
    moonRadius_ = glm::radians(j.value("moonAngularRadiusDeg", glm::degrees(moonRadius_)));
    starBrightness_ = j.value("starBrightness", starBrightness_);
    airglow_ = readVec3(j, "airglow", airglow_);
    poleElevation_ = glm::radians(j.value("starPoleElevationDeg", glm::degrees(poleElevation_)));
    if (j.contains("sunPath")) {
        const auto& s = j.at("sunPath");
        seasonalSun_ = s.value("seasons", seasonalSun_);
        latitude_ = glm::radians(std::clamp(s.value("latitude", glm::degrees(latitude_)), -89.0f, 89.0f));
        axialTilt_ = glm::radians(s.value("axialTilt", glm::degrees(axialTilt_)));
        poleElevation_ = latitude_; // the celestial pole stands as high as the latitude
    }
    if (j.contains("wind")) wind_.load(j.at("wind"));
    if (j.contains("leafFall")) {
        const auto& l = j.at("leafFall");
        leafFall.strength = std::clamp(l.value("strength", leafFall.strength), 0.0f, 5.0f);
        leafFall.cell = std::max(l.value("cell", leafFall.cell), 0.3f);
        leafFall.size = std::clamp(l.value("size", leafFall.size), 0.005f, 0.3f);
        leafFall.fallSpeed = std::max(l.value("fallSpeed", leafFall.fallSpeed), 0.1f);
        leafFall.windFactor = std::clamp(l.value("windFactor", leafFall.windFactor), 0.0f, 2.0f);
        leafFall.range = std::clamp(l.value("range", leafFall.range), 1.0f, 80.0f);
        leafFall.ground = std::clamp(l.value("ground", leafFall.ground), 0.0f, 5.0f);
    }
    if (j.contains("spring")) {
        const auto& p = j.at("spring");
        auto season = [&](const char* key, vec4& v) {
            if (p.contains(key))
                for (int i = 0; i < 4; ++i) v[i] = p.at(key).at(i).get<float>();
        };
        spring.petals = std::clamp(p.value("petals", spring.petals), 0.0f, 5.0f);
        spring.seeds = std::clamp(p.value("seeds", spring.seeds), 0.0f, 5.0f);
        spring.pollen = std::clamp(p.value("pollen", spring.pollen), 0.0f, 5.0f);
        spring.petalCell = std::max(p.value("petalCell", spring.petalCell), 0.2f);
        spring.petalSize = std::clamp(p.value("petalSize", spring.petalSize), 0.003f, 0.2f);
        spring.petalFall = std::max(p.value("petalFall", spring.petalFall), 0.1f);
        spring.petalRange = std::clamp(p.value("petalRange", spring.petalRange), 1.0f, 60.0f);
        spring.seedCell = std::max(p.value("seedCell", spring.seedCell), 0.3f);
        season("seedSeason", spring.seedSeason);
        season("pollenSeason", spring.pollenSeason);
    }
    if (j.contains("snowDrift")) {
        const auto& d = j.at("snowDrift");
        snowDriftStrength = std::clamp(d.value("strength", snowDriftStrength), 0.0f, 5.0f);
        if (d.contains("wind")) snowDriftWind_ = vec2(d.at("wind").at(0).get<float>(), d.at("wind").at(1).get<float>());
        snowDriftHeight_ = std::clamp(d.value("height", snowDriftHeight_), 0.05f, 3.0f);
    }
    sheetLightning = j.value("sheetLightning", sheetLightning); // D-W53
    if (j.contains("aurora")) auroraSettings.load(j.at("aurora"));
    if (j.contains("optics")) {
        const auto& o = j.at("optics");
        rainbowStrength = std::max(o.value("rainbow", rainbowStrength), 0.0f);
        haloStrength = std::max(o.value("halo", haloStrength), 0.0f);
        diamondDust = std::clamp(o.value("diamondDust", diamondDust), 0.0f, 1.0f);
    }
    if (j.contains("snowTracks")) {
        const auto& t = j.at("snowTracks");
        snowTracks_.compaction = std::clamp(t.value("compaction", snowTracks_.compaction), 0.0f, 1.0f);
        snowTracks_.rim = t.value("rim", snowTracks_.rim);
    }
    if (j.contains("interaction")) {
        const auto& i = j.at("interaction");
        InteractionSettings& s = interaction_;
        s.texel = std::max(i.value("texel", s.texel), 0.05f);
        s.push = i.value("push", s.push);
        s.lean = i.value("lean", s.lean);
        s.recover = std::max(i.value("recover", s.recover), 0.05f);
        s.flattenRate = i.value("flattenRate", s.flattenRate);
        s.flattenRecover = std::max(i.value("flattenRecover", s.flattenRecover), 0.05f);
    }
    if (j.contains("cloudVolume")) {
        const auto& c = j.at("cloudVolume");
        CloudVolumeSettings& v = cloudVolume_;
        v.steps = std::clamp(c.value("steps", v.steps), 0, 256);
        v.lightSteps = std::clamp(c.value("lightSteps", v.lightSteps), 1, 16);
        v.blend = std::clamp(c.value("blend", v.blend), 0.02f, 1.0f);
        v.extinction = std::max(c.value("extinction", v.extinction), 0.0f);
        v.billowSize = std::max(c.value("billowSize", v.billowSize), 10.0f);
        v.detailSize = std::max(c.value("detailSize", v.detailSize), 5.0f);
        v.erosion = std::clamp(c.value("erosion", v.erosion), 0.0f, 2.0f);
        v.lightLength = std::clamp(c.value("lightLength", v.lightLength), 0.05f, 3.0f);
        v.diffuse = std::max(c.value("diffuse", v.diffuse), 0.0f);
        v.diffuseFade = std::max(c.value("diffuseFade", v.diffuseFade), 0.0f);
        refreshClouds();
    }
    if (j.contains("precipitation")) {
        const auto& p = j.at("precipitation");
        PrecipitationLook& q = precip_;
        if (p.contains("rain")) {
            const auto& r = p.at("rain");
            q.rainCell = readVec3(r, "cell", q.rainCell);
            q.rainDensity = r.value("density", q.rainDensity);
            q.rainSpeed = r.value("fallSpeed", q.rainSpeed);
            q.rainWind = r.value("windFactor", q.rainWind);
            q.rainLength = r.value("streakLength", q.rainLength);
            q.rainRadius = r.value("dropRadius", q.rainRadius);
            q.rainRange = r.value("range", q.rainRange);
            q.rainOpacity = r.value("opacity", q.rainOpacity);
        }
        if (p.contains("snow")) {
            const auto& s = p.at("snow");
            q.snowCell = readVec3(s, "cell", q.snowCell);
            q.snowDensity = s.value("density", q.snowDensity);
            q.snowSpeed = s.value("fallSpeed", q.snowSpeed);
            q.snowWind = s.value("windFactor", q.snowWind);
            q.snowRadius = s.value("flakeRadius", q.snowRadius);
            q.snowWobble = s.value("wobble", q.snowWobble);
            q.snowRange = s.value("range", q.snowRange);
        }
        q.mapTexel = p.value("mapTexel", q.mapTexel);
        q.solidTolerance = p.value("solidTolerance", q.solidTolerance);
        q.plantTolerance = p.value("plantTolerance", q.plantTolerance);
        q.wetDarkening = p.value("wetDarkening", q.wetDarkening);
        q.puddles = p.value("puddles", q.puddles);
        q.wetReflection = p.value("wetReflection", q.wetReflection);
        q.puddleScale = p.value("puddleScale", q.puddleScale);
        q.snowAlbedo = readVec3(p, "snowAlbedo", q.snowAlbedo);
        q.snowPatchScale = p.value("snowPatchScale", q.snowPatchScale);
        q.snowLineWidth = std::max(p.value("snowLineWidth", q.snowLineWidth), 1.0f);
        if (p.contains("ripples")) {
            const auto& r = p.at("ripples");
            q.rippleCell = std::max(r.value("cell", q.rippleCell), 0.05f);
            q.rippleSpeed = std::max(r.value("speed", q.rippleSpeed), 0.01f);
            q.rippleLife = std::max(r.value("life", q.rippleLife), 0.05f);
            q.rippleSlope = std::max(r.value("slope", q.rippleSlope), 0.0f);
        }
        if (p.contains("shafts")) {
            const auto& s = p.at("shafts");
            q.shaftExtinction = std::max(s.value("extinction", q.shaftExtinction), 0.0f);
            q.shaftStart = std::max(s.value("start", q.shaftStart), 0.0f);
            q.shaftRange = std::max(s.value("range", q.shaftRange), 100.0f);
        }
        if (p.contains("hail")) {
            const auto& h = p.at("hail");
            q.hailCell = std::max(h.value("cell", q.hailCell), 0.2f);
            q.hailDensity = std::clamp(h.value("density", q.hailDensity), 0.0f, 1.0f);
            q.hailSpeed = std::max(h.value("fallSpeed", q.hailSpeed), 1.0f);
            q.hailWind = h.value("windFactor", q.hailWind);
            q.hailRadius = std::max(h.value("radius", q.hailRadius), 0.001f);
            q.hailRange = std::max(h.value("range", q.hailRange), 1.0f);
        }
        if (p.contains("splash")) {
            const auto& s = p.at("splash");
            q.splashDuration = std::max(s.value("duration", q.splashDuration), 0.01f);
            q.splashRadius = std::max(s.value("radius", q.splashRadius), 0.001f);
            q.splashOpacity = std::max(s.value("opacity", q.splashOpacity), 0.0f);
            q.splashRange = std::max(s.value("range", q.splashRange), 0.1f);
        }
    }
}

float Sky::turbidity(const AtmosphereState& w) const {
    return std::clamp(w.hazeDensity / std::max(hazeReference_, 1e-6f), 0.3f, 12.0f);
}

vec3 Sky::transmittance(float h, float mu, float turb) const {
    const float r = groundRadius_ + std::max(h, 1.0f);
    const float disc = r * r * (mu * mu - 1.0f);
    if (mu < 0.0f && disc + groundRadius_ * groundRadius_ >= 0.0f) return vec3(0.0f); // hits the ground
    const float d = -r * mu + std::sqrt(std::max(disc + topRadius_ * topRadius_, 0.0f));
    constexpr int N = 64;
    vec3 tau(0.0f);
    for (int i = 0; i < N; ++i) {
        // Quadratic sample distribution: dense near the start, where the air is densest.
        const float a = static_cast<float>(i) / N, b = static_cast<float>(i + 1) / N;
        const float t = d * (a + b) * 0.5f * (a + b) * 0.5f;
        const float dt = d * (b * b - a * a);
        const float ri = std::sqrt(r * r + t * t + 2.0f * r * mu * t);
        const float hi = ri - groundRadius_;
        const float dO = std::max(0.0f, 1.0f - std::abs(hi - ozoneCenter_) / ozoneWidth_);
        tau += dt * (rayleigh_ * std::exp(-hi / rayleighH_) + (mieScattering_ + mieAbsorption_) * turb * std::exp(-hi / mieH_) +
                     ozone_ * dO);
    }
    return glm::exp(-tau);
}

void Sky::setStrikeFinder(StrikeFinder finder) {
    if (aimed_.valid()) aimed_.wait(); // it reads the old terrain
    aimed_ = {};
    aiming_ = false;
    strikeFinder_ = std::move(finder);
}

bool Sky::petalTime() const {
    if (spring.petals <= 0.0f) return false;
    for (const Phenology& b : pheno_.bands)
        if (b.bloom > 0.0f) return true;
    return false;
}

float Sky::springSeason(vec4 s) const {
    const float c = std::clamp((ground_ - datum_ - phenoParams_.bandBase) / phenoParams_.bandStep, 0.0f, static_cast<float>(PhenologyProfile::SIZE - 1));
    const int i = std::min(static_cast<int>(c), PhenologyProfile::SIZE - 2);
    const float gdd = glm::mix(pheno_.bands[i].gdd, pheno_.bands[i + 1].gdd, c - static_cast<float>(i));
    return smoothstep(s.x, s.y, gdd) * (1.0f - smoothstep(s.z, s.w, gdd));
}

void Sky::aimStrike(float dist, float bearingDeg) {
    const float a = glm::radians(bearingDeg);
    const dvec2 leader(observer_.x + std::sin(a) * dist, observer_.z - std::cos(a) * dist);
    if (aimed_.valid()) aimed_.wait();
    aimed_ = strikeFinder_ ? strikeFinder_(leader, dist) : std::future<StrikeSite>();
    aimedSite_ = {dvec3(leader.x, ground_ - 30.0f, leader.y), ground_, false};
    aiming_ = true;
}

bool Sky::placeStrike() {
    if (aimed_.valid()) {
        if (aimed_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        aimedSite_ = aimed_.get();
    }
    aiming_ = false;
    const float dist = static_cast<float>(glm::length(dvec2(aimedSite_.position.x - observer_.x, aimedSite_.position.z - observer_.z)));
    strike_.count++;
    strike_.position = aimedSite_.position;
    strike_.object = aimedSite_.object;
    strike_.distance = dist;
    strike_.strength = std::clamp(1500.0f / (dist + 500.0f), 0.15f, 1.6f);
    rng_ = rng_ * 1664525u + 1013904223u;
    strike_.seed = rng_;
    strikeAge_ = 0.0f;
    return true;
}

void Sky::forceStrike(float distance, float bearingDeg, bool hold) {
    forced_ = {true, hold, false, std::max(distance, 30.0f), bearingDeg};
}

void Sky::setPushers(const std::vector<PlantPusher>& pushers) {
    pushers_ = pushers;
    if (pushers_.size() > 16) {
        auto dist = [&](const PlantPusher& p) { return glm::length(dvec2(p.position.x - observer_.x, p.position.z - observer_.z)); };
        std::partial_sort(pushers_.begin(), pushers_.begin() + 16, pushers_.end(),
                          [&](const PlantPusher& a, const PlantPusher& b) { return dist(a) < dist(b); });
        pushers_.resize(16);
    }
}

// CPU twin of the snow part of interaction.comp (same rule, same texels).
void Sky::updateSnowTracks() {
    constexpr int N = 256;
    if (track_.empty()) {
        track_.assign(N * N, 0.0f);
        trackCell_.assign(N * N, ivec2(INT32_MIN));
    }
    const float texel = interaction_.texel;
    const float press = snowDepth_ * (1.0f - snowTracks_.compaction);
    auto apply = [&](int idx, ivec2 cell) -> float& {
        if (trackCell_[idx] != cell) {
            trackCell_[idx] = cell;
            track_[idx] = 0.0f;
        }
        return track_[idx];
    };
    auto settle = [&](float t) {
        if (t > 0.0f) t = std::max(t - freshSnow_, 0.0f);
        return std::clamp(t, -snowTracks_.rim * snowDepth_, press);
    };
    for (int i = 0; i < N * N; ++i) track_[i] = settle(track_[i]); // fill and follow melting (65k floats)
    if (snowDepth_ <= 0.0f) return;
    for (const PlantPusher& p : pushers_) {
        if (!p.grounded) continue;
        const float r = p.radius;
        const ivec2 lo = ivec2(glm::floor(dvec2(p.position.x - 1.6 * r, p.position.z - 1.6 * r) / static_cast<double>(texel)));
        const ivec2 hi = ivec2(glm::floor(dvec2(p.position.x + 1.6 * r, p.position.z + 1.6 * r) / static_cast<double>(texel)));
        for (int z = lo.y; z <= hi.y; ++z)
            for (int x = lo.x; x <= hi.x; ++x) {
                const ivec2 cell(x, z), rel = cell - interactionBase_;
                if (rel.x < 0 || rel.y < 0 || rel.x >= N || rel.y >= N) continue;
                const int idx = ((x % N + N) % N) + N * ((z % N + N) % N);
                float& t = apply(idx, cell);
                const float d = static_cast<float>(glm::length(dvec2((x + 0.5) * texel - p.position.x, (z + 0.5) * texel - p.position.z)));
                const float core = 1.0f - glm::smoothstep(0.6f * r, 0.9f * r, d);
                const float ring = glm::smoothstep(0.7f * r, 1.0f * r, d) * (1.0f - glm::smoothstep(1.0f * r, 1.5f * r, d));
                t = std::max(t, press * core);
                if (t <= 0.0f) t = std::min(t, -snowTracks_.rim * snowDepth_ * ring);
            }
    }
}

float Sky::snowTrackAt(dvec3 w) const {
    if (track_.empty()) return 0.0f;
    constexpr int N = 256;
    const ivec2 cell(glm::floor(dvec2(w.x, w.z) / static_cast<double>(interaction_.texel)));
    const int idx = ((cell.x % N + N) % N) + N * ((cell.y % N + N) % N);
    return trackCell_[idx] == cell ? track_[idx] : 0.0f;
}

float Sky::snowDepthAt(dvec3 w) const { return std::max(snowDepth_ - snowTrackAt(w), 0.0f); }

void Sky::setHurricane(const Hurricanes::Here& h, float reach) {
    if (!h || h.distance > 2.2f * reach) {
        hurricane_ = vec4(0.0f);
        hurricaneLook_.w = 0.0f;
        return;
    }
    const float t = std::clamp((h.strength - 0.3f) / 0.25f, 0.0f, 1.0f); // as Hurricanes::shape
    hurricane_ = vec4(static_cast<float>(h.eye.x), static_cast<float>(h.eye.y), h.radius, h.strength);
    hurricaneLook_ = vec4(h.spin, h.turn, reach, t * t * (3.0f - 2.0f * t));
}

// Flashes of the storms beyond the horizon (D-W53): one every few seconds, most flicker several times.
void Sky::updateFarStorm(float dt, const AtmosphereState& w) {
    auto next = [&] {
        farRng_ = farRng_ * 1664525u + 1013904223u;
        return static_cast<float>(farRng_ >> 8) / 16777216.0f;
    };
    auto light = [&](const FarStorm& s) {
        farNow_ = s;
        const float km = s.distance * 0.001f;
        farLight_ = 0.5f + 0.5f * next();
        farLight_ *= std::min(45.0f / km, 1.5f) * std::clamp((130.0f - km) / 30.0f, 0.0f, 1.0f);
        farPlace_ = vec2((next() - 0.5f) * 11000.0f, 3000.0f + 5000.0f * next());
    };
    if (farForced_.distance > 0.0f) {
        light(farForced_);
        farLight_ = std::min(45.0f / (farForced_.distance * 0.001f), 1.5f);
        farPlace_ = vec2(-1500.0f, 5200.0f);
        farSeed_ = 17.0f;
        farForced_ = {};
        return;
    }
    if (farHold_) return;
    farLight_ *= std::exp(-dt * 7.0f);
    // The nearer one; close storms are drawn as clouds with bolts of their own.
    const FarStorm* pick = nullptr;
    for (const FarStorm& s : farStorms_)
        if (s.distance > 15000.0f && s.distance < 130000.0f && (!pick || s.distance < pick->distance)) pick = &s;
    if (!pick || w.storm > 0.3f) {
        farPulses_ = 0;
        return;
    }
    farTimer_ -= dt;
    if (farTimer_ > 0.0f) return;
    if (farPulses_ > 0) { // the same cloud flickers on
        --farPulses_;
        farLight_ = std::max(farLight_, 0.4f) * (0.8f + 0.5f * next());
        farLight_ = std::min(farLight_, 1.2f);
    } else {
        light(*pick);
        farPulses_ = static_cast<int>(next() * 3.6f);
        farSeed_ = std::floor(next() * 4.0f) * 13.0f + 5.0f; // the storm has a few cells
    }
    farTimer_ = farPulses_ > 0 ? 0.06f + 0.16f * next() : 2.0f - 5.0f * std::log(std::max(next(), 1e-3f));
}

void Sky::update(float dt, float hour, const AtmosphereState& w) {
    meteors_.update(dt, nightSky, nightDarkness(hour), yearPhase_, starPole(), starTurn(hour));
    const float lat = latitudeDegrees();
    auroraLatitude_ = std::abs(auroraLatitude_ - lat) > 4.0f ? lat : auroraLatitude_ + (lat - auroraLatitude_) * std::min(dt * 0.1f, 1.0f);
    const vec2 wind = windVector(w);
    wind_.update(freezeDrift ? 0.0f : dt, w); // gusts stand still in scripts (identical images), like the clouds
    const vec2 windHere = wind_.localMean(observer_); // bent by the terrain (D-W34): carries rain and snow
    snowRun_ = glm::mod(snowRun_ + windHere * dt, vec2(1.0e5f));
    // Interaction map window (256 texels) around the observer; the shader clears texels that enter it.
    frameDt_ = std::clamp(dt, 0.0f, 0.25f);
    // Cloud map (D-W12): after a jump of the camera the old directions show the wrong clouds, after a jump of the sun
    // (time set by hand, D-R22) the old light. mapSun_ follows the sun as slowly as the blended map does.
    const vec3 sun = sunDirection(hour);
    mapSun_ += (sun - mapSun_) * (cloudVolume_.blend / 16.0f);
    const bool sunJumped = glm::length(sun - mapSun_) > 0.15f;
    if (sunJumped) mapSun_ = sun;
    const dvec3 cameraMove = observer_ - lastObserver_;
    if (glm::length(cameraMove) > 300.0 || sunJumped) refreshClouds();
    else if (cloudRefresh_ > 0) --cloudRefresh_;
    lastObserver_ = observer_;
    const vec2 driftBefore = cloudDrift_;
    interactionValid_ = interactionHasBase_; // the map holds data from the previous frame
    interactionHasBase_ = true;
    interactionPrevBase_ = interactionBase_;
    interactionBase_ = ivec2(glm::floor(dvec2(observer_.x, observer_.z) / static_cast<double>(interaction_.texel))) - 128;
    // Snow tracks: fresh snow of this frame fills them (D-W10).
    snowDepth_ = std::max(w.snowDepth, 0.0f);
    freshSnow_ = std::max(snowDepth_ - lastSnowDepth_, 0.0f);
    lastSnowDepth_ = snowDepth_;
    updateSnowTracks();
    // Clouds drift with the wind (stronger aloft); the fog noise drifts with the surface wind.
    if (!freezeDrift) {
        cloudDrift_ += wind * 3.0f * dt;
        fogDrift_ += wind * dt;
    }
    // Keep the drift bounded (the shaders use it as noise offset; float precision).
    for (vec2* v : {&cloudDrift_, &fogDrift_})
        for (int i = 0; i < 2; ++i) (*v)[i] = std::fmod((*v)[i], 1.0e6f);
    // Where this frame's cloud points were last frame, relative to the cameras: density is sampled at p + drift.
    const vec2 drift = cloudDrift_ - driftBefore;
    cloudMotion_ = glm::length(drift) > 300.0f || glm::length(cameraMove) > 300.0
                       ? vec3(0.0f) // wrapped drift or a jump: the map is refreshed anyway
                       : vec3(drift.x, 0.0f, drift.y) + vec3(cameraMove);

    // Precipitation particles move with the fall velocity (rain drops take up part of the wind, snow all of it).
    // Offsets in cells, wrapped to a multiple of the shader's hash period (PRECIP_PERIOD in weather.glsl).
    rainVelocity_ = vec3(windHere.x * precip_.rainWind, -precip_.rainSpeed, windHere.y * precip_.rainWind);
    const vec3 snowVelocity(windHere.x * precip_.snowWind, -precip_.snowSpeed, windHere.y * precip_.snowWind);
    constexpr float PERIOD = 1024.0f;
    rainOffset_ = glm::mod(rainOffset_ + rainVelocity_ * dt / precip_.rainCell, vec3(PERIOD));
    // Snow flakes also drift slowly in gusts: the wobble is added per flake in the shader.
    snowOffset_ = glm::mod(snowOffset_ + snowVelocity * dt / precip_.snowCell, vec3(PERIOD));

    const vec3 hailVelocity(windHere.x * precip_.hailWind, -precip_.hailSpeed, windHere.y * precip_.hailWind);
    const bool petals = petalTime();
    const vec3 leafVelocity(windHere.x * leafFall.windFactor, -(petals ? spring.petalFall : leafFall.fallSpeed), windHere.y * leafFall.windFactor);
    leafOffset_ = glm::mod(leafOffset_ + leafVelocity * dt / (petals ? spring.petalCell : leafFall.cell), vec3(PERIOD));
    seedOffset_ = glm::mod(seedOffset_ + vec3(windHere.x * 0.85f, -0.2f, windHere.y * 0.85f) * dt / spring.seedCell, vec3(PERIOD));
    leafRun_ = glm::mod(leafRun_ + windHere * 0.35f * dt, vec2(1.0e5f));
    hailOffset_ = glm::mod(hailOffset_ + hailVelocity * dt / precip_.hailCell, vec3(PERIOD));

    updateFarStorm(dt, w);
    // Lightning: random flashes, each a short double flicker. The place of a bolt is searched beforehand (D-W35).
    strikeAge_ = std::min(strikeAge_ + (hold_ ? 0.0f : dt), 1e6f);
    if (forced_.pending) {
        if (!forced_.aimed) aimStrike(forced_.distance, forced_.bearing);
        forced_.aimed = true;
        if (!placeStrike()) return;
        flash_ = 1.0f;
        hold_ = forced_.hold;
        if (hold_) strikeAge_ = 0.35f; // the sparks are out
        restrike_ = false;
        forced_ = {};
    }
    if (hold_) return;
    flash_ *= std::exp(-dt * 9.0f);
    if (w.storm > 0.01f) {
        auto next = [&] {
            rng_ = rng_ * 1664525u + 1013904223u;
            return static_cast<float>(rng_ >> 8) / 16777216.0f;
        };
        if (!restrike_ && !aiming_) {
            // Next bolt: 300 m .. 8 km around the observer, near strikes rarer (uniform over the area would put most of
            // them far away; sqrt keeps a few close ones). Now and then one right beside the observer.
            const bool close = next() < 0.05f;
            const float dist = close ? 70.0f + 230.0f * next() : 300.0f + 7700.0f * std::sqrt(next());
            aimStrike(dist, next() * 360.0f);
        }
        flashTimer_ -= dt;
        if (flashTimer_ <= 0.0f && (restrike_ || placeStrike())) {
            const float u = next();
            flash_ = 1.0f;
            // Mean interval shrinks with storm strength (about 10 s at 0.5, 5 s at 1).
            flashTimer_ = -std::log(std::max(u, 1e-4f)) * 5.0f / w.storm;
            // About a third of the bolts strike again through the same channel right after.
            restrike_ = !restrike_ && u < 0.35f;
            if (restrike_) flashTimer_ = std::min(flashTimer_, 0.15f);
        }
    } else {
        flashTimer_ = 0.0f;
    }
}

namespace {
// Direction of a body with declination `dec` at hour angle `ha` (0 = due south, rising in the east) seen from
// latitude `lat`: x east, y up, -z north.
constexpr float EARTH_SHADOW = 2.7f;    // radius of the planet's shadow at the moon, in radii of the moon (D-W57; nightsky.glsl)
constexpr float CORONA_LIGHT = 0.03f;  // of the sun, on the ground in a total eclipse
constexpr float SKY_IN_ECLIPSE = 0.018f; // light left in the sky then
vec3 celestialDir(float lat, float dec, float ha) {
    const float east = -std::cos(dec) * std::sin(ha);
    const float north = std::cos(lat) * std::sin(dec) - std::sin(lat) * std::cos(dec) * std::cos(ha);
    const float up = std::sin(lat) * std::sin(dec) + std::cos(lat) * std::cos(dec) * std::cos(ha);
    return glm::normalize(vec3(east, up, -north));
}
} // namespace

AuroraState Sky::aurora() const {
    const float activity = auroraOverride >= 0.0f ? auroraOverride : auroraActivity(auroraSettings, auroraHours_);
    return auroraAt(auroraSettings, activity, auroraLatitude_ > 1e8f ? latitudeDegrees() : auroraLatitude_);
}

vec3 Sky::sunDirection(float hour) const {
    if (!seasonalSun_) return orbitDir((hour - 6.0f) / 12.0f * PI);
    // Declination over the year: lowest at midwinter (phase 0), highest at midsummer.
    const float dec = -axialTilt_ * std::cos(yearPhase_ * 2.0f * PI);
    return celestialDir(latitude_, dec, (hour - 12.0f) / 12.0f * PI);
}

vec3 Sky::moonDirection(float hour) const {
    // The moon lags the sun by its phase (full moon, 0.5, rises at sunset) and sits on the ecliptic half a phase
    // further around the year: the full moon stands high in winter and low in summer.
    if (!seasonalSun_) return orbitDir((hour - 6.0f) / 12.0f * PI - moonPhase * 2.0f * PI);
    const float dec = -axialTilt_ * std::cos((yearPhase_ + moonPhase) * 2.0f * PI);
    return celestialDir(latitude_, dec + moonLatitude_, (hour - 12.0f) / 12.0f * PI - moonPhase * 2.0f * PI);
}

float Sky::nightDarkness(float hour) const {
    return std::max(smoothstep(0.02f, -0.18f, sunDirection(hour).y), 0.5f * eclipse(hour).total); // the brightest stars come out in an eclipse
}

Sky::EclipseLight Sky::eclipse(float hour) const {
    EclipseLight e;
    const float away = std::min(moonPhase, 1.0f - moonPhase), full = std::abs(moonPhase - 0.5f);
    if (away > 0.03f && full > 0.03f) return e;
    const vec3 sun = sunDirection(hour), moon = moonDirection(hour);
    if (full < 0.1f) {
        // Share of the moon in the shadow of the planet, which is EARTH_SHADOW times as wide as the moon.
        const float d = glm::length(moon + sun) / moonRadius_;
        e.moon = 1.0f - smoothstep(EARTH_SHADOW - 1.0f, EARTH_SHADOW + 1.0f, d);
        return e;
    }
    // Two discs: the part of the sun behind the moon.
    const float d = glm::length(moon - sun), a = sunRadius_, b = moonRadius_;
    if (d >= a + b) return e;
    float hidden = 1.0f;
    if (d > std::abs(b - a)) {
        const float x = (d * d + a * a - b * b) / (2.0f * d), y = std::sqrt(std::max(a * a - x * x, 0.0f));
        hidden = (a * a * std::atan2(y, x) - x * y + b * b * std::atan2(y, d - x) - (d - x) * y) / (PI * a * a);
    } else if (b < a) hidden = b * b / (a * a);
    e.sun = std::clamp(1.0f - hidden, 0.0f, 1.0f);
    e.total = 1.0f - smoothstep(0.0f, 0.07f, e.sun);
    return e;
}

vec3 Sky::starPole() const { return glm::normalize(vec3(0.0f, std::sin(poleElevation_), -std::cos(poleElevation_))); }

// Once a day, and once more over the year: every season has its own stars at midnight.
float Sky::starTurn(float hour) const {
    const float turns = hour / 24.0f + (seasonalSun_ ? yearPhase_ : 0.0f);
    return (turns - std::floor(turns)) * 2.0f * PI;
}

SkyLight Sky::light(float hour, float cameraAltitude, const AtmosphereState& w) const {
    SkyLight l;
    l.sunDir = sunDirection(hour);
    l.moonDir = moonDirection(hour);
    const float turb = turbidity(w);
    const float h = std::max(cameraAltitude, 1.0f);
    const float r = groundRadius_ + h;
    const float horizonMu = -std::sqrt(std::max(0.0f, 1.0f - (groundRadius_ / r) * (groundRadius_ / r)));
    // Light of a disc of angular radius `radius` partly below the horizon: transmittance just above the
    // horizon times the visible fraction.
    auto bodyLight = [&](vec3 dir, float radius) {
        const float elev = std::asin(std::clamp(dir.y, -1.0f, 1.0f)) - std::asin(horizonMu);
        const float visible = smoothstep(-radius, radius, elev);
        if (visible <= 0.0f) return vec3(0.0f);
        return transmittance(h, std::max(dir.y, horizonMu + 1e-4f), turb) * visible;
    };
    const EclipseLight e = eclipse(hour); // D-W57
    const vec3 sun = sunIlluminance_ * (e.sun + CORONA_LIGHT * e.total) * bodyLight(l.sunDir, sunRadius_);
    const float moonLit = (0.5f - 0.5f * std::cos(moonPhase * 2.0f * PI)) * (1.0f - 0.97f * e.moon);
    const vec3 moon = moonIlluminance_ * moonLit * glm::mix(vec3(1.0f), vec3(1.4f, 0.55f, 0.3f), e.moon) * bodyLight(l.moonDir, moonRadius_);
    l.moonIsLight = luminance(moon) > luminance(sun);
    l.lightDir = l.moonIsLight ? l.moonDir : l.sunDir;
    l.lightColor = l.moonIsLight ? moon : sun;
    l.day = std::clamp(l.sunDir.y * 4.0f + 0.2f, 0.0f, 1.0f);
    l.seen = e.day();
    return l;
}

AtmosphereUniforms Sky::uniforms(float hour, float cameraAltitude, float fogBaseAltitude, float time,
                                 const AtmosphereState& w, const VolumetricSettings& vol) const {
    const SkyLight l = light(hour, cameraAltitude, w);
    AtmosphereUniforms a{};
    a.sunDir = vec4(l.sunDir, sunRadius_);
    const EclipseLight ecl = eclipse(hour); // D-W57: the air far away still gets sun, so the sky never goes as dark as at night
    const float skySun = ecl.sun >= 1.0f ? 1.0f : SKY_IN_ECLIPSE + (1.0f - SKY_IN_ECLIPSE) * ecl.sun;
    a.sunIlluminance = vec4(sunIlluminance_ * skySun, skyScale_);
    a.eclipse = vec4(ecl.sun, ecl.total, ecl.moon, 1.0f / skySun);
    const float moonLit = (0.5f - 0.5f * std::cos(moonPhase * 2.0f * PI)) * (1.0f - 0.97f * ecl.moon);
    a.moonDir = vec4(l.moonDir, moonLit);
    a.moonIlluminance = vec4(moonIlluminance_, moonRadius_);
    const float turb = turbidity(w);
    a.rayleigh = vec4(rayleigh_, rayleighH_);
    a.mie = vec4(mieScattering_ * turb, mieAbsorption_ * turb, mieH_, mieG_);
    a.ozone = vec4(ozone_, ozoneCenter_);
    a.planet = vec4(groundRadius_, topRadius_, std::max(cameraAltitude, 1.0f), ozoneWidth_);
    a.haze = vec4(w.hazeDensity * heat.haze, w.hazeFalloff, multipleScattering_, 0.7f);
    a.hazeTint = vec4(w.hazeTint, 2000.0f);
    a.fog = vec4(w.fogDensity, fogBaseAltitude + w.fogTop, w.fogFalloff, w.fogNoise);
    a.fogTint = vec4(w.fogTint, 0.45f);
    if (fogSurface_ && place_.mistDensity > w.fogDensity) { // mist over wet ground (D-W32), its map sinks the rest
        a.fog.x = place_.mistDensity;
        a.fog.z = place_.mistFalloff;
        a.fog.w = std::max(w.fogNoise, 0.6f);
        a.fogTint = vec4(w.fogTint * vec3(1.0f, 1.06f, 1.16f), 0.45f); // fine droplets scatter a little bluer
    }
    a.clouds = vec4(std::clamp(w.cloudCover, 0.0f, 1.0f), std::clamp(w.cloudDensity, 0.0f, 1.0f), w.cloudBase + datum_,
                    w.cloudThickness);
    a.cloudType = vec4(w.cloudCumulus, w.cloudStratus, w.cloudCirrus, std::fmod(time, 10000.0f));
    a.wind = vec4(cloudDrift_, w.windSpeed, w.windGust);
    a.weather = vec4(w.rain, w.snow, w.wetness, w.snowCover);
    const float night = nightDarkness(hour);
    // Flash: the global part (sky, clouds, ambient) is weaker for distant strikes.
    a.storm = vec4(w.storm, flash_ * strike_.strength, starBrightness_, night);
    a.airglow = vec4(airglow_, 0.0f);
    // Celestial pole towards the north (-z), stars turn once per day.
    a.starAxis = vec4(starPole(), starTurn(hour));
    // Moonless nights: the eye gets used to the dark, the stars light the ground a little; clouds take most of it.
    const float moonHere = moonLit * smoothstep(-0.03f, 0.25f, l.moonDir.y);
    a.nightLook = vec4(nightSky.milkyWay * (1.0f - ecl.total), nightSky.starlight * night * (1.0f - 0.7f * moonHere) * (1.0f - 0.6f * std::clamp(w.cloudCover * w.cloudDensity, 0.0f, 1.0f)),
                       (1.0f - 0.8f * moonHere) * (1.0f - 0.97f * ecl.total), 0.0f);
    const Meteors::Trail& m = meteors_.trail();
    a.meteorFrom = vec4(m.from, m.progress);
    a.meteorTo = vec4(m.to, underground ? 0.0f : m.brightness);
    a.volume = vec4(static_cast<float>(std::max(vol.steps, 0)), vol.range, place_.haze, std::fmod(time, 10000.0f));
    // The sun shadow map (512 texels) covers the volumetric range around the camera with some margin.
    a.fogBase = vec4(fogDrift_, vol.range * 2.2f / 512.0f, 0.0f);

    // Falling leaves (D-W36): the most that can fall at any altitude band; the shader takes the rate of the place.
    float shed = 0.0f;
    const float gale = smoothstep(9.0f, 16.0f, glm::length(wind_.localMean(observer_)) * (1.0f + wind_.gustiness()));
    for (const Phenology& b : pheno_.bands)
        shed = std::max({shed, smoothstep(0.3f, 0.9f, b.autumn) * smoothstep(0.0f, 0.08f, b.leafCover) * (0.25f + 3.0f * b.leafCover * (1.0f - b.leafCover)),
                         0.12f * b.leafCover * gale});
    a.leafLook = vec4(leafFall.cell, leafFall.size, leafFall.range, leafFall.strength);
    a.leafOffset = vec4(leafOffset_, underground ? 0.0f : std::min(shed * leafFall.strength, 1.0f));
    a.leafSpeed = vec4(leafFall.fallSpeed, leafFall.windFactor, leafFall.ground * smoothstep(0.5f, 0.2f, w.wetness) * smoothstep(0.3f, 0.05f, w.snowCover), 0.0f);
    a.leafRun = vec4(leafRun_, 0.0f, 0.0f);
    if (petalTime()) { // the same grid carries petals (D-W37); leaves torn off by a storm wait until the bloom is over
        float bloom = 0.0f;
        for (const Phenology& b : pheno_.bands) bloom = std::max(bloom, b.bloom);
        a.leafLook = vec4(spring.petalCell, spring.petalSize, spring.petalRange, spring.petals);
        a.leafOffset.w = underground ? 0.0f : std::min(bloom * spring.petals, 1.0f);
        a.leafSpeed = vec4(spring.petalFall, leafFall.windFactor, 0.0f, 0.0f);
        a.leafRun.z = 1.0f;
    }
    // Dry air by day carries seeds and pollen; rain washes them out.
    const float airborne = underground ? 0.0f : smoothstep(0.02f, 0.12f, sunDirection(hour).y) * smoothstep(0.45f, 0.15f, w.wetness) *
                                                    smoothstep(0.05f, 0.0f, w.rain + w.snow);
    const float breeze = glm::length(wind_.localMean(observer_));
    a.seedOffset = vec4(seedOffset_, spring.seedCell);
    a.springAir = vec4(std::min(spring.seeds * springSeason(spring.seedSeason) * meadow * airborne * smoothstep(0.5f, 3.0f, breeze), 1.0f),
                       spring.pollen * springSeason(spring.pollenSeason) * airborne, 0.0f, 0.0f);

    const PrecipitationLook& p = precip_;
    const float rain = std::clamp(w.rain, 0.0f, 1.0f), snow = std::clamp(w.snow, 0.0f, 1.0f);
    // More intensity = more particles per cell (and slightly more opaque streaks in heavy rain).
    a.rainCell = vec4(p.rainCell, p.rainDensity * std::sqrt(rain));
    a.rainOffset = vec4(rainOffset_, p.rainRange);
    a.rainShape = vec4(rainVelocity_, p.rainLength);
    a.snowCell = vec4(p.snowCell, p.snowDensity * std::sqrt(snow));
    a.snowOffset = vec4(snowOffset_, p.snowRange);
    a.precipLook = vec4(p.snowRadius, p.snowWobble, p.rainRadius, p.rainOpacity * (0.6f + 0.4f * rain));
    const bool mapNeeded = rain + snow + w.wetness + w.snowCover + w.treeSnow + w.hail + w.hailCover + place_.dew + after.x + after.z + a.leafLook.w * a.leafOffset.w +
                               (sandStorm ? sandStorm->look().strength + sandStorm->look().drift : 0.0f) > 1e-3f;
    a.precipMap = vec4(p.mapTexel, p.solidTolerance, p.plantTolerance, mapNeeded ? 1.0f : 0.0f);
    a.surfaceWet = vec4(p.wetDarkening, p.puddles, p.wetReflection, p.puddleScale);
    a.snowSurface = vec4(p.snowAlbedo, p.snowPatchScale);
    // Rings must fit into the 3 x 3 cells a pixel looks at: the radius at the end of the life stays below a cell.
    a.ripples = vec4(p.rippleCell, std::min(p.rippleSpeed, 0.9f * p.rippleCell / p.rippleLife), p.rippleLife,
                     p.rippleSlope);
    a.splash = vec4(p.splashDuration, p.splashRadius, p.splashOpacity, p.splashRange);
    const CloudVolumeSettings& cv = cloudVolume_;
    a.cloudMapParams = vec4(static_cast<float>(cv.steps), cloudRefresh_ > 0 ? 1.0f : cv.blend, cv.extinction,
                            static_cast<float>(cv.lightSteps));
    a.cloudShape = vec4(cv.billowSize, cv.detailSize, cv.erosion, cv.lightLength);
    a.cloudLight = vec4(cv.diffuse, cv.diffuseFade, 0.0f, 0.0f);
    a.cloudMotion = vec4(cloudMotion_, 0.0f);
    // Fronts (D-W13). Without the simulation every sample is the local state.
    float maxCover = 0.0f, maxRain = 0.0f;
    FrontProfile::Sample localSample;
    localSample.cover = std::clamp(w.cloudCover, 0.0f, 1.0f);
    localSample.density = std::clamp(w.cloudDensity, 0.0f, 1.0f);
    localSample.cumulus = w.cloudCumulus;
    localSample.stratus = w.cloudStratus;
    localSample.cirrus = w.cloudCirrus;
    localSample.rain = std::max(w.rain, w.snow);
    for (int i = 0; i < FrontProfile::SIZE; ++i) {
        const FrontProfile::Sample& s = frontSet_ ? front_.samples[i] : localSample;
        a.frontClouds[i] = vec4(s.cover, s.density, s.cumulus, s.stratus);
        a.frontMore[i] = vec4(s.cirrus, s.rain, 0.0f, 0.0f);
        maxCover = std::max(maxCover, s.cover * s.density);
        maxRain = std::max(maxRain, s.rain);
    }
    a.rainShafts = vec4(precip_.shaftExtinction, precip_.shaftStart, precip_.shaftRange, maxRain);
    a.frontAxis = vec4(front_.axis, front_.step, maxCover);
    a.frontOrigin = vec4(static_cast<float>(frontOrigin_.x), static_cast<float>(frontOrigin_.y), 0.0f, 0.0f);
    // Terrain and clouds (D-W23).
    a.oroGrid = vec4(0.0f);
    if (oro_ && oro_->active() && oro_->strongest() > oro_->params.threshold) {
        const OrographyParams& o = oro_->params;
        a.oroGrid = vec4(vec2(oro_->corner()), 1.0f / Orography::CELL, 1.0f);
        a.oroEffect = vec4(o.threshold, o.cloudUp, o.cloudDown, std::clamp((oroHumidity_ - 0.3f) / 0.4f, 0.0f, 1.0f));
        a.oroRain = vec4(o.rainUp, o.rainDown, 0.0f, 0.0f);
        static_assert(sizeof(a.oroLift) == sizeof(oro_->packed()));
        std::memcpy(a.oroLift, oro_->packed().data(), sizeof(a.oroLift));
    }
    // Fog in valleys (D-W24).
    a.fogPool = vec4(0.0f);
    a.fogPoolRange = vec4(0.0f, 0.0f, datum_, 0.0f);
    if (fogSurface_ && a.fog.x > 0.0f) {
        a.fogPool = vec4(vec2(fogSurface_->corner), 1.0f / fogSurface_->cell, 1.0f);
        a.fogPoolRange = vec4(fogSurface_->base, fogSurface_->unit, datum_, 0.0f);
        static_assert(sizeof(a.fogPoolTop) == sizeof(fogSurface_->packed));
        std::memcpy(a.fogPoolTop, fogSurface_->packed.data(), sizeof(a.fogPoolTop));
    }
    // Clouds of single mountains (D-W31).
    const float banners = mountains_ ? mountains_->bannerStrength(w) : 0.0f, bands = mountains_ ? mountains_->bandStrength(w) : 0.0f;
    if (banners > 0.01f || bands > 0.01f) {
        const MountainClouds& m = *mountains_;
        a.mountainGrid = vec4(vec2(m.corner()), 1.0f / MountainClouds::CELL, bands);
        a.mountainRange = vec4(m.base(), m.unit(), m.valley(), m.relief());
        a.mountainWind = vec4(m.params.bannerLength, banners, mountainRange_, 0.0f);
        std::vector<MountainClouds::Peak> peaks = m.peaks();
        std::sort(peaks.begin(), peaks.end(), [&](const auto& p, const auto& q) {
            return glm::length(p.xz - mountainObserver_) > glm::length(q.xz - mountainObserver_);
        });
        for (size_t i = 0; i < peaks.size() && i < MountainClouds::PEAKS; ++i)
            a.mountainPeaks[i] = vec4(static_cast<float>(peaks[i].xz.x), peaks[i].y, static_cast<float>(peaks[i].xz.y), peaks[i].strength);
        static_assert(sizeof(a.mountainHeight) == sizeof(m.packed()));
        std::memcpy(a.mountainHeight, m.packed().data(), sizeof(a.mountainHeight));
    }
    static_assert(sizeof(a.fireflies) == FIREFLIES * sizeof(vec4));
    for (size_t i = 0; i < fireflies_.size() && i < FIREFLIES; ++i) a.fireflies[i] = fireflies_[i];
    static_assert(sizeof(AtmosphereUniforms) <= 16384); // the size every Vulkan device supports for uniform buffers
    if (const AuroraState au = aurora(); au.intensity > 0.0f && night > 0.0f) {
        a.aurora = vec4(au.offsetKm, au.intensity, au.halfWidthKm, std::fmod(time, 10000.0f));
        a.auroraAxis = vec4(0.0f, latitude_ >= 0.0f ? -1.0f : 1.0f, au.activity, auroraSettings.brightness);
    }
    // Rainbows and halos (D-W28). Diamond dust: hard frost near the ground, humid, calm air without fog.
    const float cold = w.temperature - w.lapseRate * (ground_ - datum_);
    const float dust = smoothstep(-8.0f, -15.0f, cold) * smoothstep(0.5f, 0.75f, w.humidity) * smoothstep(6.0f, 2.0f, w.windSpeed);
    a.heat = vec4(underground ? 0.0f : heat.shimmer, heat.eyeHeight, heat.deflection, 0.0f);
    a.devil = vec4(vec3(heat.devil.foot - observer_), heat.devil.alive && !underground ? heat.devil.strength : 0.0f);
    a.devilShape = vec4(heat.devil.radius, heat.devil.height, heat.devil.spin, heat.devil.seed);
    a.devilColor = vec4(heat.devil.color, 0.0f);
    if (sandStorm) { // D-W42
        const SandStorm::Look& d = sandStorm->look();
        const SandStorm::Params& q = sandStorm->params;
        // Dust scatters most of the light, red more than blue: a pale version of the soil it comes from.
        const vec3 soil = d.color / std::max({d.color.r, d.color.g, d.color.b, 0.05f});
        a.dust = vec4(d.past, d.axis, underground ? 0.0f : d.strength);
        a.dustShape = vec4(q.height, q.ground, q.body, d.ground);
        a.dustBody = vec4(q.length, d.rest, d.side, q.width);
        a.dustColor = vec4(glm::mix(vec3(0.92f, 0.70f, 0.44f), 0.92f * soil, 0.45f), underground ? 0.0f : d.drift);
        a.dustHere = vec4(underground ? 0.0f : d.above, d.time, q.speed, q.groundHeight);
    }
    if (tornado && tornado->look().strength > 0.0f && !underground) { // D-W43
        const Tornado::Look& t = tornado->look();
        const WindField::Vortex v = tornado->vortex();
        a.twister = vec4(vec3(t.foot - observer_), t.strength);
        a.twisterShape = vec4(t.radius, t.top, t.reach, t.spin);
        a.twisterLook = vec4(t.color, t.water);
        a.twisterLean = vec4(t.lean, t.dust, t.rope);
        a.twisterWind = vec4(v.speed, v.radius, v.reach, 0.0f);
        const vec2 over = vec2(t.lean) * std::max(w.cloudBase + datum_ - static_cast<float>(t.foot.y), 0.0f);
        a.twisterTop = vec4(vec2(t.foot.x, t.foot.z) + over, 0.0f, 0.0f);
    }
    a.after = underground ? vec4(0.0f, after.y, after.z, 0.0f) : after;
    // Blowing snow (D-W34): dry, loose snow of some depth; where the wind is strong enough, the shader decides.
    a.snowDrift = vec4(snowRun_, snowDriftStrength * smoothstep(0.02f, 0.08f, snowDepth_) * smoothstep(0.5f, -2.0f, cold), snowDriftHeight_);
    a.optics = vec4(rainbowStrength, haloStrength, diamondDust * dust, place_.dew);
    // Ice and hoarfrost (D-W25).
    float any = 0.0f;
    for (int i = 0; i < FrostProfile::SIZE; ++i) {
        a.frostBands[i] = vec4(frost_.ice[i], frost_.flowing(frost_.ice[i]), frost_.frost[i], frost_.icicles[i]);
        any = std::max({any, frost_.ice[i], frost_.frost[i], frost_.icicles[i]});
    }
    a.frostRange = vec4(frost_.base, frost_.step, frost_.carry, any > 0.0f ? 1.0f : 0.0f);
    // Phenology (D-W17).
    a.phenoBands = vec4(phenoParams_.bandBase + datum_, phenoParams_.bandStep, phenoParams_.jitterMeters,
                        static_cast<float>(PhenologyProfile::SIZE));
    for (int i = 0; i < PhenologyProfile::SIZE; ++i) {
        const Phenology& b = pheno_.bands[i];
        a.phenoPlants[i] = vec4(b.leafCover, b.autumn, b.bloom, b.grassDry);
        a.phenoGround[i] = vec4(b.litterDepth(phenoParams_), b.litterAge, b.leafOut, drought_);
    }

    // Latest bolt, visible while it flashes. Illuminance at the camera falls off with the squared distance
    // (1.2 scene units at 800 m, about a third of the midday sun; at night it lights up the landscape).
    const vec3 rel = vec3(strike_.position - observer_);
    a.lightning = vec4(rel.x, rel.y, rel.z, flash_);
    a.windMean = wind_.uniformMean();
    a.windGusts = wind_.uniformGusts();
    const TerrainWind& tw = wind_.terrain;
    a.windGrid = vec4(vec2(tw.corner()), tw.active() ? 1.0f / TerrainWind::CELL : 0.0f, 0.0f);
    a.windHere = vec4(wind_.localMean(observer_), snowDriftWind_);
    static_assert(sizeof(a.windPoints) == sizeof(tw.packed()));
    std::memcpy(a.windPoints, tw.packed().data(), sizeof(a.windPoints));

    // Snow line (D-W9): above the freezing level of the last days the ground keeps snow.
    a.climate = vec4(w.snowLine + datum_, precip_.snowLineWidth, w.snowLineCover, w.humidity);
    a.snow = vec4(snowDepth_, freshSnow_, snowTracks_.compaction, snowTracks_.rim);

    const InteractionSettings& is = interaction_;
    a.interaction = vec4(vec2(interactionBase_), is.texel, frameDt_);
    a.interactionPrev = vec4(vec2(interactionPrevBase_), static_cast<float>(pushers_.size()),
                             interactionValid_ ? 1.0f : 0.0f);
    a.interactionLook = vec4(is.push, is.lean, is.recover, is.flattenRecover);
    a.interactionRate = vec4(is.flattenRate, 0.0f, 0.0f, 0.0f);
    for (size_t i = 0; i < pushers_.size(); ++i) {
        const PlantPusher& p = pushers_[i];
        a.pushers[i] = vec4(static_cast<float>(p.position.x), static_cast<float>(p.position.y), static_cast<float>(p.position.z), p.radius);
        a.pusherVel[i] = vec4(p.velocity, p.height, p.grounded ? 1.0f : 0.0f);
    }
    const float d = std::max(glm::length(rel), 100.0f);
    a.lightningShape = vec4(std::max(w.cloudBase + datum_, ground_ + 200.0f), static_cast<float>(strike_.position.y),
                            static_cast<float>(strike_.seed % 1000u), std::min(1.2f * (800.0f / d) * (800.0f / d), 2.0f));
    const PrecipitationLook& h = precip_;
    a.hailOffset = vec4(hailOffset_, h.hailRange);
    a.hail = vec4(h.hailDensity * std::sqrt(std::clamp(w.hail, 0.0f, 1.0f)), std::clamp(w.hailCover, 0.0f, 1.0f), h.hailRadius, h.hailSpeed);
    a.farStorm = vec4(farNow_.dir, std::max(farNow_.distance, 1000.0f), farLight_ * sheetLightning);
    a.farFlash = vec4(farSeed_, farPlace_, std::clamp(w.hazeDensity * 1500.0f, 0.0f, 1.0f));
    a.hurricane = hurricane_;
    a.hurricaneLook = hurricaneLook_;
    a.tide = tide_;
    a.signs = vec4(std::clamp(w.flowersShut, 0.0f, 1.0f), 0.0f, 0.0f, 0.0f);
    a.struck = vec4(strikeAge_, strike_.object ? 1.0f : 0.0f, h.hailCell, h.hailWind);
    return a;
}

} // namespace vox
