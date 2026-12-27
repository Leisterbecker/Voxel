#include "PlayerAudio.hpp"

#include "core/Hash.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace game {

using namespace vox::audio;

PlayerAudio::PlayerAudio(AudioSystem& audio, const MaterialRegistry& materials, float voxelSize)
    : audio_(audio), materials_(materials), voxelSize_(voxelSize) {
    const nlohmann::json& p = audio.bank().section("player");
    const char* keys[GAIT_COUNT] = {"sneak", "walk", "run"};
    if (p.contains("gaits"))
        for (int g = 0; g < GAIT_COUNT; ++g) {
            if (!p["gaits"].contains(keys[g])) continue;
            const auto& j = p["gaits"][keys[g]];
            gaits_[g].gain = j.value("gain", gaits_[g].gain);
            gaits_[g].pitch = j.value("pitch", gaits_[g].pitch);
            gaits_[g].refSpeed = j.value("refSpeed", gaits_[g].refSpeed);
            gaits_[g].stride = gaits_[g].refSpeed / std::max(j.value("cadence", 2.0f), 0.1f);
        }
    rustleGain_ = p.value("rustleGain", rustleGain_);
    landMin_ = p.value("landMinSpeed", landMin_);
    landHeavy_ = p.value("landHeavySpeed", landHeavy_);
    swimPeriod_ = p.value("swimStrokeSeconds", swimPeriod_);
    splashMin_ = p.value("splashMinSpeed", splashMin_);
    const SoundBank& bank = audio.bank();
    jump_ = bank.id(p.value("jump", "player.jump"));
    landBody_ = bank.id(p.value("landBody", "player.land_body"));
    splash_ = bank.id(p.value("splash", "water.splash"));
    swim_ = bank.id(p.value("swim", "water.swim"));
    wetStep_ = bank.find(p.value("wetStep", "step.wet"));
    iceCrack_ = bank.find(p.value("iceCrack", "ice.crack"));
    iceBreak_ = bank.find(p.value("iceBreak", "ice.break"));
    snowCat_ = bank.categoryIndex(p.value("snowCategory", "snow"));
    hailCat_ = bank.categoryIndex(p.value("hailCategory", "gravel"));
    snowMin_ = p.value("snowCoverMin", snowMin_);
    wetMin_ = p.value("wetnessMin", wetMin_);
}

// Acoustic category of the ground under the feet: the most common solid material below the foot box, overridden
// by leaf litter lying on it and by shallow water. `rustle` is set when plants brush the legs.
int PlayerAudio::surfaceCategory(const Transform& tr, const CharacterBody& body, const World& world, EventId& rustle,
                                 bool& wading) {
    const SoundBank& bank = audio_.bank();
    rustle = NO_EVENT;
    wading = false;
    const i64 y0 = static_cast<i64>(std::floor(tr.position.y + 0.01));
    const double r = body.halfWidth * 0.7;
    const dvec2 offs[5] = {{0, 0}, {r, r}, {-r, r}, {r, -r}, {-r, -r}};
    int bestCat = -1, bestCount = 0;
    int counts[64] = {};
    int leaves = -1;
    for (const dvec2& o : offs) {
        const i64 x = static_cast<i64>(std::floor(tr.position.x + o.x)), z = static_cast<i64>(std::floor(tr.position.z + o.y));
        for (i64 dy = -1; dy >= -2; --dy) {
            const MaterialId m = world.voxel({x, y0 + dy, z});
            if (materials_.isSolid(m)) {
                const int c = bank.categoryIndexOf(m);
                if (c < 64 && ++counts[c] > bestCount) {
                    bestCount = counts[c];
                    bestCat = c;
                }
                break;
            }
        }
        // Plants and water around the lower legs (0..0.6 m).
        for (i64 dy = 0; dy < static_cast<i64>(0.6f / voxelSize_); ++dy) {
            const MaterialId m = world.voxel({x, y0 + dy, z});
            if (materials_.isWater(m)) wading = true;
            if (!materials_.isPlant(m) && !world.isBrush({x, y0 + dy, z}, m)) continue; // bushes too (D-R32)
            const AcousticCategory& pc = bank.categoryOf(m);
            if (dy <= 1 && pc.name == "leaves") leaves = bank.categoryIndexOf(m);
            if (pc.rustle != NO_EVENT && rustle == NO_EVENT) rustle = pc.rustle;
        }
    }
    if (wading) return bank.categoryIndex("water");
    if (body.onIce) return bank.categoryIndex("ice"); // frozen water (D-W25)
    if (leaves >= 0) return leaves;
    return bestCat;
}

