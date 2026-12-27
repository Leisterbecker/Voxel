#pragma once
// Sound causes of the weather (EnvironmentState, fed by the weather system):
//   * WindSounds:    wind roar where the listener is exposed (room probe: sky, enclosure, altitude), howling in
//                    strong wind, leaves/needles rustling at real foliage voxels nearby, grass swishing in meadows.
//   * RainSounds:    rain hitting the surfaces around the listener, found with rays from above, one loop per surface
//                    kind (leaves, water, stone/roof, wood, ground); roofs and caves follow from occlusion.
//                    Hail (EnvironmentState::hail) the same way with its own loops; on snow cover drops land on snow.
//   * SnowDriftSounds: blowing snow (D-W34): loose snow hissing over the ground in strong wind, grains pelting the
//                    listener; in falling snow a blizzard (D-S8).
//   * ThunderSounds: thunder after each lightning strike, delayed by the distance, near crack or far rumble.
// Waves on lakes and the sea are part of WaterFlowSounds (they need the water scan).
#include "audio/SoundCauses.hpp"

#include <nlohmann/json_fwd.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace vox::audio {

class SoundBank;

// A loop whose gain follows a target smoothly; created when it becomes audible, removed after staying silent.
struct SmoothLoop {
    EventId event = NO_EVENT;
    u32 handle = 0;
    float gain = 0.0f;
    float silentFor = 0.0f;
    void update(AudioSystem& audio, float target, dvec3 position, float dt, float riseSeconds = 0.8f);
    void stop(AudioSystem& audio);
};

class WindSounds : public SoundCauseProvider {
public:
    WindSounds(const SoundBank& bank, const nlohmann::json& cfg);
    const char* name() const override { return "Wind"; }
    void update(const CauseContext& ctx, AudioSystem& audio) override;
    std::string status() const override;

private:
    struct FoliageHit {
        dvec3 position{0};
        bool needles = false;
        double time = -1e9;
    };
    float minSpeed_ = 1.0f, fullSpeed_ = 16.0f, strongFrom_ = 9.0f;
    float foliageRadius_ = 25.0f, altitudeBoost_ = 150.0f;
    int raysPerUpdate_ = 4;
    SmoothLoop bed_, strong_, grass_;
    std::vector<SmoothLoop> foliage_; // [needles][slot]
    std::vector<FoliageHit> hits_;
    size_t nextHit_ = 0;
    float grassiness_ = 0.0f;
    float gust_ = 1.0f, exposure_ = 0.0f;
    u64 rng_ = 0xA1D;
    std::vector<u8> needleMaterial_; // per material: 1 = conifer needles (softer, hissing rustle)
};

class RainSounds : public SoundCauseProvider {
public:
    RainSounds(const SoundBank& bank, const nlohmann::json& cfg);
    const char* name() const override { return "Regen"; }
    void update(const CauseContext& ctx, AudioSystem& audio) override;
    std::string status() const override;

private:
    struct Sample {
        dvec3 position{0};
        int category = -1; // acoustic category hit, -1 = none
        bool open = false; // under the open sky (snow lies there when there is snow cover)
    };
    struct Kind {
        std::string name;
        SmoothLoop loop;
        int count = 0;
    };
    // One kind of falling water (rain, hail): a loop per surface kind and a distant hiss.
    struct Fall {
        std::vector<Kind> kinds;
        std::unordered_map<int, int> kindOfCategory; // acoustic category index -> kind
        int defaultKind = 0;
        SmoothLoop distant;
        float intensity = 0.0f;
        float snowNear = 1.0f, snowDistant = 1.0f; // level factors with snow cover ("onSnow"): loops on snow, distant hiss
        void load(const SoundBank& bank, const nlohmann::json& cfg, const char* fallback);
        int kindOf(int category) const;
        void update(AudioSystem& audio, const CauseContext& ctx, const std::vector<Sample>& grid, int snowCategory, bool snowy,
                    float target);
        void stop(AudioSystem& audio, const CauseContext& ctx);
    };
    float radius_ = 18.0f, dropHeight_ = 40.0f;
    int samples_ = 48, raysPerUpdate_ = 4;
    Fall rain_, hail_;
    int snowCategory_ = -1;
    float snowCoverMin_ = 0.35f;
    std::vector<Sample> grid_;
    size_t next_ = 0;
    u64 rng_ = 0x2A1;
};

class SnowDriftSounds : public SoundCauseProvider {
public:
    SnowDriftSounds(const SoundBank& bank, const nlohmann::json& cfg);
    const char* name() const override { return "Schneetreiben"; }
    void update(const CauseContext& ctx, AudioSystem& audio) override;
    std::string status() const override;

private:
    SmoothLoop bed_, pelt_;
    SmoothLoop streaks_[2]; // upwind, left and right: the streaks come and go with the gusts where they are
    float streakDistance_ = 7.0f, streakAngle_ = 40.0f, blizzardFrom_ = 6.0f, blizzardFull_ = 14.0f;
    float drift_ = 0.0f, blizzard_ = 0.0f, exposure_ = 0.0f;
};

class ThunderSounds : public SoundCauseProvider {
public:
    ThunderSounds(const SoundBank& bank, const nlohmann::json& cfg);
    const char* name() const override { return "Donner"; }
    void update(const CauseContext& ctx, AudioSystem& audio) override;
    std::string status() const override;

private:
    struct Pending {
        double time;
        float distance;
        vec3 direction; // horizontal, listener -> strike
    };
    EventId near_, far_;
    float nearDistance_ = 1500.0f;
    u32 seen_ = 0;
    bool initialized_ = false;
    std::vector<Pending> pending_;
    int played_ = 0;
};

class AvalancheSounds : public SoundCauseProvider { // D-W50
public:
    AvalancheSounds(const SoundBank& bank, const nlohmann::json& cfg);
    const char* name() const override { return "Lawine"; }
    void update(const CauseContext& ctx, AudioSystem& audio) override;
    std::string status() const override;

private:
    SmoothLoop roar_;
    EventId crack_ = NO_EVENT;
    u32 seen_ = 0;
    bool initialized_ = false;
    float reach_ = 2500.0f, distance_ = 0.0f;
    std::vector<std::pair<double, dvec3>> pending_; // cracks on their way to the listener
};

// Registers the weather causes (configured from sounds.json "wind", "rain", "thunder").
void addWeatherSoundCauses(AudioSystem& audio);

} // namespace vox::audio
