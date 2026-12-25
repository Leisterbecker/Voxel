#pragma once
// Sounds the player's body makes: footsteps (surface, gait, speed), jumping, landing, wading, swimming,
// splashing, digging and building. Everything is derived from the simulated movement (CharacterBody,
// PlayerControl) and the voxels under and around the feet; settings in sounds.json -> "player".
#include "Player.hpp"
#include "audio/AudioSystem.hpp"

namespace game {

class PlayerAudio {
public:
    PlayerAudio(audio::AudioSystem& audio, const MaterialRegistry& materials, float voxelSize);
    void update(const Transform& tr, const CharacterBody& body, const PlayerControl& pc, const World& world, double time,
                float dt);
    // Editing: `material` is the voxel that was removed / placed, `position` the brush center (level-0 voxels).
    void onDig(MaterialId material, dvec3 position);
    void onPlace(MaterialId material, dvec3 position);

    const char* gaitName() const { return gaitNames_[gait_]; }
    const std::string& surfaceName() const { return surface_; }

private:
    struct Gait {
        float stride = 2.0f; // meters per step (refSpeed / cadence)
        float gain = 1.0f, pitch = 1.0f;
        float refSpeed = 4.3f; // m/s at which `gain` applies
    };
    enum { SNEAK, WALK, RUN, GAIT_COUNT };
    int surfaceCategory(const Transform& tr, const CharacterBody& body, const World& world, audio::EventId& rustle, bool& wading);

    audio::AudioSystem& audio_;
    const MaterialRegistry& materials_;
    float voxelSize_;
    Gait gaits_[GAIT_COUNT];
    const char* gaitNames_[GAIT_COUNT] = {"Schleichen", "Gehen", "Rennen"};
    float rustleGain_ = 0.7f, landMin_ = 3.0f, landHeavy_ = 9.0f, swimPeriod_ = 0.9f, splashMin_ = 1.5f;
    audio::EventId jump_, landBody_, splash_, swim_;
    audio::EventId wetStep_ = audio::NO_EVENT; // extra layer on wet ground
    // Ice (D-W29)
    float iceBelow(const World& world, dvec3 p) const;
    void iceStep(const World& world, const CharacterBody& body, bool wading, float gain);
    audio::EventId iceCrack_ = audio::NO_EVENT, iceBreak_ = audio::NO_EVENT;
    u64 iceSteps_ = 0;
    int snowCat_ = -1;                         // acoustic category used on snow cover
    int hailCat_ = -1;                         // ... and on hail stones lying (D-W35)
    float snowMin_ = 0.35f, wetMin_ = 0.15f;
    int gait_ = WALK;
    std::string surface_;

    bool initialized_ = false;
    bool prevOnGround_ = false, prevInLiquid_ = false, prevFlying_ = false;
    double prevVelY_ = 0.0;
    dvec3 prevPos_{0};
    float stride_ = 0.0f;
    double nextStroke_ = 0.0;
};

} // namespace game