void PlayerAudio::update(const Transform& tr, const CharacterBody& body, const PlayerControl& pc, const World& world,
                         double time, float dt) {
    if (!initialized_ || dt <= 0.0f) {
        prevPos_ = tr.position;
        prevOnGround_ = body.onGround;
        prevInLiquid_ = body.inLiquid;
        prevVelY_ = body.velocity.y;
        prevFlying_ = pc.flying;
        initialized_ = true;
        return;
    }
    const SoundBank& bank = audio_.bank();
    const dvec3 delta = (tr.position - prevPos_) * static_cast<double>(voxelSize_);
    const float speed = static_cast<float>(glm::length(dvec2(delta.x, delta.z))) / dt; // m/s over ground
    const dvec3 feet = tr.position;
    const bool walking = !pc.flying && !prevFlying_;

    gait_ = pc.sneaking ? SNEAK : (pc.sprinting && speed > gaits_[WALK].refSpeed * 1.1f ? RUN : WALK);
    const Gait& g = gaits_[gait_];
    EventId rustle = NO_EVENT;
    bool wading = false;
    const int cat = walking ? surfaceCategory(tr, body, world, rustle, wading) : -1;
    const float speedGain = std::clamp(speed / g.refSpeed, 0.6f, 1.15f);

    // Weather on the ground (D-W5): open to the sky (a ray up finds no roof or crown, like the precipitation map)
    // means wet in the rain or snow-covered. Resolved once per frame, only when a step or landing sounds.
    int groundCat = -2;
    bool wet = false;
    auto ground = [&]() {
        if (groundCat != -2) return groundCat;
        groundCat = cat;
        const EnvironmentState& env = audio_.environment();
        if (cat >= 0 && !wading && bank.category(cat).name != "water" && (env.snowCover >= snowMin_ || env.hailCover >= snowMin_ || env.wetness >= wetMin_)) {
            const Acoustics::Hit roof = audio_.acoustics().cast(world, feet + dvec3(0, 0.5 / voxelSize_, 0), dvec3(0, 1, 0), 60.0 / voxelSize_);
            if (!roof.hit) {
                if (env.snowCover >= snowMin_ && snowCat_ >= 0) groundCat = snowCat_;
                else if (env.hailCover >= snowMin_ && hailCat_ >= 0) groundCat = hailCat_; // hail stones crunch (D-S8)
                else if (env.wetness >= wetMin_) wet = true;
            }
        }
        surface_ = groundCat >= 0 ? bank.category(groundCat).name + (wet ? " (nass)" : "") : std::string("-");
        return groundCat;
    };
    if (walking) ground(); // keeps the surface shown in the debug UI current (one short ray up)
    else surface_ = "-";
    auto stepSound = [&](float gain, float pitch) {
        const int gc = ground();
        if (gc < 0) return;
        const AcousticCategory& c = bank.category(gc);
        if (gc == snowCat_) {
            // Snow by depth and cold (D-S8): a thin layer crunches bright, deep powder swallows the step (softer, lower),
            // very cold snow squeaks (higher).
            const EnvironmentState& env = audio_.environment();
            const float deep = std::clamp((env.snowDepth - 0.05f) / 0.3f, 0.0f, 1.0f);
            const float cold = std::clamp((-4.0f - env.temperature) / 8.0f, 0.0f, 1.0f);
            gain *= 1.0f - 0.35f * deep + 0.15f * cold;
            pitch *= (1.0f - 0.12f * deep) * (1.0f + 0.15f * cold);
        }
        if (c.step != NO_EVENT) audio_.playOneShot(c.step, feet, gain, pitch, AudioSystem::SELF);
        if (wet && wetStep_ != NO_EVENT)
            audio_.playOneShot(wetStep_, feet, gain * std::min(1.0f, audio_.environment().wetness * 1.2f), pitch, AudioSystem::SELF);
        if (rustle != NO_EVENT) audio_.playOneShot(rustle, feet + dvec3(0, 0.4 / voxelSize_, 0), gain * rustleGain_, pitch, AudioSystem::SELF);
    };

    if (walking) {
        // Footsteps: one per stride while moving on the ground (not while swimming).
        if (body.onGround && !body.inLiquid && speed > 0.4f) {
            if (stride_ <= 0.0f) stride_ = g.stride * 0.6f; // first step soon after starting
            stride_ += speed * dt;
            if (stride_ >= g.stride) {
                stride_ -= g.stride;
                stepSound(g.gain * speedGain, g.pitch);
                iceStep(world, body, wading, g.gain * speedGain);
            }
        } else if (body.onGround) {
            stride_ = 0.0f;
        }
        // Jump: left the ground upwards.
        const float vy = static_cast<float>(body.velocity.y) * voxelSize_;
        if (prevOnGround_ && !body.onGround && vy > 1.5f && !body.inLiquid) {
            stepSound(0.6f * g.gain, 1.05f);
            audio_.playOneShot(jump_, feet, 1.0f, 1.0f, AudioSystem::SELF);
        }
        // Landing: the fall speed of the previous frame decides how hard.
        const float impact = static_cast<float>(-prevVelY_) * voxelSize_;
        if (!prevOnGround_ && body.onGround && !body.inLiquid && impact > landMin_ && cat >= 0) {
            const float t = std::clamp((impact - landMin_) / std::max(landHeavy_ - landMin_, 0.1f), 0.0f, 1.0f);
            const AcousticCategory& c = bank.category(ground());
            const EventId land = c.land != NO_EVENT ? c.land : c.step;
            if (land != NO_EVENT) audio_.playOneShot(land, feet, 0.6f + 0.6f * t, 1.0f - 0.1f * t, AudioSystem::SELF);
            if (t > 0.35f) audio_.playOneShot(landBody_, feet, t, 1.0f, AudioSystem::SELF);
            stride_ = 0.0f;
        }
    }
    // Water: entering it with some speed splashes, moving in it makes strokes.
    if (!prevInLiquid_ && body.inLiquid) {
        const float v = static_cast<float>(glm::length(body.velocity)) * voxelSize_;
        const float pv = static_cast<float>(std::abs(prevVelY_)) * voxelSize_;
        const float s = std::max(v, pv);
        if (iceBelow(world, body.position + dvec3(0, body.height * 0.5, 0)) > 0.01f && iceBreak_ != NO_EVENT)
            audio_.playOneShot(iceBreak_, feet, 1.0f, 0.9f, AudioSystem::SELF); // broke in
        if (s > splashMin_) audio_.playOneShot(splash_, feet, std::clamp(s / 8.0f, 0.3f, 1.0f), 1.0f, AudioSystem::SELF);
    }
    if (body.inLiquid && !pc.flying) {
        const float v = static_cast<float>(glm::length(body.velocity)) * voxelSize_;
        if (v > 0.5f && time >= nextStroke_) {
            audio_.playOneShot(swim_, feet + dvec3(0, 1.0 / voxelSize_, 0), std::clamp(v / 3.0f, 0.4f, 1.0f), 1.0f,
                               AudioSystem::SELF);
            nextStroke_ = time + swimPeriod_ * std::clamp(2.5f / std::max(v, 0.5f), 0.6f, 1.5f);
        }
    }
    prevPos_ = tr.position;
    prevOnGround_ = body.onGround;
    prevInLiquid_ = body.inLiquid;
    prevVelY_ = body.velocity.y;
    prevFlying_ = pc.flying;
}

// Ice (m) on the water surface at or just above a point; 0 without water.
float PlayerAudio::iceBelow(const World& world, dvec3 p) const {
    i64vec3 v = floorToVoxel(p);
    for (int k = 0; k < static_cast<int>(2.0f / voxelSize_); ++k, ++v.y) {
        const MaterialId m = world.voxel(v);
        if (!materials_.isLiquid(m)) return 0.0f;
        if (!materials_.isLiquid(world.voxel(v + i64vec3(0, 1, 0)))) return world.iceThickness(m, static_cast<double>(v.y));
    }
    return 0.0f;
}

// Steps on ice that barely carries make it crack, wading breaks a sheet that is too thin to stand on (D-W29).
void PlayerAudio::iceStep(const World& world, const CharacterBody& body, bool wading, float gain) {
    const dvec3 feet = body.position;
    if (body.onIce) {
        const float ice = iceBelow(world, feet - dvec3(0, 0.5, 0)), carry = world.frost().carry;
        // From the first carrying centimeters (every other step) to twice that (silent).
        const float weak = std::clamp((2.2f * carry - ice) / (1.2f * carry), 0.0f, 1.0f);
        const float roll = hashToFloat(hashCombine(0x1CE57E9, ++iceSteps_));
        if (iceCrack_ != NO_EVENT && roll < 0.55f * weak)
            audio_.playOneShot(iceCrack_, feet, (0.4f + 0.6f * weak) * (0.6f + 0.6f * gain), 1.15f - 0.25f * weak, AudioSystem::SELF);
    } else if (wading && iceBreak_ != NO_EVENT && iceBelow(world, feet + dvec3(0, 0.5, 0)) > 0.008f) {
        audio_.playOneShot(iceBreak_, feet, 0.5f + 0.6f * gain, 1.0f, AudioSystem::SELF);
    }
}

void PlayerAudio::onDig(MaterialId material, dvec3 position) {
    const AcousticCategory& c = audio_.bank().categoryOf(material);
    if (c.dig != NO_EVENT) audio_.playOneShot(c.dig, position);
}

void PlayerAudio::onPlace(MaterialId material, dvec3 position) {
    const AcousticCategory& c = audio_.bank().categoryOf(material);
    if (c.place != NO_EVENT) audio_.playOneShot(c.place, position);
}

} // namespace game
